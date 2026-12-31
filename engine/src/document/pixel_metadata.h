// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/pixel_metadata.h>
#include <starbench/process.h>

namespace starbench::detail {

/// Only the sky grid, common area and pixel sizes travel with a reframed layer. All other
/// keywords, the display function and the profile still belong to the document.
ImageMetadata pixel_grid(const ImageMetadata& header);
void replace_grid(ImageMetadata& header, const ImageMetadata& grid);
ImageMetadata result_grid(const Process& process, const ImageMetadata& input,
                          const ImageMetadata& result, const Image* source);
ImageMetadata mixed_grid(const Image* below, const ImageMetadata& above, const Image* mask,
                         bool inverted, bool full);

} // namespace starbench::detail
