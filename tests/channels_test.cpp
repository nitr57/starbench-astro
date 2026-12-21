// SPDX-License-Identifier: GPL-3.0-or-later

// Combining channels, replacing the lightness and taking colour images apart
// (starbench/channels.h).

#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ChannelFilter;
using starbench::ChannelMix;
using starbench::ChannelSource;
using starbench::Image;
using starbench::LuminanceKind;

namespace {

/// A one-channel image of uniformly distributed samples in [low, high).
Image uniform_image(std::size_t width, std::size_t height, unsigned seed, float low = 0.0F,
                    float high = 1.0F, std::size_t channels = 1) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(low, high);
    for (float& sample : image.samples()) {
        sample = distribution(generator);
    }
    return image;
}

/// The plane of a one-channel image as an image of its own.
Image channel_of(const Image& image, std::size_t channel) {
    Image result(image.width(), image.height(), 1);
    const auto plane = image.plane(channel);
    std::copy(plane.begin(), plane.end(), result.plane(0).begin());
    return result;
}

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool same_samples(std::span<const float> a, std::span<const float> b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
                                              [](float x, float y) { return same_bits(x, y); });
}

std::vector<std::string> history_of(const Image& image) {
    std::vector<std::string> entries;
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == "HISTORY") {
            entries.push_back(keyword.comment);
        }
    }
    return entries;
}

bool has_keyword(const Image& image, const std::string& name) {
    const auto& keywords = image.metadata().keywords;
    return std::any_of(keywords.begin(), keywords.end(),
                       [&](const auto& keyword) { return keyword.name == name; });
}

/// The distance in units in the last place between two finite floats of the same sign.
std::uint32_t ulps(float a, float b) {
    const auto x = std::bit_cast<std::int32_t>(a);
    const auto y = std::bit_cast<std::int32_t>(b);
    return static_cast<std::uint32_t>(x > y ? x - y : y - x);
}

starbench::ExecutionContext threads(unsigned count) {
    starbench::ExecutionContext context;
    context.thread_limit = count;
    return context;
}

} // namespace

TEST_CASE("channels: a plain combination copies each source bit for bit", "[channels]") {
    const Image colour = starbench::test::varied_image(301, 200, 3, 7);
    std::vector<Image> planes;
    for (std::size_t c = 0; c < 3; ++c) {
        planes.push_back(channel_of(colour, c));
        starbench::test::add_special_values(planes.back(), static_cast<unsigned>(c + 1));
    }
    const std::vector<ChannelSource> sources{{&planes[0], "r.fits", ChannelFilter::red},
                                             {&planes[1], "g.fits", ChannelFilter::green},
                                             {&planes[2], "b.fits", ChannelFilter::blue}};
    const Image result = starbench::combine_channels(sources, starbench::plain_channel_mix());
    REQUIRE(result.channels() == 3);
    REQUIRE(result.width() == 301);
    REQUIRE(result.height() == 200);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(same_samples(result.plane(c), planes[c].plane(0)));
    }
    CHECK(result.metadata().icc_profile.empty());
    const auto history = history_of(result);
    REQUIRE(history.size() >= 4);
    CHECK_THAT(history[history.size() - 4], ContainsSubstring("combine_channels"));
    CHECK(history[history.size() - 3] == "red = 1 x r.fits");
    CHECK(history[history.size() - 2] == "green = 1 x g.fits");
    CHECK(history[history.size() - 1] == "blue = 1 x b.fits");
}

TEST_CASE("channels: a mix is the weighted sum of its sources", "[channels]") {
    Image a(2, 1, 1);
    Image b(2, 1, 1);
    Image c(2, 1, 1);
    a.at(0, 0) = 0.25F;
    a.at(1, 0) = 0.5F;
    b.at(0, 0) = 0.75F;
    b.at(1, 0) = std::numeric_limits<float>::quiet_NaN();
    c.at(0, 0) = 0.125F;
    c.at(1, 0) = 1.0F;
    const std::vector<ChannelSource> sources{{&a, "Ha.fits", ChannelFilter::h_alpha},
                                             {&b, "SII.fits", ChannelFilter::s_ii},
                                             {&c, "OIII.fits", ChannelFilter::o_iii}};
    ChannelMix mix;
    mix.weights = {std::vector<double>{0.5, 0.5, 0.0}, std::vector<double>{1.0, 0.0, 0.0},
                   std::vector<double>{0.0, -0.25, 2.0}};
    const Image result = starbench::combine_channels(sources, mix);
    // Computed by hand.
    CHECK(result.at(0, 0, 0) == 0.5F);
    CHECK(result.at(0, 0, 1) == 0.25F);
    CHECK(result.at(0, 0, 2) == static_cast<float>(-0.25 * 0.75 + 2.0 * 0.125));
    // A sample without a value reaches only the channels its source contributes to.
    CHECK(std::isnan(result.at(1, 0, 0)));
    CHECK(result.at(1, 0, 1) == 0.5F);
    CHECK(std::isnan(result.at(1, 0, 2)));
    const auto history = history_of(result);
    REQUIRE(history.size() == 4);
    CHECK(history[1] == "red = 0.5 x Ha.fits + 0.5 x SII.fits");
    CHECK(history[2] == "green = 1 x Ha.fits");
    CHECK(history[3] == "blue = - 0.25 x SII.fits + 2 x OIII.fits");
    CHECK(starbench::channel_mix_letters(
              std::vector{ChannelFilter::h_alpha, ChannelFilter::s_ii, ChannelFilter::o_iii},
              mix) == "[HS]H[SO]");
}

TEST_CASE("channels: the header keeps what the sources that contribute agree on", "[channels]") {
    // tests/result_metadata_test.cpp checks the rule itself, the astrometric solution with it.
    Image a = uniform_image(4, 3, 1);
    Image b = uniform_image(4, 3, 2);
    Image unused = uniform_image(4, 3, 3);
    a.metadata().keywords.push_back({"FILTER", std::string("Ha"), ""});
    a.metadata().keywords.push_back({"OBJECT", std::string("first"), ""});
    a.metadata().keywords.push_back({"TELESCOP", std::string("Newton 200"), ""});
    b.metadata().keywords.push_back({"FILTER", std::string("OIII"), ""});
    b.metadata().keywords.push_back({"TELESCOP", std::string("Newton 200"), ""});
    b.metadata().keywords.push_back({"OBJECT", std::string("second"), ""});
    b.metadata().icc_profile = {std::byte{1}, std::byte{2}};
    unused.metadata().keywords.push_back({"INSTRUME", std::string("other"), ""});
    const std::vector<ChannelSource> sources{{&a, "a"}, {&b, "b"}, {&unused, "unused"}};
    ChannelMix mix;
    mix.weights = {std::vector<double>{0.0, 1.0, 0.0}, std::vector<double>{1.0, 0.0, 0.0},
                   std::vector<double>{0.0, 1.0, 0.0}};
    const Image result = starbench::combine_channels(sources, mix);
    CHECK_FALSE(has_keyword(result, "FILTER"));
    // The sources differ in OBJECT: it is not taken from one of them.
    CHECK_FALSE(has_keyword(result, "OBJECT"));
    // The source with weight 0 everywhere does not count.
    const auto& keywords = result.metadata().keywords;
    REQUIRE_FALSE(keywords.empty());
    CHECK(keywords.front().name == "TELESCOP");
    CHECK(result.metadata().icc_profile.empty());
}

TEST_CASE("channels: presets assign their filters to the sources", "[channels]") {
    REQUIRE(starbench::channel_presets().size() >= 4);
    const starbench::ChannelPreset* sho = starbench::find_channel_preset("sho");
    REQUIRE(sho != nullptr);
    CHECK(sho->filters() ==
          std::vector{ChannelFilter::s_ii, ChannelFilter::h_alpha, ChannelFilter::o_iii});
    // Sources in any order: Ha, OIII, SII.
    const std::vector filters{ChannelFilter::h_alpha, ChannelFilter::o_iii, ChannelFilter::s_ii};
    const ChannelMix mix = starbench::preset_channel_mix(*sho, filters);
    CHECK(mix.weights[0] == std::vector{0.0, 0.0, 1.0});
    CHECK(mix.weights[1] == std::vector{1.0, 0.0, 0.0});
    CHECK(mix.weights[2] == std::vector{0.0, 1.0, 0.0});
    CHECK(starbench::channel_mix_letters(filters, mix) == "SHO");

    const ChannelMix hoo =
        starbench::preset_channel_mix(*starbench::find_channel_preset("hoo"), filters);
    CHECK(hoo.weights[0] == std::vector{1.0, 0.0, 0.0});
    CHECK(hoo.weights[1] == std::vector{0.0, 1.0, 0.0});
    CHECK(hoo.weights[2] == std::vector{0.0, 1.0, 0.0});
    const ChannelMix blend =
        starbench::preset_channel_mix(*starbench::find_channel_preset("hs_o_o"), filters);
    CHECK(blend.weights[0] == std::vector{0.5, 0.0, 0.5});
    CHECK(starbench::channel_mix_letters(filters, blend) == "[HS]OO");
    const ChannelMix green =
        starbench::preset_channel_mix(*starbench::find_channel_preset("h_ho_o"), filters);
    CHECK(green.weights[1] == std::vector{0.5, 0.5, 0.0});

    // Every preset's identifier is its letters, and every preset fits sources of its filters.
    for (const starbench::ChannelPreset& preset : starbench::channel_presets()) {
        const std::vector<ChannelFilter> needed = preset.filters();
        const ChannelMix preset_mix = starbench::preset_channel_mix(preset, needed);
        std::string letters = starbench::channel_mix_letters(needed, preset_mix);
        std::string identifier(preset.identifier);
        std::transform(letters.begin(), letters.end(), letters.begin(),
                       [](char c) { return static_cast<char>(std::tolower(c)); });
        std::erase(identifier, '_');
        std::erase(letters, '[');
        std::erase(letters, ']');
        CHECK(identifier == letters);
    }

    // A missing or doubled filter is named.
    const std::vector two{ChannelFilter::h_alpha, ChannelFilter::o_iii};
    try {
        (void)starbench::preset_channel_mix(*sho, two);
        FAIL("no error");
    } catch (const starbench::ParameterError& error) {
        CHECK_THAT(std::string(error.what()), ContainsSubstring("S II"));
    }
    const std::vector doubled{ChannelFilter::h_alpha, ChannelFilter::h_alpha, ChannelFilter::o_iii};
    CHECK_THROWS_WITH(
        starbench::preset_channel_mix(*starbench::find_channel_preset("hoo"), doubled),
        ContainsSubstring("2 sources are marked H-alpha"));
}

TEST_CASE("channels: filters are recognised by their names", "[channels]") {
    using starbench::recognise_channel_filter;
    CHECK(recognise_channel_filter("Ha") == ChannelFilter::h_alpha);
    CHECK(recognise_channel_filter("H-alpha") == ChannelFilter::h_alpha);
    CHECK(recognise_channel_filter("H\xCE\xB1") == ChannelFilter::h_alpha);
    CHECK(recognise_channel_filter("Ha 7nm") == ChannelFilter::h_alpha);
    CHECK(recognise_channel_filter("OIII-3nm") == ChannelFilter::o_iii);
    CHECK(recognise_channel_filter("O3") == ChannelFilter::o_iii);
    CHECK(recognise_channel_filter("S II") == ChannelFilter::s_ii);
    CHECK(recognise_channel_filter("Red") == ChannelFilter::red);
    CHECK(recognise_channel_filter("G") == ChannelFilter::green);
    CHECK(recognise_channel_filter("blue") == ChannelFilter::blue);
    CHECK(recognise_channel_filter("Lum") == ChannelFilter::luminance);
    CHECK_FALSE(recognise_channel_filter("Dark").has_value());
    CHECK_FALSE(recognise_channel_filter("").has_value());
    starbench::ImageMetadata metadata;
    CHECK_FALSE(starbench::header_channel_filter(metadata).has_value());
    metadata.keywords.push_back({"FILTER", std::string("SII"), ""});
    CHECK(starbench::header_channel_filter(metadata) == ChannelFilter::s_ii);
    for (const starbench::ChannelFilterInfo& info : starbench::channel_filters()) {
        CHECK(starbench::channel_filter_from_identifier(info.identifier) == info.filter);
        CHECK(&starbench::channel_filter_info(info.filter) == &info);
    }
}

TEST_CASE("channels: combinations that cannot be made are refused with a message", "[channels]") {
    const Image a = uniform_image(8, 6, 1);
    const Image b = uniform_image(8, 6, 2);
    const Image smaller = uniform_image(8, 5, 3);
    const Image colour = uniform_image(8, 6, 4, 0.0F, 1.0F, 3);
    const ChannelMix plain = starbench::plain_channel_mix();

    CHECK_THROWS_WITH(starbench::combine_channels({}, plain),
                      ContainsSubstring("no images to combine"));
    {
        const std::vector<ChannelSource> sources{
            {&a, "a.fits"}, {&smaller, "small.fits"}, {&b, "b.fits"}};
        const std::string problem = starbench::channel_combination_problem(sources, plain);
        CHECK_THAT(problem, ContainsSubstring("'small.fits' is 8 x 5 pixels"));
        CHECK_THAT(problem, ContainsSubstring("'a.fits' is 8 x 6 pixels"));
        CHECK_THAT(problem, ContainsSubstring("register the frames onto each other first"));
        CHECK_THROWS_AS(starbench::combine_channels(sources, plain), starbench::ProcessError);
        CHECK_THROWS_WITH(starbench::combine_channels(sources, plain), problem);
    }
    {
        const std::vector<ChannelSource> sources{
            {&a, "a.fits"}, {&colour, "rgb.fits"}, {&b, "b.fits"}};
        CHECK_THROWS_WITH(starbench::combine_channels(sources, plain),
                          ContainsSubstring("'rgb.fits' has 3 channels"));
    }
    const std::vector<ChannelSource> sources{{&a, "a.fits"}, {&b, "b.fits"}, {&a, "c.fits"}};
    ChannelMix empty;
    CHECK_THROWS_AS(starbench::combine_channels(sources, empty), starbench::ParameterError);
    CHECK_THROWS_WITH(starbench::combine_channels(sources, empty),
                      ContainsSubstring("gives 0 weights for red"));
    ChannelMix zero = plain;
    zero.weights[1] = {0.0, 0.0, 0.0};
    CHECK_THROWS_WITH(starbench::combine_channels(sources, zero),
                      ContainsSubstring("No image contributes to green"));
    for (const double bad :
         {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        ChannelMix mix = plain;
        mix.weights[2][1] = bad;
        CHECK_THROWS_WITH(starbench::combine_channels(sources, mix),
                          ContainsSubstring("weight of 'b.fits' in blue is not a finite number"));
    }
    CHECK(starbench::channel_combination_problem(sources, plain).empty());
}

TEST_CASE("channels: split and combine give the image back bit for bit", "[channels]") {
    Image colour = starbench::test::varied_image(203, 170, 3, 3);
    starbench::test::add_special_values(colour, 5);
    const std::vector<Image> channels = starbench::split_channels(colour, "M1");
    REQUIRE(channels.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(channels[c].channels() == 1);
        CHECK(same_samples(channels[c].plane(0), colour.plane(c)));
        CHECK(channels[c].metadata().icc_profile.empty());
        CHECK_THAT(
            history_of(channels[c]).back(),
            ContainsSubstring(std::string(starbench::colour_channel_name(c)) + " channel of M1"));
    }
    const std::vector<ChannelSource> sources{
        {&channels[0], "M1_R"}, {&channels[1], "M1_G"}, {&channels[2], "M1_B"}};
    const Image back = starbench::combine_channels(sources, starbench::plain_channel_mix());
    CHECK(same_samples(back.samples(), colour.samples()));

    CHECK_THROWS_WITH(starbench::split_channels(channels[0], "M1_R"),
                      ContainsSubstring("'M1_R' has 1 channel; a colour image has three"));
    CHECK(starbench::colour_channel_suffix(0) == "R");
    CHECK(starbench::colour_channel_suffix(2) == "B");
}

TEST_CASE("channels: luminance and lightness of a colour image", "[channels]") {
    Image colour(3, 1, 3);
    const std::vector<std::array<float, 3>> pixels{
        {0.2F, 0.5F, 0.9F}, {0.4F, 0.4F, 0.4F}, {std::numeric_limits<float>::quiet_NaN(), 0, 0}};
    for (std::size_t x = 0; x < pixels.size(); ++x) {
        for (std::size_t c = 0; c < 3; ++c) {
            colour.at(x, 0, c) = pixels[x][c];
        }
    }
    const Image luminance = starbench::extract_luminance(colour, "c", LuminanceKind::luminance);
    CHECK(luminance.at(0, 0) == static_cast<float>(0.2126 * 0.2F + 0.7152 * 0.5F + 0.0722 * 0.9F));
    CHECK(std::isnan(luminance.at(2, 0)));
    const Image lightness = starbench::extract_luminance(colour, "c", LuminanceKind::lightness);
    // A grey has its own lightness, within rounding.
    CHECK(std::abs(lightness.at(1, 0) - 0.4F) < 1e-6F);
    CHECK(std::isnan(lightness.at(2, 0)));
    // The lightness of the colour pixel, by hand: decode, Y with the BT.709 weights, encode.
    const auto decode = [](double v) {
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    const double y = 0.2126 * decode(0.2F) + 0.7152 * decode(0.5F) + 0.0722 * decode(0.9F);
    const double encoded = 1.055 * std::pow(y, 1.0 / 2.4) - 0.055;
    CHECK(std::abs(lightness.at(0, 0) - encoded) < 1e-6);
    CHECK_THAT(history_of(lightness).back(), ContainsSubstring("lightness of c"));
    for (const starbench::LuminanceKindInfo& info : starbench::luminance_kinds()) {
        CHECK(starbench::luminance_kind_from_identifier(info.identifier) == info.kind);
    }
    CHECK_THROWS_WITH(starbench::extract_luminance(Image(2, 2, 1), "mono"),
                      ContainsSubstring("'mono' has 1 channel"));
}

TEST_CASE("channels: replacing the lightness at strength 0 and 1", "[channels]") {
    const Image colour = uniform_image(256, 160, 11, 0.0F, 1.0F, 3);
    const Image luminance = uniform_image(256, 160, 12);

    // Strength 0 gives the colour image back: each sample within one unit in the last place,
    // or within 1e-14 near 0. Black, white and channels at 0 or 1 included.
    Image edges = colour;
    for (std::size_t c = 0; c < 3; ++c) {
        edges.at(0, 0, c) = 0.0F;
        edges.at(1, 0, c) = 1.0F;
    }
    edges.at(2, 0, 0) = 0.0F;
    edges.at(3, 0, 1) = 1.0F;
    edges.at(4, 0, 2) = 0.0F;
    edges.at(4, 0, 1) = 1.0F;
    const Image same = starbench::replace_lightness(edges, "rgb", luminance, "L", 0.0);
    std::size_t outside = 0;
    for (std::size_t i = 0; i < edges.sample_count(); ++i) {
        const float result = same.samples()[i];
        const float expected = edges.samples()[i];
        if (!(std::abs(result - expected) < 1e-14F ||
              (result > 0.0F && ulps(result, expected) <= 1))) {
            ++outside;
        }
    }
    CHECK(outside == 0);
    CHECK(same.at(0, 0, 0) == 0.0F);
    CHECK(same.at(1, 0, 2) == 1.0F);

    // Strength 1 gives every pixel the lightness of the luminance image: measured back.
    const Image replaced = starbench::replace_lightness(colour, "rgb", luminance, "L", 1.0);
    const Image measured = starbench::extract_luminance(replaced, "result");
    double worst_lightness = 0.0;
    for (std::size_t i = 0; i < luminance.sample_count(); ++i) {
        const double difference = std::abs(starbench::sample_lightness(measured.samples()[i]) -
                                           starbench::sample_lightness(luminance.samples()[i]));
        worst_lightness = std::max(worst_lightness, difference);
    }
    // L* runs from 0 to 100; a float sample near 1 is good to 6e-8, which is 1e-5 in L*.
    CHECK(worst_lightness < 1e-4);
    // Every channel stays within 0 to 1, where the colour and the luminance image are.
    for (const float sample : replaced.samples()) {
        CHECK((sample >= 0.0F && sample <= 1.0F));
    }

    // The extracted lightness put back at strength 1 gives the image back within rounding.
    const Image own = starbench::extract_luminance(colour, "rgb");
    const Image back = starbench::replace_lightness(colour, "rgb", own, "rgb lightness", 1.0);
    double worst_sample = 0.0;
    for (std::size_t i = 0; i < colour.sample_count(); ++i) {
        worst_sample = std::max(
            worst_sample, static_cast<double>(std::abs(back.samples()[i] - colour.samples()[i])));
    }
    CHECK(worst_sample < 1e-5);

    // Half the strength lies between, in L*.
    const Image half = starbench::replace_lightness(colour, "rgb", luminance, "L", 0.5);
    const Image half_measured = starbench::extract_luminance(half, "half");
    const Image colour_lightness = starbench::extract_luminance(colour, "rgb");
    for (std::size_t i = 0; i < 1000; ++i) {
        const double expected = 0.5 * starbench::sample_lightness(colour_lightness.samples()[i]) +
                                0.5 * starbench::sample_lightness(luminance.samples()[i]);
        CHECK(std::abs(starbench::sample_lightness(half_measured.samples()[i]) - expected) < 1e-3);
    }
    CHECK(history_of(replaced).back() == "Starbench replace_lightness: CIE L* from L, strength 1");
}

TEST_CASE("channels: a grey image stays grey when its lightness is replaced", "[channels]") {
    const Image grey_plane = uniform_image(64, 40, 21, -0.1F, 1.2F);
    Image grey(64, 40, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = grey_plane.plane(0);
        std::copy(plane.begin(), plane.end(), grey.plane(c).begin());
    }
    const Image luminance = uniform_image(64, 40, 22, -0.1F, 1.2F);
    for (const double strength : {0.0, 0.3, 1.0}) {
        const Image result = starbench::replace_lightness(grey, "grey", luminance, "L", strength);
        CHECK(same_samples(result.plane(0), result.plane(1)));
        CHECK(same_samples(result.plane(0), result.plane(2)));
    }
}

TEST_CASE("channels: pixels without a value in the lightness replacement", "[channels]") {
    Image colour = uniform_image(4, 1, 31, 0.0F, 1.0F, 3);
    Image luminance = uniform_image(4, 1, 32);
    colour.at(0, 0, 1) = std::numeric_limits<float>::quiet_NaN();
    luminance.at(1, 0) = std::numeric_limits<float>::quiet_NaN();
    colour.at(2, 0, 2) = std::numeric_limits<float>::infinity();
    const Image result = starbench::replace_lightness(colour, "rgb", luminance, "L", 0.7);
    for (std::size_t x = 0; x < 3; ++x) {
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::isnan(result.at(x, 0, c)));
        }
    }
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::isfinite(result.at(3, 0, c)));
    }
}

TEST_CASE("channels: lightness replacements that cannot be made are refused", "[channels]") {
    const Image colour = uniform_image(8, 6, 1, 0.0F, 1.0F, 3);
    const Image luminance = uniform_image(8, 6, 2);
    const Image wide = uniform_image(9, 6, 3);
    CHECK_THROWS_WITH(starbench::replace_lightness(colour, "rgb", wide, "L.fits", 1.0),
                      ContainsSubstring("'L.fits' is 9 x 6 pixels, but 'rgb' is 8 x 6 pixels"));
    CHECK_THROWS_WITH(starbench::replace_lightness(luminance, "mono", luminance, "L", 1.0),
                      ContainsSubstring("'mono' has 1 channel"));
    CHECK_THROWS_WITH(starbench::replace_lightness(colour, "rgb", colour, "L", 1.0),
                      ContainsSubstring("'L' has 3 channels"));
    for (const double strength : {-0.1, 1.5, std::numeric_limits<double>::quiet_NaN()}) {
        CHECK_THROWS_AS(starbench::replace_lightness(colour, "rgb", luminance, "L", strength),
                        starbench::ParameterError);
    }
    CHECK(starbench::lightness_replacement_problem(colour, "rgb", luminance, "L", 0.5).empty());
}

TEST_CASE("channels: results do not depend on the number of threads", "[channels]") {
    Image colour = starbench::test::varied_image(311, 257, 3, 41);
    starbench::test::add_special_values(colour, 3);
    const Image luminance = uniform_image(311, 257, 42);
    std::vector<Image> planes = starbench::split_channels(colour, "c");
    const std::vector<ChannelSource> sources{
        {&planes[0], "a"}, {&planes[1], "b"}, {&planes[2], "c"}};
    ChannelMix mix;
    mix.weights = {std::vector<double>{0.5, 0.25, 0.25}, std::vector<double>{0.0, 1.0, 0.3},
                   std::vector<double>{0.1, 0.0, 0.9}};
    const Image one = starbench::combine_channels(sources, mix, threads(1));
    const Image many = starbench::combine_channels(sources, mix, threads(8));
    CHECK(starbench::test::identical(one, many));
    CHECK(starbench::test::identical(
        starbench::replace_lightness(colour, "c", luminance, "L", 0.6, threads(1)),
        starbench::replace_lightness(colour, "c", luminance, "L", 0.6, threads(7))));
    for (const LuminanceKind kind : {LuminanceKind::lightness, LuminanceKind::luminance}) {
        CHECK(starbench::test::identical(
            starbench::extract_luminance(colour, "c", kind, threads(1)),
            starbench::extract_luminance(colour, "c", kind, threads(9))));
    }
}

TEST_CASE("channels: a cancelled combination throws", "[channels]") {
    const Image a = uniform_image(300, 300, 1);
    const std::vector<ChannelSource> sources{{&a, "a"}, {&a, "b"}, {&a, "c"}};
    std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::combine_channels(sources, starbench::plain_channel_mix(), context),
                    starbench::ProcessCancelled);
}
