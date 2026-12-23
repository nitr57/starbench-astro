// SPDX-License-Identifier: GPL-3.0-or-later

// brightness_selection (Range Selection) against weights computed here: the band between the
// limits, the smooth step beyond them, hard edges, special values, inverting, the checks of the
// parameters, the blur, the values as the samples and as shown stretched, the luminance of colour
// images, the other sources of the value (lightness, channels, brightest and darkest channel,
// saturation), infinite samples before and after the display stretch, scaling by the value and the
// order of the steps, the mean kept by the blur, the same result on any number of threads, the
// values and weights for drawing them, and parameter sets of the process before it had sources and
// scaling, which give the same images as then.

#include "test_support.h"

#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/selection_curve.h>
#include <starbench/statistics.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& brightness_selection() {
    const Process* process = starbench::find_process("brightness_selection");
    REQUIRE(process != nullptr);
    return *process;
}

struct Settings {
    double lower = 0.5;
    double upper = 1.0;
    double softness = 0.1;
    double blur = 0.0;
    bool invert = false;
    std::string brightness = "samples";
    std::string source = "luminance";
    bool screening = false;
};

ParameterSet parameters_of(const Settings& settings) {
    ParameterSet parameters = brightness_selection().default_parameters();
    parameters.set("lower", settings.lower);
    parameters.set("upper", settings.upper);
    parameters.set("softness", settings.softness);
    parameters.set("blur", settings.blur);
    parameters.set("invert", settings.invert);
    parameters.set("brightness", settings.brightness);
    parameters.set("source", settings.source);
    parameters.set("screening", settings.screening);
    return parameters;
}

Image select(Image image, const Settings& settings) {
    brightness_selection().apply(image, parameters_of(settings));
    REQUIRE(image.channels() == 1);
    return image;
}

/// The weight of a value: 1 between the limits, the smooth step 3 u^2 - 2 u^3 over the softness
/// beyond them (u falling from 1 at the limit to 0 at the softness), 0 further out and for NaN;
/// the value is first limited to 0..1. Scaling multiplies by that value, inverting comes last.
double expected_weight(double brightness, const Settings& settings) {
    double weight = 0.0;
    if (!std::isnan(brightness)) {
        const double b = std::clamp(brightness, 0.0, 1.0);
        const double beyond = b < settings.lower   ? settings.lower - b
                              : b > settings.upper ? b - settings.upper
                                                   : 0.0;
        if (beyond == 0.0) {
            weight = 1.0;
        } else if (settings.softness > 0.0 && beyond < settings.softness) {
            const double u = 1.0 - beyond / settings.softness;
            weight = 3.0 * u * u - 2.0 * u * u * u;
        }
        if (settings.screening) {
            weight *= b;
        }
    }
    return settings.invert ? 1.0 - weight : weight;
}

/// A single-channel image with samples spread over -0.2..1.2, the limits of the settings and
/// the points halfway through the soft transitions, and special values.
Image test_image(const Settings& settings) {
    Image image(37, 23, 1);
    std::mt19937 generator(5);
    std::uniform_real_distribution<float> distribution(-0.2F, 1.2F);
    for (float& sample : image.samples()) {
        sample = distribution(generator);
    }
    auto samples = image.samples();
    const std::vector<double> special{settings.lower,
                                      settings.upper,
                                      settings.lower - settings.softness,
                                      settings.upper + settings.softness,
                                      settings.lower - settings.softness / 2.0,
                                      settings.upper + settings.softness / 2.0,
                                      0.0,
                                      1.0};
    for (std::size_t i = 0; i < special.size(); ++i) {
        samples[i] = static_cast<float>(special[i]);
    }
    samples[special.size()] = std::numeric_limits<float>::quiet_NaN();
    samples[special.size() + 1] = std::numeric_limits<float>::infinity();
    samples[special.size() + 2] = -std::numeric_limits<float>::infinity();
    samples[special.size() + 3] = -std::numeric_limits<float>::quiet_NaN();
    return image;
}

void check_against_expected(const Image& image, const Settings& settings) {
    const Image result = select(image, settings);
    const auto weights = result.plane(0);
    const auto samples = image.plane(0);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        CAPTURE(i, samples[i]);
        const double expected = expected_weight(static_cast<double>(samples[i]), settings);
        REQUIRE(std::abs(static_cast<double>(weights[i]) - expected) <= 1e-6);
        REQUIRE((weights[i] >= 0.0F && weights[i] <= 1.0F));
    }
}

} // namespace

TEST_CASE("brightness_selection declares its parameters", "[brightness_selection]") {
    const auto& declaration = brightness_selection().declaration();
    CHECK(declaration.label == "Range Selection");
    CHECK(declaration.keeps_size);
    CHECK(declaration.makes_selection);
    CHECK_FALSE(declaration.keeps_linearity);
    const ParameterSet defaults = brightness_selection().default_parameters();
    CHECK(defaults.real("lower") == 0.5);
    CHECK(defaults.real("upper") == 1.0);
    CHECK(defaults.real("softness") == 0.1);
    CHECK(defaults.real("blur") == 0.0);
    CHECK_FALSE(defaults.boolean("invert"));
    CHECK(defaults.choice("brightness") == "stretched");
    CHECK(defaults.choice("source") == "luminance");
    CHECK_FALSE(defaults.boolean("screening"));
}

TEST_CASE("brightness_selection selects the band with smooth steps at both limits",
          "[brightness_selection]") {
    for (const Settings& settings : {Settings{.lower = 0.3, .upper = 0.7, .softness = 0.1},
                                     Settings{.lower = 0.2, .upper = 0.25, .softness = 0.5},
                                     Settings{.lower = 0.5, .upper = 0.5, .softness = 0.05},
                                     Settings{.lower = 0.0, .upper = 0.4, .softness = 0.2},
                                     Settings{.lower = 0.6, .upper = 1.0, .softness = 0.2},
                                     Settings{.lower = 0.0, .upper = 1.0, .softness = 0.1}}) {
        CAPTURE(settings.lower, settings.upper, settings.softness);
        const Image image = test_image(settings);
        check_against_expected(image, settings);

        // The limits are selected fully, the ends of the transitions not at all (up to the
        // rounding of the samples to 32 bits), and halfway the weight is one half.
        const Image result = select(image, settings);
        const auto weights = result.plane(0);
        CHECK(weights[0] == 1.0F);
        CHECK(weights[1] == 1.0F);
        if (settings.lower - settings.softness > 0.0) {
            CHECK(weights[2] <= 1e-6F);
            CHECK(std::abs(weights[4] - 0.5F) <= 1e-6F);
        }
        if (settings.upper + settings.softness < 1.0) {
            CHECK(weights[3] <= 1e-6F);
            CHECK(std::abs(weights[5] - 0.5F) <= 1e-6F);
        }
        // A lower limit of 0 selects everything darker, an upper limit of 1 everything brighter.
        CHECK(weights[6] == (settings.lower == 0.0 ? 1.0F : weights[6]));
        CHECK(weights[7] == (settings.upper == 1.0 ? 1.0F : weights[7]));
    }
}

TEST_CASE("brightness_selection without softness has hard edges", "[brightness_selection]") {
    const Settings settings{.lower = 0.25, .upper = 0.75, .softness = 0.0};
    const Image image = test_image(settings);
    check_against_expected(image, settings);
    const Image result = select(image, settings);
    for (const float weight : result.samples()) {
        REQUIRE((weight == 0.0F || weight == 1.0F));
    }
}

TEST_CASE("brightness_selection gives NaN no weight and inverts", "[brightness_selection]") {
    for (const bool invert : {false, true}) {
        CAPTURE(invert);
        const Settings settings{.lower = 0.3, .upper = 0.8, .softness = 0.15, .invert = invert};
        const Image image = test_image(settings);
        check_against_expected(image, settings);
        const Image result = select(image, settings);
        const auto weights = result.plane(0);
        // NaN (both signs) is not selected; infinities count as 1 and 0.
        CHECK(weights[8] == (invert ? 1.0F : 0.0F));
        CHECK(weights[11] == (invert ? 1.0F : 0.0F));
        CHECK(weights[9] == (invert ? 1.0F : 0.0F));
        CHECK(weights[10] == (invert ? 1.0F : 0.0F));

        const Image plain = select(image, Settings{.lower = 0.3, .upper = 0.8, .softness = 0.15});
        for (std::size_t i = 0; i < weights.size(); ++i) {
            CAPTURE(i);
            const double sum =
                static_cast<double>(weights[i]) + static_cast<double>(plain.plane(0)[i]);
            REQUIRE(std::abs(sum - (invert ? 1.0 : 2.0 * plain.plane(0)[i])) <= 1e-7);
        }
    }
}

TEST_CASE("brightness_selection refuses limits in the wrong order and too small a blur",
          "[brightness_selection]") {
    const Process& process = brightness_selection();
    const auto message = process.check(parameters_of(Settings{.lower = 0.6, .upper = 0.4}));
    REQUIRE(message.has_value());
    CHECK_THAT(*message,
               ContainsSubstring("Lower limit (0.6) must not be above Upper limit (0.4)"));
    Image image = test_image(Settings{});
    const Image before = image;
    CHECK_THROWS_AS(process.apply(image, parameters_of(Settings{.lower = 0.6, .upper = 0.4})),
                    starbench::ParameterError);
    CHECK(starbench::test::identical(image, before));

    // The declaration names the least blur, so that no set of parameters holds a smaller one.
    CHECK_THROWS_WITH(parameters_of(Settings{.blur = 0.1}),
                      ContainsSubstring("use 0 or a real number from 0.3 to 50"));
    CHECK_FALSE(process.check(parameters_of(Settings{.blur = 0.3})).has_value());
    CHECK_FALSE(process.check(parameters_of(Settings{.lower = 0.4, .upper = 0.4})).has_value());
}

TEST_CASE("brightness_selection blurs as gaussian_blur does", "[brightness_selection]") {
    const Process* blur = starbench::find_process("gaussian_blur");
    REQUIRE(blur != nullptr);
    for (const double radius : {0.3, 1.5, 6.0}) {
        for (const bool invert : {false, true}) {
            CAPTURE(radius, invert);
            Settings settings{
                .lower = 0.3, .upper = 0.7, .softness = 0.1, .blur = radius, .invert = invert};
            const Image image = test_image(settings);
            const Image result = select(image, settings);
            // The selection without blur and inversion, blurred by gaussian_blur.
            settings.blur = 0.0;
            settings.invert = false;
            Image expected = select(image, settings);
            ParameterSet blur_parameters = blur->default_parameters();
            blur_parameters.set("radius", radius);
            blur->apply(expected, blur_parameters);
            for (std::size_t i = 0; i < expected.plane(0).size(); ++i) {
                CAPTURE(i);
                const float weight = std::clamp(expected.plane(0)[i], 0.0F, 1.0F);
                const float wanted =
                    invert ? static_cast<float>(1.0 - static_cast<double>(weight)) : weight;
                REQUIRE(result.plane(0)[i] == wanted);
            }
        }
    }
}

TEST_CASE("brightness_selection measures the brightness as shown stretched",
          "[brightness_selection]") {
    // A linear image: a dark sky with noise and brighter spots.
    Image linear(64, 48, 1);
    std::mt19937 generator(9);
    std::normal_distribution<float> sky(0.02F, 0.002F);
    for (float& sample : linear.samples()) {
        sample = sky(generator);
    }
    for (std::size_t i = 0; i < linear.samples().size(); i += 37) {
        linear.samples()[i] = 0.02F + 0.2F * static_cast<float>(i % 11) / 10.0F;
    }

    // The display stretch the engine suggests, applied here as the midtone transfer function
    // after the black and white points, in double precision.
    const auto transfers =
        starbench::suggest_display_transfers(starbench::image_statistics(linear));
    REQUIRE(transfers.size() == 1);
    const starbench::DisplayTransfer transfer = transfers[0];
    REQUIRE(transfer.valid());
    REQUIRE(transfer.midtone < 0.4);
    const auto stretch = [&](double x) {
        const double t =
            std::clamp((x - transfer.black) / (transfer.white - transfer.black), 0.0, 1.0);
        const double m = transfer.midtone;
        return (m - 1.0) * t / ((2.0 * m - 1.0) * t - m);
    };

    const Settings stretched{
        .lower = 0.2, .upper = 0.6, .softness = 0.1, .brightness = "stretched"};
    Settings samples = stretched;
    samples.brightness = "samples";
    const Image from_stretched = select(linear, stretched);
    const Image from_samples = select(linear, samples);
    std::size_t different = 0;
    for (std::size_t i = 0; i < linear.plane(0).size(); ++i) {
        CAPTURE(i, linear.plane(0)[i]);
        const double b = stretch(static_cast<double>(linear.plane(0)[i]));
        REQUIRE(std::abs(static_cast<double>(from_stretched.plane(0)[i]) -
                         expected_weight(b, stretched)) <= 1e-5);
        REQUIRE(std::abs(static_cast<double>(from_samples.plane(0)[i]) -
                         expected_weight(static_cast<double>(linear.plane(0)[i]), samples)) <=
                1e-6);
        different += from_stretched.plane(0)[i] != from_samples.plane(0)[i] ? 1U : 0U;
    }
    // The sky lies below the limits as samples but within them as shown.
    CHECK(different > linear.plane(0).size() / 2);

    // An image that is stretched already is measured as it is.
    Image shown(64, 48, 1);
    std::uniform_real_distribution<float> spread(0.0F, 1.0F);
    for (float& sample : shown.samples()) {
        sample = spread(generator);
    }
    REQUIRE(starbench::test::identical(select(shown, stretched), select(shown, samples)));
}

TEST_CASE("brightness_selection leaves an alpha channel out of the display stretch",
          "[brightness_selection]") {
    for (const std::size_t shown : {std::size_t{1}, std::size_t{3}}) {
        Image alone(64, 48, shown);
        std::mt19937 generator(9);
        std::normal_distribution<float> sky(0.02F, 0.002F);
        for (float& sample : alone.samples()) {
            sample = sky(generator);
        }
        const Settings stretched{
            .lower = 0.2, .upper = 0.6, .softness = 0.1, .brightness = "stretched"};
        const Image expected = select(alone, stretched);
        for (const float alpha : {0.0F, 0.5F, 1.0F}) {
            CAPTURE(shown, alpha);
            Image with_alpha(64, 48, shown + 1);
            std::copy(alone.samples().begin(), alone.samples().end(), with_alpha.samples().begin());
            std::fill(with_alpha.plane(shown).begin(), with_alpha.plane(shown).end(), alpha);
            CHECK(starbench::test::identical(select(with_alpha, stretched), expected));
        }
    }
}

TEST_CASE("brightness_selection takes the luminance of colour images", "[brightness_selection]") {
    const Settings settings{.lower = 0.3, .upper = 0.6, .softness = 0.2};
    const Image colour = starbench::test::varied_image(31, 19, 3, 4);
    const Image result = select(colour, settings);
    REQUIRE(result.width() == 31);
    REQUIRE(result.height() == 19);
    CHECK(result.metadata() == colour.metadata());
    for (std::size_t i = 0; i < colour.plane(0).size(); ++i) {
        CAPTURE(i);
        const double luminance = 0.2126 * static_cast<double>(colour.plane(0)[i]) +
                                 0.7152 * static_cast<double>(colour.plane(1)[i]) +
                                 0.0722 * static_cast<double>(colour.plane(2)[i]);
        // Rounded to 32 bits as the process rounds it.
        const auto rounded = static_cast<double>(static_cast<float>(luminance));
        REQUIRE(std::abs(static_cast<double>(result.plane(0)[i]) -
                         expected_weight(rounded, settings)) <= 1e-6);
    }

    // Two channels: the first.
    Image two(31, 19, 2);
    std::copy(colour.plane(0).begin(), colour.plane(0).end(), two.plane(0).begin());
    std::copy(colour.plane(1).begin(), colour.plane(1).end(), two.plane(1).begin());
    Image first(31, 19, 1);
    std::copy(colour.plane(0).begin(), colour.plane(0).end(), first.plane(0).begin());
    CHECK(starbench::test::identical(select(two, settings), select(first, settings)));
}

namespace {

/// The sRGB transfer function of IEC 61966-2-1 from encoded to linear, odd about 0.
double decoded(double value) {
    const double magnitude = std::abs(value);
    const double linear =
        magnitude <= 0.04045 ? magnitude / 12.92 : std::pow((magnitude + 0.055) / 1.055, 2.4);
    return value < 0.0 ? -linear : linear;
}

/// CIE L* / 100 of sRGB-encoded red, green and blue (CIE 15:2004, 8.2.1, with Yn = 1).
double lightness(double red, double green, double blue) {
    const double y = 0.2126 * decoded(red) + 0.7152 * decoded(green) + 0.0722 * decoded(blue);
    constexpr double delta = 6.0 / 29.0;
    const double f =
        y > delta * delta * delta ? std::cbrt(y) : y / (3.0 * delta * delta) + 4.0 / 29.0;
    return (116.0 * f - 16.0) / 100.0;
}

/// The value of a pixel of a colour image by the source, computed here, rounded to a float as
/// the process rounds it.
double colour_value(const std::string& source, double r, double g, double b) {
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    double value = 0.0;
    if (source == "luminance") {
        value = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    } else if (source == "lightness") {
        value = std::isfinite(r) && std::isfinite(g) && std::isfinite(b) ? lightness(r, g, b) : nan;
    } else if (source == "red") {
        value = r;
    } else if (source == "green") {
        value = g;
    } else if (source == "blue") {
        value = b;
    } else if (std::isnan(r) || std::isnan(g) || std::isnan(b)) {
        value = nan;
    } else if (source == "maximum") {
        value = std::max({r, g, b});
    } else if (source == "minimum") {
        value = std::min({r, g, b});
    } else {
        REQUIRE(source == "saturation");
        const double largest = std::max({r, g, b});
        if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
            value = nan;
        } else {
            value = largest > 0.0 ? (largest - std::min({r, g, b})) / largest : 0.0;
        }
    }
    return static_cast<double>(static_cast<float>(value));
}

const std::vector<std::string> sources{"luminance", "lightness", "red",     "green",
                                       "blue",      "maximum",   "minimum", "saturation"};

/// A colour image whose channels each run over -0.1..1.1 in their own pattern, with special
/// values in its first pixels.
Image colour_ramps() {
    Image image(29, 21, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        auto plane = image.plane(c);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            plane[i] = static_cast<float>(
                -0.1 + 1.2 * static_cast<double>((i * (7 + 6 * c) + 31 * c) % 241) / 240.0);
        }
    }
    image.plane(0)[0] = std::numeric_limits<float>::quiet_NaN();
    image.plane(1)[1] = std::numeric_limits<float>::infinity();
    image.plane(2)[2] = -std::numeric_limits<float>::infinity();
    for (std::size_t c = 0; c < 3; ++c) {
        image.plane(c)[3] = 0.0F;
    }
    image.plane(0)[4] = -0.05F;
    image.plane(1)[4] = -0.02F;
    image.plane(2)[4] = -0.01F;
    return image;
}

/// FNV-1a over the bytes of the samples (little-endian), plane after plane.
std::uint64_t fingerprint(const Image& image) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const float sample : image.samples()) {
        const auto bits = std::bit_cast<std::uint32_t>(sample);
        for (unsigned byte = 0; byte < 4; ++byte) {
            hash ^= (bits >> (8U * byte)) & 0xFFU;
            hash *= 0x100000001b3ULL;
        }
    }
    return hash;
}

} // namespace

TEST_CASE("brightness_selection selects by every source of the value on ramps",
          "[brightness_selection]") {
    const Image image = colour_ramps();
    for (const std::string& source : sources) {
        for (const Settings& base : {Settings{.lower = 0.3, .upper = 0.7, .softness = 0.1},
                                     Settings{.lower = 0.0, .upper = 0.4, .softness = 0.25},
                                     Settings{.lower = 0.6, .upper = 1.0, .softness = 0.0},
                                     Settings{.lower = 0.45, .upper = 0.45, .softness = 0.5}}) {
            for (const bool screening : {false, true}) {
                for (const bool invert : {false, true}) {
                    Settings settings = base;
                    settings.source = source;
                    settings.screening = screening;
                    settings.invert = invert;
                    CAPTURE(source, settings.lower, settings.upper, settings.softness, screening,
                            invert);
                    const Image result = select(image, settings);
                    for (std::size_t i = 0; i < image.plane_size(); ++i) {
                        CAPTURE(i);
                        const double value =
                            colour_value(source, static_cast<double>(image.plane(0)[i]),
                                         static_cast<double>(image.plane(1)[i]),
                                         static_cast<double>(image.plane(2)[i]));
                        REQUIRE(std::abs(static_cast<double>(result.plane(0)[i]) -
                                         expected_weight(value, settings)) <= 1e-6);
                    }
                }
            }
        }
    }
}

TEST_CASE("brightness_selection treats special values of every source as stated",
          "[brightness_selection]") {
    const Image image = colour_ramps();
    for (const std::string& source : sources) {
        CAPTURE(source);
        const Image weights =
            select(image, Settings{.lower = 0.0, .upper = 1.0, .softness = 0.0, .source = source});
        // A NaN in red: only the sources that do not use red select the pixel.
        const bool uses_red = source != "green" && source != "blue";
        CHECK(weights.plane(0)[0] == (uses_red ? 0.0F : 1.0F));
        // An infinite green: no lightness or saturation; every other value lies beyond the
        // range and counts.
        const bool undefined = source == "lightness" || source == "saturation";
        CHECK(weights.plane(0)[1] == (undefined ? 0.0F : 1.0F));
        // Black and a pixel below 0 have the value 0 (and the saturation of a pixel whose
        // largest sample is not above 0 is 0).
        CHECK(weights.plane(0)[3] == 1.0F);
        CHECK(weights.plane(0)[4] == 1.0F);
    }
    // The saturation of black is 0, that of a pure colour 1.
    Image pure(2, 1, 3);
    pure.plane(0)[1] = 0.8F;
    const Image saturation =
        select(pure, Settings{.lower = 0.5, .upper = 1.0, .softness = 0.0, .source = "saturation"});
    CHECK(saturation.plane(0)[0] == 0.0F);
    CHECK(saturation.plane(0)[1] == 1.0F);
}

TEST_CASE("brightness_selection counts infinite samples as 0 and 1 after a display stretch",
          "[brightness_selection]") {
    // The stretch turns an infinite sample into 0 or 1, so that every source has a value for its
    // pixel, also those that have none on the samples as they are.
    constexpr float infinite = std::numeric_limits<float>::infinity();
    Image linear(64, 48, 3);
    std::mt19937 generator(9);
    std::normal_distribution<float> sky(0.02F, 0.002F);
    for (float& sample : linear.samples()) {
        sample = sky(generator);
    }
    // Pixels 0 to 5: the infinite samples in red, green and blue; NaN beside one in pixel 5.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::vector<std::vector<std::optional<float>>> special{{infinite, {}, {}},
                                                                 {-infinite, {}, {}},
                                                                 {{}, -infinite, infinite},
                                                                 {infinite, -infinite, {}},
                                                                 {infinite, infinite, infinite},
                                                                 {infinite, nan, {}}};
    for (std::size_t i = 0; i < special.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            if (special[i][c]) {
                linear.plane(c)[i] = *special[i][c];
            }
        }
    }

    // The engine's suggestion, applied here: 0 at and below black, 1 at and above white.
    const auto transfers =
        starbench::suggest_display_transfers(starbench::image_statistics(linear));
    REQUIRE(transfers.size() == 3);
    const auto stretch = [&](double x, std::size_t c) {
        const starbench::DisplayTransfer& transfer = transfers[c];
        REQUIRE(transfer.midtone < 0.4);
        if (std::isnan(x)) {
            return x;
        }
        const double t =
            std::clamp((x - transfer.black) / (transfer.white - transfer.black), 0.0, 1.0);
        const double m = transfer.midtone;
        return (m - 1.0) * t / ((2.0 * m - 1.0) * t - m);
    };
    for (const std::string& source : sources) {
        // The first band takes in 1 and not 0, the second 0 and not 1.
        for (const Settings& settings : {Settings{.lower = 0.5,
                                                  .upper = 1.0,
                                                  .softness = 0.4,
                                                  .brightness = "stretched",
                                                  .source = source},
                                         Settings{.lower = 0.0,
                                                  .upper = 0.1,
                                                  .softness = 0.4,
                                                  .brightness = "stretched",
                                                  .source = source}}) {
            const Image result = select(linear, settings);
            for (std::size_t i = 0; i < 64; ++i) {
                CAPTURE(source, settings.lower, i);
                const double value =
                    colour_value(source, stretch(linear.plane(0)[i], 0),
                                 stretch(linear.plane(1)[i], 1), stretch(linear.plane(2)[i], 2));
                // The saturation divides by the brightest channel, a tenth and more here, so that
                // it carries up to ten times the 1e-6 of the stretched samples.
                REQUIRE(std::abs(static_cast<double>(result.plane(0)[i]) -
                                 expected_weight(value, settings)) <= 1e-4);
            }
        }
    }
    // By eye: with red at plus infinity the brightest channel is 1, with all three every channel.
    const Image brightest = select(linear, Settings{.lower = 1.0,
                                                    .upper = 1.0,
                                                    .softness = 0.0,
                                                    .brightness = "stretched",
                                                    .source = "maximum"});
    CHECK(brightest.plane(0)[0] == 1.0F);
    CHECK(brightest.plane(0)[1] == 0.0F);
    CHECK(brightest.plane(0)[4] == 1.0F);
    CHECK(brightest.plane(0)[5] == 0.0F);
    // On the samples as they are the lightness has no value there.
    const Image lightness_of_samples = select(
        linear, Settings{.lower = 0.0, .upper = 1.0, .softness = 0.0, .source = "lightness"});
    CHECK(lightness_of_samples.plane(0)[0] == 0.0F);
    CHECK(lightness_of_samples.plane(0)[6] == 1.0F);
}

TEST_CASE("brightness_selection takes the one value of a grey image for every source",
          "[brightness_selection]") {
    Image grey(41, 3, 1);
    for (std::size_t i = 0; i < grey.plane_size(); ++i) {
        grey.plane(0)[i] = static_cast<float>(-0.1 + 1.2 * static_cast<double>(i % 41) / 40.0);
    }
    grey.plane(0)[5] = std::numeric_limits<float>::quiet_NaN();
    const Settings base{.lower = 0.2, .upper = 0.6, .softness = 0.2, .screening = true};
    for (const std::string& source : sources) {
        CAPTURE(source);
        Settings settings = base;
        settings.source = source;
        const Image result = select(grey, settings);
        for (std::size_t i = 0; i < grey.plane_size(); ++i) {
            CAPTURE(i);
            const double sample = static_cast<double>(grey.plane(0)[i]);
            double value = sample;
            if (source == "lightness") {
                value = static_cast<double>(static_cast<float>(lightness(sample, sample, sample)));
            } else if (source == "saturation") {
                value = std::isnan(sample) ? sample : 0.0;
            }
            REQUIRE(std::abs(static_cast<double>(result.plane(0)[i]) -
                             expected_weight(value, settings)) <= 1e-6);
        }
    }
    // Two channels: the first, for every source.
    Image two(41, 3, 2);
    std::copy(grey.plane(0).begin(), grey.plane(0).end(), two.plane(0).begin());
    for (const std::string& source : sources) {
        CAPTURE(source);
        Settings settings = base;
        settings.source = source;
        CHECK(starbench::test::identical(select(two, settings), select(grey, settings)));
    }
}

TEST_CASE("brightness_selection scales by the value, then blurs, then inverts",
          "[brightness_selection]") {
    const Process* blur = starbench::find_process("gaussian_blur");
    REQUIRE(blur != nullptr);
    const Image image = starbench::test::varied_image(47, 31, 3, 11);
    for (const std::string& source : {std::string("luminance"), std::string("saturation")}) {
        for (const bool invert : {false, true}) {
            CAPTURE(source, invert);
            const Settings settings{.lower = 0.2,
                                    .upper = 0.7,
                                    .softness = 0.15,
                                    .blur = 2.5,
                                    .invert = invert,
                                    .source = source,
                                    .screening = true};
            const Image result = select(image, settings);
            // The scaled weights without blur and inversion, blurred by gaussian_blur, limited
            // to 0..1 and then inverted.
            Settings plain = settings;
            plain.blur = 0.0;
            plain.invert = false;
            Image expected = select(image, plain);
            ParameterSet blur_parameters = blur->default_parameters();
            blur_parameters.set("radius", 2.5);
            blur->apply(expected, blur_parameters);
            for (std::size_t i = 0; i < expected.plane_size(); ++i) {
                CAPTURE(i);
                const float weight = std::clamp(expected.plane(0)[i], 0.0F, 1.0F);
                REQUIRE(result.plane(0)[i] ==
                        (invert ? static_cast<float>(1.0 - static_cast<double>(weight)) : weight));
            }
        }
    }
}

TEST_CASE("brightness_selection keeps the mean of the selection when it blurs",
          "[brightness_selection]") {
    Image image(96, 64, 1);
    for (std::size_t y = 0; y < 64; ++y) {
        for (std::size_t x = 0; x < 96; ++x) {
            image.plane(0)[y * 96 + x] =
                static_cast<float>(0.5 + 0.5 * std::sin(0.31 * static_cast<double>(x)) *
                                             std::cos(0.23 * static_cast<double>(y)));
        }
    }
    const auto mean = [](const Image& weights) {
        double sum = 0.0;
        for (const float weight : weights.plane(0)) {
            sum += static_cast<double>(weight);
        }
        return sum / static_cast<double>(weights.plane_size());
    };
    for (const double radius : {1.0, 4.0, 12.0}) {
        CAPTURE(radius);
        const Settings sharp{.lower = 0.4, .upper = 0.8, .softness = 0.1, .screening = true};
        Settings blurred = sharp;
        blurred.blur = radius;
        CHECK(std::abs(mean(select(image, blurred)) - mean(select(image, sharp))) <= 0.01);
    }
}

TEST_CASE("brightness_selection gives the same result on any number of threads",
          "[brightness_selection]") {
    const Image image = starbench::test::varied_image(301, 203, 3, 5);
    for (const std::string& source : sources) {
        for (const std::string& brightness : {std::string("samples"), std::string("stretched")}) {
            CAPTURE(source, brightness);
            const ParameterSet parameters = parameters_of(Settings{.lower = 0.2,
                                                                   .upper = 0.6,
                                                                   .softness = 0.1,
                                                                   .blur = 1.5,
                                                                   .brightness = brightness,
                                                                   .source = source,
                                                                   .screening = true});
            Image single = image;
            starbench::ExecutionContext one;
            one.thread_limit = 1;
            brightness_selection().apply(single, parameters, one);
            for (const unsigned threads : {2U, 5U, 0U}) {
                CAPTURE(threads);
                Image multi = image;
                starbench::ExecutionContext context;
                context.thread_limit = threads;
                brightness_selection().apply(multi, parameters, context);
                REQUIRE(starbench::test::identical(single, multi));
            }
        }
    }
}

TEST_CASE("brightness_selection gives its values and weights for drawing them",
          "[brightness_selection]") {
    const Image image = starbench::test::varied_image(37, 23, 3, 2);
    for (const std::string& source : sources) {
        for (const std::string& brightness : {std::string("samples"), std::string("stretched")}) {
            CAPTURE(source, brightness);
            const Settings settings{.lower = 0.25,
                                    .upper = 0.65,
                                    .softness = 0.2,
                                    .invert = true,
                                    .brightness = brightness,
                                    .source = source,
                                    .screening = true};
            const ParameterSet parameters = parameters_of(settings);
            const Image values = starbench::range_selection_values(image, parameters);
            REQUIRE(values.channels() == 1);
            REQUIRE(values.width() == image.width());
            REQUIRE(values.height() == image.height());
            CHECK(values.metadata() == image.metadata());
            const std::vector<double> xs(values.plane(0).begin(), values.plane(0).end());
            const std::vector<double> weights = starbench::range_selection_weights(parameters, xs);
            const Image result = select(image, settings);
            for (std::size_t i = 0; i < xs.size(); ++i) {
                CAPTURE(i);
                REQUIRE(static_cast<float>(weights[i]) == result.plane(0)[i]);
            }
        }
    }
    const ParameterSet other = starbench::find_process("gaussian_blur")->default_parameters();
    CHECK_THROWS_AS(starbench::range_selection_values(image, other), starbench::ParameterError);
    CHECK_THROWS_AS(starbench::range_selection_weights(other, std::vector<double>{0.5}),
                    starbench::ParameterError);
}

TEST_CASE("brightness_selection replays parameter sets from before sources and scaling",
          "[brightness_selection]") {
    // Images and parameter sets, and the fingerprints of the results that the process gave
    // before it had the parameters source and screening: their defaults keep the results.
    constexpr std::size_t width = 40;
    constexpr std::size_t height = 30;
    Image mono(width, height, 1);
    Image colour(width, height, 3);
    Image linear(width, height, 3);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t i = y * width + x;
            mono.plane(0)[i] =
                static_cast<float>(-0.1 + 1.2 * (static_cast<double>((i * 37) % 1201) / 1200.0));
            for (std::size_t c = 0; c < 3; ++c) {
                colour.plane(c)[i] = static_cast<float>(
                    static_cast<double>((x * 7 + y * 13 + c * 29) % 101) / 100.0);
                linear.plane(c)[i] = static_cast<float>(
                    0.02 + 0.0004 * static_cast<double>((x * 31 + y * 17 + c * 5) % 41) +
                    (i % 53 == 0 ? 0.5 : 0.0));
            }
        }
    }
    mono.plane(0)[0] = std::numeric_limits<float>::quiet_NaN();
    mono.plane(0)[1] = std::numeric_limits<float>::infinity();
    mono.plane(0)[2] = -std::numeric_limits<float>::infinity();
    colour.plane(1)[3 * width + 4] = std::numeric_limits<float>::quiet_NaN();

    struct Former {
        double lower = 0.5;
        double upper = 1.0;
        double softness = 0.1;
        double blur = 0.0;
        bool invert = false;
        const char* brightness = "stretched";
    };
    const std::vector<Former> sets{
        Former{},
        Former{.lower = 0.3, .upper = 0.7, .softness = 0.1, .brightness = "samples"},
        Former{
            .lower = 0.2, .upper = 0.25, .softness = 0.5, .invert = true, .brightness = "samples"},
        Former{.lower = 0.25, .upper = 0.75, .softness = 0.0, .brightness = "samples"},
        Former{.lower = 0.3, .upper = 0.8, .softness = 0.15, .blur = 1.5, .brightness = "samples"},
        Former{.lower = 0.1, .upper = 0.6, .softness = 0.2, .blur = 3.0, .invert = true},
        Former{.lower = 0.4, .upper = 1.0, .softness = 0.05},
        Former{.lower = 0.15, .upper = 0.45, .softness = 0.1},
    };
    const std::vector<std::pair<const Image*, std::vector<std::uint64_t>>> expected{
        {&mono,
         {0x98c1c63d6d7bbd5cULL, 0x8c5b446a41443317ULL, 0x68dbe2a6ffb7ae71ULL,
          0x767a1e9bf0578c98ULL, 0x3d8b3ec1cbaffbc9ULL, 0x60595ac2433675c4ULL,
          0x21b51cb607490116ULL, 0x7ebcdd86cdf590c6ULL}},
        {&colour,
         {0xbe0e88408a94f18fULL, 0xf93b45ecbf049623ULL, 0x6e49cfe23ad546baULL,
          0x89ff9c0c643b5f48ULL, 0x78fc0299b086c10eULL, 0xc7bb463961825433ULL,
          0x7638b51d58948dedULL, 0x7960f374ca68b4b4ULL}},
        {&linear,
         {0xeecbf3c56b495868ULL, 0xeecbf3c56b495868ULL, 0x1883a33ad9110158ULL,
          0xeecbf3c56b495868ULL, 0xb8396f1cbc5238d5ULL, 0x347f1b0345e6c65ULL, 0xeecbf3c56b495868ULL,
          0x7f9737853045028ULL}},
    };
    for (std::size_t image_index = 0; image_index < expected.size(); ++image_index) {
        const auto& [image, fingerprints] = expected[image_index];
        for (std::size_t k = 0; k < sets.size(); ++k) {
            CAPTURE(image_index, k);
            // The set as it was stored: only the parameters the process had then.
            ParameterSet parameters = brightness_selection().default_parameters();
            parameters.set("lower", sets[k].lower);
            parameters.set("upper", sets[k].upper);
            parameters.set("softness", sets[k].softness);
            parameters.set("blur", sets[k].blur);
            parameters.set("invert", sets[k].invert);
            parameters.set("brightness", std::string(sets[k].brightness));
            Image result = *image;
            brightness_selection().apply(result, parameters);
            CHECK(fingerprint(result) == fingerprints[k]);
        }
    }
}
