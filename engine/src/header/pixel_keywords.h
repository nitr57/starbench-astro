// SPDX-License-Identifier: GPL-3.0-or-later

// The keywords of the pixel size (XPIXSZ, YPIXSZ, PIXSIZE1, PIXSIZE2) and of the pixel scale
// (PIXSCALE, SCALE) of an image whose pixels are replaced by square ones of another size.

#pragma once

#include <starbench/image.h>

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <variant>

namespace starbench::detail {

/// Multiplies a numeric keyword by the factor; text and other values stay.
inline void scale_keyword(HeaderKeyword& keyword, double factor) {
    if (auto* real = std::get_if<double>(&keyword.value)) {
        *real *= factor;
    } else if (auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
        keyword.value = static_cast<double>(*integer) * factor;
    }
}

/// The pixel size and pixel scale keywords of an image whose pixels became factor times as large
/// on the sky. Of several records of a name the last one is changed.
inline void scale_pixel_keywords(ImageMetadata& metadata, double factor) {
    for (const std::string_view name :
         {"XPIXSZ", "YPIXSZ", "PIXSIZE1", "PIXSIZE2", "PIXSCALE", "SCALE"}) {
        const auto keyword =
            std::find_if(metadata.keywords.rbegin(), metadata.keywords.rend(),
                         [&](const HeaderKeyword& candidate) { return candidate.name == name; });
        if (keyword != metadata.keywords.rend()) {
            scale_keyword(*keyword, factor);
        }
    }
}

} // namespace starbench::detail
