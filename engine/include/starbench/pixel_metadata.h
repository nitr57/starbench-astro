// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/image.h>

namespace starbench {

/// Combine the document header with the astrometry of a render or pixel layer.
/// Normally pixels carry no keywords. A reframed layer can have its own sky grid.
[[nodiscard]] ImageMetadata metadata_for_pixels(const Image& pixels, const ImageMetadata& document);

} // namespace starbench
