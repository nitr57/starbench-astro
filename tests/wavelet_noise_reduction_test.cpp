// SPDX-License-Identifier: GPL-3.0-or-later

// wavelet_noise_reduction. Expected results on small images are computed independently from the
// reference decomposition (multiscale_reference.h): the noise from the multiresolution support
// (reference_support_noise), thresholds per layer, soft or hard shrinkage, and the input minus the
// removed part. Synthetic skies (Gaussian stars on a flat background with Gaussian noise of known
// sigma) check what a user cares about: how much the background noise drops, and that the stars
// keep their flux and peak.

#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "multiscale_reference.h"
#include "processes/wavelet_fast.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::Size;
using starbench::test::Star;

namespace {

const Process& reduction() {
    const Process* process = starbench::find_process("wavelet_noise_reduction");
    REQUIRE(process != nullptr);
    return *process;
}

Image mono(const std::vector<float>& plane, Size size) {
    Image image(size.width, size.height, 1);
    std::copy(plane.begin(), plane.end(), image.plane(0).begin());
    return image;
}

std::vector<double> as_double(std::span<const float> plane) { return {plane.begin(), plane.end()}; }

/// The result for one plane computed from the reference decomposition (top of this file).
std::vector<double> expected_result(const std::vector<double>& plane, Size size,
                                    const ParameterSet& set, double factor = 1.0) {
    const auto layers = static_cast<std::size_t>(set.integer("scales"));
    const auto planes = starbench::test::starlet_planes(plane, size, layers, {});
    const double sigma = starbench::test::reference_support_noise(plane, size, {});
    const bool hard = set.choice("shrinkage") == "hard";
    const double amount =
        factor < 1.0 ? set.real("amount") * factor : 1.0 - (1.0 - set.real("amount")) / factor;
    std::vector<double> result = plane;
    for (std::size_t j = 0; j < layers; ++j) {
        const double noise_width = sigma * starbench::test::reference_noise_factor(j);
        const double threshold = factor * set.real("strength") *
                                 std::pow(set.real("falloff"), static_cast<double>(j)) *
                                 noise_width;
        std::vector<double> details(plane.size());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            details[i] = planes[j][i] - planes[j + 1][i];
        }
        // The support: 1 within a square of 4 * 2^j pixels (clipped at the borders) around a
        // coefficient above max(threshold, 4 noise widths), else 0; smoothed with the layer's
        // B3 filter.
        const double level = std::max(threshold, 4.0 * noise_width);
        const auto radius = static_cast<std::ptrdiff_t>(std::size_t{4} << j);
        std::vector<double> support(plane.size(), 0.0);
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const auto row = static_cast<std::ptrdiff_t>(y);
                const auto column = static_cast<std::ptrdiff_t>(x);
                const auto height = static_cast<std::ptrdiff_t>(size.height);
                const auto width = static_cast<std::ptrdiff_t>(size.width);
                for (std::ptrdiff_t v = std::max<std::ptrdiff_t>(0, row - radius);
                     v <= std::min(height - 1, row + radius); ++v) {
                    for (std::ptrdiff_t u = std::max<std::ptrdiff_t>(0, column - radius);
                         u <= std::min(width - 1, column + radius); ++u) {
                        if (std::abs(details[static_cast<std::size_t>(v * width + u)]) > level) {
                            support[y * size.width + x] = 1.0;
                        }
                    }
                }
            }
        }
        const std::vector<double> near = starbench::test::direct_convolution(
            support, size, starbench::test::b3_weights(), std::size_t{1} << j, {});
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const double w = details[i];
            double removed = 0.0;
            if (hard) {
                removed = std::abs(w) > threshold ? 0.0 : w;
            } else {
                removed = std::max(-threshold, std::min(threshold, w));
            }
            result[i] -= amount * removed * (1.0 - near[i]);
        }
    }
    return result;
}

/// A 300 x 240 sky: background 0.1, 12 stars of 20 to 100 noise widths (sigma 1.6 pixels), at
/// least 40 pixels apart and from the borders, and Gaussian noise of the given sigma.
struct Sky {
    Size size{300, 240};
    double background = 0.1;
    std::vector<Star> stars;
    std::vector<double> truth;
    std::vector<float> noisy;
};

Sky sky(double sigma, unsigned seed) {
    Sky result;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 4; ++column) {
            const double peak = sigma * (20.0 + 80.0 * (row * 4 + column) / 11.0);
            result.stars.push_back(Star{.x = 45.0 + 70.0 * column + 0.3 * row,
                                        .y = 45.0 + 75.0 * row + 0.4 * column,
                                        .peak = peak,
                                        .width = 1.6});
        }
    }
    result.truth = starbench::test::star_field(result.size, result.background, result.stars);
    result.noisy = starbench::test::with_noise(result.truth, sigma, seed);
    return result;
}

/// Whether pixel i is at least 15 pixels from every star and 10 from the borders.
bool is_background(const Sky& s, std::size_t i) {
    const double x = static_cast<double>(i % s.size.width);
    const double y = static_cast<double>(i / s.size.width);
    if (x < 10 || y < 10 || x > static_cast<double>(s.size.width) - 11 ||
        y > static_cast<double>(s.size.height) - 11) {
        return false;
    }
    return std::all_of(s.stars.begin(), s.stars.end(), [&](const Star& star) {
        return std::hypot(x - star.x, y - star.y) >= 15.0;
    });
}

/// The standard deviation of (plane - truth) over the background pixels.
double background_noise(const Sky& s, std::span<const float> plane) {
    double sum = 0.0;
    double squares = 0.0;
    std::size_t n = 0;
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (is_background(s, i)) {
            const double d = static_cast<double>(plane[i]) - s.truth[i];
            sum += d;
            squares += d * d;
            ++n;
        }
    }
    const double mean = sum / static_cast<double>(n);
    return std::sqrt(squares / static_cast<double>(n) - mean * mean);
}

} // namespace

TEST_CASE("wavelet_noise_reduction declares its parameters", "[wavelet_noise_reduction]") {
    const auto& declaration = reduction().declaration();
    CHECK(declaration.label == "Wavelet Noise Reduction");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.gpu.has_value());
    const std::vector<std::string> identifiers{"strength",  "scales",    "amount",
                                               "colour",    "falloff",   "colour_strength",
                                               "shrinkage", "protection"};
    REQUIRE(declaration.parameters.size() == identifiers.size());
    for (std::size_t i = 0; i < identifiers.size(); ++i) {
        CHECK(declaration.parameters[i].identifier == identifiers[i]);
        CHECK(declaration.parameters[i].advanced == (i >= 4));
    }
    const ParameterSet defaults = reduction().default_parameters();
    CHECK(defaults.real("strength") == 2.5);
    CHECK(defaults.integer("scales") == 4);
    CHECK(defaults.real("amount") == 0.7);
    CHECK(defaults.choice("colour") == "brightness_and_colour");
    CHECK(defaults.real("falloff") == 0.6);
    CHECK(defaults.real("colour_strength") == 1.5);
    CHECK(defaults.choice("shrinkage") == "soft");
    CHECK(defaults.real("protection") == 0.0);

    ParameterSet set = reduction().default_parameters();
    CHECK_THROWS_AS(set.set("strength", 0.4), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("scales", std::int64_t{7}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("amount", 0.0), starbench::ParameterError);
    set.set("protection", 5.0);
    const auto problem = reduction().check(set);
    REQUIRE(problem.has_value());
    CHECK_THAT(*problem, ContainsSubstring("at least 10"));
    set.set("protection", 10.0);
    CHECK_FALSE(reduction().check(set).has_value());
}

TEST_CASE("wavelet_noise_reduction matches the reference computation",
          "[wavelet_noise_reduction]") {
    const Size size{37, 29};
    const auto truth = starbench::test::star_field(
        size, 0.2, {Star{.x = 12.0, .y = 10.0, .peak = 0.5, .width = 1.3}});
    const std::vector<float> noisy = starbench::test::with_noise(truth, 0.02, 3);
    const Image original = mono(noisy, size);
    const std::vector<double> input = as_double(original.plane(0));

    struct Case {
        double strength;
        std::int64_t scales;
        double amount;
        double falloff;
        const char* shrinkage;
    };
    for (const Case c : {Case{2.5, 4, 0.7, 0.6, "soft"}, Case{3.0, 2, 1.0, 1.0, "soft"},
                         Case{1.0, 6, 0.3, 0.4, "soft"}, Case{3.0, 3, 0.9, 0.8, "hard"}}) {
        CAPTURE(c.strength, c.scales, c.amount, c.falloff, c.shrinkage);
        ParameterSet set = reduction().default_parameters();
        set.set("strength", c.strength);
        set.set("scales", c.scales);
        set.set("amount", c.amount);
        set.set("falloff", c.falloff);
        set.set("shrinkage", std::string(c.shrinkage));
        Image image = original;
        reduction().apply(image, set);
        const std::vector<double> expected = expected_result(input, size, set);
        // The engine stores the smoothed planes as floats: differences of a few 1e-8 against the
        // reference in double. With hard thresholding, a coefficient within that of its
        // threshold may fall on the other side; that may happen at a few pixels.
        std::size_t off = 0;
        for (std::size_t i = 0; i < input.size(); ++i) {
            if (!(std::abs(image.plane(0)[i] - expected[i]) <= 2e-6)) {
                ++off;
            }
        }
        CHECK(off <= (std::string(c.shrinkage) == "hard" ? 3U : 0U));
    }
}

TEST_CASE("wavelet_noise_reduction scales Amount below, at and above colour strength one",
          "[wavelet_noise_reduction]") {
    const Size size{37, 29};
    const auto noise = starbench::test::with_noise(std::vector<double>(size.count(), 0.1), 0.02, 7);
    Image original(size.width, size.height, 3);
    for (std::size_t i = 0; i < size.count(); ++i) {
        // I2 = (R - B) / 2 is the noisy plane.
        original.plane(0)[i] = 2.0F * noise[i];
        original.plane(1)[i] = noise[i];
        original.plane(2)[i] = 0.0F;
    }
    for (const double factor : {0.5, 1.0, 1.5}) {
        CAPTURE(factor);
        ParameterSet set = reduction().default_parameters();
        set.set("amount", 0.2);
        set.set("colour_strength", factor);
        Image image = original;
        reduction().apply(image, set);
        const auto expected = expected_result(as_double(noise), size, set, factor);
        for (std::size_t i = 0; i < size.count(); ++i) {
            const double actual = (image.plane(0)[i] - image.plane(2)[i]) / 2.0;
            REQUIRE_THAT(actual, WithinAbs(expected[i], 2e-6));
        }
    }
}

TEST_CASE("wavelet_noise_reduction lowers the background noise and keeps the stars",
          "[wavelet_noise_reduction]") {
    for (const double sigma : {0.002, 0.02}) {
        CAPTURE(sigma);
        const Sky s = sky(sigma, 7);
        const Image original = mono(s.noisy, s.size);

        // The noise estimate the process uses finds the true sigma; the support leaves the 12
        // stars out.
        const double estimate = starbench::detail::noise_sigma(
            original.plane(0), {s.size.width, s.size.height}, {}, {});
        CHECK_THAT(estimate, WithinRel(sigma, 0.02));

        Image image = original;
        reduction().apply(image, reduction().default_parameters());
        const double before = background_noise(s, original.plane(0));
        const double after = background_noise(s, image.plane(0));
        CHECK_THAT(before, WithinRel(sigma, 0.03));
        // Measured: the defaults lower white noise to about 0.34 of its width; from one noise
        // pattern to the next the factor lies between 0.31 and 0.36.
        CHECK(after < 0.4 * before);
        CHECK(after > 0.25 * before);

        const std::vector<double> result = as_double(image.plane(0));
        const std::vector<double> input = as_double(original.plane(0));
        for (const Star& star : s.stars) {
            CAPTURE(star.peak / sigma);
            const double flux_before =
                starbench::test::aperture_flux(input, s.size, star.x, star.y, 8.0, s.background);
            const double flux_after =
                starbench::test::aperture_flux(result, s.size, star.x, star.y, 8.0, s.background);
            const double flux_true =
                starbench::test::aperture_flux(s.truth, s.size, star.x, star.y, 8.0, s.background);
            // The flux of a star stays within 2.5 percent of the input's: the support (step 4 of
            // the process) keeps the ring of each star. Measured over 6 noise patterns: at most
            // +1.6 percent for the faintest stars, 0.2 percent for the brightest. Against the
            // truth, the aperture of 200 pixels adds noise of 14 sigma, up to 3.5 percent of
            // the flux of the faintest star, on both.
            CHECK_THAT(flux_after, WithinRel(flux_before, 0.025));
            CHECK_THAT(flux_after, WithinRel(flux_true, 0.08));
            // The peak, the brightest pixel near the star, stays within 2 percent (measured:
            // unchanged): the support keeps the core of every star.
            double peak_before = 0.0;
            double peak_after = 0.0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const auto i =
                        static_cast<std::size_t>(std::lround(star.y) + dy) * s.size.width +
                        static_cast<std::size_t>(std::lround(star.x) + dx);
                    peak_before = std::max(peak_before, input[i] - s.background);
                    peak_after = std::max(peak_after, result[i] - s.background);
                }
            }
            CHECK(peak_after > 0.98 * peak_before);
            CHECK(peak_after < 1.02 * peak_before);
        }
    }
}

TEST_CASE("wavelet_noise_reduction protects bright areas when asked", "[wavelet_noise_reduction]") {
    // A broad, bright glow (a galaxy core: 50 noise widths, sigma 12 pixels) next to the stars.
    // The support keeps its coarse shape, but its fine layers lie within the noise and are
    // smoothed unless protected.
    const double sigma = 0.002;
    Sky s = sky(sigma, 9);
    const Star glow{.x = 150.0, .y = 120.0, .peak = 50.0 * sigma, .width = 12.0};
    s.stars.push_back(glow);
    s.truth = starbench::test::star_field(s.size, s.background, s.stars);
    s.noisy = starbench::test::with_noise(s.truth, sigma, 9);
    const Image original = mono(s.noisy, s.size);
    ParameterSet set = reduction().default_parameters();
    set.set("protection", 15.0);
    Image image = original;
    reduction().apply(image, set);
    Image unprotected = original;
    reduction().apply(unprotected, reduction().default_parameters());
    // Within 8 pixels of the centre of the glow (more than 30 noise widths above the
    // background, twice the protection) every pixel is left exactly as it was; without
    // protection nearly every one changes.
    std::size_t kept = 0;
    std::size_t changed = 0;
    std::size_t inside = 0;
    for (std::size_t i = 0; i < s.size.count(); ++i) {
        const double x = static_cast<double>(i % s.size.width);
        const double y = static_cast<double>(i / s.size.width);
        if (std::hypot(x - glow.x, y - glow.y) <= 8.0) {
            ++inside;
            kept += image.plane(0)[i] == original.plane(0)[i] ? 1U : 0U;
            changed += unprotected.plane(0)[i] != original.plane(0)[i] ? 1U : 0U;
        }
    }
    CHECK(kept == inside);
    CHECK(changed > inside * 9 / 10);
    // The background, from 30 pixels of the glow on (below 1.1 noise widths of glow), is
    // treated as without protection.
    const auto far_noise = [&](const Image& result) {
        std::vector<double> differences;
        for (std::size_t i = 0; i < s.size.count(); ++i) {
            const double x = static_cast<double>(i % s.size.width);
            const double y = static_cast<double>(i / s.size.width);
            if (is_background(s, i) && std::hypot(x - glow.x, y - glow.y) >= 30.0) {
                differences.push_back(static_cast<double>(result.plane(0)[i]) - s.truth[i]);
            }
        }
        return starbench::test::robust_sigma(differences);
    };
    CHECK_THAT(far_noise(image), WithinRel(far_noise(unprotected), 0.01));
    CHECK(far_noise(image) < 0.4 * far_noise(original));
}

TEST_CASE("wavelet_noise_reduction treats brightness and colour separately",
          "[wavelet_noise_reduction]") {
    const double sigma = 0.01;
    const Sky s = sky(sigma, 11);
    Image original(s.size.width, s.size.height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const std::vector<float> plane =
            starbench::test::with_noise(s.truth, sigma, 20 + static_cast<unsigned>(c));
        std::copy(plane.begin(), plane.end(), original.plane(c).begin());
    }
    // Colour noise: the spread of R - B over the background.
    const auto colour_noise = [&](const Image& image) {
        std::vector<double> differences;
        for (std::size_t i = 0; i < s.size.count(); ++i) {
            if (is_background(s, i)) {
                differences.push_back(static_cast<double>(image.plane(0)[i]) -
                                      static_cast<double>(image.plane(2)[i]));
            }
        }
        return starbench::test::robust_sigma(differences);
    };
    Image separate = original;
    reduction().apply(separate, reduction().default_parameters());
    ParameterSet each = reduction().default_parameters();
    each.set("colour", std::string("each_channel"));
    Image alike = original;
    reduction().apply(alike, each);
    const double before = colour_noise(original);
    CHECK(colour_noise(alike) < 0.4 * before);
    // Colour strength 1.5 removes more of the colour noise.
    CHECK(colour_noise(separate) < 0.8 * colour_noise(alike));

    // The brightness noise drops in both modes.
    for (const Image* image : {&separate, &alike}) {
        double before_sum = 0.0;
        double after_sum = 0.0;
        for (std::size_t c = 0; c < 3; ++c) {
            before_sum += background_noise(s, original.plane(c));
            after_sum += background_noise(s, image->plane(c));
        }
        CHECK(after_sum < 0.45 * before_sum);
    }

    // In each_channel mode, every channel is the mono result of that channel.
    for (std::size_t c = 0; c < 3; ++c) {
        Image single(s.size.width, s.size.height, 1);
        std::copy(original.plane(c).begin(), original.plane(c).end(), single.plane(0).begin());
        reduction().apply(single, each);
        CHECK(std::equal(single.plane(0).begin(), single.plane(0).end(), alike.plane(c).begin()));
    }
}

TEST_CASE("wavelet_noise_reduction leaves noiseless images and special values alone",
          "[wavelet_noise_reduction]") {
    // A constant image has no noise to measure: nothing changes, bit for bit.
    Image constant(40, 30, 3);
    for (float& sample : constant.samples()) {
        sample = 0.3F;
    }
    Image image = constant;
    reduction().apply(image, reduction().default_parameters());
    CHECK(starbench::test::identical(image, constant));

    // NaN and infinities keep their values; nothing else becomes NaN or infinite.
    for (const char* colour : {"brightness_and_colour", "each_channel"}) {
        CAPTURE(colour);
        Image special = starbench::test::varied_image(61, 47, 3, 5);
        starbench::test::add_special_values(special, 5);
        // Huge finite values are left out so that the result stays finite.
        for (float& sample : special.samples()) {
            if (std::isfinite(sample) && std::abs(sample) > 100.0F) {
                sample = 0.5F;
            }
        }
        ParameterSet set = reduction().default_parameters();
        set.set("colour", std::string(colour));
        Image result = special;
        reduction().apply(result, set);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i < special.plane_size(); ++i) {
                const float in = special.plane(c)[i];
                const float out = result.plane(c)[i];
                if (!std::isfinite(in)) {
                    CHECK(std::bit_cast<std::uint32_t>(out) == std::bit_cast<std::uint32_t>(in));
                } else {
                    CHECK(std::isfinite(out));
                }
            }
        }
    }

    // A channel without any finite value stays as it is.
    Image empty(20, 10, 1);
    for (float& sample : empty.samples()) {
        sample = std::numeric_limits<float>::quiet_NaN();
    }
    Image result = empty;
    reduction().apply(result, reduction().default_parameters());
    CHECK(starbench::test::identical(result, empty));
}

TEST_CASE("wavelet_noise_reduction cancelled midway leaves the image untouched",
          "[wavelet_noise_reduction]") {
    const Sky s = sky(0.01, 13);
    const Image original = mono(s.noisy, s.size);
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        if (fraction > 0.5) {
            cancel = true;
        }
    };
    Image image = original;
    CHECK_THROWS_AS(reduction().apply(image, reduction().default_parameters(), context),
                    starbench::ProcessCancelled);
    CHECK(starbench::test::identical(image, original));
}

TEST_CASE("wavelets share exact measurements by input version and colour mode",
          "[wavelet_noise_reduction][wavelet_sharpening]") {
    Image input = starbench::test::varied_image(91, 67, 3, 42);
    input.samples()[19] = std::numeric_limits<float>::quiet_NaN();
    starbench::Document source(input);
    const auto pixels = source.layer(source.active_layer()).pixels();
    ExecutionContext context;
    context.immutable_input = pixels;
    const auto lookup = [&](bool joint) {
        return starbench::detail::WaveletMeasurementRun(*pixels, joint, context).values;
    };
    REQUIRE_FALSE(lookup(true).sigma[0]);
    const auto* sharpen = starbench::find_process("wavelet_sharpening");
    REQUIRE(sharpen);
    auto settings = sharpen->default_parameters();
    settings.set("colour", std::string("brightness"));
    auto first = source;
    first.apply(*sharpen, settings);
    const auto brightness = lookup(true);
    REQUIRE(brightness.masked);
    REQUIRE(brightness.sigma[0]);
    REQUIRE(brightness.guard_sigma);
    CHECK(*brightness.guard_sigma > 0.0);
    CHECK_FALSE(brightness.sigma[1]);
    CHECK_FALSE(brightness.background[0]);
    CHECK_FALSE(lookup(false).sigma[0]);

    auto protect = reduction().default_parameters();
    protect.set("protection", 15.0);
    Image reference = input;
    reduction().apply(reference, protect);
    auto next = source;
    next.apply(reduction(), protect);
    CHECK(starbench::test::identical(next.flattened_image(), reference));
    const auto complete = lookup(true);
    CHECK(complete.sigma[0] == brightness.sigma[0]);
    CHECK(complete.guard_sigma == brightness.guard_sigma);
    CHECK(complete.background[0]);
    CHECK(complete.sigma[1]);
    CHECK(complete.sigma[2]);
    CHECK_FALSE(lookup(false).sigma[0]);
    const auto changed = first.layer(first.active_layer()).pixels();
    context.immutable_input = changed;
    CHECK_FALSE(starbench::detail::WaveletMeasurementRun(*changed, true, context).values.sigma[0]);
}
