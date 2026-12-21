// SPDX-License-Identifier: GPL-3.0-or-later

// The judging of drizzle samples with two doubles per register, in the vector instructions that
// every processor of the architecture has (SSE2 on x86-64, NEON on AArch64), compiled with the
// engine's own options. See drizzle_lanes.h.

#define STARBENCH_BLOT_LANES 2
#include "frames/drizzle_lanes.h"

void starbench::detail::judge_blots_lanes2(const BlotSamples& samples) {
    judge_blots_lanes(samples);
}
