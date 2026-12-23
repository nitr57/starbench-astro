// SPDX-License-Identifier: GPL-3.0-or-later

// detail_preserving_stretch on synthetic deep-sky fields, mono and colour: a sky with noise, a
// faint extended cloud and a faint filament a few noise widths above it, a galaxy whose bulge
// spans three orders of magnitude with a dust lane across it, and stars from below the noise to
// far beyond white, each with its own colour. What the process promises is measured against the
// plain midtone stretch to the same target (the process with Highlight protection 0): the sky on
// the target, the contrast in the core, the faint structure, the widths and colours of the stars,
// the noise, the order of brightness, no dark ring around a bright star; and the handling of
// NaN, infinities and samples outside 0..1, the independence of the threads and the tiles, the
// GPU against the CPU, the repetition of a step and the adjustment layer.

#include "test_support.h"

#include "processes/detail_preserving_stretch.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::DetailPreservingSettings;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::test::identical;
using starbench::test::on_each_device;

namespace {

const Process& stretch() {
    const Process* process = starbench::find_process("detail_preserving_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet settings(double protection = 0.6, double recovery = 0.5, double target = 0.15) {
    ParameterSet set = stretch().default_parameters();
    set.set("highlight_protection", protection);
    set.set("contrast_recovery", recovery);
    set.set("background_target", target);
    return set;
}

/// The plain midtone stretch to the same target with the same black point.
ParameterSet plain(double target = 0.15) { return settings(0.0, 0.0, target); }

Image stretched(const Image& image, const ParameterSet& set, const ExecutionContext& context = {}) {
    Image result = image;
    stretch().apply(result, set, context);
    return result;
}

constexpr std::size_t field_size = 512;
constexpr double sky_level = 0.002;
constexpr double noise_level = 0.0002;

/// The galaxy's centre and the stars at known places: one far beyond white, one bright, one
/// faint, and their colours as a colour index (red above, blue below).
constexpr double core_x = 330.0;
constexpr double core_y = 300.0;
struct KnownStar {
    double x;
    double y;
    double peak;
    double colour;
};
constexpr std::array<KnownStar, 3> known_stars{KnownStar{60.0, 450.0, 0.05, 0.4},
                                               KnownStar{450.0, 60.0, 3.0, -0.4},
                                               KnownStar{450.0, 450.0, 0.01, 0.0}};
constexpr double star_sigma = 1.3;

/// The relative colours of a star with the colour index, normalised to a BT.709 luminance of 1.
std::array<double, 3> star_colour(double index) {
    std::array<double, 3> colour{1.0 + index, 1.0, 1.0 - index};
    const double luminance = 0.2126 * colour[0] + 0.7152 * colour[1] + 0.0722 * colour[2];
    for (double& value : colour) {
        value /= luminance;
    }
    return colour;
}

/// The synthetic field: sky 0.002 with noise 0.0002 and the photon noise of the light above it.
Image field(bool colour, unsigned seed = 1) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    std::normal_distribution<double> normal(0.0, 1.0);
    constexpr std::size_t n = field_size;
    const std::size_t channels = colour ? 3 : 1;
    std::vector<double> nebula(n * n);
    std::vector<double> core(n * n);
    std::vector<std::array<double, 3>> stars(n * n, std::array<double, 3>{});
    for (std::size_t y = 0; y < n; ++y) {
        for (std::size_t x = 0; x < n; ++x) {
            const auto fx = static_cast<double>(x);
            const auto fy = static_cast<double>(y);
            const double faint =
                0.0006 * std::exp(-((fx - 140) * (fx - 140) + (fy - 150) * (fy - 150)) / 5000.0);
            const double along = fy - 0.4 * fx - 330.0;
            const double filament = fx < 300 ? 0.0004 * std::exp(-along * along / 72.0) : 0.0;
            nebula[y * n + x] = faint + filament;
            const double r = std::hypot(fx - core_x, (fy - core_y) / 0.6);
            const double theta = std::atan2(fy - core_y, fx - core_x);
            const double disc =
                0.02 * std::exp(-r / 40.0) * (1.0 + 0.25 * std::cos(2 * theta - r / 10));
            const double bulge = 0.6 * std::exp(-r / 6.0);
            const double lane_distance = fy - core_y - 0.3 * (fx - core_x);
            const double lane =
                r < 60 ? 1.0 - 0.15 * std::exp(-lane_distance * lane_distance / 8.0) : 1.0;
            core[y * n + x] = (disc + bulge) * lane;
        }
    }
    for (std::size_t i = 0; i < 120; ++i) {
        KnownStar star{
            10.0 + uniform(generator) * (n - 20.0), 10.0 + uniform(generator) * (n - 20.0),
            std::pow(10.0, -3.3 + 3.8 * uniform(generator)), -0.4 + 0.8 * uniform(generator)};
        if (i < known_stars.size()) {
            star = known_stars[i];
        }
        const std::array<double, 3> tint = star_colour(star.colour);
        const auto x0 = static_cast<std::size_t>(std::max(0.0, star.x - 12));
        const auto y0 = static_cast<std::size_t>(std::max(0.0, star.y - 12));
        for (std::size_t y = y0; y < std::min<std::size_t>(n, y0 + 25); ++y) {
            for (std::size_t x = x0; x < std::min<std::size_t>(n, x0 + 25); ++x) {
                const double dx = static_cast<double>(x) - star.x;
                const double dy = static_cast<double>(y) - star.y;
                const double g =
                    star.peak * std::exp(-(dx * dx + dy * dy) / (2 * star_sigma * star_sigma));
                for (std::size_t c = 0; c < 3; ++c) {
                    stars[y * n + x][c] += colour ? g * tint[c] : g;
                }
            }
        }
    }
    const std::array<double, 3> nebula_tint{1.6 / 0.9367, 0.8 / 0.9367, 0.9 / 0.9367};
    const double core_norm = 0.2126 * 1.15 + 0.7152 + 0.0722 * 0.8;
    const std::array<double, 3> core_tint{1.15 / core_norm, 1.0 / core_norm, 0.8 / core_norm};
    Image image(n, n, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t i = 0; i < n * n; ++i) {
            const double light =
                colour ? nebula[i] * nebula_tint[c] + core[i] * core_tint[c] : nebula[i] + core[i];
            const double signal = light + stars[i][c];
            const double value = sky_level + signal + noise_level * normal(generator) +
                                 std::sqrt(std::max(signal, 0.0) * 1e-5) * normal(generator);
            image.plane(c)[i] = static_cast<float>(std::clamp(value, 0.0, 1.0));
        }
    }
    return image;
}

/// A flat sky with noise and one star of the given peak in the middle.
Image star_field(double peak, std::size_t size = 256, unsigned seed = 3) {
    std::mt19937 generator(seed);
    std::normal_distribution<double> normal(0.0, noise_level);
    Image image(size, size, 1);
    const double middle = static_cast<double>(size / 2);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            const double dx = static_cast<double>(x) - middle;
            const double dy = static_cast<double>(y) - middle;
            const double value =
                sky_level + peak * std::exp(-(dx * dx + dy * dy) / (2 * star_sigma * star_sigma)) +
                normal(generator);
            image.plane(0)[y * size + x] = static_cast<float>(std::clamp(value, 0.0, 1.0));
        }
    }
    return image;
}

/// The BT.709 luminance of a colour image, the samples of a mono one.
std::vector<double> brightness(const Image& image) {
    std::vector<double> plane(image.plane_size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = image.channels() == 1 ? static_cast<double>(image.plane(0)[i])
                                         : 0.2126 * image.plane(0)[i] + 0.7152 * image.plane(1)[i] +
                                               0.0722 * image.plane(2)[i];
    }
    return plane;
}

double median_of(std::vector<double> values) {
    REQUIRE_FALSE(values.empty());
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// The samples of a rectangle.
std::vector<double> region(const std::vector<double>& plane, std::size_t width, std::size_t x0,
                           std::size_t x1, std::size_t y0, std::size_t y1) {
    std::vector<double> values;
    for (std::size_t y = y0; y < y1; ++y) {
        for (std::size_t x = x0; x < x1; ++x) {
            values.push_back(plane[y * width + x]);
        }
    }
    return values;
}

/// The plane less its mean over a square of side 2 half + 1, at every pixel the predicate takes.
std::vector<double> high_pass(const std::vector<double>& plane, std::size_t width, std::size_t half,
                              const auto& take) {
    const std::size_t height = plane.size() / width;
    std::vector<double> values;
    for (std::size_t y = half; y + half < height; ++y) {
        for (std::size_t x = half; x + half < width; ++x) {
            if (!take(x, y)) {
                continue;
            }
            double sum = 0.0;
            for (std::size_t v = y - half; v <= y + half; ++v) {
                for (std::size_t u = x - half; u <= x + half; ++u) {
                    sum += plane[v * width + u];
                }
            }
            const double side = static_cast<double>(2 * half + 1);
            values.push_back(plane[y * width + x] - sum / (side * side));
        }
    }
    return values;
}

double deviation(const std::vector<double>& values) {
    double mean = 0.0;
    for (const double v : values) {
        mean += v;
    }
    mean /= static_cast<double>(values.size());
    double sum = 0.0;
    for (const double v : values) {
        sum += (v - mean) * (v - mean);
    }
    return std::sqrt(sum / static_cast<double>(values.size()));
}

/// The mean of the plane over rings one pixel wide around (cx, cy), out to rmax.
std::vector<double> radial_profile(const std::vector<double>& plane, std::size_t width, double cx,
                                   double cy, std::size_t rmax) {
    std::vector<double> sums(rmax, 0.0);
    std::vector<double> counts(rmax, 0.0);
    const std::size_t height = plane.size() / width;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double r = std::hypot(static_cast<double>(x) - cx, static_cast<double>(y) - cy);
            const auto ring = static_cast<std::size_t>(std::floor(r + 0.5));
            if (ring < rmax) {
                sums[ring] += plane[y * width + x];
                counts[ring] += 1.0;
            }
        }
    }
    for (std::size_t k = 0; k < rmax; ++k) {
        sums[k] /= counts[k];
    }
    return sums;
}

/// The full width at half maximum of a star above the sky, from its radial profile.
double star_width(const std::vector<double>& plane, std::size_t width, double cx, double cy,
                  double sky) {
    const std::vector<double> profile = radial_profile(plane, width, cx, cy, 25);
    const double half = sky + 0.5 * (profile[0] - sky);
    for (std::size_t k = 1; k < profile.size(); ++k) {
        if (profile[k] < half) {
            const double f = (profile[k - 1] - half) / (profile[k - 1] - profile[k]);
            return 2.0 * (static_cast<double>(k - 1) + f);
        }
    }
    return std::numeric_limits<double>::infinity();
}

/// What the tests measure on a stretched field.
struct FieldMeasures {
    double sky = 0.0;
    double noise = 0.0;
    double core_contrast = 0.0;
    double core_peak = 0.0;
    double faint = 0.0;
    double filament = 0.0;
    double faint_star_width = 0.0;
    double bright_star_width = 0.0;
};

FieldMeasures measure(const Image& result) {
    const std::vector<double> y = brightness(result);
    constexpr std::size_t n = field_size;
    FieldMeasures m;
    const std::vector<double> sky = region(y, n, 380, 500, 20, 90);
    m.sky = median_of(sky);
    m.noise = deviation(high_pass(y, n, 4, [](std::size_t x, std::size_t v) {
        return x >= 380 && x < 500 && v >= 20 && v < 90;
    }));
    m.core_contrast = deviation(high_pass(y, n, 2, [](std::size_t x, std::size_t v) {
        return std::hypot(static_cast<double>(x) - core_x,
                          (static_cast<double>(v) - core_y) / 0.6) < 14.0;
    }));
    const std::vector<double> centre = region(y, n, 325, 336, 295, 306);
    m.core_peak = *std::max_element(centre.begin(), centre.end());
    const std::vector<double> cloud = region(y, n, 130, 150, 140, 160);
    double mean = 0.0;
    for (const double v : cloud) {
        mean += v;
    }
    m.faint = mean / static_cast<double>(cloud.size()) - m.sky;
    m.faint_star_width = star_width(y, n, 450, 450, m.sky);
    m.bright_star_width = star_width(y, n, 60, 450, m.sky);
    return m;
}

std::shared_ptr<const DetailPreservingSettings> findings_of(const Image& image,
                                                            const ParameterSet& set) {
    std::shared_ptr<const DetailPreservingSettings> found;
    ExecutionContext context;
    context.findings = [&](const std::any& value) {
        if (const auto* settings =
                std::any_cast<std::shared_ptr<const DetailPreservingSettings>>(&value)) {
            found = *settings;
        }
    };
    Image copy = image;
    stretch().apply(copy, set, context);
    return found;
}

} // namespace

TEST_CASE("detail_preserving_stretch brings the sky to the target", "[detail_preserving_stretch]") {
    for (const bool colour : {false, true}) {
        const Image image = field(colour);
        for (const double target : {0.1, 0.15, 0.25}) {
            INFO("colour " << colour << ", target " << target);
            const Image result = stretched(image, settings(0.6, 0.5, target));
            // Over the whole image, where the sky was measured, the median of the brightness is
            // the curve's value at the sky: the target.
            CHECK(std::abs(median_of(brightness(result)) - target) < 0.004);
            // The plain stretch puts it there exactly, but for the rounding.
            CHECK(std::abs(median_of(brightness(stretched(image, plain(target)))) - target) < 1e-4);
        }
    }
    // A field of sky with one star: the sky away from the star lands on the target.
    const Image stars = star_field(3.0);
    const std::vector<double> y = brightness(stretched(stars, settings()));
    CHECK(std::abs(median_of(region(y, 256, 0, 60, 0, 60)) - 0.15) < 0.002);
}

TEST_CASE("detail_preserving_stretch keeps the contrast of a bright core",
          "[detail_preserving_stretch]") {
    for (const bool colour : {false, true}) {
        INFO("colour " << colour);
        const Image image = field(colour);
        const FieldMeasures global = measure(stretched(image, plain()));
        const FieldMeasures adapted = measure(stretched(image, settings()));
        // The plain stretch presses the bulge against white and its dust lane nearly vanishes;
        // the adapted curve keeps the bulge below white and the lane visible.
        CHECK(global.core_peak > 0.98);
        CHECK(adapted.core_peak < 0.92);
        CHECK(adapted.core_contrast > 5.0 * global.core_contrast);
        // More protection, more contrast in the core.
        const FieldMeasures strong = measure(stretched(image, settings(1.0, 0.5)));
        CHECK(strong.core_contrast > adapted.core_contrast);
    }
}

TEST_CASE("detail_preserving_stretch keeps faint structure and does not lift the noise",
          "[detail_preserving_stretch]") {
    for (const bool colour : {false, true}) {
        INFO("colour " << colour);
        const Image image = field(colour);
        const FieldMeasures global = measure(stretched(image, plain()));
        for (const auto& [protection, recovery] :
             {std::pair{0.6, 0.5}, std::pair{1.0, 0.0}, std::pair{1.0, 1.0}}) {
            INFO("protection " << protection << ", recovery " << recovery);
            const FieldMeasures adapted = measure(stretched(image, settings(protection, recovery)));
            // The faint cloud keeps most of its contrast against the sky ...
            CHECK(adapted.faint > 0.75 * global.faint);
            // ... and stands out of the noise at least as well as with the plain stretch.
            CHECK(adapted.faint / adapted.noise > 0.95 * global.faint / global.noise);
            // The noise of the sky is not amplified beyond the gain of the plain stretch.
            CHECK(adapted.noise < 1.02 * global.noise);
        }
    }
}

TEST_CASE("detail_preserving_stretch keeps stars narrow and their colours",
          "[detail_preserving_stretch]") {
    const Image image = field(true);
    const FieldMeasures global = measure(stretched(image, plain()));
    const Image result = stretched(image, settings());
    const FieldMeasures adapted = measure(result);
    // Unsaturated stars widen a little, as their peaks are compressed; the bright one, which the
    // plain stretch burns out to a disc, stays narrower.
    CHECK(adapted.faint_star_width < 1.25 * global.faint_star_width);
    CHECK(adapted.bright_star_width < 1.25 * global.bright_star_width);
    // The colour of a star: the ratios of its channels at the peak are those of the linear image
    // (after the neutral sky), for the faint and the bright one; not grey.
    const std::shared_ptr<const DetailPreservingSettings> found = findings_of(image, settings());
    REQUIRE(found != nullptr);
    for (const KnownStar& star : {known_stars[0], known_stars[2]}) {
        const auto i =
            static_cast<std::size_t>(star.y) * field_size + static_cast<std::size_t>(star.x);
        const double black = found->black_point;
        std::array<double, 3> linear{};
        std::array<double, 3> out{};
        for (std::size_t c = 0; c < 3; ++c) {
            linear[c] = static_cast<double>(image.plane(c)[i]) - found->offsets[c] - black;
            out[c] = result.plane(c)[i];
        }
        INFO("star at " << star.x << ", " << star.y);
        CHECK(std::abs(out[0] / out[1] - linear[0] / linear[1]) < 1e-3 * linear[0] / linear[1]);
        CHECK(std::abs(out[2] / out[1] - linear[2] / linear[1]) < 1e-3 * linear[2] / linear[1]);
    }
    // Colour saturation 0 turns every pixel grey, 2 moves it away from grey.
    ParameterSet grey = settings();
    grey.set("colour_saturation", 0.0);
    const Image grey_result = stretched(image, grey);
    for (std::size_t i = 0; i < grey_result.plane_size(); i += 97) {
        CHECK(std::abs(grey_result.plane(0)[i] - grey_result.plane(2)[i]) < 1e-6F);
    }
}

TEST_CASE("detail_preserving_stretch leaves no dark ring around a bright star",
          "[detail_preserving_stretch]") {
    // A dark ring is the sky beside a star made darker than the sky far away; the plain stretch,
    // one curve everywhere, makes none. 36 equal stars on a flat sky with noise: the profile
    // around them, averaged over all, against the mean of the sky far from every star. The
    // averaged rings from 3 pixels out hold at least 680 pixels, whose noise (0.05 a pixel
    // after the stretch to 0.15) averages to about 0.002.
    constexpr std::size_t spacing = 80;
    constexpr std::size_t grid = 6;
    constexpr std::size_t size = spacing * grid;
    constexpr std::size_t reach = 36;
    for (const double peak : {0.05, 0.5, 3.0, 50.0}) {
        INFO("peak " << peak);
        std::mt19937 generator(31);
        std::normal_distribution<double> normal(0.0, noise_level);
        Image image(size, size, 1);
        std::vector<std::uint8_t> far_from_stars(image.plane_size());
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                const double dx = static_cast<double>(x % spacing) - spacing / 2.0;
                const double dy = static_cast<double>(y % spacing) - spacing / 2.0;
                const double r2 = dx * dx + dy * dy;
                image.plane(0)[y * size + x] = static_cast<float>(
                    std::clamp(sky_level + peak * std::exp(-r2 / (2 * star_sigma * star_sigma)) +
                                   normal(generator),
                               0.0, 1.0));
                far_from_stars[y * size + x] = r2 > 38.0 * 38.0 ? 1 : 0;
            }
        }
        // The bounds: at the defaults the noise of the averaged rings; the faint ring that is
        // left (detail_preserving_stretch.cpp, step 5) with full protection, and with a high
        // target, where the curve at the sky reacts most to the surroundings.
        for (const auto& [set, bound] :
             {std::pair{plain(), 0.0025}, std::pair{settings(), 0.0025},
              std::pair{settings(1.0, 1.0), 0.004}, std::pair{settings(1.0, 0.0), 0.007},
              std::pair{settings(0.6, 0.5, 0.3), 0.012}}) {
            const std::vector<double> y = brightness(stretched(image, set));
            std::vector<double> far;
            for (std::size_t i = 0; i < y.size(); ++i) {
                if (far_from_stars[i] != 0) {
                    far.push_back(y[i]);
                }
            }
            // The mean, as of the rings: the stretched noise is skewed, its median lower.
            double sky = 0.0;
            for (const double value : far) {
                sky += value;
            }
            sky /= static_cast<double>(far.size());
            std::vector<double> sums(reach, 0.0);
            std::vector<double> counts(reach, 0.0);
            for (std::size_t v = 0; v < size; ++v) {
                for (std::size_t u = 0; u < size; ++u) {
                    const double dx = static_cast<double>(u % spacing) - spacing / 2.0;
                    const double dy = static_cast<double>(v % spacing) - spacing / 2.0;
                    const auto ring = static_cast<std::size_t>(std::hypot(dx, dy) + 0.5);
                    if (ring < reach) {
                        sums[ring] += y[v * size + u];
                        counts[ring] += 1.0;
                    }
                }
            }
            for (std::size_t k = 3; k < reach; ++k) {
                INFO("ring " << k << ", protection " << set.real("highlight_protection")
                             << ", recovery " << set.real("contrast_recovery") << ", target "
                             << set.real("background_target"));
                CHECK(sums[k] / counts[k] - sky > -bound);
            }
        }
    }
}

TEST_CASE("detail_preserving_stretch keeps the order of brightness on smooth areas",
          "[detail_preserving_stretch]") {
    // A smooth ramp from below the sky to beyond white, over three orders of magnitude, with a
    // little noise below it for the sky to measure: along the ramp the result never falls, with
    // every protection and recovery.
    constexpr std::size_t width = 1024;
    constexpr std::size_t height = 96;
    Image image(width, height, 1);
    std::mt19937 generator(5);
    std::normal_distribution<double> normal(0.0, noise_level);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double value =
                y < 48 ? sky_level + normal(generator)
                       : sky_level * std::pow(10.0, 3.0 * static_cast<double>(x) / width);
            image.plane(0)[y * width + x] = static_cast<float>(value);
        }
    }
    for (const double protection : {0.0, 0.3, 0.6, 1.0}) {
        for (const double recovery : {0.0, 0.5, 1.0}) {
            INFO("protection " << protection << ", recovery " << recovery);
            const Image result = stretched(image, settings(protection, recovery));
            std::size_t falls = 0;
            for (std::size_t y = 64; y < 80; ++y) {
                for (std::size_t x = 1; x < width; ++x) {
                    if (result.plane(0)[y * width + x] < result.plane(0)[y * width + x - 1]) {
                        ++falls;
                    }
                }
            }
            CHECK(falls == 0);
        }
    }
    // The curve of smooth areas, F(x; sigma(x)), rises with x by the bound on the knee.
    const Image field_image = field(false);
    for (const double protection : {0.2, 0.6, 1.0}) {
        for (const double recovery : {0.0, 0.5, 1.0}) {
            const starbench::detail::AdaptiveStretchPlan plan =
                starbench::detail::adaptive_stretch_plan(field_image,
                                                         settings(protection, recovery), {});
            double previous = -1.0;
            for (int k = 0; k <= 10000; ++k) {
                const double x = k / 10000.0;
                const double sigma =
                    x > 0.0 ? plan.sigma_zero + plan.protection * x * x / (x + plan.knee)
                            : plan.sigma_zero;
                const double value = x * (1.0 + sigma) / (x + sigma);
                CHECK(value >= previous);
                previous = value;
            }
        }
    }
}

TEST_CASE("detail_preserving_stretch handles NaN, infinities and samples outside 0..1",
          "[detail_preserving_stretch]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        INFO(channels << " channels");
        Image image = field(channels == 3);
        const std::size_t width = image.width();
        const std::size_t nan_at = 200 * width + 200;
        const std::size_t white_at = 210 * width + 200;
        const std::size_t black_at = 220 * width + 200;
        const std::size_t above_at = 230 * width + 200;
        const std::size_t below_at = 240 * width + 200;
        for (std::size_t c = 0; c < channels; ++c) {
            image.plane(c)[nan_at] = std::numeric_limits<float>::quiet_NaN();
            image.plane(c)[white_at] = std::numeric_limits<float>::infinity();
            image.plane(c)[black_at] = -std::numeric_limits<float>::infinity();
            image.plane(c)[above_at] = 7.0F;
            image.plane(c)[below_at] = -0.5F;
        }
        const Image result = stretched(image, settings());
        for (std::size_t c = 0; c < channels; ++c) {
            CHECK(std::isnan(result.plane(c)[nan_at]));
            CHECK(result.plane(c)[white_at] == 1.0F);
            CHECK(result.plane(c)[black_at] == 0.0F);
            CHECK(result.plane(c)[above_at] == 1.0F);
            CHECK(result.plane(c)[below_at] == 0.0F);
            for (std::size_t i = 0; i < result.plane_size(); ++i) {
                if (i == nan_at) {
                    continue;
                }
                const float v = result.plane(c)[i];
                if (!(v >= 0.0F && v <= 1.0F)) {
                    FAIL("sample " << i << " is " << v);
                }
            }
        }
        // A pixel with one NaN channel keeps its other channels.
        if (channels == 3) {
            Image partial = field(true);
            partial.plane(1)[nan_at] = std::numeric_limits<float>::quiet_NaN();
            const Image partial_result = stretched(partial, settings());
            CHECK(std::isnan(partial_result.plane(1)[nan_at]));
            CHECK(std::isfinite(partial_result.plane(0)[nan_at]));
            CHECK(std::isfinite(partial_result.plane(2)[nan_at]));
        }
    }
    // The special values of every kind, everywhere.
    for (const std::size_t channels :
         {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
        Image image = field(channels == 3);
        if (channels != image.channels()) {
            Image other(image.width(), image.height(), channels);
            for (std::size_t c = 0; c < channels; ++c) {
                std::copy(image.plane(0).begin(), image.plane(0).end(), other.plane(c).begin());
            }
            image = other;
        }
        starbench::test::add_special_values(image, 4);
        const Image result = stretched(image, settings());
        for (std::size_t i = 0; i < result.sample_count(); ++i) {
            const float v = result.samples()[i];
            CHECK((std::isnan(v) || (v >= 0.0F && v <= 1.0F)));
        }
    }
}

TEST_CASE("detail_preserving_stretch refuses images without a sky and leaves stretched ones",
          "[detail_preserving_stretch]") {
    Image empty(32, 32, 1);
    CHECK_THROWS_WITH(stretched(empty, settings()), ContainsSubstring("no sample above 0"));
    // Raw counts as floats.
    Image counts = star_field(1.0, 64);
    for (float& sample : counts.samples()) {
        sample *= 1000.0F;
    }
    CHECK_THROWS_AS(stretched(counts, settings()), ProcessError);
    // An image stretched already, whose sky after the black point lies above the target, is
    // left as it is, with a caution.
    const Image linear = field(true);
    const Image once = stretched(linear, settings());
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
    const Image twice = stretched(once, settings(0.6, 0.5, 0.12), context);
    CHECK(identical(once, twice));
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions[0], ContainsSubstring("stretched already"));
}

TEST_CASE("detail_preserving_stretch reports what it measured", "[detail_preserving_stretch]") {
    const Image image = field(true);
    // A cast of the sky in red and blue, which Neutral background takes away.
    Image cast = image;
    for (float& sample : cast.plane(0)) {
        sample += 0.001F;
    }
    for (float& sample : cast.plane(2)) {
        sample += 0.0004F;
    }
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    stretched(cast, settings(), context);
    const std::shared_ptr<const DetailPreservingSettings> found = findings_of(cast, settings());
    REQUIRE(found != nullptr);
    CHECK(std::abs(found->offsets[0] - 0.001) < 1e-4);
    CHECK(found->offsets[1] == 0.0);
    CHECK(std::abs(found->offsets[2] - 0.0004) < 1e-4);
    CHECK(found->black_point < found->sky);
    CHECK(found->midtone > 0.0);
    CHECK(found->midtone < 0.5);
    CHECK(found->knee > 0.0);
    CHECK_FALSE(found->unchanged);
    // The settings for a user interface are the findings of the process.
    const DetailPreservingSettings shown =
        starbench::detail_preserving_stretch_settings(cast, settings());
    CHECK(shown.offsets == found->offsets);
    CHECK(shown.sky == found->sky);
    CHECK(shown.noise == found->noise);
    CHECK(shown.black_point == found->black_point);
    CHECK(shown.midtone == found->midtone);
    CHECK(shown.knee == found->knee);
    CHECK(shown.notes == messages);
    REQUIRE(messages.size() == 2);
    CHECK_THAT(messages[0], ContainsSubstring("for a neutral sky, lowered red by"));
    CHECK_THAT(messages[1], ContainsSubstring("black point"));
    CHECK_THAT(messages[1], ContainsSubstring("by half of the full amount at"));
    // Without Neutral background the offsets are 0 and the sky keeps its colour.
    ParameterSet keep = settings();
    keep.set("neutral_background", false);
    const DetailPreservingSettings kept = starbench::detail_preserving_stretch_settings(cast, keep);
    CHECK(kept.offsets == std::vector<double>{0.0, 0.0, 0.0});
    const Image coloured_sky = stretched(cast, keep);
    CHECK(median_of(region(brightness(coloured_sky), field_size, 380, 500, 20, 90)) > 0.0);
    CHECK(coloured_sky.plane(0)[50 * field_size + 400] > 0.0F);
    // Settings of another process are refused.
    CHECK_THROWS_AS(starbench::detail_preserving_stretch_settings(
                        cast, starbench::find_process("auto_stretch")->default_parameters()),
                    starbench::ParameterError);
}

TEST_CASE("detail_preserving_stretch does not depend on threads or tiles",
          "[detail_preserving_stretch]") {
    for (const bool colour : {false, true}) {
        Image image = field(colour, 7);
        starbench::test::add_special_values(image, 9);
        const ParameterSet set = settings();
        ExecutionContext one;
        one.thread_limit = 1;
        ExecutionContext many;
        many.thread_limit = 7;
        const Image reference = stretched(image, set, one);
        CHECK(identical(reference, stretched(image, set, many)));
        const starbench::detail::AdaptiveStretchPlan plan =
            starbench::detail::adaptive_stretch_plan(image, set, {});
        const std::size_t margin = starbench::detail::adaptive_stretch_margin(plan.layers);
        for (const std::size_t core : {std::size_t{100}, std::size_t{1000}}) {
            const std::size_t side = core + 2 * margin;
            INFO("core " << core);
            const Image tiled =
                starbench::detail::adaptive_stretch_on_cpu(image, plan, many, side * side);
            CHECK(identical(reference, tiled));
        }
        // The smallest cores on a part of the field (the edge of the galaxy, stars, the
        // special values), with the plan of the whole: one tile against tiles of 1 and 13
        // pixels.
        Image part(90, 70, image.channels());
        for (std::size_t c = 0; c < image.channels(); ++c) {
            for (std::size_t y = 0; y < part.height(); ++y) {
                for (std::size_t x = 0; x < part.width(); ++x) {
                    part.plane(c)[y * part.width() + x] =
                        image.plane(c)[(y + 230) * image.width() + x + 380];
                }
            }
        }
        starbench::test::add_special_values(part, 10);
        const Image whole = starbench::detail::adaptive_stretch_on_cpu(part, plan, many);
        for (const std::size_t core : {std::size_t{1}, std::size_t{13}}) {
            const std::size_t side = core + 2 * margin;
            INFO("core " << core);
            CHECK(identical(
                whole, starbench::detail::adaptive_stretch_on_cpu(part, plan, many, side * side)));
        }
    }
    // Images smaller than the reach of the smoothings, down to one pixel.
    for (const std::size_t size :
         {std::size_t{1}, std::size_t{2}, std::size_t{5}, std::size_t{40}}) {
        Image small = star_field(0.5, size);
        for (float& sample : small.samples()) {
            sample = std::max(sample, 1e-4F);
        }
        ExecutionContext one;
        one.thread_limit = 1;
        const Image result = stretched(small, settings(), one);
        for (const float v : result.samples()) {
            CHECK((v >= 0.0F && v <= 1.0F));
        }
    }
}

TEST_CASE("detail_preserving_stretch on a GPU device agrees with the CPU",
          "[detail_preserving_stretch][gpu]") {
    const double tolerance = starbench::detail::adaptive_stretch_gpu_tolerance;
    REQUIRE(stretch().declaration().gpu.has_value());
    CHECK(stretch().declaration().gpu->tolerance == tolerance);
    on_each_device([&](GpuDevice& device) {
        double largest = 0.0;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            Image image = field(channels == 3, 11);
            if (channels != image.channels()) {
                Image other(image.width(), image.height(), channels);
                for (std::size_t c = 0; c < channels; ++c) {
                    for (std::size_t i = 0; i < image.plane_size(); ++i) {
                        other.plane(c)[i] =
                            image.plane(0)[i] * (1.0F + 0.1F * static_cast<float>(c));
                    }
                }
                image = other;
            }
            for (const ParameterSet& set :
                 {settings(), plain(), settings(1.0, 0.0, 0.3), settings(0.3, 1.0, 0.05)}) {
                for (const std::size_t tile : {std::size_t{0}, std::size_t{200 * 200}}) {
                    const Image cpu = stretched(image, set);
                    ExecutionContext context;
                    context.gpu.device = &device;
                    context.gpu.max_tile_pixels = tile;
                    const Image gpu = stretched(image, set, context);
                    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                        const double difference =
                            std::abs(static_cast<double>(cpu.samples()[i]) - gpu.samples()[i]);
                        largest = std::max(largest, difference);
                        if (!(difference <= tolerance)) {
                            FAIL("sample " << i << " of " << channels << " channels: CPU "
                                           << cpu.samples()[i] << ", GPU " << gpu.samples()[i]);
                        }
                    }
                }
            }
        }
        // Scale separation from 3 to 7 layers, on a smaller image.
        const Image image = star_field(2.0, 300);
        for (const long long layers : {3LL, 7LL}) {
            ParameterSet set = settings();
            set.set("scale_separation", layers);
            const Image cpu = stretched(image, set);
            ExecutionContext context;
            context.gpu.device = &device;
            const Image gpu = stretched(image, set, context);
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                const double difference =
                    std::abs(static_cast<double>(cpu.samples()[i]) - gpu.samples()[i]);
                largest = std::max(largest, difference);
                CHECK(difference <= tolerance);
            }
        }
        // A sky closer to the black point than a float tells apart: three values a few steps
        // of a float apart, so that the black point lies between two of them.
        {
            Image flat(64, 64, 1);
            const float step = 0x1p-27F;
            for (std::size_t i = 0; i < flat.plane_size(); ++i) {
                flat.plane(0)[i] = 0.125F + (i % 3 == 0 ? -step : i % 3 == 1 ? 0.0F : 2.0F * step);
            }
            ParameterSet set = settings();
            set.set("highlight_protection", 0.0);
            set.set("background_target", 0.15);
            set.set("shadow_clipping", 0.5);
            const Image cpu = stretched(flat, set);
            ExecutionContext flat_context;
            flat_context.gpu.device = &device;
            const Image gpu = stretched(flat, set, flat_context);
            double spread = 0.0;
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                spread = std::max(spread, static_cast<double>(cpu.samples()[i]));
                const double difference =
                    std::abs(static_cast<double>(cpu.samples()[i]) - gpu.samples()[i]);
                largest = std::max(largest, difference);
                if (!(difference <= tolerance)) {
                    FAIL("sample " << i << " beside the black point: CPU " << cpu.samples()[i]
                                   << ", GPU " << gpu.samples()[i]);
                }
            }
            // The case means something only if the CPU stretched it.
            CHECK(spread > 0.1);
        }
        // Special values run on the CPU and give its result.
        Image special = field(true, 12);
        starbench::test::add_special_values(special, 13);
        ExecutionContext context;
        context.gpu.device = &device;
        starbench::GpuUse use;
        context.gpu.use = &use;
        CHECK(identical(stretched(special, settings()), stretched(special, settings(), context)));
        CHECK(use.processor.load());
        WARN("detail_preserving_stretch on " << device.info().name << ": largest difference "
                                             << largest << " (tolerance " << tolerance << ")");
    });
}

TEST_CASE("detail_preserving_stretch replays and follows the layers below",
          "[detail_preserving_stretch][document]") {
    // A step computed again gives the same samples.
    const Image image = field(true, 21);
    CHECK(identical(stretched(image, settings()), stretched(image, settings())));
    // As an adjustment layer it measures the composite below it at every render: brightening
    // the layer below moves the black point with it and the sky stays on the target.
    starbench::Document document(image);
    document.add_adjustment_layer(stretch(), settings(), "Stretch", 1);
    const std::vector<double> before = brightness(*document.render());
    CHECK(std::abs(median_of(before) - 0.15) < 0.004);
    Image expected = image;
    stretch().apply(expected, settings());
    CHECK(identical(*document.render(), expected));
    // A brighter layer below it, as after a change of the layers below.
    Image brighter = image;
    for (float& sample : brighter.samples()) {
        sample = sample * 0.5F + 0.003F;
    }
    document.add_pixel_layer(brighter, "Brighter", 1);
    const std::vector<double> after = brightness(*document.render());
    CHECK(std::abs(median_of(after) - 0.15) < 0.004);
}
