// SPDX-License-Identifier: GPL-3.0-or-later

// Compilation of GLSL compute shaders to SPIR-V with glslang.

#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// Compiles a GLSL compute shader to SPIR-V 1.5 for Vulkan 1.2, without optimisation. Sources
/// without a #version line are taken as version 450.
///
/// Throws GpuError if the source does not compile; the message holds the compiler's messages, one
/// per line, each as "line <n>: <message>". It does not name the kernel. Several threads may
/// compile at the same time.
///
/// The first call initialises glslang for the rest of the program. glslang builds tables of its
/// built-in functions on the first compilation after its initialisation, which takes about 70 ms,
/// and frees them when it is finalised; staying initialised keeps that cost to once per program
/// instead of once per device.
[[nodiscard]] std::vector<std::uint32_t> compile_compute_shader(std::string_view source);

} // namespace starbench::detail
