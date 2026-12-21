// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of masked_stretch for STARBENCH_MASKED_LANES pixels side by side, in the vector
// extensions of GCC and Clang (vector_size): included by exactly one file per instruction set
// (masked_steps_lanes2.cpp, masked_steps_avx2.cpp, masked_steps_avx512.cpp), which defines
// STARBENCH_MASKED_LANES and is compiled for that instruction set. Everything here has internal
// linkage and calls no function of the standard library: an inline function compiled here for an
// instruction set that a processor lacks could otherwise be the copy that the linker keeps for the
// whole program.
//
// Each lane computes what masked_normalised, protection and masked_step of masked_stretch.h and
// the rounding to float in masked_stretch.cpp compute for one pixel: the same operations of IEEE
// 754 on the same doubles in the same order, each rounded to nearest (the vector instructions
// round as the scalar ones, under the same control register, and the engine is compiled without
// fusing a product and a sum, cmake/StarbenchFloatingPoint.cmake). Where the scalar code takes one
// way or the other, a lane computes both and selects bit for bit (select): the operations on the
// way not taken have no effect on the result. In detail:
//
// - masked_normalised: 1 where the sample is at least 1, 0 where it is at most the black point
//   (also -infinity), otherwise (v - black) * scale limited to 1; NaN stays NaN.
// - protection: in channel order, the first channel that is not NaN, then the sum with each further
//   one (mean) or the larger as std::max takes it (brightest: the new value where the weight is
//   below it), and for the mean the division by their count where it is above 1.
// - masked_step: t = (numerator * x) / (denominator * x - midtone), x' = t + k (x - t) in every
//   lane. A NaN channel stays NaN, as in the scalar code, which skips it; a pixel whose channels
//   are all NaN, which the scalar code leaves alone, ends with NaN in every channel as well.
// - The rounding to float of a value that is not NaN, and the sample's own bits for NaN.
//
// A pixel's lane depends on nothing but the pixel, so the remainder of a block, fewer pixels than
// a group, is computed in a group filled up with NaN samples whose results are dropped.

#include "processes/masked_steps_vector.h"

#include <cstddef>

#ifndef STARBENCH_MASKED_LANES
#error "define STARBENCH_MASKED_LANES before including masked_steps_lanes.h"
#endif

namespace starbench::detail {
namespace {

constexpr std::size_t lanes = STARBENCH_MASKED_LANES;

/// Registers of lanes per group for pixels of C channels: their steps are independent, so the
/// processor overlaps them (measured: eight for mono pixels, four for more channels).
template <std::size_t C> constexpr std::size_t registers = C == 1 ? 8 : 4;

/// Pixels per group.
template <std::size_t C> constexpr std::size_t group = lanes * registers<C>;

using Doubles = double __attribute__((vector_size(lanes * sizeof(double))));
using Floats = float __attribute__((vector_size(lanes * sizeof(float))));
/// The result of comparing Doubles: every bit of a lane set where true.
using Mask = decltype(Doubles{} < Doubles{});
/// The result of comparing Floats.
using FloatMask = decltype(Floats{} < Floats{});

Doubles broadcast(double value) {
    Doubles result;
    for (std::size_t i = 0; i < lanes; ++i) {
        result[i] = value;
    }
    return result;
}

/// a where the mask is set, b elsewhere, bit for bit.
Doubles select(Mask mask, Doubles a, Doubles b) {
    return reinterpret_cast<Doubles>((mask & reinterpret_cast<Mask>(a)) |
                                     (~mask & reinterpret_cast<Mask>(b)));
}

Floats select(FloatMask mask, Floats a, Floats b) {
    return reinterpret_cast<Floats>((mask & reinterpret_cast<FloatMask>(a)) |
                                    (~mask & reinterpret_cast<FloatMask>(b)));
}

Floats load(const float* samples) {
    Floats result;
    __builtin_memcpy(&result, samples, sizeof(result));
    return result;
}

void store(float* samples, Floats values) { __builtin_memcpy(samples, &values, sizeof(values)); }

/// The chain as registers.
struct Chain {
    Doubles zero;
    Doubles one;
    Doubles black;
    Doubles scale;
    Doubles midtone;
    Doubles numerator;
    Doubles denominator;
    std::size_t steps;
    bool brightest;
};

/// masked_normalised of masked_stretch.h.
Doubles normalised(const Chain& chain, Doubles value) {
    Doubles spread = (value - chain.black) * chain.scale;
    spread = select(spread > chain.one, chain.one, spread);
    const Doubles below = select(value <= chain.black, chain.zero, spread);
    return select(value >= chain.one, chain.one, below);
}

/// The steps for one group of pixels of C channels: sources[c] and targets[c] point to the group's
/// first sample of channel c.
template <std::size_t C>
void steps_of_group(const Chain& chain, const float* const* sources, float* const* targets,
                    double* const* doubles) {
    Doubles values[registers<C>][C];
    Mask valid[registers<C>][C];
    for (std::size_t r = 0; r < registers<C>; ++r) {
        for (std::size_t c = 0; c < C; ++c) {
            const Doubles sample = __builtin_convertvector(load(sources[c] + r * lanes), Doubles);
            values[r][c] = normalised(chain, sample);
            valid[r][c] = values[r][c] == values[r][c];
        }
    }
    for (std::size_t i = 0; i < chain.steps; ++i) {
        for (std::size_t r = 0; r < registers<C>; ++r) {
            // protection of masked_stretch.cpp.
            Doubles weight = chain.zero;
            Mask started = valid[r][0];
            weight = select(started, values[r][0], weight);
            Doubles count = select(started, chain.one, chain.zero);
            for (std::size_t c = 1; c < C; ++c) {
                const Doubles value = values[r][c];
                const Doubles combined =
                    chain.brightest ? select(weight < value, value, weight) : weight + value;
                weight = select(valid[r][c], select(started, combined, value), weight);
                started |= valid[r][c];
                count = count + select(valid[r][c], chain.one, chain.zero);
            }
            if (!chain.brightest && C > 1) {
                weight = select(count > chain.one, weight / count, weight);
            }
            // masked_step of masked_stretch.cpp.
            for (std::size_t c = 0; c < C; ++c) {
                const Doubles x = values[r][c];
                const Doubles t = (chain.numerator * x) / (chain.denominator * x - chain.midtone);
                values[r][c] = t + weight * (x - t);
            }
        }
    }
    for (std::size_t r = 0; r < registers<C>; ++r) {
        for (std::size_t c = 0; c < C; ++c) {
            const Floats source = load(sources[c] + r * lanes);
            const Floats rounded = __builtin_convertvector(values[r][c], Floats);
            // NaN samples keep their bits (the value is NaN exactly where the sample is).
            store(targets[c] + r * lanes, select(source == source, rounded, source));
            if (doubles != nullptr) {
                __builtin_memcpy(doubles[c] + r * lanes, &values[r][c], sizeof(Doubles));
            }
        }
    }
}

template <std::size_t C> void steps_of_block(const Chain& chain, const MaskedStepsBlock& block) {
    const float* sources[C];
    float* targets[C];
    double* doubles[C];
    std::size_t i = block.begin;
    for (; i + group<C> <= block.end; i += group<C>) {
        for (std::size_t c = 0; c < C; ++c) {
            sources[c] = block.source + c * block.plane + i;
            targets[c] = block.target + c * block.plane + i;
            doubles[c] = block.values != nullptr ? block.values + c * block.plane + i : nullptr;
        }
        steps_of_group<C>(chain, sources, targets, block.values != nullptr ? doubles : nullptr);
    }
    if (i == block.end) {
        return;
    }
    // The remainder, in a group filled up with NaN.
    float source_part[C][group<C>];
    float target_part[C][group<C>];
    double double_part[C][group<C>];
    const std::size_t rest = block.end - i;
    for (std::size_t c = 0; c < C; ++c) {
        for (std::size_t k = 0; k < group<C>; ++k) {
            source_part[c][k] =
                k < rest ? block.source[c * block.plane + i + k] : __builtin_nanf("");
        }
        sources[c] = source_part[c];
        targets[c] = target_part[c];
        doubles[c] = double_part[c];
    }
    steps_of_group<C>(chain, sources, targets, block.values != nullptr ? doubles : nullptr);
    for (std::size_t c = 0; c < C; ++c) {
        for (std::size_t k = 0; k < rest; ++k) {
            block.target[c * block.plane + i + k] = target_part[c][k];
            if (block.values != nullptr) {
                block.values[c * block.plane + i + k] = double_part[c][k];
            }
        }
    }
}

void masked_steps_lanes(const MaskedStepsBlock& block) {
    const Chain chain{.zero = broadcast(0.0),
                      .one = broadcast(1.0),
                      .black = broadcast(block.black),
                      .scale = broadcast(block.scale),
                      .midtone = broadcast(block.midtone),
                      .numerator = broadcast(block.numerator_factor),
                      .denominator = broadcast(block.denominator_factor),
                      .steps = block.steps,
                      .brightest = block.brightest};
    switch (block.channels) {
    case 1:
        steps_of_block<1>(chain, block);
        break;
    case 2:
        steps_of_block<2>(chain, block);
        break;
    case 3:
        steps_of_block<3>(chain, block);
        break;
    default:
        steps_of_block<4>(chain, block);
        break;
    }
}

} // namespace
} // namespace starbench::detail
