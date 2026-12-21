// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of masked_stretch with two doubles per register, in the vector instructions that every
// processor of the architecture has (SSE2 on x86-64, NEON on AArch64), compiled with the engine's
// own options. See masked_steps_lanes.h.

#define STARBENCH_MASKED_LANES 2
#include "processes/masked_steps_lanes.h"

void starbench::detail::masked_steps_lanes2(const MaskedStepsBlock& block) {
    masked_steps_lanes(block);
}
