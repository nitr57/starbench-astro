// SPDX-License-Identifier: GPL-3.0-or-later

// The process convert_to_srgb: known colours of three colour spaces, greys, values outside 0 to
// 1, pixels without a value, the profile of the result and what it refuses; and a document that
// applies it to every layer whatever is active or selected (ProcessDeclaration::every_layer).

#include "colour_profile_support.h"
#include "document_test_support.h"
#include "test_support.h"

#include "io/icc_profile.h"

#include <starbench/colour_profile.h>
#include <starbench/data_numbers.h>
#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#ifdef STARBENCH_TEST_XISF
#include <starbench/project_file.h>
#endif

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using Catch::Matchers::WithinAbs;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::Target;
using starbench::TargetPart;
using namespace starbench::test;

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}
const Process& convert() { return process("convert_to_srgb"); }

ParameterSet choice(const char* outside_colours) {
    ParameterSet parameters = convert().default_parameters();
    parameters.set("outside_colours", std::string(outside_colours));
    return parameters;
}

std::vector<std::byte> srgb_profile() {
    return starbench::detail::icc_profile(starbench::detail::IccProfileKind::srgb);
}

/// An image of the pixels side by side, with a profile.
Image row_of(const std::vector<std::array<float, 3>>& pixels, const ProfileParts& profile) {
    Image image(pixels.size(), 1, 3);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            image.plane(c)[i] = pixels[i][c];
        }
    }
    image.metadata().icc_profile = profile_bytes(profile);
    return image;
}

Image converted(Image image, const char* outside_colours = "keep") {
    convert().apply(image, choice(outside_colours));
    return image;
}

/// The samples of varied_image with a header without a profile of a colour space.
Image layer_image(unsigned seed) {
    Image image = varied_image(17, 11, 3, seed);
    image.metadata().icc_profile = profile_bytes(adobe_rgb());
    return image;
}

bool same_samples(const Image& a, const Image& b) {
    return a.sample_count() == b.sample_count() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.sample_count() * sizeof(float)) ==
               0;
}

/// A document in Adobe RGB with everything the conversion walks through or must leave alone.
/// From the bottom: the base, a copy that shares its pixels, a layer with a mask in a group, an
/// adjustment layer, a hidden layer. The adjustment layer is active, and a selection is on.
struct Layered {
    Document document{layer_image(1)};
    LayerId base{};
    LayerId copy{};
    LayerId in_group{};
    LayerId adjustment{};
    LayerId hidden{};

    Layered() {
        base = document.active_layer();
        copy = document.duplicate_layer(base);
        in_group = document.add_pixel_layer(layer_image(2), "Stars", 2);
        document.set_layer_mask(in_group, weight_image(17, 11, 3));
        document.group_layer(in_group, "Group");
        adjustment = document.add_adjustment_layer(
            process("invert"), process("invert").default_parameters(), "Invert", 4);
        hidden = document.add_pixel_layer(layer_image(4), "Hidden", document.layer_count());
        document.set_layer_visible(hidden, false);
        document.set_selection(weight_image(17, 11, 9));
        document.set_active_layer(adjustment);
        REQUIRE(document.pixel_layers().size() == 4);
        REQUIRE(document.layer(base).pixels() == document.layer(copy).pixels());
    }

    /// Whether every pixel layer of result holds what the process gives for its pixels alone,
    /// each with the profile the document had before.
    void check_converted(const Document& result, const ParameterSet& parameters) const {
        for (const LayerId id : document.pixel_layers()) {
            CAPTURE(document.layer(id).name());
            Image alone = *document.layer(id).pixels();
            alone.metadata() = document.metadata();
            convert().apply(alone, parameters);
            CHECK(same_samples(*result.layer(id).pixels(), alone));
        }
        ImageMetadata expected = document.metadata();
        expected.icc_profile = srgb_profile();
        CHECK(result.metadata() == expected);
    }
};

} // namespace

TEST_CASE("convert_to_srgb gives known colours of three colour spaces", "[convert_to_srgb]") {
    // Computed with numpy, apart from the engine, from the published numbers of
    // colour_profile_support.h rounded to 1 / 65536 as a profile stores them: the tone curve, the
    // colorants, the inverse of the colorants of sRGB (from the chromaticities of
    // IEC 61966-2-1 and the Bradford matrix), rows divided by their sums, the curve of sRGB. The
    // last colour lies outside 0 to 1 itself.
    const std::vector<std::array<float, 3>> colours{{0.8F, 0.3F, 0.2F},
                                                    {0.2F, 0.7F, 0.4F},
                                                    {0.1F, 0.2F, 0.9F},
                                                    {0.0F, 1.0F, 0.0F},
                                                    {1.2F, 0.5F, -0.1F}};
    using Colours = std::array<std::array<double, 3>, 5>;
    struct Known {
        ProfileParts profile;
        Colours kept;
        Colours desaturated;
    };
    const std::vector<Known> known{{adobe_rgb(),
                                    {{{0.9201246, 0.2950360, 0.1800939},
                                      {-0.4116859, 0.7058664, 0.3802285},
                                      {-0.0353574, 0.1864405, 0.9192189},
                                      {-0.6639317, 0.9999962, -0.2291853},
                                      {1.3536563, 0.5039871, -0.1330157}}},
                                    {{{0.9201246, 0.2950360, 0.1800939},
                                      {0.0, 0.6715113, 0.4591476},
                                      {0.0, 0.1921773, 0.9069556},
                                      {0.0, 0.9334834, 0.5035928},
                                      {1.0, 0.7173023, 0.6681641}}}},
                                   {display_p3(),
                                    {{{0.8667399, 0.2501399, 0.1461783},
                                      {-0.2722067, 0.7121131, 0.3656514},
                                      {0.0592900, 0.2031262, 0.9366970},
                                      {-0.5116179, 1.0182554, -0.3106577},
                                      {1.2958579, 0.4356849, -0.2662655}}},
                                    {{{0.8667399, 0.2501399, 0.1461783},
                                      {0.0, 0.6972747, 0.4153274},
                                      {0.0592900, 0.2031262, 0.9366970},
                                      {0.0, 0.9804401, 0.3662304},
                                      {1.0, 0.6387771, 0.5678930}}}},
                                   {prophoto_rgb(),
                                    {{{1.1070688, -0.1144345, 0.2231684},
                                      {-0.6093522, 0.8180321, 0.4127867},
                                      {-0.5485485, 0.2760115, 0.9788062},
                                      {-0.8690759, 1.0957237, -0.4279295},
                                      {1.5212494, 0.2081809, -0.3020169}}},
                                    {{{1.0, 0.2702494, 0.3469181},
                                      {0.0, 0.7517689, 0.5438067},
                                      {0.0, 0.2676115, 0.5046591},
                                      {0.0, 0.9872570, 0.5700360},
                                      {1.0, 0.7121126, 0.6962720}}}}};
    for (const Known& each : known) {
        const Image image = row_of(colours, each.profile);
        const Image kept = converted(image);
        const Image desaturated = converted(image, "desaturate");
        for (std::size_t i = 0; i < colours.size(); ++i) {
            for (std::size_t c = 0; c < 3; ++c) {
                CAPTURE(each.kept[0][0], i, c);
                CHECK_THAT(kept.plane(c)[i], WithinAbs(each.kept[i][c], 1e-6));
                CHECK_THAT(desaturated.plane(c)[i], WithinAbs(each.desaturated[i][c], 1e-6));
                CHECK((desaturated.plane(c)[i] >= 0.0F && desaturated.plane(c)[i] <= 1.0F));
            }
        }
    }
}

TEST_CASE("convert_to_srgb decodes each channel with its own tone curve", "[convert_to_srgb]") {
    // Computed as above; red has the exponent 461 / 256, green 563 / 256, blue the curve of sRGB.
    ProfileParts parts = adobe_rgb();
    parts.set("rTRC", gamma_curve(461));
    parts.set("bTRC", srgb_formula_curve());
    const std::vector<std::array<float, 3>> colours{
        {0.8F, 0.3F, 0.2F}, {0.2F, 0.7F, 0.4F}, {0.5F, 0.5F, 0.5F}, {1.0F, 1.0F, 1.0F}};
    constexpr std::array<std::array<double, 3>, 4> expected{{{0.9581468, 0.2950359, 0.1947501},
                                                             {-0.3570327, 0.7058664, 0.3795439},
                                                             {0.5966150, 0.5039927, 0.4998328},
                                                             {1.0, 1.0, 1.0}}};
    const Image result = converted(row_of(colours, parts));
    for (std::size_t i = 0; i < colours.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(i, c);
            CHECK_THAT(result.plane(c)[i], WithinAbs(expected[i][c], 1e-6));
        }
    }
}

TEST_CASE("convert_to_srgb converts a profile whose curves do not end at 1 as it is written",
          "[convert_to_srgb]") {
    // The red curve ends at 65435 / 65535, and the colorants make up for it: white is white
    // through the curves and the matrix of ICC.1:2022, annex F.3, together. Dividing the rows by
    // their sums would take red to 0.999062. Computed with numpy as above, without that division.
    const auto in_profile = [](int value) { return static_cast<double>(value) / 65536.0; };
    const Colorants colorants{{{in_profile(40021), in_profile(13453), in_profile(9777)},
                               {in_profile(20420), in_profile(41004), in_profile(4143)},
                               {in_profile(1278), in_profile(3989), in_profile(48796)}}};
    ProfileParts parts = matrix_profile("Test", colorants, identity_curve());
    parts.set("rTRC", table_curve({0.0, 65435.0 / 65535.0}));
    const Image image = row_of({{1.0F, 1.0F, 1.0F}, {0.5F, 0.5F, 0.5F}, {0.0F, 0.0F, 0.0F}}, parts);
    constexpr std::array<double, 3> white{1.0000029, 0.9999973, 1.0000041};
    constexpr std::array<double, 3> grey{0.7353592, 0.7353549, 0.7353601};
    const Image kept = converted(image);
    const Image desaturated = converted(image, "desaturate");
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK_THAT(kept.plane(c)[0], WithinAbs(white[c], 2e-7));
        CHECK_THAT(kept.plane(c)[1], WithinAbs(grey[c], 2e-7));
        CHECK_THAT(desaturated.plane(c)[0], WithinAbs(1.0, 3e-6));
        CHECK_THAT(desaturated.plane(c)[1], WithinAbs(grey[c], 2e-7));
    }
}

TEST_CASE("convert_to_srgb keeps white white, black black and greys grey", "[convert_to_srgb]") {
    std::vector<std::array<float, 3>> greys;
    for (const float v : {0.0F, 0.001F, 0.02F, 0.18F, 0.5F, 0.9F, 1.0F, 1.5F, -0.3F}) {
        greys.push_back({v, v, v});
    }
    for (const ProfileParts& profile : {adobe_rgb(), display_p3(), prophoto_rgb()}) {
        for (const char* outside : {"keep", "desaturate"}) {
            const Image result = converted(row_of(greys, profile), outside);
            for (std::size_t i = 0; i < greys.size(); ++i) {
                CAPTURE(outside, i);
                CHECK(result.plane(0)[i] == result.plane(1)[i]);
                CHECK(result.plane(1)[i] == result.plane(2)[i]);
            }
            CHECK(result.plane(0)[0] == 0.0F);
            CHECK(result.plane(0)[6] == 1.0F);
            // Beyond white and black there is no paler colour of the same luminance: desaturated
            // they become white and black.
            const bool keep = std::string_view(outside) == "keep";
            CHECK((keep ? result.plane(0)[7] > 1.3F : result.plane(0)[7] == 1.0F));
            CHECK((keep ? result.plane(0)[8] < -0.2F : result.plane(0)[8] == 0.0F));
        }
    }
    // A profile whose colorants add up to another white is converted as it is written: nine
    // tenths of the light of white, 1.055 * 0.9^(1 / 2.4) - 0.055.
    Colorants dimmer = adobe_rgb_colorants;
    for (auto& row : dimmer) {
        for (double& value : row) {
            value *= 0.9;
        }
    }
    const Image dim =
        converted(row_of({{1.0F, 1.0F, 1.0F}}, matrix_profile("Dim", dimmer, gamma_curve(563))));
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK_THAT(dim.plane(c)[0], WithinAbs(0.954687, 0.0001));
    }
}

TEST_CASE("convert_to_srgb gives a pixel without a value none in all three channels",
          "[convert_to_srgb]") {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float infinite = std::numeric_limits<float>::infinity();
    std::vector<std::array<float, 3>> pixels;
    for (const float value : {nan, infinite, -infinite}) {
        for (std::size_t c = 0; c < 3; ++c) {
            std::array<float, 3> pixel{0.2F, 0.3F, 0.4F};
            pixel[c] = value;
            pixels.push_back(pixel);
        }
    }
    pixels.push_back({0.2F, 0.3F, 0.4F});
    for (const char* outside : {"keep", "desaturate"}) {
        const Image result = converted(row_of(pixels, adobe_rgb()), outside);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i + 1 < pixels.size(); ++i) {
                CAPTURE(outside, i, c);
                CHECK(std::isnan(result.plane(c)[i]));
            }
            CHECK(std::isfinite(result.plane(c)[pixels.size() - 1]));
        }
    }
}

TEST_CASE("convert_to_srgb gives a pixel whose result is no number none in all three channels",
          "[convert_to_srgb]") {
    // An exponent of 65535 / 256: 50 to that power is beyond the largest number.
    ProfileParts parts = adobe_rgb();
    for (const char* tag : {"rTRC", "gTRC", "bTRC"}) {
        parts.set(tag, gamma_curve(65535));
    }
    for (const char* outside : {"keep", "desaturate"}) {
        const Image result = converted(
            row_of({{50.0F, 0.5F, 0.5F}, {0.5F, 0.5F, 0.5F}, {0.5F, 0.5F, 0.5F}}, parts), outside);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(outside, c);
            CHECK(std::isnan(result.plane(c)[0]));
            CHECK(std::isfinite(result.plane(c)[1]));
        }
    }
}

TEST_CASE("convert_to_srgb gives a result in 0 to 1 unless it is told to keep colours",
          "[convert_to_srgb]") {
    CHECK(convert().default_parameters() == choice("desaturate"));
    // Samples from -2 to 3, further out than any picture.
    Image image = varied_image(61, 47, 3, 21);
    for (float& sample : image.samples()) {
        sample = std::isnan(sample) ? 0.5F : 5.0F * sample - 2.0F;
    }
    // A third of the pixels goes back into the range, so that the image is not taken for one in
    // data numbers.
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < image.plane_size(); i += 3) {
            image.plane(c)[i] = std::clamp(image.plane(c)[i], 0.0F, 1.0F);
        }
    }
    for (const ProfileParts& profile : {adobe_rgb(), display_p3(), prophoto_rgb()}) {
        image.metadata().icc_profile = profile_bytes(profile);
        const Image result = converted(image, "desaturate");
        CHECK(std::all_of(result.samples().begin(), result.samples().end(),
                          [](float v) { return v >= 0.0F && v <= 1.0F; }));
        const Image kept = converted(image);
        CHECK(std::any_of(kept.samples().begin(), kept.samples().end(),
                          [](float v) { return v > 1.0F; }));
    }
}

TEST_CASE("convert_to_srgb refuses to keep colours that would count as data numbers",
          "[convert_to_srgb]") {
    const auto refuses = [](Image image, const char* channel) {
        const Image before = image;
        CHECK_THROWS_MATCHES(convert().apply(image, choice("keep")), ProcessError,
                             MessageMatches(ContainsSubstring("Choose Desaturate") &&
                                            ContainsSubstring("outside_colours: desaturate") &&
                                            ContainsSubstring(channel)));
        CHECK(identical(image, before));
        CHECK_NOTHROW(convert().apply(image, choice("desaturate")));
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK_FALSE(starbench::in_data_numbers(image.plane(c)));
        }
    };
    constexpr std::array<float, 3> magenta{1.0F, 0.0F, 1.0F};
    constexpr std::array<float, 3> green{0.0F, 1.0F, 0.0F};
    constexpr std::array<float, 3> black{};
    // Two channels above 1, and more than half of the samples of all three together.
    refuses(row_of({magenta, magenta, magenta}, adobe_rgb()), "red");
    // One channel alone, a third of all samples; Display P3 takes green above 1.
    refuses(row_of({green, green}, display_p3()), "green");
    // More than half of a channel, not half; pixels without a value do not count.
    refuses(row_of({magenta, magenta, black}, adobe_rgb()), "red");
    CHECK_NOTHROW(converted(row_of({magenta, black}, adobe_rgb())));
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    refuses(row_of({magenta, magenta, black, {nan, 0.0F, 0.0F}}, adobe_rgb()), "red");
}

TEST_CASE("convert_to_srgb gives the image the sRGB profile and keeps the rest of the header",
          "[convert_to_srgb]") {
    Image image = layer_image(5);
    image.metadata().display_function = starbench::DisplayFunction{};
    ImageMetadata expected = image.metadata();
    expected.icc_profile = srgb_profile();
    const Image result = converted(image);
    CHECK(result.metadata() == expected);
    const auto profile = starbench::image_colour_profile(result);
    REQUIRE(profile);
    CHECK(profile->kind == starbench::ColourProfileKind::srgb);

    // The channels after the third stay, bit for bit; two channels and one are refused.
    Image four = varied_image(17, 11, 4, 6);
    add_special_values(four, 7);
    four.metadata().icc_profile = profile_bytes(adobe_rgb());
    const Image four_converted = converted(four);
    CHECK(std::memcmp(four.plane(3).data(), four_converted.plane(3).data(),
                      four.plane_size() * sizeof(float)) == 0);
    Image three(17, 11, 3);
    std::copy_n(four.samples().begin(), three.sample_count(), three.samples().begin());
    three.metadata() = four.metadata();
    three = converted(three);
    CHECK(std::memcmp(three.samples().data(), four_converted.samples().data(),
                      three.sample_count() * sizeof(float)) == 0);
    for (const std::size_t channels : {1U, 2U}) {
        CAPTURE(channels);
        Image fewer = varied_image(5, 4, channels, 8);
        fewer.metadata().icc_profile = profile_bytes(adobe_rgb());
        const Image before = fewer;
        CHECK_THROWS_WITH(convert().apply(fewer, choice("keep")),
                          ContainsSubstring("red, green and blue"));
        CHECK(identical(fewer, before));
    }
}

TEST_CASE("convert_to_srgb refuses what it need not or cannot convert", "[convert_to_srgb]") {
    const auto refuses = [](const std::vector<std::byte>& profile, const std::string& words) {
        Image image = varied_image(9, 7, 3, 3);
        image.metadata().icc_profile = profile;
        const Image before = image;
        CHECK_THROWS_MATCHES(
            convert().apply(image, choice("keep")), ProcessError,
            MessageMatches(ContainsSubstring(words) && ContainsSubstring("Convert to sRGB")));
        CHECK(identical(image, before));
    };
    refuses({}, "no colour profile");
    refuses(srgb_profile(), "is sRGB already");
    ProfileParts tables = adobe_rgb();
    refuses(profile_bytes(tables.set("A2B0", "mft2")), "converts with tables");
    ProfileParts cmyk = adobe_rgb();
    cmyk.colour_space = "CMYK";
    refuses(profile_bytes(cmyk), "CMYK colours, not RGB");
    refuses({std::byte{1}, std::byte{2}}, "is damaged");
    // Twice in a row: the first gave the image an sRGB profile.
    Image twice = converted(layer_image(1));
    const Image once = twice;
    CHECK_THROWS_WITH(convert().apply(twice, choice("keep")), ContainsSubstring("sRGB already"));
    CHECK(identical(twice, once));
    // Counts of 0 to 65535 are no encoded colours.
    Image counts = layer_image(1);
    for (float& sample : counts.samples()) {
        sample *= 65535.0F;
    }
    CHECK_THROWS_AS(convert().apply(counts, choice("keep")), ProcessError);
}

TEST_CASE("convert_to_srgb says how many pixels lay outside sRGB", "[convert_to_srgb]") {
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    context.cautions = [](std::string_view caution) { FAIL_CHECK(caution); };
    // Two colours that sRGB lacks, two it holds (white on the edge of both), two that lay
    // outside before and one without a value.
    Image image = row_of({{0.0F, 1.0F, 0.0F},
                          {0.2F, 0.7F, 0.4F},
                          {0.8F, 0.3F, 0.2F},
                          {1.0F, 1.0F, 1.0F},
                          {1.2F, 0.5F, -0.1F},
                          {1.5F, 1.5F, 1.5F},
                          {std::numeric_limits<float>::quiet_NaN(), 0.0F, 0.0F}},
                         adobe_rgb());
    Image kept = image;
    convert().apply(kept, choice("keep"), context);
    Image desaturated = image;
    convert().apply(desaturated, choice("desaturate"), context);
    Image grey = row_of({{0.5F, 0.5F, 0.5F}}, adobe_rgb());
    convert().apply(grey, choice("keep"), context);
    grey = row_of({{0.5F, 0.5F, 0.5F}}, adobe_rgb());
    convert().apply(grey, choice("desaturate"), context);
    // One pixel, and one that lies outside by less than a step of 16 bits.
    Image one = row_of({{0.0F, 1.0F, 0.0F}, {0.0F, 0.001F, 0.0F}}, adobe_rgb());
    convert().apply(one, choice("desaturate"), context);
    REQUIRE(messages.size() == 5);
    CHECK(messages[0] == "Convert to sRGB: converted from the colour profile \"Adobe RGB "
                         "(1998)\". 2 pixels have colours that sRGB does not hold: values below "
                         "0 or above 1 were kept.");
    // Desaturate changes the two that lay outside before as well.
    CHECK_THAT(messages[1],
               ContainsSubstring(" 4 pixels lay outside 0 to 1 in sRGB and were changed to fit."));
    CHECK_THAT(messages[2],
               ContainsSubstring("No pixel left the range 0 to 1 by more than 1/65535."));
    CHECK_THAT(messages[3], ContainsSubstring("No pixel lay outside 0 to 1 by more than 1/65535."));
    CHECK_THAT(messages[4],
               ContainsSubstring(" 1 pixel lay outside 0 to 1 in sRGB and was changed to fit."));
}

TEST_CASE("convert_to_srgb does not depend on the threads, reports progress and can be cancelled",
          "[convert_to_srgb]") {
    // The checks that tests/process_test.cpp makes for the processes that take any image.
    Image image = varied_image(301, 203, 3, 11);
    add_special_values(image, 12);
    image.metadata().icc_profile = profile_bytes(display_p3());
    for (const char* outside : {"keep", "desaturate"}) {
        std::vector<Image> results;
        for (const unsigned threads : {1U, 2U, 7U}) {
            ExecutionContext context;
            context.thread_limit = threads;
            std::vector<double> fractions;
            context.progress = [&](double fraction) { fractions.push_back(fraction); };
            Image result = image;
            convert().apply(result, choice(outside), context);
            results.push_back(std::move(result));
            REQUIRE_FALSE(fractions.empty());
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            CHECK(fractions.back() == 1.0);
        }
        CHECK(identical(results[0], results[1]));
        CHECK(identical(results[0], results[2]));
    }
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double) { cancel = true; };
    Image result = image;
    CHECK_THROWS_AS(convert().apply(result, choice("keep"), context), ProcessCancelled);
    CHECK(identical(result, image));
}

// --- Documents ----------------------------------------------------------------------------------

TEST_CASE("a document converts every layer with the profile it had, whatever is active or selected",
          "[convert_to_srgb][document]") {
    const char* outside = GENERATE_COPY("keep", "desaturate");
    CAPTURE(outside);
    const Layered layered;
    Document document = layered.document;
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    // By the target rule, with a target, and as a step on all layers: the same.
    SECTION("without a target") { document.apply(convert(), choice(outside)); }
    SECTION("with a target") {
        document.apply(convert(), choice(outside), Target{layered.hidden, TargetPart::pixels});
    }
    SECTION("on all layers") { document.apply_to_all_layers(convert(), choice(outside)); }

    layered.check_converted(document, choice(outside));
    REQUIRE(document.history().size() == steps + 1);
    const auto& step = document.history().back();
    CHECK(step.kind == starbench::StepKind::process);
    CHECK_FALSE(step.target);
    CHECK(step.replayable);
    REQUIRE(step.process);
    CHECK(step.process->all_layers);
    CHECK(step.description == "Convert to sRGB on all 4 layers");
    // The copy still shares its pixels. Masks, the selection, the active layer and the
    // adjustment layer are as they were.
    CHECK(document.layer(layered.base).pixels() == document.layer(layered.copy).pixels());
    const auto after = snapshot(document);
    auto expected = before;
    for (std::size_t i = 0; i < expected.layers.size(); ++i) {
        expected.layers[i].pixels = after.layers[i].pixels;
    }
    expected.metadata = after.metadata;
    CHECK(same_state(after, expected));

    document.undo();
    CHECK(same_state(snapshot(document), before));
    document.redo();
    CHECK(same_state(snapshot(document), after));

    // Replayed on the document before, by the target rule, with a target, and from a step that
    // does not say that it acted on all layers.
    auto sequence = starbench::process_sequence(std::span(&document.history().back(), 1));
    for (const bool marked : {true, false}) {
        CAPTURE(marked);
        sequence.steps.front().all_layers = marked;
        Document replayed = layered.document;
        replayed.replay(sequence);
        CHECK(same_state(snapshot(replayed), after));
        Document targeted = layered.document;
        targeted.replay(sequence, Target{layered.base, TargetPart::pixels});
        CHECK(same_state(snapshot(targeted), after));
    }
}

TEST_CASE("a document of one layer names the conversion by its label alone",
          "[convert_to_srgb][document]") {
    Document document(layer_image(1));
    document.set_selection(weight_image(17, 11, 2));
    document.apply(convert(), convert().default_parameters());
    CHECK(document.history().back().description == "Convert to sRGB");
    CHECK(same_samples(*document.layer_at(0).pixels(), converted(layer_image(1), "desaturate")));
}

TEST_CASE("the history computes a conversion again with the profile it had",
          "[convert_to_srgb][document][storage]") {
    starbench::HistorySettings settings;
    settings.memory_budget = 0;
    settings.directory = fresh_directory("convert-to-srgb-storage");
    settings.recompute_limit = 1e9;
    const starbench::HistoryStorage storage(settings);
    Document document(layer_image(1), storage);
    document.add_pixel_layer(layer_image(2), "Stars", 1);
    document.set_selection(weight_image(17, 11, 9));
    document.apply(convert(), convert().default_parameters());
    const std::size_t position = document.history_position();
    const auto after = snapshot(document);
    const Process& invert = process("invert");
    document.clear_selection();
    for (const LayerId id : document.pixel_layers()) {
        document.apply(invert, invert.default_parameters(), Target{id, TargetPart::pixels});
    }
    storage.wait_until_idle();
    CHECK(document.state_info(position).location == starbench::StateLocation::recomputed);
    document.undo();
    document.undo();
    document.undo();
    CHECK(same_state(snapshot(document), after));
}

#ifdef STARBENCH_TEST_XISF
TEST_CASE("a project keeps a converted document and one that waits for it",
          "[convert_to_srgb][document][project]") {
    const auto directory = fresh_directory("convert-to-srgb-project");
    Layered layered;
    Document expected = layered.document;
    expected.apply(convert(), choice("desaturate"));
    // Converted, saved and opened: the pixels, the profile and the step.
    starbench::save_project(expected, expected.flattened_image(), directory / "after.xisf");
    const auto after = starbench::read_project(directory / "after.xisf");
    REQUIRE(after.document);
    CHECK(same_state(snapshot(*after.document), snapshot(expected)));
    REQUIRE_FALSE(after.document->archive().steps.empty());
    const auto& kept = after.document->archive().steps.back();
    REQUIRE(kept.process);
    CHECK(kept.process == expected.history().back().process);
    // Saved, opened and converted, also by the step kept in the other project.
    starbench::save_project(layered.document, layered.document.flattened_image(),
                            directory / "before.xisf");
    for (const bool by_replay : {false, true}) {
        CAPTURE(by_replay);
        auto before = starbench::read_project(directory / "before.xisf");
        REQUIRE(before.document);
        if (by_replay) {
            before.document->replay(starbench::process_sequence(std::span(&kept, 1)));
        } else {
            before.document->apply(convert(), choice("desaturate"));
        }
        CHECK(same_state(snapshot(*before.document), snapshot(expected)));
    }
}
#endif

TEST_CASE("the conversion is no adjustment layer and acts on no mask and no selection",
          "[convert_to_srgb][document]") {
    Layered layered;
    Document& document = layered.document;
    const ParameterSet parameters = convert().default_parameters();
    CHECK(starbench::all_layers_exclusion(convert().declaration()) ==
          starbench::AllLayersExclusion::none);
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    CHECK_THROWS_MATCHES(document.add_adjustment_layer(convert(), parameters, "sRGB", 1),
                         ProcessError,
                         MessageMatches(ContainsSubstring("cannot be an adjustment layer")));
    const Target mask{layered.in_group, TargetPart::mask};
    CHECK_THROWS_MATCHES(document.apply(convert(), parameters, mask), DocumentError,
                         MessageMatches(ContainsSubstring("not on a mask")));
    CHECK_THROWS_AS(document.apply_to_selection(convert(), parameters), ProcessError);
    CHECK_THROWS_AS(document.apply(convert(), parameters, Target{LayerId{999}, TargetPart::pixels}),
                    DocumentError);
    CHECK(same_state(snapshot(document), before));
    // While the mask is chosen (Edit Mask), by the target rule.
    document.set_active_layer(layered.in_group, true);
    const auto chosen = snapshot(document);
    CHECK_THROWS_MATCHES(document.apply(convert(), parameters), DocumentError,
                         MessageMatches(ContainsSubstring("not on a mask")));
    CHECK(same_state(snapshot(document), chosen));
    CHECK(document.history().size() == steps);
    // A sequence without the mark that it acted on all layers, with a mask named as the target:
    // Edit Mask is off, so only the name of the mask refuses it.
    document.set_active_layer(layered.base);
    const auto pixels = snapshot(document);
    const starbench::ProcessSequence unmarked{
        {starbench::ProcessStep::from_parameters(parameters, "Convert to sRGB")}};
    CHECK_THROWS_MATCHES(document.replay(unmarked, mask), DocumentError,
                         MessageMatches(ContainsSubstring("not on a mask")));
    CHECK(same_state(snapshot(document), pixels));
}

TEST_CASE("Edit Mask refuses the conversion only where the target rule names the mask",
          "[convert_to_srgb][document]") {
    const Layered layered;
    const ParameterSet parameters = convert().default_parameters();
    Document document = layered.document;
    document.set_active_layer(layered.in_group, true);
    REQUIRE(document.mask_selected());
    const auto check = [&](const Document& result) {
        layered.check_converted(result, parameters);
        CHECK(result.mask_selected());
        CHECK(result.active_layer() == layered.in_group);
        CHECK(result.layer(layered.in_group).mask() ==
              layered.document.layer(layered.in_group).mask());
    };
    Document expected = layered.document;
    expected.apply(convert(), parameters);
    const auto recorded = starbench::process_sequence(std::span(&expected.history().back(), 1));
    REQUIRE(recorded.steps.front().all_layers);
    auto unmarked = recorded;
    unmarked.steps.front().all_layers = false;

    SECTION("the pixels of a layer named") {
        document.apply(convert(), parameters, Target{layered.in_group, TargetPart::pixels});
        check(document);
    }
    SECTION("as a step on all layers") {
        document.apply_to_all_layers(convert(), parameters);
        check(document);
    }
    SECTION("replayed") {
        for (const auto& sequence : {recorded, unmarked}) {
            Document replayed = document;
            replayed.replay(sequence);
            check(replayed);
            Document targeted = document;
            targeted.replay(sequence, Target{layered.base, TargetPart::pixels});
            check(targeted);
        }
    }
    SECTION("replayed with the mask as the target, which a step on all layers does not read") {
        const Target mask{layered.in_group, TargetPart::mask};
        document.replay(recorded, mask);
        check(document);
        Document refused = layered.document;
        CHECK_THROWS_AS(refused.replay(unmarked, mask), DocumentError);
    }
}

TEST_CASE("the conversion needs no pixel layer that the target rule could name",
          "[convert_to_srgb][document]") {
    // An adjustment layer below every pixel layer.
    Document document(layer_image(1));
    const LayerId lowest = document.add_adjustment_layer(
        process("invert"), process("invert").default_parameters(), "Invert", 0);
    document.set_active_layer(lowest);
    CHECK_THROWS_AS(document.target(), DocumentError);
    document.apply(convert(), convert().default_parameters());
    CHECK(same_samples(*document.layer_at(1).pixels(), converted(layer_image(1), "desaturate")));
}

TEST_CASE("a conversion is computed again from a snapshot taken while Edit Mask was on",
          "[convert_to_srgb][document]") {
    Layered layered;
    Document& document = layered.document;
    document.set_active_layer(layered.in_group, true);
    document.add_snapshot("Before", document.render());
    document.set_active_layer(layered.in_group);
    document.apply(convert(), convert().default_parameters());
    const auto snapshots = document.archive().snapshots;
    REQUIRE(snapshots.size() == 1);
    // As the program does it (ImageSession::replay_steps): a copy of the snapshot, then the
    // recorded steps.
    Document again = *snapshots.front().document;
    REQUIRE(again.mask_selected());
    again.replay(starbench::process_sequence(std::span(&document.history().back(), 1)));
    again.set_active_layer(layered.in_group);
    CHECK(same_state(snapshot(again), snapshot(document)));
}

TEST_CASE("a conversion that fails or is cancelled in any layer changes no layer",
          "[convert_to_srgb][document]") {
    Layered layered;
    Document document = layered.document;
    SECTION("a layer whose kept colours would count as data numbers") {
        Image magenta(17, 11, 3);
        std::ranges::fill(magenta.plane(0), 1.0F);
        std::ranges::fill(magenta.plane(2), 1.0F);
        document.add_pixel_layer(std::move(magenta), "Magenta", document.layer_count());
        const auto before = snapshot(document);
        const std::size_t steps = document.history().size();
        CHECK_THROWS_MATCHES(document.apply(convert(), choice("keep")), ProcessError,
                             MessageMatches(ContainsSubstring("Choose Desaturate")));
        CHECK(same_state(snapshot(document), before));
        CHECK(document.history().size() == steps);
        CHECK_NOTHROW(document.apply(convert(), choice("desaturate")));
    }
    SECTION("a layer in data numbers") {
        Image counts = layer_image(7);
        for (float& sample : counts.samples()) {
            sample *= 65535.0F;
        }
        document.add_pixel_layer(std::move(counts), "Counts", document.layer_count());
        const auto before = snapshot(document);
        CHECK_THROWS_AS(document.apply(convert(), convert().default_parameters()), ProcessError);
        CHECK(same_state(snapshot(document), before));
    }
    SECTION("cancelled in each part of the run") {
        // At the end of the run the last layer has a process of its own, or takes the result of
        // the layer it shares its pixels with, after which only the document looks for a
        // cancellation.
        const bool shared = GENERATE(false, true);
        CAPTURE(shared);
        if (shared) {
            document = Document(layer_image(1));
            static_cast<void>(document.duplicate_layer(document.active_layer()));
        }
        // A step undone before stays there to be redone, and no step is added.
        document.apply(process("invert"), process("invert").default_parameters(),
                       Target{document.pixel_layers().front(), TargetPart::pixels});
        const auto inverted = snapshot(document);
        document.undo();
        const std::size_t steps = document.history().size();
        const std::size_t position = document.history_position();
        const auto before = snapshot(document);
        for (const double at : {0.0, 0.2, 0.3, 0.6, 0.8, 0.95, 1.0}) {
            CAPTURE(at);
            std::atomic<bool> cancel{false};
            ExecutionContext context;
            context.cancel = &cancel;
            context.progress = [&](double fraction) { cancel = cancel || fraction >= at; };
            CHECK_THROWS_AS(document.apply(convert(), convert().default_parameters(), context),
                            ProcessCancelled);
            CHECK(same_state(snapshot(document), before));
            CHECK(document.history().size() == steps);
            CHECK(document.history_position() == position);
            REQUIRE(document.can_redo());
        }
        document.redo();
        CHECK(same_state(snapshot(document), inverted));
    }
}

TEST_CASE("a conversion of several layers names the layer it speaks of and warns once",
          "[convert_to_srgb][document]") {
    Layered layered;
    Document& document = layered.document;
    ImageMetadata metadata = document.metadata();
    starbench::FluxScale scale;
    scale.channels.resize(3);
    for (starbench::FluxChannelScale& channel : scale.channels) {
        channel.zero_point = 21.5;
        channel.zero_point_error = 0.01;
        channel.pivot_wavelength = 550.0;
        channel.passband = "invented";
    }
    scale.pixel_scale = 2.0;
    scale.catalogue = "invented";
    starbench::write_flux_scale(metadata, scale);
    document.set_metadata(metadata);
    std::vector<std::string> messages;
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    context.cautions = [&](std::string_view caution) { cautions.emplace_back(caution); };
    document.apply(convert(), convert().default_parameters(), context);
    // The copy shares the result of the base and has nothing of its own to say.
    REQUIRE(messages.size() == 3);
    CHECK_THAT(messages[0],
               ContainsSubstring("Layer ") && ContainsSubstring(": Convert to sRGB: "));
    CHECK_THAT(messages[1], ContainsSubstring("Stars"));
    CHECK_THAT(messages[2], ContainsSubstring("Hidden"));
    CHECK(cautions.size() == 1);
    CHECK_FALSE(starbench::holds_flux_scale(document.metadata()));
}
