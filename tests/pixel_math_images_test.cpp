// SPDX-License-Identifier: GPL-3.0-or-later

// pixel_math with other images (image("name") in the expression) and new images
// (starbench/pixel_math_images.h), on synthetic images. Expected samples are computed here with the
// double arithmetic the language documents and compared bit for bit; every refusal is checked
// with its message. Also the parts of the shared mechanism for other images that the process
// takes part in: a step that is kept rather than settled, its replay on other images of the same
// names, adjustment layers, and the pointwise property.

#include "test_support.h"

#include "process/float_result.h"
#include "processes/pixel_math_language.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/pixel_math_images.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/sample_range.h>
#include <starbench/statistics.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <any>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::Message;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ImageSize;
using starbench::NamedImageSize;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;

namespace language = starbench::detail::pixel_math;

namespace {

const Process& pixel_math() {
    const Process* process = starbench::find_process("pixel_math");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet expression(std::string_view text) {
    ParameterSet set = pixel_math().default_parameters();
    set.set("expression", std::string(text));
    return set;
}

/// Images by name, held by the test.
using Images = std::map<std::string, Image, std::less<>>;

/// A context that gives the images by their names.
ExecutionContext reading(const Images& images) {
    ExecutionContext context;
    context.images = [&images](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = images.find(name);
        if (found == images.end()) {
            return nullptr;
        }
        // Not owned: the test holds the image.
        return {&found->second, [](const Image* /*image*/) {}};
    };
    return context;
}

Image applied(Image image, std::string_view text, const Images& images) {
    pixel_math().apply(image, expression(text), reading(images));
    return image;
}

bool same(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// A one-channel image of varied samples, from a seed.
Image grey(std::size_t width, std::size_t height, unsigned seed) {
    return starbench::test::varied_image(width, height, 1, seed);
}

/// Whether every sample of channel c of result is f(x, y), bit for bit.
bool channel_is(const Image& result, std::size_t c,
                const std::function<float(std::size_t, std::size_t)>& f) {
    for (std::size_t y = 0; y < result.height(); ++y) {
        for (std::size_t x = 0; x < result.width(); ++x) {
            if (!same(result.at(x, y, c), f(x, y))) {
                return false;
            }
        }
    }
    return true;
}

/// Whether the samples are the same bits; a layer holds no metadata, so it is not compared.
bool same_samples(const Image& a, const Image& b) {
    Image without = b;
    without.metadata() = a.metadata();
    return starbench::test::identical(a, without);
}

double at(const Image& image, std::size_t x, std::size_t y, std::size_t c = 0) {
    return static_cast<double>(image.at(x, y, c));
}

} // namespace

TEST_CASE("pixel_math reads names of images in quotation marks", "[pixel_math][images]") {
    const auto parsed = language::Expression::parse(
        "image(\"Ha\") + image(\"M31 [2]\", g) * image(\"Ha\") - median(image(\"a \"\"b\"\" ("
        "c)\"))");
    REQUIRE(std::holds_alternative<language::Expression>(parsed));
    const auto& parsed_expression = std::get<language::Expression>(parsed);
    CHECK(parsed_expression.image_names() ==
          std::vector<std::string>{"Ha", "M31 [2]", "a \"b\" (c)"});
    CHECK_FALSE(parsed_expression.uses_statistics());
    CHECK_FALSE(parsed_expression.uses_statistics_of(0));
    CHECK(parsed_expression.uses_statistics_of(2));
    CHECK(parsed_expression.measures_image());
    CHECK(pixel_math().images_read(expression("image(\"b\") + image(\"a\") * image(\"b\")")) ==
          std::vector<std::string>{"b", "a"});
    CHECK(pixel_math().images_read(expression("v * 2")).empty());

    // The quoting of a name with quotation marks and brackets reads back as that name.
    for (const std::string name : {"Ha", "M31 [2]", "say \"cheese\" (2)", "\"", "a,b)", "ü x"}) {
        CAPTURE(name);
        const std::string text = starbench::pixel_math_image_reference(name);
        const auto again = language::Expression::parse(text);
        REQUIRE(std::holds_alternative<language::Expression>(again));
        CHECK(std::get<language::Expression>(again).image_names() ==
              std::vector<std::string>{name});
    }
    CHECK(starbench::pixel_math_image_reference("a \"b\" [2]") == "image(\"a \"\"b\"\" [2]\")");
}

TEST_CASE("pixel_math reports mistakes in names of images with their position",
          "[pixel_math][images]") {
    const auto mistake = [](std::string_view text) {
        const auto problem = pixel_math().check_problem(expression(text));
        REQUIRE(problem.has_value());
        REQUIRE(problem->position.has_value());
        return std::pair{problem->message, problem->position->offset};
    };
    CHECK(mistake("v + image(\"Ha") ==
          std::pair{std::string("The expression has a mistake at character 11: this quotation "
                                "mark opens the name of an image that is not closed; write it "
                                "as image(\"name\"), a quotation mark in the name doubled."),
                    std::size_t{10}});
    CHECK(mistake("image(\"H\na\")").second == 8);
    CHECK_THAT(mistake("image(\"H\na\")").first, ContainsSubstring("cannot hold a line break"));
    CHECK(mistake("image(\"\")").second == 6);
    CHECK_THAT(mistake("image(\"\")").first, ContainsSubstring("the name of the image is empty"));
    CHECK(mistake("\"Ha\" * 2").second == 0);
    CHECK_THAT(mistake("\"Ha\" * 2").first,
               ContainsSubstring("a name in quotation marks names an image; write it as "
                                 "image(\"Ha\")"));
    CHECK(mistake("image(Ha)").second == 6);
    CHECK_THAT(mistake("image(Ha)").first,
               ContainsSubstring("'image' takes the name of an image in quotation marks"));
    CHECK(mistake("image").second == 5);
    CHECK(mistake("image(\"Ha\", v)").second == 12);
    CHECK_THAT(mistake("image(\"Ha\", v)").first,
               ContainsSubstring("the channel of an image is r, g or b, but found 'v'"));
    CHECK(mistake("image(\"Ha\" 2)").second == 11);
    CHECK(mistake("Image(\"Ha\")").second == 0);
    CHECK_THAT(mistake("Image(\"Ha\")").first, ContainsSubstring("write 'image'"));
    CHECK_THAT(mistake("median(2)").first, ContainsSubstring("or an image"));
}

TEST_CASE("pixel_math makes a two-image palette as computed by hand", "[pixel_math][images]") {
    // Synthetic one-channel images: the new image is the hand-computed mix, bit for bit; the
    // image it is computed from stays as it is.
    const Image ha = grey(37, 23, 3);
    const Images images{{"Ha", ha}, {"OIII", grey(37, 23, 4)}};
    const Image& oiii = images.at("OIII");
    const Image target = ha;
    const ParameterSet parameters = expression(
        "by_channel(image(\"Ha\"), 0.3 * image(\"Ha\") + 0.7 * image(\"OIII\"), image(\"OIII\"))");
    const std::vector<NamedImageSize> sizes{{"Ha", {37, 23, 1}}, {"OIII", {37, 23, 1}}};
    CHECK(starbench::pixel_math_new_image_channels(parameters, {37, 23, 1}, sizes) == 3);
    CHECK_FALSE(starbench::pixel_math_new_image_problem(parameters, {37, 23, 1}, sizes));
    const Image made = starbench::pixel_math_new_image(target, parameters, reading(images));
    CHECK(starbench::test::identical(target, ha));
    REQUIRE(made.channels() == 3);
    REQUIRE(made.width() == 37);
    REQUIRE(made.height() == 23);
    CHECK(channel_is(made, 0, [&](std::size_t x, std::size_t y) { return ha.at(x, y, 0); }));
    CHECK(channel_is(made, 1, [&](std::size_t x, std::size_t y) {
        return starbench::detail::float_result(0.3 * at(ha, x, y) + 0.7 * at(oiii, x, y));
    }));
    CHECK(channel_is(made, 2, [&](std::size_t x, std::size_t y) { return oiii.at(x, y, 0); }));

    // In place a grey image has one channel to compute: the palette is refused.
    Image in_place = target;
    CHECK_THROWS_WITH(pixel_math().apply(in_place, parameters, reading(images)),
                      ContainsSubstring("'by_channel' has 3 values, but the image has 1 channel"));
    CHECK(starbench::test::identical(in_place, target));
}

TEST_CASE("pixel_math gives a grey image to every channel", "[pixel_math][images]") {
    const Image colour = starbench::test::varied_image(19, 11, 3, 5);
    const Images images{{"Grey", grey(19, 11, 6)},
                        {"RGB", starbench::test::varied_image(19, 11, 3, 7)}};
    const Image& weights = images.at("Grey");
    const Image& rgb = images.at("RGB");

    // In place on a colour image: v and a grey image in every channel, a colour image channel by
    // channel.
    const Image result = applied(colour, "v * image(\"Grey\") + image(\"RGB\")", images);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(channel_is(result, c, [&](std::size_t x, std::size_t y) {
            return starbench::detail::float_result(at(colour, x, y, c) * at(weights, x, y) +
                                                   at(rgb, x, y, c));
        }));
    }

    // A new image from a grey image and a colour image is a colour image; the grey v serves
    // every channel.
    const Image target = grey(19, 11, 8);
    const ParameterSet sum = expression("v + image(\"RGB\")");
    CHECK(starbench::pixel_math_new_image_channels(
              sum, {19, 11, 1}, std::vector<NamedImageSize>{{"RGB", {19, 11, 3}}}) == 3);
    const Image made = starbench::pixel_math_new_image(target, sum, reading(images));
    REQUIRE(made.channels() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(channel_is(made, c, [&](std::size_t x, std::size_t y) {
            return starbench::detail::float_result(at(target, x, y) + at(rgb, x, y, c));
        }));
    }
    // by_channel with one value makes a grey image, also from a colour image.
    const Image one =
        starbench::pixel_math_new_image(colour, expression("by_channel(g * 2)"), reading(images));
    REQUIRE(one.channels() == 1);
    CHECK(channel_is(one, 0, [&](std::size_t x, std::size_t y) {
        return starbench::detail::float_result(at(colour, x, y, 1) * 2.0);
    }));
    // A copy of a grey image as it is, bit for bit, the special values included.
    Image special = grey(19, 11, 9);
    starbench::test::add_special_values(special, 3);
    const Images held{{"Special", special}};
    const Image copied =
        starbench::pixel_math_new_image(colour, expression("image(\"Special\")"), reading(held));
    REQUIRE(copied.channels() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(channel_is(copied, c,
                         [&](std::size_t x, std::size_t y) { return special.at(x, y, 0); }));
    }
}

TEST_CASE("pixel_math reads one channel of a colour image", "[pixel_math][images]") {
    const Image target = grey(13, 9, 10);
    const Images images{{"RGB", starbench::test::varied_image(13, 9, 3, 11)}};
    const Image& rgb = images.at("RGB");
    const Image result =
        applied(target, "image(\"RGB\", r) - image(\"RGB\", g) * image(\"RGB\", b)", images);
    CHECK(channel_is(result, 0, [&](std::size_t x, std::size_t y) {
        return starbench::detail::float_result(at(rgb, x, y, 0) -
                                               at(rgb, x, y, 1) * at(rgb, x, y, 2));
    }));

    // A colour image without a channel in a grey result, and a channel of a grey image, are
    // refused before anything is computed, with what to write instead.
    const Images both{{"RGB", rgb}, {"Ha", grey(13, 9, 12)}};
    Image image = target;
    CHECK_THROWS_MATCHES(
        pixel_math().apply(image, expression("v + image(\"RGB\")"), reading(both)), ProcessError,
        Message("Pixel Math cannot apply the expression to this image: at character 5, RGB has 3 "
                "channels, and the result 1 channel; name one of its channels, as in "
                "image(\"RGB\", r)."));
    CHECK_THROWS_MATCHES(
        pixel_math().apply(image, expression("2 * image(\"Ha\", g)"), reading(both)), ProcessError,
        Message("Pixel Math cannot apply the expression to this image: at character 5, "
                "image(\"Ha\", g) needs a colour image with 3 channels, but Ha has 1 channel; "
                "write image(\"Ha\") for its one channel."));
    CHECK(starbench::test::identical(image, target));
    // check_images says the same for the images given by their sizes.
    CHECK(pixel_math().check_images(expression("v + image(\"RGB\")"), {13, 9, 1},
                                    std::vector<NamedImageSize>{{"RGB", {13, 9, 3}}}) ==
          "Pixel Math cannot apply the expression to this image: at character 5, RGB has 3 "
          "channels, and the result 1 channel; name one of its channels, as in image(\"RGB\", r).");
    // v of a colour image in a grey new image asks for a channel too.
    const Image colour = starbench::test::varied_image(13, 9, 3, 13);
    CHECK_THROWS_WITH(
        starbench::pixel_math_new_image(colour, expression("by_channel(v)"), reading(both)),
        ContainsSubstring("v is a sample of the image computed from, which has 3 channels, and "
                          "the result has 1 channel; write r, g or b"));
}

TEST_CASE("pixel_math gives the statistics of another image", "[pixel_math][images]") {
    const Image target = starbench::test::varied_image(29, 17, 3, 14);
    const Images images{{"Ha", grey(29, 17, 15)},
                        {"RGB", starbench::test::varied_image(29, 17, 3, 16)}};
    const auto ha = starbench::image_statistics(images.at("Ha"));
    const auto rgb = starbench::image_statistics(images.at("RGB"));
    const Image result = applied(
        target, "v - median(image(\"Ha\")) + mad(image(\"RGB\")) * highest(image(\"RGB\", b))",
        images);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(channel_is(result, c, [&](std::size_t x, std::size_t y) {
            return starbench::detail::float_result(at(target, x, y, c) - ha[0].median +
                                                   rgb[c].mad * rgb[2].maximum);
        }));
    }
    // Statistics of another image make the result depend on all of it: not pointwise.
    CHECK_FALSE(starbench::pointwise_with(expression("v - median(image(\"Ha\"))")));
}

TEST_CASE("pixel_math refuses unknown and wrongly sized images and reads itself as it was",
          "[pixel_math][images]") {
    const Image target = grey(21, 14, 17);
    const Images images{{"Ha", grey(21, 14, 18)}, {"Small", grey(20, 14, 19)}};
    Image image = target;
    CHECK_THROWS_MATCHES(
        pixel_math().apply(image, expression("v + image(\"OIII\")"), reading(images)), ProcessError,
        Message("Pixel Math: there is no image OIII to read."));
    CHECK(starbench::pixel_math_missing_image("OIII") ==
          "Pixel Math: there is no image OIII to read.");
    const std::string sizes = "Pixel Math: the image Small is 20 x 14 pixels, and the image it "
                              "acts on 21 x 14. The images must have the same size: register "
                              "them onto each other first, and crop them alike.";
    CHECK_THROWS_MATCHES(
        pixel_math().apply(image, expression("max(v, image(\"Small\"))"), reading(images)),
        ProcessError, Message(sizes));
    CHECK(starbench::pixel_math_new_image_problem(
              expression("max(v, image(\"Small\"))"), {21, 14, 1},
              std::vector<NamedImageSize>{{"Small", {20, 14, 1}}}) == sizes);
    // Without images to read, the settings are refused as for every process that reads them.
    CHECK_THROWS_WITH(pixel_math().apply(image, expression("image(\"Ha\")")),
                      ContainsSubstring("these settings read another image (Ha), and no images "
                                        "were given to read"));
    CHECK(starbench::test::identical(image, target));

    // The image itself, given under its own name, is read as it was before the change.
    Images itself{{"Self", target}};
    const Image doubled = applied(target, "image(\"Self\") + v * image(\"Self\")", itself);
    CHECK(starbench::test::identical(doubled, applied(target, "v + v * v", {})));
}

TEST_CASE("a document keeps a step of pixel_math that read images and replays it by name",
          "[pixel_math][images]") {
    const Image image = grey(23, 13, 20);
    Images images{{"Stars", grey(23, 13, 21)}};
    starbench::Document document(image);
    const ParameterSet screen = expression("1 - (1 - v) * (1 - image(\"Stars\"))");
    document.apply(pixel_math(), screen, reading(images));
    const auto& step = document.history().back();
    CHECK(step.replayable);
    REQUIRE(step.process);
    // Nothing settled: the step keeps the expression with the name.
    CHECK(step.process->parameter_set(pixel_math()) == screen);
    const Image result = *document.layer_at(0).pixels();
    CHECK(same_samples(result, applied(image, screen.text("expression"), images)));

    // The other image changes afterwards: the history keeps what the step made.
    images.at("Stars") = grey(23, 13, 22);
    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), image));
    document.redo();
    CHECK(same_samples(*document.layer_at(0).pixels(), result));

    // Replayed on another image, the step reads the image of that name as it is now; without
    // images it is refused, and the document stays as it was.
    const Image other = grey(23, 13, 23);
    starbench::Document copy(other);
    const starbench::ProcessSequence sequence = starbench::process_sequence(document.history());
    CHECK_THROWS_WITH(copy.replay(sequence), ContainsSubstring("no images were given"));
    CHECK(same_samples(*copy.layer_at(0).pixels(), other));
    copy.replay(sequence, reading(images));
    CHECK(same_samples(*copy.layer_at(0).pixels(),
                       applied(other, screen.text("expression"), images)));
}

TEST_CASE("pixel_math is an adjustment layer only without other images", "[pixel_math][images]") {
    starbench::Document document(grey(11, 7, 24));
    const starbench::LayerId layer =
        document.add_adjustment_layer(pixel_math(), expression("v * 0.5"), "Half", 1);
    CHECK_THROWS_MATCHES(
        document.set_adjustment_parameters(layer, expression("v * image(\"Ha\")")), ProcessError,
        Message("Pixel Math: these settings read another image (Ha), which a layer computed at "
                "every change cannot do (that image may change or be closed), so they cannot be "
                "an adjustment layer. Apply them to a layer instead."));
    CHECK(*document.layer(layer).parameters() == expression("v * 0.5"));
    CHECK_THROWS_AS(
        document.add_adjustment_layer(pixel_math(), expression("image(\"Ha\")"), "Ha", 1),
        ProcessError);
}

TEST_CASE("pixel_math is pointwise without position, size, statistics and other images",
          "[pixel_math][images][pointwise]") {
    CHECK(pixel_math().declaration().pointwise);
    for (const char* text : {"v", "max(0, v - 0.01) * 1.2", "by_channel(r, g, b) ^ 2", "pi * v"}) {
        CAPTURE(text);
        CHECK(starbench::pointwise_with(expression(text)));
    }
    for (const char* text : {"x / 100", "v * y", "width", "v / highest(v)", "median(r)",
                             "image(\"Ha\")", "v + image(\"Ha\", r)"}) {
        CAPTURE(text);
        CHECK_FALSE(starbench::pointwise_with(expression(text)));
    }
}

TEST_CASE("the examples of pixel_math describe themselves and parse", "[pixel_math][images]") {
    const auto& kind =
        std::get<starbench::TextParameter>(pixel_math().declaration().parameters.front().kind);
    REQUIRE(kind.example_labels.size() == kind.examples.size());
    std::size_t reading_images = 0;
    for (const std::string& example : kind.examples) {
        CAPTURE(example);
        CHECK_FALSE(pixel_math().check(expression(example)));
        if (pixel_math().needs_images(expression(example))) {
            ++reading_images;
        }
    }
    CHECK(reading_images >= 4);
}

TEST_CASE("pixel_math says what a new image and a layer hold outside 0 to 1, and whether the "
          "images it read lacked values",
          "[pixel_math][images][range]") {
    using Findings = std::shared_ptr<const starbench::SampleRangeFindings>;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Image target(3, 1, 1);
    target.at(0, 0, 0) = 0.25F;
    target.at(1, 0, 0) = 0.5F;
    target.at(2, 0, 0) = 0.75F;
    Image other(3, 1, 1);
    other.at(0, 0, 0) = nan;
    other.at(1, 0, 0) = 0.0F;
    other.at(2, 0, 0) = 0.5F;
    const Images images{{"Other", other}};
    std::vector<std::string> cautions;
    Findings found;
    ExecutionContext context = reading(images);
    context.cautions = [&](std::string_view caution) { cautions.emplace_back(caution); };
    context.findings = [&](const std::any& value) {
        if (const auto* findings = std::any_cast<Findings>(&value)) {
            found = *findings;
        }
    };
    // v / image("Other"): the NaN of the other image is its own, v / 0 is infinite, 1.5 above 1.
    const Image made =
        starbench::pixel_math_new_image(target, expression("v / image(\"Other\")"), context);
    CHECK(std::isnan(made.at(0, 0, 0)));
    REQUIRE(found != nullptr);
    CHECK(found->kind == starbench::SampleRangeFindings::Kind::computed);
    CHECK(found->count.without_value == 0);
    CHECK(found->count.infinite == 1);
    CHECK(found->count.above == 1);
    CHECK(found->count.highest == 1.5);
    CHECK(cautions.size() == 2);

    // An adjustment layer says it at every render that computes it, through the context, its
    // findings tagged with the layer (LayerFindings): the layer above, computed again, says its
    // own.
    cautions.clear();
    starbench::Document document(target);
    const starbench::LayerId triple =
        document.add_adjustment_layer(pixel_math(), expression("v * 3"), "Triple", 1);
    const starbench::LayerId lifted =
        document.add_adjustment_layer(pixel_math(), expression("v + 10"), "Lifted", 2);
    std::vector<starbench::LayerFindings> tagged;
    ExecutionContext rendering;
    rendering.cautions = [&](std::string_view caution) { cautions.emplace_back(caution); };
    rendering.findings = [&](const std::any& value) {
        const auto* of_layer = std::any_cast<starbench::LayerFindings>(&value);
        REQUIRE(of_layer != nullptr);
        tagged.push_back(*of_layer);
    };
    static_cast<void>(document.flattened_image(rendering));
    REQUIRE(tagged.size() == 2);
    CHECK(tagged[0].layer == triple);
    const auto* first = std::any_cast<Findings>(&tagged[0].found);
    REQUIRE(first != nullptr);
    CHECK((*first)->count.above == 2);
    CHECK((*first)->count.highest == 2.25);
    CHECK(tagged[1].layer == lifted);
    const auto* second = std::any_cast<Findings>(&tagged[1].found);
    REQUIRE(second != nullptr);
    CHECK((*second)->count.above == 3);
    CHECK((*second)->count.highest == 12.25);
    REQUIRE(cautions.size() == 2);
    CHECK_THAT(cautions[0], ContainsSubstring("Pixel Math: the expression gave samples outside 0 "
                                              "to 1, counted over the whole image before any "
                                              "selection or mask: 2 samples above 1 (the highest "
                                              "2.25)."));
}

TEST_CASE("pixel_math counts what the expression gave over the whole image, before a selection",
          "[pixel_math][range]") {
    using Findings = std::shared_ptr<const starbench::SampleRangeFindings>;
    // Two grey pixels, the first selected: v * 2 gives 0.5 and 1.5; the image takes 0.5 and
    // keeps 0.75, and the caution says that it counted before the selection.
    Image grey(2, 1, 1);
    grey.at(0, 0, 0) = 0.25F;
    grey.at(1, 0, 0) = 0.75F;
    starbench::Document document(grey);
    Image selected(2, 1, 1);
    selected.at(0, 0, 0) = 1.0F;
    selected.at(1, 0, 0) = 0.0F;
    document.set_selection(std::move(selected));
    std::vector<std::string> cautions;
    Findings found;
    ExecutionContext context;
    context.cautions = [&](std::string_view caution) { cautions.emplace_back(caution); };
    context.findings = [&](const std::any& value) {
        if (const auto* findings = std::any_cast<Findings>(&value)) {
            found = *findings;
        }
    };
    document.apply(pixel_math(), expression("v * 2"), context);
    const Image result = document.flattened_image();
    CHECK(result.at(0, 0, 0) == 0.5F);
    CHECK(result.at(1, 0, 0) == 0.75F);
    REQUIRE(found != nullptr);
    CHECK(found->count.above == 1);
    CHECK(found->count.highest == 1.5);
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions[0], ContainsSubstring("counted over the whole image before any selection "
                                              "or mask: 1 sample above 1 (the highest 1.5). "
                                              "Where the image takes them it keeps them"));
}
