// SPDX-License-Identifier: GPL-3.0-or-later

// Add Narrowband (starbench/narrowband_colour.h): a one-channel image in a colour, into a colour
// image, against pixels computed by hand.

#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/narrowband_colour.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;

namespace {

const Process& add_narrowband() {
    return *starbench::find_process(starbench::add_narrowband_identifier);
}

/// The parameters with the source's name, the hue, the strength and the combination; the
/// background is taken as it is unless measured.
ParameterSet settings(const std::string& source, double hue, double strength,
                      const char* combination = "add", bool measured = false) {
    ParameterSet parameters = add_narrowband().default_parameters();
    parameters.set("source", source);
    parameters.set("hue", hue);
    parameters.set("strength", strength);
    parameters.set("blend", std::string(combination));
    parameters.set("background", std::string(measured ? "measured" : "none"));
    return parameters;
}

/// A context that gives the image under the name; the image must outlive it.
ExecutionContext reading(const std::string& name, const Image& image, unsigned threads = 0) {
    ExecutionContext context;
    context.thread_limit = threads;
    context.images = [name, &image](std::string_view wanted) -> std::shared_ptr<const Image> {
        if (wanted == name) {
            return {&image, [](const Image* /*image*/) {}};
        }
        return nullptr;
    };
    return context;
}

/// A colour image whose pixel i has the samples (r[i], g[i], b[i]).
Image colour_image(const std::vector<float>& r, const std::vector<float>& g,
                   const std::vector<float>& b, std::size_t width) {
    Image image(width, r.size() / width, 3);
    for (std::size_t i = 0; i < r.size(); ++i) {
        image.plane(0)[i] = r[i];
        image.plane(1)[i] = g[i];
        image.plane(2)[i] = b[i];
    }
    return image;
}

Image mono_image(const std::vector<float>& samples, std::size_t width) {
    Image image(width, samples.size() / width, 1);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        image.plane(0)[i] = samples[i];
    }
    return image;
}

Image applied(const Image& image, const ParameterSet& parameters, const std::string& name,
              const Image& source, unsigned threads = 0) {
    Image result = image;
    add_narrowband().apply(result, parameters, reading(name, source, threads));
    return result;
}

float as_float(double value) { return static_cast<float>(value); }

/// The value of a float in double precision.
double d(float value) { return static_cast<double>(value); }

/// Whether two images have the same samples, bit for bit.
bool same_samples(const Image& a, const Image& b) {
    Image first = a;
    Image second = b;
    first.metadata() = {};
    second.metadata() = {};
    return starbench::test::identical(first, second);
}

} // namespace

TEST_CASE("add narrowband: the declaration", "[add_narrowband]") {
    const auto& declaration = add_narrowband().declaration();
    CHECK(declaration.uses_images);
    CHECK_FALSE(declaration.settles_images);
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    CHECK(add_narrowband().images_read(settings("M42_Ha", 0.0, 1.0)) ==
          std::vector<std::string>{"M42_Ha"});
    // Without a source nothing is read, and the image stays as it is.
    CHECK_FALSE(add_narrowband().needs_images(add_narrowband().default_parameters()));
    const Image image = starbench::test::varied_image(9, 7, 3, 3);
    Image copy = image;
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&](std::string_view text) { cautions.emplace_back(text); };
    add_narrowband().apply(copy, add_narrowband().default_parameters(), context);
    CHECK(starbench::test::identical(copy, image));
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions.front(), ContainsSubstring("no source"));
}

TEST_CASE("add narrowband: adding in a colour, against pixels by hand", "[add_narrowband]") {
    const Image image = colour_image({0.1F, 0.9F, -0.2F, 0.0F}, {0.2F, 0.5F, 0.3F, 0.0F},
                                     {0.3F, 0.1F, 0.6F, 0.0F}, 2);
    const Image ha = mono_image({0.5F, 0.25F, 0.125F, 2.0F}, 2);
    // Red, strength 1: the red channel plus the source; green and blue stay bit for bit.
    const Image red = applied(image, settings("Ha", 0.0, 1.0), "Ha", ha);
    CHECK(red.plane(0)[0] == as_float(d(0.1F) + 0.5));
    CHECK(red.plane(0)[1] == as_float(d(0.9F) + 0.25)); // above 1: not limited
    CHECK(red.plane(0)[2] == as_float(d(-0.2F) + 0.125));
    CHECK(red.plane(0)[3] == 2.0F);
    for (std::size_t c = 1; c < 3; ++c) {
        for (std::size_t i = 0; i < 4; ++i) {
            CHECK(red.plane(c)[i] == image.plane(c)[i]);
        }
    }
    // Hue 210, strength 2: weights (0, 1, 2).
    const Image azure = applied(image, settings("O", 210.0, 2.0), "O", ha);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(azure.plane(0)[i] == image.plane(0)[i]);
        CHECK(azure.plane(1)[i] == as_float(static_cast<double>(image.plane(1)[i]) +
                                            1.0 * static_cast<double>(ha.plane(0)[i])));
        CHECK(azure.plane(2)[i] == as_float(static_cast<double>(image.plane(2)[i]) +
                                            2.0 * static_cast<double>(ha.plane(0)[i])));
    }
    // Added to an image of zeros, a source in a colour is what Combine Channels makes of it.
    const Image zeros(2, 2, 3);
    ParameterSet pale = settings("O", 190.0, 0.8);
    pale.set("saturation", 0.9);
    const Image alone = applied(zeros, pale, "O", ha);
    const std::vector<starbench::ChannelSource> sources{{&ha, "O"}};
    const std::vector<starbench::ChannelColour> colour{
        {.hue = 190.0, .strength = 0.8, .saturation = 0.9}};
    const Image combined =
        starbench::combine_channels(sources, starbench::colour_channel_mix(colour));
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < 4; ++i) {
            CHECK(alone.plane(c)[i] == combined.plane(c)[i]);
        }
    }
}

TEST_CASE("add narrowband: screen and lighten, against pixels by hand", "[add_narrowband]") {
    const Image image = colour_image({0.5F, 0.5F, 0.5F, 0.8F}, {0.25F, 0.25F, 0.25F, 0.25F},
                                     {0.0F, 0.0F, 0.0F, 0.0F}, 2);
    const Image source = mono_image({0.75F, 3.0F, -0.5F, 0.4F}, 2);
    // Screen: x + c (1 - x), c limited to 0..1; at c = 0 the sample stays.
    const Image screen = applied(image, settings("S", 0.0, 1.0, "screen"), "S", source);
    CHECK(screen.plane(0)[0] == as_float(0.5 + 0.75 * 0.5));
    CHECK(screen.plane(0)[1] == 1.0F);
    CHECK(screen.plane(0)[2] == 0.5F);
    CHECK(screen.plane(0)[3] == as_float(d(0.8F) + d(0.4F) * (1.0 - d(0.8F))));
    // Within 0..1 the result stays within 0..1, however strong.
    const Image strong = applied(image, settings("S", 60.0, 4.0, "screen"), "S", source);
    for (const float sample : strong.samples()) {
        CHECK(sample >= 0.0F);
        CHECK(sample <= 1.0F);
    }
    // Lighten: the larger of the channel and the coloured source.
    const Image lighten = applied(image, settings("S", 0.0, 1.0, "lighten"), "S", source);
    CHECK(lighten.plane(0)[0] == 0.75F);
    CHECK(lighten.plane(0)[1] == 3.0F);
    CHECK(lighten.plane(0)[2] == 0.5F);
    CHECK(lighten.plane(0)[3] == 0.8F);
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(lighten.plane(1)[i] == image.plane(1)[i]);
        CHECK(lighten.plane(2)[i] == image.plane(2)[i]);
    }
}

TEST_CASE("add narrowband: the source's background does not tint the image", "[add_narrowband]") {
    // A sky of 0.1 with a bright nebula in a corner: the clipped median is the sky.
    const std::size_t width = 40;
    const std::size_t height = 30;
    Image source(width, height, 1);
    Image image(width, height, 3);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t i = y * width + x;
            source.plane(0)[i] = x < 10 && y < 10 ? 0.6F : 0.1F;
            for (std::size_t c = 0; c < 3; ++c) {
                image.plane(c)[i] = 0.05F * static_cast<float>(c + 1);
            }
        }
    }
    std::vector<std::string> messages;
    ExecutionContext context = reading("Ha", source);
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    Image result = image;
    add_narrowband().apply(result, settings("Ha", 0.0, 2.0, "add", true), context);
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages.front(), ContainsSubstring("at 0.1"));
    const double sky = static_cast<double>(0.1F);
    for (std::size_t i = 0; i < source.plane_size(); ++i) {
        const auto expected = as_float(static_cast<double>(image.plane(0)[i]) +
                                       2.0 * (static_cast<double>(source.plane(0)[i]) - sky));
        CHECK(result.plane(0)[i] == expected);
    }
    // The sky adds nothing: those pixels keep their colour exactly.
    CHECK(result.plane(0)[width * height - 1] == image.plane(0)[width * height - 1]);
    // Taken as it is, the sky adds 0.2 to every pixel's red.
    const Image tinted = applied(image, settings("Ha", 0.0, 2.0), "Ha", source);
    CHECK(tinted.plane(0)[width * height - 1] == as_float(d(0.05F) + 2.0 * sky));
}

TEST_CASE("add narrowband: special values", "[add_narrowband]") {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float inf = std::numeric_limits<float>::infinity();
    const Image image = colour_image({0.5F, nan, 0.5F, 0.5F}, {0.5F, 0.5F, 0.5F, 0.5F},
                                     {0.5F, 0.5F, 0.5F, 0.5F}, 2);
    const Image source = mono_image({nan, 0.25F, inf, 0.25F}, 2);
    for (const char* way : {"add", "screen", "lighten"}) {
        CAPTURE(way);
        const Image result = applied(image, settings("S", 0.0, 1.0, way), "S", source);
        // A NaN in the source reaches only the channels of its colour; a NaN in the image stays.
        CHECK(std::isnan(result.plane(0)[0]));
        CHECK(result.plane(1)[0] == 0.5F);
        CHECK(std::isnan(result.plane(0)[1]));
        CHECK(result.plane(2)[2] == 0.5F);
    }
    CHECK(applied(image, settings("S", 0.0, 1.0, "add"), "S", source).plane(0)[2] == inf);
    CHECK(applied(image, settings("S", 0.0, 1.0, "screen"), "S", source).plane(0)[2] == 1.0F);
    CHECK(applied(image, settings("S", 0.0, 1.0, "lighten"), "S", source).plane(0)[2] == inf);
    // A sum too large for a float becomes infinite.
    const Image large = mono_image({3e38F, 0.0F, 0.0F, 0.0F}, 2);
    CHECK(applied(image, settings("S", 0.0, 2.0, "add"), "S", large).plane(0)[0] == inf);
}

TEST_CASE("add narrowband: images that do not fit are refused", "[add_narrowband]") {
    const Image image = starbench::test::varied_image(30, 20, 3, 4);
    const Image small = starbench::test::varied_image(29, 20, 1, 5);
    const Image colour = starbench::test::varied_image(30, 20, 3, 6);
    Image target = image;
    CHECK_THROWS_WITH(
        add_narrowband().apply(target, settings("Ha", 0.0, 1.0), reading("Ha", small)),
        ContainsSubstring("the image Ha is 29 x 20 pixels") && ContainsSubstring("register"));
    CHECK_THROWS_WITH(
        add_narrowband().apply(target, settings("Ha", 0.0, 1.0), reading("Ha", colour)),
        ContainsSubstring("the source Ha has 3 channels; it needs one"));
    CHECK_THROWS_WITH(
        add_narrowband().apply(target, settings("OIII", 0.0, 1.0), reading("Ha", small)),
        ContainsSubstring("no image OIII"));
    CHECK_THROWS_WITH(add_narrowband().apply(target, settings("Ha", 0.0, 1.0)),
                      ContainsSubstring("no images were given"));
    CHECK(starbench::test::identical(target, image));
    // A one-channel image has no colour to add to.
    Image mono = starbench::test::varied_image(30, 20, 1, 7);
    CHECK_THROWS_WITH(add_narrowband().apply(mono, settings("Ha", 0.0, 1.0), reading("Ha", mono)),
                      ContainsSubstring("Combine Channels"));
    // The same before anything is read, from the names and sizes.
    CHECK_THAT(add_narrowband()
                   .check_images(settings("Ha", 0.0, 1.0), {30, 20, 3}, {{{"Ha", {29, 20, 1}}}})
                   .value_or(""),
               ContainsSubstring("29 x 20"));
    CHECK_FALSE(add_narrowband()
                    .check_images(settings("Ha", 0.0, 1.0), {30, 20, 3}, {{{"Ha", {30, 20, 1}}}})
                    .has_value());
}

TEST_CASE("add narrowband: results do not depend on the number of threads", "[add_narrowband]") {
    Image image = starbench::test::varied_image(301, 257, 3, 8);
    starbench::test::add_special_values(image, 4);
    Image source = starbench::test::varied_image(301, 257, 1, 9);
    starbench::test::add_special_values(source, 5);
    for (const char* way : {"add", "screen", "lighten"}) {
        CAPTURE(way);
        const ParameterSet parameters = settings("Ha", 200.0, 1.5, way, true);
        const Image one = applied(image, parameters, "Ha", source, 1);
        for (const unsigned threads : {7U, 8U, 9U}) {
            CHECK(
                starbench::test::identical(one, applied(image, parameters, "Ha", source, threads)));
        }
    }
}

TEST_CASE("add narrowband: a document keeps the step, which undo takes back", "[add_narrowband]") {
    const Image image = starbench::test::varied_image(29, 19, 3, 10);
    const Image source = starbench::test::varied_image(29, 19, 1, 11);
    starbench::Document document(image);
    const ParameterSet parameters = settings("M42_Ha", 0.0, 1.5);
    document.apply(add_narrowband(), parameters, reading("M42_Ha", source));
    const auto& step = document.history().back();
    REQUIRE(step.process);
    // Nothing settled: the step keeps the name.
    CHECK(step.process->parameter_set(add_narrowband()).text("source") == "M42_Ha");
    const Image result = *document.layer_at(0).pixels();
    CHECK(same_samples(result, applied(image, parameters, "M42_Ha", source)));
    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), image));
    document.redo();
    CHECK(same_samples(*document.layer_at(0).pixels(), result));
    // It reads another image, so it is no adjustment layer.
    CHECK_THROWS_AS(document.add_adjustment_layer(add_narrowband(), parameters, "Ha", 1),
                    ProcessError);
}
