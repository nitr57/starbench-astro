// SPDX-License-Identifier: GPL-3.0-or-later

// lrgb_combination and lrgb_combine (starbench/lrgb_combine.h), on synthetic images. The
// expectations follow from the method at the top of engine/src/processes/lrgb_combination.cpp:
// the lightness of the result is that of the luminance image (through the lightness transfer),
// a* and b* are those of the colour scaled by the saturation transfer, so the hue stays; the
// images that the parameters name, which the context gives by name, replace the colour's
// channels; the tests measure CIE L*a*b* and L*c*h* with split_channels (starbench/channels.h),
// in the same colour model. Also the parts of the shared mechanism for other images that the
// process adds: check_images, a step that is kept rather than settled, and its replay.

#include "test_support.h"

#include "channels/lrgb.h"

#include <starbench/channels.h>
#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/lrgb_combine.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ColourSpace;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::NamedImageSize;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;

namespace {

const Process& lrgb() {
    const Process* process = starbench::find_process("lrgb_combination");
    REQUIRE(process != nullptr);
    return *process;
}

/// A colour image of moderate colours inside 0 to 1, as a stretched image has them: each pixel
/// a random grey level from 0.05 to 0.9 with a random colour of up to spread around it.
Image colour_image(std::size_t width, std::size_t height, unsigned seed, double spread = 0.08) {
    Image image(width, height, 3);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> level(0.05, 0.9);
    std::uniform_real_distribution<double> offset(-spread, spread);
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        const double grey = level(generator);
        for (std::size_t c = 0; c < 3; ++c) {
            image.plane(c)[i] = static_cast<float>(std::clamp(grey + offset(generator), 0.0, 1.0));
        }
    }
    return image;
}

/// A one-channel image of samples from low to high.
Image mono_image(std::size_t width, std::size_t height, unsigned seed, double low = 0.05,
                 double high = 0.95) {
    Image image(width, height, 1);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> sample(low, high);
    for (float& value : image.samples()) {
        value = static_cast<float>(sample(generator));
    }
    return image;
}

Image channel(const Image& colour, std::size_t c) {
    Image plane(colour.width(), colour.height(), 1);
    std::copy(colour.plane(c).begin(), colour.plane(c).end(), plane.plane(0).begin());
    return plane;
}

/// An image that a parameter of the process names: the parameter, the image and its name.
struct Named {
    const char* parameter;
    const Image* image;
    std::string name;
};

/// The parameters with the names of the images.
ParameterSet naming(ParameterSet parameters, const std::vector<Named>& images) {
    for (const Named& named : images) {
        parameters.set(named.parameter, named.name);
    }
    return parameters;
}

/// A context that gives the images by their names; they must outlive it.
ExecutionContext reading(const std::vector<Named>& images) {
    ExecutionContext context;
    context.images = [images](std::string_view name) -> std::shared_ptr<const Image> {
        for (const Named& named : images) {
            if (named.name == name) {
                // Not owned: the test holds the image.
                return {named.image, [](const Image* /*image*/) {}};
            }
        }
        return nullptr;
    };
    return context;
}

Image applied(const Image& image, const ParameterSet& parameters, const std::vector<Named>& images,
              unsigned threads = 0) {
    Image result = image;
    ExecutionContext context = images.empty() ? ExecutionContext{} : reading(images);
    context.thread_limit = threads;
    lrgb().apply(result, naming(parameters, images), context);
    return result;
}

double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.samples().size() == b.samples().size());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.samples().size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
    }
    return largest;
}

/// The lightness of every pixel as a one-channel image (the grey of the same L*).
Image lightness_of(const Image& colour) {
    return starbench::extract_luminance(colour, "colour", starbench::LuminanceKind::lightness);
}

struct Lch {
    std::vector<double> lightness;
    std::vector<double> chroma;
    std::vector<double> hue; // radians
};

Lch lch_of(const Image& colour) {
    const std::vector<Image> components =
        starbench::split_channels(colour, "colour", ColourSpace::lch);
    Lch result;
    for (std::size_t i = 0; i < colour.plane_size(); ++i) {
        result.lightness.push_back(100.0 * components[0].plane(0)[i]);
        result.chroma.push_back(200.0 * components[1].plane(0)[i]);
        result.hue.push_back(2.0 * std::numbers::pi * components[2].plane(0)[i]);
    }
    return result;
}

double angle_difference(double a, double b) {
    double d = std::fmod(std::abs(a - b), 2.0 * std::numbers::pi);
    return std::min(d, 2.0 * std::numbers::pi - d);
}

double standard_deviation(const std::vector<double>& values) {
    double mean = 0.0;
    for (const double value : values) {
        mean += value;
    }
    mean /= static_cast<double>(values.size());
    double sum = 0.0;
    for (const double value : values) {
        sum += (value - mean) * (value - mean);
    }
    return std::sqrt(sum / static_cast<double>(values.size()));
}

} // namespace

TEST_CASE("the midtones balance curve is neutral at 0.5 and continues along its tangents",
          "[lrgb]") {
    using starbench::detail::midtones_balance;
    for (const double x : {-0.3, 0.0, 0.123, 0.5, 0.77, 1.0, 1.4}) {
        CHECK(midtones_balance(0.5, x) == x);
    }
    for (const double m : {0.1, 0.35, 0.6, 0.9}) {
        CAPTURE(m);
        CHECK_THAT(midtones_balance(m, m), WithinAbs(0.5, 1e-15));
        CHECK_THAT(midtones_balance(m, 0.0), WithinAbs(0.0, 1e-15));
        CHECK_THAT(midtones_balance(m, 1.0), WithinAbs(1.0, 1e-15));
        // Continuous at the ends, and rising beyond them.
        CHECK_THAT(midtones_balance(m, 1.0 + 1e-9), WithinAbs(1.0, 1e-7));
        CHECK_THAT(midtones_balance(m, -1e-9), WithinAbs(0.0, 1e-7));
        CHECK(midtones_balance(m, 1.5) > midtones_balance(m, 1.2));
        CHECK(midtones_balance(m, -0.5) < midtones_balance(m, -0.2));
    }
    // A lower balance raises every value inside 0 to 1.
    CHECK(midtones_balance(0.3, 0.4) > midtones_balance(0.5, 0.4));
    CHECK(midtones_balance(0.7, 0.4) < midtones_balance(0.5, 0.4));
}

TEST_CASE("replacing the lightness by the image's own gives the image back", "[lrgb]") {
    const Image image = colour_image(97, 61, 1);
    const Image own = lightness_of(image);
    const ParameterSet defaults = lrgb().default_parameters();

    // Its own lightness as L, its own channels as R, G and B, neutral transfers.
    const Image red = channel(image, 0);
    const Image green = channel(image, 1);
    const Image blue = channel(image, 2);
    const std::vector<Named> inputs{
        {"luminance", &own, "L"}, {"red", &red, "R"}, {"green", &green, "G"}, {"blue", &blue, "B"}};
    const Image result = applied(image, defaults, inputs);
    // The lightness goes through float once (the extracted L) and the colour through the
    // conversion to CIE L*a*b* and back.
    CHECK(largest_difference(result, image) < 2e-6);

    // Without any image the same, and R, G, B that are the image's own channels change nothing.
    const Image alone = applied(image, defaults, {});
    CHECK(largest_difference(alone, image) < 2e-6);
    const std::vector<Named> rgb{inputs[1], inputs[2], inputs[3]};
    CHECK(starbench::test::identical(applied(image, defaults, rgb), alone));
}

TEST_CASE("the result has the lightness of the luminance image", "[lrgb]") {
    const Image image = colour_image(83, 47, 2);
    const Image luminance = mono_image(83, 47, 3, 0.05, 0.95);
    const std::vector<Named> inputs{{"luminance", &luminance, "L"}};
    const Image result = applied(image, lrgb().default_parameters(), inputs);
    // The new lightness is that of the luminance sample; moving a colour into the range keeps it.
    CHECK(largest_difference(lightness_of(result), luminance) < 2e-6);

    // A luminance weight of 0.25 moves f(Y) a quarter of the way: L* too, since it is affine in
    // f(Y).
    ParameterSet quarter = lrgb().default_parameters();
    quarter.set("luminance_weight", 0.25);
    const Lch before = lch_of(image);
    const Lch given = lch_of(starbench::combine_channels(
        std::vector<starbench::ChannelSource>{
            {&luminance, "L"}, {&luminance, "L"}, {&luminance, "L"}},
        starbench::plain_channel_mix()));
    const Lch after = lch_of(applied(image, quarter, inputs));
    double largest = 0.0;
    for (std::size_t i = 0; i < after.lightness.size(); ++i) {
        const double expected = 0.75 * before.lightness[i] + 0.25 * given.lightness[i];
        largest = std::max(largest, std::abs(after.lightness[i] - expected));
    }
    CHECK(largest < 1e-3);

    // The lightness transfer is the midtones balance of L* / 100.
    ParameterSet brighter = lrgb().default_parameters();
    brighter.set("lightness", 0.3);
    const Lch bright = lch_of(applied(image, brighter, inputs));
    largest = 0.0;
    for (std::size_t i = 0; i < bright.lightness.size(); ++i) {
        const double expected =
            100.0 * starbench::detail::midtones_balance(0.3, given.lightness[i] / 100.0);
        largest = std::max(largest, std::abs(bright.lightness[i] - expected));
    }
    CHECK(largest < 1e-3);
}

TEST_CASE("the hue stays while the saturation follows its balance", "[lrgb]") {
    const Image image = colour_image(71, 53, 4, 0.12);
    const Lch before = lch_of(image);
    double previous_mean = std::numeric_limits<double>::infinity();
    for (const double balance : {0.3, 0.4, 0.5, 0.6, 0.7}) {
        CAPTURE(balance);
        ParameterSet parameters = lrgb().default_parameters();
        parameters.set("saturation", balance);
        parameters.set("keep_in_range", false);
        const Lch after = lch_of(applied(image, parameters, {}));
        double hue = 0.0;
        double mean = 0.0;
        double lightness = 0.0;
        std::size_t coloured = 0;
        for (std::size_t i = 0; i < before.hue.size(); ++i) {
            lightness = std::max(lightness, std::abs(after.lightness[i] - before.lightness[i]));
            mean += after.chroma[i];
            if (before.chroma[i] > 2.0) {
                hue = std::max(hue, angle_difference(after.hue[i], before.hue[i]));
                ++coloured;
                // Every pixel's chroma follows the curve.
                const double expected =
                    200.0 * starbench::detail::midtones_balance(balance, before.chroma[i] / 200.0);
                CHECK_THAT(after.chroma[i], WithinAbs(expected, 2e-3));
            }
        }
        mean /= static_cast<double>(before.hue.size());
        CHECK(coloured > 1000);
        // Hue angles within 1e-4 radians (0.006 degrees), lightness within 1e-3 of L*.
        CHECK(hue < 1e-4);
        CHECK(lightness < 1e-3);
        CHECK(mean < previous_mean);
        previous_mean = mean;
    }
}

TEST_CASE("weights multiply the images given, uniform ranges divide by the largest", "[lrgb]") {
    const Image image = colour_image(41, 29, 5);
    const Image red = channel(image, 0);
    const Image green = channel(image, 1);
    const Image blue = channel(image, 2);
    const std::vector<Named> rgb{{"red", &red, "R"}, {"green", &green, "G"}, {"blue", &blue, "B"}};
    // Half the red, without uniform ranges: as the image with its red halved.
    ParameterSet half = lrgb().default_parameters();
    half.set("red_weight", 0.5);
    half.set("uniform_rgb", false);
    Image halved = image;
    for (float& sample : halved.plane(0)) {
        sample *= 0.5F;
    }
    CHECK(starbench::test::identical(applied(image, half, rgb),
                                     applied(halved, lrgb().default_parameters(), {})));

    // With uniform ranges, weights 0.5, 0.5 and 0.25 are 1, 1 and 0.5.
    ParameterSet uniform = lrgb().default_parameters();
    uniform.set("red_weight", 0.5);
    uniform.set("green_weight", 0.5);
    uniform.set("blue_weight", 0.25);
    ParameterSet plain = lrgb().default_parameters();
    plain.set("blue_weight", 0.5);
    plain.set("uniform_rgb", false);
    CHECK(starbench::test::identical(applied(image, uniform, rgb), applied(image, plain, rgb)));

    // A weight applies to an image given, not to the image's own channel.
    ParameterSet unused = lrgb().default_parameters();
    unused.set("green_weight", 0.2);
    unused.set("uniform_rgb", false);
    const std::vector<Named> red_only{rgb[0]};
    CHECK(starbench::test::identical(applied(image, unused, red_only),
                                     applied(image, lrgb().default_parameters(), red_only)));
}

TEST_CASE("missing channels come from the colour image", "[lrgb]") {
    const Image image = colour_image(37, 23, 6);
    const Image other = colour_image(37, 23, 7);
    const Image blue = channel(other, 2);
    const Image result = applied(image, lrgb().default_parameters(), {{"blue", &blue, "B"}});
    // As the image with its blue replaced.
    Image replaced = image;
    std::copy(other.plane(2).begin(), other.plane(2).end(), replaced.plane(2).begin());
    CHECK(starbench::test::identical(result, applied(replaced, lrgb().default_parameters(), {})));
}

TEST_CASE("images of another size or kind are refused with a message", "[lrgb]") {
    const Image image = colour_image(30, 20, 8);
    const Image small = mono_image(29, 20, 9);
    const Image colour = colour_image(30, 20, 10);
    const ParameterSet defaults = lrgb().default_parameters();
    Image target = image;

    const std::vector<Named> wrong_size{{"luminance", &small, "M42_L"}};
    CHECK_THROWS_WITH(lrgb().apply(target, naming(defaults, wrong_size), reading(wrong_size)),
                      ContainsSubstring("the image M42_L is 29 x 20 pixels") &&
                          ContainsSubstring("register them"));
    const std::vector<Named> wrong_kind{{"red", &colour, "M42"}};
    CHECK_THROWS_WITH(lrgb().apply(target, naming(defaults, wrong_kind), reading(wrong_kind)),
                      ContainsSubstring("the image M42 has 3 channels"));
    // The same messages before anything is read, from the names and sizes.
    const starbench::ImageSize size{30, 20, 3};
    const std::vector<NamedImageSize> sizes{{"M42_L", {29, 20, 1}}};
    CHECK_THAT(lrgb().check_images(naming(defaults, wrong_size), size, sizes).value_or(""),
               ContainsSubstring("the image M42_L is 29 x 20 pixels"));
    CHECK_FALSE(lrgb().check_images(defaults, size, {{{"L", {30, 20, 1}}}}).has_value());
    // A name that the context does not give, and no images at all.
    const std::vector<Named> none;
    CHECK_THROWS_WITH(
        lrgb().apply(target, naming(defaults, {{"red", &small, "Ha"}}), reading(none)),
        ContainsSubstring("no image Ha"));
    CHECK_THROWS_WITH(lrgb().apply(target, naming(defaults, {{"red", &small, "Ha"}})),
                      ContainsSubstring("no images were given"));
    CHECK(starbench::test::identical(target, image));
    CHECK(
        lrgb().images_read(naming(defaults, {{"blue", &small, "B"}, {"luminance", &small, "L"}})) ==
        std::vector<std::string>{"L", "B"});

    // A one-channel image is left as it is, but refused with images to combine.
    Image mono = mono_image(30, 20, 12);
    const Image mono_before = mono;
    lrgb().apply(mono, defaults);
    CHECK(starbench::test::identical(mono, mono_before));
    const Image fitting = mono_image(30, 20, 11);
    const std::vector<Named> one{{"luminance", &fitting, "L"}};
    CHECK_THROWS_WITH(lrgb().apply(mono, naming(defaults, one), reading(one)),
                      ContainsSubstring("one channel"));

    // The size check is shared: the reference of a linear fit must have the image's size too.
    const Process& linear_fit = *starbench::find_process("linear_fit");
    ParameterSet fit = linear_fit.default_parameters();
    fit.set("reference", std::string("Ha"));
    CHECK_THAT(linear_fit.check_images(fit, size, {{{"Ha", {29, 20, 3}}}}).value_or(""),
               ContainsSubstring("the image Ha is 29 x 20 pixels"));
    CHECK_FALSE(linear_fit.check_images(fit, size, {{{"Ha", {30, 20, 3}}}}).has_value());

    // A new image needs red, green and blue.
    const std::vector<Named> two{{"red", &fitting, "R"}, {"green", &fitting, "G"}};
    CHECK_THAT(starbench::lrgb_new_image_problem(naming(defaults, two), {}),
               ContainsSubstring("blue"));
    CHECK_THROWS_AS(starbench::lrgb_combine(naming(defaults, two), reading(two)), ProcessError);
}

TEST_CASE("chrominance noise reduction lowers the colour noise and keeps the lightness", "[lrgb]") {
    // A flat grey of 0.4 with independent noise of 0.02 in every channel.
    const std::size_t width = 160;
    const std::size_t height = 120;
    Image image(width, height, 3);
    std::mt19937 generator(13);
    std::normal_distribution<double> noise(0.0, 0.02);
    for (float& sample : image.samples()) {
        sample = static_cast<float>(0.4 + noise(generator));
    }
    ParameterSet parameters = lrgb().default_parameters();
    parameters.set("chrominance_noise_reduction", std::string("on"));
    const Image result = applied(image, parameters, {});
    const std::vector<Image> before = starbench::split_channels(image, "noisy", ColourSpace::lab);
    const std::vector<Image> after = starbench::split_channels(result, "reduced", ColourSpace::lab);
    auto deviation = [](const Image& plane) {
        std::vector<double> values;
        for (const float sample : plane.plane(0)) {
            values.push_back(256.0 * (static_cast<double>(sample) - 0.5));
        }
        return standard_deviation(values);
    };
    const double a_before = deviation(before[1]);
    const double b_before = deviation(before[2]);
    const double a_after = deviation(after[1]);
    const double b_after = deviation(after[2]);
    CAPTURE(a_before, a_after, b_before, b_after);
    // Four smoothed layers leave the colour of scales above 16 pixels, and the two protected
    // layers the few coefficients of the noise above three noise widths: the noise falls to less
    // than a fifth (measured: a* from 3.73 to 0.58, b* from 3.65 to 0.56).
    CHECK(a_after < 0.2 * a_before);
    CHECK(b_after < 0.2 * b_before);
    // The lightness is not touched.
    double lightness = 0.0;
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        lightness =
            std::max(lightness, 100.0 * std::abs(static_cast<double>(after[0].plane(0)[i]) -
                                                 static_cast<double>(before[0].plane(0)[i])));
    }
    CHECK(lightness < 1e-3);

    // Protected layers keep a small coloured star.
    Image star = image;
    for (std::size_t y = 58; y < 62; ++y) {
        for (std::size_t x = 78; x < 82; ++x) {
            star.plane(0)[y * width + x] = 0.9F;
            star.plane(2)[y * width + x] = 0.1F;
        }
    }
    ParameterSet unprotected = parameters;
    unprotected.set("protected_layers", std::int64_t{0});
    const std::size_t centre = 60 * width + 80;
    const double kept = lch_of(applied(star, parameters, {})).chroma[centre];
    const double lost = lch_of(applied(star, unprotected, {})).chroma[centre];
    const double original = lch_of(star).chroma[centre];
    CAPTURE(original, kept, lost);
    // The star of 4 x 4 pixels has its colour partly in the third layer, which is not protected:
    // the centre keeps about half of its chroma (measured: 41 of 76), without protection almost
    // none (2.2).
    CHECK(kept > 0.4 * original);
    CHECK(lost < 0.1 * original);
}

TEST_CASE("special values give pixels without a value", "[lrgb]") {
    Image image = colour_image(20, 10, 14);
    image.plane(1)[3] = std::numeric_limits<float>::infinity();
    Image luminance = mono_image(20, 10, 15);
    luminance.plane(0)[7] = std::numeric_limits<float>::quiet_NaN();
    for (const char* noise : {"off", "on"}) {
        CAPTURE(noise);
        ParameterSet parameters = lrgb().default_parameters();
        parameters.set("chrominance_noise_reduction", std::string(noise));
        const Image result = applied(image, parameters, {{"luminance", &luminance, "L"}});
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::isnan(result.plane(c)[3]));
            CHECK(std::isnan(result.plane(c)[7]));
            CHECK(std::isfinite(result.plane(c)[4]));
        }
    }
}

TEST_CASE("the combination does not depend on the number of threads", "[lrgb]") {
    const Image image = starbench::test::varied_image(301, 203, 3, 16);
    const Image luminance = starbench::test::varied_image(301, 203, 1, 17);
    const Image red = starbench::test::varied_image(301, 203, 1, 18);
    const std::vector<Named> inputs{{"luminance", &luminance, "L"}, {"red", &red, "R"}};
    for (const char* method : {"lab", "luminance_ratio"}) {
        ParameterSet parameters = lrgb().default_parameters();
        parameters.set("method", std::string(method));
        parameters.set("chrominance_noise_reduction", std::string("on"));
        parameters.set("saturation", 0.4);
        parameters.set("match_luminance", true);
        const Image single = applied(image, parameters, inputs, 1);
        for (const unsigned threads : {2U, 3U, 0U}) {
            CHECK(starbench::test::identical(single, applied(image, parameters, inputs, threads)));
        }
    }
}

TEST_CASE("the luminance ratio scales each pixel to the new luminance", "[lrgb]") {
    const Image image = colour_image(43, 31, 19);
    Image doubled(43, 31, 1);
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        doubled.plane(0)[i] =
            static_cast<float>(2.0 * starbench::detail::linear_luminance(
                                         image.plane(0)[i], image.plane(1)[i], image.plane(2)[i]));
    }
    ParameterSet parameters = lrgb().default_parameters();
    parameters.set("method", std::string("luminance_ratio"));
    parameters.set("keep_in_range", false);
    const Image result = applied(image, parameters, {{"luminance", &doubled, "L"}});
    double largest = 0.0;
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(result.samples()[i]) -
                                             2.0 * static_cast<double>(image.samples()[i])));
    }
    CHECK(largest < 1e-6);

    // Kept within the range: no sample above 1, or above the new luminance where that is above
    // 1, and the luminance stays.
    parameters.set("keep_in_range", true);
    const Image kept = applied(image, parameters, {{"luminance", &doubled, "L"}});
    std::size_t moved = 0;
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        const double luminance = doubled.plane(0)[i];
        const double high = std::max(1.0, luminance);
        double brightest = 0.0;
        for (std::size_t c = 0; c < 3; ++c) {
            brightest = std::max(brightest, static_cast<double>(kept.plane(c)[i]));
            CHECK(kept.plane(c)[i] <= high + 1e-6);
        }
        moved += brightest > 1.0 && brightest < 2.0 * 0.9 ? 1 : 0;
        CHECK_THAT(starbench::detail::linear_luminance(kept.plane(0)[i], kept.plane(1)[i],
                                                       kept.plane(2)[i]),
                   WithinAbs(luminance, 1e-6));
    }
    CHECK(moved > 0);
}

TEST_CASE("a linear image stays linear with the luminance ratio alone", "[lrgb]") {
    ParameterSet parameters = lrgb().default_parameters();
    CHECK_FALSE(starbench::keeps_linearity_with(parameters));
    parameters.set("method", std::string("luminance_ratio"));
    CHECK(starbench::keeps_linearity_with(parameters));
}

TEST_CASE("matching scales the luminance to the colour's lightness", "[lrgb]") {
    const Image image = colour_image(57, 39, 20);
    const Image own = lightness_of(image);
    Image bright = own;
    for (float& sample : bright.samples()) {
        sample *= 3.0F;
    }
    ParameterSet parameters = lrgb().default_parameters();
    parameters.set("match_luminance", true);
    std::vector<std::string> messages;
    Image result = image;
    const std::vector<Named> inputs{{"luminance", &bright, "L"}};
    ExecutionContext context = reading(inputs);
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    lrgb().apply(result, naming(parameters, inputs), context);
    CHECK(largest_difference(result, image) < 2e-6);
    REQUIRE(messages.size() == 1);
    CHECK_THAT(
        messages.front(),
        ContainsSubstring("to the colour's lightness: its samples were multiplied by 0.33333"));

    // The luminance ratio matches the colour's luminance, and the message says so.
    messages.clear();
    parameters.set("method", std::string("luminance_ratio"));
    lrgb().apply(result, naming(parameters, inputs), context);
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages.front(), ContainsSubstring("to the colour's luminance: its samples were"));
}

TEST_CASE("a new image is made from red, green, blue and luminance", "[lrgb]") {
    Image image = colour_image(33, 21, 21);
    image.metadata().keywords = {{"OBJECT", std::string("M 42"), ""}};
    Image red = channel(image, 0);
    Image green = channel(image, 1);
    Image blue = channel(image, 2);
    Image luminance = lightness_of(image);
    for (Image* plane : {&red, &green, &blue, &luminance}) {
        plane->metadata() = image.metadata();
    }
    const std::vector<Named> inputs{{"red", &red, "M42_R"},
                                    {"green", &green, "M42_G"},
                                    {"blue", &blue, "M42_B"},
                                    {"luminance", &luminance, "M42_L"}};
    const ParameterSet parameters = naming(lrgb().default_parameters(), inputs);
    std::vector<NamedImageSize> sizes;
    for (const Named& named : inputs) {
        sizes.push_back({named.name, {33, 21, 1}});
    }
    CHECK(starbench::lrgb_new_image_problem(parameters, sizes).empty());
    sizes.back().size.width = 32;
    CHECK_THAT(starbench::lrgb_new_image_problem(parameters, sizes),
               ContainsSubstring("the image M42_L is 32 x 21 pixels"));
    // Each image is read once.
    int reads = 0;
    ExecutionContext context = reading(inputs);
    context.images = [&reads, all = context.images](std::string_view name) {
        ++reads;
        return all(name);
    };
    const Image made = starbench::lrgb_combine(parameters, context);
    CHECK(reads == 4);
    CHECK(made.channels() == 3);
    CHECK(largest_difference(made, image) < 2e-6);
    bool object = false;
    bool history = false;
    for (const auto& keyword : made.metadata().keywords) {
        object = object || keyword.name == "OBJECT";
        if (keyword.name == "HISTORY") {
            history =
                history || keyword.comment.find("M42_L M42_R M42_G M42_B") != std::string::npos;
        }
    }
    CHECK(object);
    CHECK(history);
}

TEST_CASE("a document keeps a step that read images, and a replay reads them again", "[lrgb]") {
    const Image image = colour_image(29, 19, 22);
    const Image luminance = mono_image(29, 19, 23);
    starbench::Document document(image);
    const std::vector<Named> inputs{{"luminance", &luminance, "M42_L"}};
    ParameterSet parameters = naming(lrgb().default_parameters(), inputs);
    parameters.set("saturation", 0.4);
    document.apply(lrgb(), parameters, reading(inputs));
    const auto& step = document.history().back();
    CHECK(step.replayable);
    // Nothing settled: the step keeps the name.
    REQUIRE(step.process);
    CHECK(step.process->parameter_set(lrgb()).text("luminance") == "M42_L");
    const Image result = *document.layer_at(0).pixels();
    CHECK(largest_difference(lightness_of(result), luminance) < 2e-6);
    document.undo();
    CHECK(starbench::test::identical(*document.layer_at(0).pixels(), image));
    document.redo();
    CHECK(starbench::test::identical(*document.layer_at(0).pixels(), result));

    // Replayed on another image, the step reads the image of that name again; without images
    // it is refused, and the document stays as it was.
    const Image other = colour_image(29, 19, 24);
    starbench::Document copy(other);
    const starbench::ProcessSequence sequence = starbench::process_sequence(document.history());
    CHECK_THROWS_WITH(copy.replay(sequence), ContainsSubstring("no images were given"));
    CHECK(starbench::test::identical(*copy.layer_at(0).pixels(), other));
    copy.replay(sequence, reading(inputs));
    Image expected = other;
    lrgb().apply(expected, parameters, reading(inputs));
    CHECK(starbench::test::identical(*copy.layer_at(0).pixels(), expected));

    // A process that reads other images is no adjustment layer, even without images named.
    CHECK_THROWS_AS(document.add_adjustment_layer(lrgb(), lrgb().default_parameters(), "LRGB", 1),
                    ProcessError);
}
