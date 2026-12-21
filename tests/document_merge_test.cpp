// SPDX-License-Identifier: GPL-3.0-or-later

// Merging layers and editing runs of adjustment layers: flattening an adjustment layer into the
// pixels, merging a layer down and flattening the image keep the picture (bit for bit where the
// header says so, for every blend mode, with opacity and masks), are one step that undo and redo
// take back exactly, refuse what would change the picture, leave the render cache consistent and
// work with every tier of the history storage; consecutive changes of the parameters of one
// adjustment layer continue one step.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::BlendMode;
using starbench::Document;
using starbench::DocumentError;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterEdit;
using starbench::ParameterError;
using starbench::ParameterSet;
using starbench::Process;
using starbench::StateLocation;
using starbench::StepKind;
using starbench::TargetPart;
using starbench::test::DocumentSnapshot;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

const Process& listed(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

ParameterSet stretch(double midtone) {
    ParameterSet parameters = listed("midtone_stretch").default_parameters();
    parameters.set("midtone", midtone);
    return parameters;
}

/// Whether the samples of two images are bit-identical (metadata is not compared).
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// The largest difference between finite samples of two images of the same size, relative to
/// the larger magnitude where that is above 1; infinite if their sizes differ or a sample is
/// finite in one and not in the other.
double largest_difference(const Image& a, const Image& b) {
    if (a.sample_count() != b.sample_count()) {
        return INFINITY;
    }
    double largest = 0.0;
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        const double x = a.samples()[i];
        const double y = b.samples()[i];
        if (std::isfinite(x) != std::isfinite(y)) {
            return INFINITY;
        }
        if (std::isfinite(x)) {
            largest = std::max(largest, std::abs(x - y) / std::max(1.0, std::abs(x)));
        }
    }
    return largest;
}

/// An image with finite samples from 0 to 1.
Image finite_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = varied_image(width, height, channels, seed);
    for (float& sample : image.samples()) {
        sample = std::isfinite(sample) ? std::clamp(std::abs(sample), 0.0F, 1.0F) : 0.5F;
    }
    return image;
}

/// The composite as a plain image.
Image picture(Document& document) { return *document.render(); }

/// Undoes the last step and redoes it, checking both states against their snapshots and the
/// pictures against those given.
void check_undo_redo(Document& document, const DocumentSnapshot& before,
                     const Image& picture_before, const DocumentSnapshot& after,
                     const Image& picture_after) {
    document.undo();
    CHECK(same_state(snapshot(document), before));
    CHECK(same_samples(picture(document), picture_before));
    document.redo();
    CHECK(same_state(snapshot(document), after));
    CHECK(same_samples(picture(document), picture_after));
}

constexpr std::size_t width = 24;
constexpr std::size_t height = 16;

} // namespace

TEST_CASE("flattening an adjustment layer into the layer below keeps the picture bit for bit",
          "[document][merge]") {
    const OffsetProcess offset;
    for (const BlendMode mode : starbench::all_blend_modes()) {
        for (const bool weighted : {false, true}) {
            CAPTURE(starbench::blend_mode_identifier(mode), weighted);
            Document document(varied_image(width, height, 3, 3));
            const LayerId base = document.active_layer();
            // A layer in between that is hidden does not count.
            const LayerId hidden =
                document.add_pixel_layer(varied_image(width, height, 3, 4), "Hidden", 1);
            document.set_layer_visible(hidden, false);
            const LayerId curves =
                document.add_adjustment_layer(offset, offset.with_offset(0.25), "Offset", 2);
            document.set_layer_blend_mode(curves, mode);
            if (weighted) {
                document.set_layer_opacity(curves, 0.6);
                document.set_layer_mask(curves, weight_image(width, height, 5));
            }
            // A layer above, which sees the same composite below it afterwards.
            const LayerId stars =
                document.add_pixel_layer(varied_image(width, height, 3, 6), "Stars", 3);
            document.set_layer_blend_mode(stars, BlendMode::screen);
            document.set_layer_opacity(stars, 0.5);
            document.set_active_layer(curves);

            CHECK_FALSE(document.flatten_problem(curves));
            CHECK(document.flatten_target(curves) == base);
            const Image picture_before = picture(document);
            const DocumentSnapshot before = snapshot(document);
            const auto steps = document.history().size();
            const std::shared_ptr<const Image> hidden_pixels = document.layer(hidden).pixels();

            CHECK(document.flatten_adjustment_layer(curves) == base);
            CHECK(same_samples(picture(document), picture_before));
            // Only the layer below changed; the hidden layer stays where it was.
            CHECK(document.layer_ids() == std::vector<LayerId>{base, hidden, stars});
            CHECK(document.layer(hidden).pixels() == hidden_pixels);
            CHECK(document.layer(base).kind() == LayerKind::pixel);
            CHECK(document.layer(base).blend_mode() == BlendMode::normal);
            CHECK(document.layer(base).opacity() == 1.0);
            CHECK_FALSE(document.layer(base).mask());
            CHECK(document.active_layer() == base);
            REQUIRE(document.history().size() == steps + 1);
            const starbench::HistoryStep& step = document.history().back();
            CHECK(step.kind == StepKind::flatten_adjustment_layer);
            CHECK(step.description == "Flatten the adjustment layer 'Offset' into 'Image'");
            CHECK_FALSE(step.replayable);
            REQUIRE(step.target);
            CHECK(step.target->layer == base);
            CHECK(step.target->part == TargetPart::pixels);
            check_undo_redo(document, before, picture_before, snapshot(document), picture_before);
        }
    }
}

TEST_CASE("a flattened listed process is a step the history can recompute", "[document][merge]") {
    // Histogram Stretch is a process of the list: in the normal mode with opacity 1 its result is
    // a process step through the mask, which the history recomputes after dropping it.
    const HistoryStorage storage(
        HistorySettings{.memory_budget = 0,
                        .directory = starbench::test::fresh_directory("document-merge-recompute"),
                        .disk_budget = starbench::default_history_disk_budget,
                        .recompute_limit = 1e9});
    for (const bool masked : {false, true}) {
        CAPTURE(masked);
        Document document(varied_image(width, height, 3, 7), storage);
        const LayerId base = document.active_layer();
        const LayerId curves =
            document.add_adjustment_layer(listed("midtone_stretch"), stretch(0.2), "Stretch", 1);
        if (masked) {
            document.set_layer_mask(curves, weight_image(width, height, 8));
        }
        const Image picture_before = picture(document);
        const DocumentSnapshot before = snapshot(document);
        document.flatten_adjustment_layer(curves);
        CHECK(same_samples(picture(document), picture_before));
        CHECK(same_samples(*document.layer(base).pixels(), picture_before));
        const DocumentSnapshot after = snapshot(document);

        document.undo();
        storage.wait_until_idle();
        // Nothing is kept in memory beyond the current state: the flattened pixels are
        // recomputed rather than written to disk.
        CHECK(document.state_info(document.history_position() + 1).location ==
              StateLocation::recomputed);
        document.redo();
        CHECK(same_state(snapshot(document), after));
        storage.wait_until_idle();
        document.undo();
        CHECK(same_state(snapshot(document), before));
    }
}

TEST_CASE("flattening merges the layers that make the composite below", "[document][merge]") {
    const OffsetProcess offset;
    SECTION("a layer that does not cover what lies below it, and one above it") {
        Document document(varied_image(width, height, 3, 9));
        const LayerId base = document.active_layer();
        const LayerId covered =
            document.add_pixel_layer(varied_image(width, height, 3, 10), "Covered", 0);
        document.set_layer_opacity(base, 0.7);
        document.set_layer_mask(base, weight_image(width, height, 11));
        const LayerId stars =
            document.add_pixel_layer(varied_image(width, height, 3, 12), "Stars", 2);
        document.set_layer_blend_mode(stars, BlendMode::lighten);
        const LayerId off = document.add_pixel_layer(varied_image(width, height, 3, 13), "Off", 3);
        document.set_layer_opacity(off, 0.0);
        const LayerId curves =
            document.add_adjustment_layer(offset, offset.with_offset(-0.1), "Offset", 4);
        document.set_layer_blend_mode(curves, BlendMode::multiply);
        document.set_layer_opacity(curves, 0.8);
        const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 14), "Top", 5);
        document.set_layer_opacity(top, 0.3);

        // Image lets Covered show through: the composite below starts from Covered.
        CHECK(document.flatten_target(curves) == covered);
        const Image picture_before = picture(document);
        const DocumentSnapshot before = snapshot(document);
        CHECK(document.flatten_adjustment_layer(curves) == covered);
        CHECK(same_samples(picture(document), picture_before));
        CHECK(document.layer_ids() == std::vector<LayerId>{covered, off, top});
        CHECK(document.history().back().description ==
              "Flatten the adjustment layer 'Offset' into 'Covered', merging 'Image', 'Stars'");
        CHECK(document.layer(covered).opacity() == 1.0);
        check_undo_redo(document, before, picture_before, snapshot(document), picture_before);
    }
    SECTION("an adjustment layer below the pixel layer it flattens into") {
        Document document(varied_image(width, height, 1, 15));
        const LayerId base = document.active_layer();
        document.set_layer_visible(base, false);
        const LayerId glow =
            document.add_adjustment_layer(offset, offset.with_offset(0.5), "Glow", 1);
        const LayerId middle =
            document.add_pixel_layer(varied_image(width, height, 1, 16), "Middle", 2);
        document.set_layer_opacity(middle, 0.5);
        const LayerId curves =
            document.add_adjustment_layer(offset, offset.with_offset(0.1), "Offset", 3);
        const Image picture_before = picture(document);
        CHECK(document.flatten_adjustment_layer(curves) == middle);
        CHECK(same_samples(picture(document), picture_before));
        CHECK(document.layer_ids() == std::vector<LayerId>{base, middle});
        CHECK_FALSE(document.contains(glow));
    }
}

TEST_CASE("flattening refuses what has no effect or no pixels to go into", "[document][merge]") {
    const OffsetProcess offset;
    Document document(varied_image(width, height, 3, 17));
    const LayerId base = document.active_layer();
    const LayerId curves = document.add_adjustment_layer(offset, offset.with_offset(0.1), "C", 1);
    const auto refused = [&](LayerId layer, const char* words) {
        const DocumentSnapshot before = snapshot(document);
        const auto steps = document.history().size();
        const std::optional<std::string> problem = document.flatten_problem(layer);
        REQUIRE(problem);
        CHECK_THAT(*problem, ContainsSubstring(words));
        CHECK_THROWS_MATCHES(document.flatten_adjustment_layer(layer), DocumentError,
                             MessageMatches(ContainsSubstring(words)));
        CHECK_THROWS_AS(static_cast<void>(document.flatten_target(layer)), DocumentError);
        CHECK(same_state(snapshot(document), before));
        CHECK(document.history().size() == steps);
    };
    refused(base, "pixel layer");
    document.set_layer_visible(curves, false);
    refused(curves, "hidden");
    document.set_layer_visible(curves, true);
    document.set_layer_opacity(curves, 0.0);
    refused(curves, "opacity of 0");
    document.set_layer_opacity(curves, 1.0);
    document.set_layer_visible(base, false);
    refused(curves, "No visible pixel layer");
    CHECK_THROWS_AS(static_cast<void>(document.flatten_problem(LayerId{999})), DocumentError);

    // A failing process leaves everything as it was.
    document.set_layer_visible(base, true);
    ParameterSet failing = offset.with_offset(0.1);
    failing.set("fail", true);
    document.set_adjustment_parameters(curves, failing);
    const DocumentSnapshot before = snapshot(document);
    const auto steps = document.history().size();
    CHECK_THROWS_AS(document.flatten_adjustment_layer(curves), starbench::ProcessError);
    CHECK(same_state(snapshot(document), before));
    CHECK(document.history().size() == steps);
}

TEST_CASE("merging down over a layer that covers what lies below it is exact",
          "[document][merge]") {
    const OffsetProcess offset;
    for (const BlendMode mode : starbench::all_blend_modes()) {
        for (const bool weighted : {false, true}) {
            CAPTURE(starbench::blend_mode_identifier(mode), weighted);
            Document document(varied_image(width, height, 3, 18));
            const LayerId base = document.active_layer();
            const LayerId upper =
                document.add_pixel_layer(varied_image(width, height, 3, 19), "Stars", 1);
            document.set_layer_blend_mode(upper, mode);
            if (weighted) {
                document.set_layer_opacity(upper, 0.45);
                document.set_layer_mask(upper, weight_image(width, height, 20));
            }
            const LayerId above =
                document.add_adjustment_layer(offset, offset.with_offset(0.2), "Above", 2);
            document.set_layer_opacity(above, 0.5);
            CHECK_FALSE(document.merge_down_problem(upper));
            const Image picture_before = picture(document);
            const DocumentSnapshot before = snapshot(document);
            CHECK(document.merge_down(upper) == base);
            CHECK(same_samples(picture(document), picture_before));
            CHECK(document.layer_ids() == std::vector<LayerId>{base, above});
            CHECK(document.active_layer() == base);
            CHECK(document.history().back().kind == StepKind::merge_down);
            CHECK(document.history().back().description ==
                  "Merge the layer 'Stars' down into 'Image'");
            check_undo_redo(document, before, picture_before, snapshot(document), picture_before);
        }
    }

    // An adjustment layer over such a layer is flattened into it.
    Document document(varied_image(width, height, 3, 21));
    const LayerId base = document.active_layer();
    const LayerId curves =
        document.add_adjustment_layer(listed("midtone_stretch"), stretch(0.3), "Curves", 1);
    document.set_layer_blend_mode(curves, BlendMode::soft_light);
    const Image picture_before = picture(document);
    CHECK(document.merge_down(curves) == base);
    CHECK(same_samples(picture(document), picture_before));
    CHECK(document.layer_count() == 1);
    CHECK(document.history().back().kind == StepKind::merge_down);
}

TEST_CASE("merging two normal layers keeps the picture within rounding", "[document][merge]") {
    for (const int masks : {0, 1, 2, 3}) {
        CAPTURE(masks);
        Document document(finite_image(width, height, 3, 22));
        const LayerId base = document.active_layer();
        document.set_layer_opacity(base, 0.9);
        const LayerId lower =
            document.add_pixel_layer(finite_image(width, height, 3, 23), "Lower", 1);
        document.set_layer_opacity(lower, 0.6);
        const LayerId upper =
            document.add_pixel_layer(finite_image(width, height, 3, 24), "Upper", 2);
        document.set_layer_opacity(upper, 0.7);
        if ((masks & 1) != 0) {
            document.set_layer_mask(lower, weight_image(width, height, 25));
        }
        if ((masks & 2) != 0) {
            document.set_layer_mask(upper, weight_image(width, height, 26));
        }
        Document unmerged = document;
        const Image picture_before = picture(document);
        const DocumentSnapshot before = snapshot(document);
        CHECK(document.merge_down(upper) == lower);
        CHECK(largest_difference(picture(document), picture_before) < 1e-6);
        CHECK(document.layer_ids() == std::vector<LayerId>{base, lower});
        const starbench::Layer& merged = document.layer(lower);
        if (masks == 0) {
            // The weights are constant: an opacity, 1 - 0.4 x 0.3.
            CHECK_FALSE(merged.mask());
            CHECK(merged.opacity() == 1.0 - (1.0 - 0.6) * (1.0 - 0.7));
        } else {
            REQUIRE(merged.mask());
            CHECK(merged.opacity() == 1.0);
            const auto& weights = merged.mask()->samples();
            CHECK(std::all_of(weights.begin(), weights.end(),
                              [](float w) { return w >= 0.0F && w <= 1.0F; }));
        }
        check_undo_redo(document, before, picture_before, snapshot(document), picture(document));
        // Over another composite below, the merged layer acts as the two did.
        unmerged.set_layer_opacity(base, 0.4);
        document.set_layer_opacity(base, 0.4);
        CHECK(largest_difference(picture(document), picture(unmerged)) < 1e-6);
    }
}

TEST_CASE("merging down refuses what would change the picture", "[document][merge]") {
    const OffsetProcess offset;
    Document document(varied_image(width, height, 3, 27));
    const LayerId base = document.active_layer();
    const LayerId lower = document.add_pixel_layer(varied_image(width, height, 3, 28), "Lower", 1);
    const LayerId upper = document.add_pixel_layer(varied_image(width, height, 3, 29), "Upper", 2);
    const LayerId curves = document.add_adjustment_layer(offset, offset.with_offset(0.1), "C", 3);
    const auto refused = [&](LayerId layer, const char* words) {
        const DocumentSnapshot before = snapshot(document);
        const auto steps = document.history().size();
        const std::optional<std::string> problem = document.merge_down_problem(layer);
        REQUIRE(problem);
        CHECK_THAT(*problem, ContainsSubstring(words));
        CHECK_THROWS_MATCHES(document.merge_down(layer), DocumentError,
                             MessageMatches(ContainsSubstring(words)));
        CHECK(same_state(snapshot(document), before));
        CHECK(document.history().size() == steps);
    };
    refused(base, "bottom layer");
    // Into an adjustment layer.
    document.move_layer(curves, 2);
    refused(upper, "adjustment layer and has no pixels");
    document.move_layer(curves, 3);
    document.set_layer_visible(upper, false);
    refused(upper, "hidden");
    document.set_layer_visible(upper, true);
    document.set_layer_visible(lower, false);
    refused(upper, "would be hidden too");
    document.set_layer_visible(lower, true);
    // Over a layer that lets the one below show through: blend modes and adjustment layers.
    document.set_layer_opacity(upper, 0.5);
    document.set_layer_opacity(lower, 0.5);
    document.set_layer_blend_mode(upper, BlendMode::screen);
    refused(upper, "Screen");
    document.set_layer_blend_mode(upper, BlendMode::normal);
    document.set_layer_blend_mode(lower, BlendMode::multiply);
    refused(upper, "Multiply");
    document.set_layer_blend_mode(lower, BlendMode::normal);
    document.set_layer_opacity(upper, 0.6);
    document.move_layer(curves, 2);
    refused(curves, "Flatten 'C' into the pixels instead");
    CHECK_FALSE(document.flatten_problem(curves));
}

TEST_CASE("flattening the image keeps the picture and drops what takes no part",
          "[document][merge]") {
    const OffsetProcess offset;
    Document document(varied_image(width, height, 3, 30));
    const LayerId base = document.active_layer();
    document.set_layer_visible(base, false);
    const LayerId second =
        document.add_pixel_layer(varied_image(width, height, 3, 31), "Second", 1);
    document.set_layer_opacity(second, 0.8);
    document.set_layer_mask(second, weight_image(width, height, 32));
    const LayerId curves = document.add_adjustment_layer(offset, offset.with_offset(0.1), "C", 2);
    document.set_layer_blend_mode(curves, BlendMode::overlay);
    document.set_selection(weight_image(width, height, 33));
    const Image picture_before = picture(document);
    const DocumentSnapshot before = snapshot(document);
    const auto selection = document.selection()->image();

    // The lowest visible pixel layer keeps its identifier and name.
    CHECK(document.flatten_image() == second);
    CHECK(same_samples(picture(document), picture_before));
    CHECK(document.layer_ids() == std::vector<LayerId>{second});
    CHECK(document.layer(second).name() == "Second");
    CHECK_FALSE(document.layer(second).mask());
    CHECK(document.layer(second).opacity() == 1.0);
    CHECK(document.selection()->image() == selection);
    CHECK(document.history().back().kind == StepKind::flatten_image);
    CHECK(document.history().back().description == "Flatten the image");
    check_undo_redo(document, before, picture_before, snapshot(document), picture_before);

    // A single layer that covers everything: no step.
    const auto steps = document.history().size();
    CHECK(document.flatten_image() == second);
    CHECK(document.history().size() == steps);

    // A composite that is a layer's own samples is shared, not copied.
    Document covered(varied_image(width, height, 1, 34));
    const LayerId bottom = covered.active_layer();
    const LayerId top = covered.add_pixel_layer(varied_image(width, height, 1, 35), "Top", 1);
    const std::shared_ptr<const Image> top_pixels = covered.layer(top).pixels();
    CHECK(covered.flatten_image() == bottom);
    CHECK(covered.layer(bottom).pixels() == top_pixels);
    CHECK(covered.layer(bottom).name() == "Image");
}

TEST_CASE("merging leaves the render cache consistent", "[document][merge]") {
    const OffsetProcess offset;
    Document document(varied_image(width, height, 3, 36));
    const LayerId base = document.active_layer();
    const LayerId curves =
        document.add_adjustment_layer(offset, offset.with_offset(0.1), "Curves", 1);
    const LayerId stars = document.add_pixel_layer(varied_image(width, height, 3, 37), "Stars", 2);
    document.set_layer_opacity(stars, 0.5);
    static_cast<void>(picture(document));
    CHECK(document.last_render_statistics().computed_layers == 2);
    const std::size_t cached = document.render_cache_memory();

    // The flattening reuses the cached composite and leaves the cache as it is.
    const std::size_t runs = offset.runs();
    document.flatten_adjustment_layer(curves);
    CHECK(offset.runs() == runs);
    CHECK(document.render_cache_memory() == cached);
    // The next render drops what no longer matches and computes only the layer above.
    static_cast<void>(picture(document));
    CHECK(document.last_render_statistics().computed_layers == 1);
    CHECK(document.last_render_statistics().reused_layers == 0);
    static_cast<void>(picture(document));
    CHECK(document.last_render_statistics().computed_layers == 0);

    document.merge_down(stars);
    static_cast<void>(picture(document));
    CHECK(document.last_render_statistics().computed_layers == 0);
    CHECK(document.render_cache_memory() == 0);
    CHECK(document.layer_ids() == std::vector<LayerId>{base});
}

TEST_CASE("merging works with every tier of the history storage", "[document][merge][storage]") {
    const OffsetProcess offset;
    const auto directory = starbench::test::fresh_directory("document-merge-storage");
    for (const bool disk : {false, true}) {
        CAPTURE(disk);
        const HistoryStorage storage(
            HistorySettings{.memory_budget = 0,
                            .directory = disk ? directory : std::filesystem::path(),
                            .disk_budget = starbench::default_history_disk_budget,
                            .recompute_limit = 1e9});
        Document document(varied_image(width, height, 3, 38), storage);
        const LayerId base = document.active_layer();
        std::vector<DocumentSnapshot> states{snapshot(document)};
        std::vector<Image> pictures{picture(document)};
        const auto recorded = [&] {
            states.push_back(snapshot(document));
            pictures.push_back(picture(document));
        };
        document.apply(listed("midtone_stretch"), stretch(0.3));
        recorded();
        const LayerId lower =
            document.add_pixel_layer(varied_image(width, height, 3, 39), "Lower", 1);
        recorded();
        document.set_layer_opacity(lower, 0.5);
        recorded();
        const LayerId upper =
            document.add_pixel_layer(varied_image(width, height, 3, 40), "Upper", 2);
        recorded();
        document.merge_down(upper);
        recorded();
        const LayerId curves =
            document.add_adjustment_layer(listed("midtone_stretch"), stretch(0.4), "Curves", 2);
        recorded();
        document.flatten_adjustment_layer(curves);
        recorded();
        document.add_adjustment_layer(offset, offset.with_offset(0.1), "Offset", 1);
        recorded();
        document.flatten_image();
        recorded();
        CHECK(document.layer_ids() == std::vector<LayerId>{base});

        // Back to the start and forward again, every state exactly as it was.
        while (document.history_position() > 0) {
            storage.wait_until_idle();
            if (!disk && !document.can_undo()) {
                // Without a directory, an image that cannot be recomputed is dropped for good
                // when it leaves memory.
                break;
            }
            REQUIRE(document.can_undo());
            document.undo();
            CAPTURE(document.history_position());
            CHECK(same_state(snapshot(document), states[document.history_position()]));
            CHECK(same_samples(picture(document), pictures[document.history_position()]));
        }
        while (document.history_position() + 1 < states.size()) {
            storage.wait_until_idle();
            if (!disk && !document.can_redo()) {
                break;
            }
            REQUIRE(document.can_redo());
            document.redo();
            CAPTURE(document.history_position());
            CHECK(same_state(snapshot(document), states[document.history_position()]));
        }
        if (disk) {
            CHECK(document.history_position() + 1 == states.size());
        }
        CHECK(document.history_position() > 0);
    }
}

TEST_CASE("changes of the parameters of an adjustment layer continue one step",
          "[document][merge][parameters]") {
    const OffsetProcess offset;
    Document document(varied_image(width, height, 3, 41));
    const LayerId curves =
        document.add_adjustment_layer(offset, offset.with_offset(0.1), "Curves", 1);
    const LayerId other =
        document.add_adjustment_layer(offset, offset.with_offset(0.2), "Other", 2);
    document.set_layer_mask(curves, weight_image(width, height, 42));
    const DocumentSnapshot start = snapshot(document);
    const auto steps = document.history().size();

    // The first change of a run is a step of its own, the next ones continue it.
    document.set_adjustment_parameters(curves, offset.with_offset(0.3),
                                       ParameterEdit::continue_step);
    REQUIRE(document.history().size() == steps + 1);
    CHECK(document.history().back().kind == StepKind::set_adjustment_parameters);
    CHECK(document.history().back().description == "Change the parameters of the layer 'Curves'");
    for (const double value : {0.35, 0.4, 0.45}) {
        document.set_adjustment_parameters(curves, offset.with_offset(value),
                                           ParameterEdit::continue_step);
    }
    CHECK(document.history().size() == steps + 1);
    CHECK(document.history_position() == steps + 1);
    CHECK(*document.layer(curves).parameters() == offset.with_offset(0.45));
    REQUIRE(start.layers[1].mask);
    CHECK(identical(*document.layer(curves).mask(), *start.layers[1].mask));
    const Image picture_after = picture(document);
    CHECK(same_samples(picture_after, starbench::test::reference_composite(document)));
    const DocumentSnapshot after = snapshot(document);

    // Undo goes back to the settings before the run, redo to its end.
    document.undo();
    CHECK(same_state(snapshot(document), start));
    document.redo();
    CHECK(same_state(snapshot(document), after));
    CHECK(same_samples(picture(document), picture_after));

    // A change after an undo starts a new run.
    document.undo();
    document.set_adjustment_parameters(curves, offset.with_offset(0.5),
                                       ParameterEdit::continue_step);
    CHECK(document.history().size() == steps + 1);
    document.set_adjustment_parameters(curves, offset.with_offset(0.55),
                                       ParameterEdit::continue_step);
    CHECK(document.history().size() == steps + 1);
    document.undo();
    CHECK(same_state(snapshot(document), start));
    document.redo();

    // Another step ends the run, and so does a change of another layer.
    document.set_layer_opacity(other, 0.5);
    document.set_adjustment_parameters(curves, offset.with_offset(0.6),
                                       ParameterEdit::continue_step);
    CHECK(document.history().size() == steps + 3);
    document.set_adjustment_parameters(other, offset.with_offset(0.7),
                                       ParameterEdit::continue_step);
    CHECK(document.history().size() == steps + 4);
    document.set_adjustment_parameters(curves, offset.with_offset(0.8),
                                       ParameterEdit::continue_step);
    CHECK(document.history().size() == steps + 5);
    // A new step always is one.
    document.set_adjustment_parameters(curves, offset.with_offset(0.9));
    CHECK(document.history().size() == steps + 6);

    // A run that comes back to where it started leaves no step, and the layer it had.
    document.set_layer_opacity(other, 0.6);
    const DocumentSnapshot before_run = snapshot(document);
    const std::size_t position = document.history_position();
    document.set_active_layer(other);
    document.set_adjustment_parameters(curves, offset.with_offset(1.0),
                                       ParameterEdit::continue_step);
    CHECK(document.history_position() == position + 1);
    document.set_adjustment_parameters(curves, offset.with_offset(0.9),
                                       ParameterEdit::continue_step);
    CHECK(document.history_position() == position);
    CHECK(document.history().size() == position);
    DocumentSnapshot expected = before_run;
    expected.active = other;
    CHECK(same_state(snapshot(document), expected));
    CHECK(same_samples(picture(document), starbench::test::reference_composite(document)));
    document.undo();
    document.redo();
    CHECK(same_state(snapshot(document), expected));

    // Parameters that fail the check change nothing.
    ParameterSet wrong = listed("midtone_stretch").default_parameters();
    CHECK_THROWS_AS(document.set_adjustment_parameters(curves, wrong, ParameterEdit::continue_step),
                    ParameterError);
    CHECK(same_state(snapshot(document), expected));
}
