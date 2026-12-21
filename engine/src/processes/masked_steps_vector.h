// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of masked_stretch on the CPU for several pixels side by side, in the vector registers
// of the processor: the declarations shared by masked_stretch.cpp, which chooses among them at run
// time (MaskedStepsPath), and the files that compile masked_steps_lanes.h for one instruction set
// each. This header holds plain declarations only, so that those files, compiled for instruction
// sets that not every processor has, share no inline function with the rest of the engine.

#pragma once

#include <cstddef>

namespace starbench::detail {

/// Most channels the vector steps hold per pixel; images with more take the scalar steps.
inline constexpr std::size_t masked_steps_vector_channels = 4;

/// One call of the vector steps: the chain of masked_stretch.h as plain numbers, and the pixels
/// begin to end of planar samples (channel after channel, plane samples each).
struct MaskedStepsBlock {
    double black;
    double scale;
    double midtone;
    double numerator_factor;
    double denominator_factor;
    std::size_t steps;
    /// The brightest channel protects; otherwise the mean.
    bool brightest;
    const float* source;
    float* target;
    std::size_t plane;
    /// 1 to masked_steps_vector_channels.
    std::size_t channels;
    std::size_t begin;
    std::size_t end;
    /// For tests, or null: the doubles after the last step, planar as the samples (NaN where the
    /// sample is NaN), so that they can be compared before they are rounded to float.
    double* values;
};

/// The steps with two doubles per register, in the vector instructions every processor of the
/// architecture has (SSE2 on x86-64, NEON on AArch64). Defined on those two where the compiler
/// has vector extensions (STARBENCH_MASKED_STEPS_LANES2).
void masked_steps_lanes2(const MaskedStepsBlock& block);

/// The steps with four doubles per register (AVX2), for processors that have it. Defined on
/// x86-64 (STARBENCH_MASKED_STEPS_AVX2).
void masked_steps_avx2(const MaskedStepsBlock& block);

/// The steps with eight doubles per register (AVX-512F), for processors that have it. Defined on
/// x86-64 (STARBENCH_MASKED_STEPS_AVX512).
void masked_steps_avx512(const MaskedStepsBlock& block);

} // namespace starbench::detail
