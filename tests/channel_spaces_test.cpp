// SPDX-License-Identifier: GPL-3.0-or-later

// Combining channels from, and splitting them into, the components of a colour space (HSV, HSI,
// CIE XYZ, L*a*b*, L*c*h*; starbench/channels.h).

#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ChannelMix;
using starbench::ChannelSource;
using starbench::ColourSpace;
using starbench::Image;

namespace {

using Triple = std::array<double, 3>;

constexpr std::array all_spaces{ColourSpace::rgb, ColourSpace::hsv, ColourSpace::hsi,
                                ColourSpace::xyz, ColourSpace::lab, ColourSpace::lch};
constexpr std::array other_spaces{ColourSpace::hsv, ColourSpace::hsi, ColourSpace::xyz,
                                  ColourSpace::lab, ColourSpace::lch};

starbench::ExecutionContext threads(unsigned count) {
    starbench::ExecutionContext context;
    context.thread_limit = count;
    return context;
}

/// The components of one pixel in a space, through split_channels.
Triple split_pixel(ColourSpace space, const Triple& rgb) {
    Image colour(1, 1, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        colour.at(0, 0, c) = static_cast<float>(rgb[c]);
    }
    const std::vector<Image> parts = starbench::split_channels(colour, "pixel", space);
    return {parts[0].at(0, 0), parts[1].at(0, 0), parts[2].at(0, 0)};
}

/// The colour of one pixel's components in a space, through combine_channels.
Triple combine_pixel(ColourSpace space, const Triple& components) {
    std::array<Image, 3> planes{Image(1, 1, 1), Image(1, 1, 1), Image(1, 1, 1)};
    for (std::size_t c = 0; c < 3; ++c) {
        planes[c].at(0, 0) = static_cast<float>(components[c]);
    }
    const std::vector<ChannelSource> sources{
        {&planes[0], "first"}, {&planes[1], "second"}, {&planes[2], "third"}};
    const Image result =
        starbench::combine_channels(sources, starbench::plain_channel_mix(), space);
    return {result.at(0, 0, 0), result.at(0, 0, 1), result.at(0, 0, 2)};
}

bool near(const Triple& actual, const Triple& expected, double tolerance) {
    for (std::size_t c = 0; c < 3; ++c) {
        if (!(std::abs(actual[c] - expected[c]) <= tolerance)) {
            return false;
        }
    }
    return true;
}

// --- By hand, from the publications -------------------------------------------------------------

/// The sRGB transfer function of IEC 61966-2-1, encoded to linear.
double decode(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }

/// X / Xn, Y / Yn, Z / Zn with the matrix of IEC 61966-2-1 and its row sums as the white.
Triple xyz_by_hand(const Triple& rgb) {
    const double r = decode(rgb[0]);
    const double g = decode(rgb[1]);
    const double b = decode(rgb[2]);
    return {(0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.9505, 0.2126 * r + 0.7152 * g + 0.0722 * b,
            (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.0890};
}

/// L*, a*, b* of CIE 15:2004, 8.2.1.
Triple lab_by_hand(const Triple& rgb) {
    const auto f = [](double t) {
        constexpr double delta = 6.0 / 29.0;
        return t > delta * delta * delta ? std::cbrt(t) : t / (3.0 * delta * delta) + 4.0 / 29.0;
    };
    const Triple xyz = xyz_by_hand(rgb);
    return {116.0 * f(xyz[1]) - 16.0, 500.0 * (f(xyz[0]) - f(xyz[1])),
            200.0 * (f(xyz[1]) - f(xyz[2]))};
}

/// The hue of Gonzalez and Woods with their arccos, in turns.
double hsi_hue_by_hand(double r, double g, double b) {
    const double theta =
        std::acos(0.5 * ((r - g) + (r - b)) / std::sqrt((r - g) * (r - g) + (r - b) * (g - b)));
    const double degrees =
        b <= g ? theta * 180.0 / std::numbers::pi : 360.0 - theta * 180.0 / std::numbers::pi;
    return degrees / 360.0;
}

/// One colour of the hand table and its components in each space.
struct Known {
    const char* name;
    Triple rgb;
    Triple hsv;
    Triple hsi;
};

/// The colours: primaries, a grey, a dark saturated colour, white and black. A grey has the hue
/// 0 by convention. The dark colour (0.25, 0.125, 0.5): V = 0.5, S = 0.375 / 0.5, hexcone hue
/// 4 + (0.25 - 0.125) / 0.375 sixths; I = 0.875 / 3, S = 1 - 0.125 / I = 4 / 7.
std::vector<Known> known_colours() {
    return {
        {"red", {1, 0, 0}, {0, 1, 1}, {0, 1, 1.0 / 3.0}},
        {"green", {0, 1, 0}, {1.0 / 3.0, 1, 1}, {1.0 / 3.0, 1, 1.0 / 3.0}},
        {"blue", {0, 0, 1}, {2.0 / 3.0, 1, 1}, {2.0 / 3.0, 1, 1.0 / 3.0}},
        {"grey", {0.375, 0.375, 0.375}, {0, 0, 0.375}, {0, 0, 0.375}},
        {"dark violet",
         {0.25, 0.125, 0.5},
         {13.0 / 18.0, 0.75, 0.5},
         {hsi_hue_by_hand(0.25, 0.125, 0.5), 4.0 / 7.0, 0.875 / 3.0}},
        {"white", {1, 1, 1}, {0, 0, 1}, {0, 0, 1}},
        {"black", {0, 0, 0}, {0, 0, 0}, {0, 0, 0}},
    };
}

/// The components of a colour in a space, by hand.
Triple by_hand(ColourSpace space, const Known& colour) {
    switch (space) {
    case ColourSpace::hsv:
        return colour.hsv;
    case ColourSpace::hsi:
        return colour.hsi;
    case ColourSpace::xyz:
        return xyz_by_hand(colour.rgb);
    case ColourSpace::lab: {
        const Triple lab = lab_by_hand(colour.rgb);
        return {lab[0] / 100.0, 0.5 + lab[1] / 256.0, 0.5 + lab[2] / 256.0};
    }
    case ColourSpace::lch: {
        const Triple lab = lab_by_hand(colour.rgb);
        const double chroma = std::hypot(lab[1], lab[2]);
        double hue = chroma == 0.0 ? 0.0 : std::atan2(lab[2], lab[1]) / (2.0 * std::numbers::pi);
        if (hue < 0.0) {
            hue += 1.0;
        }
        return {lab[0] / 100.0, chroma / 200.0, hue};
    }
    case ColourSpace::rgb:
        break;
    }
    return colour.rgb;
}

/// How far a colour comes back from its components as float samples. HSV and HSI are good to a
/// few units in the last place of a float near 1 (6e-8). In XYZ, L*a*b* and L*c*h* the rounding
/// of the components moves a linear sample by up to about 2e-7 through the inverse matrix, which
/// the sRGB encoding multiplies by up to 12.92 near black.
double round_trip_tolerance(ColourSpace space) {
    return space == ColourSpace::hsv || space == ColourSpace::hsi ? 5e-7 : 5e-6;
}

} // namespace

TEST_CASE("channel spaces: the table of spaces and components", "[channels][colour_spaces]") {
    REQUIRE(starbench::colour_spaces().size() == all_spaces.size());
    for (std::size_t i = 0; i < all_spaces.size(); ++i) {
        const starbench::ColourSpaceInfo& info = starbench::colour_spaces()[i];
        CHECK(info.space == all_spaces[i]);
        CHECK(&starbench::colour_space_info(info.space) == &info);
        CHECK(starbench::colour_space_from_identifier(info.identifier) == info.space);
        for (const starbench::ColourComponentInfo& component : info.components) {
            CHECK_FALSE(component.identifier.empty());
            CHECK_FALSE(component.label.empty());
            CHECK_FALSE(component.suffix.empty());
            CHECK_FALSE(component.range.empty());
        }
    }
    CHECK_FALSE(starbench::colour_space_from_identifier("cmyk").has_value());
    const auto& rgb = starbench::colour_space_info(ColourSpace::rgb);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(rgb.components[c].identifier == starbench::colour_channel_name(c));
        CHECK(rgb.components[c].suffix == starbench::colour_channel_suffix(c));
    }
    const auto& hsv = starbench::colour_space_info(ColourSpace::hsv);
    CHECK(hsv.identifier == "hsv");
    CHECK(hsv.components[0].identifier == "hue");
    CHECK(hsv.components[1].identifier == "saturation");
    CHECK(hsv.components[2].identifier == "value");
    CHECK(hsv.components[2].suffix == "V");
    CHECK(starbench::colour_space_info(ColourSpace::hsi).components[2].identifier == "intensity");
    CHECK(starbench::colour_space_info(ColourSpace::lab).components[1].label == "a*");
    CHECK(starbench::colour_space_info(ColourSpace::lch).components[2].suffix == "h");
    // Where a component is the lightness itself, a separate lightness makes no sense.
    CHECK_FALSE(rgb.lightness_component.has_value());
    CHECK_FALSE(hsv.lightness_component.has_value());
    CHECK_FALSE(starbench::colour_space_info(ColourSpace::hsi).lightness_component.has_value());
    CHECK(starbench::colour_space_info(ColourSpace::xyz).lightness_component == 1);
    CHECK(starbench::colour_space_info(ColourSpace::lab).lightness_component == 0);
    CHECK(starbench::colour_space_info(ColourSpace::lch).lightness_component == 0);
}

TEST_CASE("channel spaces: components of known colours, both ways", "[channels][colour_spaces]") {
    for (const ColourSpace space : other_spaces) {
        for (const Known& colour : known_colours()) {
            CAPTURE(starbench::colour_space_info(space).identifier, colour.name);
            const Triple expected = by_hand(space, colour);
            const Triple split = split_pixel(space, colour.rgb);
            CAPTURE(split, expected);
            // A float sample from 0 to 1 is good to 6e-8; the hand formulas to about 1e-15.
            CHECK(near(split, expected, 2e-7));
            // And back from the components given as float samples.
            const Triple combined = combine_pixel(space, expected);
            CAPTURE(combined);
            CHECK(near(combined, colour.rgb, round_trip_tolerance(space)));
        }
    }
    // The published CIE L*a*b* of the sRGB primaries (D65), to two decimals; the white of the
    // matrix differs from the CIE D65 white in the fifth digit.
    const auto lab = [](const Triple& rgb) {
        const Triple components = split_pixel(ColourSpace::lab, rgb);
        return Triple{components[0] * 100.0, (components[1] - 0.5) * 256.0,
                      (components[2] - 0.5) * 256.0};
    };
    CHECK(near(lab({1, 0, 0}), {53.24, 80.09, 67.20}, 0.05));
    CHECK(near(lab({0, 1, 0}), {87.73, -86.18, 83.18}, 0.05));
    CHECK(near(lab({0, 0, 1}), {32.30, 79.19, -107.86}, 0.05));
    // Exact where the arithmetic allows it: the grey of a hexcone, the white of XYZ, a* of a grey.
    CHECK(split_pixel(ColourSpace::hsv, {0.375, 0.375, 0.375}) == Triple{0.0, 0.0, 0.375});
    CHECK(split_pixel(ColourSpace::xyz, {1, 1, 1}) == Triple{1.0, 1.0, 1.0});
    const Triple grey_lab = split_pixel(ColourSpace::lab, {0.375, 0.375, 0.375});
    CHECK(grey_lab[1] == 0.5);
    CHECK(grey_lab[2] == 0.5);
    const Triple grey_lch = split_pixel(ColourSpace::lch, {0.375, 0.375, 0.375});
    CHECK(grey_lch[1] == 0.0);
    CHECK(grey_lch[2] == 0.0);
    CHECK(combine_pixel(ColourSpace::hsv, {0.7, 0.0, 0.375}) == Triple{0.375, 0.375, 0.375});
    CHECK(combine_pixel(ColourSpace::hsi, {0.7, 0.0, 0.375}) == Triple{0.375, 0.375, 0.375});
}

TEST_CASE("channel spaces: a hue is taken modulo a full turn", "[channels][colour_spaces]") {
    for (const ColourSpace space : {ColourSpace::hsv, ColourSpace::hsi, ColourSpace::lch}) {
        const std::size_t hue = space == ColourSpace::lch ? 2 : 0;
        Triple components =
            space == ColourSpace::lch ? Triple{0.6, 0.3, 0.25} : Triple{0.25, 0.8, 0.6};
        const Triple quarter = combine_pixel(space, components);
        components[hue] = 1.25;
        CHECK(combine_pixel(space, components) == quarter);
        components[hue] = -0.75;
        CHECK(combine_pixel(space, components) == quarter);
        // A split hue is below 1.
        for (const Triple& rgb : {Triple{1.0, 0.0, 1e-7}, Triple{0.5, 0.1, 0.10000001}}) {
            const double split_hue = split_pixel(space, rgb)[hue];
            CHECK(split_hue >= 0.0);
            CHECK(split_hue < 1.0);
        }
    }
}

TEST_CASE("channel spaces: colours outside the range lose saturation, not luminance",
          "[channels][colour_spaces]") {
    const auto luminance = [](const Triple& rgb) {
        return 0.2126 * decode(rgb[0]) + 0.7152 * decode(rgb[1]) + 0.0722 * decode(rgb[2]);
    };
    // HSI: hue 0, saturation 1 at intensity 0.5 asks for red 1.5, green and blue 0. The colour
    // keeps the luminance of (1.5, 0, 0) and its hue, with red on the limit.
    const Triple hsi = combine_pixel(ColourSpace::hsi, {0.0, 1.0, 0.5});
    CHECK(std::abs(hsi[0] - 1.0) < 1e-6);
    CHECK(hsi[1] == hsi[2]);
    CHECK(hsi[1] > 0.0);
    CHECK(std::abs(luminance(hsi) - 0.2126 * std::pow((1.5 + 0.055) / 1.055, 2.4)) < 1e-6);

    // L*a*b*: a* = 128 at L* = 50 lies outside sRGB. L* stays, a channel is on a limit.
    const Triple lab = combine_pixel(ColourSpace::lab, {0.5, 1.0, 0.5});
    for (const double sample : lab) {
        CHECK(sample >= 0.0);
        CHECK(sample <= 1.0);
    }
    CHECK((std::min({lab[0], lab[1], lab[2]}) < 1e-6 ||
           std::max({lab[0], lab[1], lab[2]}) > 1.0 - 1e-6));
    const double y = std::pow((50.0 + 16.0) / 116.0, 3.0);
    CHECK(std::abs(luminance(lab) - y) < 1e-6);
    CHECK(lab[0] > lab[1]); // still reddish

    // A luminance above white is not cut: it gives the grey of that luminance.
    const Triple bright = combine_pixel(ColourSpace::xyz, {1.3, 1.2, 1.1});
    CHECK(bright[0] == bright[1]);
    CHECK(bright[1] == bright[2]);
    CHECK(std::abs(decode(bright[0]) - 1.2) < 1e-6);
    // Inside the range, HSV gives the hexcone's samples.
    CHECK(near(combine_pixel(ColourSpace::hsv, {0.0, 0.5, 0.8}), {0.8, 0.4, 0.4}, 1e-7));
}

TEST_CASE("channel spaces: split and combine give an image back within rounding",
          "[channels][colour_spaces]") {
    Image colour(256, 160, 3);
    std::mt19937 generator(5);
    std::uniform_real_distribution<float> distribution(0.0F, 1.0F);
    for (float& sample : colour.samples()) {
        sample = distribution(generator);
    }
    // Primaries, greys, black and white, and dark and nearly grey colours as well.
    const std::vector<Triple> corners{{1, 0, 0},
                                      {0, 1, 0},
                                      {0, 0, 1},
                                      {1, 1, 0},
                                      {0, 1, 1},
                                      {1, 0, 1},
                                      {1, 1, 1},
                                      {0, 0, 0},
                                      {0.5, 0.5, 0.5},
                                      {1e-4, 0, 2e-4},
                                      {0.5, 0.5, 0.5000001}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            colour.at(i, 0, c) = static_cast<float>(corners[i][c]);
        }
    }
    for (const ColourSpace space : all_spaces) {
        CAPTURE(starbench::colour_space_info(space).identifier);
        const std::vector<Image> parts = starbench::split_channels(colour, "M1", space);
        REQUIRE(parts.size() == 3);
        const std::vector<ChannelSource> sources{
            {&parts[0], "first"}, {&parts[1], "second"}, {&parts[2], "third"}};
        const Image back =
            starbench::combine_channels(sources, starbench::plain_channel_mix(), space);
        double worst = 0.0;
        for (std::size_t i = 0; i < colour.sample_count(); ++i) {
            worst = std::max(
                worst, static_cast<double>(std::abs(back.samples()[i] - colour.samples()[i])));
        }
        CAPTURE(worst);
        // RGB is exact. Measured worst: HSV 1.8e-7, HSI 2.4e-7, XYZ 1.4e-6, L*a*b* 1.1e-6,
        // L*c*h* 2.6e-6, each on a dark channel of a bright colour.
        CHECK(worst <= (space == ColourSpace::rgb ? 0.0 : round_trip_tolerance(space)));
        for (const Image& part : parts) {
            for (const float sample : part.samples()) {
                CHECK((sample >= 0.0F && sample <= 1.0F));
            }
        }
    }
}

TEST_CASE("channel spaces: RGB is the combination and the split without a space",
          "[channels][colour_spaces]") {
    Image colour = starbench::test::varied_image(97, 61, 3, 9);
    starbench::test::add_special_values(colour, 4);
    const std::vector<Image> plain = starbench::split_channels(colour, "M1");
    const std::vector<Image> rgb = starbench::split_channels(colour, "M1", ColourSpace::rgb);
    REQUIRE(rgb.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(starbench::test::identical(plain[c], rgb[c]));
    }
    const std::vector<ChannelSource> sources{{&plain[0], "a"}, {&plain[1], "b"}, {&plain[2], "c"}};
    ChannelMix mix;
    mix.weights = {std::vector<double>{0.5, 0.25, 0.25}, std::vector<double>{0.0, 1.0, -0.3},
                   std::vector<double>{0.1, 0.0, 0.9}};
    CHECK(starbench::test::identical(starbench::combine_channels(sources, mix),
                                     starbench::combine_channels(sources, mix, ColourSpace::rgb)));
    CHECK(starbench::channel_combination_problem(sources, mix, ColourSpace::rgb).empty());
}

TEST_CASE("channel spaces: mixes and presets are refused outside RGB",
          "[channels][colour_spaces]") {
    const Image a(4, 3, 1);
    const Image b(4, 3, 1);
    const Image c(4, 3, 1);
    const std::vector<ChannelSource> sources{{&a, "a.fits"}, {&b, "b.fits"}, {&c, "c.fits"}};
    ChannelMix two = starbench::plain_channel_mix();
    two.weights[0] = {1.0, 1.0, 0.0};
    CHECK(starbench::channel_combination_problem(sources, two, ColourSpace::rgb).empty());
    CHECK(starbench::channel_combination_problem(sources, two, ColourSpace::hsv) ==
          "Hue takes 2 images, but in HSV each component takes one image with the weight 1; "
          "weights and presets mix images in RGB only.");
    CHECK_THROWS_AS(starbench::combine_channels(sources, two, ColourSpace::hsv),
                    starbench::ParameterError);

    ChannelMix half = starbench::plain_channel_mix();
    half.weights[1][1] = 0.5;
    CHECK(starbench::channel_combination_problem(sources, half, ColourSpace::lab) ==
          "'b.fits' has the weight 0.5 in a*, but in CIE L*a*b* each component takes one image "
          "with the weight 1; weights and presets mix images in RGB only.");

    ChannelMix none = starbench::plain_channel_mix();
    none.weights[2] = {0.0, 0.0, 0.0};
    CHECK(starbench::channel_combination_problem(sources, none, ColourSpace::lch) ==
          "No image is chosen for h*: each component of CIE L*c*h* takes one image.");
    CHECK_THAT(starbench::channel_combination_problem(sources, none),
               ContainsSubstring("No image contributes to blue"));

    // A preset's mix: half H-alpha and half O III in green is no component of HSI.
    const ChannelMix hoo = starbench::preset_channel_mix(
        *starbench::find_channel_preset("h_ho_o"),
        std::vector{starbench::ChannelFilter::h_alpha, starbench::ChannelFilter::o_iii});
    const std::vector<ChannelSource> narrow{{&a, "Ha"}, {&b, "OIII"}};
    CHECK_THAT(starbench::channel_combination_problem(narrow, hoo, ColourSpace::hsi),
               ContainsSubstring("Saturation takes 2 images"));

    // The same source may be two components; sources problems come first.
    ChannelMix same = starbench::plain_channel_mix();
    same.weights[0] = {0.0, 1.0, 0.0};
    same.weights[1] = {0.0, 1.0, 0.0};
    same.weights[2] = {0.0, 0.0, 1.0};
    CHECK(starbench::channel_combination_problem(sources, same, ColourSpace::xyz).empty());
    const Image small(3, 3, 1);
    const std::vector<ChannelSource> sizes{{&a, "a.fits"}, {&small, "small.fits"}, {&c, "c"}};
    CHECK_THAT(starbench::channel_combination_problem(sizes, two, ColourSpace::hsv),
               ContainsSubstring("'small.fits' is 3 x 3 pixels"));
    CHECK_THROWS_WITH(starbench::split_channels(a, "mono", ColourSpace::hsv),
                      ContainsSubstring("'mono' has 1 channel; a colour image has three"));
}

TEST_CASE("channel spaces: headers of combined and split images", "[channels][colour_spaces]") {
    Image colour(5, 4, 3);
    colour.metadata().keywords.push_back({"OBJECT", std::string("M1"), ""});
    colour.metadata().icc_profile = {std::byte{1}};
    const std::vector<Image> parts = starbench::split_channels(colour, "M1", ColourSpace::hsv);
    std::vector<std::string> last;
    for (const Image& part : parts) {
        CHECK(part.metadata().icc_profile.empty());
        CHECK(part.metadata().keywords.front().name == "OBJECT");
        last.push_back(part.metadata().keywords.back().comment);
    }
    CHECK(last == std::vector<std::string>{"Starbench split_channels: Hue of M1 in HSV",
                                           "Starbench split_channels: Saturation of M1 in HSV",
                                           "Starbench split_channels: Value of M1 in HSV"});
    const std::vector<ChannelSource> sources{
        {&parts[0], "M1_H"}, {&parts[1], "M1_S"}, {&parts[2], "M1_V"}};
    const Image back =
        starbench::combine_channels(sources, starbench::plain_channel_mix(), ColourSpace::hsv);
    std::vector<std::string> history;
    for (const auto& keyword : back.metadata().keywords) {
        if (keyword.name == "HISTORY") {
            history.push_back(keyword.comment);
        }
    }
    REQUIRE(history.size() >= 4);
    CHECK(history[history.size() - 4] ==
          "Starbench combine_channels: a colour image from 3 images as the components of HSV");
    CHECK(history[history.size() - 3] == "Hue = 1 x M1_H");
    CHECK(history[history.size() - 1] == "Value = 1 x M1_V");
}

TEST_CASE("channel spaces: pixels without a value", "[channels][colour_spaces]") {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float infinity = std::numeric_limits<float>::infinity();
    for (const ColourSpace space : other_spaces) {
        CAPTURE(starbench::colour_space_info(space).identifier);
        Image colour(4, 1, 3);
        for (float& sample : colour.samples()) {
            sample = 0.3F;
        }
        colour.at(0, 0, 0) = nan;
        colour.at(1, 0, 1) = infinity;
        colour.at(2, 0, 2) = -infinity;
        const std::vector<Image> parts = starbench::split_channels(colour, "c", space);
        for (std::size_t x = 0; x < 3; ++x) {
            for (const Image& part : parts) {
                CHECK(std::isnan(part.at(x, 0)));
            }
        }
        for (const Image& part : parts) {
            CHECK(std::isfinite(part.at(3, 0)));
        }
        // A component without a value makes the whole pixel NaN.
        std::vector<Image> components = parts;
        components[0].at(3, 0) = 0.2F;
        components[1].at(0, 0) = 0.2F;
        components[2].at(0, 0) = 0.2F;
        components[1].at(1, 0) = 0.2F;
        components[2].at(2, 0) = infinity;
        const std::vector<ChannelSource> sources{
            {&components[0], "a"}, {&components[1], "b"}, {&components[2], "c"}};
        const Image result =
            starbench::combine_channels(sources, starbench::plain_channel_mix(), space);
        for (std::size_t x = 0; x < 3; ++x) {
            for (std::size_t c = 0; c < 3; ++c) {
                CHECK(std::isnan(result.at(x, 0, c)));
            }
        }
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::isfinite(result.at(3, 0, c)));
        }
    }
}

TEST_CASE("channel spaces: results do not depend on the number of threads",
          "[channels][colour_spaces]") {
    Image colour = starbench::test::varied_image(311, 257, 3, 43);
    starbench::test::add_special_values(colour, 6);
    for (const ColourSpace space : other_spaces) {
        CAPTURE(starbench::colour_space_info(space).identifier);
        const std::vector<Image> one = starbench::split_channels(colour, "c", space, threads(1));
        const std::vector<Image> many = starbench::split_channels(colour, "c", space, threads(8));
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(starbench::test::identical(one[c], many[c]));
        }
        // The components of varied samples, outside 0 to 1 too, combined back.
        const std::vector<ChannelSource> sources{{&one[0], "a"}, {&one[1], "b"}, {&one[2], "c"}};
        CHECK(starbench::test::identical(
            starbench::combine_channels(sources, starbench::plain_channel_mix(), space, threads(1)),
            starbench::combine_channels(sources, starbench::plain_channel_mix(), space,
                                        threads(7))));
    }
}

TEST_CASE("channel spaces: a cancelled split or combination throws", "[channels][colour_spaces]") {
    const Image colour(300, 300, 3);
    const Image a(300, 300, 1);
    const std::vector<ChannelSource> sources{{&a, "a"}, {&a, "b"}, {&a, "c"}};
    std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::split_channels(colour, "c", ColourSpace::lab, context),
                    starbench::ProcessCancelled);
    CHECK_THROWS_AS(starbench::combine_channels(sources, starbench::plain_channel_mix(),
                                                ColourSpace::hsv, context),
                    starbench::ProcessCancelled);
}
