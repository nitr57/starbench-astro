// SPDX-License-Identifier: GPL-3.0-or-later

// The convolution of planes of float samples with a general two-dimensional kernel: any size up
// to 2049 x 2049, any centre, weights of either sign, not necessarily symmetric. The process
// Convolution (processes/convolution.cpp) computes with it; the separable Gaussian goes through
// smooth_plane (plane_filters.h) instead.
//
// Convolution, not correlation: the result at (x, y) is the sum over the taps (i, j) of the
// kernel of w(i, j) times the sample at (x - (i - cx), y - (j - cy)), (cx, cy) the centre of the
// kernel, so that a single bright sample turns into the kernel as it is written, row 0 at the
// top. See R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed., Pearson (2008),
// section 3.4.2 (spatial correlation and convolution). Borders follow the mirror rule
// (plane_filters.h, mirror_index), also where the kernel is larger than the plane.
//
// Samples without a usable value (NaN and infinities) keep their value, and the results around
// them leave them out:
// - A kernel of weights of at least 0: normalised convolution (H. Knutsson and C.-F. Westin,
//   "Normalized and differential convolution: methods for interpolation and filtering of
//   incomplete and uncertain data", Proceedings of the IEEE Conference on Computer Vision and
//   Pattern Recognition (1993), 515-523, with a certainty of 1 for usable and 0 for other
//   samples): the sum over the usable samples divided by the sum W of their weights, and then,
//   for a kernel whose weights were not divided by their sum, multiplied by the sum of all
//   weights, so that the level is the one the kernel gives elsewhere.
// - A kernel with negative weights: a sample without a value counts as much as the usable
//   sample v0 at the centre, so the result is the sum over the usable samples plus v0 times the
//   sum of the weights of the others. This needs no division by a sum that may be near 0 (a
//   high-pass kernel), and a level surface stays level (a high-pass gives 0 on it).
//
// Two ways, chosen by their cost (convolution_way): direct sums for small kernels, the Fourier
// transform in tiles for large ones. Both give results that do not depend on the number of
// threads: every result is computed from the input alone, in an order fixed by the sizes of the
// plane and of the kernel.
//
// Direct sums: for each row of results, the kernel's rows one after another, each with the
// source row it reaches extended by the mirror rule, the taps of a row from left to right, in
// double precision; about 2 operations per tap and result (twice that next to unusable
// samples). A result lies within (n + 1) 2^-53 S M of the exact sum before it is rounded to
// float, n the number of taps, S the sum of the magnitudes of the weights and M the largest
// magnitude within the kernel's reach.
//
// Fourier transform in tiles: overlap-save (A. V. Oppenheim and R. W. Schafer, "Discrete-Time
// Signal Processing", 3rd ed., Pearson (2010), section 8.7.3) with the two-dimensional transform
// of multiscale/fourier.h along rows and then columns (J. W. Cooley and J. W. Tukey,
// "An algorithm for the machine calculation of complex Fourier series", Mathematics of
// Computation 19 (1965), 297-301). A tile of Nx x Ny samples (powers of two up to 4096 each,
// chosen from the sizes of the plane and the kernel alone) covers the kernel's reach around
// Ux x Uy results, Ux = Nx - kw + 1, Uy = Ny - kh + 1 for a kernel of kw x kh taps; its circular
// convolution with the kernel is the exact convolution at those results. Tiles of up to 512 x 512
// are computed several at once, each on one thread; larger ones one after another, their lines
// on the threads of the context. Either way a tile's sums are the same, in the same order. Two
// planes are transformed at once, as the real and the imaginary part of one complex tile: the
// kernel is real, so the real part of the result is the convolution of the first plane and the
// imaginary part that of the second, for any real kernel, symmetric or not. The spectrum of the
// kernel is computed once in double and divided by Nx Ny (exactly, a power of two).
//
// Error bound of the tiled way. N. J. Higham, "Accuracy and Stability of Numerical Algorithms",
// 2nd ed., SIAM (2002), theorem 24.2, bounds the computed transform y of x of length N = 2^t,
// with factors within mu of the exact ones, by |y - Fx|_2 <= c |Fx|_2, c = t eta / (1 - t eta),
// eta = mu + gamma_4 (sqrt 2 + mu), gamma_4 = 4u / (1 - 4u), u = 2^-53; the factors of
// FourierTransform are within mu = 6u (multiscale/fourier.h). Its proof bounds each stage of
// butterflies on its own; a transform of the rows followed by one of the columns is a sequence
// of t = log2(Nx Ny) such stages, so the bound holds for it with that t, and |Fv|_2 =
// sqrt(N) |v|_2 with N = Nx Ny. With h the weights (every component of Fh at most S in
// magnitude, S the sum of their magnitudes), the computed spectrum is Fh + e: each of its
// components is a sum of the N weights times factors of magnitude 1, which the stages of a
// transform of power-of-two edges add pairwise, so the same proof, applied to each component on
// its own, gives |e|_inf <= c S. The tile's computed transform X = Fx + d, |d|_2 <= c |Fx|_2,
// times the computed spectrum, the complex products adding at most sqrt 2 gamma_2 of each
// product (Higham, lemma 3.5), differs from Fx (Fh) by at most
// |d|_2 S + |X|_2 c S + sqrt 2 gamma_2 |X|_2 (1 + c) S in the Euclidean norm, with
// |X|_2 <= (1 + c) |Fx|_2: by beta S |Fx|_2, beta = c + (1 + c)(c + (1 + c) sqrt 2 gamma_2). The
// inverse transform adds c of its result, which is at most (1 + beta) S |Fx|_2. Collected, and
// with the factor 1 / N of the spectrum, the result of a tile lies within B |x|_2 of the exact
// circular convolution in the Euclidean norm, and so in every sample, with
// B = (beta + c (1 + beta)) S. For tiles of up to 4096 x 4096 (t <= 24): c < 3.11e-14,
// beta < 6.25e-14 and B < 9.35e-14 S. With
// |x|_2 <= sqrt(N) sqrt 2 A, A the largest magnitude of either plane in the tile (a complex
// sample of two real ones is at most sqrt 2 times the larger), every result of a tile lies
// within 5.42e-10 S A of its exact value. That bound is relative to the brightest sample of the
// whole tile, which may lie far beyond the reach of a result, and a star a thousand times
// brighter than the sky in the same tile would let the faint results lose more than the
// precision of a float. So, as for the wide sums of smooth_plane (plane_filters.cpp,
// WideLines), the samples are transformed by ranges of magnitudes, 2^6 wide (magnitude_bits):
// the samples of one range form planes of their own, the others 0, and the convolution of a
// range is kept only for the results with a sample of that range within their reach, which a
// table of sums counts exactly. A range whose samples are below 2^6 times the largest magnitude
// M within a result's reach adds at most 5.42e-10 S 2^6 M, the lower ones a geometric series
// below it, so each result lies within 5.42e-10 (2^6 / (1 - 2^-6)) S M < 3.53e-8 S M of the
// exact sum. A range with so few samples that adding their taps one by one costs less than a
// transform is added so (each of its samples times every weight, into the results it reaches,
// in a fixed order), which keeps it within the error of direct sums of at most kw kh + 1 terms,
// below 5e-10 S M for the largest kernel; together within 4e-8 S M. A result with no sample
// other than 0 within its reach is 0 exactly. Where samples without a value lie within the
// reach, the sum of the weights of those samples is a plane of ones and zeros, one range, within
// 4 x 5.42e-10 S of exact (the marks of either plane of a pair are below 2), and W', the sum of
// all weights less it, within 2.7e-9 S of W, the sum of the weights of the usable samples
// within the reach. A normalised result (above) of a kernel of weights of at least 0 is summed
// directly where W' is at most 2^-10 S (smallest_usable_share), so that a small or cancelled
// share of usable weights, 0 included, gives the direct sums' result; elsewhere W' lies within
// 0.0003 % of W, and the quotient within (4e-8 S M) / W of the exact one (W the weights' sum S
// when they were divided by it). The result of a kernel with negative weights lies within
// 4e-8 S M. Results of a kernel of weights of at least 0 are kept within the range the exact
// ones lie in: S times the range of the samples, or the range of the
// usable samples for a normalised result. Working memory: two complex planes of the tile (the
// tile and the spectrum, 512 MiB for 4096 x 4096), a table of sums, the ranges of the samples
// and the sums of the results of two planes, about 750 MiB at most besides the image and the
// result, and a byte per sample of a plane with samples without a value.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <span>
#include <vector>

namespace starbench::detail {

/// A two-dimensional kernel: width x height weights, row after row, the top row first, with the
/// centre at column centre_x and row centre_y.
struct Kernel2d {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t centre_x = 0;
    std::size_t centre_y = 0;
    std::vector<double> weights;
    /// Whether the weights were divided by their sum, so that they keep the level: a normalised
    /// result next to samples without a value is then not multiplied by the sum of the weights
    /// (see the top of this file).
    bool divided_by_sum = false;

    /// The weight of column i and row j.
    [[nodiscard]] double at(std::size_t i, std::size_t j) const { return weights[j * width + i]; }
};

/// The most taps on either side of the centre of a Kernel2d that convolve_planes takes: a kernel
/// reaches at most this many pixels to the left, right, top and bottom of its centre.
inline constexpr std::size_t largest_kernel_reach = 1024;

/// Whether the kernel has a weight below 0: then samples without a value count as the centre
/// (see the top of this file) rather than being left out of a normalised mean.
[[nodiscard]] bool has_negative_weight(const Kernel2d& kernel) noexcept;

/// The ways convolve_planes computes.
enum class ConvolutionWay {
    /// Direct sums, tap by tap.
    direct,
    /// The Fourier transform in tiles.
    tiled,
};

/// The number of ranges of magnitudes of the tiled way (2^6 wide, see above) that each hold at
/// least 1/32 of the usable samples other than 0 of the plane, at least 1: the tiled way
/// transforms each of them on its own, so its cost grows with them.
[[nodiscard]] std::size_t dense_magnitude_ranges(std::span<const float> plane,
                                                 const ExecutionContext& context);

/// The way convolve_planes takes for a kernel and planes of this size whose samples fill ranges
/// dense ranges of magnitudes (dense_magnitude_ranges, the most of the planes): the tiled one
/// where it costs less (convolution_2d.cpp, direct_taps_per_transform_operation).
[[nodiscard]] ConvolutionWay convolution_way(const Kernel2d& kernel, PlaneSize size,
                                             std::size_t ranges = 1);

/// The most weights other than 0 of a kernel for which convolution_way gives the direct way for
/// every size of plane and every number of ranges: 120. The tiled way costs
/// direct_taps_per_transform_operation (12) times ranges (at least 1) times the operations of its
/// tiles, and its tiles cover the plane (tiles_x nx >= width, tiles_y ny >= height) with edges
/// of at least 32, so their operations, nx ny log2(nx ny) per tile, are at least 10 per sample:
/// the tiled way costs at least 120 per sample, and direct sums of at most 120 taps per sample
/// cost no more. A caller can take the direct way for such a kernel without measuring the planes.
[[nodiscard]] std::size_t taps_always_direct() noexcept;

/// One plane to convolve: the samples and where the result goes, of one size; they must not
/// overlap.
struct PlaneConvolution {
    std::span<const float> source;
    std::span<float> target;
    /// The kernel; one kernel may serve several planes, which the tiled way then transforms two
    /// at a time.
    const Kernel2d* kernel = nullptr;
};

/// Convolves each plane with its kernel by the rules at the top of this file and writes every
/// sample of its target: the convolution where the source sample is finite, the source sample
/// itself elsewhere. way chooses how; convolution_way gives the cheaper one. Throws
/// std::invalid_argument for planes of another size than size, a kernel with no weights, a
/// weights vector of the wrong length, a centre outside the kernel, or a reach beyond
/// largest_kernel_reach. Progress runs from 0 to 1; cancellation throws ProcessCancelled.
void convolve_planes(std::span<const PlaneConvolution> planes, PlaneSize size, ConvolutionWay way,
                     const ExecutionContext& context);

} // namespace starbench::detail
