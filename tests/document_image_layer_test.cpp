// SPDX-License-Identifier: GPL-3.0-or-later

// A layer from an image of any size (Document::add_image_layer, centred_placement): the centre
// rule for even and odd differences, images larger and smaller than the document in both
// directions and mixed, every sample where it lands, the mask where the image does not reach and
// the composite unchanged there, the bottom layer without a mask, a grey image into colour and a
// colour image into grey by its luminance, refusals, the description, undo and redo also through
// the files of the history, moving the layer afterwards, and independence of the number of
// threads.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LayerId;
using starbench::NewPixelLayer;
using starbench::PixelOffset;

namespace {

/// A sample that names its pixel and channel, so that every sample of a placed image says where
/// it came from: 1 + x + 100 y + 10000 c, exact in 32-bit floating point for these sizes.
float named_sample(std::size_t x, std::size_t y, std::size_t c) {
    return static_cast<float>(1 + x + 100 * y + 10000 * c);
}

Image named_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = named_sample(x, y, c);
            }
        }
    }
    return image;
}

/// The document's bottom layer: a constant that no placed sample has.
Document base_document(std::size_t width, std::size_t height, std::size_t channels) {
    Image base(width, height, channels);
    for (float& sample : base.samples()) {
        sample = 0.25F;
    }
    return Document(std::move(base));
}

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.samples().size_bytes()) == 0;
}

/// Checks a placed layer sample by sample against the image at the offset: the image's sample
/// where it reaches, 0 elsewhere; its mask 1 and 0 there (none if it covers everything); and the
/// composite of the document: the layer where it reaches, the bottom layer elsewhere.
void check_placed(Document& document, LayerId id, const Image& image, PixelOffset offset) {
    const starbench::Layer& layer = document.layer(id);
    const Image& pixels = *layer.pixels();
    const auto inside = [&](std::size_t x, std::size_t y) {
        const auto ix = static_cast<std::int64_t>(x) - offset.x;
        const auto iy = static_cast<std::int64_t>(y) - offset.y;
        return ix >= 0 && iy >= 0 && ix < static_cast<std::int64_t>(image.width()) &&
               iy < static_cast<std::int64_t>(image.height());
    };
    bool covers = true;
    for (std::size_t y = 0; y < document.height(); ++y) {
        for (std::size_t x = 0; x < document.width(); ++x) {
            covers = covers && inside(x, y);
        }
    }
    CHECK((layer.mask() == nullptr) == covers);
    const Image& composite = *document.render();
    const Image& below = *document.layer_at(0).pixels();
    for (std::size_t y = 0; y < document.height(); ++y) {
        for (std::size_t x = 0; x < document.width(); ++x) {
            INFO("pixel (" << x << ", " << y << ")");
            const bool in = inside(x, y);
            if (layer.mask() != nullptr) {
                REQUIRE(layer.mask()->at(x, y) == (in ? 1.0F : 0.0F));
            }
            for (std::size_t c = 0; c < document.channels(); ++c) {
                const float expected =
                    in ? image.at(static_cast<std::size_t>(static_cast<std::int64_t>(x) - offset.x),
                                  static_cast<std::size_t>(static_cast<std::int64_t>(y) - offset.y),
                                  image.channels() == 1 ? 0 : c)
                       : 0.0F;
                REQUIRE(same_bits(pixels.at(x, y, c), expected));
                // The composite: the layer where it reaches, what lay below everywhere else.
                const float shown = in ? expected : below.at(x, y, c);
                REQUIRE(same_bits(composite.at(x, y, c), shown));
            }
        }
    }
}

} // namespace

TEST_CASE("the centre rule: floor of half the difference, also odd and negative",
          "[document][image_layer]") {
    using starbench::centred_placement;
    // Even differences: exactly centred.
    CHECK(centred_placement(6, 4, 10, 8) == PixelOffset{2, 2});
    CHECK(centred_placement(14, 12, 10, 8) == PixelOffset{-2, -2});
    CHECK(centred_placement(10, 8, 10, 8) == PixelOffset{0, 0});
    // Odd differences: half a pixel to the left and above the centre.
    CHECK(centred_placement(7, 5, 10, 8) == PixelOffset{1, 1});
    CHECK(centred_placement(13, 11, 10, 8) == PixelOffset{-2, -2});
    CHECK(centred_placement(11, 9, 10, 8) == PixelOffset{-1, -1});
    CHECK(centred_placement(9, 7, 10, 8) == PixelOffset{0, 0});
    CHECK(centred_placement(4, 1, 1, 1) == PixelOffset{-2, 0});
    CHECK(centred_placement(1, 4, 4, 1) == PixelOffset{1, -2});
    // Each direction on its own.
    CHECK(centred_placement(3, 20, 10, 8) == PixelOffset{3, -6});
    // The centre of the placed image, x + w / 2, lies on the document's centre or half a pixel
    // before it.
    for (std::size_t w = 1; w <= 30; ++w) {
        for (std::size_t d = 1; d <= 30; ++d) {
            const PixelOffset offset = centred_placement(w, 1, d, 1);
            const double shift = static_cast<double>(d) / 2.0 -
                                 (static_cast<double>(offset.x) + static_cast<double>(w) / 2.0);
            INFO(w << " on " << d);
            CHECK((shift == 0.0 || shift == 0.5));
        }
    }
}

TEST_CASE("an image of another size is placed centred, pixel for pixel",
          "[document][image_layer]") {
    struct Case {
        std::size_t width;
        std::size_t height;
        PixelOffset offset;
    };
    // The document is 9 x 7; larger and smaller in both directions, mixed, even and odd
    // differences.
    for (const Case& placed : {Case{13, 10, {-2, -2}}, Case{12, 9, {-2, -1}}, Case{4, 3, {2, 2}},
                               Case{5, 2, {2, 2}}, Case{1, 1, {4, 3}}, Case{14, 3, {-3, 2}},
                               Case{2, 11, {3, -2}}, Case{9, 4, {0, 1}}, Case{20, 7, {-6, 0}}}) {
        INFO("image " << placed.width << " x " << placed.height);
        Document document = base_document(9, 7, 3);
        const Image image = named_image(placed.width, placed.height, 3);
        CHECK(starbench::centred_placement(placed.width, placed.height, 9, 7) == placed.offset);
        const LayerId id =
            document.add_image_layer(image, "Placed", 1, NewPixelLayer{.source = "Other"});
        CHECK(document.width() == 9);
        CHECK(document.height() == 7);
        CHECK(document.active_layer() == id);
        CHECK(document.history().size() == 1);
        check_placed(document, id, image, placed.offset);
        CHECK(document.history().back().description ==
              "Add the pixel layer 'Placed' from 'Other', " + std::to_string(placed.width) + " x " +
                  std::to_string(placed.height) +
                  " pixels placed centred with its top-left pixel at (" +
                  std::to_string(placed.offset.x) + ", " + std::to_string(placed.offset.y) + ")");
    }
}

TEST_CASE("an image of the document's size is taken sample for sample, with the settings",
          "[document][image_layer]") {
    Document document = base_document(6, 5, 3);
    Image image = named_image(6, 5, 3);
    image.at(2, 3, 1) = std::numeric_limits<float>::quiet_NaN();
    image.metadata().keywords.push_back({"OBJECT", std::string("M42"), ""});
    const LayerId id = document.add_image_layer(
        image, "Stars", 1,
        NewPixelLayer{.blend_mode = starbench::BlendMode::screen, .opacity = 0.5, .source = "M42"});
    const starbench::Layer& layer = document.layer(id);
    CHECK(same_samples(*layer.pixels(), image));
    CHECK(layer.pixels()->metadata().keywords.empty());
    CHECK(layer.mask() == nullptr);
    CHECK(layer.blend_mode() == starbench::BlendMode::screen);
    CHECK(layer.opacity() == 0.5);
    CHECK(document.history().back().description ==
          "Add the pixel layer 'Stars' from 'M42', blend mode Screen, opacity 0.5");
    CHECK(document.history().back().kind == starbench::StepKind::add_layer);
    CHECK_FALSE(document.history().back().replayable);
}

TEST_CASE("the bottom layer gets no mask: below it is black", "[document][image_layer]") {
    Document document = base_document(9, 7, 1);
    const Image image = named_image(4, 3, 1);
    const LayerId id = document.add_image_layer(image, "Bottom", 0);
    CHECK(document.position_of(id) == 0);
    CHECK(document.layer(id).mask() == nullptr);
    const Image& pixels = *document.layer(id).pixels();
    CHECK(pixels.at(0, 0) == 0.0F);
    CHECK(pixels.at(2, 2) == named_sample(0, 0, 0));
    CHECK(pixels.at(5, 4) == named_sample(3, 2, 0));
    CHECK(pixels.at(6, 4) == 0.0F);
}

TEST_CASE("a grey image goes into every channel, a colour image into grey by its luminance",
          "[document][image_layer]") {
    SECTION("grey into colour, smaller") {
        Document document = base_document(9, 7, 3);
        const Image grey = named_image(5, 4, 1);
        const LayerId id = document.add_image_layer(grey, "Grey", 1);
        check_placed(document, id, grey, PixelOffset{2, 1});
        CHECK(document.history().back().description ==
              "Add the pixel layer 'Grey', 5 x 4 pixels placed centred with its top-left pixel "
              "at (2, 1)");
    }
    SECTION("colour into grey, of the same size and larger") {
        for (const std::size_t size : {std::size_t{6}, std::size_t{9}}) {
            Document document = base_document(6, 6, 1);
            Image colour = named_image(size, size, 3);
            colour.at(1, 1, 2) = std::numeric_limits<float>::infinity();
            const LayerId id =
                document.add_image_layer(colour, "Colour", 1, NewPixelLayer{.source = "RGB"});
            const Image& pixels = *document.layer(id).pixels();
            REQUIRE(pixels.channels() == 1);
            const PixelOffset offset = starbench::centred_placement(size, size, 6, 6);
            for (std::size_t y = 0; y < 6; ++y) {
                for (std::size_t x = 0; x < 6; ++x) {
                    const auto sx =
                        static_cast<std::size_t>(static_cast<std::int64_t>(x) - offset.x);
                    const auto sy =
                        static_cast<std::size_t>(static_cast<std::int64_t>(y) - offset.y);
                    const auto expected =
                        static_cast<float>(0.2126 * static_cast<double>(colour.at(sx, sy, 0)) +
                                           0.7152 * static_cast<double>(colour.at(sx, sy, 1)) +
                                           0.0722 * static_cast<double>(colour.at(sx, sy, 2)));
                    INFO(x << ", " << y);
                    REQUIRE(pixels.at(x, y) == expected);
                }
            }
            const std::string placement =
                size == 6 ? std::string()
                          : ", 9 x 9 pixels placed centred with its top-left pixel at (-2, -2)";
            CHECK(document.history().back().description ==
                  "Add the pixel layer 'Colour' from 'RGB'" + placement +
                      ", as grey by its luminance");
        }
    }
}

TEST_CASE("an image layer is refused for no pixels and channels without a rule",
          "[document][image_layer]") {
    Document colour = base_document(6, 5, 3);
    Document grey = base_document(6, 5, 1);
    CHECK_THROWS_WITH(colour.add_image_layer(Image(), "Empty", 1),
                      ContainsSubstring("is empty: it has no pixels"));
    CHECK_THROWS_WITH(colour.add_image_layer(named_image(6, 5, 2), "Two", 1),
                      ContainsSubstring("has 2 channels and the document 3"));
    CHECK_THROWS_WITH(grey.add_image_layer(named_image(6, 5, 4), "Four", 1),
                      ContainsSubstring("has 4 channels and the document 1"));
    CHECK_THROWS_AS(colour.add_image_layer(named_image(3, 3, 3), "Far", 5), DocumentError);
    CHECK_THROWS_WITH(
        colour.add_image_layer(named_image(3, 3, 3), "Opaque", 1,
                               NewPixelLayer{.blend_mode = starbench::BlendMode::normal,
                                             .opacity = 2.0,
                                             .source = {}}),
        ContainsSubstring("opacity"));
    CHECK(colour.history().empty());
    CHECK(grey.history().empty());
    CHECK(colour.layer_count() == 1);
}

TEST_CASE("an image layer comes back exactly through undo, redo and the files of the history",
          "[document][image_layer]") {
    const auto directory = starbench::test::fresh_directory("document_image_layer_history");
    starbench::HistorySettings settings;
    settings.memory_budget = 0;
    settings.directory = directory;
    const starbench::HistoryStorage storage(settings);
    Image base(9, 7, 3);
    for (float& sample : base.samples()) {
        sample = 0.25F;
    }
    Document document(std::move(base), storage);
    const Image image = named_image(4, 11, 3);
    const LayerId id = document.add_image_layer(image, "Placed", 1);
    const auto after = starbench::test::snapshot(document);
    const Image composite = *document.render();
    // More steps, so that the state with the layer is one the history keeps in its files.
    document.rename_layer(id, "Renamed");
    document.set_layer_opacity(id, 0.5);
    document.move_to(0);
    CHECK(document.layer_count() == 1);
    document.move_to(1);
    CHECK(starbench::test::same_state(starbench::test::snapshot(document), after));
    CHECK(same_samples(*document.render(), composite));
    document.undo();
    document.redo();
    CHECK(starbench::test::same_state(starbench::test::snapshot(document), after));
    check_placed(document, id, image, PixelOffset{2, -2});
}

TEST_CASE("a placed layer moves with its mask, and the result does not depend on the threads",
          "[document][image_layer]") {
    const Image image = named_image(5, 3, 3);
    ExecutionContext one;
    one.thread_limit = 1;
    Document single = base_document(400, 300, 3);
    Document many = base_document(400, 300, 3);
    const Image large = named_image(130, 250, 3);
    single.add_image_layer(large, "Large", 1, {}, one);
    many.add_image_layer(large, "Large", 1);
    CHECK(same_samples(*single.layer_at(1).pixels(), *many.layer_at(1).pixels()));
    CHECK(same_samples(*single.layer_at(1).mask(), *many.layer_at(1).mask()));

    Document document = base_document(9, 7, 3);
    const LayerId id = document.add_image_layer(image, "Small", 1);
    REQUIRE(document.transform_layer(id, starbench::LayerTransform::translation(1, 0)));
    check_placed(document, id, image, PixelOffset{3, 2});
}
