// SPDX-License-Identifier: GPL-3.0-or-later

// The interface of a compute kernel, read from its SPIR-V module and checked against the rules
// for kernel sources in starbench/gpu.h.

#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace starbench::detail {

struct ShaderInterface {
    /// The local group size (x, y, z).
    std::array<std::uint32_t, 3> local_size{};
    /// Number of storage buffers; they occupy the bindings 0 to buffer_count - 1 of set 0.
    std::uint32_t buffer_count = 0;
    /// Bytes of the push constant block; 0 if there is none.
    std::uint32_t parameter_size = 0;
};

/// Reads the interface of a compute shader from its SPIR-V words.
///
/// Throws GpuError if the module breaks a rule of starbench/gpu.h: other resources than storage
/// buffers and one push constant block, buffers outside set 0 or with gaps in their bindings,
/// buffers that do not hold exactly one runtime array of 32-bit floats or 32-bit integers, a push
/// constant block of more than max_parameter_size bytes or with other members than 32-bit numbers
/// and vectors and arrays of them, a local group size that is not given as literal numbers,
/// specialisation constants, or anything but a single compute entry point named main. The message
/// says which rule is broken; it does not name the kernel.
[[nodiscard]] ShaderInterface read_shader_interface(std::span<const std::uint32_t> words);

} // namespace starbench::detail
