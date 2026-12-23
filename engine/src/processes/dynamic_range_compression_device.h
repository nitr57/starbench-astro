// SPDX-License-Identifier: GPL-3.0-or-later

// dynamic_range_compression on a GPU device (dynamic_range_compression.cpp): the two ways it
// runs there and how it chooses between them, open to the tests.

#pragma once

#include "gpu/gpu_common.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>

namespace starbench::detail {

enum class DynamicRangeCompressionPath {
    /// The image goes to the device once and the result comes back once; everything else is
    /// computed there.
    whole_image,
    /// The sums J of one plane after the other on the device, everything else on the CPU.
    plane_by_plane,
};

/// Bytes of device memory the process needs along a path for an image of this size with
/// channels channels, of which it treats planes planes (one in the colour modes lightness and
/// intensity), with or without samples that are NaN or infinite.
[[nodiscard]] std::uint64_t
dynamic_range_compression_device_bytes(std::size_t width, std::size_t height, std::size_t channels,
                                       std::size_t planes, bool special_values,
                                       DynamicRangeCompressionPath path);

/// The path the process takes on a device of this description with this memory allowance
/// (gpu_memory_allowance in gpu/gpu_common.h): the whole image if it fits (within the device's
/// largest buffer and the allowance), else plane by plane if that fits; otherwise, or without
/// 64-bit floating point, the message with which it runs on the CPU.
[[nodiscard]] std::variant<DynamicRangeCompressionPath, std::string>
dynamic_range_compression_path(const GpuDeviceInfo& info, const GpuMemoryAllowance& allowance,
                               std::size_t width, std::size_t height, std::size_t channels,
                               std::size_t planes, bool special_values);

/// The process on context.gpu.device along the path, whatever its memory needs. parameters must
/// be complete and valid, as Process::apply hands them to the process. With the median smoothing
/// the path makes no difference: the device computes medians only (multiscale/median_device.h).
[[nodiscard]] Image dynamic_range_compression_on_device(const Image& input,
                                                        const ParameterSet& parameters,
                                                        const ExecutionContext& context,
                                                        DynamicRangeCompressionPath path);

} // namespace starbench::detail
