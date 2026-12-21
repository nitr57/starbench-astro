// SPDX-License-Identifier: GPL-3.0-or-later

// Clipping layers to the layer below them: the arithmetic of a unit against a hand formula, an
// adjustment base, several clipped layers, hidden bases and clipped layers, units in groups, the
// rules that keep every clipped layer on a base through the steps that change the stack, merging
// and flattening of clipped layers and bases, undo and redo, the render cache, and the tools.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/brush.h>
#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::BlendMode;
using starbench::Brush;
using starbench::BrushStroke;
using starbench::CloneSource;
using starbench::Document;
using starbench::DocumentError;
using starbench::Image;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::LayerTransform;
using starbench::NewPixelLayer;
using starbench::PixelOffset;
using starbench::Process;
using starbench::ShapePoint;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::DocumentSnapshot;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_blend;
using starbench::test::reference_composite;
using starbench::test::reference_mix;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 9;
constexpr std::size_t height = 7;

/// Whether the samples of two images are bit-identical (metadata is not compared).
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

Image picture(Document& document) { return *document.render(); }

/// The settings of a new pixel layer that is clipped to the layer below it.
NewPixelLayer clipped_layer() {
    return NewPixelLayer{
        .blend_mode = BlendMode::normal, .opacity = 1.0, .source = {}, .clipped = true};
}

/// Undo takes the document back to before, redo to what it is now, both exactly, with the
/// pictures.
void check_undo_redo(Document& document, const DocumentSnapshot& before,
                     const Image& picture_before) {
    const DocumentSnapshot after = snapshot(document);
    const Image picture_after = picture(document);
    document.undo();
    CHECK(same_state(snapshot(document), before));
    CHECK(same_samples(picture(document), picture_before));
    document.redo();
    CHECK(same_state(snapshot(document), after));
    CHECK(same_samples(picture(document), picture_after));
}

/// The render of the document equals the independent reference, bit for bit.
void check_reference(Document& document) {
    CHECK(same_samples(picture(document), reference_composite(document)));
}

/// The weight of a layer at a sample: opacity x mask value.
double weight_at(double opacity, const Image* mask, std::size_t sample) {
    if (mask == nullptr) {
        return opacity;
    }
    return opacity * static_cast<double>(mask->samples()[sample % mask->plane_size()]);
}

/// A document of three channels:
///   Glow (adjustment, offset 0.25, mask, clipped)
///   Tint (pixel, multiply, opacity 0.7, clipped)
///   Stars (pixel, screen, opacity 0.6, mask)  <- the base
///   Image (pixel)
struct Unit {
    OffsetProcess offset;
    std::optional<Document> document;
    LayerId image{};
    LayerId stars{};
    LayerId tint{};
    LayerId glow{};

    Unit() {
        document.emplace(varied_image(width, height, 3, 3));
        Document& d = *document;
        image = d.active_layer();
        stars = d.add_pixel_layer(varied_image(width, height, 3, 4), "Stars", 1);
        d.set_layer_blend_mode(stars, BlendMode::screen);
        d.set_layer_opacity(stars, 0.6);
        d.set_layer_mask(stars, weight_image(width, height, 5));
        tint = d.add_pixel_layer(
            varied_image(width, height, 3, 6), "Tint", 2,
            NewPixelLayer{
                .blend_mode = BlendMode::multiply, .opacity = 0.7, .source = {}, .clipped = true});
        glow = d.add_adjustment_layer(offset, offset.with_offset(0.25), "Glow", 3, true);
        d.set_layer_mask(glow, weight_image(width, height, 7));
    }
};

} // namespace

TEST_CASE("a unit mixes its base's content, changed by the clipped layers, as the base would",
          "[document][clip]") {
    Unit unit;
    Document& document = *unit.document;
    REQUIRE(document.clip_base(unit.tint) == unit.stars);
    REQUIRE(document.clip_base(unit.glow) == unit.stars);
    REQUIRE_FALSE(document.clip_base(unit.stars));
    REQUIRE(document.clipped_layers(unit.stars) == std::vector<LayerId>{unit.tint, unit.glow});
    REQUIRE(document.clipped_layers(unit.image).empty());

    // The hand formula, sample by sample.
    const Image& below = *document.layer(unit.image).pixels();
    const Image& stars = *document.layer(unit.stars).pixels();
    const Image& tint = *document.layer(unit.tint).pixels();
    const Image* stars_mask = document.layer(unit.stars).mask().get();
    const Image* glow_mask = document.layer(unit.glow).mask().get();
    Image expected(width, height, 3);
    for (std::size_t i = 0; i < expected.sample_count(); ++i) {
        float c = stars.samples()[i];
        c = reference_mix(c, reference_blend(BlendMode::multiply, c, tint.samples()[i]), 0.7);
        c = reference_mix(c, c + 0.25F, weight_at(1.0, glow_mask, i));
        const float b = below.samples()[i];
        expected.samples()[i] = reference_mix(b, reference_blend(BlendMode::screen, b, c),
                                              weight_at(0.6, stars_mask, i));
    }
    CHECK(same_samples(picture(document), expected));
    check_reference(document);
    // Rendered again from the cache, and on a copy with a cache of its own.
    CHECK(same_samples(picture(document), expected));
    Document copy = document.copy_of_current_state();
    copy.drop_render_cache();
    CHECK(same_samples(picture(copy), expected));
}

TEST_CASE("an adjustment base gives its process's result as the content of its unit",
          "[document][clip]") {
    OffsetProcess offset;
    Document document(varied_image(width, height, 1, 8));
    const LayerId image = document.active_layer();
    const LayerId lift = document.add_adjustment_layer(offset, offset.with_offset(0.5), "Lift", 1);
    document.set_layer_opacity(lift, 0.5);
    const LayerId patch = document.add_pixel_layer(
        varied_image(width, height, 1, 9), "Patch", 2,
        NewPixelLayer{
            .blend_mode = BlendMode::normal, .opacity = 0.25, .source = {}, .clipped = true});
    REQUIRE(document.clip_base(patch) == lift);

    const Image& below = *document.layer(image).pixels();
    const Image& samples = *document.layer(patch).pixels();
    Image expected(width, height, 1);
    for (std::size_t i = 0; i < expected.sample_count(); ++i) {
        float c = below.samples()[i] + 0.5F;
        c = reference_mix(c, samples.samples()[i], 0.25);
        expected.samples()[i] = reference_mix(below.samples()[i], c, 0.5);
    }
    CHECK(same_samples(picture(document), expected));
    check_reference(document);

    // With the clipped layer hidden the content of the base is not taken for what the base
    // alone gives: the composite is the adjustment layer's, mixed at 0.5.
    document.set_layer_visible(patch, false);
    Document alone(varied_image(width, height, 1, 8));
    const LayerId alone_lift =
        alone.add_adjustment_layer(offset, offset.with_offset(0.5), "Lift", 1);
    alone.set_layer_opacity(alone_lift, 0.5);
    CHECK(same_samples(picture(document), picture(alone)));
    document.set_layer_visible(patch, true);
    CHECK(same_samples(picture(document), expected));
}

TEST_CASE("clipped layers that are left out give exactly what the base alone gives",
          "[document][clip]") {
    Unit unit;
    Document& document = *unit.document;
    // The base alone, as a document without the clipped layers.
    Document alone = document;
    alone.remove_layer(unit.glow);
    alone.remove_layer(unit.tint);
    const Image base_alone = picture(alone);

    document.set_layer_visible(unit.tint, false);
    document.set_layer_visible(unit.glow, false);
    CHECK(same_samples(picture(document), base_alone));
    document.set_layer_visible(unit.glow, true);
    document.set_layer_opacity(unit.glow, 0.0);
    CHECK(same_samples(picture(document), base_alone));

    // One left out: as if it were not there.
    document.set_layer_visible(unit.tint, true);
    Document without_glow = alone;
    without_glow.add_pixel_layer(
        *document.layer(unit.tint).pixels(), "Tint", 2,
        NewPixelLayer{
            .blend_mode = BlendMode::multiply, .opacity = 0.7, .source = {}, .clipped = true});
    CHECK(same_samples(picture(document), picture(without_glow)));
    check_reference(document);
}

TEST_CASE("a hidden base gives exactly what lies below it and computes none of its unit",
          "[document][clip]") {
    Unit unit;
    Document& document = *unit.document;
    const std::shared_ptr<const Image> below = document.layer(unit.image).pixels();
    for (const bool hide : {true, false}) {
        CAPTURE(hide);
        document.drop_render_cache();
        if (hide) {
            document.set_layer_visible(unit.stars, false);
        } else {
            document.set_layer_visible(unit.stars, true);
            document.set_layer_opacity(unit.stars, 0.0);
        }
        const std::size_t runs = unit.offset.runs();
        const std::shared_ptr<const Image> result = document.render();
        CHECK(unit.offset.runs() == runs);
        // The bottom layer's own samples, without a copy.
        CHECK(result.get() == below.get());
        CHECK(document.last_render_statistics().computed_layers == 0);
    }
    // Shown again, the unit is computed once: one run of the clipped adjustment layer.
    document.set_layer_opacity(unit.stars, 0.6);
    const std::size_t runs = unit.offset.runs();
    static_cast<void>(document.render());
    CHECK(unit.offset.runs() == runs + 1);
    check_reference(document);
    // Base mixed by the top clipped layer, and the two clipped layers.
    document.drop_render_cache();
    static_cast<void>(document.render());
    CHECK(document.last_render_statistics().computed_layers == 3);

    // An adjustment base that is hidden: its process does not run either.
    OffsetProcess base_process("test_base");
    Document adjusted(varied_image(width, height, 1, 10));
    const LayerId lift =
        adjusted.add_adjustment_layer(base_process, base_process.with_offset(0.5), "Lift", 1);
    adjusted.add_adjustment_layer(unit.offset, unit.offset.with_offset(0.25), "Clip", 2, true);
    adjusted.set_layer_visible(lift, false);
    const std::size_t base_runs = base_process.runs();
    const std::size_t clip_runs = unit.offset.runs();
    CHECK(adjusted.render().get() == adjusted.layer_at(0).pixels().get());
    CHECK(base_process.runs() == base_runs);
    CHECK(unit.offset.runs() == clip_runs);
}

TEST_CASE("units inside groups, a covering base, and documents with several units",
          "[document][clip]") {
    OffsetProcess offset;
    Document document(varied_image(width, height, 3, 11));
    // A covering base at the top level with a clipped layer: the unit starts the composite.
    const LayerId base = document.add_pixel_layer(varied_image(width, height, 3, 12), "Base", 1);
    document.add_adjustment_layer(offset, offset.with_offset(-0.25), "Darken", 2, true);
    check_reference(document);
    // A group above holding a unit at its bottom and another layer.
    const LayerId group = document.add_group("Group", 3);
    const LayerId inner = document.add_pixel_layer(varied_image(width, height, 3, 13), "Inner", 4);
    document.move_layer(inner, group, 0);
    document.set_layer_opacity(inner, 0.5);
    const LayerId inner_clip = document.add_pixel_layer(
        varied_image(width, height, 3, 14), "Inner clip", document.position_of(inner) + 1,
        NewPixelLayer{
            .blend_mode = BlendMode::difference, .opacity = 0.75, .source = {}, .clipped = true});
    REQUIRE(document.layer(inner_clip).parent() == group);
    REQUIRE(document.clip_base(inner_clip) == inner);
    document.add_adjustment_layer(offset, offset.with_offset(0.125), "Lift",
                                  document.position_of(inner_clip) + 1);
    document.set_layer_opacity(group, 0.75);
    document.set_layer_mask(group, weight_image(width, height, 15));
    check_reference(document);
    // Hiding the group hides its units.
    document.set_layer_visible(group, false);
    check_reference(document);
    document.set_layer_visible(group, true);
    document.set_layer_visible(base, false);
    check_reference(document);
}

TEST_CASE("clipping is refused for groups, bottom layers and layers above a group",
          "[document][clip]") {
    OffsetProcess offset;
    Document document(varied_image(width, height, 1, 16));
    const LayerId image = document.active_layer();
    CHECK_THROWS_MATCHES(document.set_layer_clipped(image, true), DocumentError,
                         MessageMatches(ContainsSubstring("is the bottom layer")));
    CHECK(document.clip_problem(image).has_value());
    const LayerId group = document.add_group("Group", 1);
    CHECK_THROWS_MATCHES(document.set_layer_clipped(group, true), DocumentError,
                         MessageMatches(ContainsSubstring("The group 'Group' cannot be clipped")));
    const LayerId inside = document.add_pixel_layer(varied_image(width, height, 1, 17), "In", 2);
    document.move_layer(inside, group, 0);
    CHECK_THROWS_MATCHES(document.set_layer_clipped(inside, true), DocumentError,
                         MessageMatches(ContainsSubstring("bottom layer of the group 'Group'")));
    const LayerId above = document.add_pixel_layer(varied_image(width, height, 1, 18), "Above",
                                                   document.layer_count());
    CHECK_THROWS_MATCHES(document.set_layer_clipped(above, true), DocumentError,
                         MessageMatches(ContainsSubstring("is a group")));
    // New layers that cannot be clipped where they go.
    CHECK_THROWS_AS(
        document.add_pixel_layer(varied_image(width, height, 1, 19), "New", 0, clipped_layer()),
        DocumentError);
    CHECK_THROWS_AS(document.add_adjustment_layer(offset, offset.with_offset(0.1), "Adjust",
                                                  document.position_of(group) + 1, true),
                    DocumentError);
    // Releasing a layer that is not clipped, or clipping a clipped one, changes nothing.
    const std::size_t steps = document.history().size();
    document.set_layer_clipped(above, false);
    CHECK(document.history().size() == steps);
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 1, 28), "Top",
                                                 document.layer_count(), clipped_layer());
    CHECK(document.clip_base(top) == above);
    CHECK_FALSE(document.clip_problem(top).has_value());
    const std::size_t clipped_steps = document.history().size();
    document.set_layer_clipped(top, true);
    CHECK(document.history().size() == clipped_steps);
}

TEST_CASE("clipping and releasing are steps that undo and redo take back exactly",
          "[document][clip]") {
    Unit unit;
    Document& document = *unit.document;
    const LayerId over = document.add_pixel_layer(varied_image(width, height, 3, 20), "Over",
                                                  document.layer_count());
    REQUIRE_FALSE(document.layer(over).clipped());
    REQUIRE_FALSE(document.clip_problem(over).has_value());

    DocumentSnapshot before = snapshot(document);
    Image picture_before = picture(document);
    document.set_layer_clipped(over, true);
    CHECK(document.history().back().kind == StepKind::clip_layer);
    CHECK(document.history().back().description == "Clip the layer 'Over' to 'Stars'");
    CHECK(document.clip_base(over) == unit.stars);
    check_reference(document);
    check_undo_redo(document, before, picture_before);

    before = snapshot(document);
    picture_before = picture(document);
    document.set_layer_clipped(unit.tint, false);
    CHECK(document.history().back().kind == StepKind::release_layer);
    CHECK(document.history().back().description == "Release the layer 'Tint' from 'Stars'");
    // The clipped layers above it now clip to it.
    CHECK(document.clip_base(unit.glow) == unit.tint);
    CHECK(document.clip_base(over) == unit.tint);
    check_reference(document);
    check_undo_redo(document, before, picture_before);
}

TEST_CASE("the steps that change the stack keep every clipped layer on a base",
          "[document][clip]") {
    OffsetProcess offset;

    SECTION("removing a base: its clipped layers clip to the next layer below, or are released") {
        Unit unit;
        Document& document = *unit.document;
        DocumentSnapshot before = snapshot(document);
        Image picture_before = picture(document);
        document.remove_layer(unit.stars);
        CHECK(document.clip_base(unit.tint) == unit.image);
        CHECK(document.clip_base(unit.glow) == unit.image);
        check_reference(document);
        check_undo_redo(document, before, picture_before);

        // The base at the bottom of a group: its clipped layers are released.
        const LayerId group = document.group_layer(unit.image, "Group");
        REQUIRE(document.layer(unit.tint).parent() == group);
        const LayerId outside =
            document.add_pixel_layer(varied_image(width, height, 3, 29), "Outside", 0);
        document.remove_layer(unit.image);
        CHECK(document.children(group) == std::vector<LayerId>{unit.tint, unit.glow});
        CHECK_FALSE(document.layer(unit.tint).clipped());
        CHECK_FALSE(document.layer(unit.glow).clipped());
        CHECK(document.layer(outside).kind() == LayerKind::pixel);
        check_reference(document);
    }

    SECTION("moving a base away, and moving clipped layers") {
        Unit unit;
        Document& document = *unit.document;
        const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 21), "Top",
                                                     document.layer_count());
        DocumentSnapshot before = snapshot(document);
        Image picture_before = picture(document);
        document.move_layer(unit.stars, document.layer_count() - 1);
        CHECK(document.clip_base(unit.tint) == unit.image);
        CHECK_FALSE(document.layer(unit.stars).clipped());
        check_reference(document);
        check_undo_redo(document, before, picture_before);
        document.undo();

        // A clipped layer moved to the top clips to the layer below its new place.
        document.move_layer(unit.tint, document.layer_count() - 1);
        CHECK(document.clip_base(unit.tint) == top);
        CHECK(document.clip_base(unit.glow) == unit.stars);
        check_reference(document);
        // Moved to the bottom: released.
        document.move_layer(unit.glow, 0);
        CHECK_FALSE(document.layer(unit.glow).clipped());
        check_reference(document);
        // Reordered within the unit: still clipped to the base.
        document.undo();
        document.undo();
        document.move_layer(unit.glow, document.position_of(unit.tint));
        CHECK(document.clip_base(unit.glow) == unit.stars);
        CHECK(document.clip_base(unit.tint) == unit.stars);
        check_reference(document);
    }

    SECTION("a new layer between a base and its clipped layers is not clipped and becomes their "
            "base") {
        Unit unit;
        Document& document = *unit.document;
        const LayerId inserted = document.add_pixel_layer(
            varied_image(width, height, 3, 22), "Inserted", document.position_of(unit.stars) + 1);
        CHECK_FALSE(document.layer(inserted).clipped());
        CHECK(document.clip_base(unit.tint) == inserted);
        check_reference(document);
        // One above the top clipped layer is not clipped either, and nothing changes below.
        const LayerId on_top = document.add_pixel_layer(varied_image(width, height, 3, 23),
                                                        "On top", document.layer_count());
        CHECK_FALSE(document.layer(on_top).clipped());
        CHECK(document.clip_base(unit.glow) == inserted);
        // Asked for, a new layer is clipped.
        const LayerId asked = document.add_adjustment_layer(
            offset, offset.with_offset(0.1), "Asked", document.position_of(unit.glow) + 1, true);
        CHECK(document.clip_base(asked) == inserted);
        CHECK(document.history().back().description ==
              "Add the adjustment layer 'Asked' (Test Offset), clipped to 'Inserted'");
        check_reference(document);
    }

    SECTION("a group put between a base and its clipped layers releases them") {
        Unit unit;
        Document& document = *unit.document;
        DocumentSnapshot before = snapshot(document);
        Image picture_before = picture(document);
        document.add_group("Group", document.position_of(unit.stars) + 1);
        CHECK_FALSE(document.layer(unit.tint).clipped());
        CHECK_FALSE(document.layer(unit.glow).clipped());
        check_reference(document);
        check_undo_redo(document, before, picture_before);
    }

    SECTION("duplicating a clipped layer keeps it clipped; a base is copied with its unit") {
        Unit unit;
        Document& document = *unit.document;
        DocumentSnapshot before = snapshot(document);
        Image picture_before = picture(document);
        const LayerId copy = document.duplicate_layer(unit.tint);
        CHECK(document.clip_base(copy) == unit.stars);
        CHECK(document.position_of(copy) == document.position_of(unit.tint) + 1);
        check_reference(document);
        check_undo_redo(document, before, picture_before);
        document.undo();

        before = snapshot(document);
        picture_before = picture(document);
        const LayerId base_copy = document.duplicate_layer(unit.stars);
        CHECK(document.history().back().description ==
              "Duplicate the layer 'Stars' and the layers clipped to it");
        CHECK(document.active_layer() == base_copy);
        CHECK(document.layer(base_copy).name() == "Stars copy");
        CHECK(document.clipped_layers(unit.stars) == std::vector<LayerId>{unit.tint, unit.glow});
        const std::vector<LayerId> copies = document.clipped_layers(base_copy);
        REQUIRE(copies.size() == 2);
        CHECK(document.layer(copies[0]).name() == "Tint");
        CHECK(document.layer(copies[1]).name() == "Glow");
        CHECK(document.position_of(base_copy) == document.position_of(unit.glow) + 1);
        check_reference(document);
        check_undo_redo(document, before, picture_before);
    }

    SECTION("grouping a base takes its unit along; grouping a clipped layer releases it") {
        Unit unit;
        Document& document = *unit.document;
        DocumentSnapshot before = snapshot(document);
        Image picture_before = picture(document);
        const LayerId group = document.group_layer(unit.stars, "Group");
        CHECK(document.children(group) == std::vector<LayerId>{unit.stars, unit.tint, unit.glow});
        CHECK(document.clip_base(unit.glow) == unit.stars);
        CHECK(same_samples(picture(document), picture_before));
        check_undo_redo(document, before, picture_before);
        document.undo();

        document.group_layer(unit.tint, "Alone");
        CHECK_FALSE(document.layer(unit.tint).clipped());
        CHECK_FALSE(document.layer(unit.glow).clipped());
        check_reference(document);
        // Ungrouping keeps the flags as they are.
        document.ungroup(document.layer(unit.tint).parent());
        CHECK_FALSE(document.layer(unit.tint).clipped());
        check_reference(document);
    }
}

TEST_CASE("merging a clipped layer into its base or a covering clipped layer is exact",
          "[document][clip]") {
    SECTION("a clipped pixel layer into the base keeps the base's mode, opacity and mask") {
        Unit unit;
        Document& document = *unit.document;
        REQUIRE_FALSE(document.merge_down_problem(unit.tint));
        DocumentSnapshot before = snapshot(document);
        Image picture_before = picture(document);
        CHECK(document.merge_down(unit.tint) == unit.stars);
        const starbench::Layer& base = document.layer(unit.stars);
        CHECK(base.blend_mode() == BlendMode::screen);
        CHECK(base.opacity() == 0.6);
        CHECK(base.mask() != nullptr);
        CHECK(document.clip_base(unit.glow) == unit.stars);
        CHECK(same_samples(picture(document), picture_before));
        check_undo_redo(document, before, picture_before);
    }

    SECTION("a clipped adjustment layer into the base") {
        Unit unit;
        Document& document = *unit.document;
        document.remove_layer(unit.tint);
        Image picture_before = picture(document);
        REQUIRE_FALSE(document.flatten_problem(unit.glow));
        CHECK(document.flatten_target(unit.glow) == unit.stars);
        CHECK(document.merge_down(unit.glow) == unit.stars);
        CHECK(same_samples(picture(document), picture_before));
        CHECK(document.clipped_layers(unit.stars).empty());
        CHECK(document.layer(unit.stars).opacity() == 0.6);
    }

    SECTION("a clipped adjustment layer flattened into the base, past a hidden clipped layer") {
        Unit unit;
        Document& document = *unit.document;
        document.set_layer_visible(unit.tint, false);
        Image picture_before = picture(document);
        CHECK(document.flatten_target(unit.glow) == unit.stars);
        CHECK(document.flatten_adjustment_layer(unit.glow) == unit.stars);
        CHECK(same_samples(picture(document), picture_before));
        // The hidden clipped layer stays, clipped to the base.
        CHECK(document.clip_base(unit.tint) == unit.stars);
    }

    SECTION("a clipped layer into a clipped layer that covers the content stays clipped") {
        Unit unit;
        Document& document = *unit.document;
        document.set_layer_blend_mode(unit.tint, BlendMode::normal);
        document.set_layer_opacity(unit.tint, 1.0);
        Image picture_before = picture(document);
        CHECK(document.merge_down(unit.glow) == unit.tint);
        CHECK(document.layer(unit.tint).clipped());
        CHECK(same_samples(picture(document), picture_before));
    }

    SECTION("two normal clipped pixel layers merge within rounding and stay clipped") {
        Unit unit;
        Document& document = *unit.document;
        document.set_layer_blend_mode(unit.tint, BlendMode::normal);
        const LayerId upper = document.add_pixel_layer(
            varied_image(width, height, 3, 24), "Upper", document.position_of(unit.tint) + 1,
            NewPixelLayer{
                .blend_mode = BlendMode::normal, .opacity = 0.5, .source = {}, .clipped = true});
        document.remove_layer(unit.glow);
        const Image picture_before = picture(document);
        CHECK(document.merge_down(upper) == unit.tint);
        CHECK(document.layer(unit.tint).clipped());
        const Image after = picture(document);
        for (std::size_t i = 0; i < after.sample_count(); ++i) {
            const float a = picture_before.samples()[i];
            const float b = after.samples()[i];
            if (std::isfinite(a)) {
                CHECK(std::abs(static_cast<double>(a) - static_cast<double>(b)) <=
                      1e-5 * (1.0 + std::abs(static_cast<double>(a))));
            }
        }
    }
}

TEST_CASE("merges that would change the picture of a unit are refused", "[document][clip]") {
    OffsetProcess offset;
    Unit unit;
    Document& document = *unit.document;
    // A base with clipped layers cannot be merged down or flattened away.
    CHECK_THAT(document.merge_down_problem(unit.stars).value_or(""),
               ContainsSubstring("Layers are clipped to 'Stars'"));
    const LayerId over = document.add_pixel_layer(varied_image(width, height, 3, 25), "Over",
                                                  document.layer_count());
    CHECK_THAT(document.merge_down_problem(over).value_or(""),
               ContainsSubstring("is clipped to 'Stars'"));
    CHECK_THROWS_AS(document.merge_down(over), DocumentError);
    // The clipped adjustment layer over a clipped multiply layer: not exact.
    CHECK_THAT(document.merge_down_problem(unit.glow).value_or(""),
               ContainsSubstring("in its unit"));
    CHECK_THAT(document.flatten_problem(unit.glow).value_or(""),
               ContainsSubstring("is clipped to 'Stars'"));
    // Clipped to an adjustment base: no pixels.
    Document adjusted(varied_image(width, height, 1, 26));
    const LayerId lift = adjusted.add_adjustment_layer(offset, offset.with_offset(0.5), "Lift", 1);
    const LayerId patch =
        adjusted.add_pixel_layer(varied_image(width, height, 1, 27), "Patch", 2, clipped_layer());
    const LayerId curve =
        adjusted.add_adjustment_layer(offset, offset.with_offset(0.1), "Curve", 3, true);
    CHECK(adjusted.merge_down_problem(patch).has_value());
    CHECK_THAT(adjusted.flatten_problem(lift).value_or(""),
               ContainsSubstring("Layers are clipped to the adjustment layer 'Lift'"));
    // The patch covers the content, so the curve flattens into it exactly.
    const Image picture_before = picture(adjusted);
    CHECK(adjusted.flatten_adjustment_layer(curve) == patch);
    CHECK(same_samples(picture(adjusted), picture_before));
    // Flatten the image always works and leaves one unclipped layer.
    const Image unit_picture = picture(document);
    const LayerId flat = document.flatten_image();
    CHECK(document.layer_count() == 1);
    CHECK_FALSE(document.layer(flat).clipped());
    CHECK(same_samples(picture(document), unit_picture));
}

TEST_CASE("merging a group with units keeps the picture", "[document][clip]") {
    Unit unit;
    Document& document = *unit.document;
    const LayerId group = document.group_layer(unit.stars, "Group");
    document.set_layer_opacity(group, 0.5);
    const Image picture_before = picture(document);
    document.merge_group(group);
    CHECK(same_samples(picture(document), picture_before));
    CHECK_FALSE(document.layer(group).clipped());
}

TEST_CASE("the render cache never takes a unit for its layers unclipped", "[document][clip]") {
    Unit unit;
    Document& document = *unit.document;
    const Image clipped = picture(document);
    check_reference(document);
    document.set_layer_clipped(unit.tint, false);
    const Image released = picture(document);
    CHECK_FALSE(same_samples(released, clipped));
    check_reference(document);
    document.set_layer_clipped(unit.tint, true);
    CHECK(same_samples(picture(document), clipped));
    document.undo();
    CHECK(same_samples(picture(document), released));
    document.undo();
    CHECK(same_samples(picture(document), clipped));
    // A parameter change of the top clipped layer computes only it, and the base's mixing.
    static_cast<void>(document.render());
    document.set_adjustment_parameters(unit.glow, unit.offset.with_offset(0.5));
    static_cast<void>(document.render());
    CHECK(document.last_render_statistics().computed_layers == 2);
    CHECK(document.last_render_statistics().reused_layers == 1);
    check_reference(document);
}

TEST_CASE("the tools and whole-image steps work on units", "[document][clip]") {
    SECTION("the target rule of a clipped adjustment layer is the pixel layer below it") {
        Unit unit;
        Document& document = *unit.document;
        document.set_active_layer(unit.glow);
        CHECK(document.target() == Target{unit.tint, TargetPart::pixels});
        document.remove_layer(unit.tint);
        document.set_active_layer(unit.glow);
        CHECK(document.target() == Target{unit.stars, TargetPart::pixels});
    }

    SECTION("the clone source image of a clipped layer is its unit up to it") {
        Unit unit;
        Document& document = *unit.document;
        Document truncated = document;
        truncated.remove_layer(unit.glow);
        const Image source = picture(truncated);
        const BrushStroke stroke{
            .points = {ShapePoint{4.5, 3.5}},
            .brush = Brush{.diameter = 40.0, .hardness = 1.0, .opacity = 1.0, .flow = 1.0}};
        REQUIRE(document.clone_stroke(stroke, PixelOffset{.x = 0, .y = 0}, CloneSource::image,
                                      Target{unit.tint, TargetPart::pixels}));
        CHECK(same_samples(*document.layer(unit.tint).pixels(), source));
        check_reference(document);
    }

    SECTION("a whole-image step and a transform keep the units") {
        Unit unit;
        Document& document = *unit.document;
        const Process* crop = starbench::find_process("crop");
        REQUIRE(crop != nullptr);
        starbench::ParameterSet parameters = crop->default_parameters();
        parameters.set("left", std::int64_t{1});
        parameters.set("top", std::int64_t{2});
        parameters.set("width", std::int64_t{5});
        parameters.set("height", std::int64_t{4});
        const DocumentSnapshot before = snapshot(document);
        const Image picture_before = picture(document);
        document.apply(*crop, parameters);
        CHECK(document.clip_base(unit.glow) == unit.stars);
        check_reference(document);
        check_undo_redo(document, before, picture_before);
        REQUIRE(document.transform_layer(unit.tint, LayerTransform::translation(1.0, -1.0)));
        CHECK(document.clip_base(unit.tint) == unit.stars);
        check_reference(document);
    }
}
