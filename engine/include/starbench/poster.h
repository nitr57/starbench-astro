// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/annotation.h>

namespace starbench {

class ParameterSet;

/// The opening between the margins, in output pixels. The picture's centre here is the
/// source pixel under the middle of that opening. Zoom is output pixels per source pixel.
struct PosterView {
    PixelPosition middle;
    double width = 0.0;
    double height = 0.0;
    PixelPosition centre;
    double zoom = 1.0;
    /// The photograph in source pixels, excluding any plain border.
    PixelPosition top_left;
    PixelPosition bottom_right;
};

/// The geometry for dragging and zooming a Poster, without rendering it. The document
/// supplies the header separately from the input pixels. Nothing for a picture too small
/// for the margins or without a solution. Pass the field objects in the parameters.
[[nodiscard]] std::optional<PosterView>
poster_view(const Image& input, const ImageMetadata& metadata, const ParameterSet& parameters);

} // namespace starbench
