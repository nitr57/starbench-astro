// SPDX-License-Identifier: GPL-3.0-or-later

// unsharp_mask with its rules (Deringing, Star protection, Brightness only) on the GPU: the
// exact kernel unsharp_mask.comp, whose results equal the CPU's bit for bit, and the fast
// variant for previews unsharp_mask_fast.comp, in 32-bit floating point within a bound it
// derives. Without any rule unsharp_mask runs gaussian_smoothing.comp (gaussian_smoothing.h).

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>

namespace starbench::detail {

/// The settings of a run of unsharp_mask (unsharp_mask.cpp).
struct UnsharpRules {
    double amount = 0.0;
    double threshold = 0.0;
    /// The share of the ring that the deringing prevents; 0 leaves the rule out.
    double deringing = 0.0;
    /// Half width h of the square of the opening: ceil(2 radius).
    std::size_t half_width = 0;
    /// The strength P of the star protection; 0 leaves it out.
    double protection = 0.0;
    /// Half width of the square of the star protection's opening: max(h, 8).
    std::size_t protection_half_width = 0;
    /// Brightness only; it acts on images of three channels, others are sharpened channel by
    /// channel.
    bool brightness = false;
};

/// The margin of the tile kernel of unsharp_mask_on_gpu and fast_unsharp_mask_on_gpu for the
/// rules, a Gaussian of the given reach (ceil(4 radius)) and an image of that many channels:
/// the reach of the whole chain of passes up to a pixel of the result (unsharp_mask.comp).
[[nodiscard]] std::size_t unsharp_mask_margin(const UnsharpRules& rules, std::size_t reach,
                                              std::size_t channels);

/// What unsharp_mask returns for input with the Gaussian kernel (spacing 1, at most
/// largest_direct_taps weights beyond the centre) and the rules, computed on the device
/// context.gpu.device (not null) tile by tile, bit for bit as on the CPU: an image with the
/// input's metadata. Throws GpuError if the device fails (also if the device's tiles cannot hold
/// the margin), std::invalid_argument for another kernel, and ProcessCancelled if cancelled.
[[nodiscard]] Image unsharp_mask_on_gpu(const Image& input, const SymmetricKernel& kernel,
                                        const UnsharpRules& rules, const ExecutionContext& context);

/// The bound of unsharp_mask_fast.comp on the difference between a sample of its result and of
/// the CPU's, for input samples from 0 to 1 (with the star protection 0 or at least 2^-100), a
/// Gaussian of the given reach (at most 200), the rules within the ranges of unsharp_mask, an
/// image of that many channels and normalised true where a plane smoothed has a NaN or infinite
/// sample; derived term by term at the top of unsharp_mask_fast.comp. With Brightness only it
/// holds except where the sharpened brightness or I1 lies within the bound of 0 (the outliers of
/// FastGpuImplementation).
[[nodiscard]] double fast_unsharp_mask_bound(const UnsharpRules& rules, std::size_t reach,
                                             std::size_t channels, bool normalised);

/// The declared outlier fraction of the fast variant (ProcessDeclaration::fast_gpu): the samples
/// that Brightness only scales where the CPU shifts them, or the other way. On two stacked colour
/// images of 15 and 61 million pixels at Amount 0.5 and 1.5 there were at most 3 of 46 million
/// samples (7e-8).
inline constexpr double fast_unsharp_mask_outliers = 1e-5;

/// The fast variant of unsharp_mask_on_gpu for previews: unsharp_mask_fast.comp where
/// fast_unsharp_mask_bound lies within fast_unsharp_mask_tolerance (gaussian_smoothing.h) and,
/// with the star protection, no sample lies above 0 and below 2^-100 in magnitude, else
/// unsharp_mask_on_gpu, which the context's GpuUse, if any, records (reference_kernel). Throws
/// as unsharp_mask_on_gpu.
[[nodiscard]] Image fast_unsharp_mask_on_gpu(const Image& input, const SymmetricKernel& kernel,
                                             const UnsharpRules& rules,
                                             const ExecutionContext& context);

} // namespace starbench::detail
