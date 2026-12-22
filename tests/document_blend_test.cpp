// SPDX-License-Identifier: GPL-3.0-or-later

// Blend modes of layers: every mode against values computed by hand, the defining properties of
// the modes (neutral layers, symmetry, the contrast modes from their halves), exactness at weights
// 0 and 1, opacity and masks, samples outside 0 to 1, the poles of the dodge and burn, NaN and
// infinities, hue, saturation, colour and luminosity, the history step that sets a mode, and what
// the render cache computes again.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::BlendMode;
using starbench::BlendModeGroup;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LayerId;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::blends_whole_pixels;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_blend;
using starbench::test::reference_colour_blend;
using starbench::test::reference_composite;
using starbench::test::reference_mix;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

std::uint32_t bits_of(float value) { return std::bit_cast<std::uint32_t>(value); }

float from_bits(std::uint32_t bits) { return std::bit_cast<float>(bits); }

constexpr float nan_value = std::numeric_limits<float>::quiet_NaN();
constexpr float infinity = std::numeric_limits<float>::infinity();

/// Whether the samples of two images are bit-identical (metadata is not compared).
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// A single-row image with the given samples in each channel.
Image row(const std::vector<std::array<float, 3>>& pixels, std::size_t channels) {
    Image image(pixels.size(), 1, channels);
    for (std::size_t x = 0; x < pixels.size(); ++x) {
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(x, 0, c) = pixels[x][c];
        }
    }
    return image;
}

/// A mono single-row image.
Image mono_row(const std::vector<float>& samples) {
    Image image(samples.size(), 1, 1);
    for (std::size_t x = 0; x < samples.size(); ++x) {
        image.at(x, 0) = samples[x];
    }
    return image;
}

/// The composite of a layer with a mode, opacity and mask over a bottom layer.
std::shared_ptr<const Image> blend_two(const Image& below, const Image& layer, BlendMode mode,
                                       double opacity = 1.0,
                                       const std::optional<Image>& mask = std::nullopt) {
    Document document(below);
    const LayerId top = document.add_pixel_layer(layer, "Layer", 1);
    document.set_layer_blend_mode(top, mode);
    document.set_layer_opacity(top, opacity);
    if (mask) {
        document.set_layer_mask(top, *mask);
    }
    return document.render();
}

/// The special values of the mixing test: NaN of both signs (one signalling), both infinities,
/// both zeros, the smallest subnormal, the largest floats, 1/2 and -1; and values outside 0 to 1.
constexpr std::array<std::uint32_t, 15> special_bits{
    0x7FC00000U, 0xFFC00001U, 0x7F800001U, 0x7F800000U, 0xFF800000U,
    0x00000000U, 0x80000000U, 0x00000001U, 0x7F7FFFFFU, 0xFF7FFFFFU,
    0x3F000000U, 0xBF800000U, 0x40000000U, 0x3E800000U, 0x3F400000U};

/// Random documents with layers of every kind and random modes, opacities and masks.
Document random_blend_document(std::size_t width, std::size_t height, std::size_t channels,
                               unsigned seed, const OffsetProcess& offset) {
    std::mt19937 generator(seed);
    const auto chance = [&](int percent) {
        return std::uniform_int_distribution<int>(0, 99)(generator) < percent;
    };
    const auto modes = starbench::all_blend_modes();
    const auto special_image = [&](unsigned image_seed) {
        Image image = varied_image(width, height, channels, image_seed);
        starbench::test::add_special_values(image, image_seed);
        return image;
    };
    Document document(special_image(seed));
    const std::size_t layers = std::uniform_int_distribution<std::size_t>(1, 5)(generator);
    for (std::size_t i = 0; i < layers; ++i) {
        const std::size_t position =
            std::uniform_int_distribution<std::size_t>(0, document.layer_count())(generator);
        const LayerId id =
            chance(60)
                ? document.add_pixel_layer(special_image(seed * 31U + static_cast<unsigned>(i)),
                                           "Pixel", position)
                : document.add_adjustment_layer(offset, offset.with_offset(0.375), "Offset",
                                                position);
        document.set_layer_blend_mode(
            id, modes[std::uniform_int_distribution<std::size_t>(0, modes.size() - 1)(generator)]);
        if (chance(15)) {
            document.set_layer_visible(id, false);
        }
        if (chance(50)) {
            const std::array<double, 4> opacities{
                0.0, 1.0, 0.5, std::uniform_real_distribution<double>(0.0, 1.0)(generator)};
            document.set_layer_opacity(
                id, opacities[std::uniform_int_distribution<std::size_t>(0, 3)(generator)]);
        }
        if (chance(40)) {
            document.set_layer_mask(
                id, weight_image(width, height, seed + 100U + static_cast<unsigned>(i)));
        }
    }
    return document;
}

/// Hue, saturation, colour and luminosity as the specification states them, with its procedures
/// for setting a saturation and a luminance and clipping into 0 to 1 (and the luminance weights
/// of BT.709): for pixels with samples from 0 to 1, which the engine must blend alike.
std::array<double, 3> specification_colour_blend(BlendMode mode, const std::array<double, 3>& b,
                                                 const std::array<double, 3>& s) {
    const auto lum = [](const std::array<double, 3>& c) {
        return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
    };
    const auto clip_color = [&](std::array<double, 3> c) {
        const double l = lum(c);
        const double n = std::min({c[0], c[1], c[2]});
        const double x = std::max({c[0], c[1], c[2]});
        if (n < 0.0) {
            for (double& v : c) {
                v = l + (v - l) * l / (l - n);
            }
        }
        if (x > 1.0) {
            for (double& v : c) {
                v = l + (v - l) * (1.0 - l) / (x - l);
            }
        }
        return c;
    };
    const auto set_lum = [&](std::array<double, 3> c, double l) {
        const double d = l - lum(c);
        for (double& v : c) {
            v += d;
        }
        return clip_color(c);
    };
    // SetSat by the order of the channels: the largest becomes t, the smallest 0.
    const auto set_sat = [](std::array<double, 3> c, double t) {
        std::array<std::size_t, 3> order{0, 1, 2};
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t i, std::size_t j) { return c[i] < c[j]; });
        const double n = c[order[0]];
        const double x = c[order[2]];
        std::array<double, 3> r{};
        if (x > n) {
            r[order[1]] = (c[order[1]] - n) * t / (x - n);
            r[order[2]] = t;
        }
        return r;
    };
    const auto sat = [](const std::array<double, 3>& c) {
        return std::max({c[0], c[1], c[2]}) - std::min({c[0], c[1], c[2]});
    };
    switch (mode) {
    case BlendMode::hue:
        return set_lum(set_sat(s, sat(b)), lum(b));
    case BlendMode::saturation:
        return set_lum(set_sat(b, sat(s)), lum(b));
    case BlendMode::colour:
        return set_lum(s, lum(b));
    default:
        return set_lum(b, lum(s));
    }
}

/// The blended sample of a mode for one pair of samples, through a document of one pixel.
float blend_one(BlendMode mode, float below, float layer) {
    return blend_two(mono_row({below}), mono_row({layer}), mode)->at(0, 0);
}

} // namespace

// --- The modes ----------------------------------------------------------------------------------

TEST_CASE("blend modes have stable identifiers and names and are listed in groups",
          "[document][blend]") {
    const auto modes = starbench::all_blend_modes();
    REQUIRE(modes.size() == 23);
    CHECK(modes.front() == BlendMode::normal);
    struct Expected {
        BlendMode mode;
        const char* identifier;
        const char* name;
        BlendModeGroup group;
    };
    using enum BlendModeGroup;
    const std::vector<Expected> expected{
        {BlendMode::normal, "normal", "Normal", normal},
        {BlendMode::darken, "darken", "Darken", darkening},
        {BlendMode::multiply, "multiply", "Multiply", darkening},
        {BlendMode::colour_burn, "colour_burn", "Colour burn", darkening},
        {BlendMode::linear_burn, "linear_burn", "Linear burn", darkening},
        {BlendMode::lighten, "lighten", "Lighten", lightening},
        {BlendMode::screen, "screen", "Screen", lightening},
        {BlendMode::colour_dodge, "colour_dodge", "Colour dodge", lightening},
        {BlendMode::add, "add", "Add", lightening},
        {BlendMode::overlay, "overlay", "Overlay", contrast},
        {BlendMode::soft_light, "soft_light", "Soft light", contrast},
        {BlendMode::hard_light, "hard_light", "Hard light", contrast},
        {BlendMode::vivid_light, "vivid_light", "Vivid light", contrast},
        {BlendMode::linear_light, "linear_light", "Linear light", contrast},
        {BlendMode::pin_light, "pin_light", "Pin light", contrast},
        {BlendMode::difference, "difference", "Difference", difference},
        {BlendMode::exclusion, "exclusion", "Exclusion", difference},
        {BlendMode::subtract, "subtract", "Subtract", difference},
        {BlendMode::divide, "divide", "Divide", difference},
        {BlendMode::hue, "hue", "Hue", colour},
        {BlendMode::saturation, "saturation", "Saturation", colour},
        {BlendMode::colour, "colour", "Colour", colour},
        {BlendMode::luminosity, "luminosity", "Luminosity", colour},
    };
    REQUIRE(expected.size() == modes.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const Expected& e = expected[i];
        CAPTURE(i);
        CHECK(modes[i] == e.mode);
        CHECK(starbench::blend_mode_identifier(e.mode) == e.identifier);
        CHECK(starbench::blend_mode_name(e.mode) == e.name);
        CHECK(starbench::blend_mode_group(e.mode) == e.group);
        CHECK(starbench::find_blend_mode(e.identifier) == e.mode);
    }
    CHECK_FALSE(starbench::find_blend_mode("Normal").has_value());
    CHECK_FALSE(starbench::find_blend_mode("color").has_value());
    CHECK_FALSE(starbench::find_blend_mode("color_dodge").has_value());
    CHECK_FALSE(starbench::find_blend_mode("").has_value());
    const auto invalid = static_cast<BlendMode>(99);
    CHECK(starbench::blend_mode_identifier(invalid).empty());
    CHECK(starbench::blend_mode_name(invalid).empty());
    CHECK(starbench::blend_mode_group(invalid) == BlendModeGroup::normal);
}

TEST_CASE("every separable mode gives the values computed by hand", "[document][blend]") {
    // Pairs (below, layer), chosen so that every result is exact in binary: in range, with a
    // square root of soft light (0.5625 = 0.75^2), above 1 and below 0.
    const std::vector<float> below{0.25F, 0.75F, 0.5625F, 2.0F, -0.25F, 0.5F};
    const std::vector<float> layer{0.75F, 0.25F, 0.75F, 0.5F, 0.75F, 0.5F};
    const std::vector<std::pair<BlendMode, std::vector<float>>> expected{
        {BlendMode::normal, {0.75F, 0.25F, 0.75F, 0.5F, 0.75F, 0.5F}},
        {BlendMode::multiply, {0.1875F, 0.1875F, 0.421875F, 1.0F, -0.1875F, 0.25F}},
        // The screen of 2 and 1/2 is darker than 2: the formula is meant for 0 to 1.
        {BlendMode::screen, {0.8125F, 0.8125F, 0.890625F, 1.5F, 0.6875F, 0.75F}},
        {BlendMode::overlay, {0.375F, 0.625F, 0.78125F, 2.0F, -0.375F, 0.5F}},
        {BlendMode::soft_light, {0.375F, 0.65625F, 0.65625F, 2.0F, -1.125F, 0.5F}},
        {BlendMode::hard_light, {0.625F, 0.375F, 0.78125F, 2.0F, 0.375F, 0.5F}},
        {BlendMode::darken, {0.25F, 0.25F, 0.5625F, 0.5F, -0.25F, 0.5F}},
        {BlendMode::lighten, {0.75F, 0.75F, 0.75F, 2.0F, 0.75F, 0.5F}},
        {BlendMode::add, {1.0F, 1.0F, 1.3125F, 2.5F, 0.5F, 1.0F}},
        {BlendMode::subtract, {-0.5F, 0.5F, -0.1875F, 1.5F, -1.0F, 0.0F}},
        {BlendMode::divide, {0.25F / 0.75F, 3.0F, 0.75F, 4.0F, -0.25F / 0.75F, 1.0F}},
        {BlendMode::difference, {0.5F, 0.5F, 0.1875F, 1.5F, 1.0F, 0.0F}},
        {BlendMode::exclusion, {0.625F, 0.625F, 0.46875F, 0.5F, 0.875F, 0.5F}},
        {BlendMode::linear_burn, {0.0F, 0.0F, 0.3125F, 1.5F, -0.5F, 0.0F}},
        {BlendMode::linear_light, {0.75F, 0.25F, 1.0625F, 2.0F, 0.25F, 0.5F}},
        // Capped at the white of the sample below, 1, or 2 for the sample 2; the negative sample
        // below is its own black and stays.
        {BlendMode::colour_dodge, {1.0F, 1.0F, 1.0F, 2.0F, -0.25F, 1.0F}},
        {BlendMode::colour_burn, {0.0F, 0.0F, 0.3125F / 0.75F, 2.0F, -0.25F, 0.0F}},
        // Dodge with 2 s - 1 = 1/2 or burn with 2 s; at s = 1/2 the sample below stays.
        {BlendMode::vivid_light, {0.5F, 0.5F, 1.0F, 2.0F, -0.25F, 0.5F}},
        // Between 2 s - 1 and 2 s for samples below from 0 to 1, between 0 and 2 for 2 at
        // s = 1/2, and between 3/8 and 13/8 for -1/4 at s = 3/4.
        {BlendMode::pin_light, {0.5F, 0.5F, 0.5625F, 2.0F, 0.375F, 0.5F}},
        // A mono document: hue, saturation and colour keep what lies below, luminosity takes
        // the layer.
        {BlendMode::hue, below},
        {BlendMode::saturation, below},
        {BlendMode::colour, below},
        {BlendMode::luminosity, layer},
    };
    REQUIRE(expected.size() == starbench::all_blend_modes().size());
    for (const auto& [mode, values] : expected) {
        CAPTURE(starbench::blend_mode_identifier(mode));
        const auto result = blend_two(mono_row(below), mono_row(layer), mode);
        for (std::size_t x = 0; x < values.size(); ++x) {
            CAPTURE(x);
            CHECK(result->at(x, 0) == values[x]);
        }
    }
}

TEST_CASE("colour and luminosity give the values computed by hand", "[document][blend]") {
    const auto grey = [](float value) { return std::array<float, 3>{value, value, value}; };
    const std::array<float, 3> pink{0.6F, 0.4F, 0.4F};
    const std::array<float, 3> red{1.0F, 0.0F, 0.0F};
    const auto check_pixel = [](const Image& image, std::size_t x,
                                const std::array<double, 3>& expected) {
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(x, c);
            CHECK(image.at(x, 0, c) == Approx(expected[c]).margin(1e-6));
        }
    };

    // Colour: the hue of the layer with the luminance below.
    const std::vector<std::array<float, 3>> below{grey(0.5F), grey(0.1F), grey(0.9F), grey(0.9F),
                                                  grey(3.0F)};
    const std::vector<std::array<float, 3>> layer{
        pink, red, red, {1.5F, 0.0F, 0.0F}, {0.5F, 0.25F, 0.25F}};
    const auto colour = blend_two(row(below, 3), row(layer, 3), BlendMode::colour);
    // Luminance of pink 0.44252: every channel shifted by 0.05748, nothing to clip.
    check_pixel(*colour, 0, {0.65748, 0.45748, 0.45748});
    // Red at luminance 0.1 would need green and blue at -0.1126: moved towards the grey 0.1
    // until they are 0, which leaves red at 0.1 / 0.2126.
    check_pixel(*colour, 1, {0.1 / 0.2126, 0.0, 0.0});
    // Red at luminance 0.9 would need red at 1.6874: moved towards the grey 0.9 until red is 1.
    check_pixel(*colour, 2, {1.0, 0.9 - 0.2126 * 0.1 / 0.7874, 0.9 - 0.2126 * 0.1 / 0.7874});
    // A layer above 1 widens the range: red stops at 1.5, its own brightest value.
    check_pixel(*colour, 3, {1.5, 0.9 - 0.3189 * 0.6 / 1.1811, 0.9 - 0.3189 * 0.6 / 1.1811});
    // A luminance of 3 below (a bright core of linear data) is kept: the brightest sample of the
    // two pixels is 3, so the result is the grey 3.
    check_pixel(*colour, 4, {3.0, 3.0, 3.0});
    for (std::size_t x = 0; x < below.size(); ++x) {
        CAPTURE(x);
        const double luminance = 0.2126 * colour->at(x, 0, 0) + 0.7152 * colour->at(x, 0, 1) +
                                 0.0722 * colour->at(x, 0, 2);
        CHECK(luminance == Approx(below[x][0]).margin(1e-6));
    }

    // Luminosity: the hue below with the luminance of the layer, the same as colour with the
    // two pixels swapped.
    const auto luminosity = blend_two(row(layer, 3), row(below, 3), BlendMode::luminosity);
    for (std::size_t i = 0; i < colour->sample_count(); ++i) {
        CHECK(bits_of(luminosity->samples()[i]) == bits_of(colour->samples()[i]));
    }

    // A pixel with a NaN or infinite sample has no luminance: each channel as grey.
    const std::vector<std::array<float, 3>> holes_below{
        {nan_value, 0.5F, 0.5F}, grey(0.25F), {infinity, 0.5F, 0.5F}};
    const std::vector<std::array<float, 3>> holes_layer{pink, {0.2F, -infinity, 0.4F}, pink};
    const auto colour_holes =
        blend_two(row(holes_below, 3), row(holes_layer, 3), BlendMode::colour);
    const auto luminosity_holes =
        blend_two(row(holes_below, 3), row(holes_layer, 3), BlendMode::luminosity);
    for (std::size_t x = 0; x < holes_below.size(); ++x) {
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(x, c);
            CHECK(bits_of(colour_holes->at(x, 0, c)) == bits_of(holes_below[x][c]));
            CHECK(bits_of(luminosity_holes->at(x, 0, c)) == bits_of(holes_layer[x][c]));
        }
    }
}

TEST_CASE("for samples from 0 to 1, the colour modes are those of the specification",
          "[document][blend]") {
    const std::size_t width = 64;
    const std::size_t height = 32;
    std::mt19937 generator(7);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    Image below(width, height, 3);
    Image layer(width, height, 3);
    for (float& sample : below.samples()) {
        sample = unit(generator);
    }
    for (float& sample : layer.samples()) {
        // Saturated colours too, which need clipping on both sides.
        const float value = unit(generator);
        sample = value < 0.2F ? 0.0F : (value > 0.8F ? 1.0F : value);
    }
    for (const BlendMode mode :
         {BlendMode::hue, BlendMode::saturation, BlendMode::colour, BlendMode::luminosity}) {
        CAPTURE(starbench::blend_mode_identifier(mode));
        const auto result = blend_two(below, layer, mode);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const std::array<double, 3> b{below.at(x, y, 0), below.at(x, y, 1),
                                              below.at(x, y, 2)};
                const std::array<double, 3> s{layer.at(x, y, 0), layer.at(x, y, 1),
                                              layer.at(x, y, 2)};
                const std::array<double, 3> expected = specification_colour_blend(mode, b, s);
                for (std::size_t c = 0; c < 3; ++c) {
                    CAPTURE(x, y, c);
                    CHECK(result->at(x, y, c) == Approx(expected[c]).margin(1e-6));
                    CHECK(result->at(x, y, c) >= 0.0F);
                    CHECK(result->at(x, y, c) <= 1.0F);
                }
            }
        }
    }
}

TEST_CASE("NaN and infinities follow the documented rules", "[document][blend]") {
    const float payload = from_bits(0x7FC00123U);
    const float negative_nan = from_bits(0xFFC00001U);
    const float canonical = std::numeric_limits<float>::quiet_NaN();
    const float largest = std::numeric_limits<float>::max();
    struct Case {
        BlendMode mode;
        float below;
        float layer;
        float expected;
    };
    const std::vector<Case> cases{
        // NaN: the layer's if it is one, else the one below; normal takes the layer.
        {BlendMode::multiply, payload, 0.5F, payload},
        {BlendMode::screen, 0.5F, negative_nan, negative_nan},
        {BlendMode::add, payload, negative_nan, negative_nan},
        {BlendMode::darken, payload, 0.5F, payload},
        {BlendMode::lighten, 0.5F, payload, payload},
        {BlendMode::normal, payload, 0.5F, 0.5F},
        {BlendMode::colour, 0.5F, payload, 0.5F},
        {BlendMode::luminosity, payload, 0.5F, 0.5F},
        // Infinities by IEEE 754 arithmetic; undefined forms give the quiet NaN.
        {BlendMode::multiply, infinity, 0.0F, canonical},
        {BlendMode::multiply, infinity, -0.5F, -infinity},
        {BlendMode::add, infinity, 1.0F, infinity},
        {BlendMode::subtract, infinity, infinity, canonical},
        {BlendMode::difference, -infinity, 1.0F, infinity},
        {BlendMode::screen, infinity, 0.5F, canonical},
        {BlendMode::darken, infinity, 1.0F, 1.0F},
        {BlendMode::lighten, -infinity, 1.0F, 1.0F},
        // Beyond the range of floats the result becomes infinite.
        {BlendMode::add, largest, largest, infinity},
        {BlendMode::subtract, -largest, largest, -infinity},
        // Equal samples of opposite zeros: darken and lighten keep the one below.
        {BlendMode::darken, -0.0F, 0.0F, -0.0F},
        {BlendMode::lighten, 0.0F, -0.0F, 0.0F},
        // Divide: NaN as in every mode; by 0 an infinity of the sign of the quotient, 0 / 0 and
        // infinity / infinity NaN, by an infinity 0; a negative divisor turns the sign; beyond
        // the range of floats infinite, below it subnormal or 0.
        {BlendMode::divide, payload, 0.0F, payload},
        {BlendMode::divide, 0.5F, negative_nan, negative_nan},
        {BlendMode::divide, 0.5F, 0.0F, infinity},
        {BlendMode::divide, 0.5F, -0.0F, -infinity},
        {BlendMode::divide, -0.5F, 0.0F, -infinity},
        {BlendMode::divide, 0.0F, 0.0F, canonical},
        {BlendMode::divide, -0.0F, -0.0F, canonical},
        {BlendMode::divide, infinity, infinity, canonical},
        {BlendMode::divide, infinity, -2.0F, -infinity},
        {BlendMode::divide, 1.0F, infinity, 0.0F},
        {BlendMode::divide, 1.0F, -infinity, -0.0F},
        {BlendMode::divide, 0.0F, 0.5F, 0.0F},
        {BlendMode::divide, 0.0F, -0.5F, -0.0F},
        {BlendMode::divide, 0.75F, -0.5F, -1.5F},
        {BlendMode::divide, -0.75F, -0.5F, 1.5F},
        {BlendMode::divide, largest, 0.5F, infinity},
        {BlendMode::divide, 1.0F, from_bits(0x00000001U), infinity},
        {BlendMode::divide, from_bits(0x00000002U), 4.0F, 0.0F},
        {BlendMode::divide, from_bits(0x00000004U), 4.0F, from_bits(0x00000001U)},
    };
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        CAPTURE(i, starbench::blend_mode_identifier(c.mode));
        const auto result = blend_two(mono_row({c.below}), mono_row({c.layer}), c.mode);
        CHECK(bits_of(result->at(0, 0)) == bits_of(c.expected));
    }
}

TEST_CASE("the dodge and burn family stays finite beyond 0 to 1 and at its poles",
          "[document][blend]") {
    const float payload = from_bits(0x7FC00123U);
    const float negative_nan = from_bits(0xFFC00001U);
    const float canonical = std::numeric_limits<float>::quiet_NaN();
    const float largest = std::numeric_limits<float>::max();
    struct Case {
        BlendMode mode;
        float below;
        float layer;
        float expected;
    };
    const BlendMode dodge = BlendMode::colour_dodge;
    const BlendMode burn = BlendMode::colour_burn;
    const BlendMode vivid = BlendMode::vivid_light;
    const BlendMode pin = BlendMode::pin_light;
    const std::vector<Case> cases{
        // Colour dodge: black below stays black, also under white and beyond (the
        // specification's case for b = 0); white and beyond give the white of the sample below,
        // 1 or the sample itself above 1; samples above 1 are their own white and stay; a
        // negative sample is its own black and stays for layer samples from 0 up; a negative
        // layer sample darkens towards 0 by the formula.
        {dodge, 0.0F, 1.0F, 0.0F},
        {dodge, 0.0F, 3.0F, 0.0F},
        {dodge, -0.0F, 1.0F, -0.0F},
        {dodge, 0.5F, 1.0F, 1.0F},
        {dodge, 0.5F, 3.0F, 1.0F},
        {dodge, 2.0F, 1.0F, 2.0F},
        {dodge, 2.0F, 0.75F, 2.0F},
        {dodge, 0.25F, 0.5F, 0.5F},
        {dodge, 1.5F, 0.0F, 1.5F},
        {dodge, -0.5F, 0.75F, -0.5F},
        {dodge, -0.5F, 1.0F, -0.5F},
        {dodge, -0.5F, -1.0F, -0.25F},
        {dodge, 0.5F, -1.0F, 0.25F},
        // Colour burn, the mirror image: white below stays white, black and below give the black
        // of the sample below; samples above 1 stay for layer samples up to 1, and a layer
        // sample above 1 brightens towards 1 by the formula.
        {burn, 1.0F, 0.0F, 1.0F},
        {burn, 1.0F, -2.0F, 1.0F},
        {burn, -0.0F, 0.0F, 0.0F},
        {burn, 0.5F, 0.0F, 0.0F},
        {burn, 0.5F, -1.0F, 0.0F},
        {burn, -0.5F, 0.0F, -0.5F},
        {burn, 2.0F, 0.0F, 2.0F},
        {burn, 2.0F, 0.5F, 2.0F},
        {burn, 2.0F, 2.0F, 1.5F},
        {burn, 0.5F, 2.0F, 0.75F},
        {burn, 0.75F, 0.5F, 0.5F},
        {burn, -0.5F, 1.0F, -0.5F},
        {burn, 0.25F, 1.0F, 0.25F},
        // Vivid light: the poles of its halves at 0 and 1 and beyond them; 1/2 leaves any sample.
        {vivid, -0.0F, -1.0F, 0.0F},
        {vivid, 0.5F, 0.0F, 0.0F},
        {vivid, 0.5F, 1.0F, 1.0F},
        {vivid, 0.5F, -1.0F, 0.0F},
        {vivid, 0.5F, 2.0F, 1.0F},
        {vivid, 2.0F, 1.0F, 2.0F},
        {vivid, 2.0F, 0.0F, 2.0F},
        {vivid, 0.0F, 1.0F, 0.0F},
        {vivid, 1.0F, 0.0F, 1.0F},
        {vivid, 3.0F, 0.5F, 3.0F},
        {vivid, -1.0F, 0.5F, -1.0F},
        // Pin light: 1/2 leaves any sample; samples from 0 to 1 are kept between 2 s - 1 and 2 s.
        {pin, 3.0F, 0.5F, 3.0F},
        {pin, -1.0F, 0.5F, -1.0F},
        {pin, 3.0F, 1.0F, 3.0F},
        {pin, 3.0F, 0.0F, 0.0F},
        {pin, 0.25F, 1.5F, 2.0F},
        {pin, 0.25F, -0.5F, -1.0F},
        // The algebraic modes beyond 0 to 1.
        {BlendMode::linear_light, 3.0F, 0.5F, 3.0F},
        {BlendMode::linear_burn, 3.0F, 1.0F, 3.0F},
        {BlendMode::exclusion, 3.0F, 0.0F, 3.0F},
        {BlendMode::exclusion, 3.0F, 1.0F, -2.0F},
        // Infinities by IEEE 754 arithmetic; undefined forms give the quiet NaN.
        {dodge, infinity, 0.5F, infinity},
        {dodge, 0.5F, infinity, 1.0F},
        {dodge, 0.5F, -infinity, 0.0F},
        {dodge, infinity, -infinity, canonical},
        {burn, -infinity, 0.5F, -infinity},
        {burn, 0.5F, infinity, 1.0F},
        {burn, 0.5F, -infinity, 0.0F},
        {burn, -infinity, infinity, canonical},
        {pin, infinity, 0.5F, canonical},
        {BlendMode::exclusion, infinity, 0.5F, canonical},
        {BlendMode::linear_burn, infinity, 0.5F, infinity},
        {BlendMode::linear_light, -infinity, 1.0F, -infinity},
        // The largest floats: the dodge stays at the white of the sample below, the sum becomes
        // infinite.
        {dodge, largest, 0.5F, largest},
        {BlendMode::linear_light, largest, largest, infinity},
        // NaN: the layer's if it is one, else the one below; hue and saturation keep what lies
        // below in a mono document.
        {dodge, payload, 0.5F, payload},
        {vivid, 0.5F, negative_nan, negative_nan},
        {BlendMode::exclusion, payload, negative_nan, negative_nan},
        {BlendMode::hue, 0.5F, payload, 0.5F},
        {BlendMode::saturation, payload, 0.5F, payload},
    };
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        CAPTURE(i, starbench::blend_mode_identifier(c.mode), c.below, c.layer);
        CHECK(bits_of(blend_one(c.mode, c.below, c.layer)) == bits_of(c.expected));
    }
}

TEST_CASE("the separable modes have their defining properties", "[document][blend]") {
    std::mt19937 generator(11);
    std::uniform_real_distribution<float> wide(-3.0F, 5.0F);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    // Samples below: from 0 to 1, beyond, and a few that test rounding.
    std::vector<float> below{0.0F, 1.0F, 0.5F, 1e-30F, -1e-30F, 2.0F, -0.25F, 1e6F};
    std::vector<float> unit_below{0.0F, 1.0F, 0.5F, 1e-30F};
    while (below.size() < 600) {
        below.push_back(wide(generator));
        const float u = unit(generator);
        below.push_back(u);
        unit_below.push_back(u);
    }
    const auto rows = [&](BlendMode mode, const std::vector<float>& b,
                          const std::vector<float>& s) {
        const auto image = blend_two(mono_row(b), mono_row(s), mode);
        return std::vector<float>(image->samples().begin(), image->samples().end());
    };
    const auto constant = [](const std::vector<float>& like, float value) {
        return std::vector<float>(like.size(), value);
    };

    SECTION("a neutral layer leaves every sample below as it is") {
        const std::vector<std::pair<BlendMode, float>> neutral{
            {BlendMode::colour_dodge, 0.0F}, {BlendMode::colour_burn, 1.0F},
            {BlendMode::linear_burn, 1.0F},  {BlendMode::exclusion, 0.0F},
            {BlendMode::vivid_light, 0.5F},  {BlendMode::linear_light, 0.5F},
            {BlendMode::pin_light, 0.5F},    {BlendMode::multiply, 1.0F},
            {BlendMode::screen, 0.0F},       {BlendMode::add, 0.0F},
            {BlendMode::hard_light, 0.5F},   {BlendMode::soft_light, 0.5F},
        };
        for (const auto& [mode, value] : neutral) {
            CAPTURE(starbench::blend_mode_identifier(mode));
            const auto result = rows(mode, below, constant(below, value));
            for (std::size_t i = 0; i < below.size(); ++i) {
                CAPTURE(below[i]);
                CHECK(result[i] == below[i]);
            }
        }
    }

    // Layer samples of k / 64, so that 2 s and 2 s - 1 are exact.
    std::vector<float> b_pairs;
    std::vector<float> s_pairs;
    std::vector<float> unit_b_pairs;
    std::vector<float> unit_s_pairs;
    for (int k = -32; k <= 96; ++k) {
        for (std::size_t i = 0; i < 12; ++i) {
            b_pairs.push_back(below[(static_cast<std::size_t>(k + 32) * 12 + i) % below.size()]);
            s_pairs.push_back(static_cast<float>(k) / 64.0F);
            unit_b_pairs.push_back(
                unit_below[(static_cast<std::size_t>(k + 32) * 12 + i) % unit_below.size()]);
            unit_s_pairs.push_back(static_cast<float>(k) / 64.0F);
        }
    }
    const auto halves = [&](const std::vector<float>& b, const std::vector<float>& s,
                            BlendMode lower_half, BlendMode upper_half) {
        std::vector<float> doubled(s.size());
        std::vector<float> shifted(s.size());
        for (std::size_t i = 0; i < s.size(); ++i) {
            doubled[i] = 2.0F * s[i];
            shifted[i] = 2.0F * s[i] - 1.0F;
        }
        const auto low = rows(lower_half, b, doubled);
        const auto high = rows(upper_half, b, shifted);
        std::vector<float> result(s.size());
        for (std::size_t i = 0; i < s.size(); ++i) {
            result[i] = s[i] <= 0.5F ? low[i] : high[i];
        }
        return result;
    };
    const auto check_same = [](const std::vector<float>& a, const std::vector<float>& b,
                               const std::vector<float>& below_samples,
                               const std::vector<float>& layer_samples) {
        REQUIRE(a.size() == b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            CAPTURE(below_samples[i], layer_samples[i]);
            CHECK(bits_of(a[i]) == bits_of(b[i]));
        }
    };

    SECTION("the contrast modes are made of their halves") {
        // Linear light from linear burn and add, vivid light from colour burn and colour dodge,
        // for every sample below.
        check_same(rows(BlendMode::linear_light, b_pairs, s_pairs),
                   halves(b_pairs, s_pairs, BlendMode::linear_burn, BlendMode::add), b_pairs,
                   s_pairs);
        check_same(rows(BlendMode::vivid_light, b_pairs, s_pairs),
                   halves(b_pairs, s_pairs, BlendMode::colour_burn, BlendMode::colour_dodge),
                   b_pairs, s_pairs);
        // Pin light from darken and lighten, for samples below from 0 to 1.
        check_same(rows(BlendMode::pin_light, unit_b_pairs, unit_s_pairs),
                   halves(unit_b_pairs, unit_s_pairs, BlendMode::darken, BlendMode::lighten),
                   unit_b_pairs, unit_s_pairs);
        // Hard light is overlay with the two samples swapped.
        check_same(rows(BlendMode::hard_light, b_pairs, s_pairs),
                   rows(BlendMode::overlay, s_pairs, b_pairs), b_pairs, s_pairs);
    }

    std::vector<float> layer(below.size());
    std::vector<float> unit_layer(below.size());
    for (std::size_t i = 0; i < below.size(); ++i) {
        layer[i] = wide(generator);
        unit_layer[i] = unit(generator);
    }

    SECTION("exclusion is symmetric and is screen less multiply") {
        check_same(rows(BlendMode::exclusion, below, layer),
                   rows(BlendMode::exclusion, layer, below), below, layer);
        const auto exclusion = rows(BlendMode::exclusion, below, layer);
        const auto screen = rows(BlendMode::screen, below, layer);
        const auto multiply = rows(BlendMode::multiply, below, layer);
        for (std::size_t i = 0; i < below.size(); ++i) {
            CAPTURE(below[i], layer[i]);
            const double difference =
                static_cast<double>(screen[i]) - static_cast<double>(multiply[i]);
            CHECK(exclusion[i] ==
                  Approx(difference).margin(1e-6 * std::max(1.0, std::abs(difference)) * 8.0));
        }
    }

    SECTION("colour burn is colour dodge turned upside down") {
        std::vector<float> b(below.size());
        std::vector<float> s(below.size());
        std::vector<float> inverted_b(below.size());
        std::vector<float> inverted_s(below.size());
        for (std::size_t i = 0; i < below.size(); ++i) {
            // Samples from 0 to 1 that 1 - x keeps exact: multiples of 1/1024.
            b[i] = std::round(unit_below[i % unit_below.size()] * 1024.0F) / 1024.0F;
            s[i] = std::round(unit_layer[i] * 1024.0F) / 1024.0F;
            inverted_b[i] = 1.0F - b[i];
            inverted_s[i] = 1.0F - s[i];
        }
        const auto burnt = rows(BlendMode::colour_burn, b, s);
        const auto dodged = rows(BlendMode::colour_dodge, inverted_b, inverted_s);
        for (std::size_t i = 0; i < b.size(); ++i) {
            CAPTURE(b[i], s[i]);
            CHECK(burnt[i] == Approx(1.0 - static_cast<double>(dodged[i])).margin(1e-6));
        }
    }

    SECTION("dodge and burn stay between the black and white of the sample below") {
        for (const BlendMode mode :
             {BlendMode::colour_dodge, BlendMode::colour_burn, BlendMode::vivid_light}) {
            CAPTURE(starbench::blend_mode_identifier(mode));
            const auto result = rows(mode, below, layer);
            const auto unit_result = rows(mode, below, unit_layer);
            for (std::size_t i = 0; i < below.size(); ++i) {
                CAPTURE(below[i], layer[i], unit_layer[i]);
                CHECK(std::isfinite(result[i]));
                CHECK(result[i] >= std::min(0.0F, below[i]));
                CHECK(result[i] <= std::max(1.0F, below[i]));
                // With layer samples from 0 to 1 the dodge never darkens, the burn never
                // brightens.
                if (mode == BlendMode::colour_dodge) {
                    CHECK(unit_result[i] >= below[i]);
                } else if (mode == BlendMode::colour_burn) {
                    CHECK(unit_result[i] <= below[i]);
                }
            }
        }
        for (const BlendMode mode : {BlendMode::pin_light, BlendMode::linear_light,
                                     BlendMode::linear_burn, BlendMode::exclusion}) {
            const auto result = rows(mode, below, layer);
            CHECK(std::all_of(result.begin(), result.end(),
                              [](float value) { return std::isfinite(value); }));
        }
    }

    SECTION("the modes are continuous where their halves meet and at the poles") {
        constexpr float step = 1.0F / 1048576.0F;
        const auto near = [&](BlendMode mode, float at) {
            const auto before = rows(mode, below, constant(below, at - step));
            const auto after = rows(mode, below, constant(below, at + step));
            for (std::size_t i = 0; i < below.size(); ++i) {
                CAPTURE(starbench::blend_mode_identifier(mode), at, below[i]);
                CHECK(std::abs(static_cast<double>(after[i]) - static_cast<double>(before[i])) <=
                      1e-4 * std::max(1.0, std::abs(static_cast<double>(below[i]))));
            }
        };
        for (const BlendMode mode :
             {BlendMode::vivid_light, BlendMode::linear_light, BlendMode::pin_light}) {
            near(mode, 0.5F);
        }
        // At the poles the limit is the value: dodge at 1 (except for black below, where the
        // mode itself jumps) and burn at 0 (except for white below).
        const auto dodged = rows(BlendMode::colour_dodge, below, constant(below, 1.0F));
        const auto almost_dodged =
            rows(BlendMode::colour_dodge, below, constant(below, 1.0F - step));
        const auto burnt = rows(BlendMode::colour_burn, below, constant(below, 0.0F));
        const auto almost_burnt = rows(BlendMode::colour_burn, below, constant(below, step));
        for (std::size_t i = 0; i < below.size(); ++i) {
            CAPTURE(below[i]);
            if (std::abs(below[i]) >= 0.01F) {
                CHECK(almost_dodged[i] == dodged[i]);
            }
            if (std::abs(below[i] - 1.0F) >= 0.01F) {
                CHECK(almost_burnt[i] == burnt[i]);
            }
        }
    }
}

TEST_CASE("hue and saturation give the values computed by hand", "[document][blend]") {
    const auto grey = [](float value) { return std::array<float, 3>{value, value, value}; };
    const std::array<float, 3> pink{0.6F, 0.4F, 0.4F};
    const std::array<float, 3> core{3.0F, 2.0F, 2.0F};
    const std::array<float, 3> blue{0.2F, 0.2F, 0.6F};
    const auto check_pixel = [](const Image& image, std::size_t x,
                                const std::array<double, 3>& expected) {
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(x, c);
            CHECK(image.at(x, 0, c) == Approx(expected[c]).margin(1e-6));
        }
    };
    // Luminances: pink 0.44252, the bright core 2.2126; saturations: pink 0.2, the core 1,
    // blue 0.4.
    const std::vector<std::array<float, 3>> below{pink, core, grey(0.5F), pink};
    const std::vector<std::array<float, 3>> layer{blue, blue, blue, grey(0.3F)};

    // Hue: blue at the saturation and luminance below.
    const auto hue = blend_two(row(below, 3), row(layer, 3), BlendMode::hue);
    // Blue at saturation 0.2 is (0, 0, 0.2), of luminance 0.01444: shifted by 0.42808.
    check_pixel(*hue, 0, {0.42808, 0.42808, 0.62808});
    // At saturation 1 and luminance 2.2126 blue would reach 3.1404, beyond the brightest sample
    // of the two pixels, 3: moved towards the grey 2.2126 until blue is 3.
    const double factor = (3.0 - 2.2126) / (3.1404 - 2.2126);
    check_pixel(*hue, 1, {2.2126 - 0.0722 * factor, 2.2126 - 0.0722 * factor, 3.0});
    // A grey pixel below has no saturation to give the hue: it stays grey.
    check_pixel(*hue, 2, {0.5, 0.5, 0.5});
    // A grey layer has no hue: the pixel below becomes grey of its own luminance.
    check_pixel(*hue, 3, {0.44252, 0.44252, 0.44252});

    // Saturation: the saturation of blue (0.4) with the hue and luminance below.
    const auto saturation = blend_two(row(below, 3), row(layer, 3), BlendMode::saturation);
    // Pink at saturation 0.4 is (0.4, 0, 0), of luminance 0.08504: shifted by 0.35748.
    check_pixel(*saturation, 0, {0.75748, 0.35748, 0.35748});
    // The core keeps its luminance and hue, at saturation 0.4.
    check_pixel(*saturation, 1, {2.52756, 2.12756, 2.12756});
    check_pixel(*saturation, 2, {0.5, 0.5, 0.5});
    check_pixel(*saturation, 3, {0.44252, 0.44252, 0.44252});

    for (std::size_t x = 0; x < below.size(); ++x) {
        CAPTURE(x);
        const auto luminance = [&](const Image& image) {
            return 0.2126 * image.at(x, 0, 0) + 0.7152 * image.at(x, 0, 1) +
                   0.0722 * image.at(x, 0, 2);
        };
        const double target = 0.2126 * below[x][0] + 0.7152 * below[x][1] + 0.0722 * below[x][2];
        CHECK(luminance(*hue) == Approx(target).margin(1e-6));
        CHECK(luminance(*saturation) == Approx(target).margin(1e-6));
    }

    // A pixel over itself stays.
    for (const BlendMode mode : {BlendMode::hue, BlendMode::saturation}) {
        const auto same = blend_two(row(below, 3), row(below, 3), mode);
        for (std::size_t x = 0; x < below.size(); ++x) {
            check_pixel(*same, x, {below[x][0], below[x][1], below[x][2]});
        }
    }

    // A pixel with a NaN or infinite sample has no luminance: each channel as grey, which keeps
    // what lies below.
    const std::vector<std::array<float, 3>> holes_below{
        {nan_value, 0.5F, 0.5F}, grey(0.25F), {infinity, 0.5F, 0.5F}};
    const std::vector<std::array<float, 3>> holes_layer{pink, {0.2F, -infinity, 0.4F}, pink};
    for (const BlendMode mode : {BlendMode::hue, BlendMode::saturation}) {
        const auto holes = blend_two(row(holes_below, 3), row(holes_layer, 3), mode);
        for (std::size_t x = 0; x < holes_below.size(); ++x) {
            for (std::size_t c = 0; c < 3; ++c) {
                CAPTURE(starbench::blend_mode_identifier(mode), x, c);
                CHECK(bits_of(holes->at(x, 0, c)) == bits_of(holes_below[x][c]));
            }
        }
    }
}

TEST_CASE("a hue layer under a saturation layer of the same pixels gives the colour layer",
          "[document][blend]") {
    const std::size_t width = 64;
    const std::size_t height = 16;
    std::mt19937 generator(5);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    Image below(width, height, 3);
    Image layer(width, height, 3);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            // Where the pixel below is grey, hue has no saturation to give and the model loses
            // the hue: those pixels are left out.
            std::array<float, 3> b{};
            do {
                b = {unit(generator), unit(generator), unit(generator)};
            } while (std::max({b[0], b[1], b[2]}) - std::min({b[0], b[1], b[2]}) < 0.05F);
            for (std::size_t c = 0; c < 3; ++c) {
                below.at(x, y, c) = b[c];
                const float value = unit(generator);
                layer.at(x, y, c) = value < 0.2F ? 0.0F : (value > 0.8F ? 1.0F : value);
            }
        }
    }
    Document both(below);
    both.set_layer_blend_mode(both.add_pixel_layer(layer, "Hue", 1), BlendMode::hue);
    both.set_layer_blend_mode(both.add_pixel_layer(layer, "Saturation", 2), BlendMode::saturation);
    const auto colour = blend_two(below, layer, BlendMode::colour);
    const auto result = both.render();
    for (std::size_t i = 0; i < colour->sample_count(); ++i) {
        CAPTURE(i);
        CHECK(result->samples()[i] == Approx(colour->samples()[i]).margin(1e-5));
    }
}

// --- Weights ------------------------------------------------------------------------------------

TEST_CASE("every mode is exact at weights 0 and 1 and mixes in between", "[document][blend]") {
    const std::size_t n = special_bits.size();
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        // Every pair of special values; with three channels the pixels mix them across channels.
        Image below(n, n, channels);
        Image above(n, n, channels);
        for (std::size_t c = 0; c < channels; ++c) {
            for (std::size_t y = 0; y < n; ++y) {
                for (std::size_t x = 0; x < n; ++x) {
                    below.at(x, y, c) = from_bits(special_bits[(y + 5 * c) % n]);
                    above.at(x, y, c) = from_bits(special_bits[(x + 3 * c) % n]);
                }
            }
        }
        // Weights 1, 0 and -0, and 1/4 and 3/4 from the opacity.
        Image mask(n, n, 1);
        for (std::size_t i = 0; i < mask.sample_count(); ++i) {
            const std::array<float, 5> weights{1.0F, 0.0F, -0.0F, 0.25F, 0.75F};
            mask.samples()[i] = weights[i % weights.size()];
        }
        const std::size_t plane = mask.sample_count();
        for (const BlendMode mode : starbench::all_blend_modes()) {
            for (const double opacity : {1.0, 0.5}) {
                CAPTURE(channels, starbench::blend_mode_identifier(mode), opacity);
                const auto result = blend_two(below, above, mode, opacity, mask);
                const bool by_pixel = blends_whole_pixels(mode, channels);
                for (std::size_t pixel = 0; pixel < plane; ++pixel) {
                    std::array<float, 3> blended{};
                    if (by_pixel) {
                        const auto at = [&](const Image& image) {
                            return std::array<float, 3>{image.samples()[pixel],
                                                        image.samples()[plane + pixel],
                                                        image.samples()[2 * plane + pixel]};
                        };
                        blended = reference_colour_blend(mode, at(below), at(above));
                    }
                    const double weight = opacity * static_cast<double>(mask.samples()[pixel]);
                    for (std::size_t c = 0; c < channels; ++c) {
                        const std::size_t i = c * plane + pixel;
                        const float b = below.samples()[i];
                        const float s = above.samples()[i];
                        const float blend = by_pixel ? blended[c] : reference_blend(mode, b, s);
                        const float r = result->samples()[i];
                        CAPTURE(pixel, c, b, s);
                        if (weight == 0.0) {
                            CHECK(bits_of(r) == bits_of(b));
                        } else if (weight == 1.0) {
                            CHECK(bits_of(r) == bits_of(blend));
                        } else {
                            CHECK(bits_of(r) == bits_of(reference_mix(b, blend, weight)));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("opacity and mask weigh the blended sample", "[document][blend]") {
    // Multiply of 1/2 by 1/2 gives 1/4; a = 1/2 gives 3/8, a = 1/4 (with a mask of 1/2) 7/16.
    const Image below = mono_row({0.5F, 0.5F, 0.5F});
    const Image layer = mono_row({0.5F, 0.5F, 0.5F});
    const Image mask = mono_row({1.0F, 0.5F, 0.0F});
    const auto result = blend_two(below, layer, BlendMode::multiply, 0.5, mask);
    CHECK(result->at(0, 0) == 0.375F);
    CHECK(result->at(1, 0) == 0.4375F);
    CHECK(result->at(2, 0) == 0.5F);
    // Opacity 0 leaves the composite below as it is, in every mode.
    for (const BlendMode mode : starbench::all_blend_modes()) {
        const auto hidden = blend_two(below, mono_row({2.0F, -1.0F, 0.25F}), mode, 0.0);
        CHECK(same_samples(*hidden, below));
    }
}

TEST_CASE("documents with blend modes equal a straightforward flattening, bit for bit",
          "[document][blend]") {
    const OffsetProcess offset;
    for (const auto& [width, height] :
         {std::pair<std::size_t, std::size_t>{1, 1}, {13, 7}, {64, 33}, {3, 129}}) {
        for (const std::size_t channels : {std::size_t{1}, std::size_t{2}, std::size_t{3}}) {
            for (unsigned seed = 1; seed <= 12; ++seed) {
                CAPTURE(width, height, channels, seed);
                Document document = random_blend_document(width, height, channels, seed, offset);
                const auto rendered = document.render();
                CHECK(same_samples(*rendered, reference_composite(document)));
                // The same with a single thread.
                Document copy = document;
                copy.drop_render_cache();
                ExecutionContext single;
                single.thread_limit = 1;
                CHECK(same_samples(*copy.render(single), *rendered));
            }
        }
    }
}

// --- Normal, the starting point and adjustment layers -------------------------------------------

TEST_CASE("the normal mode renders bit for bit as before", "[document][blend]") {
    const OffsetProcess offset;
    Document document(varied_image(31, 17, 3, 1));
    const LayerId middle = document.add_pixel_layer(varied_image(31, 17, 3, 2), "Middle", 1);
    document.set_layer_opacity(middle, 0.3);
    const LayerId top = document.add_adjustment_layer(offset, offset.with_offset(0.25), "Top", 2);
    document.set_layer_mask(top, weight_image(31, 17, 3));
    const Image before = *document.render();
    CHECK(same_samples(before, reference_composite(document)));

    // Other modes change the composite; back to normal gives the same bits again.
    for (const LayerId id : {middle, top}) {
        document.set_layer_blend_mode(id, BlendMode::difference);
        CHECK_FALSE(same_samples(*document.render(), before));
        document.set_layer_blend_mode(id, BlendMode::normal);
        CHECK(same_samples(*document.render(), before));
    }
}

TEST_CASE("only an opaque layer in the normal mode hides what lies below it", "[document][blend]") {
    const std::size_t width = 16;
    const std::size_t height = 8;
    Document document(varied_image(width, height, 3, 1));
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 2), "Top", 1);
    const auto own = document.layer(top).pixels();

    // Normal and opaque: the composite is the layer's own samples, nothing is computed.
    CHECK(document.render() == own);
    CHECK(document.last_render_statistics().computed_layers == 0);

    // Multiply: the top layer is combined with the bottom one, whose samples are the starting
    // point; the composite is a new image.
    document.set_layer_blend_mode(top, BlendMode::multiply);
    const auto multiplied = document.render();
    CHECK(multiplied != own);
    CHECK(document.last_render_statistics().computed_layers == 1);
    CHECK(same_samples(*multiplied, reference_composite(document)));

    // A bottom layer in another mode is blended with black: multiply gives zeros.
    Document alone(varied_image(width, height, 1, 3));
    alone.set_layer_blend_mode(alone.layer_at(0).id(), BlendMode::multiply);
    const auto black_times = alone.render();
    CHECK(same_samples(*black_times, reference_composite(alone)));
    CHECK(std::all_of(black_times->samples().begin(), black_times->samples().end(),
                      [](float v) { return v == 0.0F || std::isnan(v); }));
}

TEST_CASE("an adjustment layer blends its process's result with the composite below",
          "[document][blend]") {
    const OffsetProcess offset;
    Document document(mono_row({0.5F, 0.25F, 2.0F}));
    const LayerId adjustment =
        document.add_adjustment_layer(offset, offset.with_offset(0.25), "Offset", 1);
    // Multiply of b with b + 1/4, at full opacity and without mask.
    document.set_layer_blend_mode(adjustment, BlendMode::multiply);
    const auto multiplied = document.render();
    CHECK(multiplied->at(0, 0) == 0.375F);
    CHECK(multiplied->at(1, 0) == 0.125F);
    CHECK(multiplied->at(2, 0) == 4.5F);
    // Difference: the offset itself; with opacity 1/2, half of it added to b.
    document.set_layer_blend_mode(adjustment, BlendMode::difference);
    document.set_layer_opacity(adjustment, 0.5);
    const auto halved = document.render();
    CHECK(halved->at(0, 0) == 0.375F);
    CHECK(halved->at(1, 0) == 0.25F);
    CHECK(halved->at(2, 0) == 1.125F);
    CHECK(same_samples(*halved, reference_composite(document)));
}

// --- History and render cache -------------------------------------------------------------------

TEST_CASE("setting the blend mode is a step that undo and redo restore", "[document][blend]") {
    Document document(varied_image(13, 7, 3, 1));
    const LayerId id = document.add_pixel_layer(varied_image(13, 7, 3, 2), "Stars", 1);
    const auto pixels = document.layer(id).pixels();
    const std::size_t steps = document.history().size();
    const std::size_t memory = document.history_memory();
    const auto before = snapshot(document);

    document.set_layer_blend_mode(id, BlendMode::screen);
    CHECK(document.layer(id).blend_mode() == BlendMode::screen);
    REQUIRE(document.history().size() == steps + 1);
    const starbench::HistoryStep& step = document.history().back();
    CHECK(step.kind == StepKind::set_blend_mode);
    CHECK(step.description == "Set the blend mode of the layer 'Stars' to Screen");
    CHECK(step.target == Target{id, TargetPart::pixels});
    CHECK_FALSE(step.process.has_value());
    CHECK_FALSE(step.replayable);
    CHECK(document.process_sequence().steps.empty());
    // Only a property changed: the layer shares its samples, the history holds no new image.
    CHECK(document.layer(id).pixels() == pixels);
    CHECK(document.history_memory() == memory);
    const auto after = snapshot(document);

    // The same mode again is no step.
    document.set_layer_blend_mode(id, BlendMode::screen);
    CHECK(document.history().size() == steps + 1);

    document.set_layer_blend_mode(id, BlendMode::soft_light);
    CHECK(document.history().back().description ==
          "Set the blend mode of the layer 'Stars' to Soft light");
    document.undo();
    CHECK(same_state(snapshot(document), after));
    document.undo();
    CHECK(same_state(snapshot(document), before));
    CHECK(document.layer(id).blend_mode() == BlendMode::normal);
    document.redo();
    CHECK(same_state(snapshot(document), after));
    CHECK(document.layer(id).pixels() == pixels);

    // A duplicate keeps the mode; a copy of the document is independent.
    const LayerId copy = document.duplicate_layer(id);
    CHECK(document.layer(copy).blend_mode() == BlendMode::screen);
    Document other = document;
    other.set_layer_blend_mode(copy, BlendMode::add);
    CHECK(document.layer(copy).blend_mode() == BlendMode::screen);
    CHECK(other.layer(copy).blend_mode() == BlendMode::add);
}

TEST_CASE("a pixel layer added with a blend mode, an opacity and a source is one step",
          "[document][blend]") {
    Document document(varied_image(13, 7, 3, 1));
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    const Image stars = varied_image(13, 7, 3, 2);

    const auto settings = [](BlendMode mode, double opacity, std::string source) {
        starbench::NewPixelLayer made;
        made.blend_mode = mode;
        made.opacity = opacity;
        made.source = std::move(source);
        return made;
    };

    const LayerId id =
        document.add_pixel_layer(stars, "Stars", 1, settings(BlendMode::add, 0.5, "M42"));
    REQUIRE(document.history().size() == steps + 1);
    const starbench::HistoryStep& step = document.history().back();
    CHECK(step.kind == StepKind::add_layer);
    CHECK(step.description ==
          "Add the pixel layer 'Stars' from 'M42', blend mode Add, opacity 0.5");
    CHECK(step.target == Target{id, TargetPart::pixels});
    CHECK_FALSE(step.replayable);
    CHECK(document.layer(id).blend_mode() == BlendMode::add);
    CHECK(document.layer(id).opacity() == 0.5);
    CHECK(document.active_layer() == id);
    CHECK(same_samples(*document.layer(id).pixels(), stars));
    CHECK(same_samples(*document.render(), reference_composite(document)));
    const auto after = snapshot(document);

    // One undo takes the layer away with its mode and opacity.
    document.undo();
    CHECK(same_state(snapshot(document), before));
    document.redo();
    CHECK(same_state(snapshot(document), after));

    // Only the parts that differ from a plain new layer are named; the settings by default make
    // the layer add_pixel_layer makes without them.
    document.add_pixel_layer(stars, "Plain", 2, settings(BlendMode::normal, 1.0, "M42"));
    CHECK(document.history().back().description == "Add the pixel layer 'Plain' from 'M42'");
    const LayerId screened =
        document.add_pixel_layer(stars, "Screened", 3, settings(BlendMode::screen, 1.0, ""));
    CHECK(document.history().back().description ==
          "Add the pixel layer 'Screened', blend mode Screen");
    CHECK(document.layer(screened).opacity() == 1.0);

    // Settings the document cannot have are refused and change nothing.
    const auto kept = snapshot(document);
    const std::size_t count = document.history().size();
    CHECK_THROWS_MATCHES(
        document.add_pixel_layer(stars, "Bad", 1, settings(BlendMode::normal, 1.5, "")),
        DocumentError,
        MessageMatches(ContainsSubstring("The opacity must be a number from 0 to 1")));
    CHECK_THROWS_MATCHES(
        document.add_pixel_layer(stars, "Bad", 1, settings(static_cast<BlendMode>(23), 1.0, "")),
        DocumentError, MessageMatches(ContainsSubstring("There is no blend mode with the number")));
    CHECK(same_state(snapshot(document), kept));
    CHECK(document.history().size() == count);
}

TEST_CASE("an unknown blend mode or layer is refused and changes nothing", "[document][blend]") {
    Document document(varied_image(13, 7, 3, 1));
    const LayerId id = document.add_pixel_layer(varied_image(13, 7, 3, 2), "Stars", 1);
    const LayerId removed = document.add_pixel_layer(varied_image(13, 7, 3, 3), "Gone", 2);
    document.remove_layer(removed);
    (void)document.render();
    const auto check_refused = [&](auto&& operation, const std::string& text) {
        const auto before = snapshot(document);
        const std::size_t steps = document.history().size();
        const std::size_t position = document.history_position();
        CHECK_THROWS_MATCHES(operation(), DocumentError, MessageMatches(ContainsSubstring(text)));
        CHECK(same_state(snapshot(document), before));
        CHECK(document.history().size() == steps);
        CHECK(document.history_position() == position);
        // The render cache is as it was: nothing is computed again.
        (void)document.render();
        CHECK(document.last_render_statistics().computed_layers == 0);
    };
    check_refused([&] { document.set_layer_blend_mode(id, static_cast<BlendMode>(23)); },
                  "There is no blend mode with the number 23.");
    check_refused([&] { document.set_layer_blend_mode(removed, BlendMode::multiply); },
                  "The document has no layer with identifier ");
}

TEST_CASE("a new blend mode computes the composites at and above the layer only",
          "[document][blend]") {
    const std::size_t width = 32;
    const std::size_t height = 16;
    const OffsetProcess offset;
    // From the bottom: Image (opaque), Middle (pixel, opacity 1/2), Top (adjustment).
    Document document(varied_image(width, height, 3, 1));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId middle = document.add_pixel_layer(varied_image(width, height, 3, 2), "Middle", 1);
    document.set_layer_opacity(middle, 0.5);
    const LayerId top = document.add_adjustment_layer(offset, offset.with_offset(0.125), "Top", 2);

    const auto check_render = [&](std::size_t computed, std::size_t reused, std::size_t runs) {
        const std::size_t runs_before = offset.runs();
        const auto result = document.render();
        CHECK(document.last_render_statistics().computed_layers == computed);
        CHECK(document.last_render_statistics().reused_layers == reused);
        CHECK(offset.runs() - runs_before == runs);
        CHECK(same_samples(*result, reference_composite(document)));
    };
    check_render(2, 0, 1);
    check_render(0, 2, 0);

    // The top layer: only it.
    document.set_layer_blend_mode(top, BlendMode::screen);
    check_render(1, 1, 1);
    // The middle layer: it and the one above.
    document.set_layer_blend_mode(middle, BlendMode::multiply);
    check_render(2, 0, 1);
    // The bottom layer no longer hides black below it: all three.
    document.set_layer_blend_mode(bottom, BlendMode::lighten);
    check_render(3, 0, 1);
    // Undo and redo use the cache as any change of a layer does. Back in the normal mode the
    // bottom layer is the starting point again and not computed.
    document.undo();
    check_render(2, 0, 1);
    document.redo();
    check_render(3, 0, 1);
    check_render(0, 3, 0);
}
