// SPDX-License-Identifier: GPL-3.0-or-later

#include "star_psf_support.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <random>
#include <span>

namespace starbench::test {

namespace {

double uniform(std::mt19937& generator) {
    return (static_cast<double>(generator()) + 0.5) / 4294967296.0;
}

/// Sub-samples per pixel along each axis within near_widths FWHM of the centre; one sample
/// beyond, where the profile hardly changes within a pixel.
constexpr int sub_samples = 5;
constexpr double near_widths = 2.0;

} // namespace

std::array<double, 2> field_position(double x, double y, std::size_t width, std::size_t height) {
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    const double half_diagonal = 0.5 * std::hypot(w, h);
    return {(x - 0.5 * w) / half_diagonal, (y - 0.5 * h) / half_diagonal};
}

double moffat_hfd(double fwhm, double beta) {
    const double alpha = fwhm / (2.0 * std::sqrt(std::exp2(1.0 / beta) - 1.0));
    return 2.0 * alpha * std::sqrt(std::exp2(1.0 / (beta - 1.0)) - 1.0);
}

Image render_profile_field(const std::vector<FieldStar>& stars,
                           const ProfileFieldSettings& settings) {
    const std::size_t width = settings.width;
    const std::size_t height = settings.height;
    std::vector<double> plane(width * height, 0.0);
    const double fwhm_per_sigma = 2.0 * std::sqrt(2.0 * std::numbers::ln2);
    for (const FieldStar& star : stars) {
        const ProfileAt profile = settings.profile(star.x, star.y);
        const double major = profile.fwhm * std::sqrt(profile.elongation);
        const double minor = profile.fwhm / std::sqrt(profile.elongation);
        // Widths along the axes: sigma of the Gaussian, alpha of the Moffat profile.
        double scale_major = 0.0;
        double scale_minor = 0.0;
        double norm = 0.0;
        if (settings.moffat) {
            const double factor = 2.0 * std::sqrt(std::exp2(1.0 / settings.beta) - 1.0);
            scale_major = major / factor;
            scale_minor = minor / factor;
            norm = (settings.beta - 1.0) / (std::numbers::pi * scale_major * scale_minor);
        } else {
            scale_major = major / fwhm_per_sigma;
            scale_minor = minor / fwhm_per_sigma;
            norm = 1.0 / (2.0 * std::numbers::pi * scale_major * scale_minor);
        }
        const double cosine = std::cos(profile.angle);
        const double sine = std::sin(profile.angle);
        const double reach = (settings.moffat ? 5.0 : 3.0) * major;
        const double near = near_widths * major;
        const auto value = [&](double x, double y) {
            const double u = (x * cosine + y * sine) / scale_major;
            const double v = (-x * sine + y * cosine) / scale_minor;
            return settings.moffat ? std::pow(1.0 + u * u + v * v, -settings.beta)
                                   : std::exp(-0.5 * (u * u + v * v));
        };
        const double left = std::max(0.0, std::floor(star.x - reach));
        const double right = std::min(static_cast<double>(width) - 1.0, std::floor(star.x + reach));
        const double top = std::max(0.0, std::floor(star.y - reach));
        const double bottom =
            std::min(static_cast<double>(height) - 1.0, std::floor(star.y + reach));
        for (double py = top; py <= bottom; py += 1.0) {
            for (double px = left; px <= right; px += 1.0) {
                const double dx = px + 0.5 - star.x;
                const double dy = py + 0.5 - star.y;
                double mean = 0.0;
                if (dx * dx + dy * dy > near * near) {
                    mean = value(dx, dy);
                } else {
                    double sum = 0.0;
                    for (int sy = 0; sy < sub_samples; ++sy) {
                        for (int sx = 0; sx < sub_samples; ++sx) {
                            sum += value(px + (sx + 0.5) / sub_samples - star.x,
                                         py + (sy + 0.5) / sub_samples - star.y);
                        }
                    }
                    mean = sum / (sub_samples * sub_samples);
                }
                plane[static_cast<std::size_t>(py) * width + static_cast<std::size_t>(px)] +=
                    star.flux * norm * mean;
            }
        }
    }
    if (settings.object_flux > 0.0) {
        // An exponential disc: flux / (2 pi s^2 q) exp(-r / s), r the elliptical radius.
        const double s = settings.object_scale;
        const double q = settings.object_ratio;
        const double norm = settings.object_flux / (2.0 * std::numbers::pi * s * s * q);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double dx = static_cast<double>(x) + 0.5 - settings.object_x;
                const double dy = (static_cast<double>(y) + 0.5 - settings.object_y) / q;
                const double r = std::hypot(dx, dy);
                if (r < 12.0 * s) {
                    plane[y * width + x] += norm * std::exp(-r / s);
                }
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
        const double value = settings.sky + plane[i] + settings.noise * normal;
        samples[i] = static_cast<float>(std::min(value, settings.white_point));
    }
    for (const auto& [x, y] : settings.hot_pixels) {
        samples[y * width + x] = static_cast<float>(settings.hot_value);
    }
    return image;
}

void add_sky_slope(Image& image, double rise) {
    const std::size_t width = image.width();
    const std::span<float> samples = image.plane(0);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            samples[y * width + x] += static_cast<float>(
                rise * (0.6 * static_cast<double>(x) + 0.4 * static_cast<double>(y)) /
                static_cast<double>(width));
        }
    }
}

} // namespace starbench::test
