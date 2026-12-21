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

/// What is wrong with the sharpest stars to keep as a window or plan has them (star_fwhm of
/// DefectDetectionOptions): automatic_star_fwhm or a FWHM of at least 0.5 px, as the correction
/// takes it. Empty where it is one of those. Cosmetic Correction, Calibration and Preprocessing
/// refuse to start with it.
[[nodiscard]] QString star_fwhm_problem(double fwhm);

} // namespace starbench::app
