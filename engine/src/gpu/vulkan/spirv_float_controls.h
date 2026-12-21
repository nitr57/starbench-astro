// SPDX-License-Identifier: GPL-3.0-or-later

// The float controls of the exact kernels in the native way (gpu/float64_native.glsl), set on
// the compiled SPIR-V, since GLSL cannot say them all:
//
// - The execution modes DenormPreserve, SignedZeroInfNanPreserve and RoundingModeRTE of every
//   entry point, for each width given (32 and 64), with their capabilities. glslang's
//   spirv_execution_mode keeps one declaration per mode, the last, so the modes for two widths
//   cannot be declared in the source. Float controls the module declares itself for those widths
//   are replaced.
// - The decoration NoContraction on every floating-point conversion (OpFConvert) and arithmetic
//   instruction. glslang leaves it out of conversions even for a `precise` result, and a driver
//   may then treat a conversion as inexact and fold a double -> float -> double round trip away;
//   on arithmetic it keeps the exactness of a kernel from resting on a `precise` in its text.
//
// The layout of a module and the numbers of instructions, execution modes, capabilities and
// decorations are those of the SPIR-V specification (Khronos, "SPIR-V Specification", version
// 1.6, sections 2.3 "Physical Layout of a SPIR-V Module and Instruction", 2.4 "Logical Layout of
// a Module" and 3 "Binary Form", https://registry.khronos.org/SPIR-V/specs/unified1/SPIRV.html).

#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

struct FloatControls {
    /// Widths in bits (16, 32, 64) that get DenormPreserve, SignedZeroInfNanPreserve and
    /// RoundingModeRTE; each at most once.
    std::vector<std::uint32_t> widths;
};

/// The module with the float controls applied: for every entry point the three execution modes
/// for each width (the module's own float controls for those widths left out), their
/// capabilities where the module lacks them, and NoContraction on every floating-point conversion
/// and arithmetic instruction that lacks it. Applying it twice gives the same module.
///
/// Throws std::invalid_argument for words that are not a SPIR-V module of version 1.4 or newer
/// (where the float controls are part of the core), with an instruction that runs past the end,
/// or with instructions of the sections before the types out of their order.
[[nodiscard]] std::vector<std::uint32_t> apply_float_controls(std::span<const std::uint32_t> words,
                                                              const FloatControls& controls);

} // namespace starbench::detail
