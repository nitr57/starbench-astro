// SPDX-License-Identifier: GPL-3.0-or-later

#include "star_field_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>

namespace starbench::test {

namespace {

/// Uniform numbers in (0, 1) from the 32-bit outputs of std::mt19937, the same with every
/// standard library.
double uniform(std::mt19937& generator) {
    return (static_cast<double>(generator()) + 0.5) / 4294967296.0;
}

/// Sub-samples per pixel along each axis for the integral of a profile over the pixel.
constexpr int sub_samples = 5;

} // namespace

std::vector<FieldStar> star_field(std::size_t width, std::size_t height, std::size_t count,
                                  unsigned seed, double margin, double faintest, double brightest) {
    std::mt19937 generator(seed);
    std::vector<FieldStar> stars;
    for (std::size_t i = 0; i < count; ++i) {
        FieldStar star;
        star.x = -margin + uniform(generator) * (static_cast<double>(width) + 2.0 * margin);
        star.y = -margin + uniform(generator) * (static_cast<double>(height) + 2.0 * margin);
        // A power law: the number of stars brighter than F falls as 1 / F.
        star.flux = faintest / (1.0 - uniform(generator) * (1.0 - faintest / brightest));
        stars.push_back(star);
    }
    return stars;
}

Image render_frame(const std::vector<FieldStar>& stars, const FrameSettings& settings) {
    const std::size_t width = settings.width;
    const std::size_t height = settings.height;
    std::vector<double> plane(width * height, 0.0);
    const double fwhm_per_sigma = 2.0 * std::sqrt(2.0 * std::numbers::ln2);
    const double sigma_major = settings.fwhm * std::sqrt(settings.elongation) / fwhm_per_sigma;
    const double sigma_minor = settings.fwhm / std::sqrt(settings.elongation) / fwhm_per_sigma;
    const double cosine = std::cos(settings.angle);
    const double sine = std::sin(settings.angle);
    const double reach = 5.0 * sigma_major;
    const double norm = 1.0 / (2.0 * std::numbers::pi * sigma_major * sigma_minor);
    for (std::size_t s = 0; s < stars.size(); ++s) {
        if (std::find(settings.missing.begin(), settings.missing.end(), s) !=
            settings.missing.end()) {
            continue;
        }
        const auto [cx, cy] = settings.transform(stars[s].x, stars[s].y);
        const double flux = stars[s].flux * settings.exposure;
        const double left = std::max(0.0, std::floor(cx - reach));
        const double right = std::min(static_cast<double>(width) - 1.0, std::floor(cx + reach));
        const double top = std::max(0.0, std::floor(cy - reach));
        const double bottom = std::min(static_cast<double>(height) - 1.0, std::floor(cy + reach));
        for (double py = top; py <= bottom; py += 1.0) {
            for (double px = left; px <= right; px += 1.0) {
                double sum = 0.0;
                for (int sy = 0; sy < sub_samples; ++sy) {
                    for (int sx = 0; sx < sub_samples; ++sx) {
                        const double x = px + (sx + 0.5) / sub_samples - cx;
                        const double y = py + (sy + 0.5) / sub_samples - cy;
                        const double u = x * cosine + y * sine;
                        const double v = -x * sine + y * cosine;
                        sum += std::exp(-0.5 * (u * u / (sigma_major * sigma_major) +
                                                v * v / (sigma_minor * sigma_minor)));
                    }
                }
                plane[static_cast<std::size_t>(py) * width + static_cast<std::size_t>(px)] +=
                    flux * norm * sum / (sub_samples * sub_samples);
            }
        }
    }
    std::mt19937 generator(settings.seed);
    Image image(width, height, 1);
    auto samples = image.plane(0);
    double spare = 0.0;
    bool has_spare = false;
    for (std::size_t i = 0; i < plane.size(); ++i) {
        double normal = 0.0;
        if (has_spare) {
            normal = spare;
            has_spare = false;
        } else {
            const double radius = std::sqrt(-2.0 * std::log(uniform(generator)));
            const double angle = 2.0 * std::numbers::pi * uniform(generator);
            normal = radius * std::cos(angle);
            spare = radius * std::sin(angle);
            has_spare = true;
        }
        const double x = static_cast<double>(i % width) + 0.5;
        const double sky = (settings.sky + settings.gradient * x) * settings.exposure;
        const double value = sky + plane[i] + settings.noise * normal;
        samples[i] = static_cast<float>(std::min(value, settings.white_point));
    }
    for (const auto& [x, y] : settings.hot_pixels) {
        samples[y * width + x] = static_cast<float>(settings.hot_value);
    }
    return image;
}

std::function<std::array<double, 2>(double, double)>
matrix_transform(const std::array<double, 9>& matrix) {
    return [matrix](double x, double y) {
        FrameTransform transform;
        transform.matrix = matrix;
        return transform.apply(x, y);
    };
}

std::array<double, 9> similarity_matrix(std::size_t width, std::size_t height, double degrees,
                                        double scale, double dx, double dy) {
    const double radians = degrees * std::numbers::pi / 180.0;
    const double a = scale * std::cos(radians);
    const double b = scale * std::sin(radians);
    const double cx = static_cast<double>(width) / 2.0;
    const double cy = static_cast<double>(height) / 2.0;
    // x' = c + R S (x - c) + d.
    return {a, -b, cx - a * cx + b * cy + dx, b, a, cy - b * cx - a * cy + dy, 0.0, 0.0, 1.0};
}

TransformedFrame threshold_frame(std::mt19937& generator, double radius) {
    const auto unit = [&generator] { return static_cast<double>(generator()) / 4294967296.0; };
    // Twice or three times these is a whole number or lies halfway between two.
    constexpr std::array<double, 10> widenings{1.0, 1.0,       1.0,  7.0 / 6.0, 1.25,
                                               1.5, 4.0 / 3.0, 1.75, 5.0 / 3.0, 2.0};
    // The middle of the result's middle pixel.
    constexpr double x = 0.5 * static_cast<double>(threshold_side);
    constexpr double y = x;
    const bool slightest = generator() % 4 == 0;
    const double tilt_x = slightest ? 1e-30 : 4e-3 * (unit() - 0.5);
    const double tilt_y = slightest ? 0.0 : 4e-3 * (unit() - 0.5);
    const double w = tilt_x * x + tilt_y * y + 1.0;
    TransformedFrame result;
    result.transform.matrix = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, tilt_x, tilt_y, 1.0};
    const double turn = 2.0 * std::numbers::pi * unit();
    std::array<double, 2> source{};
    std::array<double, 2> widening{};
    for (std::size_t axis = 0; axis < 2; ++axis) {
        source[axis] = 12.0 + 0.5 * static_cast<double>(generator() % 17);
        widening[axis] = widenings[generator() % widenings.size()];
        const double angle = turn + (axis == 0 ? 0.0 : 0.5 * std::numbers::pi);
        // The derivative of the source point (p . (x, y, 1)) / w along the result's axes is
        // (p_x - source tilt_x) / w and (p_y - source tilt_y) / w.
        const double along_x = widening[axis] * std::cos(angle) * w + source[axis] * tilt_x;
        const double along_y = widening[axis] * std::sin(angle) * w + source[axis] * tilt_y;
        result.transform.matrix[3 * axis] = along_x;
        result.transform.matrix[3 * axis + 1] = along_y;
        result.transform.matrix[3 * axis + 2] = source[axis] * w - along_x * x - along_y * y;
    }
    constexpr std::size_t side = 32;
    result.frame = Image(side, side, 1);
    for (std::size_t j = 0; j < side; ++j) {
        for (std::size_t i = 0; i < side; ++i) {
            const double dx = std::abs(static_cast<double>(i) + 0.5 - source[0]) / widening[0];
            const double dy = std::abs(static_cast<double>(j) + 0.5 - source[1]) / widening[1];
            const auto edge = [&](double d) {
                return d > radius - 1e-9 || (d > 0.5 && std::abs(d - std::round(d)) < 1e-9);
            };
            const std::uint32_t level = generator() % 4;
            if ((edge(dx) || edge(dy)) && level != 0) {
                result.frame.at(i, j, 0) = 1.0F;
            } else if (dx < 1.0 && dy < 1.0) {
                result.frame.at(i, j, 0) = level < 2 ? 0.5F : 0.4F;
            } else {
                result.frame.at(i, j, 0) = level == 0 ? 0.1F : 0.0F;
            }
        }
    }
    return result;
}

double largest_difference(const FrameTransform& fitted, const std::array<double, 9>& truth,
                          std::size_t width, std::size_t height) {
    FrameTransform true_transform;
    true_transform.matrix = truth;
    double largest = 0.0;
    for (double y = 0.0; y <= static_cast<double>(height); y += 16.0) {
        for (double x = 0.0; x <= static_cast<double>(width); x += 16.0) {
            const auto a = fitted.apply(x, y);
            const auto b = true_transform.apply(x, y);
            largest = std::max(largest, std::hypot(a[0] - b[0], a[1] - b[1]));
        }
    }
    return largest;
}

} // namespace starbench::test
