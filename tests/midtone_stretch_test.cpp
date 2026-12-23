// SPDX-License-Identifier: GPL-3.0-or-later

// midtone_stretch. Expected values are worked out by hand from
// f(x) = ((m - 1) x) / ((2m - 1) x - m) after x = (value - black) / (white - black), clipped to
// 0..1.

#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& stretch() {
    const Process* process = starbench::find_process("midtone_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet parameters(double black, double midtone, double white) {
    ParameterSet set = stretch().default_parameters();
    set.set("black_point", black);
    set.set("midtone", midtone);
    set.set("white_point", white);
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

/// The result for a single sample.
float stretched(float sample, const ParameterSet& set) {
    // Beside two samples of 0.5: a sample above 1 alone would be an image in data numbers, which
    // the stretch refuses (starbench/data_numbers.h); it is pointwise, so they do not change it.
    Image image = row({sample, 0.5F, 0.5F});
    stretch().apply(image, set);
    return image.at(0, 0);
}

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

} // namespace

TEST_CASE("midtone_stretch declares black point, midtone and white point", "[midtone_stretch]") {
    const auto& declaration = stretch().declaration();
    CHECK(declaration.label == "Histogram Stretch");
    CHECK(declaration.keeps_size);
    // The three points, the switch for channels each by itself, the points of green and blue,
    // which show only with it, and the points of the single channels' own stretches.
    REQUIRE(declaration.parameters.size() == 19);
    CHECK(declaration.parameters[0].identifier == "black_point");
    CHECK(declaration.parameters[1].identifier == "midtone");
    CHECK(declaration.parameters[2].identifier == "white_point");
    CHECK(declaration.parameters[2].advanced);
    CHECK(declaration.parameters[3].identifier == "channels_apart");
    CHECK(declaration.parameters[3].advanced);
    const std::vector<std::string> coloured{"green_black_point", "green_midtone",
                                            "green_white_point", "blue_black_point",
                                            "blue_midtone",      "blue_white_point"};
    for (std::size_t i = 0; i < coloured.size(); ++i) {
        const auto& parameter = declaration.parameters[4 + i];
        CHECK(parameter.identifier == coloured[i]);
        CHECK(parameter.advanced);
        REQUIRE(parameter.used_when.has_value());
        CHECK(parameter.used_when->parameter == "channels_apart");
    }

    const ParameterSet defaults = stretch().default_parameters();
    CHECK(defaults.real("black_point") == 0.0);
    CHECK(defaults.real("midtone") == 0.5);
    CHECK(defaults.real("white_point") == 1.0);

    // The midtone must stay strictly between 0 and 1.
    ParameterSet set = stretch().default_parameters();
    CHECK_THROWS_AS(set.set("midtone", 0.0), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("midtone", 1.0), starbench::ParameterError);
}

TEST_CASE("midtone_stretch with the defaults is the identity inside 0..1", "[midtone_stretch]") {
    Image image = starbench::test::varied_image(101, 67, 3);
    const Image original = image;
    stretch().apply(image, stretch().default_parameters());
    REQUIRE(image.sample_count() == original.sample_count());
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        const float before = original.samples()[i];
        const float after = image.samples()[i];
        CAPTURE(i, before, after);
        if (std::isnan(before)) {
            CHECK(std::isnan(after));
        } else if (before < 0.0F) {
            CHECK(after == 0.0F);
        } else if (before > 1.0F) {
            CHECK(after == 1.0F);
        } else {
            CHECK(after == before); // exactly
        }
    }
    CHECK(image.metadata() == original.metadata());
}

TEST_CASE("midtone_stretch keeps 0 and 1 and maps the midtone to 0.5", "[midtone_stretch]") {
    for (const double m : {0.0001, 0.002, 0.1, 0.25, 0.5, 0.75, 0.9, 0.9999}) {
        CAPTURE(m);
        const ParameterSet set = parameters(0.0, m, 1.0);
        CHECK(stretched(0.0F, set) == 0.0F);
        CHECK(stretched(1.0F, set) == 1.0F);
        const auto m_sample = static_cast<float>(m);
        // The sample is m rounded to float; the slope of f at m is 1 / (4 m (1 - m)).
        const double tolerance = 1e-6 + std::abs(m_sample - m) / (4.0 * m * (1.0 - m));
        CHECK_THAT(stretched(m_sample, set), WithinAbs(0.5, tolerance));
    }
}

TEST_CASE("midtone_stretch gives the hand-calculated values", "[midtone_stretch]") {
    // f = (m - 1) x / ((2m - 1) x - m)
    // m = 0.25, x = 0.5:  -0.375 / -0.5 = 0.75
    CHECK_THAT(stretched(0.5F, parameters(0.0, 0.25, 1.0)), WithinAbs(0.75, 1e-7));
    // m = 0.2, x = 0.5:   -0.4 / -0.5 = 0.8
    CHECK_THAT(stretched(0.5F, parameters(0.0, 0.2, 1.0)), WithinAbs(0.8, 1e-7));
    // m = 0.75, x = 0.5:  -0.125 / -0.5 = 0.25
    CHECK_THAT(stretched(0.5F, parameters(0.0, 0.75, 1.0)), WithinAbs(0.25, 1e-7));
    // m = 0.1, x = 0.2:   -0.18 / -0.26 = 9 / 13
    CHECK_THAT(stretched(0.2F, parameters(0.0, 0.1, 1.0)), WithinAbs(9.0 / 13.0, 1e-6));
    // m = 0.01, x = 0.05: -0.0495 / -0.059 = 0.838983...
    CHECK_THAT(stretched(0.05F, parameters(0.0, 0.01, 1.0)), WithinAbs(0.0495 / 0.059, 1e-6));

    // Black point 0.1 and white point 0.5: 0.3 lies halfway, 0.2 a quarter of the way.
    const ParameterSet set = parameters(0.1, 0.25, 0.5);
    CHECK_THAT(stretched(0.3F, set), WithinAbs(0.75, 1e-6));
    CHECK_THAT(stretched(0.2F, set), WithinAbs(0.5, 1e-6));
    // Without midtone change the range is only rescaled: (0.4 - 0.1) / 0.4 = 0.75.
    CHECK_THAT(stretched(0.4F, parameters(0.1, 0.5, 0.5)), WithinAbs(0.75, 1e-6));
}

TEST_CASE("midtone_stretch is monotonic", "[midtone_stretch]") {
    std::vector<float> ramp;
    for (int i = -1000; i <= 11000; ++i) {
        ramp.push_back(static_cast<float>(i) / 10000.0F);
    }
    for (const double m : {0.0001, 0.01, 0.3, 0.5, 0.8, 0.9999}) {
        for (const auto& [black, white] : {std::pair{0.0, 1.0}, std::pair{0.05, 0.7}}) {
            CAPTURE(m, black, white);
            Image image = row(ramp);
            stretch().apply(image, parameters(black, m, white));
            bool monotonic = true;
            for (std::size_t i = 1; i < image.width(); ++i) {
                monotonic = monotonic && image.at(i, 0) >= image.at(i - 1, 0);
            }
            CHECK(monotonic);
            // Strictly rising between the black and the white point for moderate midtones.
            if (m >= 0.01 && m <= 0.9) {
                const auto first = static_cast<std::size_t>(1000 + black * 10000 + 1);
                const auto last = static_cast<std::size_t>(1000 + white * 10000 - 1);
                for (std::size_t i = first + 1; i <= last; ++i) {
                    if (!(image.at(i, 0) > image.at(i - 1, 0))) {
                        FAIL("not strictly rising at " << ramp[i]);
                    }
                }
            }
        }
    }
}

TEST_CASE("midtone_stretch clips at the black and white point", "[midtone_stretch]") {
    // Black and white point exactly representable as float, so that the samples at the points
    // themselves are tested.
    const ParameterSet set = parameters(0.125, 0.3, 0.75);
    for (const float below : {-infinite, -5.0F, 0.0F, 0.1F, 0.125F}) {
        CAPTURE(below);
        CHECK(stretched(below, set) == 0.0F);
    }
    for (const float above : {0.75F, 0.9F, 1.0F, 7.0F, infinite}) {
        CAPTURE(above);
        CHECK(stretched(above, set) == 1.0F);
    }
    const float just_above_black = stretched(std::nextafter(0.125F, 1.0F), set);
    CHECK(just_above_black > 0.0F);
    const float just_below_white = stretched(std::nextafter(0.75F, 0.0F), set);
    CHECK(just_below_white < 1.0F);
}

TEST_CASE("midtone_stretch keeps NaN", "[midtone_stretch]") {
    for (const auto& set : {stretch().default_parameters(), parameters(0.1, 0.01, 0.9)}) {
        Image image = row({not_a_number, 0.5F, not_a_number});
        stretch().apply(image, set);
        CHECK(std::isnan(image.at(0, 0)));
        CHECK_FALSE(std::isnan(image.at(1, 0)));
        CHECK(std::isnan(image.at(2, 0)));
    }
}

TEST_CASE("midtone_stretch treats mono and every RGB channel alike", "[midtone_stretch]") {
    const ParameterSet set = parameters(0.02, 0.05, 0.95);
    Image rgb = starbench::test::varied_image(23, 19, 3, 5);
    std::vector<Image> planes;
    for (std::size_t c = 0; c < 3; ++c) {
        Image mono(rgb.width(), rgb.height(), 1);
        const auto plane = rgb.plane(c);
        std::copy(plane.begin(), plane.end(), mono.samples().begin());
        stretch().apply(mono, set);
        planes.push_back(mono);
    }
    stretch().apply(rgb, set);
    REQUIRE(rgb.channels() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        const auto plane = rgb.plane(c);
        const auto expected = planes[c].samples();
        bool equal = true;
        for (std::size_t i = 0; i < plane.size(); ++i) {
            equal = equal &&
                    (plane[i] == expected[i] || (std::isnan(plane[i]) && std::isnan(expected[i])));
        }
        CHECK(equal);
    }
}

TEST_CASE("midtone_stretch stretches each channel by itself with channels_apart",
          "[midtone_stretch]") {
    ParameterSet set = parameters(0.02, 0.05, 0.95);
    set.set("green_black_point", 0.01);
    set.set("green_midtone", 0.2);
    set.set("green_white_point", 0.9);
    set.set("blue_black_point", 0.03);
    set.set("blue_midtone", 0.4);
    set.set("blue_white_point", 1.0);
    // Off, the points of green and blue are not used.
    Image together = starbench::test::varied_image(23, 19, 4, 5);
    Image expected_together = together;
    stretch().apply(expected_together, parameters(0.02, 0.05, 0.95));
    stretch().apply(together, set);
    CHECK(starbench::test::identical(together, expected_together));

    // On, each of the first three channels takes its own; a fourth takes red's.
    set.set("channels_apart", true);
    const Image input = starbench::test::varied_image(23, 19, 4, 5);
    Image apart = input;
    stretch().apply(apart, set);
    const std::vector<ParameterSet> each{parameters(0.02, 0.05, 0.95), parameters(0.01, 0.2, 0.9),
                                         parameters(0.03, 0.4, 1.0), parameters(0.02, 0.05, 0.95)};
    for (std::size_t c = 0; c < 4; ++c) {
        CAPTURE(c);
        Image mono(input.width(), input.height(), 1);
        const auto plane = input.plane(c);
        std::copy(plane.begin(), plane.end(), mono.samples().begin());
        stretch().apply(mono, each[c]);
        const auto result = apart.plane(c);
        const auto expected = mono.samples();
        bool equal = true;
        for (std::size_t i = 0; i < result.size(); ++i) {
            equal = equal && (result[i] == expected[i] ||
                              (std::isnan(result[i]) && std::isnan(expected[i])));
        }
        CHECK(equal);
    }
    // A mono image takes red's.
    Image mono = row({0.1F, 0.5F, 0.9F});
    Image mono_expected = mono;
    stretch().apply(mono_expected, parameters(0.02, 0.05, 0.95));
    stretch().apply(mono, set);
    CHECK(starbench::test::identical(mono, mono_expected));

    // The points of every channel used are checked, and the message names the channel.
    set.set("green_black_point", 0.95);
    const starbench::ImageSize colour_size{17, 13, 3};
    const auto problem = stretch().check_for(set, colour_size);
    REQUIRE(problem.has_value());
    CHECK(*problem == "The black point of green (0.95) must be below the white point of green "
                      "(0.9).");
    set.set("channels_apart", false);
    CHECK_FALSE(stretch().check_for(set, colour_size).has_value());
}

TEST_CASE("midtone_stretch needs the black point below the white point", "[midtone_stretch]") {
    ParameterSet set = stretch().default_parameters();
    set.set("black_point", 0.5);
    set.set("white_point", 0.4);
    const auto problem = stretch().check(set);
    REQUIRE(problem.has_value());
    CHECK(*problem == "The black point (0.5) must be below the white point (0.4).");

    set.set("white_point", 0.5);
    CHECK(stretch().check(set).has_value());

    Image image = row({0.1F, 0.6F});
    const Image original = image;
    try {
        stretch().apply(image, set);
        FAIL("apply did not throw");
    } catch (const starbench::ParameterError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("must be below the white point"));
        CHECK(error.parameter().empty());
    }
    CHECK(starbench::test::identical(image, original));

    set.set("white_point", 0.50001);
    CHECK_FALSE(stretch().check(set).has_value());
    CHECK_NOTHROW(stretch().apply(image, set));
}

TEST_CASE("midtone_stretch stops when cancelled", "[midtone_stretch]") {
    // More than one block of the parallel loop, on one thread: the request made after the first
    // block is seen before the second.
    const Image original = starbench::test::varied_image(512, 512, 3);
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
    CHECK_THROWS_AS(stretch().apply(image, parameters(0.0, 0.1, 1.0), context),
                    starbench::ProcessCancelled);
    CHECK(reports == 1);
    CHECK(starbench::test::identical(image, original));
}

namespace {

/// The points of a single channel's own stretch (suffix "_red", "_green" or "_blue").
void set_own(ParameterSet& set, const std::string& suffix, double black, double midtone,
             double white) {
    set.set("black_point" + suffix, black);
    set.set("midtone" + suffix, midtone);
    set.set("white_point" + suffix, white);
}

/// The channel of the image as a mono image.
Image channel_of(const Image& image, std::size_t channel) {
    Image mono(image.width(), image.height(), 1);
    const auto plane = image.plane(channel);
    std::copy(plane.begin(), plane.end(), mono.samples().begin());
    return mono;
}

/// Whether the channel of the image holds the samples of the mono image (NaN for NaN).
bool same_plane(const Image& image, std::size_t channel, const Image& mono) {
    const auto plane = image.plane(channel);
    const auto expected = mono.samples();
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (!(plane[i] == expected[i] || (std::isnan(plane[i]) && std::isnan(expected[i])))) {
            return false;
        }
    }
    return true;
}

/// midtone_stretch of one sample, written out here as its description says it, in double
/// precision and rounded once to float: a reference for the results of sets from before the
/// single channels had stretches of their own.
float reference(float sample, double black, double midtone, double white) {
    const auto value = static_cast<double>(sample);
    double x = 0.0;
    if (value >= white) {
        x = 1.0;
    } else if (!(value <= black)) {
        // NaN fails both comparisons and stays.
        x = (value - black) * (1.0 / (white - black));
        x = x > 1.0 ? 1.0 : x;
    }
    return static_cast<float>(((midtone - 1.0) * x) / ((2.0 * midtone - 1.0) * x - midtone));
}

} // namespace

TEST_CASE("midtone_stretch declares a stretch of its own for each colour channel",
          "[midtone_stretch]") {
    const auto& declaration = stretch().declaration();
    CHECK(starbench::stretch_target_parameters("midtone_stretch") ==
          std::vector<std::string>{"black_point", "midtone", "white_point"});
    std::size_t index = 10;
    for (const std::string colour : {"red", "green", "blue"}) {
        for (const std::string name : {"black_point", "midtone", "white_point"}) {
            CAPTURE(colour, name);
            const auto& parameter = declaration.parameters.at(index++);
            const auto& all = *declaration.find_parameter(name);
            CHECK(parameter.identifier == name + "_" + colour);
            CHECK(parameter.label == all.label + " (" + colour + " channel)");
            CHECK(parameter.advanced == all.advanced);
            CHECK(parameter.default_value() == all.default_value());
            // Not used with the earlier way of giving each channel its points.
            REQUIRE(parameter.used_when.has_value());
            CHECK(parameter.used_when->parameter == "channels_apart");
            CHECK_FALSE(parameter.used_when->when_on);
            CHECK(parameter.used_when->hide);
        }
    }
}

TEST_CASE("midtone_stretch: a single channel's own stretch alone", "[midtone_stretch]") {
    const Image input = starbench::test::varied_image(29, 17, 3, 3);
    for (std::size_t channel = 0; channel < 3; ++channel) {
        CAPTURE(channel);
        const std::string suffix = std::vector<std::string>{"_red", "_green", "_blue"}[channel];
        ParameterSet set = stretch().default_parameters();
        set_own(set, suffix, 0.01, 0.1, 0.9);
        Image result = input;
        stretch().apply(result, set);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            // Its own channel through its points; the others through the defaults of all
            // channels, which clip them to 0..1.
            Image expected = channel_of(input, c);
            stretch().apply(expected, c == channel ? parameters(0.01, 0.1, 0.9)
                                                   : stretch().default_parameters());
            CHECK(same_plane(result, c, expected));
        }
        CHECK(starbench::stretch_target_applied(set, starbench::StretchTarget::all, 3));
        CHECK(starbench::stretch_target_applied(
            set, static_cast<starbench::StretchTarget>(channel + 1), 3));
        CHECK_FALSE(starbench::stretch_target_applied(
            set, static_cast<starbench::StretchTarget>(channel + 1), 1));
    }
}

TEST_CASE("midtone_stretch: the single channels first, then all channels, as two steps",
          "[midtone_stretch]") {
    const Image input = starbench::test::varied_image(41, 23, 3, 7);
    ParameterSet own = stretch().default_parameters();
    set_own(own, "_red", 0.002, 0.3, 0.97);
    set_own(own, "_blue", 0.0, 0.2, 1.0);
    ParameterSet both = own;
    both.set("black_point", 0.01);
    both.set("midtone", 0.05);
    both.set("white_point", 0.95);

    Image result = input;
    stretch().apply(result, both);
    Image two_steps = input;
    stretch().apply(two_steps, own);
    stretch().apply(two_steps, parameters(0.01, 0.05, 0.95));
    CHECK(starbench::test::identical(result, two_steps));
    // Green has no stretch of its own: what all channels give it alone.
    Image green = channel_of(input, 1);
    stretch().apply(green, parameters(0.01, 0.05, 0.95));
    CHECK(same_plane(result, 1, green));
}

TEST_CASE("midtone_stretch: a single channel's stretch at its defaults changes nothing",
          "[midtone_stretch]") {
    const Image input = starbench::test::varied_image(31, 19, 3, 2);
    const ParameterSet all = parameters(0.02, 0.1, 0.9);
    Image expected = input;
    stretch().apply(expected, all);
    // Given explicitly, the defaults of every single channel.
    ParameterSet set = all;
    for (const std::string suffix : {"_red", "_green", "_blue"}) {
        set_own(set, suffix, 0.0, 0.5, 1.0);
        CHECK_FALSE(starbench::stretch_target_applied(
            set,
            suffix == "_red"     ? starbench::StretchTarget::red
            : suffix == "_green" ? starbench::StretchTarget::green
                                 : starbench::StretchTarget::blue,
            3));
    }
    Image result = input;
    stretch().apply(result, set);
    CHECK(starbench::test::identical(result, expected));
    // One channel with a stretch of its own leaves the others as they were.
    set_own(set, "_green", 0.05, 0.4, 1.0);
    result = input;
    stretch().apply(result, set);
    CHECK(same_plane(result, 0, channel_of(expected, 0)));
    CHECK(same_plane(result, 2, channel_of(expected, 2)));
    CHECK_FALSE(same_plane(result, 1, channel_of(expected, 1)));
}

TEST_CASE("midtone_stretch: images of other than three channels and channels_apart",
          "[midtone_stretch]") {
    ParameterSet set = parameters(0.02, 0.1, 0.9);
    set_own(set, "_red", 0.1, 0.2, 0.8);
    set_own(set, "_green", 0.05, 0.3, 1.0);
    // A mono image and one of two channels have only the stretch of all channels.
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}}) {
        CAPTURE(channels);
        const Image input = starbench::test::varied_image(17, 13, channels, 4);
        Image result = input;
        stretch().apply(result, set);
        Image expected = input;
        stretch().apply(expected, parameters(0.02, 0.1, 0.9));
        CHECK(starbench::test::identical(result, expected));
    }
    // A fourth channel has only the stretch of all channels.
    const Image four = starbench::test::varied_image(17, 13, 4, 4);
    Image result = four;
    stretch().apply(result, set);
    Image fourth = channel_of(four, 3);
    stretch().apply(fourth, parameters(0.02, 0.1, 0.9));
    CHECK(same_plane(result, 3, fourth));
    Image red = channel_of(four, 0);
    stretch().apply(red, parameters(0.1, 0.2, 0.8));
    stretch().apply(red, parameters(0.02, 0.1, 0.9));
    CHECK(same_plane(result, 0, red));

    // With the earlier Each channel by itself, the single channels' stretches are not used.
    ParameterSet apart = parameters(0.02, 0.1, 0.9);
    apart.set("channels_apart", true);
    apart.set("green_midtone", 0.2);
    ParameterSet apart_and_own = apart;
    set_own(apart_and_own, "_red", 0.1, 0.2, 0.8);
    set_own(apart_and_own, "_blue", 0.9, 0.2, 0.8);
    CHECK_FALSE(stretch().check(apart_and_own).has_value());
    CHECK_FALSE(starbench::stretch_target_applied(apart_and_own, starbench::StretchTarget::red, 3));
    const Image input = starbench::test::varied_image(17, 13, 3, 5);
    Image with_own = input;
    stretch().apply(with_own, apart_and_own);
    Image without = input;
    stretch().apply(without, apart);
    CHECK(starbench::test::identical(with_own, without));
}

TEST_CASE("midtone_stretch: the points of a single channel are checked", "[midtone_stretch]") {
    ParameterSet set = stretch().default_parameters();
    set_own(set, "_blue", 0.5, 0.5, 0.4);
    const starbench::ImageSize colour_size{17, 13, 3};
    const auto problem = stretch().check_for(set, colour_size);
    REQUIRE(problem.has_value());
    CHECK(*problem ==
          "The black point of the blue channel (0.5) must be below its white point (0.4).");
    const std::array<double, 1> x{0.5};
    CHECK_THROWS_AS(starbench::midtone_stretch_values(set, x, starbench::StretchTarget::blue),
                    std::invalid_argument);
    // Not used with Each channel by itself, so not checked either.
    set.set("channels_apart", true);
    CHECK_FALSE(stretch().check_for(set, colour_size).has_value());
}

TEST_CASE("midtone_stretch: the points of single channels count only where they are used",
          "[midtone_stretch]") {
    const auto size = [](std::size_t channels) { return starbench::ImageSize{17, 13, channels}; };
    ParameterSet own = parameters(0.02, 0.1, 0.9);
    set_own(own, "_blue", 0.5, 0.5, 0.4);
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}}) {
        CAPTURE(channels);
        CHECK_FALSE(stretch().check_for(own, size(channels)).has_value());
        const Image input = starbench::test::varied_image(17, 13, channels, 4);
        Image result = input;
        REQUIRE_NOTHROW(stretch().apply(result, own));
        Image expected = input;
        stretch().apply(expected, parameters(0.02, 0.1, 0.9));
        CHECK(starbench::test::identical(result, expected));
    }
    for (const std::size_t channels : {std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        CHECK(stretch().check_for(own, size(channels)) ==
              "The black point of the blue channel (0.5) must be below its white point (0.4).");
        const Image input = starbench::test::varied_image(17, 13, channels, 4);
        Image result = input;
        CHECK_THROWS_AS(stretch().apply(result, own), starbench::ProcessError);
        CHECK(starbench::test::identical(result, input));
    }
    // With Each channel by itself, a second channel takes the points of green.
    ParameterSet apart = parameters(0.02, 0.1, 0.9);
    apart.set("channels_apart", true);
    apart.set("green_black_point", 0.5);
    apart.set("green_white_point", 0.4);
    CHECK_FALSE(stretch().check_for(apart, size(1)).has_value());
    for (const std::size_t channels : {std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        CHECK(stretch().check_for(apart, size(channels)) ==
              "The black point of green (0.5) must be below the white point of green (0.4).");
    }
    // The stretch of all channels is used on every image.
    CHECK(stretch().check_for(parameters(0.5, 0.1, 0.4), size(1)).has_value());

    // An adjustment layer is refused on a colour image when it is added or changed, not only
    // when it is rendered.
    starbench::Document grey(starbench::test::varied_image(17, 13, 1, 4));
    CHECK_NOTHROW(grey.add_adjustment_layer(stretch(), own, "stretch", 1));
    starbench::Document colour(starbench::test::varied_image(17, 13, 3, 4));
    CHECK_THROWS_AS(colour.add_adjustment_layer(stretch(), own, "stretch", 1),
                    starbench::ParameterError);
    const auto layer =
        colour.add_adjustment_layer(stretch(), parameters(0.02, 0.1, 0.9), "stretch", 1);
    CHECK_THROWS_AS(colour.set_adjustment_parameters(layer, own), starbench::ParameterError);
}

TEST_CASE("midtone_stretch: sets without the single channels' stretches give what they gave",
          "[midtone_stretch]") {
    // The results of sets as process icons, steps of a history and calls from before the
    // single channels had stretches of their own store them: against the function written out.
    const Image input = starbench::test::varied_image(37, 21, 3, 9);
    struct Points {
        double black;
        double midtone;
        double white;
    };
    for (const Points points : {Points{0.0, 0.5, 1.0}, Points{0.01, 0.002, 0.98},
                                Points{0.1, 0.7, 0.6}, Points{0.0003, 0.25, 1.0}}) {
        CAPTURE(points.black, points.midtone, points.white);
        Image result = input;
        stretch().apply(result, parameters(points.black, points.midtone, points.white));
        bool equal = true;
        for (std::size_t i = 0; i < input.sample_count(); ++i) {
            const float expected =
                reference(input.samples()[i], points.black, points.midtone, points.white);
            const float got = result.samples()[i];
            equal = equal && (got == expected || (std::isnan(got) && std::isnan(expected)));
        }
        CHECK(equal);
    }
    // The earlier Each channel by itself: red's, green's and blue's points.
    ParameterSet apart = parameters(0.01, 0.1, 0.9);
    apart.set("channels_apart", true);
    apart.set("green_black_point", 0.02);
    apart.set("green_midtone", 0.3);
    apart.set("blue_white_point", 0.8);
    Image result = input;
    stretch().apply(result, apart);
    const std::array<Points, 3> each{Points{0.01, 0.1, 0.9}, Points{0.02, 0.3, 1.0},
                                     Points{0.0, 0.5, 0.8}};
    bool equal = true;
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = input.plane(c);
        const auto got = result.plane(c);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const float expected =
                reference(plane[i], each[c].black, each[c].midtone, each[c].white);
            equal = equal && (got[i] == expected || (std::isnan(got[i]) && std::isnan(expected)));
        }
    }
    CHECK(equal);
}

TEST_CASE("midtone_stretch_values gives the curve of each target", "[midtone_stretch]") {
    ParameterSet set = parameters(0.01, 0.2, 0.9);
    set_own(set, "_green", 0.05, 0.4, 0.95);
    const std::vector<double> xs{0.0, 0.03, 0.2, 0.5, 0.97, 1.0};
    const auto green = starbench::midtone_stretch_values(set, xs, starbench::StretchTarget::green);
    const auto all = starbench::midtone_stretch_values(set, xs);
    const auto red = starbench::midtone_stretch_values(set, xs, starbench::StretchTarget::red);
    REQUIRE(green.size() == xs.size());
    for (std::size_t i = 0; i < xs.size(); ++i) {
        const auto x = static_cast<float>(xs[i]);
        CHECK(green[i] == static_cast<double>(reference(x, 0.05, 0.4, 0.95)));
        CHECK(all[i] == static_cast<double>(reference(x, 0.01, 0.2, 0.9)));
        CHECK(red[i] == static_cast<double>(reference(x, 0.0, 0.5, 1.0)));
    }
    CHECK_FALSE(starbench::stretch_all_channels_first(set));
}
