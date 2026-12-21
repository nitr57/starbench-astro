// SPDX-License-Identifier: GPL-3.0-or-later

// wavelet_sharpening. Expected results on small images are computed independently from the
// reference decomposition (multiscale_reference.h): the noise from the multiresolution support
// (reference_support_noise), the enhancement of each layer above its noise threshold, and the
// deringing bound from a brute-force local minimum and direct convolutions. Synthetic skies check
// what a user cares about: stars become smaller, the background noise does not grow, and no dark
// ring appears.

#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::Size;
using starbench::test::Star;

namespace {

const Process& sharpening() {
    const Process* process = starbench::find_process("wavelet_sharpening");
    REQUIRE(process != nullptr);
    return *process;
}

Image mono(const std::vector<float>& plane, Size size) {
    Image image(size.width, size.height, 1);
    std::copy(plane.begin(), plane.end(), image.plane(0).begin());
    return image;
}

std::vector<double> as_double(std::span<const float> plane) { return {plane.begin(), plane.end()}; }

/// The darkest value within a square of the given radius (clipped at the borders).
std::vector<double> brute_minimum(const std::vector<double>& plane, Size size, std::size_t radius) {
    std::vector<double> result(plane.size());
    const auto r = static_cast<std::ptrdiff_t>(radius);
    const auto width = static_cast<std::ptrdiff_t>(size.width);
    const auto height = static_cast<std::ptrdiff_t>(size.height);
    for (std::ptrdiff_t y = 0; y < height; ++y) {
        for (std::ptrdiff_t x = 0; x < width; ++x) {
            double darkest = std::numeric_limits<double>::infinity();
            for (std::ptrdiff_t v = std::max<std::ptrdiff_t>(0, y - r);
                 v <= std::min(height - 1, y + r); ++v) {
                for (std::ptrdiff_t u = std::max<std::ptrdiff_t>(0, x - r);
                     u <= std::min(width - 1, x + r); ++u) {
                    darkest = std::min(darkest, plane[static_cast<std::size_t>(v * width + u)]);
                }
            }
            result[static_cast<std::size_t>(y * width + x)] = darkest;
        }
    }
    return result;
}

/// The result for one plane computed from the reference decomposition (top of this file).
std::vector<double> expected_result(const std::vector<double>& plane, Size size,
                                    const ParameterSet& set) {
    const auto layers = static_cast<std::size_t>(set.integer("scales"));
    const auto planes =
        starbench::test::starlet_planes(plane, size, std::max<std::size_t>(layers, 2), {});
    const double sigma = starbench::test::reference_support_noise(plane, size, {});
    std::vector<double> change(plane.size(), 0.0);
    for (std::size_t j = 0; j < layers; ++j) {
        const double threshold =
            set.real("noise_threshold") * sigma * starbench::test::reference_noise_factor(j);
        const double gain =
            set.real("amount") * std::pow(set.real("falloff"), static_cast<double>(j));
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const double w = planes[j][i] - planes[j + 1][i];
            const double excess = std::max(std::abs(w) - threshold, 0.0);
            change[i] += gain * (w < 0.0 ? -excess : excess);
        }
    }
    const double deringing = set.real("deringing");
    std::vector<double> result(plane.size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        result[i] = plane[i] + change[i];
    }
    if (deringing == 0.0) {
        return result;
    }
    // The floor: the local minimum of c_2 (c_1 for one layer) within 2 (2^J - 1) pixels,
    // smoothed with the kernels of the first J scales.
    std::vector<double> floor =
        brute_minimum(planes[layers == 1 ? 1 : 2], size, 2 * ((std::size_t{1} << layers) - 1));
    for (std::size_t j = 0; j < layers; ++j) {
        floor = starbench::test::direct_convolution(floor, size, starbench::test::b3_weights(),
                                                    std::size_t{1} << j, {});
    }
    const double limit =
        set.real("noise_threshold") * sigma * starbench::test::reference_noise_factor(0);
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (!(change[i] < 0.0)) {
            continue;
        }
        const double texture = std::clamp(plane[i] - planes[1][i], -limit, limit);
        const double bound = std::min(plane[i], floor[i] + texture);
        if (result[i] < bound) {
            result[i] += deringing * (bound - result[i]);
        }
    }
    return result;
}

/// A 300 x 240 sky: background 0.1, 12 stars of 20 to 100 noise widths (sigma 1.6 pixels) and
/// Gaussian noise of the given sigma.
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

/// The robust spread of (plane - truth) over the pixels at least 15 pixels from every star and
/// 10 from the borders.
double background_noise(const Sky& s, std::span<const float> plane) {
    std::vector<double> differences;
    for (std::size_t i = 0; i < plane.size(); ++i) {
        const double x = static_cast<double>(i % s.size.width);
        const double y = static_cast<double>(i / s.size.width);
        if (x < 10 || y < 10 || x > static_cast<double>(s.size.width) - 11 ||
            y > static_cast<double>(s.size.height) - 11) {
            continue;
        }
        const bool far = std::all_of(s.stars.begin(), s.stars.end(), [&](const Star& star) {
            return std::hypot(x - star.x, y - star.y) >= 15.0;
        });
        if (far) {
            differences.push_back(static_cast<double>(plane[i]) - s.truth[i]);
        }
    }
    return starbench::test::robust_sigma(differences);
}

} // namespace

TEST_CASE("wavelet_sharpening declares its parameters", "[wavelet_sharpening]") {
    const auto& declaration = sharpening().declaration();
    CHECK(declaration.label == "Wavelet Sharpening");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.gpu.has_value());
    const std::vector<std::string> identifiers{"amount", "scales",  "noise_threshold",
                                               "colour", "falloff", "deringing"};
    REQUIRE(declaration.parameters.size() == identifiers.size());
    for (std::size_t i = 0; i < identifiers.size(); ++i) {
        CHECK(declaration.parameters[i].identifier == identifiers[i]);
        CHECK(declaration.parameters[i].advanced == (i >= 4));
    }
    const ParameterSet defaults = sharpening().default_parameters();
    CHECK(defaults.real("amount") == 1.0);
    CHECK(defaults.integer("scales") == 3);
    CHECK(defaults.real("noise_threshold") == 3.0);
    CHECK(defaults.choice("colour") == "each_channel");
    CHECK(defaults.real("falloff") == 1.0);
    CHECK(defaults.real("deringing") == 1.0);
    CHECK_FALSE(sharpening().check(defaults).has_value());

    ParameterSet set = sharpening().default_parameters();
    CHECK_THROWS_AS(set.set("amount", 0.0), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("scales", std::int64_t{6}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("deringing", 1.5), starbench::ParameterError);
}

TEST_CASE("wavelet_sharpening matches the reference computation", "[wavelet_sharpening]") {
    const Size size{37, 29};
    const auto truth =
        starbench::test::star_field(size, 0.2,
                                    {Star{.x = 12.0, .y = 10.0, .peak = 0.5, .width = 1.3},
                                     Star{.x = 27.0, .y = 20.0, .peak = 0.2, .width = 2.0}});
    const std::vector<float> noisy = starbench::test::with_noise(truth, 0.01, 3);
    const Image original = mono(noisy, size);
    const std::vector<double> input = as_double(original.plane(0));

    struct Case {
        double amount;
        std::int64_t scales;
        double noise_threshold;
        double falloff;
        double deringing;
    };
    for (const Case c :
         {Case{1.0, 3, 3.0, 1.0, 0.0}, Case{2.0, 1, 0.0, 1.0, 0.0}, Case{0.5, 5, 2.0, 0.5, 0.0},
          Case{1.0, 3, 3.0, 1.0, 1.0}, Case{3.0, 1, 3.0, 1.0, 1.0}, Case{1.5, 2, 1.0, 2.0, 0.5}}) {
        CAPTURE(c.amount, c.scales, c.noise_threshold, c.falloff, c.deringing);
        ParameterSet set = sharpening().default_parameters();
        set.set("amount", c.amount);
        set.set("scales", c.scales);
        set.set("noise_threshold", c.noise_threshold);
        set.set("falloff", c.falloff);
        set.set("deringing", c.deringing);
        Image image = original;
        sharpening().apply(image, set);
        const std::vector<double> expected = expected_result(input, size, set);
        // The engine stores the smoothed planes as floats: differences of a few 1e-7 against
        // the reference in double, multiplied by the gains of up to 3.
        for (std::size_t i = 0; i < input.size(); ++i) {
            CAPTURE(i);
            CHECK(std::abs(image.plane(0)[i] - expected[i]) <= 4e-6);
        }
    }
}

TEST_CASE("wavelet_sharpening makes stars smaller and leaves the noise", "[wavelet_sharpening]") {
    const double sigma = 0.002;
    const Sky s = sky(sigma, 5);
    const Image original = mono(s.noisy, s.size);
    Image image = original;
    sharpening().apply(image, sharpening().default_parameters());

    // The background noise grows by at most 2 percent (measured: 0.5): only coefficients above
    // 3 noise widths, 0.3 percent of the noise, are strengthened.
    const double before = background_noise(s, original.plane(0));
    const double after = background_noise(s, image.plane(0));
    CHECK(after < 1.02 * before);

    const std::vector<double> input = as_double(original.plane(0));
    const std::vector<double> result = as_double(image.plane(0));
    for (const Star& star : s.stars) {
        CAPTURE(star.peak / sigma);
        const double width_before =
            starbench::test::moment_fwhm(input, s.size, star.x, star.y, 6.0, s.background);
        const double width_after =
            starbench::test::moment_fwhm(result, s.size, star.x, star.y, 6.0, s.background);
        // The FWHM of 3.8 pixels shrinks by at least 5 percent (measured: 7 to 14).
        CHECK(width_after < 0.95 * width_before);
        // The core gains light: only the part of a coefficient above the noise threshold grows,
        // the core's large positive coefficients but hardly the faint negative ring around it.
        // Measured at the defaults: 1.5 to 1.6 times the flux within 8 pixels.
        const double flux_before =
            starbench::test::aperture_flux(input, s.size, star.x, star.y, 8.0, s.background);
        const double flux_after =
            starbench::test::aperture_flux(result, s.size, star.x, star.y, 8.0, s.background);
        CHECK(flux_after > 1.3 * flux_before);
        CHECK(flux_after < 1.8 * flux_before);
    }
}

TEST_CASE("wavelet_sharpening draws no dark ring with deringing", "[wavelet_sharpening]") {
    // A star without noise on an even background: the noise is measured as 0, so every
    // coefficient is strengthened, the case that draws the deepest ring.
    const Size size{80, 70};
    const double background = 0.1;
    const auto truth = starbench::test::star_field(
        size, background, {Star{.x = 40.3, .y = 34.6, .peak = 0.8, .width = 1.5}});
    const Image original = mono(starbench::test::as_floats(truth), size);
    for (const double amount : {1.0, 3.0}) {
        CAPTURE(amount);
        ParameterSet set = sharpening().default_parameters();
        set.set("amount", amount);
        Image dering = original;
        sharpening().apply(dering, set);
        set.set("deringing", 0.0);
        Image ringing = original;
        sharpening().apply(ringing, set);
        const auto darkest = [](const Image& image) {
            return static_cast<double>(
                *std::min_element(image.plane(0).begin(), image.plane(0).end()));
        };
        // Without deringing the ring reaches at least 2 percent of the peak below the
        // background; with it, nothing falls below the background beyond float rounding.
        CHECK(darkest(ringing) < background - 0.02 * 0.8);
        CHECK(darkest(dering) > background - 1e-6);
        // The star itself is sharpened all the same: the peak rises.
        const auto brightest = [](const Image& image) {
            return static_cast<double>(
                *std::max_element(image.plane(0).begin(), image.plane(0).end()));
        };
        CHECK(brightest(dering) > brightest(original) + 0.1 * amount * 0.8);
    }
}

TEST_CASE("wavelet_sharpening keeps the colour in brightness mode", "[wavelet_sharpening]") {
    const double sigma = 0.004;
    const Sky s = sky(sigma, 8);
    Image original(s.size.width, s.size.height, 3);
    const double tint[3] = {1.0, 0.8, 0.55};
    for (std::size_t c = 0; c < 3; ++c) {
        std::vector<double> tinted(s.truth.size());
        for (std::size_t i = 0; i < tinted.size(); ++i) {
            tinted[i] = tint[c] * s.truth[i];
        }
        const std::vector<float> plane =
            starbench::test::with_noise(tinted, sigma, 30 + static_cast<unsigned>(c));
        std::copy(plane.begin(), plane.end(), original.plane(c).begin());
    }
    ParameterSet set = sharpening().default_parameters();
    set.set("colour", std::string("brightness"));
    Image image = original;
    sharpening().apply(image, set);
    // Every pixel (all are above 0 here) keeps the ratios between its channels; the brightest
    // pixels of the stars do change.
    std::size_t changed = 0;
    for (std::size_t i = 0; i < s.size.count(); ++i) {
        const double r = original.plane(0)[i];
        const double g = original.plane(1)[i];
        const double b = original.plane(2)[i];
        REQUIRE(std::min({r, g, b}) > 0.0);
        CHECK_THAT(static_cast<double>(image.plane(0)[i]) / image.plane(1)[i],
                   WithinRel(r / g, 1e-6));
        CHECK_THAT(static_cast<double>(image.plane(2)[i]) / image.plane(1)[i],
                   WithinRel(b / g, 1e-6));
        changed += image.plane(1)[i] != original.plane(1)[i] ? 1U : 0U;
    }
    CHECK(changed > 100);

    // Each channel: every channel is the mono result of that channel.
    Image each = original;
    sharpening().apply(each, sharpening().default_parameters());
    for (std::size_t c = 0; c < 3; ++c) {
        Image single(s.size.width, s.size.height, 1);
        std::copy(original.plane(c).begin(), original.plane(c).end(), single.plane(0).begin());
        sharpening().apply(single, sharpening().default_parameters());
        CHECK(std::equal(single.plane(0).begin(), single.plane(0).end(), each.plane(c).begin()));
    }
}

TEST_CASE("wavelet_sharpening guards the brightness beside a border of black as the reference",
          "[wavelet_sharpening][brightness_guard]") {
    // The images of multiscale_reference.h with a border of black: the guard takes the sky noise
    // of the brightness without the black (reference_brightness_noise). A measurement that took
    // the black would find no noise and scale the channels by the ratio where the reference adds
    // the change; the check against the guard with no noise tells the two apart.
    for (const bool large : {false, true}) {
        CAPTURE(large);
        const Size size =
            large ? starbench::test::large_border_size : starbench::test::small_border_size;
        const std::vector<std::vector<float>> planes =
            large ? starbench::test::large_border_image() : starbench::test::small_border_image();
        Image image(size.width, size.height, 3);
        std::vector<double> brightness(size.count());
        for (std::size_t c = 0; c < 3; ++c) {
            std::copy(planes[c].begin(), planes[c].end(), image.plane(c).begin());
        }
        for (std::size_t i = 0; i < size.count(); ++i) {
            brightness[i] = (static_cast<double>(planes[0][i]) + planes[1][i] + planes[2][i]) / 3.0;
        }
        const double sigma = starbench::test::reference_brightness_noise(brightness, size);
        ParameterSet set = sharpening().default_parameters();
        set.set("colour", std::string("brightness"));
        set.set("noise_threshold", 0.0);
        set.set("deringing", 0.0);
        sharpening().apply(image, set);
        std::vector<std::vector<float>> after;
        for (std::size_t c = 0; c < 3; ++c) {
            after.emplace_back(image.plane(c).begin(), image.plane(c).end());
        }
        const auto agreement =
            starbench::test::reference_guard_agreement(planes, after, sigma, 0.0);
        CAPTURE(sigma, agreement.largest, agreement.other, agreement.changed);
        CHECK(agreement.largest <= 4e-5);
        CHECK(agreement.other > 0.01);
        CHECK(agreement.changed >= (large ? 1000U : 30U));
    }
}

TEST_CASE("wavelet_sharpening leaves even images and special values alone",
          "[wavelet_sharpening]") {
    // A constant image has no detail: nothing changes, bit for bit.
    Image constant(40, 30, 3);
    for (float& sample : constant.samples()) {
        sample = 0.3F;
    }
    for (const char* colour : {"each_channel", "brightness"}) {
        CAPTURE(colour);
        ParameterSet set = sharpening().default_parameters();
        set.set("colour", std::string(colour));
        Image image = constant;
        sharpening().apply(image, set);
        CHECK(starbench::test::identical(image, constant));

        // NaN and infinities keep their values; nothing else becomes NaN or infinite.
        Image special = starbench::test::varied_image(61, 47, 3, 5);
        starbench::test::add_special_values(special, 5);
        // Huge finite values are left out so that the result stays finite.
        for (float& sample : special.samples()) {
            if (std::isfinite(sample) && std::abs(sample) > 100.0F) {
                sample = 0.5F;
            }
        }
        Image result = special;
        sharpening().apply(result, set);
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
    sharpening().apply(result, sharpening().default_parameters());
    CHECK(starbench::test::identical(result, empty));
}

TEST_CASE("wavelet_sharpening cancelled midway leaves the image untouched",
          "[wavelet_sharpening]") {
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
    CHECK_THROWS_AS(sharpening().apply(image, sharpening().default_parameters(), context),
                    starbench::ProcessCancelled);
    CHECK(starbench::test::identical(image, original));
}
