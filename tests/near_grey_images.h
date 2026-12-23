// SPDX-License-Identifier: GPL-3.0-or-later

// Made-up images with pixels close to grey, for the tests of dynamic_range_compression with
// preserve_hue on the CPU and on the GPU.

#pragma once

#include <starbench/image.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <random>

namespace starbench::test {

/// How far the brightest and the darkest sample of the pixels of off_grey_pixels lie apart: from
/// one step of a 16-bit image over one of an 8-bit image to a clear colour.
inline constexpr std::array<float, 9> off_grey_ranges{
    1.0F / 65535.0F,  4.0F / 65535.0F, 16.0F / 65535.0F,
    64.0F / 65535.0F, 0.002F,          0.003F,
    1.0F / 255.0F,    0.01F,           0.02F};

/// 96 x 80 pixels, coloured blobs on a dark sky. Every fourth pixel of every fourth row is nearly
/// grey: its red is off_grey_ranges[n % 9] above its blue, its green in between, n the number of
/// the pixel among these.
inline Image off_grey_pixels() {
    Image image(96, 80, 3);
    std::mt19937 generator(23);
    std::uniform_real_distribution<float> level(0.1F, 0.9F);
    std::uniform_real_distribution<float> place(0.0F, 1.0F);
    const auto blob = [](double x, double y, double cx, double cy, double s) {
        return std::exp(-0.5 * ((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (s * s));
    };
    std::size_t number = 0;
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const auto fx = static_cast<double>(x);
            const auto fy = static_cast<double>(y);
            image.at(x, y, 0) = static_cast<float>(0.1 + 0.8 * blob(fx, fy, 25.0, 30.0, 12.0));
            image.at(x, y, 1) = static_cast<float>(0.1 + 0.7 * blob(fx, fy, 60.0, 25.0, 10.0));
            image.at(x, y, 2) = static_cast<float>(0.1 + 0.8 * blob(fx, fy, 50.0, 58.0, 14.0));
            if (x % 4 == 0 && y % 4 == 0) {
                const float range = off_grey_ranges[number++ % off_grey_ranges.size()];
                const float blue = level(generator);
                image.at(x, y, 0) = blue + range;
                image.at(x, y, 1) = blue + range * place(generator);
                image.at(x, y, 2) = blue;
            }
        }
    }
    return image;
}

/// Whether a pixel of near_grey_core belongs to its core.
inline bool in_near_grey_core(std::size_t x, std::size_t y) {
    const double dx = static_cast<double>(x) - 48.0;
    const double dy = static_cast<double>(y) - 48.0;
    return dx * dx + dy * dy <= 14.0 * 14.0;
}

/// 96 x 96 pixels, a bright core on coloured surroundings. The core is grey but for noise: each
/// sample lies zero, one or two steps of a 16-bit image above 0.97.
inline Image near_grey_core() {
    Image image(96, 96, 3);
    std::mt19937 generator(29);
    std::uniform_int_distribution<int> steps(0, 2);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double dx = static_cast<double>(x) - 48.0;
            const double dy = static_cast<double>(y) - 48.0;
            const double glow = std::exp(-(dx * dx + dy * dy) / (2.0 * 22.0 * 22.0));
            const std::array<double, 3> colour{0.7, 0.45, 0.2};
            for (std::size_t c = 0; c < 3; ++c) {
                image.at(x, y, c) = in_near_grey_core(x, y)
                                        ? 0.97F + static_cast<float>(steps(generator)) / 65535.0F
                                        : static_cast<float>(0.1 + colour[c] * glow);
            }
        }
    }
    return image;
}

} // namespace starbench::test
