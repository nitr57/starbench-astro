// SPDX-License-Identifier: GPL-3.0-or-later

// Which way up a master dark lies (frames/master_row_order.h).
//
// A hot pixel stands out from its neighbours at the same place of the sensor in the dark and in the
// light. So each hot pixel of the dark is looked up in the light twice, at its place and at the
// place in the mirrored row, each time as the difference from the median of its neighbours. In the
// right order the difference at the place itself is the larger one of the two; in a light that
// shows no hot pixels each is the larger one as often as the other. That is the sign test for
// paired samples (W. J. Dixon and A. M. Mood, "The statistical sign test", Journal of the American
// Statistical Association 41 (1946), 557-566): of n pairs that differ, n+ in favour of one order
// and n- of the other, (n+ - n-) / sqrt(n) has the mean 0 and the standard deviation 1 where the
// order makes no difference. The limits are Starbench's choice.

#include "frames/master_row_order.h"

#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <vector>

#include "frames/hot_pixel_strength.h"

namespace starbench::detail {

namespace {

/// Hot pixels stand out from their neighbours by more than this many robust standard deviations.
constexpr double hot_deviations = 10.0;
/// The strongest hot pixels looked up, at most, and the fewest that decide.
constexpr std::size_t most_hot_pixels = 4096;
constexpr std::size_t fewest_hot_pixels = 50;
/// The sign test decides from this many standard deviations: by chance once in 500 million.
constexpr double clear_deviations = 6.0;
/// The neighbours: 2 pixels away, so that in a raw colour frame they have the pixel's own colour.
constexpr std::ptrdiff_t step = 2;
constexpr std::size_t fewest_neighbours = 3;
constexpr std::size_t rows_at_once = 64;
/// Samples above this share of the way from the middle one of their image to the largest may be
/// saturated.
constexpr double saturated_share = 0.9;

/// A plane of samples by rows.
struct Plane {
    std::span<const float> samples;
    std::size_t width = 0;
    std::size_t height = 0;

    /// The sample less the median of its neighbours; NaN without enough finite ones.
    [[nodiscard]] double residual(std::size_t x, std::size_t y) const {
        const double centre = samples[y * width + x];
        // In rising order.
        std::array<double, 8> values{};
        std::size_t count = 0;
        for (std::ptrdiff_t dy = -step; dy <= step; dy += step) {
            for (std::ptrdiff_t dx = -step; dx <= step; dx += step) {
                const std::ptrdiff_t nx = static_cast<std::ptrdiff_t>(x) + dx;
                const std::ptrdiff_t ny = static_cast<std::ptrdiff_t>(y) + dy;
                if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 ||
                    nx >= static_cast<std::ptrdiff_t>(width) ||
                    ny >= static_cast<std::ptrdiff_t>(height)) {
                    continue;
                }
                const double value =
                    samples[static_cast<std::size_t>(ny) * width + static_cast<std::size_t>(nx)];
                if (std::isfinite(value)) {
                    std::size_t place = count++;
                    for (; place > 0 && values[place - 1] > value; --place) {
                        values[place] = values[place - 1];
                    }
                    values[place] = value;
                }
            }
        }
        if (!std::isfinite(centre) || count < fewest_neighbours) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        return centre - 0.5 * (values[(count - 1) / 2] + values[count / 2]);
    }
};

struct HotPixel {
    double residual = 0.0;
    std::size_t x = 0;
    std::size_t y = 0;
};

/// The order by strength; equal ones by their place, so that it does not depend on the threads.
bool stronger(const HotPixel& a, const HotPixel& b) {
    if (a.residual != b.residual) {
        return a.residual > b.residual;
    }
    return a.y != b.y ? a.y < b.y : a.x < b.x;
}

/// Keeps the strongest hot pixels, at most most_hot_pixels of them, in no order.
void keep_strongest(std::vector<HotPixel>& pixels) {
    if (pixels.size() > most_hot_pixels) {
        std::nth_element(pixels.begin(),
                         pixels.begin() + static_cast<std::ptrdiff_t>(most_hot_pixels),
                         pixels.end(), stronger);
        pixels.resize(most_hot_pixels);
    }
}

std::vector<HotPixel> hot_pixels(const Plane& dark, const ExecutionContext& context);

/// The middle value, the upper one of an even number; values must not be empty.
double upper_middle(std::vector<double>& values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// The level above which samples may be saturated (saturated_share). The middle sample is that of
/// at most about a million, evenly spaced.
double saturation_limit(std::span<const float> samples) {
    const std::size_t every = std::max<std::size_t>(1, samples.size() / 1000003);
    std::vector<double> some;
    some.reserve(samples.size() / every + 1);
    float largest = -std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (std::isfinite(samples[i])) {
            largest = std::max(largest, samples[i]);
            if (i % every == 0) {
                some.push_back(samples[i]);
            }
        }
    }
    if (some.empty()) {
        return largest;
    }
    const double level = upper_middle(some);
    return level + saturated_share * (static_cast<double>(largest) - level);
}

} // namespace

DarkHotPixels dark_hot_pixels(const Image& dark, const ExecutionContext& context) {
    DarkHotPixels found{dark.width(), dark.height(), dark.channels(), {}, false};
    if (dark.empty()) {
        return found;
    }
    const double limit = saturation_limit(dark.samples());
    for (std::size_t c = 0; c < dark.channels(); ++c) {
        const std::span<const float> samples = dark.plane(c);
        for (const HotPixel& pixel : hot_pixels({samples, dark.width(), dark.height()}, context)) {
            if (samples[pixel.y * dark.width() + pixel.x] <= limit) {
                found.pixels.push_back({pixel.x, pixel.y, c, pixel.residual});
            }
        }
    }
    found.enough = found.pixels.size() >= fewest_hot_pixels;
    return found;
}

std::optional<HotPixelStrength> hot_pixel_strength(const DarkHotPixels& dark, const Image& light) {
    if (!dark.enough || dark.width != light.width() || dark.height != light.height() ||
        dark.channels != light.channels()) {
        return std::nullopt;
    }
    const double limit = saturation_limit(light.samples());
    std::vector<double> ratios;
    for (const DarkHotPixel& pixel : dark.pixels) {
        const Plane plane{light.plane(pixel.channel), light.width(), light.height()};
        const double ratio = plane.residual(pixel.x, pixel.y) / pixel.residual;
        if (std::isfinite(ratio) && plane.samples[pixel.y * light.width() + pixel.x] <= limit) {
            ratios.push_back(ratio);
        }
    }
    if (ratios.size() < fewest_hot_pixels) {
        return std::nullopt;
    }
    HotPixelStrength strength;
    strength.ratio = upper_middle(ratios);
    for (double& ratio : ratios) {
        ratio = std::abs(ratio - strength.ratio);
    }
    // The standard error of a median is sqrt(pi / 2) times that of a mean.
    strength.error = 1.2533141373155 * 1.482602218505602 * upper_middle(ratios) /
                     std::sqrt(static_cast<double>(ratios.size()));
    return strength;
}

namespace {

/// The hot pixels of a plane of the dark whose mirrored place is not hot as well (as in a hot
/// column, which lies the same in both orders), the strongest of them.
std::vector<HotPixel> hot_pixels(const Plane& dark, const ExecutionContext& context) {
    // The spread of the residuals, from at most about a million of them, evenly spaced.
    const std::size_t count = dark.width * dark.height;
    const std::size_t every = std::max<std::size_t>(1, count / 1000003);
    std::vector<double> spread;
    spread.reserve(count / every + 1);
    for (std::size_t i = 0; i < count; i += every) {
        const double value = dark.residual(i % dark.width, i / dark.width);
        if (std::isfinite(value)) {
            spread.push_back(std::abs(value));
        }
    }
    if (spread.empty()) {
        return {};
    }
    const auto middle = spread.begin() + static_cast<std::ptrdiff_t>(spread.size() / 2);
    std::nth_element(spread.begin(), middle, spread.end());
    const double limit = hot_deviations * 1.482602218505602 * *middle;

    const std::size_t blocks = (dark.height + rows_at_once - 1) / rows_at_once;
    std::vector<std::vector<HotPixel>> found(blocks);
    parallel_for(blocks, 1, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t block = begin; block < end; ++block) {
            const std::size_t last = std::min(dark.height, (block + 1) * rows_at_once);
            for (std::size_t y = block * rows_at_once; y < last; ++y) {
                for (std::size_t x = 0; x < dark.width; ++x) {
                    const double value = dark.residual(x, y);
                    if (value > limit && !(dark.residual(x, dark.height - 1 - y) > limit)) {
                        found[block].push_back({value, x, y});
                    }
                }
            }
            // A dark of whole numbers and little noise has a limit of 0, which many samples pass.
            keep_strongest(found[block]);
        }
    });
    std::vector<HotPixel> pixels;
    for (const std::vector<HotPixel>& part : found) {
        pixels.insert(pixels.end(), part.begin(), part.end());
    }
    keep_strongest(pixels);
    return pixels;
}

} // namespace

std::optional<RowOrder> row_order_by_hot_pixels(const Image& dark, const Image& light,
                                                const ExecutionContext& context) {
    if (dark.empty() || dark.width() != light.width() || dark.height() != light.height() ||
        dark.channels() != light.channels()) {
        return std::nullopt;
    }
    std::size_t as_it_lies = 0;
    std::size_t turned = 0;
    for (std::size_t c = 0; c < dark.channels(); ++c) {
        const Plane light_plane{light.plane(c), light.width(), light.height()};
        for (const HotPixel& pixel :
             hot_pixels({dark.plane(c), dark.width(), dark.height()}, context)) {
            const double here = light_plane.residual(pixel.x, pixel.y);
            const double there = light_plane.residual(pixel.x, light.height() - 1 - pixel.y);
            as_it_lies += here > there ? 1U : 0U;
            turned += there > here ? 1U : 0U;
        }
    }
    const std::size_t decided = as_it_lies + turned;
    if (decided < fewest_hot_pixels) {
        return std::nullopt;
    }
    const double deviations = (static_cast<double>(as_it_lies) - static_cast<double>(turned)) /
                              std::sqrt(static_cast<double>(decided));
    if (std::abs(deviations) < clear_deviations) {
        return std::nullopt;
    }
    return deviations > 0.0 ? RowOrder::top_down : RowOrder::bottom_up;
}

} // namespace starbench::detail
