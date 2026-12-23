// SPDX-License-Identifier: GPL-3.0-or-later

// The sharpest stars that the correction of defective pixels kept in a frame and how they were
// chosen (StarWidth, starbench/defects.h), in the user's language: for the rows and reports of
// Cosmetic Correction, Calibration and Preprocessing.

#pragma once

#include <starbench/defects.h>

#include <QString>

namespace starbench::app {

/// The width and how it was chosen, such as "1.21 px, 0.8 × the 1.51 px measured on 143 stars";
/// empty where none was chosen (StarWidthSource::none).
[[nodiscard]] QString star_width_message(const StarWidth& width);

/// For a width set by hand above the one the stars measure: that the cores of sharp stars may be
/// taken for defects. Empty otherwise.
[[nodiscard]] QString star_width_warning(const StarWidth& width);

} // namespace starbench::app
