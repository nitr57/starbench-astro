// SPDX-License-Identifier: GPL-3.0-or-later

// star_selection on synthetic fields: a flat sky with Gaussian noise of a fixed seed and
// Gaussian stars of known peak signal-to-noise ratio (the peak above the sky divided by the
// noise of one pixel). The detection limit, false detections on pure noise, extended objects
// left out, the parameters, special values, and linear against stretched fields.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <numbers>
#include <random>
#include <span>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

/// The noise of one pixel of the sky, and the sky level.
constexpr double noise = 0.01;
constexpr double sky_level = 0.1;

/// Full width at half maximum of a Gaussian over its standard deviation: 2 sqrt(2 ln 2).
const double fwhm_per_sigma = 2.0 * std::sqrt(2.0 * std::numbers::ln2);

const Process& stars() {
    const Process* process = starbench::find_process("star_selection");
    REQUIRE(process != nullptr);
    return *process;
}

/// A single-channel sky of sky_level with Gaussian noise of standard deviation noise. The normal
/// samples come from the Box-Muller transform of the 32-bit outputs of std::mt19937, which the
/// C++ standard fixes, so the field is the same with every standard library.
Image sky(std::size_t width, std::size_t height, unsigned seed) {
    Image image(width, height, 1);
    std::mt19937 generator(seed);
    const auto uniform = [&] {
        // In (0, 1): never 0, so the logarithm stays finite.
        return (static_cast<double>(generator()) + 0.5) / 4294967296.0;
    };
    auto samples = image.samples();
    for (std::size_t i = 0; i < samples.size(); i += 2) {
        const double radius = std::sqrt(-2.0 * std::log(uniform()));
        const double angle = 2.0 * std::numbers::pi * uniform();
        samples[i] = static_cast<float>(sky_level + noise * radius * std::cos(angle));
        if (i + 1 < samples.size()) {
            samples[i + 1] = static_cast<float>(sky_level + noise * radius * std::sin(angle));
        }
    }
    return image;
}

/// Adds an elliptical Gaussian with the given peak, centred at (x, y) (pixel centres at whole
/// coordinates), with full widths at half maximum along its axes, the first axis turned by angle
/// (radians) from the x axis. Evaluated at the pixel centres within 5 standard deviations.
void add_gaussian(Image& image, double x, double y, double peak, double fwhm_major,
                  double fwhm_minor, double angle = 0.0) {
    const double sigma_major = fwhm_major / fwhm_per_sigma;
    const double sigma_minor = fwhm_minor / fwhm_per_sigma;
    const double reach = 5.0 * std::max(sigma_major, sigma_minor);
    const double cosine = std::cos(angle);
    const double sine = std::sin(angle);
    const auto width = static_cast<double>(image.width());
    const auto height = static_cast<double>(image.height());
    auto plane = image.plane(0);
    for (double py = std::max(0.0, std::ceil(y - reach)); py <= std::min(height - 1.0, y + reach);
         py += 1.0) {
        for (double px = std::max(0.0, std::ceil(x - reach));
             px <= std::min(width - 1.0, x + reach); px += 1.0) {
            const double u = (px - x) * cosine + (py - y) * sine;
            const double v = -(px - x) * sine + (py - y) * cosine;
            const double exponent = u * u / (2.0 * sigma_major * sigma_major) +
                                    v * v / (2.0 * sigma_minor * sigma_minor);
            const auto index =
                static_cast<std::size_t>(py) * image.width() + static_cast<std::size_t>(px);
            plane[index] = static_cast<float>(plane[index] + peak * std::exp(-exponent));
        }
    }
}

/// The weights star_selection gives the image.
std::vector<float> selection_of(Image image, const ParameterSet& parameters) {
    stars().apply(image, parameters);
    REQUIRE(image.channels() == 1);
    const auto plane = image.plane(0);
    return {plane.begin(), plane.end()};
}

std::vector<float> selection_of(const Image& image) {
    return selection_of(image, stars().default_parameters());
}

/// The weight at the pixel nearest to (x, y).
float weight_at(std::span<const float> weights, std::size_t width, double x, double y) {
    return weights[static_cast<std::size_t>(std::lround(y)) * width +
                   static_cast<std::size_t>(std::lround(x))];
}

/// Number of connected parts of the pixels with weight 1, neighbours over a corner included: by a
/// flood fill from each pixel not reached yet.
std::size_t selected_parts(std::span<const float> weights, std::size_t width, std::size_t height) {
    std::vector<bool> open(weights.size());
    for (std::size_t i = 0; i < weights.size(); ++i) {
        open[i] = weights[i] == 1.0F;
    }
    std::size_t parts = 0;
    std::vector<std::size_t> found;
    const auto take = [&](std::size_t i) {
        if (open[i]) {
            open[i] = false;
            found.push_back(i);
        }
    };
    for (std::size_t start = 0; start < weights.size(); ++start) {
        parts += open[start] ? 1U : 0U;
        take(start);
        while (!found.empty()) {
            const std::size_t x = found.back() % width;
            const std::size_t y = found.back() / width;
            found.pop_back();
            for (std::size_t v = y - std::min<std::size_t>(y, 1); v <= y + 1 && v < height; ++v) {
                for (std::size_t u = x - std::min<std::size_t>(x, 1); u <= x + 1 && u < width;
                     ++u) {
                    take(v * width + u);
                }
            }
        }
    }
    return parts;
}

} // namespace

TEST_CASE("star_selection declares its parameters", "[star_selection]") {
    const auto& declaration = stars().declaration();
    CHECK(declaration.label == "Star Selection");
    CHECK(declaration.keeps_size);
    CHECK(declaration.makes_selection);
    CHECK_FALSE(declaration.keeps_linearity);
    const ParameterSet defaults = stars().default_parameters();
    CHECK(defaults.real("faintest") == 5.0);
    CHECK(defaults.integer("largest") == 16);
    CHECK(defaults.real("growth") == 0.5);
    CHECK(defaults.real("softness") == 3.0);
    CHECK_FALSE(defaults.boolean("invert"));
    CHECK(defaults.real("compactness") == 0.3);
}

TEST_CASE("star_selection finds every star above the detection limit", "[star_selection]") {
    // A grid of 16 x 16 stars 30 pixels apart, the peaks cycling through the levels, each
    // centre moved by up to half a pixel.
    const std::vector<double> levels{2.0, 2.5, 3.0, 4.0, 5.0, 7.0, 10.0, 30.0};
    for (const double fwhm : {2.5, 3.0, 4.0}) {
        CAPTURE(fwhm);
        Image image = sky(512, 512, 3);
        std::mt19937 generator(7);
        std::map<double, std::vector<std::pair<double, double>>> centres;
        for (std::size_t gy = 0; gy < 16; ++gy) {
            for (std::size_t gx = 0; gx < 16; ++gx) {
                const double level = levels[(gx + gy * 16) % levels.size()];
                const double x = 24.0 + 30.0 * static_cast<double>(gx) +
                                 static_cast<double>(generator()) / 4294967296.0 - 0.5;
                const double y = 24.0 + 30.0 * static_cast<double>(gy) +
                                 static_cast<double>(generator()) / 4294967296.0 - 0.5;
                add_gaussian(image, x, y, level * noise, fwhm, fwhm);
                centres[level].emplace_back(x, y);
            }
        }
        const std::vector<float> weights = selection_of(image);
        for (const auto& [level, at] : centres) {
            std::size_t found = 0;
            for (const auto& [x, y] : at) {
                found += weight_at(weights, 512, x, y) == 1.0F ? 1U : 0U;
            }
            const double fraction = static_cast<double>(found) / static_cast<double>(at.size());
            INFO("FWHM " << fwhm << " px, peak S/N " << level << ": " << found << " of "
                         << at.size() << " found");
            if (level >= 5.0) {
                // The setting Faintest is 5: every star at or above it is found.
                CHECK(found == at.size());
            } else if (level >= 4.0) {
                CHECK(fraction >= 0.75);
            } else if (level >= 3.0) {
                CHECK(fraction >= 0.5);
            } else {
                // Below the limit some are found by their noise; none is required.
                CHECK(fraction <= 1.0);
            }
        }
    }
}

TEST_CASE("star_selection finds almost nothing in pure noise", "[star_selection]") {
    // 4 x 1024 x 1024 pixels (4.2 million) of noise: fewer than one false star per million
    // pixels, counted as connected parts of fully selected pixels.
    std::size_t parts = 0;
    std::size_t pixels = 0;
    for (unsigned seed = 100; seed < 104; ++seed) {
        const std::vector<float> weights = selection_of(sky(1024, 1024, seed));
        parts += selected_parts(weights, 1024, 1024);
        pixels += weights.size();
        for (const float weight : weights) {
            REQUIRE((weight >= 0.0F && weight <= 1.0F));
        }
    }
    const double per_million = static_cast<double>(parts) / (static_cast<double>(pixels) / 1e6);
    INFO(parts << " false stars in " << pixels << " pixels: " << per_million << " per million");
    CHECK(per_million < 1.0);
}

TEST_CASE("star_selection leaves out large and elongated objects", "[star_selection]") {
    for (const double peak : {0.3, 1.0, 3.0}) {
        CAPTURE(peak);
        Image image = sky(400, 300, 5);
        // A round blob of FWHM 50 pixels, a star beside it, an ellipse of 80 x 12 pixels FWHM
        // turned by 0.5 radians, and another star. The stars have a peak S/N of 20.
        add_gaussian(image, 150.0, 150.0, peak, 50.0, 50.0);
        add_gaussian(image, 230.0, 150.0, 20.0 * noise, 3.0, 3.0);
        add_gaussian(image, 300.0, 80.0, peak, 80.0, 12.0, 0.5);
        add_gaussian(image, 300.0, 230.0, 20.0 * noise, 3.0, 3.0);
        const std::vector<float> weights = selection_of(image);
        CHECK(weight_at(weights, 400, 230.0, 150.0) == 1.0F);
        CHECK(weight_at(weights, 400, 300.0, 230.0) == 1.0F);
        // Nothing within 25 pixels of the blob's centre, and nothing along the ellipse's major
        // axis within 30 pixels of its centre.
        for (std::size_t y = 125; y <= 175; ++y) {
            for (std::size_t x = 125; x <= 175; ++x) {
                const double dx = static_cast<double>(x) - 150.0;
                const double dy = static_cast<double>(y) - 150.0;
                if (dx * dx + dy * dy <= 25.0 * 25.0) {
                    CAPTURE(x, y);
                    REQUIRE(weights[y * 400 + x] == 0.0F);
                }
            }
        }
        for (double t = -30.0; t <= 30.0; t += 1.0) {
            CAPTURE(t);
            REQUIRE(weight_at(weights, 400, 300.0 + t * std::cos(0.5), 80.0 + t * std::sin(0.5)) ==
                    0.0F);
        }
    }
}

TEST_CASE("star_selection inverts, makes hard edges and grows", "[star_selection]") {
    Image image = sky(200, 160, 11);
    const std::vector<std::pair<double, double>> centres{
        {40.2, 30.7}, {120.6, 40.1}, {170.0, 120.4}, {60.3, 130.8}, {100.0, 90.0}};
    for (std::size_t i = 0; i < centres.size(); ++i) {
        add_gaussian(image, centres[i].first, centres[i].second,
                     noise * 10.0 * static_cast<double>(i + 1), 3.0, 3.0);
    }
    const std::vector<float> weights = selection_of(image);
    for (const auto& [x, y] : centres) {
        CHECK(weight_at(weights, 200, x, y) == 1.0F);
    }

    SECTION("invert gives 1 - w") {
        ParameterSet parameters = stars().default_parameters();
        parameters.set("invert", true);
        const std::vector<float> inverted = selection_of(image, parameters);
        for (std::size_t i = 0; i < weights.size(); ++i) {
            CAPTURE(i, weights[i]);
            // Both are rounded from the same weight in double precision, so they add up to 1
            // within the rounding of each, and exactly where the weight is 0 or 1.
            const double sum = static_cast<double>(inverted[i]) + static_cast<double>(weights[i]);
            REQUIRE(std::abs(sum - 1.0) <= 1e-7);
            if (weights[i] == 0.0F || weights[i] == 1.0F) {
                REQUIRE(inverted[i] == 1.0F - weights[i]);
            }
        }
    }

    SECTION("softness 0 gives only 0 and 1, and growth widens the selection") {
        ParameterSet parameters = stars().default_parameters();
        parameters.set("softness", 0.0);
        parameters.set("growth", 0.0);
        const std::vector<float> narrow = selection_of(image, parameters);
        parameters.set("growth", 2.0);
        const std::vector<float> wide = selection_of(image, parameters);
        std::size_t narrow_count = 0;
        std::size_t wide_count = 0;
        for (std::size_t i = 0; i < weights.size(); ++i) {
            CAPTURE(i);
            REQUIRE((narrow[i] == 0.0F || narrow[i] == 1.0F));
            REQUIRE((wide[i] == 0.0F || wide[i] == 1.0F));
            REQUIRE(narrow[i] <= wide[i]);
            // The soft edge of the defaults lies outside the core of the hard selection.
            REQUIRE((narrow[i] == 0.0F || weights[i] == 1.0F));
            narrow_count += narrow[i] == 1.0F ? 1U : 0U;
            wide_count += wide[i] == 1.0F ? 1U : 0U;
        }
        CHECK(narrow_count > 0);
        CHECK(wide_count > 2 * narrow_count);
    }
}

TEST_CASE("star_selection gives weights from 0 to 1 for special values", "[star_selection]") {
    Image image = sky(160, 120, 13);
    add_gaussian(image, 40.0, 40.0, 30.0 * noise, 3.0, 3.0);
    add_gaussian(image, 120.0, 90.0, 30.0 * noise, 3.0, 3.0);
    auto plane = image.plane(0);
    // A block without values far from the stars, and single special values.
    for (std::size_t y = 70; y < 100; ++y) {
        for (std::size_t x = 20; x < 60; ++x) {
            plane[y * 160 + x] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    plane[10 * 160 + 100] = std::numeric_limits<float>::quiet_NaN();
    plane[20 * 160 + 140] = std::numeric_limits<float>::infinity();
    plane[110 * 160 + 80] = -std::numeric_limits<float>::infinity();
    plane[41 * 160 + 41] = std::numeric_limits<float>::quiet_NaN();

    for (const bool invert : {false, true}) {
        CAPTURE(invert);
        ParameterSet parameters = stars().default_parameters();
        parameters.set("invert", invert);
        const std::vector<float> weights = selection_of(image, parameters);
        for (const float weight : weights) {
            REQUIRE((weight >= 0.0F && weight <= 1.0F));
        }
        const float selected = invert ? 0.0F : 1.0F;
        CHECK(weight_at(weights, 160, 120.0, 90.0) == selected);
        CHECK(weight_at(weights, 160, 40.0, 40.0) == selected);
        CHECK(weight_at(weights, 160, 40.0, 85.0) == 1.0F - selected);
    }

    // Every sample without a value.
    Image empty(30, 20, 1);
    for (float& sample : empty.samples()) {
        sample = std::numeric_limits<float>::quiet_NaN();
    }
    const std::vector<float> weights = selection_of(empty);
    for (const float weight : weights) {
        REQUIRE(weight == 0.0F);
    }
}

TEST_CASE("star_selection gives a star whose core has no values its halo", "[star_selection]") {
    Image image = sky(200, 200, 17);
    add_gaussian(image, 100.0, 100.0, 0.7, 5.0, 5.0);
    add_gaussian(image, 100.0, 100.0, 0.1, 30.0, 30.0);
    ParameterSet parameters = stars().default_parameters();
    parameters.set("growth", 0.0);
    parameters.set("softness", 0.0);
    const auto selected = [](const std::vector<float>& weights) {
        return std::count(weights.begin(), weights.end(), 1.0F);
    };
    const auto whole = selected(selection_of(image, parameters));
    for (std::size_t y = 98; y <= 102; ++y) {
        for (std::size_t x = 98; x <= 102; ++x) {
            image.plane(0)[y * 200 + x] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    const std::vector<float> weights = selection_of(image, parameters);
    CAPTURE(whole, selected(weights));
    CHECK(weight_at(weights, 200, 100.0, 100.0) == 1.0F);
    CHECK(static_cast<double>(selected(weights)) > 0.8 * static_cast<double>(whole));
}

TEST_CASE("star_selection ends a halo where the noise of a pixel says", "[star_selection]") {
    // Stars with wide wings. The selection measures the noise of its detail plane and works out
    // that of a pixel from it; here the noise of a pixel is known, so the end of each halo can be
    // found with it alone: the first distance r from which the median of 16 rays falls by at most
    // 2.5 noise widths (the footprint level at the defaults) of a difference of two such medians
    // out to 2 r. The wings raise the measured noise a little, so the selection may end earlier,
    // but not by more than a tenth on average.
    constexpr std::size_t pitch = 240;
    constexpr std::size_t stars_across = 5;
    constexpr std::size_t side = pitch * stars_across;
    constexpr double pixel_noise = noise;
    Image image = sky(side, side, 19);
    const auto plane = image.plane(0);
    const auto centre = [](std::size_t star) { return star * pitch + pitch / 2; };
    const auto distance = [](std::size_t x, std::size_t y, std::size_t cx, std::size_t cy) {
        return std::hypot(static_cast<double>(x) - static_cast<double>(cx),
                          static_cast<double>(y) - static_cast<double>(cy));
    };
    for (std::size_t y = 0; y < side; ++y) {
        for (std::size_t x = 0; x < side; ++x) {
            const double r = distance(x, y, centre(x / pitch), centre(y / pitch));
            plane[y * side + x] +=
                static_cast<float>(0.8 * std::exp(-r * r / 9.0) + 0.2 / (1.0 + r * r / 64.0));
        }
    }
    ParameterSet parameters = stars().default_parameters();
    parameters.set("growth", 0.0);
    parameters.set("softness", 0.0);
    const std::vector<float> weights = selection_of(image, parameters);

    const double least_fall = 2.5 * std::sqrt(2.0) * 1.2533 / std::sqrt(16.0) * pixel_noise;
    double selected = 0.0;
    double expected = 0.0;
    for (std::size_t star = 0; star < stars_across * stars_across; ++star) {
        const std::size_t cx = centre(star % stars_across);
        const std::size_t cy = centre(star / stars_across);
        const auto median = [&](std::size_t radius) {
            std::array<float, 16> ring{};
            for (std::size_t k = 0; k < ring.size(); ++k) {
                const double angle = 2.0 * std::numbers::pi * static_cast<double>(k) / 16.0;
                const double dx = static_cast<double>(radius) * std::cos(angle);
                const double dy = static_cast<double>(radius) * std::sin(angle);
                const auto x = std::lround(static_cast<double>(cx) + dx);
                const auto y = std::lround(static_cast<double>(cy) + dy);
                ring[k] = plane[static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x)];
            }
            std::nth_element(ring.begin(), ring.begin() + 8, ring.end());
            return static_cast<double>(ring[8]);
        };
        std::size_t end = 8;
        while (end < 64 && median(end) - median(std::min<std::size_t>(2 * end, 64)) > least_fall) {
            ++end;
        }
        expected += static_cast<double>(end);
        // The radius of the largest disk about the star that is selected as a whole.
        double radius = static_cast<double>(pitch);
        for (std::size_t y = cy - pitch / 2; y < cy + pitch / 2; ++y) {
            for (std::size_t x = cx - pitch / 2; x < cx + pitch / 2; ++x) {
                if (weights[y * side + x] != 1.0F) {
                    radius = std::min(radius, distance(x, y, cx, cy));
                }
            }
        }
        selected += radius;
    }
    CAPTURE(selected / 25.0, expected / 25.0);
    CHECK(selected > 0.9 * expected);
    CHECK(selected < 1.1 * expected);
}

TEST_CASE("star_selection finds the same bright stars in linear and stretched fields",
          "[star_selection]") {
    Image linear = sky(300, 300, 9);
    const std::vector<std::pair<double, double>> centres{
        {50.0, 50.0}, {150.0, 60.0}, {250.0, 40.0}, {60.0, 200.0}, {200.0, 220.0}, {130.0, 140.0}};
    for (std::size_t i = 0; i < centres.size(); ++i) {
        add_gaussian(linear, centres[i].first, centres[i].second,
                     noise * 10.0 * static_cast<double>(i + 1), 3.0, 3.0);
    }
    Image stretched = linear;
    const Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    ParameterSet parameters = stretch->default_parameters();
    parameters.set("black_point", 0.05);
    parameters.set("midtone", 0.1);
    stretch->apply(stretched, parameters);

    const std::vector<float> from_linear = selection_of(linear);
    const std::vector<float> from_stretched = selection_of(stretched);
    std::size_t linear_count = 0;
    std::size_t stretched_count = 0;
    for (std::size_t i = 0; i < from_linear.size(); ++i) {
        linear_count += from_linear[i] > 0.5F ? 1U : 0U;
        stretched_count += from_stretched[i] > 0.5F ? 1U : 0U;
    }
    for (const auto& [x, y] : centres) {
        CAPTURE(x, y);
        CHECK(weight_at(from_linear, 300, x, y) == 1.0F);
        CHECK(weight_at(from_stretched, 300, x, y) == 1.0F);
    }
    CHECK(selected_parts(from_linear, 300, 300) == centres.size());
    CHECK(selected_parts(from_stretched, 300, 300) == centres.size());
    INFO(linear_count << " pixels above 0.5 in the linear field, " << stretched_count
                      << " in the stretched");
    CHECK(static_cast<double>(stretched_count) >= 0.7 * static_cast<double>(linear_count));
    CHECK(static_cast<double>(stretched_count) <= 1.5 * static_cast<double>(linear_count));
}

namespace {

/// A linear field like a stacked image of a galaxy: a sky with a gradient, a galaxy with a steep,
/// elliptical core and a wide halo, stars of many heights and widths (some clipped at the white
/// point, some on the galaxy), and noise that grows with the signal as photon noise does.
struct GalaxyField {
    Image image{1, 1, 1};
    double core_x = 0.0;
    double core_y = 0.0;
    /// The star centres and their peak heights in noise widths of the sky.
    std::vector<std::pair<double, double>> centres;
    std::vector<double> heights;
};

/// The noise of the sky, which lies from 0.1 to 0.15 over the field.
constexpr double field_noise = 0.002;

GalaxyField galaxy_field() {
    constexpr std::size_t size = 512;
    GalaxyField field;
    field.image = Image(size, size, 1);
    field.core_x = 300.3;
    field.core_y = 250.6;
    auto plane = field.image.plane(0);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            // The galaxy: an elliptical profile (axes 1 : 0.8, turned by 0.4 radians) that falls
            // steeply from a cusp, softened over 2 pixels, plus a wide exponential halo.
            const double dx = static_cast<double>(x) - field.core_x;
            const double dy = static_cast<double>(y) - field.core_y;
            const double u = dx * std::cos(0.4) + dy * std::sin(0.4);
            const double v = (-dx * std::sin(0.4) + dy * std::cos(0.4)) / 0.8;
            const double r = std::sqrt(u * u + v * v + 4.0) - 2.0;
            const double galaxy = 0.4 * (std::exp(-r / 4.0) + 0.15 * std::exp(-r / 40.0));
            const double gradient = 0.1 + 0.05 * static_cast<double>(x + y) / (2.0 * size);
            plane[y * size + x] = static_cast<float>(gradient + galaxy);
        }
    }
    // Stars on a grid 36 pixels apart, away from the core, heights from 8 to 1000 noise
    // widths, most of them faint as in a real field (those of 1000 are clipped at 1), centres
    // moved by up to half a pixel. Their width grows across the field from 2.5 to 4 pixels, as
    // the seeing and the optics change it over a real field.
    const std::vector<double> levels{8.0,  10.0, 12.0, 15.0,  20.0,  25.0,
                                     30.0, 40.0, 60.0, 100.0, 200.0, 1000.0};
    std::mt19937 generator(21);
    const auto jitter = [&] { return static_cast<double>(generator()) / 4294967296.0 - 0.5; };
    std::size_t k = 0;
    for (std::size_t gy = 0; gy < 14; ++gy) {
        for (std::size_t gx = 0; gx < 14; ++gx, ++k) {
            const double x = 22.0 + 36.0 * static_cast<double>(gx) + jitter();
            const double y = 22.0 + 36.0 * static_cast<double>(gy) + jitter();
            if (std::hypot(x - field.core_x, y - field.core_y) < 40.0) {
                continue;
            }
            const double level = levels[(k * 5) % levels.size()];
            const double width = 2.5 + 1.5 * x / static_cast<double>(size);
            add_gaussian(field.image, x, y, level * field_noise, width, width);
            field.centres.emplace_back(x, y);
            field.heights.push_back(level);
        }
    }
    // Stars on the galaxy, 22 to 30 pixels from its core.
    for (const auto& [x, y] :
         {std::pair{278.2, 232.4}, std::pair{326.7, 262.1}, std::pair{305.4, 222.8}}) {
        add_gaussian(field.image, x, y, 100.0 * field_noise, 3.0, 3.0);
        field.centres.emplace_back(x, y);
        field.heights.push_back(100.0);
    }
    // Photon noise (its variance proportional to the signal), then the white point.
    std::mt19937 noise_generator(23);
    const auto uniform = [&] {
        return (static_cast<double>(noise_generator()) + 0.5) / 4294967296.0;
    };
    for (std::size_t i = 0; i < plane.size(); i += 2) {
        const double radius = std::sqrt(-2.0 * std::log(uniform()));
        const double angle = 2.0 * std::numbers::pi * uniform();
        const std::array<double, 2> normals{radius * std::cos(angle), radius * std::sin(angle)};
        for (std::size_t j = 0; j < 2 && i + j < plane.size(); ++j) {
            const double value = plane[i + j];
            const double sigma = field_noise * std::sqrt(value / 0.1);
            plane[i + j] = static_cast<float>(std::min(1.0, value + sigma * normals[j]));
        }
    }
    return field;
}

/// The share of the stars that are selected fully at their centres, and the largest and mean
/// weight within radius pixels of the galaxy's core.
struct FieldResult {
    double recall = 0.0;
    float core_largest = 0.0F;
    double core_mean = 0.0;
};

FieldResult field_result(const GalaxyField& field, const std::vector<float>& weights,
                         double radius) {
    const std::size_t width = field.image.width();
    FieldResult result;
    std::size_t found = 0;
    for (const auto& [x, y] : field.centres) {
        found += weight_at(weights, width, x, y) == 1.0F ? 1U : 0U;
    }
    result.recall = static_cast<double>(found) / static_cast<double>(field.centres.size());
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t y = 0; y < field.image.height(); ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if (std::hypot(static_cast<double>(x) - field.core_x,
                           static_cast<double>(y) - field.core_y) <= radius) {
                result.core_largest = std::max(result.core_largest, weights[y * width + x]);
                sum += weights[y * width + x];
                ++count;
            }
        }
    }
    result.core_mean = sum / static_cast<double>(count);
    return result;
}

} // namespace

TEST_CASE("star_selection leaves out a galaxy core in linear and stretched fields",
          "[star_selection]") {
    const GalaxyField field = galaxy_field();
    Image stretched = field.image;
    const Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    ParameterSet parameters = stretch->default_parameters();
    parameters.set("black_point", 0.09);
    parameters.set("midtone", 0.02);
    stretch->apply(stretched, parameters);

    for (const bool linear : {true, false}) {
        CAPTURE(linear);
        const std::vector<float> weights = selection_of(linear ? field.image : stretched);
        const FieldResult result = field_result(field, weights, 12.0);
        INFO("recall " << result.recall << ", largest weight within 12 px of the core "
                       << result.core_largest << ", mean " << result.core_mean);
        // At least 95 per cent of the stars (8 to 1000 noise widths high, the brightest clipped,
        // three of them on the galaxy) are selected at their centres.
        CHECK(result.recall >= 0.95);
        // Nothing within 12 pixels of the core, and the stars on the galaxy are found.
        CHECK(result.core_largest == 0.0F);
        for (std::size_t i = field.centres.size() - 3; i < field.centres.size(); ++i) {
            CAPTURE(i);
            CHECK(weight_at(weights, 512, field.centres[i].first, field.centres[i].second) == 1.0F);
        }
        // The core of the galaxy is not taken for a star even with the lowest compactness.
        ParameterSet loose = stars().default_parameters();
        loose.set("compactness", 0.0);
        const std::vector<float> loose_weights =
            selection_of(linear ? field.image : stretched, loose);
        CHECK(field_result(field, loose_weights, 12.0).core_largest == 0.0F);
    }
}

TEST_CASE("star_selection takes the luminance of colour images", "[star_selection]") {
    Image mono = sky(120, 100, 17);
    add_gaussian(mono, 60.0, 50.0, 30.0 * noise, 3.0, 3.0);
    // Equal channels: the luminance is the sample (the weights add up to 1).
    Image colour(120, 100, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const auto source = mono.plane(0);
        std::copy(source.begin(), source.end(), colour.plane(c).begin());
    }
    const std::vector<float> from_mono = selection_of(mono);
    const std::vector<float> from_colour = selection_of(colour);
    CHECK(weight_at(from_colour, 120, 60.0, 50.0) == 1.0F);
    std::size_t different = 0;
    for (std::size_t i = 0; i < from_mono.size(); ++i) {
        different += std::abs(from_mono[i] - from_colour[i]) > 1e-4F ? 1U : 0U;
    }
    CHECK(different == 0);
}
