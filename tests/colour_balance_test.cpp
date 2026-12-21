// SPDX-License-Identifier: GPL-3.0-or-later

// colour_balance. Expected values are the products of the samples and the factors, worked out
// by hand or in double precision in the test; with Keep brightness the factors are divided by
// their mean first.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <thread>
#include <variant>
#include <vector>

using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& balance() {
    const Process* process = starbench::find_process("colour_balance");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet factors(double red, double green, double blue, bool keep_brightness = false) {
    ParameterSet set = balance().default_parameters();
    set.set("red", red);
    set.set("green", green);
    set.set("blue", blue);
    set.set("keep_brightness", keep_brightness);
    return set;
}

/// The channels of a one-pixel image after the process.
std::vector<float> balanced(const std::vector<float>& values, const ParameterSet& set) {
    Image image(1, 1, values.size());
    for (std::size_t c = 0; c < values.size(); ++c) {
        image.at(0, 0, c) = values[c];
    }
    balance().apply(image, set);
    std::vector<float> result;
    for (std::size_t c = 0; c < values.size(); ++c) {
        result.push_back(image.at(0, 0, c));
    }
    return result;
}

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

} // namespace

TEST_CASE("colour_balance declares three factors and Keep brightness", "[colour_balance]") {
    const auto& declaration = balance().declaration();
    CHECK(declaration.label == "Colour Balance");
    CHECK(declaration.keeps_size);
    REQUIRE(declaration.parameters.size() == 4);
    const char* names[] = {"red", "green", "blue"};
    for (std::size_t i = 0; i < 3; ++i) {
        CAPTURE(i);
        CHECK(declaration.parameters[i].identifier == names[i]);
        CHECK_FALSE(declaration.parameters[i].advanced);
        const auto& kind = std::get<starbench::RealParameter>(declaration.parameters[i].kind);
        CHECK(kind.default_value == 1.0);
        CHECK(kind.minimum == 0.01);
        CHECK(kind.maximum == 100.0);
        CHECK(kind.scale == starbench::ControlScale::logarithmic);
    }
    CHECK(declaration.parameters[3].identifier == "keep_brightness");
    CHECK_FALSE(balance().default_parameters().boolean("keep_brightness"));
    ParameterSet set = balance().default_parameters();
    CHECK_THROWS_AS(set.set("red", 0.0), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("blue", 100.5), starbench::ParameterError);
    CHECK_FALSE(balance().check(factors(0.01, 100.0, 0.01, true)).has_value());
}

TEST_CASE("colour_balance multiplies each channel by its factor", "[colour_balance]") {
    // Powers of two: exact.
    CHECK(balanced({0.5F, 0.25F, 0.125F}, factors(2.0, 0.5, 4.0)) ==
          std::vector<float>{1.0F, 0.125F, 0.5F});
    // Not clipped: above 1 and below 0 stay.
    CHECK(balanced({0.75F, -0.25F, 3.0F}, factors(2.0, 2.0, 0.5)) ==
          std::vector<float>{1.5F, -0.5F, 1.5F});
    // Factors that are not powers of two: the product in double, rounded once.
    const auto rgb = balanced({0.3F, 0.6F, 0.9F}, factors(1.1, 0.87, 1.234));
    CHECK(rgb[0] == static_cast<float>(static_cast<double>(0.3F) * 1.1));
    CHECK(rgb[1] == static_cast<float>(static_cast<double>(0.6F) * 0.87));
    CHECK(rgb[2] == static_cast<float>(static_cast<double>(0.9F) * 1.234));

    // The defaults leave every sample bit for bit, special values included.
    Image image = starbench::test::varied_image(37, 23, 3, 2);
    starbench::test::add_special_values(image, 2);
    const Image original = image;
    balance().apply(image, balance().default_parameters());
    CHECK(starbench::test::identical(image, original));
}

TEST_CASE("colour_balance keeps the brightness of grey pixels when asked", "[colour_balance]") {
    // Factors 1, 2, 3 have the mean 2: the factors used are 1/2, 1, 3/2.
    CHECK(balanced({0.5F, 0.5F, 0.5F}, factors(1.0, 2.0, 3.0, true)) ==
          std::vector<float>{0.25F, 0.5F, 0.75F});
    // The same ratios at any scale give the same result.
    CHECK(balanced({0.5F, 0.5F, 0.5F}, factors(0.04, 0.08, 0.12, true)) ==
          std::vector<float>{0.25F, 0.5F, 0.75F});
    // Any factors: the mean of a grey pixel stays, up to rounding.
    for (const auto& [red, green, blue] : std::vector<std::array<double, 3>>{
             {0.9, 1.0, 1.3}, {0.01, 100.0, 1.0}, {100.0, 100.0, 0.01}, {1.7, 0.6, 0.6}}) {
        CAPTURE(red, green, blue);
        for (const float grey : {0.001F, 0.2F, 0.9F}) {
            const auto out = balanced({grey, grey, grey}, factors(red, green, blue, true));
            const double mean = (static_cast<double>(out[0]) + out[1] + out[2]) / 3.0;
            CHECK_THAT(mean, WithinRel(static_cast<double>(grey), 1e-6));
            // The ratios between the channels are those of the factors.
            CHECK_THAT(static_cast<double>(out[0]) / out[1], WithinRel(red / green, 1e-6));
            CHECK_THAT(static_cast<double>(out[2]) / out[1], WithinRel(blue / green, 1e-6));
        }
    }
    // Equal factors with Keep brightness change nothing.
    Image image = starbench::test::varied_image(31, 17, 3, 3);
    const Image original = image;
    balance().apply(image, factors(42.0, 42.0, 42.0, true));
    CHECK(starbench::test::identical(image, original));
}

TEST_CASE("colour_balance handles mono and other numbers of channels", "[colour_balance]") {
    // Mono: left as it is.
    Image mono = starbench::test::varied_image(29, 19, 1, 4);
    starbench::test::add_special_values(mono, 4);
    const Image mono_before = mono;
    balance().apply(mono, factors(3.0, 0.5, 7.0, true));
    CHECK(starbench::test::identical(mono, mono_before));

    // Two channels: Red and Green; Keep brightness takes the mean of those two.
    CHECK(balanced({0.5F, 0.5F}, factors(2.0, 4.0, 100.0)) == std::vector<float>{1.0F, 2.0F});
    CHECK(balanced({0.5F, 0.5F}, factors(1.0, 3.0, 100.0, true)) ==
          std::vector<float>{0.25F, 0.75F});
    // Four channels: the fourth stays.
    CHECK(balanced({0.5F, 0.5F, 0.5F, 0.3F}, factors(2.0, 0.5, 0.25)) ==
          std::vector<float>{1.0F, 0.25F, 0.125F, 0.3F});
    CHECK(balanced({0.5F, 0.5F, 0.5F, 0.3F}, factors(1.0, 2.0, 3.0, true)) ==
          std::vector<float>{0.25F, 0.5F, 0.75F, 0.3F});
}

TEST_CASE("colour_balance keeps NaN, infinities and zeros", "[colour_balance]") {
    const auto out = balanced({not_a_number, infinite, -infinite}, factors(0.01, 100.0, 0.5));
    CHECK(std::isnan(out[0]));
    CHECK(out[1] == infinite);
    CHECK(out[2] == -infinite);
    const auto zeros = balanced({0.0F, -0.0F, 0.0F}, factors(3.0, 3.0, 100.0));
    CHECK(same_bits(zeros[0], 0.0F));
    CHECK(same_bits(zeros[1], -0.0F));
    CHECK(same_bits(zeros[2], 0.0F));
    // Extreme values: the smallest subnormal times 0.01 rounds to 0, the largest float times
    // 100 is too large for a float and becomes infinite.
    const float tiny = std::numeric_limits<float>::denorm_min();
    const float huge = std::numeric_limits<float>::max();
    const auto extreme = balanced({tiny, huge, -huge}, factors(0.01, 100.0, 100.0));
    CHECK(extreme[0] == 0.0F);
    CHECK(extreme[1] == infinite);
    CHECK(extreme[2] == -infinite);
    // Just above the largest float but closer to it than to 2^128: rounds to the largest float.
    const auto near = balanced({huge, 0.0F, 0.0F}, factors(1.0 + 1e-9, 1.0, 1.0));
    CHECK(near[0] == huge);
}

TEST_CASE("colour_balance does not depend on the number of threads", "[colour_balance]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const std::size_t channels : {std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        Image original = starbench::test::varied_image(613, 409, channels, 8);
        starbench::test::add_special_values(original, 8);
        const ParameterSet set = factors(1.3, 0.77, 2.5, true);
        Image single = original;
        ExecutionContext one_thread;
        one_thread.thread_limit = 1;
        balance().apply(single, set, one_thread);
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = original;
            ExecutionContext context;
            context.thread_limit = threads;
            balance().apply(multi, set, context);
            CHECK(starbench::test::identical(single, multi));
        }
    }
}

TEST_CASE("colour_balance stops when cancelled and leaves the image as it was",
          "[colour_balance]") {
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
    CHECK_THROWS_AS(balance().apply(image, factors(2.0, 1.0, 0.5), context),
                    starbench::ProcessCancelled);
    CHECK(reports == 1);
    CHECK(starbench::test::identical(image, original));
}
