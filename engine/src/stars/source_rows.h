// SPDX-License-Identifier: GPL-3.0-or-later

// Sources in a row across the image: the lights of an aircraft that blinks along its path, or
// pieces of a trail, found as if they were stars.

#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace starbench::detail {

/// The place of a source, in pixels from the top left corner of the image.
struct SourcePlace {
    double x = 0.0;
    double y = 0.0;
};

/// Marks (with 1) the sources that lie in a row: along a straight line, within distance pixels of
/// it, spread over a good part of its length and so many that chance puts them there less than
/// once in ten thousand million lines. sources are sorted by brightness, the brightest first: a
/// row must show among the brightest, since only those move a sum over the light of the stars.
/// The faint sources along a row found are marked as well. Without a row nothing is marked. The
/// work is bounded: it does not grow with the number of sources beyond the thousandth, but for
/// the marking.
[[nodiscard]] std::vector<char> sources_in_rows(std::span<const SourcePlace> sources, double width,
                                                double height, double distance);

} // namespace starbench::detail
