// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of masked_stretch with eight doubles per register: compiled with AVX-512F
// (engine/CMakeLists.txt) and called only on processors that have it. See masked_steps_lanes.h.

#define STARBENCH_MASKED_LANES 8
#include "processes/masked_steps_lanes.h"

void starbench::detail::masked_steps_avx512(const MaskedStepsBlock& block) {
    masked_steps_lanes(block);
}
