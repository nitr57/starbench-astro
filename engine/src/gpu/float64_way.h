// SPDX-License-Identifier: GPL-3.0-or-later

// The two ways in which the exact kernels compute doubles, and the choice between them per device.
//
// The exact kernels repeat the CPU's operations on doubles in the same order, each correctly
// rounded, so that their results are the CPU's bit for bit (tolerance 0). They call the functions
// of the prelude (f64_add, f64_div and the others), which have two definitions:
//
// - the emulation (gpu/float64.glsl): the arithmetic in 32-bit integers, which every device
//   computes exactly; the device needs no 64-bit floating point at all;
// - the native way (gpu/float64_native.glsl): the device's own 64-bit floating point with the
//   float controls of Vulkan for 32 and 64 bits and no contraction (gpu/vulkan/
//   spirv_float_controls.h), and division corrected by one fused multiply-add. Its kernels are
//   many times smaller, compile in a fraction of the time and run faster. Kernels that never
//   divide take it without the fused multiply-add (native_without_division), so also on a device
//   without VK_KHR_shader_fma.
//
// There is no third way: a native kernel contains no emulated arithmetic.
//
// The choice. A kernel declares what it uses (Float64Arithmetic; the exact kernels' declarations
// are in gpu/tiled_kernel.cpp). On a device it takes the native way if the device offers what
// that way needs (GpuDeviceInfo::float64, float64_float_controls, and for a kernel that divides
// float64_fma) and passes the self-test of that way, else the emulation. The self-test runs at the
// first use of an exact kernel on a device, once per process for each kind of kernel (with and
// without division): a kernel computes every operation of the prelude on pairs of doubles of
// eleven classes (random bits, nearby exponents, values of images, operands and results near the
// subnormal range and near overflow, special values, floats near their subnormal range and their
// overflow, ties of the rounding to float, subnormal quotients and subnormal operands), 4096 pairs
// each from a fixed seed, and every result must be the CPU's (any NaN for a NaN). The verdicts are
// kept in memory for the device and its driver (device_identity), not on disk. A device that
// fails a self-test takes the emulation for that kind of kernel, and the note handler of the
// device (GpuDeviceOptions::note_handler) receives one sentence saying so. The choice never
// depends on the Vulkan version or the device's name.

#pragma once

#include <starbench/gpu.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// What a kernel uses of the 64-bit arithmetic of the prelude.
enum class Float64Arithmetic {
    /// Nothing: the kernels in 32-bit floating point, which take the emulation's prelude
    /// unchanged and no float controls.
    none,
    /// The f64_* functions, without f64_div and f64_div_by_three.
    without_division,
    /// The f64_* functions with division (also through process/tone_range.glsl).
    with_division,
};

/// How a kernel computes its doubles.
enum class Float64Way {
    /// gpu/float64.glsl, in 32-bit integers.
    emulation,
    /// gpu/float64_native.glsl without division.
    native_without_division,
    /// gpu/float64_native.glsl with the corrected division.
    native,
};

/// "emulation", "native without division" or "native", for messages and tests.
[[nodiscard]] const char* float64_way_name(Float64Way way) noexcept;

/// The way a kernel of the given arithmetic takes on the device, running the self-test of the
/// native way first if it has not run for this device and kind of kernel in this process; always
/// the emulation for Float64Arithmetic::none and on a device whose emulation is forced
/// (force_float64_emulation). Thread-safe. A self-test that cannot run (a GpuError) counts as
/// failed, but one that finds too little memory free (GpuMemoryError) decides nothing and throws
/// it.
[[nodiscard]] Float64Way float64_way(GpuDevice& device, Float64Arithmetic arithmetic);

/// Pairs of doubles in the self-test, per class.
inline constexpr std::size_t float64_check_pairs_per_class = 4096;
/// Classes of pairs in the self-test.
inline constexpr std::size_t float64_check_classes = 11;

/// The pairs of the self-test, as (a, b) bit patterns, class after class.
[[nodiscard]] std::vector<std::uint64_t> float64_check_operands();

/// Words per pair of the self-test kernel's results (gpu/float64_check.comp).
inline constexpr std::size_t float64_check_result_words = 26;

/// The number of results of the self-test kernel (result_words words per pair, as
/// gpu/float64_check.comp writes them) that differ from the CPU's for the pairs (operands as
/// float64_check_operands gives them), a NaN matching any NaN; the quotients only with division.
[[nodiscard]] std::size_t float64_check_differences(std::span<const std::uint64_t> operands,
                                                    std::span<const std::uint32_t> results,
                                                    bool division);

} // namespace starbench::detail
