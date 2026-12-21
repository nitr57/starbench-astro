// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic and the counts of a calibration with four doubles per register: compiled with
// AVX2 (engine/CMakeLists.txt) and called only on processors that have it. See
// calibration_lanes.h.

#define STARBENCH_CALIBRATION_LANES 4
#include "frames/calibration_lanes.h"

void starbench::detail::calibrate_row_avx2(const CalibrationRow& row, CalibrationCounts& counts) {
    calibrate_row_lanes(row, counts);
}

void starbench::detail::count_block_avx2(const CountedSamples& samples, SampleCounts& counts) {
    count_block_lanes(samples, counts);
}
