// SPDX-License-Identifier: GPL-3.0-or-later

// Colours of sources (starbench/channels.h, ChannelColour): hues to weights, weights to colours,
// the presets as colours, and combining with colours.

#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ChannelColour;
using starbench::ChannelFilter;
using starbench::ChannelMix;
using starbench::Image;

namespace {

using Weights = std::array<double, 3>;

Weights weights_of(double hue, double strength = 1.0, double saturation = 1.0) {
    return starbench::channel_colour_weights(
        ChannelColour{.hue = hue, .strength = strength, .saturation = saturation});
}

} // namespace

TEST_CASE("channel colours: the six principal hues give the pure colours", "[channels]") {
    CHECK(weights_of(0.0) == Weights{1.0, 0.0, 0.0});
    CHECK(weights_of(60.0) == Weights{1.0, 1.0, 0.0});
    CHECK(weights_of(120.0) == Weights{0.0, 1.0, 0.0});
    CHECK(weights_of(180.0) == Weights{0.0, 1.0, 1.0});
    CHECK(weights_of(240.0) == Weights{0.0, 0.0, 1.0});
    CHECK(weights_of(300.0) == Weights{1.0, 0.0, 1.0});
    // A full turn, and turns either way, are the same hue.
    CHECK(weights_of(360.0) == Weights{1.0, 0.0, 0.0});
    CHECK(weights_of(-120.0) == weights_of(240.0));
    CHECK(weights_of(720.0 + 180.0) == weights_of(180.0));
}

TEST_CASE("channel colours: hues between, strength and saturation", "[channels]") {
    // 30 degrees: h / 60 = 0.5 in the red sector, (1, 0.5, 0); 210: (0, 0.5, 1).
    CHECK(weights_of(30.0) == Weights{1.0, 0.5, 0.0});
    CHECK(weights_of(210.0) == Weights{0.0, 0.5, 1.0});
    // 100 degrees, sector 1, f = 2/3: (1 - 2/3, 1, 0).
    const Weights between = weights_of(100.0);
    CHECK_THAT(between[0], WithinAbs(1.0 / 3.0, 1e-15));
    CHECK(between[1] == 1.0);
    CHECK(between[2] == 0.0);
    // 330 degrees: sector 5, f = 0.5: (1, 0, 0.5).
    CHECK(weights_of(330.0) == Weights{1.0, 0.0, 0.5});
    // The strength multiplies; the weights are not scaled to equal brightness: yellow weighs 1 in
    // red and in green.
    CHECK(weights_of(180.0, 0.8) == Weights{0.0, 0.8, 0.8});
    CHECK(weights_of(60.0, 2.0) == Weights{2.0, 2.0, 0.0});
    CHECK(weights_of(45.0, 0.0) == Weights{0.0, 0.0, 0.0});
    // Saturation mixes towards white: c = p + (1 - s)(1 - p); 0 gives equal weights.
    CHECK(weights_of(0.0, 1.0, 0.5) == Weights{1.0, 0.5, 0.5});
    CHECK(weights_of(210.0, 2.0, 0.0) == Weights{2.0, 2.0, 2.0});
    const Weights pale = weights_of(180.0, 1.0, 0.75);
    CHECK(pale == Weights{0.25, 1.0, 1.0});
}

TEST_CASE("channel colours: weights back to colours", "[channels]") {
    const auto colour = [](Weights weights) {
        const auto found = starbench::channel_colour_of_weights(weights);
        REQUIRE(found.has_value());
        return *found;
    };
    CHECK(colour({1.0, 0.0, 0.0}) == ChannelColour{.hue = 0.0, .strength = 1.0});
    CHECK(colour({0.0, 1.0, 1.0}) == ChannelColour{.hue = 180.0, .strength = 1.0});
    CHECK(colour({0.0, 0.5, 1.0}) == ChannelColour{.hue = 210.0, .strength = 1.0});
    CHECK(colour({0.5, 0.0, 0.0}) == ChannelColour{.hue = 0.0, .strength = 0.5});
    CHECK(colour({1.0, 0.0, 0.5}) == ChannelColour{.hue = 330.0, .strength = 1.0});
    CHECK(colour({2.0, 2.0, 2.0}) == ChannelColour{.hue = 0.0, .strength = 2.0, .saturation = 0.0});
    CHECK(colour({0.0, 0.0, 0.0}) == ChannelColour{.hue = 0.0, .strength = 0.0});
    CHECK_FALSE(starbench::channel_colour_of_weights({-0.1, 1.0, 0.0}));
    CHECK_FALSE(
        starbench::channel_colour_of_weights({std::numeric_limits<double>::quiet_NaN(), 1.0, 0.0}));
    CHECK_FALSE(
        starbench::channel_colour_of_weights({std::numeric_limits<double>::infinity(), 1.0, 0.0}));
    // Any weights without a negative one come back within rounding.
    for (const Weights weights : {Weights{0.3, 0.7, 0.1}, Weights{0.25, 0.25, 0.9},
                                  Weights{1.7, 0.2, 1.1}, Weights{0.01, 0.02, 0.03}}) {
        const Weights back = starbench::channel_colour_weights(colour(weights));
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK_THAT(back[c], WithinAbs(weights[c], 1e-15));
        }
    }
}

TEST_CASE("channel colours: the presets as colours are the presets as weights bit for bit",
          "[channels]") {
    for (const starbench::ChannelPreset& preset : starbench::channel_presets()) {
        CAPTURE(preset.identifier);
        // The preset's filters, with a source it does not use in front.
        std::vector<ChannelFilter> filters = preset.filters();
        filters.insert(filters.begin(), ChannelFilter::other);
        const ChannelMix weights = starbench::preset_channel_mix(preset, filters);
        const std::vector<ChannelColour> colours =
            starbench::preset_channel_colours(preset, filters);
        REQUIRE(colours.size() == filters.size());
        CHECK(colours.front().strength == 0.0);
        const ChannelMix from_colours = starbench::colour_channel_mix(colours);
        CHECK(from_colours == weights);
    }
    // SHO: S II red, H-alpha green, O III blue; HOO: H-alpha red, O III cyan; h_ho_o: H-alpha
    // orange (30), O III azure (210); hs_o_o: H-alpha and S II red at half strength.
    const std::vector filters{ChannelFilter::h_alpha, ChannelFilter::o_iii, ChannelFilter::s_ii};
    const auto colours_of = [&](std::string_view identifier) {
        return starbench::preset_channel_colours(*starbench::find_channel_preset(identifier),
                                                 filters);
    };
    CHECK(colours_of("sho") ==
          std::vector<ChannelColour>{{.hue = 120.0}, {.hue = 240.0}, {.hue = 0.0}});
    CHECK(colours_of("hoo") ==
          std::vector<ChannelColour>{{.hue = 0.0}, {.hue = 180.0}, {.strength = 0.0}});
    CHECK(colours_of("h_ho_o") ==
          std::vector<ChannelColour>{{.hue = 30.0}, {.hue = 210.0}, {.strength = 0.0}});
    CHECK(colours_of("hs_o_o") == std::vector<ChannelColour>{{.hue = 0.0, .strength = 0.5},
                                                             {.hue = 180.0},
                                                             {.hue = 0.0, .strength = 0.5}});
}

TEST_CASE("channel colours: colours that cannot be used are refused with a message", "[channels]") {
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(starbench::channel_colour_problem(ChannelColour{}, "Ha").empty());
    CHECK(starbench::channel_colour_problem(ChannelColour{.hue = nan}, "Ha") ==
          "The hue of 'Ha' is not a finite number.");
    CHECK(starbench::channel_colour_problem(ChannelColour{.strength = -1.0}, "Ha") ==
          "The strength of 'Ha' is -1; it must be a finite number from 0.");
    CHECK(starbench::channel_colour_problem(ChannelColour{.saturation = 1.5}, "Ha") ==
          "The saturation of 'Ha' is 1.5; it must be a number from 0 to 1.");
    const std::vector<ChannelColour> colours{{}, {.strength = nan}};
    try {
        (void)starbench::colour_channel_mix(colours);
        FAIL("no error");
    } catch (const starbench::ParameterError& error) {
        CHECK(error.parameter() == "colours");
        CHECK_THAT(std::string(error.what()), ContainsSubstring("'source 2'"));
    }
}

TEST_CASE("channel colours: a combination with colours is the one with their weights",
          "[channels]") {
    Image ha = starbench::test::varied_image(97, 61, 1, 5);
    Image oiii = starbench::test::varied_image(97, 61, 1, 6);
    starbench::test::add_special_values(ha, 2);
    const std::vector<starbench::ChannelSource> sources{{&ha, "Ha"}, {&oiii, "OIII"}};
    const std::vector<ChannelColour> colours{{.hue = 0.0}, {.hue = 190.0, .strength = 0.8}};
    const ChannelMix mix = starbench::colour_channel_mix(colours);
    // 190 degrees: sector 3, f = 1/6: (0, 5/6, 1) times 0.8.
    CHECK(mix.weights[0] == std::vector{1.0, 0.0});
    CHECK(mix.weights[1][0] == 0.0);
    CHECK_THAT(mix.weights[1][1], WithinAbs(0.8 * 5.0 / 6.0, 1e-15));
    CHECK(mix.weights[2] == std::vector{0.0, 0.8});
    const Image combined = starbench::combine_channels(sources, mix);
    // Red is H-alpha bit for bit; blue 0.8 x O III, rounded once.
    for (std::size_t i = 0; i < ha.plane_size(); ++i) {
        const float red = combined.plane(0)[i];
        CHECK((std::isnan(red) ? std::isnan(ha.plane(0)[i]) : red == ha.plane(0)[i]));
        const auto blue = static_cast<float>(0.8 * static_cast<double>(oiii.plane(0)[i]));
        const float got = combined.plane(2)[i];
        CHECK((std::isnan(got) ? std::isnan(blue) : got == blue));
    }
}
