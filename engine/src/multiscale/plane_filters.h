// SPDX-License-Identifier: GPL-3.0-or-later

// Filters on one plane of float samples, the building blocks of the multiscale decomposition
// (multiscale/starlet.h) and of the blurs: a separable convolution with a symmetric kernel and a
// local minimum and maximum, all with the mirror rule at the borders and with samples that take
// no part.
//
// Samples that take no part. A plane may hold samples without a usable value (NaN and
// infinities in an image). They must not spread: a filter that met one would make every result
// within its reach NaN or infinite. The caller marks them with a mask (one byte per sample,
// nonzero for usable); an empty mask means every sample is usable, which the caller must then
// guarantee. A convolution is then a weighted mean over the usable samples in the window, with
// the weights of those samples renormalised to a sum of 1: normalised convolution, H. Knutsson and
// C.-F. Westin, "Normalized and differential convolution: methods for interpolation and filtering
// of incomplete and uncertain data", Proceedings of the IEEE Conference on Computer Vision and
// Pattern Recognition (1993), 515-523, with a certainty of 1 for usable and 0 for other samples.
// Both the weighted sum and the sum of the weights are separable, so a two-dimensional filter is
// still a row pass followed by a column pass. The local minimum and maximum simply leave unusable
// samples out.
//
// Results do not depend on the number of threads: every result sample is computed by one thread
// from the input alone, with sums in double precision in a fixed order.

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// Size of a plane: width × height samples, stored row after row, top row first.
struct PlaneSize {
    std::size_t width = 0;
    std::size_t height = 0;

    [[nodiscard]] std::size_t count() const noexcept { return width * height; }
};

/// The mirror rule at the borders: the sample at position i (any integer) of a line of n samples
/// (n >= 1) is the sample at the returned position in 0 .. n-1. The line is reflected at its first
/// and last sample without repeating them (..., 2, 1, 0, 1, 2, ..., n-2, n-1, n-2, ...):
/// c(-k) = c(k) and c(n-1+k) = c(n-1-k), the whole-sample symmetric extension. Mirror reflection
/// is one of the border rules J.-L. Starck and F. Murtagh, "Astronomical Image and Data
/// Analysis", 2nd ed., Springer (2006), give for the starlet transform; it keeps the level
/// of the image at the border and adds no edge of its own (a slope turns round there). Positions
/// further out than one line length are reflected again, so any offset is valid, also on a line of
/// a single sample (which every position maps to).
[[nodiscard]] std::size_t mirror_index(std::ptrdiff_t i, std::size_t n) noexcept;

/// A symmetric one-dimensional kernel: weights[0] is the weight of the centre, weights[k] that of
/// the samples k * spacing before and after it. The weights must sum (centre once, the others
/// twice) to 1 for a filter that keeps the level, and weights[0] must be above 0.
struct SymmetricKernel {
    std::vector<double> weights;
    std::size_t spacing = 1;

    /// How far the kernel reaches on each side: (weights.size() - 1) * spacing.
    [[nodiscard]] std::size_t reach() const noexcept;
};

/// The most weights beyond the centre (weights.size() - 1) that smooth_plane sums directly: a
/// Gaussian of sigma up to 100 (gaussian_kernel). Wider kernels go through the Fourier transform,
/// and the GPU kernels of the smoothing (processes/gaussian_smoothing.h) do not take them.
inline constexpr std::size_t largest_direct_taps = 400;

/// Whether smooth_plane sums the kernel directly: it has at most largest_direct_taps weights
/// beyond the centre.
[[nodiscard]] bool smooths_directly(const SymmetricKernel& kernel) noexcept;

/// The sums of the weights of normalised convolution where every sample within the reach is
/// usable, bit for bit as the direct sums of smooth_plane give them: the same additions of the
/// same numbers for every such sample, also where the mirror rule applies. They are close to 1,
/// but need not be 1, so a result is still divided by the column's.
struct FullWeights {
    /// Of the row pass, rounded to float as it stores them.
    float row = 0.0F;
    /// Of the column pass over rows of that value.
    double column = 0.0;
};

/// The full weights of a kernel of at least one weight.
[[nodiscard]] FullWeights full_weights(const SymmetricKernel& kernel) noexcept;

/// Whether every sample of the plane is finite.
[[nodiscard]] bool all_finite(std::span<const float> plane) noexcept;

/// The mask of the finite samples of a plane (1 for finite, 0 for NaN and infinities), or an
/// empty mask if every sample is finite.
[[nodiscard]] std::vector<std::uint8_t> finite_mask(std::span<const float> plane);

// Whole-plane helpers on the threads of a context: they honour its thread limit and cancellation
// (ProcessCancelled) but report no progress, so that callers need not give them a part of their
// progress range. Their results do not depend on the number of threads.

/// Working memory for a plane whose samples are all written before they are read. Its samples
/// are left unset when it is made, so that making it costs nothing on the calling thread: the
/// system provides its memory as the threads that first write it touch it.
using PlaneBuffer = std::vector<float, DefaultInitAllocator<float>>;

/// all_finite on the threads of the context.
[[nodiscard]] bool all_finite(std::span<const float> plane, const ExecutionContext& context);

/// The mask of the pixels whose samples are finite in every plane (1) or not (0), or an empty
/// mask if every sample of every plane is finite. The planes have one size; with one plane it is
/// finite_mask above.
[[nodiscard]] std::vector<std::uint8_t> finite_mask(std::span<const std::span<const float>> planes,
                                                    const ExecutionContext& context);

/// Copies source into target, which has the same size.
void copy_plane(std::span<const float> source, std::span<float> target,
                const ExecutionContext& context);

/// Sets every sample of target to value.
void fill_plane(std::span<float> target, float value, const ExecutionContext& context);

/// Smooths a plane with the kernel along the rows and then along the columns, the mirror rule at
/// the borders, and the usable samples alone (normalised convolution, see the top of this file).
///
/// target may be the same span as source (the filter then works in place); otherwise they must
/// not overlap. Every sample of target is written. Where no usable sample lies within the reach of
/// the kernel (only possible at an unusable sample) the result is 0. At an unusable sample with
/// usable neighbours the result is their weighted mean: a filled-in value that callers may use or
/// ignore. denominators is working memory for the sums of the weights of a kernel that is not
/// summed directly (see below); it is resized to the plane when the mask is not empty then, and
/// left alone otherwise.
///
/// Sums are taken in double precision; the row pass stores its result as float. A kernel of at most
/// largest_direct_taps weights beyond the centre is summed directly, term by term in a fixed order;
/// with a mask, the sums of the weights are added up only around unusable samples and are
/// full_weights elsewhere, the same bits. A wider one goes line by line through the wide sums of
/// plane_filters.cpp (WideLines): folded direct sums for short lines where they cost less, else the
/// Fourier transform (multiscale/fourier.h), each range of magnitudes on its own. Either way a
/// pass's sum for a sample lies within 3e-8 M of the exact one before it is rounded, M the largest
/// magnitude within the sample's reach, for extended lines of up to 2^20 samples, on every platform
/// (the transform's bound grows with its length beyond; the direct sums are within (2 K + 3) 2^-53
/// M); a sum with no sample other than 0 within its reach is 0 exactly. Rounding the row sums to
/// float adds 2^-24 of them, and up to 2^-150 where they are below the smallest normal float
/// (2^-126), in either way. With a mask, the sums of the weights of a line are exactly 0 where no
/// usable sample lies within the reach; the error of a quotient is that of its sums (and of the sum
/// of the weights) divided by the sum of the weights W, so it grows near a usable sample whose
/// neighbourhood is nearly all unusable. For a kernel of weights of at least 0 (as those of
/// gaussian_kernel are) the wide sums keep the sums of the weights at least the smallest weight
/// (half its square in the column pass) where they are not 0, so the result is 0 exactly where it
/// is 0 above, and keep every result within the range the exact one lies in: total weight times the
/// range of the samples for a pass, the range of the usable samples for a weighted mean. Other
/// kernels are left as the direct sums leave them. Infinite and NaN values that a pass meets (a sum
/// beyond the largest float) are added term by term as the direct sums add them. Working memory of
/// the wide sums: about 80 bytes per sample of the transform (the line plus 2 reach, rounded up to
/// a power of two) for each line computed at once, which for a plane one sample wide and 2^24 long
/// at a reach of 404 comes to 2.4 GiB, 38 times the plane.
///
/// Progress runs from 0 to 1 over both passes; cancellation throws ProcessCancelled.
void smooth_plane(std::span<const float> source, std::span<float> target, PlaneSize size,
                  const SymmetricKernel& kernel, std::span<const std::uint8_t> usable,
                  std::vector<float>& denominators, const ExecutionContext& context);

/// The smallest usable sample within a square window of (2 radius + 1)² samples centred on each
/// sample, the window clipped to the plane (which gives the same minimum as the mirror rule). The
/// result is +infinity where the window holds no usable sample. Computed as a minimum along the
/// rows followed by one along the columns, in place, with three comparisons per sample and pass
/// whatever the radius: plane holds the result afterwards.
void local_minimum(std::span<float> plane, PlaneSize size, std::size_t radius,
                   std::span<const std::uint8_t> usable, const ExecutionContext& context);

/// The largest usable sample within the same window, with the same steps and comparisons as
/// local_minimum: -infinity where the window holds no usable sample. A local minimum followed by
/// a local maximum of the same radius is the opening of the plane with a square.
void local_maximum(std::span<float> plane, PlaneSize size, std::size_t radius,
                   std::span<const std::uint8_t> usable, const ExecutionContext& context);

/// Weights of a Gaussian of standard deviation sigma (in samples), truncated at
/// ceil(4 sigma) samples from the centre and scaled to sum to 1. The truncation leaves out the
/// tails beyond 4 sigma, 6.3e-5 of the weight of the untruncated Gaussian along each axis; the
/// scaling gives that weight to the samples within the reach. Requires sigma > 0.
[[nodiscard]] SymmetricKernel gaussian_kernel(double sigma);

} // namespace starbench::detail
