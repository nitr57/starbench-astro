// SPDX-License-Identifier: GPL-3.0-or-later

// A place in calibrate_frames (starbench/calibration.h) for the tests of what appears in the
// output folder while a light is calibrated: after the light was looked at and calibrated, just
// before its result is written.

#pragma once

#include <filesystem>
#include <functional>

namespace starbench::detail {

/// Sets what calibrate_frames calls with the path of each result just before it writes it, on
/// the thread that calibrated the light; empty (the default) for nothing. Set it while no
/// calibration runs.
void set_calibration_result_hook(std::function<void(const std::filesystem::path&)> hook);

} // namespace starbench::detail
