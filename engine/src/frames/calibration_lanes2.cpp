// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic and the counts of a calibration with two doubles per register, in the vector
// instructions that every processor of the architecture has (SSE2 on x86-64, NEON on AArch64),
// compiled with the engine's own options. See calibration_lanes.h.

#define STARBENCH_CALIBRATION_LANES 2
#include "frames/calibration_lanes.h"

void starbench::detail::calibrate_row_lanes2(const CalibrationRow& row, CalibrationCounts& counts) {
    calibrate_row_lanes(row, counts);
}

void starbench::detail::count_block_lanes2(const CountedSamples& samples, SampleCounts& counts) {
    count_block_lanes(samples, counts);
}
