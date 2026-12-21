// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>
#include <starbench/preprocessing_frames.h>

namespace starbench::app {

/// A linear, monochrome practice field. The independent exercise has a different orientation
/// and different stars. Both fields are repeatable and have no source file or metadata.
[[nodiscard]] Image tutorial_image(bool challenge);

/// One of the simulated exposures in the stacking exercise. The sensor and optical
/// patterns are fixed across the set, while the sky shifts between lights.
[[nodiscard]] Image tutorial_exposure(const Image& field, unsigned index,
                                      preprocessing::FrameKind kind);

} // namespace starbench::app
