// SPDX-License-Identifier: GPL-3.0-or-later

#include "tutorial_image.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>

namespace starbench::app {

namespace {

constexpr int width = 640;
constexpr int height = 432;

double square(double x) { return x * x; }

// A bright pair with broad wings, and a field of fainter stars.
void star(Image& image, double x, double y, double peak, double radius) {
    const int reach = static_cast<int>(std::ceil(10 * radius));
    for (int j = std::max(0, static_cast<int>(y) - reach);
         j <= std::min(height - 1, static_cast<int>(y) + reach); ++j) {
        for (int i = std::max(0, static_cast<int>(x) - reach);
             i <= std::min(width - 1, static_cast<int>(x) + reach); ++i) {
            const double r2 = (square(i - x) + square(j - y)) / square(radius);
            auto& pixel = image.at(static_cast<std::size_t>(i), static_cast<std::size_t>(j), 0);
            pixel = std::min(1.0F, pixel + static_cast<float>(peak / square(1 + r2)));
        }
    }
}

} // namespace

Image tutorial_image(bool challenge) {
    Image image(width, height, 1);
    std::mt19937 random(challenge ? 117U : 53U);
    const auto unit = [&] { return static_cast<double>(random()) / std::mt19937::max(); };
    auto pixels = image.plane(0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            // A diffuse arc with a rippled rim and a second, fainter filament. The sky noise
            // sets the scale of the display stretch. The arc is barely visible without it.
            const double v = (y - 216.0) / 116.0;
            const double u = ((challenge ? width - x : x) - 365.0) / 150.0;
            const double ripple = 0.035 * std::sin(12 * v + 3 * u) + 0.014 * std::sin(35 * v);
            const double d = std::hypot(u, v) - 1 + ripple;
            const double arc = std::exp(-square(u + 0.86) - 0.44 * square(v));
            const double gas = 0.003 * std::exp(-square(d / 0.28)) +
                               0.006 * std::exp(-square(d / 0.056)) +
                               0.002 * std::exp(-square((d + 0.17 + ripple) / 0.04));
            const double noise = (unit() + unit() + unit() - 1.5) * 0.0016;
            pixels[static_cast<std::size_t>(y * width + x)] =
                static_cast<float>(0.006 + noise + arc * gas);
        }
    }
    for (int i = 0; i < 720; ++i) {
        const double x = unit() * width;
        const double y = unit() * height;
        const double strength = square(square(unit()));
        star(image, x, y, 0.004 + 0.19 * strength, 0.65 + 0.85 * strength);
    }
    star(image, challenge ? 246 : 394, 194, 0.94, 3.2);
    star(image, challenge ? 208 : 432, 217, 0.78, 2.6);
    return image;
}

Image tutorial_exposure(const Image& field, unsigned index, preprocessing::FrameKind kind) {
    using preprocessing::FrameKind;
    std::mt19937 random(241U + index + 100U * static_cast<unsigned>(kind));
    std::normal_distribution<float> noise(0.0F, 1.0F);
    const bool long_exposure = kind == FrameKind::light || kind == FrameKind::dark;
    const bool illuminated = kind == FrameKind::light || kind == FrameKind::flat;
    const float scatter = long_exposure ? 0.0012F : 0.00035F;
    Image frame(field.width(), field.height(), 1);
    for (std::size_t y = 0; y < frame.height(); ++y) {
        const double v = static_cast<double>(y) / static_cast<double>(frame.height()) - 0.5;
        const float bias = 0.01F + 0.00005F * static_cast<float>(y % 24);
        for (std::size_t x = 0; x < frame.width(); ++x) {
            const double u = static_cast<double>(x) / static_cast<double>(frame.width()) - 0.5;
            float sample = bias + scatter * noise(random);
            if (long_exposure) {
                // Dark current and a glow down the right edge, even with the shutter closed.
                sample += 0.001F + 0.004F * static_cast<float>(square(square(u + 0.5)));
            }
            if (illuminated) {
                // Both the sky and the flat lamp pass through the same optics.
                const double vignette = 1.0 - 0.95 * (u * u + v * v);
                const double radius = square((u - 0.23) / 0.055) + square((v + 0.24) / 0.08);
                const double dust = 1.0 - 0.38 * std::exp(-radius);
                const float source =
                    kind == FrameKind::flat
                        ? 0.5F
                        : field.at((x + index) % field.width(), (y + index % 3) % field.height());
                sample += source * static_cast<float>(vignette * dust);
            }
            frame.at(x, y) = std::clamp(sample, 0.0F, 1.0F);
        }
    }
    return frame;
}

} // namespace starbench::app
