// SPDX-License-Identifier: GPL-3.0-or-later

// The direct sums of the process Convolution on the GPU: convolution.comp, the CPU's
// convolve_direct (multiscale/convolution_2d.h) bit for bit, and its fast variant for previews,
// convolution_fast.comp, in 32-bit floating point within the bound it derives. The separable
// Gaussian goes through gaussian_smoothing.h, and the Fourier transform in tiles stays on the CPU
// (processes/convolution.cpp decides).

#pragma once

#include "multiscale/convolution_2d.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <span>

namespace starbench::detail {

/// The most taps other than 0 of a kernel that the device sums: 4096, a kernel of 64 x 64 weights
/// other than 0. Each result costs a product and a sum per tap; tiles are made smaller as the taps
/// grow (convolution_gpu.cpp, tile_work), and for more taps the CPU's Fourier transform in tiles
/// costs far less than the direct sums of either the CPU or the device. The CPU itself takes the
/// direct way for so many taps only on small images or on images whose samples spread over many
/// ranges of magnitudes.
inline constexpr std::size_t largest_device_taps = 4096;

/// The number of weights other than 0 of a kernel, the taps that its direct sums add.
[[nodiscard]] std::size_t nonzero_tap_count(const Kernel2d& kernel) noexcept;

/// What convolve_planes with ConvolutionWay::direct gives for each channel of input with its
/// kernel (kernels holds one kernel for every channel or one for each), computed on the device
/// context.gpu.device (not null) tile by tile, with a margin of the kernels' largest reach, bit
/// for bit as on the CPU: an image with the input's metadata. Each kernel has at most
/// largest_device_taps weights other than 0 (none gives 0, as on the CPU) and reaches at most
/// largest_kernel_reach; tiles hold no more than a limit of work for the kernel's taps, also
/// where context.gpu.max_tile_pixels allows more. Throws GpuError if the device fails (also if
/// the device's tiles cannot hold the margin), std::invalid_argument for kernels that do not
/// fit or an image that device_takes_image refuses, and ProcessCancelled if cancelled.
[[nodiscard]] Image convolution_on_gpu(const Image& input, std::span<const Kernel2d> kernels,
                                       const ExecutionContext& context);

/// The declared tolerance of the fast variant (ProcessDeclaration::fast_gpu of convolution).
inline constexpr double fast_convolution_tolerance = 1e-4;

/// The smallest magnitude of a weight other than 0 for which the fast variant takes the
/// normalised convolution of a channel with samples without a value: a weight of 1e-50 is 0 as
/// a float, and with it the usable share of the weights it would divide by (see the top of
/// convolution_fast.comp).
inline constexpr double smallest_fast_normalised_weight = 0x1p-64;

/// The longest side of an image that the kernels of the device take, 2^30 pixels: they compute
/// positions and the mirror's period of twice a side as 32-bit signed integers.
inline constexpr std::size_t largest_device_side = std::size_t{1} << 30U;

/// Whether the kernels of the device take an image of width x height pixels (its sides at most
/// largest_device_side); processes/convolution.cpp leaves a larger one to the CPU.
[[nodiscard]] bool device_takes_image(std::size_t width, std::size_t height) noexcept;

/// The bound of convolution_fast.comp on the difference between a sample of its result and of
/// the CPU's, for input samples from -1 to 1 and a kernel of taps weights other than 0 (at most
/// largest_device_taps) whose magnitudes add up to magnitudes, against the CPU's direct sums or,
/// with tiled, its Fourier transform in tiles (on a channel without samples without a value, or
/// with a kernel with a negative weight); for the normalised convolution of a channel with
/// samples without a value against the direct sums, with no weight other than 0 below
/// smallest_fast_normalised_weight. Derived at the top of convolution_fast.comp.
[[nodiscard]] double fast_convolution_bound(std::size_t taps, double magnitudes, bool tiled);

/// The fast variant of convolution_on_gpu for previews: convolution_fast.comp in 32-bit floating
/// point, within fast_convolution_bound of the CPU's result. Takes the same kernels and throws as
/// convolution_on_gpu.
[[nodiscard]] Image fast_convolution_on_gpu(const Image& input, std::span<const Kernel2d> kernels,
                                            const ExecutionContext& context);

} // namespace starbench::detail
