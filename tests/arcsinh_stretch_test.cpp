// SPDX-License-Identifier: GPL-3.0-or-later

// arcsinh_stretch. Expected values are worked out by hand from f(x) = asinh(s x) / asinh(s) after
// x = (value - black) / (1 - black), clipped at 0, and, in the colour mode, from
// out_c = x_c f(I) / I with I the mean of the channels, divided by the largest result if that is
// above 1.
//
// Hand calculations use asinh(t) = ln(t + sqrt(t^2 + 1)), which is exact for
// asinh(3/4) = ln 2, asinh(4/3) = ln 3, asinh(12/5) = ln 5 and asinh(1) = ln(1 + sqrt 2).

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& stretch() {
    const Process* process = starbench::find_process("arcsinh_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet parameters(double strength, double black, bool keep_colour) {
    ParameterSet set = stretch().default_parameters();
    set.set("strength", strength);
    set.set("black_point", black);
    set.set("keep_colour", keep_colour);
    return set;
}

/// A one-row mono image with the given samples.
Image row(const std::vector<float>& samples) {
    Image image(samples.size(), 1, 1);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        image.at(i, 0) = samples[i];
    }
    return image;
}

/// The channels of a pixel after the stretch, in an image whose two other pixels are 0.5 in every
/// channel: a pixel above 1 alone would be an image in data numbers, which the stretch refuses
/// (starbench/data_numbers.h). The stretch is pointwise, so they do not change the pixel.
std::vector<float> stretched_pixel(const std::vector<float>& values, const ParameterSet& set) {
    Image image(3, 1, values.size());
    for (std::size_t c = 0; c < values.size(); ++c) {
        image.at(0, 0, c) = values[c];
        image.at(1, 0, c) = 0.5F;
        image.at(2, 0, c) = 0.5F;
    }
    stretch().apply(image, set);
    std::vector<float> result;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        result.push_back(image.at(0, 0, c));
    }
    return result;
}

/// The result for a single mono sample.
float stretched(float sample, const ParameterSet& set) { return stretched_pixel({sample}, set)[0]; }

/// An image with samples in 0..1 only (no NaN, nothing outside the range).
Image clean_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(0.0F, 1.0F);
    for (float& sample : image.samples()) {
        // Cubed, so that most values are small, as in a linear image.
        const float u = distribution(generator);
        sample = u * u * u;
    }
    return image;
}

bool same_samples(std::span<const float> a, std::span<const float> b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!(a[i] == b[i] || (std::isnan(a[i]) && std::isnan(b[i])))) {
            return false;
        }
    }
    return true;
}

const double ln2 = std::log(2.0);
const double ln3 = std::log(3.0);
const double ln5 = std::log(5.0);

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

} // namespace

TEST_CASE("arcsinh_stretch declares strength, black point and colour mode", "[arcsinh_stretch]") {
    const auto& declaration = stretch().declaration();
    CHECK(declaration.label == "Arcsinh Stretch");
    CHECK(declaration.keeps_size);
    std::vector<std::string> identifiers;
    for (const auto& parameter : declaration.parameters) {
        identifiers.push_back(parameter.identifier);
    }
    CHECK(identifiers == std::vector<std::string>{
                             "strength_from", "background_target", "strength", "black_point_from",
                             "shadow_clipping", "black_point", "keep_colour", "brightness",
                             "highlights", "whitening_power", "colour_keeping", "shadow_falloff"});
    CHECK_FALSE(declaration.find_parameter("strength")->advanced);
    CHECK_FALSE(declaration.find_parameter("black_point")->advanced);
    CHECK(declaration.find_parameter("keep_colour")->advanced);
    CHECK(declaration.pointwise);
    CHECK(declaration.gpu.has_value());

    const auto& strength =
        std::get<starbench::RealParameter>(declaration.find_parameter("strength")->kind);
    CHECK(strength.scale == starbench::ControlScale::logarithmic);
    CHECK(strength.minimum == 0.001);
    CHECK(strength.maximum == 100000.0);

    const ParameterSet defaults = stretch().default_parameters();
    CHECK(defaults.real("strength") == 1.0);
    CHECK(defaults.real("black_point") == 0.0);
    CHECK(defaults.boolean("keep_colour"));

    ParameterSet set = stretch().default_parameters();
    CHECK_THROWS_AS(set.set("strength", 0.0), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("black_point", 1.0), starbench::ParameterError);
    // No combination of values is refused.
    CHECK_FALSE(stretch().check(parameters(100000.0, 0.99, false)).has_value());
}

TEST_CASE("arcsinh_stretch keeps 0 and 1", "[arcsinh_stretch]") {
    for (const double s : {0.001, 0.1, 1.0, 10.0, 100.0, 5000.0, 100000.0}) {
        for (const double black : {0.0, 0.125, 0.5}) {
            for (const bool keep_colour : {true, false}) {
                CAPTURE(s, black, keep_colour);
                const ParameterSet set = parameters(s, black, keep_colour);
                CHECK(stretched(0.0F, set) == 0.0F);
                CHECK(stretched(static_cast<float>(black), set) == 0.0F);
                CHECK(stretched(1.0F, set) == 1.0F);
                CHECK(stretched_pixel({0.0F, 0.0F, 0.0F}, set) ==
                      std::vector<float>{0.0F, 0.0F, 0.0F});
                CHECK(stretched_pixel({1.0F, 1.0F, 1.0F}, set) ==
                      std::vector<float>{1.0F, 1.0F, 1.0F});
            }
        }
    }
}

TEST_CASE("arcsinh_stretch gives the hand-calculated values", "[arcsinh_stretch]") {
    for (const bool keep_colour : {true, false}) {
        CAPTURE(keep_colour);
        // s = 4/3, x = 9/16: asinh(3/4) / asinh(4/3) = ln 2 / ln 3 = 0.6309...
        CHECK_THAT(stretched(0.5625F, parameters(4.0 / 3.0, 0.0, keep_colour)),
                   WithinAbs(ln2 / ln3, 1e-7));
        // s = 12/5, x = 5/16: asinh(3/4) / asinh(12/5) = ln 2 / ln 5 = 0.4306...
        CHECK_THAT(stretched(0.3125F, parameters(2.4, 0.0, keep_colour)),
                   WithinAbs(ln2 / ln5, 1e-7));
        // s = 1000, x = 0.001: asinh(1) / asinh(1000) = ln(1 + sqrt 2) / ln(1000 + sqrt 1000001)
        // = 0.88137 / 7.60090 = 0.11596. The slope there is about 93, and 0.001 as a float is
        // off by 5e-11.
        CHECK_THAT(
            stretched(0.001F, parameters(1000.0, 0.0, keep_colour)),
            WithinAbs(std::log(1.0 + std::sqrt(2.0)) / std::log(1000.0 + std::sqrt(1000001.0)),
                      1e-7));
        // Black point 1/4: 0.671875 = 1/4 + 3/4 * 9/16, so x = 9/16 again.
        CHECK_THAT(stretched(0.671875F, parameters(4.0 / 3.0, 0.25, keep_colour)),
                   WithinAbs(ln2 / ln3, 1e-7));
    }

    // Colour mode, s = 4/3: I = (0.75 + 0.5625 + 0.375) / 3 = 9/16, so every channel is
    // multiplied by f(I) / I = (ln 2 / ln 3) / (9/16).
    const double k = (ln2 / ln3) / 0.5625;
    const auto rgb = stretched_pixel({0.75F, 0.5625F, 0.375F}, parameters(4.0 / 3.0, 0.0, true));
    CHECK_THAT(rgb[0], WithinAbs(0.75 * k, 1e-7));
    CHECK_THAT(rgb[1], WithinAbs(0.5625 * k, 1e-7));
    CHECK_THAT(rgb[2], WithinAbs(0.375 * k, 1e-7));
    // The same pixel channel by channel: f(0.75) = asinh(1) / asinh(4/3), f(0.375) = asinh(1/2)
    // / asinh(4/3) = ln((1 + sqrt 5) / 2) / ln 3.
    const auto separate =
        stretched_pixel({0.75F, 0.5625F, 0.375F}, parameters(4.0 / 3.0, 0.0, false));
    CHECK_THAT(separate[0], WithinAbs(std::log(1.0 + std::sqrt(2.0)) / ln3, 1e-7));
    CHECK_THAT(separate[1], WithinAbs(ln2 / ln3, 1e-7));
    CHECK_THAT(separate[2], WithinAbs(std::log((1.0 + std::sqrt(5.0)) / 2.0) / ln3, 1e-7));
}

TEST_CASE("arcsinh_stretch is monotonic", "[arcsinh_stretch]") {
    std::vector<float> ramp;
    for (int i = -1000; i <= 11000; ++i) {
        ramp.push_back(static_cast<float>(i) / 10000.0F);
    }
    for (const double s : {0.001, 0.5, 10.0, 300.0, 100000.0}) {
        for (const double black : {0.0, 0.05}) {
            CAPTURE(s, black);
            Image image = row(ramp);
            stretch().apply(image, parameters(s, black, false));
            bool monotonic = true;
            for (std::size_t i = 1; i < image.width(); ++i) {
                monotonic = monotonic && image.at(i, 0) >= image.at(i - 1, 0);
            }
            CHECK(monotonic);
            // Strictly rising between the black point and 1 where the curve is not too flat for
            // steps of 1e-4 in float.
            if (s <= 300.0) {
                const auto first = static_cast<std::size_t>(1000 + black * 10000 + 1);
                for (std::size_t i = first + 1; i <= 11000; ++i) {
                    if (!(image.at(i, 0) > image.at(i - 1, 0))) {
                        FAIL("not strictly rising at " << ramp[i]);
                    }
                }
            }
        }
    }

    // In the colour mode a pixel that becomes brighter without changing colour gets brighter in
    // every channel, until its brightest channel reaches 1.
    for (const double s : {0.001, 10.0, 1000.0}) {
        CAPTURE(s);
        const ParameterSet set = parameters(s, 0.0, true);
        std::vector<float> previous{0.0F, 0.0F, 0.0F};
        for (int i = 1; i <= 2000; ++i) {
            const float scale = static_cast<float>(i) / 1000.0F;
            const auto current =
                stretched_pixel({0.5F * scale, 0.25F * scale, 0.125F * scale}, set);
            for (std::size_t c = 0; c < 3; ++c) {
                if (!(current[c] >= previous[c])) {
                    FAIL("channel " << c << " falls at scale " << scale);
                }
            }
            previous = current;
        }
        CHECK(previous[0] == 1.0F);
    }
}

TEST_CASE("arcsinh_stretch approaches the identity at the smallest strength", "[arcsinh_stretch]") {
    const Image original = starbench::test::varied_image(101, 67, 3);
    // The largest deviation of asinh(s x) / asinh(s) from x on 0..1 is about s^2 / (9 sqrt 3).
    double previous_deviation = 1.0;
    for (const double s : {1.0, 0.1, 0.01, 0.001}) {
        CAPTURE(s);
        Image image = original;
        stretch().apply(image, parameters(s, 0.0, false));
        double deviation = 0.0;
        for (std::size_t i = 0; i < image.sample_count(); ++i) {
            const float before = original.samples()[i];
            const float after = image.samples()[i];
            if (std::isnan(before)) {
                REQUIRE(std::isnan(after));
                continue;
            }
            const double clipped = std::clamp(static_cast<double>(before), 0.0, 1.0);
            deviation = std::max(deviation, std::abs(static_cast<double>(after) - clipped));
        }
        CHECK(deviation <= s * s / (9.0 * std::sqrt(3.0)) * 1.01 + 1e-7);
        CHECK(deviation <= previous_deviation);
        previous_deviation = deviation;
    }
    // At the minimum, within float rounding of the identity.
    CHECK(previous_deviation <= 1.2e-7);

    // The colour mode at the minimum leaves colours and values inside 0..1 as they are too.
    Image image = clean_image(64, 32, 3, 3);
    const Image before = image;
    stretch().apply(image, parameters(0.001, 0.0, true));
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        // f(I) / I is at most 1 + s^2 / 6, plus rounding to float.
        CHECK_THAT(image.samples()[i], WithinAbs(before.samples()[i], 2.5e-7));
    }
}

TEST_CASE("arcsinh_stretch keeps colour ratios only in the colour mode", "[arcsinh_stretch]") {
    const Image original = clean_image(97, 61, 3, 9);
    for (const double s : {3.0, 30.0, 100.0, 3000.0}) {
        CAPTURE(s);
        Image colour = original;
        stretch().apply(colour, parameters(s, 0.0, true));
        Image separate = original;
        stretch().apply(separate, parameters(s, 0.0, false));

        double largest_change_colour = 0.0;
        double largest_change_separate = 0.0;
        for (std::size_t i = 0; i < original.plane_size(); ++i) {
            const double r = original.plane(0)[i];
            const double g = original.plane(1)[i];
            const double b = original.plane(2)[i];
            // Ratios of very small values are dominated by float rounding.
            if (std::min({r, g, b}) < 1e-4) {
                continue;
            }
            const auto change = [&](const Image& result) {
                const double out_r = result.plane(0)[i];
                const double out_g = result.plane(1)[i];
                const double out_b = result.plane(2)[i];
                return std::max(std::abs((out_r / out_g) / (r / g) - 1.0),
                                std::abs((out_b / out_g) / (b / g) - 1.0));
            };
            largest_change_colour = std::max(largest_change_colour, change(colour));
            largest_change_separate = std::max(largest_change_separate, change(separate));
        }
        // Three roundings to float.
        CHECK(largest_change_colour < 4e-7);
        CHECK(largest_change_separate > 0.1);
    }

    // A strongly coloured star core: red stays red in the colour mode, and turns pale when
    // the channels are stretched separately.
    const auto colour = stretched_pixel({0.8F, 0.2F, 0.1F}, parameters(100.0, 0.0, true));
    CHECK_THAT(colour[0] / colour[1], WithinRel(4.0F, 1e-6F));
    CHECK_THAT(colour[0] / colour[2], WithinRel(8.0F, 1e-6F));
    const auto separate = stretched_pixel({0.8F, 0.2F, 0.1F}, parameters(100.0, 0.0, false));
    CHECK(separate[0] / separate[1] < 1.5F);

    // Grey pixels come out the same in both modes, up to rounding.
    for (const float v : {0.001F, 0.01F, 0.2F, 0.7F}) {
        CAPTURE(v);
        const auto grey = stretched_pixel({v, v, v}, parameters(100.0, 0.0, true));
        const float alone = stretched(v, parameters(100.0, 0.0, false));
        for (const float c : grey) {
            CHECK_THAT(c, WithinRel(alone, 3e-7F));
        }
    }
}

TEST_CASE("arcsinh_stretch darkens pixels beyond white without changing their colour",
          "[arcsinh_stretch]") {
    // s = 12/5, I = (0.75 + 0.125 + 0.0625) / 3 = 5/16: k = (ln 2 / ln 5) / (5/16) = 1.378, so red
    // would become 1.034. The pixel is divided by that, which leaves the ratios 1 : 1/6 : 1/12.
    const auto over = stretched_pixel({0.75F, 0.125F, 0.0625F}, parameters(2.4, 0.0, true));
    CHECK(over[0] == 1.0F);
    CHECK_THAT(over[1], WithinAbs(1.0 / 6.0, 1e-7));
    CHECK_THAT(over[2], WithinAbs(1.0 / 12.0, 1e-7));

    // Input above 1: the colour is kept whatever the strength.
    for (const double s : {0.001, 1.0, 100.0, 100000.0}) {
        CAPTURE(s);
        const auto bright = stretched_pixel({2.0F, 1.0F, 0.5F}, parameters(s, 0.0, true));
        CHECK(bright == std::vector<float>{1.0F, 0.5F, 0.25F});
        // Channel by channel, values above 1 are clipped to 1 first.
        const auto separate = stretched_pixel({2.0F, 1.0F, 0.5F}, parameters(s, 0.0, false));
        CHECK(separate[0] == 1.0F);
        CHECK(separate[1] == 1.0F);
        CHECK(separate[2] == stretched(0.5F, parameters(s, 0.0, false)));
    }

    // Infinity is the brightest possible value: it becomes 1 and the other channels nearly 0.
    const auto star = stretched_pixel({infinite, 0.5F, 0.25F}, parameters(100.0, 0.0, true));
    CHECK(star[0] == 1.0F);
    CHECK(star[1] >= 0.0F);
    CHECK(star[1] < 1e-30F);
    CHECK(star[2] >= 0.0F);
    CHECK(star[2] < 1e-30F);
    CHECK(stretched_pixel({infinite, -infinite, 0.5F}, parameters(100.0, 0.0, false)) ==
          std::vector<float>{1.0F, 0.0F, stretched(0.5F, parameters(100.0, 0.0, false))});

    // No result leaves 0..1 (NaN apart), in either mode, for any input.
    for (const bool keep_colour : {true, false}) {
        for (const double s : {0.001, 2.0, 100.0, 100000.0}) {
            CAPTURE(keep_colour, s);
            Image image = starbench::test::varied_image(53, 41, 3, 4);
            for (float& sample : image.samples()) {
                // Many values above 1, but fewer than half: more would be data numbers, which
                // the stretch refuses (starbench/data_numbers.h).
                sample *= 1.8F;
            }
            stretch().apply(image, parameters(s, 0.0, keep_colour));
            bool inside = true;
            for (const float v : image.samples()) {
                inside = inside && (std::isnan(v) || (v >= 0.0F && v <= 1.0F));
            }
            CHECK(inside);
        }
    }
}

TEST_CASE("arcsinh_stretch clips at the black point", "[arcsinh_stretch]") {
    // A black point exactly representable as float, so that the sample at the point itself is
    // tested.
    for (const bool keep_colour : {true, false}) {
        CAPTURE(keep_colour);
        const ParameterSet set = parameters(50.0, 0.125, keep_colour);
        for (const float below : {-infinite, -5.0F, 0.0F, 0.1F, 0.125F}) {
            CAPTURE(below);
            CHECK(stretched(below, set) == 0.0F);
            CHECK(stretched_pixel({below, below, below}, set) ==
                  std::vector<float>{0.0F, 0.0F, 0.0F});
        }
        CHECK(stretched(std::nextafter(0.125F, 1.0F), set) > 0.0F);
    }

    // In the colour mode a channel below the black point is 0 and counts as 0 in the intensity:
    // (0.625 - 0.5, 0.125 - 0.5, 0.875 - 0.5) / 0.5 = (0.25, 0, 0.75), I = 1/3.
    const auto rgb = stretched_pixel({0.625F, 0.125F, 0.875F}, parameters(3.0, 0.5, true));
    const auto expected = stretched_pixel({0.25F, 0.0F, 0.75F}, parameters(3.0, 0.0, true));
    CHECK(rgb[1] == 0.0F);
    CHECK_THAT(rgb[0], WithinAbs(expected[0], 1e-7));
    CHECK_THAT(rgb[2], WithinAbs(expected[2], 1e-7));
    CHECK_THAT(rgb[2] / rgb[0], WithinRel(3.0F, 1e-6F));
}

TEST_CASE("arcsinh_stretch keeps NaN", "[arcsinh_stretch]") {
    for (const bool keep_colour : {true, false}) {
        CAPTURE(keep_colour);
        for (const double s : {0.001, 100.0, 100000.0}) {
            Image image = row({not_a_number, 0.5F, not_a_number});
            stretch().apply(image, parameters(s, 0.1, keep_colour));
            CHECK(std::isnan(image.at(0, 0)));
            CHECK_FALSE(std::isnan(image.at(1, 0)));
            CHECK(std::isnan(image.at(2, 0)));
        }
        const auto none = stretched_pixel({not_a_number, not_a_number, not_a_number},
                                          parameters(100.0, 0.0, keep_colour));
        CHECK(std::isnan(none[0]));
        CHECK(std::isnan(none[1]));
        CHECK(std::isnan(none[2]));
    }

    // In the colour mode a channel without a value is left out of the intensity: the other two
    // channels come out as for a two-channel pixel.
    const ParameterSet set = parameters(100.0, 0.0, true);
    const auto partial = stretched_pixel({not_a_number, 0.5F, 0.25F}, set);
    const auto two = stretched_pixel({0.5F, 0.25F}, set);
    CHECK(std::isnan(partial[0]));
    CHECK(partial[1] == two[0]);
    CHECK(partial[2] == two[1]);
    CHECK_THAT(partial[1] / partial[2], WithinRel(2.0F, 1e-6F));
}

TEST_CASE("arcsinh_stretch is accurate for very small values and large strengths",
          "[arcsinh_stretch]") {
    // Near 0 the curve is a straight line with slope s / asinh(s); no 0/0 and no loss of
    // precision for tiny values. Results below the smallest normal float can only be as exact as
    // the spacing of subnormal floats.
    const auto close = [](float result, double expected) {
        return expected >= static_cast<double>(std::numeric_limits<float>::min())
                   ? std::abs(static_cast<double>(result) / expected - 1.0) <= 1e-6
                   : std::abs(static_cast<double>(result) - expected) <=
                         static_cast<double>(std::numeric_limits<float>::denorm_min());
    };
    for (const bool keep_colour : {true, false}) {
        for (const double s : {0.001, 1.0, 1000.0, 100000.0}) {
            for (const float x : {1e-30F, 1e-20F, 1e-12F, std::numeric_limits<float>::min(),
                                  std::numeric_limits<float>::denorm_min()}) {
                CAPTURE(keep_colour, s, x);
                const float result = stretched(x, parameters(s, 0.0, keep_colour));
                const double expected = static_cast<double>(x) * s / std::asinh(s);
                CAPTURE(result, expected);
                CHECK(close(result, expected));
                const auto grey = stretched_pixel({x, x, x}, parameters(s, 0.0, keep_colour));
                CAPTURE(grey[1]);
                CHECK(close(grey[1], expected));
            }
        }
    }
    // Large strength: everything finite and inside 0..1.
    Image image = clean_image(64, 64, 3, 5);
    stretch().apply(image, parameters(100000.0, 0.0, true));
    CHECK(std::all_of(image.samples().begin(), image.samples().end(),
                      [](float v) { return v >= 0.0F && v <= 1.0F; }));
}

TEST_CASE("arcsinh_stretch handles mono, RGB and other numbers of channels", "[arcsinh_stretch]") {
    // Mono: both modes give exactly the same result.
    const Image mono = starbench::test::varied_image(37, 29, 1, 6);
    Image colour = mono;
    stretch().apply(colour, parameters(250.0, 0.01, true));
    Image separate = mono;
    stretch().apply(separate, parameters(250.0, 0.01, false));
    CHECK(starbench::test::identical(colour, separate));

    // Separate channels: every channel of an RGB image as if it were a mono image.
    const ParameterSet set = parameters(80.0, 0.02, false);
    Image rgb = starbench::test::varied_image(23, 19, 3, 5);
    std::vector<Image> planes;
    for (std::size_t c = 0; c < 3; ++c) {
        Image plane(rgb.width(), rgb.height(), 1);
        const auto samples = rgb.plane(c);
        std::copy(samples.begin(), samples.end(), plane.samples().begin());
        stretch().apply(plane, set);
        planes.push_back(plane);
    }
    stretch().apply(rgb, set);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(same_samples(rgb.plane(c), planes[c].samples()));
    }

    // Colour mode with 2 and 4 channels: the intensity is the mean of all channels.
    // s = 4/3 and I = 9/16 as in the hand-calculated values: factor (ln 2 / ln 3) / (9/16).
    const double k = (ln2 / ln3) / 0.5625;
    const ParameterSet colour_set = parameters(4.0 / 3.0, 0.0, true);
    const auto two = stretched_pixel({0.75F, 0.375F}, colour_set);
    CHECK_THAT(two[0], WithinAbs(0.75 * k, 1e-7));
    CHECK_THAT(two[1], WithinAbs(0.375 * k, 1e-7));
    const auto four = stretched_pixel({0.75F, 0.5625F, 0.375F, 0.5625F}, colour_set);
    CHECK_THAT(four[0], WithinAbs(0.75 * k, 1e-7));
    CHECK_THAT(four[1], WithinAbs(0.5625 * k, 1e-7));
    CHECK_THAT(four[2], WithinAbs(0.375 * k, 1e-7));
    CHECK_THAT(four[3], WithinAbs(0.5625 * k, 1e-7));
    const auto five =
        stretched_pixel({3.0F, 1.5F, 0.0F, 0.75F, not_a_number}, parameters(10.0, 0.0, true));
    CHECK(five[0] == 1.0F);
    CHECK(five[1] == 0.5F);
    CHECK(five[2] == 0.0F);
    CHECK(five[3] == 0.25F);
    CHECK(std::isnan(five[4]));

    // Separate channels with 4 channels: each like mono.
    const auto four_separate =
        stretched_pixel({0.75F, 0.5625F, 0.375F, 0.5625F}, parameters(4.0 / 3.0, 0.0, false));
    CHECK_THAT(four_separate[1], WithinAbs(ln2 / ln3, 1e-7));
    CHECK(four_separate[1] == four_separate[3]);
}

TEST_CASE("arcsinh_stretch does not depend on the number of threads", "[arcsinh_stretch]") {
    // The generic process tests cover RGB; here mono and four channels, in both modes, over many
    // blocks of the parallel loop.
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const std::size_t channels : {std::size_t{1}, std::size_t{4}}) {
        const Image original = starbench::test::varied_image(613, 409, channels, 8);
        for (const bool keep_colour : {true, false}) {
            CAPTURE(channels, keep_colour);
            const ParameterSet set = parameters(500.0, 0.003, keep_colour);
            Image single = original;
            ExecutionContext one_thread;
            one_thread.thread_limit = 1;
            stretch().apply(single, set, one_thread);
            for (const unsigned threads : {2U, 5U, cores, 0U}) {
                CAPTURE(threads);
                Image multi = original;
                ExecutionContext context;
                context.thread_limit = threads;
                stretch().apply(multi, set, context);
                CHECK(starbench::test::identical(single, multi));
            }
        }
    }
}

TEST_CASE("arcsinh_stretch stops when cancelled", "[arcsinh_stretch]") {
    // More than one block of the parallel loop, on one thread: the request made after the first
    // block is seen before the second.
    const Image original = starbench::test::varied_image(512, 512, 3);
    for (const bool keep_colour : {true, false}) {
        CAPTURE(keep_colour);
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.thread_limit = 1;
        context.cancel = &cancel;
        std::size_t reports = 0;
        context.progress = [&](double) {
            ++reports;
            cancel = true;
        };
        Image image = original;
        CHECK_THROWS_AS(stretch().apply(image, parameters(100.0, 0.0, keep_colour), context),
                        starbench::ProcessCancelled);
        CHECK(reports == 1);
        CHECK(starbench::test::identical(image, original));
    }
}

namespace {

/// FNV-1a over the bits of the samples, every NaN counted as one value.
std::uint64_t sample_hash(const Image& image) {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    for (const float sample : image.samples()) {
        const std::uint32_t bits =
            std::isnan(sample) ? 0x7FC00000U : std::bit_cast<std::uint32_t>(sample);
        for (unsigned shift = 0; shift < 32; shift += 8) {
            hash ^= (bits >> shift) & 0xFFU;
            hash *= 0x100000001B3ULL;
        }
    }
    return hash;
}

} // namespace

TEST_CASE("arcsinh_stretch gives with settings of the first version what it gave",
          "[arcsinh_stretch]") {
    struct Case {
        std::size_t channels;
        double strength;
        double black;
        bool keep_colour;
        std::uint64_t hash;
    };
    // Taken with the first version of the process, before the automatic settings, the brightness
    // weights, the highlights and the colour amount were added.
    const std::vector<Case> cases{
        {1, 100.0, 0.0, true, 0x65EEBF7CF2AF4175ULL},
        {3, 100.0, 0.0, true, 0x8BE88E7D7AC6F673ULL},
        {3, 100.0, 0.0, false, 0xCB60572A56182E75ULL},
        {3, 1000.0, 0.01, true, 0x22CE8A3F0744547BULL},
        {3, 37.5, 0.002, false, 0xCFA38640795A0F35ULL},
        {4, 2500.0, 0.0001, true, 0x235916B94B0BB7EEULL},
        {3, 0.001, 0.3, true, 0x43EE907CA83E0CBCULL},
        {2, 12.0, 0.05, true, 0x805EB296008217F9ULL},
    };
    for (const Case& c : cases) {
        CAPTURE(c.channels, c.strength, c.black, c.keep_colour);
        Image image = starbench::test::varied_image(97, 61, c.channels, 21);
        starbench::test::add_special_values(image, 22);
        stretch().apply(image, parameters(c.strength, c.black, c.keep_colour));
        CHECK(sample_hash(image) == c.hash);
    }
}

// --- The settings found from the image, the brightness, the highlights and the colour keeping ---

namespace {

using starbench::ParameterValue;

/// A sky of Gaussian noise with the given width on a pedestal per channel, with Gaussian stars
/// (width 1.5 pixels) whose channels have fixed ratios: the synthetic truth of the tests below.
/// Normal deviates by the Box-Muller transform of the raw output of the generator, so that the
/// image is the same with every standard library.
struct Sky {
    std::vector<double> pedestals;
    double noise = 0.0005;
    std::size_t stars = 150;
    std::vector<double> ratios{1.0, 0.7, 0.45};
};

Image synthetic_sky(std::size_t width, std::size_t height, const Sky& sky, unsigned seed) {
    const std::size_t channels = sky.pedestals.size();
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    const auto uniform = [&generator] {
        return (static_cast<double>(generator()) + 0.5) / 4294967296.0;
    };
    const double pi = std::acos(-1.0);
    for (std::size_t c = 0; c < channels; ++c) {
        auto plane = image.plane(c);
        for (float& sample : plane) {
            const double radius = std::sqrt(-2.0 * std::log(uniform()));
            sample = static_cast<float>(sky.pedestals[c] +
                                        sky.noise * radius * std::cos(2.0 * pi * uniform()));
        }
    }
    for (std::size_t s = 0; s < sky.stars; ++s) {
        const double cx = uniform() * static_cast<double>(width);
        const double cy = uniform() * static_cast<double>(height);
        // Peaks from 4 noise widths to above white, most of them faint.
        const double peak = 4.0 * sky.noise * std::pow(1000.0, uniform() * uniform());
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double dx = static_cast<double>(x) - cx;
                const double dy = static_cast<double>(y) - cy;
                const double r2 = dx * dx + dy * dy;
                if (r2 > 64.0) {
                    continue;
                }
                const double profile = peak * std::exp(-r2 / (2.0 * 1.5 * 1.5));
                for (std::size_t c = 0; c < channels; ++c) {
                    image.at(x, y, c) += static_cast<float>(profile * sky.ratios[c % 3]);
                }
            }
        }
    }
    return image;
}

/// The brightness of a pixel of a colour image: the mean of its channels, or the luminance.
double pixel_brightness(const Image& image, std::size_t i, bool luminance) {
    if (luminance) {
        return 0.2126 * image.plane(0)[i] + 0.7152 * image.plane(1)[i] + 0.0722 * image.plane(2)[i];
    }
    double sum = 0.0;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        sum += image.plane(c)[i];
    }
    return sum / static_cast<double>(image.channels());
}

/// The median of the brightness of the pixels.
double median_brightness(const Image& image, bool luminance) {
    std::vector<double> values;
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        values.push_back(pixel_brightness(image, i, luminance));
    }
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

/// The hue angle of an RGB colour in the opponent plane, in radians.
double hue(float r, float g, float b) {
    return std::atan2(std::sqrt(3.0) * (static_cast<double>(g) - b),
                      2.0 * static_cast<double>(r) - g - b);
}

ParameterSet options(std::initializer_list<std::pair<const char*, ParameterValue>> values) {
    ParameterSet set = stretch().default_parameters();
    for (const auto& [identifier, value] : values) {
        set.set(identifier, value);
    }
    return set;
}

ParameterValue text(const char* value) { return ParameterValue{std::string(value)}; }

} // namespace

TEST_CASE("arcsinh_stretch finds the black point a few noise widths below the sky",
          "[arcsinh_stretch]") {
    // Pedestals of a background that is not neutral: the lowest decides.
    for (const auto& pedestals : {std::vector<double>{0.02}, std::vector<double>{0.02, 0.03, 0.025},
                                  std::vector<double>{0.031, 0.0205, 0.026, 0.04}}) {
        const Image image = synthetic_sky(320, 200, Sky{.pedestals = pedestals}, 3);
        const double lowest = *std::min_element(pedestals.begin(), pedestals.end());
        for (const double clipping : {2.8, 1.0, 5.0}) {
            CAPTURE(pedestals.size(), clipping);
            const ParameterSet set = options(
                {{"black_point_from", text("sky")}, {"shadow_clipping", ParameterValue{clipping}}});
            const auto found = starbench::arcsinh_stretch_settings(image, set);
            // Within a third of a noise width of the known pedestal less the clipping: the
            // stars lift the median a little.
            CHECK_THAT(found.black_point, WithinAbs(lowest - clipping * 0.0005, 0.3 * 0.0005));
            // Rounded to the decimals of the parameter.
            CHECK(found.black_point == std::round(found.black_point * 1e7) / 1e7);
            CHECK(found.strength == set.real("strength"));
            REQUIRE_FALSE(found.notes.empty());
            CHECK(found.notes.back().find("black point") != std::string::npos);
        }
    }
    // No sample above 0: the black point is 0.
    const Image dark(8, 8, 3);
    CHECK(starbench::arcsinh_stretch_settings(dark, options({{"black_point_from", text("sky")}}))
              .black_point == 0.0);
}

TEST_CASE("arcsinh_stretch counts a gradient of the sky as noise when it finds the black point",
          "[arcsinh_stretch]") {
    // A sky without stars, with noise of sigma = 0.0005 and a rise of g from the left edge to the
    // right. A sample less the middle of the sky is then a uniform deviate of the width g plus a
    // normal one, whose share below t is
    //     F(t) = s (P((t + g / 2) / s) - P((t - g / 2) / s)) / g,  P(z) = z Phi(z) + phi(z),
    // with s = sigma. The median is the middle, and the median of the darker half the point t with
    // F(t) = 1/4: -0.6745 s without a gradient, near -g / 4 for a steep one.
    constexpr double sigma = 0.0005;
    constexpr double middle = 0.02;
    constexpr std::size_t width = 320;
    constexpr std::size_t height = 200;
    const auto integral_of_normal = [](double z) {
        return z * 0.5 * std::erfc(-z / std::sqrt(2.0)) +
               std::exp(-0.5 * z * z) / std::sqrt(2.0 * std::acos(-1.0));
    };
    std::vector<double> found;
    for (const double gradient : {0.0, 0.002, 0.006}) {
        CAPTURE(gradient);
        double quarter = -0.674489750196 * sigma;
        if (gradient > 0.0) {
            double low = -gradient - 10.0 * sigma;
            double high = 0.0;
            for (int i = 0; i < 100; ++i) {
                const double t = (low + high) / 2.0;
                const double share = sigma *
                                     (integral_of_normal((t + gradient / 2.0) / sigma) -
                                      integral_of_normal((t - gradient / 2.0) / sigma)) /
                                     gradient;
                (share < 0.25 ? low : high) = t;
            }
            quarter = high;
        }
        Image image = synthetic_sky(width, height, Sky{.pedestals = {middle}, .stars = 0}, 11);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double across = (static_cast<double>(x) + 0.5) / width - 0.5;
                image.at(x, y) += static_cast<float>(gradient * across);
            }
        }
        for (const double clipping : {1.0, 2.8}) {
            CAPTURE(clipping);
            const ParameterSet set = options(
                {{"black_point_from", text("sky")}, {"shadow_clipping", ParameterValue{clipping}}});
            const double black = starbench::arcsinh_stretch_settings(image, set).black_point;
            // The two medians of 64000 samples scatter by about sqrt(p (1 - p) / 64000) over the
            // density there, 1e-5 each for the steepest gradient, and the second counts 1.4826 x
            // 2.8 times: four times the 4e-5 that makes.
            CHECK_THAT(black, WithinAbs(middle + clipping * 1.4826 * quarter, 1.6e-4));
            if (clipping == 2.8) {
                found.push_back(black);
            }
        }
    }
    // The steeper the gradient, the lower the black point: by more than nine times the noise here.
    REQUIRE(found.size() == 3);
    CHECK(found[1] < found[0]);
    CHECK(found[2] < found[0] - 9.0 * sigma);
}

TEST_CASE("arcsinh_stretch takes black for the black point where the sky has no noise",
          "[arcsinh_stretch]") {
    const ParameterSet automatic =
        options({{"black_point_from", text("sky")}, {"strength_from", text("background")}});
    // A constant image, whatever its seventh decimal: the background keeps its place above black.
    for (const float level : {0.25F, 0.1234568F, 0.12345674F, 0.0031234F}) {
        CAPTURE(level);
        Image flat(4, 4, 1);
        std::fill(flat.samples().begin(), flat.samples().end(), level);
        const auto found = starbench::arcsinh_stretch_settings(flat, automatic);
        CHECK(found.black_point == 0.0);
        stretch().apply(flat, automatic);
        CHECK_THAT(flat.at(0, 0, 0), WithinAbs(std::max(0.15, static_cast<double>(level)), 1e-3));
    }
    // Coarse steps: more than half of the samples on the lowest one.
    Image coarse(10, 1, 1);
    for (std::size_t x = 0; x < 10; ++x) {
        coarse.at(x, 0) = x < 6 ? 0.1F : 0.2F;
    }
    CHECK(starbench::arcsinh_stretch_settings(coarse, automatic).black_point == 0.0);
}

TEST_CASE("arcsinh_stretch says what its curve does with the background", "[arcsinh_stretch]") {
    // A strongly red image: pixels are darkened at white, so that their brightness ends below
    // the target, which the curve reaches.
    Image red(8, 8, 3);
    std::fill(red.plane(0).begin(), red.plane(0).end(), 0.6F);
    std::fill(red.plane(1).begin(), red.plane(1).end(), 0.03F);
    std::fill(red.plane(2).begin(), red.plane(2).end(), 0.03F);
    const ParameterSet set = options(
        {{"strength_from", text("background")}, {"background_target", ParameterValue{0.5}}});
    const auto found = starbench::arcsinh_stretch_settings(red, set);
    stretch().apply(red, set);
    CHECK(median_brightness(red, false) < 0.4);
    REQUIRE_FALSE(found.notes.empty());
    CHECK_THAT(found.notes.back(),
               Catch::Matchers::ContainsSubstring("whose curve takes the background to 0.5"));
}

TEST_CASE("arcsinh_stretch brings the background to the target", "[arcsinh_stretch]") {
    const Image image = synthetic_sky(320, 200, Sky{.pedestals = {0.02, 0.023, 0.021}}, 5);
    for (const char* brightness : {"mean", "luminance"}) {
        for (const double target : {0.05, 0.15, 0.25, 0.5}) {
            for (const bool sky : {false, true}) {
                CAPTURE(brightness, target, sky);
                ParameterSet set = options({{"strength_from", text("background")},
                                            {"background_target", ParameterValue{target}},
                                            {"brightness", text(brightness)},
                                            {"black_point", ParameterValue{0.0185}}});
                if (sky) {
                    set.set("black_point_from", std::string("sky"));
                }
                Image stretched = image;
                std::vector<std::string> messages;
                ExecutionContext context;
                context.messages = [&](std::string_view message) {
                    messages.emplace_back(message);
                };
                stretch().apply(stretched, set, context);
                // The median brightness of the result is the target: within the rounding of
                // the strength to three decimals and of the samples to float.
                CHECK_THAT(median_brightness(stretched, std::string(brightness) == "luminance"),
                           WithinAbs(target, 1e-4));
                REQUIRE_FALSE(messages.empty());
                CHECK(messages.back().find("strength ") != std::string::npos);

                // The values found, given, give the same image bit for bit.
                const auto found = starbench::arcsinh_stretch_settings(image, set);
                CHECK(found.strength == std::round(found.strength * 1000.0) / 1000.0);
                ParameterSet given = set;
                given.set("strength_from", std::string("given"));
                given.set("black_point_from", std::string("given"));
                given.set("strength", found.strength);
                given.set("black_point", found.black_point);
                Image again = image;
                stretch().apply(again, given);
                CHECK(starbench::test::identical(again, stretched));
            }
        }
    }
}

TEST_CASE("arcsinh_stretch says where the target cannot be reached", "[arcsinh_stretch]") {
    const Image image = synthetic_sky(64, 48, Sky{.pedestals = {0.02, 0.02, 0.02}}, 7);
    // A black point above the sky: nothing to bring to the target.
    ParameterSet set =
        options({{"strength_from", text("background")}, {"black_point", ParameterValue{0.5}}});
    Image copy = image;
    CHECK_THROWS_WITH(stretch().apply(copy, set),
                      Catch::Matchers::ContainsSubstring("at or below the black point"));
    CHECK(starbench::test::identical(copy, image));
    // With next to no spread the rounded black point reaches the sky: suggest a lower manual
    // value.
    Image flat(4, 4, 1);
    for (std::size_t i = 0; i < flat.sample_count(); ++i) {
        flat.samples()[i] = i % 2 == 0 ? 0.12345678F : 0.12345679F;
    }
    ParameterSet automatic = set;
    automatic.set("black_point_from", std::string("sky"));
    CHECK_THROWS_WITH(starbench::arcsinh_stretch_settings(flat, automatic),
                      Catch::Matchers::ContainsSubstring("Black point from") &&
                          Catch::Matchers::ContainsSubstring("Given value"));
    // A background above the target: the smallest strength.
    set.set("black_point", 0.0);
    set.set("background_target", 0.01);
    CHECK(starbench::arcsinh_stretch_settings(image, set).strength == 0.001);
    // An image without any sample above 0.
    CHECK_THROWS_AS(starbench::arcsinh_stretch_settings(Image(4, 4, 3), set),
                    starbench::ProcessError);
}

TEST_CASE("arcsinh_stretch keeps the colour ratios exactly where nothing turns white or clips",
          "[arcsinh_stretch]") {
    const Image image = synthetic_sky(200, 160, Sky{.pedestals = {0.02, 0.02, 0.02}}, 9);
    for (const char* brightness : {"mean", "luminance"}) {
        CAPTURE(brightness);
        const double black = 0.019;
        Image stretched = image;
        stretch().apply(stretched, options({{"strength", ParameterValue{500.0}},
                                            {"black_point", ParameterValue{black}},
                                            {"brightness", text(brightness)}}));
        std::size_t checked = 0;
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            const double r = static_cast<double>(image.plane(0)[i]) - black;
            if (r < 0.01 || stretched.plane(0)[i] >= 1.0F) {
                continue;
            }
            for (std::size_t c = 1; c < 3; ++c) {
                const double x = static_cast<double>(image.plane(c)[i]) - black;
                CHECK_THAT(static_cast<double>(stretched.plane(c)[i]) / stretched.plane(0)[i],
                           WithinRel(x / r, 1e-6));
            }
            ++checked;
        }
        CHECK(checked > 100);
    }
}

TEST_CASE("arcsinh_stretch turns highlights white and leaves the midtones", "[arcsinh_stretch]") {
    for (const char* brightness : {"mean", "luminance"}) {
        const bool luminance = std::string(brightness) == "luminance";
        for (const double power : {1.0, 5.0, 20.0}) {
            CAPTURE(brightness, power);
            const ParameterSet white = options({{"highlights", text("white")},
                                                {"whitening_power", ParameterValue{power}},
                                                {"brightness", text(brightness)},
                                                {"strength", ParameterValue{50.0}}});
            // At a brightness of 1 and above: neutral white.
            for (const auto& colour :
                 {std::vector<float>{1.2F, 1.0F, 0.8F}, std::vector<float>{3.0F, 0.5F, 0.1F},
                  std::vector<float>{1.0F, 1.0F, 1.0F}}) {
                CHECK(stretched_pixel(colour, white) == std::vector<float>{1.0F, 1.0F, 1.0F});
            }
            // Below: the colour moves towards grey by at most L^p of the stretched brightness L.
            ParameterSet kept = white;
            kept.set("highlights", std::string("keep_colour"));
            const Image image = clean_image(97, 89, 3, 11);
            Image a = image;
            Image b = image;
            stretch().apply(a, white);
            stretch().apply(b, kept);
            for (std::size_t i = 0; i < image.plane_size(); ++i) {
                if (std::max({b.plane(0)[i], b.plane(1)[i], b.plane(2)[i]}) >= 1.0F) {
                    continue;
                }
                const double bound = std::pow(pixel_brightness(b, i, luminance), power) + 1e-6;
                for (std::size_t c = 0; c < 3; ++c) {
                    CHECK(std::abs(static_cast<double>(a.plane(c)[i]) - b.plane(c)[i]) <= bound);
                }
            }
        }
    }
}

TEST_CASE("arcsinh_stretch keeps the hue of a saturated star", "[arcsinh_stretch]") {
    for (const char* highlights : {"keep_colour", "white"}) {
        for (const char* brightness : {"mean", "luminance"}) {
            CAPTURE(highlights, brightness);
            const ParameterSet set = options({{"highlights", text(highlights)},
                                              {"brightness", text(brightness)},
                                              {"strength", ParameterValue{1000.0}}});
            // A blue star from faint to far beyond white.
            const double expected = hue(0.3F, 0.5F, 1.0F);
            bool turned_white = false;
            for (double amplitude = 1e-4; amplitude < 300.0; amplitude *= 1.3) {
                CAPTURE(amplitude);
                const auto out = stretched_pixel({static_cast<float>(0.3 * amplitude),
                                                  static_cast<float>(0.5 * amplitude),
                                                  static_cast<float>(amplitude)},
                                                 set);
                const double chroma =
                    std::max({out[0], out[1], out[2]}) - std::min({out[0], out[1], out[2]});
                if (chroma < 1e-3) {
                    turned_white = true;
                    continue;
                }
                CHECK_THAT(hue(out[0], out[1], out[2]), WithinAbs(expected, 1e-3));
            }
            // Only the white highlights end in white.
            CHECK(turned_white == (std::string(highlights) == "white"));
        }
    }
}

TEST_CASE("arcsinh_stretch mixes the colour-keeping result with the stretch of each channel",
          "[arcsinh_stretch]") {
    Image image = starbench::test::varied_image(131, 67, 3, 13);
    starbench::test::add_special_values(image, 14);
    const auto applied = [&image](const ParameterSet& set) {
        Image result = image;
        stretch().apply(result, set);
        return result;
    };
    for (const char* highlights : {"keep_colour", "white"}) {
        CAPTURE(highlights);
        const auto with = [&](double amount, double falloff) {
            return options({{"colour_keeping", ParameterValue{amount}},
                            {"shadow_falloff", ParameterValue{falloff}},
                            {"highlights", text(highlights)},
                            {"strength", ParameterValue{300.0}},
                            {"black_point", ParameterValue{0.01}}});
        };
        ParameterSet alone = with(1.0, 0.0);
        alone.set("keep_colour", false);
        const Image separate = applied(alone);
        const Image full = applied(with(1.0, 0.0));
        // 0: the stretch of each channel exactly; 1: the colour-keeping result exactly.
        CHECK(starbench::test::identical(applied(with(0.0, 0.0)), separate));
        CHECK(starbench::test::identical(applied(with(0.0, 2.0)), separate));
        // In between: between the two.
        const Image half = applied(with(0.5, 0.0));
        const Image fading = applied(with(1.0, 1.0));
        for (std::size_t i = 0; i < image.sample_count(); ++i) {
            const float a = full.samples()[i];
            const float b = separate.samples()[i];
            if (std::isnan(a)) {
                CHECK(std::isnan(half.samples()[i]));
                CHECK(std::isnan(fading.samples()[i]));
                continue;
            }
            CHECK_THAT(half.samples()[i], WithinAbs((static_cast<double>(a) + b) / 2.0, 1e-7));
            CHECK(fading.samples()[i] >= std::min(a, b) - 1e-7F);
            CHECK(fading.samples()[i] <= std::max(a, b) + 1e-7F);
        }
    }
    // With the default highlights, the colour keeping at 1 is the first version's result.
    ParameterSet first = stretch().default_parameters();
    first.set("colour_keeping", 1.0);
    CHECK(starbench::test::identical(applied(first), applied(stretch().default_parameters())));
}

TEST_CASE("arcsinh_stretch is pointwise only with given settings", "[arcsinh_stretch]") {
    CHECK(starbench::pointwise_with(stretch().default_parameters()));
    CHECK_FALSE(starbench::pointwise_with(options({{"strength_from", text("background")}})));
    CHECK_FALSE(starbench::pointwise_with(options({{"black_point_from", text("sky")}})));
    CHECK(starbench::pointwise_with(options({{"highlights", text("white")},
                                             {"brightness", text("luminance")},
                                             {"colour_keeping", ParameterValue{0.3}}})));
}

TEST_CASE("arcsinh_stretch with all its settings does not depend on the threads and stops when "
          "cancelled",
          "[arcsinh_stretch]") {
    const Image original = synthetic_sky(613, 409, Sky{.pedestals = {0.02, 0.025, 0.022}}, 15);
    const ParameterSet set = options({{"strength_from", text("background")},
                                      {"black_point_from", text("sky")},
                                      {"brightness", text("luminance")},
                                      {"highlights", text("white")},
                                      {"colour_keeping", ParameterValue{0.8}},
                                      {"shadow_falloff", ParameterValue{0.5}}});
    Image single = original;
    ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    stretch().apply(single, set, one_thread);
    for (const unsigned threads : {2U, 5U, 0U}) {
        CAPTURE(threads);
        Image multi = original;
        ExecutionContext context;
        context.thread_limit = threads;
        stretch().apply(multi, set, context);
        CHECK(starbench::test::identical(single, multi));
    }
    // Cancelled while the settings are found, and while the image is stretched.
    for (const std::size_t at : {std::size_t{1}, std::size_t{12}}) {
        CAPTURE(at);
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.thread_limit = 1;
        context.cancel = &cancel;
        std::size_t reports = 0;
        double fraction = 0.0;
        context.progress = [&](double value) {
            CHECK(value >= fraction);
            fraction = value;
            if (++reports == at) {
                cancel = true;
            }
        };
        Image image = original;
        CHECK_THROWS_AS(stretch().apply(image, set, context), starbench::ProcessCancelled);
        CHECK(starbench::test::identical(image, original));
    }
}
