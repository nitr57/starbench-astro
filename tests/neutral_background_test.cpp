// SPDX-License-Identifier: GPL-3.0-or-later

// neutral_background. Test images have a known background level per channel, flat or with
// Gaussian noise, plus "stars" (bright pixels) and other things the measurement must ignore.
// Expected results follow from the known levels: Shift adds target - level to a channel, Scale
// multiplies it by target / level, with the target the mean of the levels (Average) or the
// smallest (Darkest). Noisy results are checked against the median of the background pixels,
// computed in the test with std::nth_element from the known star positions.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& neutral() {
    const Process* process = starbench::find_process("neutral_background");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet settings(const char* correction, const char* target, double tolerance = 3.0,
                      double ceiling = 1.0) {
    ParameterSet set = neutral().default_parameters();
    set.set("correction", std::string(correction));
    set.set("target", std::string(target));
    set.set("tolerance", tolerance);
    set.set("ceiling", ceiling);
    return set;
}

/// Whether pixel i is a star in the test images: about one pixel in 23.
bool is_star(std::size_t i) { return i % 23 == 7; }

/// A sky image: channel c has the background levels[c], with Gaussian noise of the given width,
/// and stars of brightness 0.9 at the pixels is_star picks.
Image sky(std::size_t width, std::size_t height, const std::vector<double>& levels, double noise,
          unsigned seed = 1) {
    Image image(width, height, levels.size());
    std::mt19937 generator(seed);
    std::normal_distribution<double> distribution(0.0, 1.0);
    for (std::size_t c = 0; c < levels.size(); ++c) {
        const auto plane = image.plane(c);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const double value = levels[c] + noise * distribution(generator);
            plane[i] = is_star(i) ? 0.9F : static_cast<float>(value);
        }
    }
    return image;
}

/// The median of the background pixels (not stars, finite) of a channel.
double background_median(const Image& image, std::size_t channel) {
    std::vector<double> values;
    const auto plane = image.plane(channel);
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (!is_star(i) && std::isfinite(plane[i])) {
            values.push_back(plane[i]);
        }
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// The message of the ProcessError the process throws, and checks that the image stays.
std::string refusal(const Image& original, const ParameterSet& set) {
    Image image = original;
    std::string message;
    try {
        neutral().apply(image, set);
    } catch (const starbench::ProcessError& error) {
        message = error.what();
    }
    CHECK(starbench::test::identical(image, original));
    return message;
}

} // namespace

TEST_CASE("neutral_background declares correction, target, tolerance and ceiling",
          "[neutral_background]") {
    const auto& declaration = neutral().declaration();
    CHECK(declaration.label == "Neutral Background");
    CHECK(declaration.keeps_size);
    REQUIRE(declaration.parameters.size() == 9);
    CHECK(declaration.parameters[0].identifier == "correction");
    CHECK(declaration.parameters[1].identifier == "target");
    CHECK(declaration.parameters[2].identifier == "tolerance");
    CHECK(declaration.parameters[3].identifier == "ceiling");
    CHECK_FALSE(declaration.parameters[0].advanced);
    CHECK_FALSE(declaration.parameters[1].advanced);
    CHECK(declaration.parameters[2].advanced);
    CHECK(declaration.parameters[3].advanced);
    const ParameterSet defaults = neutral().default_parameters();
    CHECK(defaults.choice("correction") == "shift");
    CHECK(defaults.choice("target") == "average");
    CHECK(defaults.real("tolerance") == 3.0);
    CHECK(defaults.real("ceiling") == 1.0);
    CHECK(defaults.choice("background_area") == "whole");
    ParameterSet set = neutral().default_parameters();
    CHECK_THROWS_AS(set.set("tolerance", 0.5), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("ceiling", 0.0), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("correction", std::string("rotate")), starbench::ParameterError);
    CHECK_FALSE(neutral().check(settings("scale", "darkest", 10.0, 0.00001)).has_value());
}

TEST_CASE("neutral_background refuses an empty sky rectangle", "[neutral_background]") {
    Image image = sky(16, 16, {0.1, 0.2, 0.3}, 0.0);
    auto parameters = neutral().default_parameters();
    parameters.set_from_text("background_area", "rectangle");
    parameters.set_from_text("area_left", "15");
    parameters.set_from_text("area_top", "15");
    image.at(15, 15, 0) = std::numeric_limits<float>::quiet_NaN();
    CHECK_THAT(refusal(image, parameters), ContainsSubstring("rectangle"));
}

TEST_CASE("neutral_background brings flat backgrounds together exactly", "[neutral_background]") {
    // Flat backgrounds with stars: the clipped median is the background itself.
    const std::vector<double> levels{0.1F, 0.2F, 0.3F};
    const Image original = sky(64, 48, levels, 0.0);
    const double average = (levels[0] + levels[1] + levels[2]) / 3.0;
    const double darkest = levels[0];

    const auto check = [&](const ParameterSet& set, bool scale, double target) {
        Image image = original;
        neutral().apply(image, set);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            const auto in = original.plane(c);
            const auto out = image.plane(c);
            bool all = true;
            for (std::size_t i = 0; i < in.size(); ++i) {
                const double sample = in[i];
                const double expected =
                    scale ? sample * (target / levels[c]) : sample + (target - levels[c]);
                all = all && out[i] == static_cast<float>(expected);
            }
            CHECK(all);
            CHECK(background_median(image, c) == static_cast<float>(target));
        }
    };
    check(settings("shift", "average"), false, average);
    check(settings("shift", "darkest"), false, darkest);
    check(settings("scale", "average"), true, average);
    check(settings("scale", "darkest"), true, darkest);

    // Shift keeps the colour of the stars' excess over the sky; Scale keeps their colour ratio.
    Image shifted = original;
    neutral().apply(shifted, settings("shift", "darkest"));
    CHECK_THAT(shifted.plane(2)[7] - shifted.plane(2)[0], WithinAbs(0.9 - 0.3, 1e-6));
}

TEST_CASE("neutral_background measures noisy backgrounds past stars", "[neutral_background]") {
    const std::vector<double> levels{0.05, 0.08, 0.03};
    const double noise = 0.004;
    const Image original = sky(300, 200, levels, noise, 5);
    for (const double tolerance : {1.0, 2.0, 3.0, 5.0, 10.0}) {
        for (const char* correction : {"shift", "scale"}) {
            CAPTURE(tolerance, correction);
            Image image = original;
            neutral().apply(image, settings(correction, "average", tolerance));
            // The medians of the background pixels now agree, at the average of the levels.
            // The clipped median of 57000 samples is within a few times 1.25 noise / sqrt(n)
            // = 2e-5 of the true one; the stars, 4 percent of the pixels and 200 noise widths
            // above the sky, drop out.
            for (std::size_t c = 0; c < 3; ++c) {
                CAPTURE(c);
                CHECK_THAT(background_median(image, c), WithinAbs(0.16 / 3.0, 1.5e-4));
            }
        }
    }
}

TEST_CASE("neutral_background ignores what is above the ceiling", "[neutral_background]") {
    // A nebula of brightness 0.5 fills 60 percent of the frame; the sky is the rest.
    Image image(100, 50, 3);
    const std::array<float, 3> levels{0.02F, 0.04F, 0.06F};
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = image.plane(c);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            plane[i] = i % 5 < 3 ? 0.5F + 0.01F * static_cast<float>(c) : levels[c];
        }
    }
    const Image original = image;
    neutral().apply(image, settings("shift", "darkest", 3.0, 0.1));
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(image.plane(c)[3] == 0.02F);
    }
    // With the default ceiling the nebula is taken for the background.
    Image fooled = original;
    neutral().apply(fooled, settings("shift", "darkest"));
    CHECK(fooled.plane(2)[0] == 0.5F);
    CHECK(fooled.plane(2)[3] != 0.02F);

    // A ceiling below every pixel leaves nothing to measure.
    CHECK_THAT(refusal(original, settings("shift", "average", 3.0, 0.01)),
               ContainsSubstring("no pixel of the red channel is at or below the ceiling (0.01)"));
}

TEST_CASE("neutral_background refuses to scale a background at or below 0",
          "[neutral_background]") {
    const Image original = sky(40, 30, {0.1, -0.01, 0.1}, 0.0);
    CHECK_THAT(refusal(original, settings("scale", "average")),
               ContainsSubstring("the background of the green channel is -0.01"));
    const Image zero = sky(40, 30, {0.1, 0.1, 0.0}, 0.0);
    CHECK_THAT(refusal(zero, settings("scale", "darkest")),
               ContainsSubstring("the background of the blue channel is 0,"));
    // Shift works with any level.
    Image image = original;
    neutral().apply(image, settings("shift", "darkest"));
    CHECK(image.plane(0)[0] == -0.01F);
}

TEST_CASE("neutral_background leaves mono images and unmeasurable channels as they are",
          "[neutral_background]") {
    Image mono = starbench::test::varied_image(31, 21, 1, 3);
    starbench::test::add_special_values(mono, 3);
    const Image mono_before = mono;
    neutral().apply(mono, settings("scale", "darkest"));
    CHECK(starbench::test::identical(mono, mono_before));

    // A channel without any finite value stays and does not count for the target.
    Image image = sky(40, 30, {0.1, 0.0, 0.3}, 0.0);
    for (float& sample : image.plane(1)) {
        sample = std::numeric_limits<float>::quiet_NaN();
    }
    image.plane(1)[5] = std::numeric_limits<float>::infinity();
    const Image before = image;
    neutral().apply(image, settings("shift", "average"));
    CHECK(image.plane(0)[0] == 0.2F);
    CHECK(image.plane(2)[0] == 0.2F);
    bool green_kept = true;
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        green_kept = green_kept && std::bit_cast<std::uint32_t>(image.plane(1)[i]) ==
                                       std::bit_cast<std::uint32_t>(before.plane(1)[i]);
    }
    CHECK(green_kept);

    // No channel can be measured: nothing changes.
    Image empty(5, 4, 3);
    for (float& sample : empty.samples()) {
        sample = -std::numeric_limits<float>::infinity();
    }
    const Image empty_before = empty;
    neutral().apply(empty, settings("scale", "average"));
    CHECK(starbench::test::identical(empty, empty_before));
}

TEST_CASE("neutral_background handles NaN, infinities, single pixels and constant images",
          "[neutral_background]") {
    // NaN and infinities are not measured and stay as they are.
    Image image = sky(50, 40, {0.1, 0.2, 0.3}, 0.0);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < image.plane_size(); i += 11) {
            image.plane(c)[i] = i % 2 == 0 ? nan : (i % 3 == 0 ? inf : -inf);
        }
    }
    const Image before = image;
    neutral().apply(image, settings("shift", "average"));
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            const float in = before.plane(c)[i];
            const float out = image.plane(c)[i];
            if (std::isnan(in)) {
                CHECK(std::isnan(out));
            } else if (std::isinf(in)) {
                CHECK(out == in);
            }
        }
        CHECK(image.plane(c)[1] == 0.2F);
    }

    // One pixel: its channels are the levels, so it becomes grey.
    Image pixel(1, 1, 3);
    pixel.at(0, 0, 0) = 0.25F;
    pixel.at(0, 0, 1) = 0.5F;
    pixel.at(0, 0, 2) = 0.75F;
    neutral().apply(pixel, settings("shift", "average"));
    CHECK(pixel.at(0, 0, 0) == 0.5F);
    CHECK(pixel.at(0, 0, 1) == 0.5F);
    CHECK(pixel.at(0, 0, 2) == 0.5F);

    // A constant, already neutral image stays bit for bit; one with three constant channels
    // becomes grey.
    Image grey(16, 9, 3);
    for (float& sample : grey.samples()) {
        sample = 0.125F;
    }
    grey.plane(1)[3] = -0.0F;
    const Image grey_before = grey;
    neutral().apply(grey, settings("scale", "average"));
    CHECK(starbench::test::identical(grey, grey_before));
}

TEST_CASE("neutral_background does not depend on the number of threads", "[neutral_background]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const std::size_t channels : {std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        Image original = starbench::test::varied_image(613, 409, channels, 9);
        starbench::test::add_special_values(original, 9);
        for (const char* correction : {"shift", "scale"}) {
            CAPTURE(correction);
            const ParameterSet set = settings(correction, "average", 2.0, 0.9);
            Image single = original;
            ExecutionContext one_thread;
            one_thread.thread_limit = 1;
            neutral().apply(single, set, one_thread);
            for (const unsigned threads : {2U, 5U, cores, 0U}) {
                CAPTURE(threads);
                Image multi = original;
                ExecutionContext context;
                context.thread_limit = threads;
                neutral().apply(multi, set, context);
                CHECK(starbench::test::identical(single, multi));
            }
        }
    }
}

TEST_CASE("neutral_background stops when cancelled and leaves the image as it was",
          "[neutral_background]") {
    const Image original = sky(512, 512, {0.1, 0.2, 0.3}, 0.01);
    std::size_t total = 0;
    {
        ExecutionContext context;
        context.thread_limit = 1;
        context.progress = [&](double) { ++total; };
        Image image = original;
        neutral().apply(image, settings("shift", "average"), context);
    }
    REQUIRE(total > 3);
    // Cancelled at the first report (while measuring) and at the second to last (while
    // correcting).
    for (const std::size_t at : {std::size_t{1}, total - 1}) {
        CAPTURE(at);
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.thread_limit = 1;
        context.cancel = &cancel;
        std::size_t reports = 0;
        context.progress = [&](double) {
            if (++reports == at) {
                cancel = true;
            }
        };
        Image image = original;
        CHECK_THROWS_AS(neutral().apply(image, settings("shift", "average"), context),
                        starbench::ProcessCancelled);
        CHECK(reports == at);
        CHECK(starbench::test::identical(image, original));
    }
}
