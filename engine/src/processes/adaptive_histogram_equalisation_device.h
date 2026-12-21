// SPDX-License-Identifier: GPL-3.0-or-later

// adaptive_histogram_equalisation on a GPU device (adaptive_histogram_equalisation.cpp): what it
// needs there and when it leaves the work to the CPU, open to the tests.

#pragma once

#include "gpu/gpu_common.h"

#include <starbench/gpu.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace starbench::detail {

/// Bytes of the constant buffer of the kernel for an image of width x height pixels, of which the
/// process equalises planes planes (one with Brightness on three channels), with the region size
/// region (a multiple of 4 from 64 to 4096): the place of each column and of each row among the
/// nodes (9 words each) and the node tables of every plane, (ceil(width / D) + 3)
/// (ceil(height / D) + 3) nodes of n + 1 floats per plane. The largest number of bytes where the
/// count does not fit 64 bits.
[[nodiscard]] std::uint64_t adaptive_histogram_equalisation_device_bytes(std::size_t width,
                                                                        std::size_t height,
                                                                        std::size_t planes,
                                                                        std::size_t region);

/// Why the process runs on the CPU on a device of this description with this memory allowance
/// (gpu_memory_allowance in gpu/gpu_common.h), as the message it reports: the constant buffer
/// (adaptive_histogram_equalisation_device_bytes) does not fit the device's largest buffer, or it
/// does not fit the allowance together with the buffers of a tile of one pixel of the image's
/// channels channels (what the tile loop needs at the least). Nothing where it runs on the
/// device.
[[nodiscard]] std::optional<std::string>
adaptive_histogram_equalisation_on_processor(const GpuDeviceInfo& info,
                                             const GpuMemoryAllowance& allowance,
                                             std::size_t width, std::size_t height,
                                             std::size_t channels, std::size_t planes,
                                             std::size_t region);

/// The most samples one tile of the kernel equalises: 2^24 pixels of three channels, which take
/// about 35 ms on an RX 7900 XT and 55 ms there with the emulation of doubles, so that a device
/// many times slower still ends each submission long before a driver may reset it (seconds,
/// convolution_gpu.cpp).
inline constexpr std::uint64_t adaptive_histogram_equalisation_tile_samples =
    std::uint64_t{3} << 24U;

/// The tile limit (ExecutionContext::gpu.max_tile_pixels) for a run that equalises planes planes
/// (one with Brightness on three channels; the invocations of the other channels of a pixel do
/// nothing then) with the tile limit requested (0 for the device's choice):
/// adaptive_histogram_equalisation_tile_samples / planes pixels where the request is above that,
/// or where it is 0 and that is below preferred_tile_pixels (gpu/tiled_kernel.h); otherwise the
/// request.
[[nodiscard]] std::size_t adaptive_histogram_equalisation_tile_limit(std::size_t planes,
                                                                    std::size_t requested);

} // namespace starbench::detail
