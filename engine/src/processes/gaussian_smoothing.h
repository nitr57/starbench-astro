// SPDX-License-Identifier: GPL-3.0-or-later

// The truncated Gaussian of gaussian_blur and unsharp_mask on the GPU (gaussian_smoothing.comp).
// The results equal the CPU implementations of those processes bit for bit; the kernel explains
// why. The fast variant for previews (gaussian_smoothing_fast.comp) computes in 32-bit floating
// point, within the tolerances below.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <optional>

namespace starbench::detail {

/// The step of unsharp_mask after the smoothing.
struct UnsharpSettings {
    double amount = 0.0;
    double threshold = 0.0;
};

/// Smooths every channel of input with the kernel (spacing 1, at most largest_direct_taps weights
/// beyond the centre: the direct sums of smooth_plane; wider kernels are the CPU's) on the device
/// context.gpu.device (not null), tile by tile, with a margin of the kernel's reach, and returns
/// what gaussian_blur returns for it, or, with unsharp settings, what unsharp_mask returns: an
/// image with the input's metadata. A channel with a NaN or infinite sample is smoothed by
/// normalised convolution, as smooth_plane does with the mask of its finite samples. Throws
/// GpuError if the device fails (also if the device's tiles cannot hold the margin),
/// std::invalid_argument for another kernel, and ProcessCancelled if cancelled.
[[nodiscard]] Image gaussian_smoothing_on_gpu(const Image& input, const SymmetricKernel& kernel,
                                              const std::optional<UnsharpSettings>& unsharp,
                                              const ExecutionContext& context);

/// The fast variant of gaussian_smoothing_on_gpu for previews, in 32-bit floating point: within
/// fast_gaussian_blur_tolerance (without unsharp settings) or fast_unsharp_mask_tolerance of the
/// CPU result for input samples from 0 to 1, a reach of at most 400 samples and unsharp settings
/// within the ranges of unsharp_mask; gaussian_smoothing_fast.comp derives the bounds. Throws as
/// gaussian_smoothing_on_gpu.
[[nodiscard]] Image fast_gaussian_smoothing_on_gpu(const Image& input,
                                                   const SymmetricKernel& kernel,
                                                   const std::optional<UnsharpSettings>& unsharp,
                                                   const ExecutionContext& context);

inline constexpr double fast_gaussian_blur_tolerance = 2.5e-5;
inline constexpr double fast_unsharp_mask_tolerance = 1e-4;

} // namespace starbench::detail
