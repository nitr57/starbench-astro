// SPDX-License-Identifier: GPL-3.0-or-later

#include "document/pixel_metadata.h"

#include <starbench/common_area.h>
#include <starbench/world_coordinates.h>

#include <algorithm>

namespace starbench {
namespace {

bool grid_keyword(const HeaderKeyword& key) {
    const auto& name = key.name;
    return is_world_coordinate_keyword(name) || is_common_area_keyword(name) || name == "XPIXSZ" ||
           name == "YPIXSZ" || name == "PIXSIZE1" || name == "PIXSIZE2" || name == "PIXSCALE" ||
           name == "SCALE";
}

} // namespace

ImageMetadata metadata_for_pixels(const Image& pixels, const ImageMetadata& document) {
    ImageMetadata result = document;
    if (!pixels.metadata().keywords.empty()) {
        detail::replace_grid(result, pixels.metadata());
    }
    return result;
}

void detail::replace_grid(ImageMetadata& header, const ImageMetadata& grid) {
    std::erase_if(header.keywords, grid_keyword);
    header.keywords.insert(header.keywords.end(), grid.keywords.begin(), grid.keywords.end());
}

ImageMetadata detail::pixel_grid(const ImageMetadata& header) {
    ImageMetadata result;
    std::ranges::copy_if(header.keywords, std::back_inserter(result.keywords), grid_keyword);
    return result;
}

ImageMetadata detail::result_grid(const Process& process, const ImageMetadata& input,
                                  const ImageMetadata& result, const Image* source) {
    if (process.declaration().identifier == "annotate") {
        auto grid = pixel_grid(result);
        if (grid != pixel_grid(input)) {
            return grid;
        }
    }
    return source ? source->metadata() : ImageMetadata{};
}

ImageMetadata detail::mixed_grid(const Image* below, const ImageMetadata& above, const Image* mask,
                                 bool inverted, bool full) {
    const ImageMetadata original = below ? below->metadata() : ImageMetadata{};
    if (original == above) {
        return above;
    }
    if (mask && std::ranges::all_of(mask->samples(),
                                    [inverted](float v) { return v == (inverted ? 1.F : 0.F); })) {
        return original;
    }
    if (!below) {
        return above;
    }
    if (full && (!mask || std::ranges::all_of(mask->samples(), [inverted](float v) {
            return v == (inverted ? 0.F : 1.F);
        }))) {
        return above;
    }
    // A non-empty override distinguishes a blend without a single solution from
    // ordinary pixels inheriting the document's solution.
    ImageMetadata mixed;
    mixed.keywords.push_back({"HISTORY", {}, "Combined pixels from different sky grids."});
    return mixed;
}

} // namespace starbench
