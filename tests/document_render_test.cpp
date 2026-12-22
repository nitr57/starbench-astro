// SPDX-License-Identifier: GPL-3.0-or-later

// Flattening a document: the composite against a straightforward implementation, exact mixing,
// adjustment layers with the real processes, sharing instead of copying, and the render cache.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::Document;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_composite;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

/// Whether the samples of two images are bit-identical (metadata is not compared).
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// An image with random samples and the special values of add_special_values.
Image special_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = varied_image(width, height, channels, seed);
    starbench::test::add_special_values(image, seed);
    return image;
}

/// A dark image like a linear image from stacking, with a background of about 0.03.
Image dark_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = varied_image(width, height, channels, seed);
    for (float& sample : image.samples()) {
        sample = std::abs(sample) / 16.0F;
    }
    return image;
}

/// A random stack of layers on a random image: pixel layers with special values, adjustment
/// layers with processes that accept any composite, random visibility, opacity and masks.
Document random_document(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                         const OffsetProcess& offset) {
    std::mt19937 generator(seed);
    const auto chance = [&](int percent) {
        return std::uniform_int_distribution<int>(0, 99)(generator) < percent;
    };
    Document document(special_image(width, height, channels, seed));
    const std::size_t layers = std::uniform_int_distribution<std::size_t>(1, 6)(generator);
    for (std::size_t i = 0; i < layers; ++i) {
        const std::size_t position =
            std::uniform_int_distribution<std::size_t>(0, document.layer_count())(generator);
        LayerId id{};
        const int kind = std::uniform_int_distribution<int>(0, 3)(generator);
        if (kind == 0) {
            id = document.add_pixel_layer(
                special_image(width, height, channels, seed * 31U + static_cast<unsigned>(i)),
                "Pixel", position);
        } else if (kind == 1) {
            ParameterSet parameters = process("midtone_stretch").default_parameters();
            parameters.set("black_point", 0.05);
            parameters.set("midtone", 0.2);
            id = document.add_adjustment_layer(process("midtone_stretch"), parameters, "Stretch",
                                               position);
        } else if (kind == 2) {
            id = document.add_adjustment_layer(process("arcsinh_stretch"),
                                               process("arcsinh_stretch").default_parameters(),
                                               "Arcsinh", position);
        } else {
            id = document.add_adjustment_layer(offset, offset.with_offset(0.375), "Offset",
                                               position);
        }
        if (chance(20)) {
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

} // namespace

TEST_CASE("the composite equals a straightforward flattening, bit for bit", "[document][render]") {
    const OffsetProcess offset;
    for (const auto& [width, height] : {std::tuple{1, 1}, std::tuple{13, 7}, std::tuple{64, 33},
                                        std::tuple{301, 7}, std::tuple{3, 129}}) {
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            for (unsigned seed = 1; seed <= 12; ++seed) {
                CAPTURE(width, height, channels, seed);
                Document document =
                    random_document(static_cast<std::size_t>(width),
                                    static_cast<std::size_t>(height), channels, seed, offset);
                const Image expected = reference_composite(document);
                const auto rendered = document.render();
                CHECK(same_samples(*rendered, expected));
                CHECK(rendered->metadata() == starbench::ImageMetadata{});
                // Again from the cache, and through flattened_image with the metadata.
                CHECK(document.render() == rendered);
                Image with_metadata = expected;
                with_metadata.metadata() = document.metadata();
                CHECK(identical(document.flattened_image(), with_metadata));
            }
        }
    }
}

TEST_CASE("mixing is exact at weights 0 and 1 for every pair of special values",
          "[document][render]") {
    constexpr std::array<std::uint32_t, 12> bits{
        0x7FC00000U, 0xFFC00001U, 0x7F800001U, 0x7F800000U, 0xFF800000U, 0x00000000U,
        0x80000000U, 0x00000001U, 0x7F7FFFFFU, 0xFF7FFFFFU, 0x3F000000U, 0xBF800000U};
    const std::size_t n = bits.size();
    Image below(n, n, 1);
    Image above(n, n, 1);
    for (std::size_t y = 0; y < n; ++y) {
        for (std::size_t x = 0; x < n; ++x) {
            below.at(x, y) = std::bit_cast<float>(bits[y]);
            above.at(x, y) = std::bit_cast<float>(bits[x]);
        }
    }
    const auto bits_of = [](float value) { return std::bit_cast<std::uint32_t>(value); };

    for (const double opacity : {0.0, 1.0, 0.5, 0.0625, 0.999}) {
        CAPTURE(opacity);
        Document document(below);
        const LayerId top = document.add_pixel_layer(above, "Above", 1);
        document.set_layer_opacity(top, opacity);
        const auto result = document.render();
        for (std::size_t y = 0; y < n; ++y) {
            for (std::size_t x = 0; x < n; ++x) {
                CAPTURE(x, y);
                const float b = below.at(x, y);
                const float a = above.at(x, y);
                const float r = result->at(x, y);
                if (opacity == 0.0) {
                    CHECK(bits_of(r) == bits_of(b));
                } else if (opacity == 1.0) {
                    CHECK(bits_of(r) == bits_of(a));
                } else if (std::isnan(a)) {
                    CHECK(bits_of(r) == bits_of(a));
                } else if (std::isnan(b)) {
                    CHECK(bits_of(r) == bits_of(b));
                } else if (std::isinf(a) && std::isinf(b)) {
                    CHECK((a == b ? bits_of(r) == bits_of(a) : std::isnan(r)));
                } else if (std::isinf(a) || std::isinf(b)) {
                    CHECK(r == (std::isinf(a) ? a : b));
                } else {
                    // Between the two samples.
                    CHECK(r >= std::min(a, b));
                    CHECK(r <= std::max(a, b));
                    CHECK(bits_of(r) == bits_of(starbench::test::reference_mix(b, a, opacity)));
                }
            }
        }
    }

    // A mask with weights 0 and 1 picks bits the same way.
    Document document(below);
    const LayerId top = document.add_pixel_layer(above, "Above", 1);
    Image mask(n, n, 1);
    for (std::size_t i = 0; i < mask.sample_count(); ++i) {
        mask.samples()[i] = i % 3 == 0 ? 1.0F : (i % 3 == 1 ? 0.0F : -0.0F);
    }
    document.set_layer_mask(top, mask);
    const auto result = document.render();
    for (std::size_t i = 0; i < mask.sample_count(); ++i) {
        CHECK(bits_of(result->samples()[i]) ==
              bits_of(i % 3 == 0 ? above.samples()[i] : below.samples()[i]));
    }
}

TEST_CASE("an adjustment layer equals its process applied to the composite below",
          "[document][render]") {
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    for (const char* identifier :
         {"midtone_stretch", "auto_stretch", "arcsinh_stretch", "star_stretch",
          "statistical_stretch", "balanced_stretch", "detail_preserving_stretch"}) {
        CAPTURE(identifier, channels);
        const Process& adjustment = process(identifier);
        const Image base = dark_image(97, 61, channels, 5);
        Document document(base);
        const LayerId id =
            document.add_adjustment_layer(adjustment, adjustment.default_parameters(), "A", 1);

        Image expected = base;
        adjustment.apply(expected, adjustment.default_parameters());
        CHECK(same_samples(*document.render(), expected));

        // Over a mixed pixel layer, with opacity and a mask on the adjustment layer.
        const Image overlay = dark_image(97, 61, channels, 6);
        const LayerId over = document.add_pixel_layer(overlay, "Overlay", 1);
        document.set_layer_opacity(over, 0.3);
        document.set_layer_opacity(id, 0.75);
        document.set_layer_mask(id, weight_image(97, 61, 7));
        CHECK(same_samples(*document.render(), reference_composite(document)));
    }
}

TEST_CASE("a single opaque pixel layer is rendered without any copy", "[document][render]") {
    Document document(varied_image(31, 17, 3));
    const auto pixels = document.layer_at(0).pixels();
    CHECK(document.render() == pixels);
    CHECK(document.render_cache_memory() == 0);
    CHECK(document.last_render_statistics().computed_layers == 0);

    // Layers below the top opaque pixel layer cannot show and are not computed.
    const OffsetProcess offset;
    const LayerId adjustment =
        document.add_adjustment_layer(offset, offset.with_offset(1.0), "Hidden below", 1);
    const LayerId top = document.add_pixel_layer(varied_image(31, 17, 3, 2), "Top", 2);
    CHECK(document.render() == document.layer(top).pixels());
    CHECK(offset.runs() == 0);
    CHECK(document.render_cache_memory() == 0);

    // Hiding the top layer brings the layers below into play.
    document.set_layer_visible(top, false);
    const auto composite = document.render();
    CHECK(offset.runs() == 1);
    CHECK(same_samples(*composite, reference_composite(document)));
    document.set_layer_visible(adjustment, false);
    CHECK(document.render() == pixels);
}

TEST_CASE("a document without a visible layer renders black, allocated once",
          "[document][render]") {
    Document document(varied_image(31, 17, 3));
    document.set_layer_visible(document.layer_at(0).id(), false);
    const auto black = document.render();
    CHECK(same_samples(*black, Image(31, 17, 3)));
    CHECK(document.render() == black);
    CHECK(document.render_cache_memory() == 31 * 17 * 3 * sizeof(float));

    // Opacity 0 counts as invisible.
    document.set_layer_visible(document.layer_at(0).id(), true);
    document.set_layer_opacity(document.layer_at(0).id(), 0.0);
    CHECK(document.render() == black);
}

TEST_CASE("nothing below a changed layer is computed again", "[document][render]") {
    const std::size_t width = 64;
    const std::size_t height = 48;
    const OffsetProcess low("test_low");
    const OffsetProcess middle("test_middle");
    const OffsetProcess high("test_high");
    Document document(varied_image(width, height, 3, 1));
    // From the bottom: Image, Low, Mixed (pixel, opacity 0.5), Middle, High.
    const LayerId low_id = document.add_adjustment_layer(low, low.with_offset(0.25), "Low", 1);
    const LayerId mixed = document.add_pixel_layer(varied_image(width, height, 3, 2), "Mixed", 2);
    document.set_layer_opacity(mixed, 0.5);
    const LayerId middle_id =
        document.add_adjustment_layer(middle, middle.with_offset(0.5), "Middle", 3);
    const LayerId high_id =
        document.add_adjustment_layer(high, high.with_offset(-0.125), "High", 4);

    // Checks what a render computes: the number of layers and the runs of each process.
    const auto check_render = [&](std::size_t computed, std::size_t low_runs,
                                  std::size_t middle_runs, std::size_t high_runs) {
        const std::size_t low_before = low.runs();
        const std::size_t middle_before = middle.runs();
        const std::size_t high_before = high.runs();
        const auto result = document.render();
        CHECK(document.last_render_statistics().computed_layers == computed);
        CHECK(low.runs() - low_before == low_runs);
        CHECK(middle.runs() - middle_before == middle_runs);
        CHECK(high.runs() - high_before == high_runs);
        CHECK(same_samples(*result, reference_composite(document)));
        return result;
    };
    const auto first = check_render(4, 1, 1, 1);
    CHECK(document.last_render_statistics().reused_layers == 0);

    // Unchanged: nothing is computed, nothing allocated, the same composite comes back.
    const std::size_t memory = document.render_cache_memory();
    CHECK(document.render() == first);
    CHECK(document.last_render_statistics().computed_layers == 0);
    CHECK(document.last_render_statistics().reused_layers == 4);
    CHECK(document.render_cache_memory() == memory);
    CHECK(memory == 4 * width * height * 3 * sizeof(float));

    // A rename is a history step, but even at the bottom it changes no render input.
    const LayerId bottom = document.layer_at(0).id();
    const auto original = document.layer(bottom).name();
    document.rename_layer(bottom, "Sky");
    CHECK(document.layer(bottom).name() == "Sky");
    CHECK(check_render(0, 0, 0, 0) == first);
    document.undo();
    CHECK(document.layer(bottom).name() == original);
    CHECK(check_render(0, 0, 0, 0) == first);
    document.redo();
    CHECK(document.layer(bottom).name() == "Sky");
    CHECK(check_render(0, 0, 0, 0) == first);

    // Parameters of Middle: Middle and High only.
    document.set_adjustment_parameters(middle_id, middle.with_offset(0.75));
    check_render(2, 0, 1, 1);
    CHECK(document.last_render_statistics().reused_layers == 2);
    // Opacity of the pixel layer Mixed: Mixed, Middle and High.
    document.set_layer_opacity(mixed, 0.25);
    check_render(3, 0, 1, 1);
    // A mask on High: High only.
    document.set_layer_mask(high_id, weight_image(width, height, 3));
    check_render(1, 0, 0, 1);
    // Hiding Low: everything above it, but not the bottom layer, which is not computed at all.
    document.set_layer_visible(low_id, false);
    check_render(3, 0, 1, 1);
    // Showing it again: its composite was kept, only the layers above it are computed.
    document.set_layer_visible(low_id, true);
    check_render(3, 0, 1, 1);
    // Opacity of High: High only.
    document.set_layer_opacity(high_id, 0.5);
    check_render(1, 0, 0, 1);
    // Undo restores the composite without computing below the changed layer.
    document.undo();
    check_render(1, 0, 0, 1);
}

TEST_CASE("the render cache keeps within its limit, the active layer's input last",
          "[document][render]") {
    const std::size_t width = 40;
    const std::size_t height = 30;
    const std::size_t image_bytes = width * height * 3 * sizeof(float);
    const OffsetProcess first("test_first");
    const OffsetProcess second("test_second");
    const OffsetProcess third("test_third");
    Document document(varied_image(width, height, 3, 1));
    CHECK(document.render_cache_limit() == Document::default_render_cache_limit);
    const LayerId a = document.add_adjustment_layer(first, first.with_offset(0.25), "A", 1);
    const LayerId b = document.add_adjustment_layer(second, second.with_offset(0.25), "B", 2);
    const LayerId c = document.add_adjustment_layer(third, third.with_offset(0.25), "C", 3);
    (void)document.render();
    CHECK(document.render_cache_memory() == 3 * image_bytes);

    // Two images: the final composite and the input of the active layer stay.
    document.set_active_layer(b);
    document.set_render_cache_limit(2 * image_bytes);
    CHECK(document.render_cache_limit() == 2 * image_bytes);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    const auto final_composite = document.render();
    CHECK(document.last_render_statistics().computed_layers == 0);
    // The input of B (the composite up to A) is kept: changing B computes B and C only.
    document.set_adjustment_parameters(b, second.with_offset(0.5));
    (void)document.render();
    CHECK(document.last_render_statistics().computed_layers == 2);
    CHECK(first.runs() == 1);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    (void)final_composite;

    // One image: only the final composite stays.
    document.set_render_cache_limit(image_bytes);
    CHECK(document.render_cache_memory() == image_bytes);
    (void)document.render();
    CHECK(document.last_render_statistics().computed_layers == 0);
    document.set_adjustment_parameters(c, third.with_offset(0.5));
    (void)document.render();
    CHECK(document.last_render_statistics().computed_layers == 3);

    // Nothing.
    document.set_render_cache_limit(0);
    CHECK(document.render_cache_memory() == 0);
    (void)document.render();
    CHECK(document.render_cache_memory() == 0);
    CHECK(document.last_render_statistics().computed_layers == 3);

    document.set_render_cache_limit(Document::default_render_cache_limit);
    (void)document.render();
    CHECK(document.render_cache_memory() == 3 * image_bytes);
    document.drop_render_cache();
    CHECK(document.render_cache_memory() == 0);
    (void)document.render();
    CHECK(document.last_render_statistics().computed_layers == 3);
    (void)a;
}

TEST_CASE("a limit of one composite keeps the input of the top layer when that layer is active",
          "[document][render]") {
    // The layers of an image whose composites are larger than its limit: an expensive one in
    // the middle, a cheap one at the top that is changed again and again.
    const std::size_t width = 40;
    const std::size_t height = 30;
    const std::size_t image_bytes = width * height * 3 * sizeof(float);
    const OffsetProcess low("test_low");
    const OffsetProcess expensive("test_expensive");
    const OffsetProcess top("test_top");
    Document document(varied_image(width, height, 3, 1));
    static_cast<void>(document.add_adjustment_layer(low, low.with_offset(0.25), "Low", 1));
    static_cast<void>(
        document.add_adjustment_layer(expensive, expensive.with_offset(0.25), "Expensive", 2));
    const LayerId top_id = document.add_adjustment_layer(top, top.with_offset(0.25), "Top", 3);
    document.set_active_layer(top_id);

    // All three fit: nothing is given up.
    static_cast<void>(document.render());
    CHECK(document.last_render_statistics().dropped_composites == 0);

    // One: the composite below the top layer stays, and each change of the top layer computes
    // that layer alone; the render says what it gave up.
    document.set_render_cache_limit(image_bytes);
    CHECK(document.render_cache_memory() == image_bytes);
    std::shared_ptr<const Image> result;
    for (const double offset : {0.5, 0.375, 0.125}) {
        document.set_adjustment_parameters(top_id, top.with_offset(offset));
        result = document.render();
        CHECK(document.last_render_statistics().computed_layers == 1);
        CHECK(document.last_render_statistics().dropped_composites == 1);
    }
    CHECK(low.runs() == 1);
    CHECK(expensive.runs() == 1);
    CHECK(top.runs() == 4);
    // The reference applies the processes itself.
    CHECK(same_samples(*result, reference_composite(document)));

    // Two: both the input of the top layer and the final composite stay.
    document.set_render_cache_limit(2 * image_bytes);
    document.set_adjustment_parameters(top_id, top.with_offset(0.0));
    static_cast<void>(document.render());
    CHECK(document.last_render_statistics().computed_layers == 1);
    CHECK(document.last_render_statistics().dropped_composites == 0);
    static_cast<void>(document.render());
    CHECK(document.last_render_statistics().computed_layers == 0);
}

TEST_CASE("a document takes the composites a copy computed below the layer it changed",
          "[document][render]") {
    const std::size_t width = 40;
    const std::size_t height = 30;
    const std::size_t image_bytes = width * height * 3 * sizeof(float);
    const OffsetProcess low("test_low");
    const OffsetProcess middle("test_middle");
    const OffsetProcess top("test_top");
    Document document(varied_image(width, height, 3, 1));
    static_cast<void>(document.add_adjustment_layer(low, low.with_offset(0.25), "Low", 1));
    const LayerId middle_id =
        document.add_adjustment_layer(middle, middle.with_offset(0.25), "Middle", 2);
    const LayerId top_id = document.add_adjustment_layer(top, top.with_offset(0.25), "Top", 3);
    // A render that could keep nothing, as one under a limit smaller than a composite.
    document.set_render_cache_limit(0);
    static_cast<void>(document.render());
    document.set_render_cache_limit(Document::default_render_cache_limit);
    REQUIRE(document.render_cache_memory() == 0);

    // A copy with other settings of the top layer computes everything; the document takes the
    // composites below the top layer, not the copy's top one.
    Document copy = document;
    copy.set_adjustment_parameters(top_id, top.with_offset(0.5));
    static_cast<void>(copy.render());
    CHECK(copy.last_render_statistics().computed_layers == 3);
    document.take_composites(copy);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    // Taking them again changes nothing; a document takes nothing from itself.
    document.take_composites(copy);
    document.take_composites(document);
    CHECK(document.render_cache_memory() == 2 * image_bytes);

    // The next copies compute the top layer alone.
    for (const double offset : {0.375, 0.125}) {
        Document next = document;
        next.set_adjustment_parameters(top_id, top.with_offset(offset));
        static_cast<void>(next.render());
        CHECK(next.last_render_statistics().computed_layers == 1);
        document.take_composites(next);
    }
    CHECK(low.runs() == 2);
    CHECK(middle.runs() == 2);

    // Copies that change the top layer each give it the same new revision. A copy's composite
    // of the top layer is never taken for the document's, whose top layer changed otherwise.
    Document other = document;
    other.set_adjustment_parameters(top_id, top.with_offset(-0.25));
    static_cast<void>(other.render());
    document.set_adjustment_parameters(top_id, top.with_offset(0.0625));
    document.take_composites(other);
    const auto result = document.render();
    CHECK(document.last_render_statistics().computed_layers == 1);
    CHECK(same_samples(*result, reference_composite(document)));

    // A copy that changed the middle layer gives nothing at or above it.
    Document changed = document;
    changed.set_adjustment_parameters(middle_id, middle.with_offset(0.5));
    static_cast<void>(changed.render());
    document.drop_render_cache();
    document.take_composites(changed);
    CHECK(document.render_cache_memory() == image_bytes);
    const auto again = document.render();
    CHECK(document.last_render_statistics().computed_layers == 2);
    CHECK(same_samples(*again, reference_composite(document)));

    // Within the limit: a document that holds nothing takes nothing beyond it.
    Document small = document;
    small.drop_render_cache();
    small.set_render_cache_limit(image_bytes);
    small.take_composites(document);
    CHECK(small.render_cache_memory() <= image_bytes);
}

TEST_CASE("the composite does not depend on the number of threads", "[document][render]") {
    const OffsetProcess offset;
    const Document original = random_document(613, 409, 3, 4, offset);
    Document single = original;
    ExecutionContext one;
    one.thread_limit = 1;
    const auto expected = single.render(one);
    for (const unsigned threads : {2U, 3U, 0U}) {
        CAPTURE(threads);
        Document document = original;
        document.drop_render_cache();
        ExecutionContext context;
        context.thread_limit = threads;
        CHECK(same_samples(*document.render(context), *expected));
    }
}

TEST_CASE("copies of a document can be changed and rendered on different threads at once",
          "[document][render]") {
    const OffsetProcess offset;
    Document original = random_document(257, 131, 3, 6, offset);
    (void)original.add_pixel_layer(dark_image(257, 131, 3, 7), "Base", 0);
    const auto first = original.render();
    const Image first_samples = *first;
    const LayerId base = original.layer_at(0).id();
    const LayerId top = original.layer_at(original.layer_count() - 1).id();

    // The copies share the layers and the cached composites of the original.
    constexpr std::size_t count = 4;
    std::vector<Document> copies(count, original);
    std::vector<std::shared_ptr<const Image>> changed(count);
    std::vector<std::shared_ptr<const Image>> undone(count);
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < count; ++i) {
        threads.emplace_back([&, i] {
            Document& document = copies[i];
            (void)document.render();
            document.apply(offset, offset.with_offset(0.0625 * static_cast<double>(i + 1)),
                           {.layer = base, .part = starbench::TargetPart::pixels});
            document.set_layer_opacity(top, 0.125 + 0.25 * static_cast<double>(i));
            changed[i] = document.render();
            document.undo();
            document.undo();
            undone[i] = document.render();
        });
    }
    // Meanwhile the original is read and its composite is read on two more threads.
    std::atomic<std::size_t> layers{0};
    std::atomic<std::size_t> finite{0};
    threads.emplace_back([&] { layers = original.layer_count() + original.history().size(); });
    threads.emplace_back([&] {
        finite =
            static_cast<std::size_t>(std::count_if(first->samples().begin(), first->samples().end(),
                                                   [](float s) { return std::isfinite(s); }));
    });
    for (std::thread& thread : threads) {
        thread.join();
    }

    CHECK(layers == original.layer_count() + original.history().size());
    CHECK(finite == static_cast<std::size_t>(std::count_if(
                        first_samples.samples().begin(), first_samples.samples().end(),
                        [](float s) { return std::isfinite(s); })));
    CHECK(same_samples(*first, first_samples));
    for (std::size_t i = 0; i < count; ++i) {
        CAPTURE(i);
        CHECK(same_samples(*undone[i], first_samples));
        copies[i].redo();
        copies[i].redo();
        CHECK(same_samples(*changed[i], reference_composite(copies[i])));
    }
}

TEST_CASE("render reports rising progress up to 1 on the calling thread", "[document][render]") {
    Document document(dark_image(613, 409, 3, 1));
    (void)document.add_adjustment_layer(process("auto_stretch"),
                                        process("auto_stretch").default_parameters(), "Auto", 1);
    const LayerId over = document.add_pixel_layer(dark_image(613, 409, 3, 2), "Over", 2);
    document.set_layer_mask(over, weight_image(613, 409, 3));
    (void)document.add_adjustment_layer(
        process("arcsinh_stretch"), process("arcsinh_stretch").default_parameters(), "Asinh", 3);

    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        std::vector<double> fractions;
        bool other_thread = false;
        const auto caller = std::this_thread::get_id();
        ExecutionContext context;
        context.progress = [&](double fraction) {
            fractions.push_back(fraction);
            other_thread = other_thread || std::this_thread::get_id() != caller;
        };
        (void)document.render(context);
        CHECK_FALSE(other_thread);
        REQUIRE_FALSE(fractions.empty());
        CHECK(fractions.back() == 1.0);
        CHECK(fractions.front() >= 0.0);
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    }
}

TEST_CASE("a failing or cancelled render changes nothing and keeps the valid composites",
          "[document][render]") {
    const OffsetProcess low("test_low");
    const OffsetProcess top("test_top");
    Document document(varied_image(201, 77, 3, 1));
    (void)document.add_adjustment_layer(low, low.with_offset(0.25), "Low", 1);
    ParameterSet failing = top.default_parameters();
    failing.set("fail", true);
    const LayerId top_id = document.add_adjustment_layer(top, failing, "Top", 2);
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();

    CHECK_THROWS_MATCHES((void)document.render(), ProcessError,
                         MessageMatches(ContainsSubstring("failing as the test asked")));
    CHECK(same_state(snapshot(document), before));
    CHECK(document.history().size() == steps);
    CHECK(low.runs() == 1);
    CHECK(document.last_render_statistics().computed_layers == 1);

    // The composite up to Low stays valid.
    document.set_adjustment_parameters(top_id, top.with_offset(0.5));
    (void)document.render();
    CHECK(low.runs() == 1);
    CHECK(document.last_render_statistics().computed_layers == 1);

    // Cancelled before and while running.
    document.drop_render_cache();
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS((void)document.render(context), ProcessCancelled);
    CHECK(low.runs() == 1);
    cancel = false;
    context.progress = [&](double fraction) {
        if (fraction > 0.0 && fraction < 1.0) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS((void)document.render(context), ProcessCancelled);
    CHECK(same_state(snapshot(document), [&] {
        auto expected = before;
        expected.layers[2].parameters = top.with_offset(0.5);
        return expected;
    }()));

    // A failure reported through the progress callback.
    context.cancel = nullptr;
    context.progress = [](double fraction) {
        if (fraction > 0.6) {
            throw std::runtime_error("failed for the test");
        }
    };
    document.drop_render_cache();
    CHECK_THROWS_MATCHES((void)document.render(context), std::runtime_error,
                         MessageMatches(ContainsSubstring("failed for the test")));
    CHECK(same_samples(*document.render(), reference_composite(document)));
}

TEST_CASE("an adjustment layer whose process refuses the composite fails the render",
          "[document][render]") {
    // auto_stretch cannot brighten a background at or below 0, here the black below the stack.
    Document document(varied_image(31, 17, 3));
    const LayerId bottom = document.layer_at(0).id();
    (void)document.add_adjustment_layer(process("auto_stretch"),
                                        process("auto_stretch").default_parameters(), "Auto", 1);
    document.set_layer_visible(bottom, false);
    CHECK_THROWS_MATCHES((void)document.render(), ProcessError,
                         MessageMatches(ContainsSubstring("is at or below 0")));
    document.set_layer_visible(bottom, true);
    CHECK_NOTHROW((void)document.render());
}

TEST_CASE("a failed or cancelled adjustment layer leaves the composite below as it was",
          "[document][render]") {
    const bool over_black = GENERATE(false, true);
    CAPTURE(over_black);
    const OffsetProcess offset;
    Document document(varied_image(61, 37, 3, 1));
    const auto base = document.layer_at(0).pixels();
    const LayerId bottom = document.layer_at(0).id();
    ParameterSet failing = offset.with_offset(0.25);
    failing.set("fail", true);
    const LayerId id = document.add_adjustment_layer(offset, failing, "A", 1);
    document.set_layer_visible(bottom, !over_black);
    CHECK_THROWS_AS((void)document.render(), ProcessError);
    document.set_adjustment_parameters(id, offset.with_offset(0.25));
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double) { cancel = true; };
    CHECK_THROWS_AS((void)document.render(context), ProcessCancelled);
    CHECK(same_samples(*base, varied_image(61, 37, 3, 1)));
    CHECK(same_samples(*document.render(), reference_composite(document)));
}

TEST_CASE("an adjustment layer's process reads the composite and its result is kept as it is",
          "[document][render]") {
    const bool mixed = GENERATE(false, true);
    CAPTURE(mixed);
    const OffsetProcess offset;
    Document document(varied_image(61, 37, 3, 1));
    const auto base = document.layer_at(0).pixels();
    const LayerId id = document.add_adjustment_layer(offset, offset.with_offset(0.25), "A", 1);
    if (mixed) {
        document.set_layer_mask(id, weight_image(61, 37, 2));
    }
    const auto result = document.render();
    // The process read the composite below (here the bottom layer's own samples) and left it as
    // it was; its result is the composite, mixed in place.
    CHECK(offset.last_input() == base->samples().data());
    CHECK(same_samples(*base, varied_image(61, 37, 3, 1)));
    CHECK(result->samples().data() == offset.last_result());
    CHECK(document.render_cache_memory() == 61 * 37 * 3 * sizeof(float));
}
