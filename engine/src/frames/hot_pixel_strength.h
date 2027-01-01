// SPDX-License-Identifier: GPL-3.0-or-later

// How strong the hot pixels of a master dark are in a light. In master_row_order.cpp, which finds
// the hot pixels for the order of the rows as well.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <optional>
#include <vector>

namespace starbench::detail {

/// A hot pixel of a master dark: its place, and what it stands out by from its neighbours.
struct DarkHotPixel {
    std::size_t x = 0;
    std::size_t y = 0;
    std::size_t channel = 0;
    double residual = 0.0;
};

/// The hot pixels of a master dark that are not near its largest sample, where they may be
/// saturated.
struct DarkHotPixels {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    std::vector<DarkHotPixel> pixels;
    /// Whether there are enough to measure a strength, at least 50.
    bool enough = false;
};

/// Finds them; the same with any number of threads. Throws ProcessCancelled.
[[nodiscard]] DarkHotPixels dark_hot_pixels(const Image& dark, const ExecutionContext& context);

/// How many times as strong the hot pixels of the master dark are in a light, and the standard
/// error.
struct HotPixelStrength {
    double ratio = 1.0;
    double error = 0.0;
};

/// The strength of the hot pixels of the master dark in a light as the camera gave it, both the
/// same way up: the median over the hot pixels of what each stands out by in the light, over what
/// it stands out by in the dark. Each is taken against its neighbours, so neither the bias nor the
/// sky counts. Pixels near the largest sample of the light do not count either. Nothing for images
/// of different sizes or with fewer than 50 such pixels.
[[nodiscard]] std::optional<HotPixelStrength> hot_pixel_strength(const DarkHotPixels& dark,
                                                                 const Image& light);

} // namespace starbench::detail
