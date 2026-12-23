// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic and the counts of a calibration for STARBENCH_CALIBRATION_LANES samples side by
// side, in the vector extensions of GCC and Clang (vector_size): included by exactly one file per
// instruction set (calibration_lanes2.cpp, calibration_avx2.cpp), which defines
// STARBENCH_CALIBRATION_LANES and is compiled for that instruction set. Everything here has
// internal linkage and calls no function of the standard library, for the reason
// processes/masked_steps_lanes.h gives.
//
// Each lane computes what the scalar code of calibration.cpp computes for one sample
// (CalibrationRow, SampleCounts): the same operations of IEEE 754 on the same doubles in the same
// order, each rounded to nearest; the vector instructions round as the scalar ones and treat NaN
// as they do, and the engine is compiled without fusing a product and a sum
// (cmake/StarbenchFloatingPoint.cmake). Where the scalar code takes one way or the other, a lane
// computes both and selects bit for bit: a sample without a usable flat is divided as well, and
// its result replaced by the NaN the scalar code writes, as is one that is infinite as a float;
// the limit to 0 to 1 selects 0, 1 or the value as std::clamp does (-0 stays -0); the counts are
// sums of whole numbers per lane, which no order changes. Groups of lanes start at even samples, so
// that the means of the flat alternate in the lanes as they do in the columns.

#include "frames/calibration_vector.h"

#include <cstddef>
#include <cstdint>

#ifndef STARBENCH_CALIBRATION_LANES
#error "define STARBENCH_CALIBRATION_LANES before including calibration_lanes.h"
#endif

namespace starbench::detail {
namespace {

constexpr std::size_t lanes = STARBENCH_CALIBRATION_LANES;
static_assert(lanes % 2 == 0, "groups must start at even samples");

using Doubles = double __attribute__((vector_size(lanes * sizeof(double))));
using Floats = float __attribute__((vector_size(lanes * sizeof(float))));
/// The result of comparing Doubles: every bit of a lane set where true.
using Mask = decltype(Doubles{} < Doubles{});
using FloatMask = decltype(Floats{} < Floats{});
/// Whole numbers of a lane's counts.
using Counts = Mask;

Doubles broadcast(double value) {
    Doubles result;
    for (std::size_t i = 0; i < lanes; ++i) {
        result[i] = value;
    }
    return result;
}

/// The samples as doubles.
Doubles load(const float* samples) {
    Floats result;
    __builtin_memcpy(&result, samples, sizeof(result));
    return __builtin_convertvector(result, Doubles);
}

void store(float* samples, Floats values) { __builtin_memcpy(samples, &values, sizeof(values)); }

/// a where the mask is set, b elsewhere, bit for bit.
Doubles select(Mask mask, Doubles a, Doubles b) {
    return reinterpret_cast<Doubles>((mask & reinterpret_cast<Mask>(a)) |
                                     (~mask & reinterpret_cast<Mask>(b)));
}

Floats select(FloatMask mask, Floats a, Floats b) {
    return reinterpret_cast<Floats>((mask & reinterpret_cast<FloatMask>(a)) |
                                    (~mask & reinterpret_cast<FloatMask>(b)));
}

/// Where the value is finite (std::isfinite): its magnitude below infinity.
Mask finite(Doubles value) {
    const Mask sign = reinterpret_cast<Mask>(broadcast(-0.0));
    const Doubles magnitude = reinterpret_cast<Doubles>(reinterpret_cast<Mask>(value) & ~sign);
    return magnitude < broadcast(__builtin_inf());
}

/// Where the value is infinite (std::isinf), as a mask of floats.
FloatMask infinite(Doubles value) {
    const Doubles infinity = broadcast(__builtin_inf());
    return __builtin_convertvector((value == infinity) | (value == -infinity), FloatMask);
}

/// The sum of the lanes of a count; a true lane of a mask is -1.
std::uint64_t total(Counts counts) {
    std::int64_t sum = 0;
    for (std::size_t i = 0; i < lanes; ++i) {
        sum -= counts[i];
    }
    return static_cast<std::uint64_t>(sum);
}

void calibrate_row_lanes(const CalibrationRow& row, CalibrationCounts& counts) {
    const Doubles sample_scale = broadcast(row.sample_scale);
    const Doubles light_offset = broadcast(row.light_offset);
    const Doubles bias_pedestal = broadcast(row.bias_pedestal);
    const Doubles dark_pedestal = broadcast(row.dark_pedestal);
    const Doubles dark_scale = broadcast(row.dark_scale);
    const Doubles minimum_flat = broadcast(row.minimum_flat);
    const Doubles literal_pedestal = broadcast(row.literal_pedestal);
    const Doubles lower0 = broadcast(row.lower[0]);
    const Doubles lower1 = broadcast(row.lower[1]);
    const Doubles zero = broadcast(0.0);
    const Doubles one = broadcast(1.0);
    Doubles means;
    for (std::size_t i = 0; i < lanes; ++i) {
        means[i] = i % 2 == 0 ? row.mean_even : row.mean_odd;
    }
    Floats nan;
    for (std::size_t i = 0; i < lanes; ++i) {
        nan[i] = __builtin_nanf("");
    }
    Counts finite_results{};
    Counts below0{};
    Counts below1{};
    Counts missing{};
    for (std::size_t x = 0; x + lanes <= row.count; x += lanes) {
        Doubles value = load(row.input + x);
        if (row.scale_samples) {
            value *= sample_scale;
        }
        value -= light_offset;
        if (row.subtract_bias) {
            value -= load(row.bias + x) - bias_pedestal;
        }
        if (row.dark != nullptr) {
            Doubles current = load(row.dark + x) - dark_pedestal;
            if (row.dark_minus_bias) {
                current -= load(row.bias + x) - bias_pedestal;
            }
            value -= dark_scale * current;
        }
        Mask unusable{};
        if (row.flat != nullptr) {
            const Doubles flat_value = load(row.flat + x) / means;
            unusable = ~((flat_value >= minimum_flat) & finite(flat_value));
            value /= flat_value;
            missing += unusable;
        }
        value += literal_pedestal;
        const Floats unclipped = __builtin_convertvector(value, Floats);
        Doubles result = value;
        if (row.clip) {
            const Doubles limited = select(one < value, one, select(value < zero, zero, value));
            result = select(value == value, limited, value);
        }
        const Doubles counted = __builtin_convertvector(unclipped, Doubles);
        const FloatMask without_value =
            __builtin_convertvector(unusable, FloatMask) | infinite(counted);
        store(row.output + x, select(without_value, nan, __builtin_convertvector(result, Floats)));
        if (row.count_results) {
            const Mask kept = finite(counted) & ~unusable;
            finite_results += kept;
            below0 += kept & (counted < lower0);
            below1 += kept & (counted < lower1);
        }
    }
    counts.finite += total(finite_results);
    counts.below[0] += total(below0);
    counts.below[1] += total(below1);
    counts.missing += total(missing);
}

void count_block_lanes(const CountedSamples& samples, SampleCounts& counts) {
    const Doubles zero = broadcast(0.0);
    Doubles lower[2];
    Doubles upper[4];
    for (std::size_t k = 0; k < 2; ++k) {
        lower[k] = broadcast(samples.lower[k]);
    }
    for (std::size_t k = 0; k < 4; ++k) {
        upper[k] = broadcast(samples.upper[k]);
    }
    Counts finite_samples{};
    Counts nonzero{};
    Counts below[2]{};
    Counts above[4]{};
    for (std::size_t i = 0; i + lanes <= samples.count; i += lanes) {
        const Doubles value = load(samples.samples + i);
        const Mask kept = finite(value);
        finite_samples += kept;
        nonzero += kept & (value != zero);
        for (std::size_t k = 0; k < 2; ++k) {
            below[k] += kept & (value < lower[k]);
        }
        for (std::size_t k = 0; k < 4; ++k) {
            above[k] += kept & (value > upper[k]);
        }
    }
    counts.finite += total(finite_samples);
    counts.nonzero += total(nonzero);
    for (std::size_t k = 0; k < 2; ++k) {
        counts.below[k] += total(below[k]);
    }
    for (std::size_t k = 0; k < 4; ++k) {
        counts.above[k] += total(above[k]);
    }
}

} // namespace
} // namespace starbench::detail
