// SPDX-License-Identifier: GPL-3.0-or-later

// colour_ranges. The expectations follow from the definition at the top of
// engine/src/processes/colour_ranges.cpp, computed here on their own in double precision with
// the standard library's angles: the chroma plane and luminance of saturation, the borders of the
// eight fixed ranges halfway between their centres (moved by the widths) with a smoothstep fade
// over the tangent of the angle from the border, the free range as saturation's hue range, the
// protection P, and the change p' = f (Y + D(k R(phi) (a, b))). Pixels of a chosen luminance, hue
// and chroma are made with the inverse of that plane, so that the protection by luminance and by
// colour is known for each.

#include "test_support.h"

#include <starbench/colour_ranges.h>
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
#include <vector>

using Catch::Matchers::WithinAbs;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

using Pixel = std::array<float, 3>;

constexpr double degree = std::numbers::pi / 180.0;
constexpr std::array<double, 8> centres{0.0, 30.0, 60.0, 120.0, 180.0, 240.0, 270.0, 300.0};
constexpr std::array<double, 8> default_widths{45.0, 30.0, 45.0, 60.0, 60.0, 45.0, 30.0, 45.0};
constexpr std::array<const char*, 9> names{"red",  "orange", "yellow",  "green", "cyan",
                                           "blue", "purple", "magenta", "free"};

const Process& colour_ranges() {
    const Process* process = starbench::find_process("colour_ranges");
    REQUIRE(process != nullptr);
    return *process;
}

const Process& saturation() {
    const Process* process = starbench::find_process("saturation");
    REQUIRE(process != nullptr);
    return *process;
}

std::string setting(std::size_t range, const char* name) {
    return std::string(names.at(range)) + "_" + name;
}

/// The defaults without any protection and without keeping values in range: every coloured
/// pixel gets the full change.
ParameterSet unprotected() {
    ParameterSet set = colour_ranges().default_parameters();
    set.set("colour_limit", 0.0);
    set.set("colour_fade", 0.0);
    set.set("shadow_limit", 0.0);
    set.set("shadow_fade", 0.0);
    set.set("protect_highlights", false);
    set.set("keep_in_range", false);
    return set;
}

double luminance(const Pixel& p) {
    return 0.2126 * static_cast<double>(p[0]) + 0.7152 * static_cast<double>(p[1]) +
           0.0722 * static_cast<double>(p[2]);
}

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

double hue(const Pixel& p) {
    const auto v = chroma_vector(p);
    const double h = std::atan2(v[1], v[0]) / degree;
    return h < 0.0 ? h + 360.0 : h;
}

/// The signed difference of two hues, from -180 to 180.
double hue_difference(double to, double from) {
    double d = std::fmod(to - from, 360.0);
    if (d > 180.0) {
        d -= 360.0;
    } else if (d < -180.0) {
        d += 360.0;
    }
    return d;
}

/// A pixel of the given luminance, hue (degrees) and chroma: Y plus the difference from grey with
/// that chroma vector and luminance 0.
Pixel pixel_of(double y, double hue_degrees, double chroma_length) {
    const double a = chroma_length * std::cos(hue_degrees * degree);
    const double b = chroma_length * std::sin(hue_degrees * degree);
    const double m = -(0.2126 * a + (0.7152 - 0.0722) * b / std::sqrt(3.0));
    return {static_cast<float>(y + a + m), static_cast<float>(y + m + b / std::sqrt(3.0)),
            static_cast<float>(y + m - b / std::sqrt(3.0))};
}

Image image_of(const std::vector<Pixel>& pixels) {
    Image image(pixels.size(), 1, 3);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            image.at(i, 0, c) = pixels[i][c];
        }
    }
    return image;
}

std::vector<Pixel> pixels_of(const Image& image) {
    std::vector<Pixel> pixels(image.width());
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            pixels[i][c] = image.at(i, 0, c);
        }
    }
    return pixels;
}

/// The pixels after the process, in a row with as many pixels of mid grey after them: the
/// process takes an image whose samples lie mostly above 1 for one in data numbers and refuses
/// it, and the grey keeps a few pixels above 1 within an image of 0 to 1.
std::vector<Pixel> changed(const Process& process, const std::vector<Pixel>& pixels,
                           const ParameterSet& set) {
    std::vector<Pixel> padded = pixels;
    padded.resize(2 * pixels.size(), Pixel{0.5F, 0.5F, 0.5F});
    Image image = image_of(padded);
    process.apply(image, set);
    std::vector<Pixel> result = pixels_of(image);
    result.resize(pixels.size());
    return result;
}

Pixel changed(const Pixel& pixel, const ParameterSet& set) {
    return changed(colour_ranges(), std::vector<Pixel>{pixel}, set).front();
}

bool same_bits(const Pixel& a, const Pixel& b) {
    for (std::size_t c = 0; c < 3; ++c) {
        if (std::bit_cast<std::uint32_t>(a[c]) != std::bit_cast<std::uint32_t>(b[c])) {
            return false;
        }
    }
    return true;
}

/// The hues of the hue wheel: every step of the given size from 0 up to 360.
std::vector<double> wheel_hues(double step) {
    std::vector<double> hues;
    for (double h = 0.0; h < 360.0 - 1e-9; h += step) {
        hues.push_back(h);
    }
    return hues;
}

/// The hue wheel: pixels of luminance 0.5 and chroma 0.2 at the hues.
std::vector<Pixel> wheel(const std::vector<double>& hues) {
    std::vector<Pixel> pixels;
    for (const double h : hues) {
        pixels.push_back(pixel_of(0.5, h, 0.2));
    }
    return pixels;
}

double smoothstep(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// The weights of the eight fixed ranges at a hue by the definition, from the widths and
/// softnesses of the ranges.
std::array<double, 8> expected_weights(double h, const std::array<double, 8>& widths,
                                       const std::array<double, 8>& softness) {
    std::array<double, 8> weights{};
    for (std::size_t i = 0; i < 8; ++i) {
        const std::size_t j = (i + 1) % 8;
        const double ci = centres[i];
        const double cj = j == 0 ? 360.0 : centres[j];
        double x = h;
        if (x < ci) {
            x += 360.0;
        }
        if (x >= cj) {
            continue;
        }
        // Kept between the centres, 1 degree off each.
        const double border = std::clamp((ci + cj) / 2.0 + (widths[i] - default_widths[i]) / 2.0 -
                                             (widths[j] - default_widths[j]) / 2.0,
                                         ci + 1.0, cj - 1.0);
        const double half =
            std::min((softness[i] + softness[j]) / 4.0, std::min(border - ci, cj - border));
        double second = 0.0;
        if (half > 0.0) {
            second =
                smoothstep((1.0 + std::tan((x - border) * degree) / std::tan(half * degree)) / 2.0);
        } else {
            second = x >= border ? 1.0 : 0.0;
        }
        weights[i] = 1.0 - second;
        weights[j] = second;
    }
    return weights;
}

std::array<double, 8> default_expected_weights(double h) {
    std::array<double, 8> softness{};
    softness.fill(30.0);
    return expected_weights(h, default_widths, softness);
}

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

} // namespace

TEST_CASE("colour_ranges declares its ranges and checks the brightness limits", "[colour_ranges]") {
    const auto& declaration = colour_ranges().declaration();
    CHECK(declaration.label == "Colour Ranges");
    CHECK(declaration.keeps_size);
    CHECK(declaration.pointwise);
    CHECK_FALSE(declaration.keeps_linearity);
    REQUIRE(declaration.gpu.has_value());
    CHECK(declaration.gpu->tolerance == 0.0);
    // Five settings for each fixed range, six for the free one, the protection and the result.
    CHECK(declaration.parameters.size() == 8 * 5 + 6 + 8 + 2);
    const ParameterSet defaults = colour_ranges().default_parameters();
    for (std::size_t range = 0; range < 8; ++range) {
        CAPTURE(names[range]);
        CHECK(defaults.real(setting(range, "hue_shift")) == 0.0);
        CHECK(defaults.real(setting(range, "saturation")) == 0.0);
        CHECK(defaults.real(setting(range, "lightness")) == 0.0);
        CHECK(defaults.real(setting(range, "width")) == default_widths[range]);
        CHECK(defaults.real(setting(range, "softness")) == 30.0);
        CHECK(starbench::colour_ranges()[range].centre == centres[range]);
        CHECK(declaration.find_parameter(setting(range, "width"))->group ==
              starbench::colour_ranges()[range].label);
    }
    CHECK(defaults.real("free_start") == 180.0);
    CHECK(defaults.real("free_end") == 220.0);
    CHECK(defaults.choice("result") == "image");
    // The default widths share the circle.
    double total = 0.0;
    for (const double width : default_widths) {
        total += width;
    }
    CHECK(total == 360.0);

    ParameterSet set = defaults;
    CHECK_THROWS_AS(set.set("red_saturation", 301.0), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("red_hue_shift", -181.0), starbench::ParameterError);
    set.set("shadow_limit", 0.6);
    set.set("highlight_limit", 0.6);
    const auto problem = colour_ranges().check(set);
    REQUIRE(problem.has_value());
    CHECK(problem->starts_with("The shadow limit (0.6) must be below the highlight limit (0.6)"));
    set.set("protect_highlights", false);
    CHECK_FALSE(colour_ranges().check(set).has_value());
}

TEST_CASE("colour_ranges with every change 0 leaves the image as it is, bit for bit",
          "[colour_ranges]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        Image image = starbench::test::varied_image(37, 23, channels, 3);
        starbench::test::add_special_values(image, 3);
        const Image original = image;
        ParameterSet set = colour_ranges().default_parameters();
        colour_ranges().apply(image, set);
        CHECK(starbench::test::identical(image, original));
        // Widths, softness, the free range's place and the protection change nothing alone.
        set = unprotected();
        set.set("red_width", 90.0);
        set.set("cyan_softness", 0.0);
        set.set("free_start", 300.0);
        set.set("free_end", 10.0);
        colour_ranges().apply(image, set);
        CHECK(starbench::test::identical(image, original));
    }
}

TEST_CASE("colour_ranges: the eight weights add up to 1 and each is 1 at its centre",
          "[colour_ranges]") {
    const ParameterSet defaults = colour_ranges().default_parameters();
    for (const double h : wheel_hues(0.25)) {
        CAPTURE(h);
        const auto weights = starbench::colour_range_weights(defaults, h);
        double sum = 0.0;
        int nonzero = 0;
        for (std::size_t i = 0; i < 8; ++i) {
            sum += weights[i];
            nonzero += weights[i] != 0.0 ? 1 : 0;
            CHECK(weights[i] >= 0.0);
        }
        CHECK_THAT(sum, WithinAbs(1.0, 1e-15));
        CHECK(nonzero <= 2);
        const auto expected = default_expected_weights(h);
        for (std::size_t i = 0; i < 8; ++i) {
            CHECK_THAT(weights[i], WithinAbs(expected[i], 1e-12));
        }
    }
    for (std::size_t i = 0; i < 8; ++i) {
        CAPTURE(i);
        CHECK(starbench::colour_range_weights(defaults, centres[i])[i] == 1.0);
        CHECK(starbench::colour_range_at(defaults, centres[i]) == i);
    }
    // Halfway between two centres (the default borders) both have the half.
    CHECK_THAT(starbench::colour_range_weights(defaults, 15.0)[0], WithinAbs(0.5, 1e-12));
    CHECK_THAT(starbench::colour_range_weights(defaults, 90.0)[3], WithinAbs(0.5, 1e-12));
    CHECK_THAT(starbench::colour_range_weights(defaults, 330.0)[7], WithinAbs(0.5, 1e-12));
}

TEST_CASE("colour_ranges: each range moves only its hues, fading by the stated softness",
          "[colour_ranges]") {
    const std::vector<double> hues = wheel_hues(0.5);
    const std::vector<Pixel> before = wheel(hues);
    for (std::size_t range = 0; range < 8; ++range) {
        CAPTURE(names[range]);
        ParameterSet set = unprotected();
        set.set(setting(range, "saturation"), 100.0);
        const std::vector<Pixel> after = changed(colour_ranges(), before, set);
        for (std::size_t i = 0; i < hues.size(); ++i) {
            CAPTURE(hues[i]);
            const double weight = default_expected_weights(hues[i])[range];
            // The chroma doubles where the range takes the hue fully, by 1 + w in between, and
            // the luminance and hue stay.
            CHECK_THAT(chroma(after[i]) / chroma(before[i]), WithinAbs(1.0 + weight, 2e-6));
            CHECK_THAT(luminance(after[i]), WithinAbs(luminance(before[i]), 1e-6));
            CHECK_THAT(hue_difference(hue(after[i]), hue(before[i])), WithinAbs(0.0, 1e-4));
            if (weight == 0.0) {
                CHECK(same_bits(after[i], before[i]));
            }
        }
        // Nothing beyond the centres of the neighbours.
        const double previous = centres[(range + 7) % 8];
        const double next = centres[(range + 1) % 8];
        for (std::size_t i = 0; i < hues.size(); ++i) {
            const double from_previous = std::fmod(hues[i] - previous + 360.0, 360.0);
            const double to_next = std::fmod(next - hues[i] + 360.0, 360.0);
            const double span = std::fmod(next - previous + 360.0, 360.0);
            if (from_previous + to_next > span + 1e-9) {
                CAPTURE(hues[i]);
                CHECK(same_bits(after[i], before[i]));
            }
        }
    }

    // A wider range takes more of its neighbours, a sharp one ends at its border.
    ParameterSet wide = unprotected();
    wide.set("green_saturation", 100.0);
    wide.set("green_width", 80.0);
    wide.set("green_softness", 0.0);
    wide.set("yellow_softness", 0.0);
    wide.set("cyan_softness", 0.0);
    // Borders at 90 - 10 and 150 + 10.
    const std::vector<Pixel> sharp = changed(colour_ranges(),
                                             {pixel_of(0.5, 79.5, 0.2), pixel_of(0.5, 80.5, 0.2),
                                              pixel_of(0.5, 159.5, 0.2), pixel_of(0.5, 160.5, 0.2)},
                                             wide);
    CHECK_THAT(chroma(sharp[0]) / 0.2, WithinAbs(1.0, 1e-5));
    CHECK_THAT(chroma(sharp[1]) / 0.2, WithinAbs(2.0, 1e-5));
    CHECK_THAT(chroma(sharp[2]) / 0.2, WithinAbs(2.0, 1e-5));
    CHECK_THAT(chroma(sharp[3]) / 0.2, WithinAbs(1.0, 1e-5));
}

TEST_CASE("colour_ranges: no seam at 0/360", "[colour_ranges]") {
    // Red turned towards orange: hues just below 360 and just above 0 change alike.
    ParameterSet set = unprotected();
    set.set("red_hue_shift", 20.0);
    set.set("red_lightness", 30.0);
    const std::vector<double> hues{350.0, 355.0, 359.0, 359.9, 0.0, 0.1, 1.0, 5.0, 10.0};
    std::vector<Pixel> before;
    for (const double h : hues) {
        before.push_back(pixel_of(0.4, h, 0.15));
    }
    const std::vector<Pixel> after = changed(colour_ranges(), before, set);
    std::vector<double> turns;
    for (std::size_t i = 0; i < hues.size(); ++i) {
        CAPTURE(hues[i]);
        const double weight = default_expected_weights(hues[i])[0];
        turns.push_back(hue_difference(hue(after[i]), hue(before[i])));
        CHECK_THAT(turns.back(), WithinAbs(20.0 * weight, 1e-3));
        CHECK_THAT(luminance(after[i]) / luminance(before[i]), WithinAbs(1.0 + 0.3 * weight, 1e-5));
    }
    // No step across 0: 359.9, 0 and 0.1 turn alike.
    CHECK_THAT(turns[3], WithinAbs(turns[4], 1e-3));
    CHECK_THAT(turns[5], WithinAbs(turns[4], 1e-3));

    // The free range across 0: from 340 to 20.
    ParameterSet free = unprotected();
    free.set("free_saturation", 100.0);
    free.set("free_start", 340.0);
    free.set("free_end", 20.0);
    free.set("free_softness", 10.0);
    const std::vector<Pixel> wrapped =
        changed(colour_ranges(),
                {pixel_of(0.4, 335.0, 0.15), pixel_of(0.4, 345.0, 0.15), pixel_of(0.4, 0.0, 0.15),
                 pixel_of(0.4, 15.0, 0.15), pixel_of(0.4, 25.0, 0.15), pixel_of(0.4, 40.0, 0.15)},
                free);
    CHECK_THAT(chroma(wrapped[1]) / 0.15, WithinAbs(2.0, 1e-5));
    CHECK_THAT(chroma(wrapped[2]) / 0.15, WithinAbs(2.0, 1e-5));
    CHECK_THAT(chroma(wrapped[3]) / 0.15, WithinAbs(2.0, 1e-5));
    CHECK_THAT(chroma(wrapped[0]) / 0.15, WithinAbs(chroma(wrapped[4]) / 0.15, 1e-5));
    CHECK(chroma(wrapped[0]) / 0.15 > 1.1);
    CHECK(chroma(wrapped[0]) / 0.15 < 1.9);
    CHECK_THAT(chroma(wrapped[5]) / 0.15, WithinAbs(1.0, 1e-6));
}

TEST_CASE("colour_ranges: no border reaches a centre, whatever the widths", "[colour_ranges]") {
    // Orange 90 wide pushes its border with red to -15, which would lie at red's centre and give
    // the reds there orange's whole change, with a step at 0/360. The border is held 1 degree off
    // red's centre: red keeps the weight 1 at 0, and hues on both sides of 0 change alike.
    ParameterSet set = unprotected();
    set.set("orange_width", 90.0);
    set.set("orange_hue_shift", 40.0);
    set.set("orange_saturation", 100.0);
    std::array<double, 8> widths = default_widths;
    widths[1] = 90.0;
    std::array<double, 8> softness{};
    softness.fill(30.0);
    for (const double h : {0.0, 0.5, 359.5, 30.0}) {
        CAPTURE(h);
        const auto weights = starbench::colour_range_weights(set, h);
        const auto expected = expected_weights(h, widths, softness);
        for (std::size_t i = 0; i < 8; ++i) {
            CHECK_THAT(weights[i], WithinAbs(expected[i], 1e-12));
        }
    }
    CHECK(starbench::colour_range_weights(set, 0.0)[0] == 1.0);
    CHECK(starbench::colour_range_at(set, 0.0) == 0);
    // Below 0 and at 0 nothing changes; just above 0 the fade to orange, 1 degree wide on either
    // side of its border at 1 degree, begins.
    const std::vector<double> hues{359.0, 359.9, 0.0, 0.1, 1.5};
    std::vector<Pixel> before;
    for (const double h : hues) {
        before.push_back(pixel_of(0.4, h, 0.15));
    }
    const std::vector<Pixel> after = changed(colour_ranges(), before, set);
    for (std::size_t i = 0; i < hues.size(); ++i) {
        CAPTURE(hues[i]);
        const double weight = expected_weights(hues[i], widths, softness)[1];
        if (i < 3) {
            CHECK(weight == 0.0);
            CHECK(same_bits(after[i], before[i]));
        }
        CHECK_THAT(hue_difference(hue(after[i]), hue(before[i])), WithinAbs(40.0 * weight, 1e-3));
    }
    CHECK(expected_weights(0.1, widths, softness)[1] < 0.01);
    // Every range at width 0 or at its largest width, sharp or soft: each centre keeps the
    // weight 1 for its own range.
    for (const double width : {0.0, 180.0}) {
        for (const double soft : {0.0, 60.0}) {
            for (std::size_t range = 0; range < 8; ++range) {
                CAPTURE(width, soft, range);
                ParameterSet pushed = colour_ranges().default_parameters();
                pushed.set(setting(range, "width"), width);
                for (std::size_t other = 0; other < 8; ++other) {
                    pushed.set(setting(other, "softness"), soft);
                }
                for (std::size_t centre = 0; centre < 8; ++centre) {
                    CHECK(starbench::colour_range_weights(pushed, centres[centre])[centre] == 1.0);
                }
            }
        }
    }
}

TEST_CASE("colour_ranges: overlapping ranges share a hue, never apply twice", "[colour_ranges]") {
    const std::vector<double> hues = wheel_hues(1.0);
    const std::vector<Pixel> before = wheel(hues);
    // Two neighbours changed alike: their fade gets the change once.
    ParameterSet alike = unprotected();
    alike.set("red_saturation", 50.0);
    alike.set("orange_saturation", 50.0);
    alike.set("red_lightness", 20.0);
    alike.set("orange_lightness", 20.0);
    const std::vector<Pixel> after = changed(colour_ranges(), before, alike);
    for (std::size_t i = 0; i < hues.size(); ++i) {
        if (hues[i] < 0.0 || hues[i] > 30.0) {
            continue;
        }
        CAPTURE(hues[i]);
        CHECK_THAT(chroma(after[i]) / chroma(before[i]), WithinAbs(1.2 * 1.5, 2e-6));
        CHECK_THAT(luminance(after[i]) / luminance(before[i]), WithinAbs(1.2, 1e-6));
    }
    // Different changes mix by the weights.
    ParameterSet mixed = unprotected();
    mixed.set("yellow_hue_shift", 10.0);
    mixed.set("green_hue_shift", -30.0);
    mixed.set("yellow_saturation", 100.0);
    const std::vector<Pixel> mixed_after = changed(colour_ranges(), before, mixed);
    for (std::size_t i = 0; i < hues.size(); ++i) {
        CAPTURE(hues[i]);
        const auto w = default_expected_weights(hues[i]);
        const double turn = 10.0 * w[2] - 30.0 * w[3];
        CHECK_THAT(hue_difference(hue(mixed_after[i]), hue(before[i])), WithinAbs(turn, 1e-3));
        CHECK_THAT(chroma(mixed_after[i]) / chroma(before[i]), WithinAbs(1.0 + w[2], 2e-6));
    }
    // The free range acts on top of the eight, as a second step would.
    ParameterSet both = unprotected();
    both.set("cyan_saturation", 50.0);
    both.set("free_saturation", 100.0);
    both.set("free_start", 170.0);
    both.set("free_end", 190.0);
    const Pixel cyan = pixel_of(0.5, 180.0, 0.1);
    CHECK_THAT(chroma(changed(cyan, both)) / chroma(cyan), WithinAbs(1.5 * 2.0, 1e-5));
}

TEST_CASE("colour_ranges turns hues, keeping luminance and chroma, and keeps within 0 to 1",
          "[colour_ranges]") {
    ParameterSet set = unprotected();
    set.set("red_hue_shift", 30.0);
    set.set("blue_hue_shift", -60.0);
    // Red at its centre turns by 30: the hue of orange, its luminance and chroma kept.
    const Pixel red = pixel_of(0.4, 0.0, 0.2);
    const Pixel turned = changed(red, set);
    CHECK_THAT(hue(turned), WithinAbs(30.0, 1e-4));
    CHECK_THAT(luminance(turned), WithinAbs(luminance(red), 1e-6));
    CHECK_THAT(chroma(turned), WithinAbs(chroma(red), 1e-6));
    // A strong blue turned to cyan would leave 0..1 at its luminance: with Keep within 0 to 1 it
    // gets less chroma, keeping its luminance and the new hue.
    const Pixel blue{0.05F, 0.1F, 0.95F};
    ParameterSet kept = set;
    kept.set("keep_in_range", true);
    const Pixel free_blue = changed(blue, set);
    const Pixel kept_blue = changed(blue, kept);
    CHECK(std::min({free_blue[0], free_blue[1], free_blue[2]}) < 0.0F);
    for (const float channel : kept_blue) {
        CHECK(channel >= 0.0F);
        CHECK(channel <= 1.0F);
    }
    CHECK_THAT(luminance(kept_blue), WithinAbs(luminance(blue), 1e-6));
    CHECK_THAT(hue_difference(hue(kept_blue), hue(free_blue)), WithinAbs(0.0, 1e-3));
    CHECK(chroma(kept_blue) < chroma(blue));
    // A turn of 180 and more: magenta at 300 turned by 170 in its range and the free range by 150
    // adds up to 320, which is a turn of -40.
    ParameterSet far = unprotected();
    far.set("magenta_hue_shift", 170.0);
    far.set("free_hue_shift", 150.0);
    far.set("free_start", 290.0);
    far.set("free_end", 310.0);
    const Pixel magenta = pixel_of(0.5, 300.0, 0.1);
    CHECK_THAT(hue(changed(magenta, far)), WithinAbs(260.0, 1e-4));
}

TEST_CASE("colour_ranges: lightness scales the pixel and is not clipped", "[colour_ranges]") {
    ParameterSet set = colour_ranges().default_parameters();
    set.set("red_lightness", 50.0);
    set.set("protect_highlights", false);
    // A bright red at its centre: every channel times 1.5, above 1, with Keep within 0 to 1 on.
    const Pixel red = pixel_of(0.7, 0.0, 0.25);
    REQUIRE(red[0] > 0.8F);
    const Pixel brighter = changed(red, set);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK_THAT(static_cast<double>(brighter[c]), WithinAbs(1.5 * red[c], 1e-6));
    }
    CHECK(brighter[0] > 1.0F);
    CHECK_THAT(hue(brighter), WithinAbs(hue(red), 1e-4));
    // Darker: towards black, never below 0.
    set.set("red_lightness", -100.0);
    const Pixel black = changed(red, set);
    for (const float channel : black) {
        CHECK(channel == 0.0F);
    }
}

TEST_CASE("colour_ranges leaves grey and nearly grey pixels as they are", "[colour_ranges]") {
    ParameterSet set = colour_ranges().default_parameters();
    for (std::size_t range = 0; range < 9; ++range) {
        set.set(setting(range, "hue_shift"), 40.0);
        set.set(setting(range, "saturation"), 200.0);
        set.set(setting(range, "lightness"), 50.0);
    }
    set.set("free_start", 0.0);
    set.set("free_end", 359.0);
    set.set("shadow_limit", 0.0);
    set.set("shadow_fade", 0.0);
    // Greys, also with Protect colours at 0, and colours weaker than the limit: unchanged.
    for (const double limit : {0.0, 0.02}) {
        set.set("colour_limit", limit);
        for (const Pixel& grey : std::vector<Pixel>{
                 {0.5F, 0.5F, 0.5F}, {0.0F, -0.0F, 0.0F}, {0.9F, 0.9F, 0.9F}, {2.0F, 2.0F, 2.0F}}) {
            CHECK(same_bits(changed(grey, set), grey));
        }
    }
    set.set("colour_limit", 0.02);
    // The noise of a grey sky: channels within 0.02 of each other.
    std::mt19937 generator(7);
    std::vector<Pixel> sky;
    for (int i = 0; i < 500; ++i) {
        const auto jitter = [&] {
            return static_cast<float>(0.009 * (static_cast<double>(generator()) / 4294967296.0));
        };
        sky.push_back({0.3F + jitter(), 0.3F + jitter(), 0.3F + jitter()});
    }
    const std::vector<Pixel> after = changed(colour_ranges(), sky, set);
    for (std::size_t i = 0; i < sky.size(); ++i) {
        CHECK(same_bits(after[i], sky[i]));
    }
    // Over the fade the change grows: a colour of 0.04 gets part of it, one of 0.08 all of it.
    ParameterSet only_red = unprotected();
    only_red.set("red_saturation", 100.0);
    only_red.set("colour_limit", 0.02);
    only_red.set("colour_fade", 0.04);
    const Pixel faint{0.54F, 0.5F, 0.5F};
    const Pixel strong{0.58F, 0.5F, 0.5F};
    const double expected_faint = 1.0 + smoothstep(0.5);
    CHECK_THAT(chroma(changed(faint, only_red)) / chroma(faint), WithinAbs(expected_faint, 1e-4));
    CHECK_THAT(chroma(changed(strong, only_red)) / chroma(strong), WithinAbs(2.0, 1e-4));

    // At the limit a pixel stays also without a fade: 0.625 - 0.5 is exactly the limit.
    only_red.set("colour_limit", 0.125);
    only_red.set("colour_fade", 0.0);
    const Pixel at_limit{0.625F, 0.5F, 0.5F};
    CHECK(same_bits(changed(at_limit, only_red), at_limit));
    const Pixel above_limit{0.75F, 0.5F, 0.5F};
    CHECK_THAT(chroma(changed(above_limit, only_red)) / chroma(above_limit), WithinAbs(2.0, 1e-4));
    // A limit of 0 protects no colour, whatever the fade: the faintest colour gets it all.
    only_red.set("colour_limit", 0.0);
    only_red.set("colour_fade", 0.04);
    const Pixel faintest{0.51F, 0.5F, 0.5F};
    CHECK_THAT(chroma(changed(faintest, only_red)) / chroma(faintest), WithinAbs(2.0, 1e-4));
}

TEST_CASE("colour_ranges protects shadows and highlights as saturation does", "[colour_ranges]") {
    ParameterSet set = colour_ranges().default_parameters();
    set.set("red_saturation", 100.0);
    set.set("colour_limit", 0.0);
    set.set("colour_fade", 0.0);
    set.set("keep_in_range", false);
    const Pixel dark = pixel_of(0.2, 0.0, 0.05);
    CHECK(same_bits(changed(dark, set), dark));
    const Pixel mid = pixel_of(0.375, 0.0, 0.05);
    CHECK_THAT(chroma(changed(mid, set)) / chroma(mid), WithinAbs(1.5, 1e-4));
    const Pixel bright = pixel_of(0.6, 0.0, 0.05);
    CHECK_THAT(chroma(changed(bright, set)) / chroma(bright), WithinAbs(2.0, 1e-4));
    set.set("highlight_limit", 0.9);
    set.set("highlight_fade", 0.2);
    const Pixel highlight = pixel_of(0.95, 0.0, 0.02);
    CHECK(same_bits(changed(highlight, set), highlight));
}

TEST_CASE("colour_ranges and saturation change a pixel at a brightness limit without a fade, as "
          "their help says",
          "[colour_ranges]") {
    // Red (1, 0, 0) has the luminance 0.2126, the limit of each test.
    const Pixel red{1.0F, 0.0F, 0.0F};
    for (const char* limit : {"shadow_limit", "highlight_limit"}) {
        CAPTURE(limit);
        const bool shadows = std::string(limit) == "shadow_limit";
        ParameterSet ranges = unprotected();
        ranges.set("red_saturation", -50.0);
        ranges.set("protect_highlights", !shadows);
        ranges.set(limit, 0.2126);
        ranges.set(shadows ? "shadow_fade" : "highlight_fade", 0.0);
        ParameterSet saturate = saturation().default_parameters();
        saturate.set("amount", 0.5);
        saturate.set("hue_width", 360.0);
        saturate.set("keep_in_range", false);
        saturate.set("shadow_limit", shadows ? 0.2126 : 0.0);
        saturate.set("shadow_fade", 0.0);
        saturate.set("protect_highlights", !shadows);
        saturate.set("highlight_limit", shadows ? 1.0 : 0.2126);
        saturate.set("highlight_fade", 0.0);
        const Pixel ours = changed(red, ranges);
        const Pixel theirs = changed(saturation(), std::vector<Pixel>{red}, saturate).front();
        CHECK(same_bits(ours, theirs));
        CHECK_FALSE(same_bits(ours, red));
        // The help promises protection strictly beyond the limit only.
        for (const Process* process : {&colour_ranges(), &saturation()}) {
            for (const starbench::ParameterDeclaration& parameter :
                 process->declaration().parameters) {
                if (parameter.identifier == limit) {
                    CAPTURE(process->declaration().identifier, parameter.help);
                    CHECK(parameter.help.find("at or") == std::string::npos);
                    CHECK(parameter.help.find(shadows
                                                  ? "luminance below this"
                                                  : "luminance above this") != std::string::npos);
                }
            }
        }
    }
}

TEST_CASE("colour_ranges agrees with saturation where one range sets only the saturation",
          "[colour_ranges]") {
    // The free range is saturation's hue range: with the same centre, width and falloff, the same
    // brightness limits and no protection of weak colours, every pixel gets saturation's bits.
    std::vector<Pixel> pixels;
    std::mt19937 generator(11);
    for (int i = 0; i < 4000; ++i) {
        Pixel pixel{};
        for (float& channel : pixel) {
            channel =
                static_cast<float>(-0.1 + 1.3 * (static_cast<double>(generator()) / 4294967296.0));
        }
        pixels.push_back(pixel);
    }
    for (const bool keep : {false, true}) {
        CAPTURE(keep);
        ParameterSet ranges = colour_ranges().default_parameters();
        ranges.set("free_saturation", 50.0);
        ranges.set("free_start", 170.0);
        ranges.set("free_end", 250.0);
        ranges.set("free_softness", 35.0);
        // Protect colours below at 0 is enough; Colour fade keeps its default.
        ranges.set("colour_limit", 0.0);
        ranges.set("shadow_limit", 0.1);
        ranges.set("highlight_limit", 0.95);
        ranges.set("keep_in_range", keep);
        ParameterSet saturate = saturation().default_parameters();
        saturate.set("amount", 1.5);
        saturate.set("hue_centre", 210.0);
        saturate.set("hue_width", 80.0);
        saturate.set("hue_falloff", 35.0);
        saturate.set("shadow_limit", 0.1);
        saturate.set("highlight_limit", 0.95);
        saturate.set("keep_in_range", keep);
        const std::vector<Pixel> ours = changed(colour_ranges(), pixels, ranges);
        const std::vector<Pixel> theirs = changed(saturation(), pixels, saturate);
        std::size_t moved = 0;
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            CAPTURE(i);
            CHECK(same_bits(ours[i], theirs[i]));
            moved += same_bits(ours[i], pixels[i]) ? 0U : 1U;
        }
        CHECK(moved > 500);
    }
    // A fixed range where it takes the hue fully: red made wider with sharp borders (from 307.5
    // to 1 degree before the centre of orange) gives saturation's bits for every hue, its reds
    // changed.
    ParameterSet red = colour_ranges().default_parameters();
    red.set("red_saturation", 80.0);
    red.set("red_width", 90.0);
    for (const char* range : {"red", "orange", "magenta"}) {
        red.set(std::string(range) + "_softness", 0.0);
    }
    red.set("colour_limit", 0.0);
    ParameterSet all = saturation().default_parameters();
    all.set("amount", 1.8);
    all.set("hue_width", 360.0);
    const std::vector<Pixel> ours = changed(colour_ranges(), pixels, red);
    const std::vector<Pixel> theirs = changed(saturation(), pixels, all);
    std::size_t compared = 0;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        if (chroma(pixels[i]) == 0.0) {
            continue;
        }
        const double h = hue(pixels[i]);
        if (h > 308.0 || h < 29.0) {
            CAPTURE(i, h);
            CHECK(same_bits(ours[i], theirs[i]));
            ++compared;
        } else if (h > 31.0 && h < 307.0) {
            CHECK(same_bits(ours[i], pixels[i]));
        }
    }
    CHECK(compared > 500);
}

TEST_CASE("colour_ranges shows the weight of a range as a picture", "[colour_ranges]") {
    const std::vector<double> hues = wheel_hues(2.0);
    std::vector<Pixel> pixels = wheel(hues);
    pixels.push_back({0.5F, 0.5F, 0.5F});
    pixels.push_back({not_a_number, 0.2F, 0.3F});
    pixels.push_back(pixel_of(0.05, 0.0, 0.04));
    std::vector<double> sums(pixels.size(), 0.0);
    for (std::size_t range = 0; range < 9; ++range) {
        CAPTURE(names[range]);
        ParameterSet set = colour_ranges().default_parameters();
        set.set_from_text("result", "weight");
        set.set_from_text("shown_range", names[range]);
        Image image = image_of(pixels);
        colour_ranges().apply(image, set);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            CAPTURE(i);
            const float weight = image.at(i, 0, 0);
            CHECK(image.at(i, 0, 1) == weight);
            CHECK(image.at(i, 0, 2) == weight);
            CHECK(weight >= 0.0F);
            CHECK(weight <= 1.0F);
            if (i < hues.size()) {
                const double expected = range == 8
                                            ? starbench::colour_range_weights(set, hues[i])[8]
                                            : default_expected_weights(hues[i])[range];
                CHECK_THAT(static_cast<double>(weight), WithinAbs(expected, 1e-5));
                if (range < 8) {
                    sums[i] += weight;
                }
            } else {
                // Grey, without a value, and dark below the shadow limit: 0.
                CHECK(weight == 0.0F);
            }
        }
    }
    for (std::size_t i = 0; i < hues.size(); ++i) {
        CHECK_THAT(sums[i], WithinAbs(1.0, 1e-5));
    }
    // A mono image has no colour: 0 everywhere.
    Image mono = starbench::test::varied_image(9, 7, 1, 4);
    ParameterSet set = colour_ranges().default_parameters();
    set.set_from_text("result", "weight");
    colour_ranges().apply(mono, set);
    for (const float sample : mono.samples()) {
        CHECK(sample == 0.0F);
    }
}

TEST_CASE("colour_ranges keeps NaN, infinities, mono images and further channels",
          "[colour_ranges]") {
    ParameterSet set = unprotected();
    set.set("red_saturation", 150.0);
    set.set("green_hue_shift", 25.0);
    set.set("blue_lightness", 40.0);
    set.set("free_lightness", -20.0);
    for (const Pixel& pixel : std::vector<Pixel>{{not_a_number, 0.2F, 0.7F},
                                                 {0.5F, infinite, 0.1F},
                                                 {0.1F, 0.2F, -infinite},
                                                 {-not_a_number, infinite, 0.3F}}) {
        CHECK(same_bits(changed(pixel, set), pixel));
    }
    // Huge and tiny values: finite where they fit a float, no NaN.
    const float tiny = std::numeric_limits<float>::denorm_min();
    for (const Pixel& pixel :
         std::vector<Pixel>{{tiny, 0.0F, 0.0F}, {0.0F, tiny, 0.0F}, {3e38F, 0.0F, 1e38F}}) {
        for (const float channel : changed(pixel, set)) {
            CHECK_FALSE(std::isnan(channel));
        }
    }
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}}) {
        Image image = starbench::test::varied_image(29, 19, channels, 4);
        starbench::test::add_special_values(image, 4);
        const Image before = image;
        colour_ranges().apply(image, set);
        CHECK(starbench::test::identical(image, before));
    }
    Image four = starbench::test::varied_image(31, 17, 4, 5);
    const Image four_before = four;
    colour_ranges().apply(four, set);
    const auto same_plane = [&](std::size_t c) {
        for (std::size_t i = 0; i < four.plane_size(); ++i) {
            if (std::bit_cast<std::uint32_t>(four.plane(c)[i]) !=
                std::bit_cast<std::uint32_t>(four_before.plane(c)[i])) {
                return false;
            }
        }
        return true;
    };
    CHECK(same_plane(3));
    CHECK_FALSE(same_plane(0));
}

TEST_CASE("colour_ranges: hues, ranges and marks for a user interface", "[colour_ranges]") {
    REQUIRE(starbench::colour_hue(1.0, 0.0, 0.0).has_value());
    CHECK_THAT(*starbench::colour_hue(1.0, 0.0, 0.0), WithinAbs(0.0, 1e-12));
    CHECK_THAT(*starbench::colour_hue(1.0, 0.5, 0.0), WithinAbs(30.0, 1e-9));
    CHECK_THAT(*starbench::colour_hue(0.0, 0.0, 1.0), WithinAbs(240.0, 1e-9));
    CHECK_THAT(*starbench::colour_hue(0.5, 0.0, 1.0), WithinAbs(270.0, 1e-9));
    CHECK_THAT(*starbench::colour_hue(1.0, 0.0, 0.01), WithinAbs(359.5013, 1e-4));
    CHECK_FALSE(starbench::colour_hue(0.3, 0.3, 0.3).has_value());
    CHECK_FALSE(starbench::colour_hue(not_a_number, 0.3, 0.3).has_value());

    ParameterSet set = colour_ranges().default_parameters();
    CHECK_FALSE(starbench::colour_range_changed(set, 0));
    set.set("orange_softness", 10.0);
    CHECK(starbench::colour_range_changed(set, 1));
    CHECK_FALSE(starbench::colour_range_changed(set, 0));
    set.set("free_end", 10.0);
    CHECK(starbench::colour_range_changed(set, 8));
    // The change at a hue: the mix of the two ranges' settings.
    set = colour_ranges().default_parameters();
    set.set("cyan_hue_shift", 20.0);
    set.set("cyan_saturation", 50.0);
    set.set("cyan_lightness", -50.0);
    const starbench::ColourRangeChange at_cyan = starbench::colour_range_change(set, 180.0);
    CHECK(at_cyan.hue_shift == 20.0);
    CHECK(at_cyan.chroma == 1.5);
    CHECK(at_cyan.lightness == 0.5);
    const starbench::ColourRangeChange at_green = starbench::colour_range_change(set, 120.0);
    CHECK(at_green.hue_shift == 0.0);
    CHECK(at_green.chroma == 1.0);
    // The pick: the range that takes the hue most.
    CHECK(starbench::colour_range_at(set, 10.0) == 0);
    CHECK(starbench::colour_range_at(set, 20.0) == 1);
    CHECK(starbench::colour_range_at(set, 200.0) == 4);
    CHECK(starbench::colour_range_at(set, 340.0) == 0);
}
