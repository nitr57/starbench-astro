// SPDX-License-Identifier: GPL-3.0-or-later

// What the adaptive histogram equalisation (adaptive_histogram_equalisation.cpp) shares with its
// tests: the region size of Region Automatic, which a test cannot reach at its upper limit with
// an image, since that needs a shorter side of 32 752 pixels.

#pragma once

#include <algorithm>
#include <cstddef>

namespace starbench::detail {

/// The region size of Region Automatic for an image with this shorter side: one eighth of it,
/// rounded to the nearest multiple of 4 (halves upwards), kept within 64 .. 4096.
[[nodiscard]] constexpr std::size_t automatic_equalisation_region(std::size_t shorter_side) {
    const std::size_t rounded = 4 * ((shorter_side + 16) / 32);
    return std::clamp<std::size_t>(rounded, 64, 4096);
}

} // namespace starbench::detail
