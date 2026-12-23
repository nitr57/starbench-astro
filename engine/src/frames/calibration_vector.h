// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic of a calibration (calibration.cpp) on the CPU for several samples side by side,
// in the vector registers of the processor: the declarations shared by calibration.cpp, which
// chooses among the instruction sets at run time (CalibrationLanes), and the files that compile
// calibration_lanes.h for one instruction set each. This header holds plain declarations only,
// so that those files, compiled for instruction sets that not every processor has, share no
// inline function with the rest of the engine.

#pragma once

#include <cstddef>
#include <cstdint>

namespace starbench::detail {

/// The samples of one row of one channel of a light through the arithmetic of a calibration, in
/// double precision and in this order: multiplied by sample_scale (if scale_samples), less
/// light_offset, less the bias minus its pedestal (if subtract_bias), less dark_scale times the
/// dark minus its pedestal (and minus the bias less its pedestal if dark_minus_bias; dark null
/// without a dark), divided by the flat over its mean (flat null without a flat; mean_even in the
/// even columns of the frame, mean_odd in the odd ones; a quotient below minimum_flat or not
/// finite makes the result NaN), plus literal_pedestal, limited to 0 to 1 unless NaN (if clip),
/// rounded to float; NaN where the result before the limit is infinite as a float.
struct CalibrationRow {
    const float* input;
    /// May be input.
    float* output;
    /// Read if subtract_bias or dark_minus_bias.
    const float* bias;
    const float* dark;
    const float* flat;
    /// Samples of the row from the pointers on; the first lies in an even column.
    std::size_t count;
    double mean_even;
    double mean_odd;
    double sample_scale;
    double light_offset;
    double bias_pedestal;
    double dark_pedestal;
    double dark_scale;
    double minimum_flat;
    double literal_pedestal;
    /// With count_results, the results (before they are limited) below these are counted.
    double lower[2];
    bool scale_samples;
    bool subtract_bias;
    bool dark_minus_bias;
    bool clip;
    bool count_results;
};

/// Counts of samples, in double precision: the finite ones, among them those other than 0, below
/// each lower limit and above each upper limit. Added to by every call.
struct SampleCounts {
    std::uint64_t finite;
    std::uint64_t nonzero;
    std::uint64_t below[2];
    std::uint64_t above[4];
};

/// What a CalibrationRow adds to: the finite results (before they are limited) among them those
/// below each lower limit, if count_results, and the samples without a usable flat.
struct CalibrationCounts {
    std::uint64_t finite;
    std::uint64_t below[2];
    std::uint64_t missing;
};

/// Samples to count for SampleCounts and the limits.
struct CountedSamples {
    const float* samples;
    std::size_t count;
    double lower[2];
    double upper[4];
};

/// The ways the CPU computes the arithmetic and the counts: sample after sample (scalar, in
/// calibration.cpp), or several side by side, two per register in the vector instructions every
/// processor of the architecture has (SSE2 on x86-64, NEON on AArch64), four with AVX2. All give
/// the same bits.
enum class CalibrationLanes {
    scalar,
    lanes2,
    avx2,
};

/// Whether this build offers the path on this processor.
[[nodiscard]] bool calibration_lanes_available(CalibrationLanes path) noexcept;

/// The path of the arithmetic: the fastest available, or the one set by use_calibration_lanes.
[[nodiscard]] CalibrationLanes calibration_lanes() noexcept;

/// For tests: the arithmetic takes this path (one that is available) until it is called again;
/// with fastest true, the fastest again. Not for use while a calibration runs.
void use_calibration_lanes(CalibrationLanes path, bool fastest = false) noexcept;

/// The row along the path (scalar for a path this build lacks).
void calibrate_row(CalibrationLanes path, const CalibrationRow& row, CalibrationCounts& counts);

/// The counts of the samples along the path.
void count_block(CalibrationLanes path, const CountedSamples& samples, SampleCounts& counts);

/// The vector paths, for rows and samples whose count is a multiple of the lanes. Defined where
/// the compiler has vector extensions on x86-64 or AArch64 (STARBENCH_CALIBRATION_LANES2), and on
/// x86-64 with AVX2 (STARBENCH_CALIBRATION_AVX2).
void calibrate_row_lanes2(const CalibrationRow& row, CalibrationCounts& counts);
void calibrate_row_avx2(const CalibrationRow& row, CalibrationCounts& counts);
void count_block_lanes2(const CountedSamples& samples, SampleCounts& counts);
void count_block_avx2(const CountedSamples& samples, SampleCounts& counts);

} // namespace starbench::detail
