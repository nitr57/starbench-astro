// SPDX-License-Identifier: GPL-3.0-or-later

// A synthetic image of round Gaussian stars for the tests of the windows and tools that measure
// stars: stars on a jittered grid, so that every zone has some, with fluxes that repeat in a
// fixed pattern, on a sky of 0.1 with a little deterministic noise. The FWHM grows from the
// left to the right edge by tilt pixels.

#pragma once

#include <starbench/image.h>

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace starbench::app::test {

inline Image star_image(std::size_t width = 480, std::size_t height = 360, double fwhm = 3.0,
                        double tilt = 0.0) {
    Image image(width, height, 1);
    std::uint32_t state = 12345U;
    const auto random = [&state] {
        state = state * 1664525U + 1013904223U;
        return static_cast<double>(state >> 8U) / static_cast<double>(1U << 24U);
    };
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            image.at(x, y, 0) = static_cast<float>(0.1 + 0.002 * (random() - 0.5) * 3.4);
        }
    }
    constexpr double spacing = 24.0;
    const auto columns = static_cast<std::size_t>(static_cast<double>(width) / spacing);
    const auto rows = static_cast<std::size_t>(static_cast<double>(height) / spacing);
    for (std::size_t j = 0; j < rows; ++j) {
        for (std::size_t i = 0; i < columns; ++i) {
            const double cx = (static_cast<double>(i) + 0.5 + 0.4 * (random() - 0.5)) * spacing;
            const double cy = (static_cast<double>(j) + 0.5 + 0.4 * (random() - 0.5)) * spacing;
            const double size = fwhm + tilt * cx / static_cast<double>(width);
            const double sigma = size / (2.0 * std::sqrt(2.0 * std::log(2.0)));
            const double amplitude = 0.05 + 0.1 * static_cast<double>((i * 7 + j * 3) % 5);
            const double reach = 4.0 * size;
            for (double y = std::floor(cy - reach); y <= cy + reach; y += 1.0) {
                for (double x = std::floor(cx - reach); x <= cx + reach; x += 1.0) {
                    if (x < 0.0 || y < 0.0 || x >= static_cast<double>(width) ||
                        y >= static_cast<double>(height)) {
                        continue;
                    }
                    const double dx = x + 0.5 - cx;
                    const double dy = y + 0.5 - cy;
                    image.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), 0) +=
                        static_cast<float>(amplitude *
                                           std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma)));
                }
            }
        }
    }
    return image;
}

} // namespace starbench::app::test
