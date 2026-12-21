// SPDX-License-Identifier: GPL-3.0-or-later

// saturation. The expectations follow from the definition at the top of
// engine/src/processes/saturation.cpp: every changed pixel becomes Y + k (c - Y) with the BT.709
// luminance Y, so its luminance stays, its chroma vector (a, b) is multiplied by k and its hue
// stays; k = 1 + (amount - 1) w with the hue and brightness weights w. The tests measure k from
// the chroma before and after, in double precision.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

using Pixel = std::array<float, 3>;

const Process& saturation() {
    const Process* process = starbench::find_process("saturation");
    REQUIRE(process != nullptr);
    return *process;
}

/// The given amount, every hue, no protection of shadows or highlights, values not kept in range.
ParameterSet everywhere(double amount) {
    ParameterSet set = saturation().default_parameters();
    set.set("amount", amount);
    set.set("shadow_limit", 0.0);
    set.set("shadow_fade", 0.0);
    set.set("protect_highlights", false);
    set.set("keep_in_range", false);
    return set;
}

/// The pixels after the process, as one row of an image.
std::vector<Pixel> saturated(const std::vector<Pixel>& pixels, const ParameterSet& set) {
    Image image(pixels.size(), 1, 3);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            image.at(i, 0, c) = pixels[i][c];
        }
    }
    saturation().apply(image, set);
    std::vector<Pixel> result(pixels.size());
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            result[i][c] = image.at(i, 0, c);
        }
    }
    return result;
}

Pixel saturated(const Pixel& pixel, const ParameterSet& set) {
    return saturated(std::vector<Pixel>{pixel}, set).front();
}

bool same_bits(const Pixel& a, const Pixel& b) {
    for (std::size_t c = 0; c < 3; ++c) {
        if (std::bit_cast<std::uint32_t>(a[c]) != std::bit_cast<std::uint32_t>(b[c])) {
            return false;
        }
    }
    return true;
}

double luminance(const Pixel& p) {
    return 0.2126 * static_cast<double>(p[0]) + 0.7152 * static_cast<double>(p[1]) +
           0.0722 * static_cast<double>(p[2]);
}

/// The chroma vector (a, b) of the definition.
std::array<double, 2> chroma_vector(const Pixel& p) {
    const auto r = static_cast<double>(p[0]);
    const auto g = static_cast<double>(p[1]);
    const auto b = static_cast<double>(p[2]);
    return {r - 0.5 * (g + b), std::sqrt(3.0) / 2.0 * (g - b)};
}

double chroma(const Pixel& p) {
    const auto v = chroma_vector(p);
    return std::hypot(v[0], v[1]);
}

/// A pixel of the given grey level, hue (degrees) and chroma.
Pixel coloured(double grey, double hue_degrees, double chroma_length) {
    const double angle = hue_degrees * std::numbers::pi / 180.0;
    const double a = chroma_length * std::cos(angle);
    const double b = chroma_length * std::sin(angle);
    return {static_cast<float>(grey + 2.0 * a / 3.0),
            static_cast<float>(grey - a / 3.0 + b / std::sqrt(3.0)),
            static_cast<float>(grey - a / 3.0 - b / std::sqrt(3.0))};
}

/// The factor k by which the chroma of a pixel changed.
double factor(const Pixel& before, const Pixel& after) { return chroma(after) / chroma(before); }

/// Pixels with random channels from the given range, from the portable bits of mt19937.
std::vector<Pixel> random_pixels(std::size_t count, float low, float high, unsigned seed) {
    std::mt19937 generator(seed);
    std::vector<Pixel> pixels(count);
    for (Pixel& pixel : pixels) {
        for (float& channel : pixel) {
            const double unit = static_cast<double>(generator()) / 4294967296.0;
            channel = static_cast<float>(static_cast<double>(low) +
                                         unit * static_cast<double>(high - low));
        }
    }
    return pixels;
}

/// The largest absolute channel of a pixel.
double largest(const Pixel& p) {
    return std::max({std::abs(static_cast<double>(p[0])), std::abs(static_cast<double>(p[1])),
                     std::abs(static_cast<double>(p[2]))});
}

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

} // namespace

TEST_CASE("saturation declares its parameters and checks the brightness limits", "[saturation]") {
    const auto& declaration = saturation().declaration();
    CHECK(declaration.label == "Saturation");
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    REQUIRE(declaration.gpu.has_value());
    CHECK(declaration.gpu->tolerance == 0.0);
    std::vector<std::string> identifiers;
    for (const auto& parameter : declaration.parameters) {
        identifiers.push_back(parameter.identifier);
    }
    CHECK(identifiers == std::vector<std::string>{"amount", "hue_centre", "hue_width",
                                                  "hue_falloff", "shadow_limit", "shadow_fade",
                                                  "protect_highlights", "highlight_limit",
                                                  "highlight_fade", "keep_in_range"});
    const ParameterSet defaults = saturation().default_parameters();
    CHECK(defaults.real("amount") == 1.5);
    CHECK(defaults.real("hue_width") == 360.0);
    CHECK(defaults.real("shadow_limit") == 0.25);
    CHECK(defaults.boolean("protect_highlights"));
    CHECK(defaults.boolean("keep_in_range"));
    const auto& amount = std::get<starbench::RealParameter>(declaration.parameters[0].kind);
    CHECK(amount.minimum == 0.0);
    CHECK(amount.maximum == 4.0);

    ParameterSet set = defaults;
    CHECK_THROWS_AS(set.set("amount", 4.5), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("hue_centre", -1.0), starbench::ParameterError);
    set.set("shadow_limit", 0.6);
    set.set("highlight_limit", 0.6);
    const auto problem = saturation().check(set);
    REQUIRE(problem.has_value());
    CHECK(*problem == "The shadow limit (0.6) must be below the highlight limit (0.6), otherwise "
                      "no pixel changes. Lower the shadow limit, raise the highlight limit or "
                      "switch Protect highlights off.");
    set.set("protect_highlights", false);
    CHECK_FALSE(saturation().check(set).has_value());
}

TEST_CASE("saturation with amount 1 changes nothing, bit for bit", "[saturation]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        Image image = starbench::test::varied_image(37, 23, channels, 2);
        starbench::test::add_special_values(image, 2);
        const Image original = image;
        for (const bool selective : {false, true}) {
            ParameterSet set = everywhere(1.0);
            if (selective) {
                set = saturation().default_parameters();
                set.set("amount", 1.0);
                set.set("hue_width", 90.0);
                set.set("hue_centre", 200.0);
            }
            saturation().apply(image, set);
            CHECK(starbench::test::identical(image, original));
        }
    }
}

TEST_CASE("saturation with amount 0 gives the grey of the pixel's luminance", "[saturation]") {
    // Pixels darker than black (luminance at or below 0, the lowest shadow limit) stay as they
    // are.
    std::vector<Pixel> pixels = random_pixels(500, -0.5F, 1.5F, 3);
    pixels.push_back({0.3F, 0.3F, 0.3F});
    pixels.push_back({1.0F, 0.0F, 0.0F});
    pixels.push_back({0.0F, 0.0F, 1.0F});
    pixels.push_back({1e30F, -2e29F, 5e29F});
    const auto out = saturated(pixels, everywhere(0.0));
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        CAPTURE(i, pixels[i][0], pixels[i][1], pixels[i][2]);
        const double y = luminance(pixels[i]);
        const auto grey = static_cast<float>(y);
        CHECK((y > 0.0 ? out[i] == Pixel{grey, grey, grey} : same_bits(out[i], pixels[i])));
    }
}

TEST_CASE("saturation keeps luminance and hue and scales the chroma by the amount",
          "[saturation]") {
    const std::vector<Pixel> pixels = random_pixels(2000, -0.2F, 1.2F, 4);
    for (const double amount : {0.25, 0.8, 1.5, 2.0, 4.0}) {
        CAPTURE(amount);
        const auto out = saturated(pixels, everywhere(amount));
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            CAPTURE(i, pixels[i][0], pixels[i][1], pixels[i][2]);
            if (luminance(pixels[i]) <= 0.0) {
                CHECK(same_bits(out[i], pixels[i]));
                continue;
            }
            // The stated bound: the rounding of the three results to float.
            CHECK(std::abs(luminance(out[i]) - luminance(pixels[i])) <=
                  0x1p-24 * largest(out[i]) + 1e-15);
            if (chroma(pixels[i]) > 1e-3) {
                CHECK_THAT(factor(pixels[i], out[i]), WithinRel(amount, 1e-5));
                const auto before = chroma_vector(pixels[i]);
                const auto after = chroma_vector(out[i]);
                // The same direction in the chroma plane: the hue stays.
                CHECK(before[0] * after[0] + before[1] * after[1] > 0.0);
                CHECK(std::abs(before[0] * after[1] - before[1] * after[0]) <=
                      1e-5 * chroma(pixels[i]) * chroma(out[i]));
            }
        }
    }
}

TEST_CASE("saturation keeps values within 0 to 1 when asked, with luminance and hue",
          "[saturation]") {
    const std::vector<Pixel> pixels = random_pixels(2000, 0.0F, 1.0F, 5);
    ParameterSet set = everywhere(4.0);
    const auto loose = saturated(pixels, set);
    set.set("keep_in_range", true);
    const auto kept = saturated(pixels, set);
    std::size_t outside = 0;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        CAPTURE(i, pixels[i][0], pixels[i][1], pixels[i][2]);
        for (std::size_t c = 0; c < 3; ++c) {
            // Exactly: a channel that reaches its limit is not left beyond it by rounding.
            CHECK(kept[i][c] >= 0.0F);
            CHECK(kept[i][c] <= 1.0F);
            outside += loose[i][c] < 0.0F || loose[i][c] > 1.0F ? 1U : 0U;
        }
        CHECK(std::abs(luminance(kept[i]) - luminance(pixels[i])) <= 1e-6);
        if (chroma(pixels[i]) > 1e-3) {
            const double k = factor(pixels[i], kept[i]);
            CHECK(k >= 1.0 - 1e-5);
            CHECK(k <= 4.0 + 1e-5);
            const auto before = chroma_vector(pixels[i]);
            const auto after = chroma_vector(kept[i]);
            CHECK(std::abs(before[0] * after[1] - before[1] * after[0]) <=
                  1e-5 * chroma(pixels[i]) * chroma(kept[i]));
        }
    }
    // Without the limit, an amount of 4 takes many channels out of the range.
    CHECK(outside > pixels.size() / 2);
    // A pixel's own values beyond 0 to 1 widen its range rather than being pulled in.
    const Pixel bright{1.5F, 0.4F, 0.3F};
    const Pixel out = saturated(bright, set);
    CHECK(out[0] <= 1.5F);
    CHECK(out[0] > 1.5F - 1e-6F);
    CHECK(std::min({out[0], out[1], out[2]}) >= 0.0F);
    // Lowering the saturation never needs the limit.
    set.set("amount", 0.5);
    const auto lowered = saturated(pixels, set);
    set.set("keep_in_range", false);
    CHECK(lowered == saturated(pixels, set));
}

TEST_CASE("saturation changes only the chosen hues, with a monotonic falloff", "[saturation]") {
    ParameterSet set = everywhere(2.0);
    set.set("hue_centre", 0.0);
    set.set("hue_width", 60.0);
    set.set("hue_falloff", 30.0);
    std::vector<Pixel> pixels;
    for (int hue = 0; hue < 360; ++hue) {
        pixels.push_back(coloured(0.5, static_cast<double>(hue), 0.1));
    }
    const auto out = saturated(pixels, set);
    std::vector<double> factors;
    for (int hue = 0; hue < 360; ++hue) {
        CAPTURE(hue);
        const auto i = static_cast<std::size_t>(hue);
        const int distance = std::min(hue, 360 - hue);
        const double k = factor(pixels[i], out[i]);
        if (distance <= 29) {
            CHECK_THAT(k, WithinRel(2.0, 1e-5));
        } else if (distance >= 61) {
            CHECK(same_bits(out[i], pixels[i]));
        } else if (distance >= 31 && distance <= 59) {
            CHECK(k > 1.0);
            CHECK(k < 2.0);
        }
        if (hue <= 180) {
            factors.push_back(k);
        }
    }
    // Falls monotonically from the centre to the opposite hue; symmetric on both sides.
    for (std::size_t i = 1; i < factors.size(); ++i) {
        CAPTURE(i);
        CHECK(factors[i] <= factors[i - 1] + 1e-5);
        CHECK_THAT(factor(pixels[360 - i], out[360 - i]), WithinAbs(factors[i], 1e-5));
    }
    // The opposite hue (cyan) stays as it is; greys have no hue and stay too.
    CHECK(same_bits(out[180], pixels[180]));
    const Pixel grey{0.4F, 0.4F, 0.4F};
    CHECK(same_bits(saturated(grey, set), grey));

    // Around 0 degrees from the other side: a range from 330 to 10 degrees.
    set.set("hue_centre", 350.0);
    set.set("hue_width", 40.0);
    set.set("hue_falloff", 20.0);
    const auto wrapped = saturated(pixels, set);
    CHECK_THAT(factor(pixels[5], wrapped[5]), WithinRel(2.0, 1e-5));
    CHECK_THAT(factor(pixels[335], wrapped[335]), WithinRel(2.0, 1e-5));
    const double partly = factor(pixels[320], wrapped[320]);
    CHECK(partly > 1.0);
    CHECK(partly < 2.0);
    CHECK(same_bits(wrapped[300], pixels[300]));
    CHECK(same_bits(wrapped[40], pixels[40]));

    // No falloff: a sharp edge at the end of the range.
    set.set("hue_centre", 120.0);
    set.set("hue_width", 60.0);
    set.set("hue_falloff", 0.0);
    const auto sharp = saturated(pixels, set);
    CHECK_THAT(factor(pixels[149], sharp[149]), WithinRel(2.0, 1e-5));
    CHECK(same_bits(sharp[151], pixels[151]));
    CHECK(same_bits(sharp[89], pixels[89]));

    // A range of 360 degrees takes every hue alike, whatever the centre.
    set.set("hue_width", 360.0);
    const auto all = saturated(pixels, set);
    for (std::size_t i = 0; i < pixels.size(); i += 7) {
        CHECK_THAT(factor(pixels[i], all[i]), WithinRel(2.0, 1e-5));
    }
}

TEST_CASE("saturation leaves shadows and highlights as they are when asked", "[saturation]") {
    ParameterSet set = everywhere(2.0);
    set.set("shadow_limit", 0.3);
    set.set("shadow_fade", 0.2);
    set.set("protect_highlights", true);
    set.set("highlight_limit", 0.95);
    set.set("highlight_fade", 0.15);
    // The same colour at greys from 0 to 1.
    std::vector<Pixel> pixels;
    for (int level = 0; level <= 100; ++level) {
        pixels.push_back(coloured(static_cast<double>(level) / 100.0, 200.0, 0.05));
    }
    const auto out = saturated(pixels, set);
    double previous = 1.0;
    bool rising = true;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const double y = luminance(pixels[i]);
        CAPTURE(i, y);
        if (y <= 0.3 || y >= 0.95) {
            CHECK(same_bits(out[i], pixels[i]));
            continue;
        }
        const double k = factor(pixels[i], out[i]);
        if (y >= 0.5 && y <= 0.8) {
            CHECK_THAT(k, WithinRel(2.0, 1e-5));
            rising = false;
        } else if (rising) {
            // Grows smoothly through the shadow fade ...
            CHECK(k >= previous - 1e-5);
        } else {
            // ... and falls through the highlight fade.
            CHECK(k <= previous + 1e-5);
        }
        CHECK(k > 1.0 - 1e-5);
        CHECK(k <= 2.0 + 1e-5);
        previous = k;
    }
    // Without protection of the highlights, the brightest pixels change as well.
    set.set("protect_highlights", false);
    const auto unprotected = saturated(pixels, set);
    CHECK_THAT(factor(pixels[97], unprotected[97]), WithinRel(2.0, 1e-5));

    // The defaults: a background at the 0.25 that Auto Stretch aims for stays as it is.
    const Pixel background = coloured(0.245, 30.0, 0.01);
    REQUIRE(luminance(background) <= 0.25);
    CHECK(same_bits(saturated(background, saturation().default_parameters()), background));
}

TEST_CASE("saturation keeps NaN and infinities and does not clip", "[saturation]") {
    const ParameterSet set = everywhere(2.5);
    // A pixel with a special channel stays as it is, all three channels bit for bit.
    for (const Pixel& pixel : std::vector<Pixel>{{not_a_number, 0.2F, 0.7F},
                                                 {0.5F, infinite, 0.1F},
                                                 {0.1F, 0.2F, -infinite},
                                                 {-not_a_number, infinite, 0.3F}}) {
        CHECK(same_bits(saturated(pixel, set), pixel));
    }
    // Zeros and greys stay.
    for (const Pixel& pixel : std::vector<Pixel>{
             {0.0F, 0.0F, 0.0F}, {-0.0F, -0.0F, -0.0F}, {0.0F, -0.0F, 0.0F}, {0.7F, 0.7F, 0.7F}}) {
        CHECK(same_bits(saturated(pixel, set), pixel));
    }
    // Below 0 and above 1: changed like any other pixel, keeping the luminance; a pixel darker
    // than black lies below every shadow limit and stays.
    const Pixel below{-0.2F, -0.1F, -0.4F};
    CHECK(same_bits(saturated(below, set), below));
    for (const Pixel& pixel : std::vector<Pixel>{{1.6F, 1.2F, 2.5F}, {-0.3F, 0.9F, 1.4F}}) {
        const Pixel out = saturated(pixel, set);
        CHECK_THAT(factor(pixel, out), WithinRel(2.5, 1e-5));
        CHECK(std::abs(luminance(out) - luminance(pixel)) <= 1e-6 * largest(out));
    }
    // A result too large for a float becomes infinite; within range it stays finite.
    const Pixel huge{3e38F, 0.0F, 0.0F};
    const Pixel out = saturated(huge, set);
    CHECK(out[0] == infinite);
    CHECK(std::isfinite(out[1]));
    ParameterSet kept = set;
    kept.set("keep_in_range", true);
    const Pixel limited = saturated(huge, kept);
    CHECK(std::isfinite(limited[0]));
    CHECK(limited[0] <= 3e38F);
    // Subnormal channels: no division by a vanishing chroma, no NaN.
    const float tiny = std::numeric_limits<float>::denorm_min();
    const Pixel small = saturated(Pixel{tiny, 0.0F, 0.0F}, set);
    for (const float channel : small) {
        CHECK(std::isfinite(channel));
    }
    ParameterSet selective = set;
    selective.set("hue_width", 30.0);
    const Pixel small_selective = saturated(Pixel{tiny, 0.0F, 0.0F}, selective);
    for (const float channel : small_selective) {
        CHECK(std::isfinite(channel));
    }
}

TEST_CASE("saturation leaves mono images and channels after the third as they are",
          "[saturation]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}}) {
        Image image = starbench::test::varied_image(29, 19, channels, 4);
        starbench::test::add_special_values(image, 4);
        const Image before = image;
        saturation().apply(image, everywhere(3.0));
        CHECK(starbench::test::identical(image, before));
    }
    Image four = starbench::test::varied_image(31, 17, 4, 5);
    starbench::test::add_special_values(four, 5);
    Image three(31, 17, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(four.plane(c).begin(), four.plane(c).end(), three.plane(c).begin());
    }
    const Image four_before = four;
    saturation().apply(four, everywhere(3.0));
    saturation().apply(three, everywhere(3.0));
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::equal(four.plane(c).begin(), four.plane(c).end(), three.plane(c).begin(),
                         [](float a, float b) {
                             return std::bit_cast<std::uint32_t>(a) ==
                                    std::bit_cast<std::uint32_t>(b);
                         }));
    }
    CHECK(std::equal(four.plane(3).begin(), four.plane(3).end(), four_before.plane(3).begin(),
                     [](float a, float b) {
                         return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
                     }));
}
