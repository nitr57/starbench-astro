// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of masked_stretch with four doubles per register: compiled with AVX2
// (engine/CMakeLists.txt) and called only on processors that have it. See masked_steps_lanes.h.

#define STARBENCH_MASKED_LANES 4
#include "processes/masked_steps_lanes.h"

void starbench::detail::masked_steps_avx2(const MaskedStepsBlock& block) {
    masked_steps_lanes(block);
}
