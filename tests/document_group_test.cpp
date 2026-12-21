// SPDX-License-Identifier: GPL-3.0-or-later

// Groups of layers: the stack as blocks, the composite through a group (its layers act on what
// lies below it as if they were not grouped, then the group mixes their result with that by its
// opacity and mask), nesting, every operation on groups as one step that undo and redo take back
// exactly, the render cache across changes of the grouping, steps that change the image size,
// the history storage, and what the tools and merges do with groups.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/brush.h>
#include <starbench/document.h>
#include <starbench/gradient.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::BlendMode;
using starbench::Brush;
using starbench::BrushStroke;
using starbench::CloneSource;
using starbench::Document;
using starbench::DocumentError;
using starbench::Gradient;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::LayerTransform;
using starbench::ParameterSet;
using starbench::PixelOffset;
using starbench::Process;
using starbench::ShapePoint;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::DocumentSnapshot;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_composite;
using starbench::test::reference_mix;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 9;
constexpr std::size_t height = 7;

const Process& listed(const char* identifier) {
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

Image picture(Document& document) { return *document.render(); }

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

/// A stroke with a hard brush that covers the whole image.
BrushStroke covering_stroke() {
    return BrushStroke{.points = {ShapePoint{4.5, 3.5}},
                       .brush =
                           Brush{.diameter = 40.0, .hardness = 1.0, .opacity = 1.0, .flow = 1.0}};
}

/// A document with a base pixel layer, a pixel layer "Stars" above it with half opacity, and a
/// group "Glow" above both that holds two adjustment layers of the offset process:
///   Glow (group)
///     Lift (adjustment, offset 0.25)
///     Darken (adjustment, offset -0.125, with a mask)
///   Stars (pixel, opacity 0.5)
///   Image (pixel)
struct Sample {
    OffsetProcess offset;
    std::optional<Document> document;
    LayerId base{};
    LayerId stars{};
    LayerId glow{};
    LayerId darken{};
    LayerId lift{};

    explicit Sample(const HistoryStorage& storage = HistoryStorage::shared()) {
        document.emplace(varied_image(width, height, 3, 3), storage);
        Document& d = *document;
        base = d.active_layer();
        stars = d.add_pixel_layer(varied_image(width, height, 3, 4), "Stars", 1);
        d.set_layer_opacity(stars, 0.5);
        glow = d.add_group("Glow", 2);
        darken = d.add_adjustment_layer(offset, offset.with_offset(-0.125), "Darken", 3);
        d.move_layer(darken, glow, 0);
        d.set_layer_mask(darken, weight_image(width, height, 5));
        lift = d.add_adjustment_layer(offset, offset.with_offset(0.25), "Lift", 3);
    }
};

} // namespace

TEST_CASE("groups are blocks of the stack with their layers directly below them",
          "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    CHECK(document.layer_ids() ==
          std::vector<LayerId>{sample.base, sample.stars, sample.darken, sample.lift, sample.glow});
    CHECK(document.layer(sample.glow).kind() == LayerKind::group);
    CHECK(document.layer(sample.glow).parent() == LayerId{});
    CHECK(document.layer(sample.lift).parent() == sample.glow);
    CHECK(document.layer(sample.darken).parent() == sample.glow);
    CHECK(document.children() == std::vector<LayerId>{sample.base, sample.stars, sample.glow});
    CHECK(document.children(sample.glow) == std::vector<LayerId>{sample.darken, sample.lift});
    CHECK_THROWS_MATCHES(document.children(sample.stars), DocumentError,
                         MessageMatches(ContainsSubstring("is not a group")));
    CHECK(!document.layer(sample.glow).pixels());
    CHECK(document.layer(sample.glow).process() == nullptr);

    SECTION("a new layer joins the group of the entry below it") {
        const LayerId inside =
            document.add_pixel_layer(varied_image(width, height, 3, 9), "Inside", 4);
        CHECK(document.layer(inside).parent() == sample.glow);
        const LayerId beside =
            document.add_pixel_layer(varied_image(width, height, 3, 9), "Beside", 6);
        CHECK(document.layer(beside).parent() == LayerId{});
        CHECK(document.position_of(beside) == 6);
        const LayerId bottom =
            document.add_pixel_layer(varied_image(width, height, 3, 9), "Bottom", 0);
        CHECK(document.layer(bottom).parent() == LayerId{});
    }
    SECTION("a new group is empty, visible, opaque and active") {
        const DocumentSnapshot before = snapshot(document);
        const Image picture_before = picture(document);
        const LayerId empty = document.add_group("Empty", 1);
        CHECK(document.active_layer() == empty);
        CHECK(document.children(empty).empty());
        CHECK(document.layer(empty).visible());
        CHECK(document.layer(empty).opacity() == 1.0);
        CHECK(document.history().back().kind == StepKind::add_group);
        CHECK(document.history().back().description == "Add the group 'Empty'");
        CHECK(same_samples(picture(document), picture_before));
        check_undo_redo(document, before, picture_before);
        CHECK_THROWS_AS(document.add_group("Far", 99), DocumentError);
    }
    SECTION("a group has no blend mode of its own") {
        CHECK_THROWS_MATCHES(document.set_layer_blend_mode(sample.glow, BlendMode::screen),
                             DocumentError,
                             MessageMatches(ContainsSubstring("no blend mode of its own")));
        const std::size_t steps = document.history().size();
        document.set_layer_blend_mode(sample.glow, BlendMode::normal);
        CHECK(document.history().size() == steps);
    }
}

TEST_CASE("the composite passes through a group, which mixes by its opacity and mask",
          "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    // A clear group changes nothing: the layers without the group give the same, bit for bit.
    const Image with_group = picture(document);
    CHECK(same_samples(with_group, reference_composite(document)));
    Document ungrouped = document;
    ungrouped.ungroup(sample.glow);
    CHECK(same_samples(picture(ungrouped), with_group));
    // What lies below the group.
    Document without = document;
    without.remove_layer(sample.glow);
    const Image below = picture(without);

    const Image mask = weight_image(width, height, 11);
    for (const double opacity : {0.0, 0.3, 1.0}) {
        for (const bool masked : {false, true}) {
            CAPTURE(opacity, masked);
            Document mixed = document;
            mixed.set_layer_opacity(sample.glow, opacity);
            if (masked) {
                mixed.set_layer_mask(sample.glow, mask);
            }
            const Image result = picture(mixed);
            CHECK(same_samples(result, reference_composite(mixed)));
            // out = below + (with_group - below) a, sample by sample.
            bool exact = true;
            const std::size_t plane = width * height;
            for (std::size_t i = 0; i < result.sample_count(); ++i) {
                const double weight =
                    opacity * (masked ? static_cast<double>(mask.samples()[i % plane]) : 1.0);
                const float expected =
                    reference_mix(below.samples()[i], with_group.samples()[i], weight);
                exact = exact && std::bit_cast<std::uint32_t>(expected) ==
                                     std::bit_cast<std::uint32_t>(result.samples()[i]);
            }
            CHECK(exact);
        }
    }

    SECTION("a hidden group, or one with opacity 0, gives what lies below, without computing") {
        for (const bool hide : {true, false}) {
            CAPTURE(hide);
            Document quiet = document;
            if (hide) {
                quiet.set_layer_visible(sample.glow, false);
            } else {
                quiet.set_layer_opacity(sample.glow, 0.0);
            }
            quiet.drop_render_cache();
            const std::size_t runs = sample.offset.runs();
            CHECK(same_samples(picture(quiet), below));
            CHECK(sample.offset.runs() == runs);
        }
    }
    SECTION("a change of the group's opacity mixes again without computing the layers in it") {
        document.set_layer_opacity(sample.glow, 0.6);
        static_cast<void>(picture(document));
        const std::size_t runs = sample.offset.runs();
        document.set_layer_opacity(sample.glow, 0.4);
        const Image result = picture(document);
        CHECK(sample.offset.runs() == runs);
        CHECK(document.last_render_statistics().computed_layers == 1);
        CHECK(same_samples(result, reference_composite(document)));
    }
}

TEST_CASE("groups nest", "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    const LayerId inner = document.group_layer(sample.lift, "Inner");
    CHECK(document.layer(inner).parent() == sample.glow);
    CHECK(document.layer(sample.lift).parent() == inner);
    const LayerId patch = document.add_pixel_layer(varied_image(width, height, 3, 21), "Patch",
                                                   document.position_of(sample.lift) + 1);
    CHECK(document.layer(patch).parent() == inner);
    document.set_layer_opacity(patch, 0.75);
    document.set_layer_opacity(inner, 0.6);
    document.set_layer_mask(inner, weight_image(width, height, 12));
    document.set_layer_opacity(sample.glow, 0.7);
    document.set_layer_mask(sample.glow, weight_image(width, height, 13));
    CHECK(same_samples(picture(document), reference_composite(document)));

    // A hidden inner group: as if its layers were not there.
    Document hidden = document;
    hidden.set_layer_visible(inner, false);
    Document removed = document;
    removed.remove_layer(inner);
    CHECK(same_samples(picture(hidden), picture(removed)));
    CHECK(same_samples(picture(hidden), reference_composite(hidden)));

    // A group cannot go into itself or into a group in it.
    CHECK_THROWS_MATCHES(document.move_layer(sample.glow, inner, 0), DocumentError,
                         MessageMatches(ContainsSubstring("into itself")));
    CHECK_THROWS_MATCHES(document.move_layer(sample.glow, sample.glow, 0), DocumentError,
                         MessageMatches(ContainsSubstring("into itself")));
    CHECK_THROWS_MATCHES(document.move_layer(sample.lift, sample.stars, 0), DocumentError,
                         MessageMatches(ContainsSubstring("is not a group")));
}

TEST_CASE("the render cache follows changes of the grouping", "[document][groups]") {
    // A group inside a mixing group, with a layer above it: moved out to just below the mixing
    // group, every layer keeps its place in the stack, but what lies below the mixing group
    // changes.
    OffsetProcess offset;
    Document document(varied_image(width, height, 3, 30));
    const LayerId outer = document.add_group("Outer", 1);
    document.set_layer_opacity(outer, 0.5);
    const LayerId first = document.add_adjustment_layer(offset, offset.with_offset(0.5), "A", 1);
    document.move_layer(first, outer, 0);
    const LayerId inner = document.group_layer(first, "Inner");
    const LayerId second = document.add_adjustment_layer(offset, offset.with_offset(-0.25), "B",
                                                         document.position_of(first) + 1);
    CHECK(document.layer(second).parent() == inner);
    const LayerId above = document.add_adjustment_layer(offset, offset.with_offset(0.125), "C",
                                                        document.position_of(inner) + 1);
    CHECK(document.layer(above).parent() == outer);
    const std::vector<LayerId> order = document.layer_ids();
    CHECK(same_samples(picture(document), reference_composite(document)));

    document.move_layer(inner, LayerId{}, 1);
    CHECK(document.layer_ids() == order);
    CHECK(document.layer(inner).parent() == LayerId{});
    CHECK(same_samples(picture(document), reference_composite(document)));
    document.undo();
    CHECK(same_samples(picture(document), reference_composite(document)));
    document.redo();
    CHECK(same_samples(picture(document), reference_composite(document)));
}

TEST_CASE("grouping, ungrouping and moving are steps that undo and redo take back",
          "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    document.set_layer_opacity(sample.glow, 0.5);
    const DocumentSnapshot before = snapshot(document);
    const Image picture_before = picture(document);

    SECTION("group a layer") {
        const LayerId group = document.group_layer(sample.stars, "Stars group");
        CHECK(document.layer(group).kind() == LayerKind::group);
        CHECK(document.layer(group).parent() == LayerId{});
        CHECK(document.layer(sample.stars).parent() == group);
        CHECK(document.position_of(group) == document.position_of(sample.stars) + 1);
        CHECK(document.active_layer() == group);
        CHECK(document.history().back().kind == StepKind::group_layer);
        CHECK(document.history().back().description ==
              "Put the layer 'Stars' into the new group 'Stars group'");
        CHECK(same_samples(picture(document), picture_before));
        check_undo_redo(document, before, picture_before);
    }
    SECTION("ungroup") {
        document.set_active_layer(sample.glow);
        const DocumentSnapshot active_group = snapshot(document);
        document.ungroup(sample.glow);
        CHECK(!document.contains(sample.glow));
        CHECK(document.layer(sample.lift).parent() == LayerId{});
        CHECK(document.layer(sample.darken).parent() == LayerId{});
        CHECK(document.layer_ids() ==
              std::vector<LayerId>{sample.base, sample.stars, sample.darken, sample.lift});
        CHECK(document.active_layer() == sample.lift);
        CHECK(document.history().back().kind == StepKind::ungroup);
        CHECK(document.history().back().description == "Ungroup 'Glow'");
        // The group's opacity went with it.
        CHECK(same_samples(picture(document), reference_composite(document)));
        CHECK(!same_samples(picture(document), picture_before));
        check_undo_redo(document, active_group, picture_before);
        CHECK_THROWS_MATCHES(document.ungroup(sample.stars), DocumentError,
                             MessageMatches(ContainsSubstring("is not a group")));
    }
    SECTION("move within the group, and a move that changes nothing") {
        document.move_layer(sample.lift, 0);
        CHECK(document.children(sample.glow) == std::vector<LayerId>{sample.lift, sample.darken});
        CHECK(document.history().back().description == "Move the layer 'Lift'");
        CHECK(same_samples(picture(document), reference_composite(document)));
        check_undo_redo(document, before, picture_before);
        const std::size_t steps = document.history().size();
        document.move_layer(sample.lift, 0);
        document.move_layer(sample.lift, sample.glow, 0);
        CHECK(document.history().size() == steps);
        CHECK_THROWS_MATCHES(document.move_layer(sample.lift, 2), DocumentError,
                             MessageMatches(ContainsSubstring("outside the group 'Glow'")));
    }
    SECTION("move out of the group") {
        document.move_layer(sample.lift, LayerId{}, 0);
        CHECK(document.layer_ids() == std::vector<LayerId>{sample.lift, sample.base, sample.stars,
                                                           sample.darken, sample.glow});
        CHECK(document.layer(sample.lift).parent() == LayerId{});
        CHECK(document.history().back().kind == StepKind::move_layer);
        CHECK(document.history().back().description ==
              "Move the layer 'Lift' out of the group 'Glow'");
        CHECK(same_samples(picture(document), reference_composite(document)));
        check_undo_redo(document, before, picture_before);
    }
    SECTION("move into the group") {
        document.move_layer(sample.stars, sample.glow, 2);
        CHECK(document.layer_ids() == std::vector<LayerId>{sample.base, sample.darken, sample.lift,
                                                           sample.stars, sample.glow});
        CHECK(document.history().back().description ==
              "Move the layer 'Stars' into the group 'Glow'");
        CHECK(same_samples(picture(document), reference_composite(document)));
        check_undo_redo(document, before, picture_before);
        CHECK_THROWS_MATCHES(document.move_layer(sample.base, sample.glow, 4), DocumentError,
                             MessageMatches(ContainsSubstring("positions 0 to 3")));
    }
    SECTION("move a group with everything in it") {
        document.move_layer(sample.glow, 0);
        CHECK(document.layer_ids() == std::vector<LayerId>{sample.darken, sample.lift, sample.glow,
                                                           sample.base, sample.stars});
        CHECK(document.history().back().description == "Move the group 'Glow'");
        CHECK(same_samples(picture(document), reference_composite(document)));
        check_undo_redo(document, before, picture_before);
        CHECK_THROWS_MATCHES(document.move_layer(sample.glow, 3), DocumentError,
                             MessageMatches(ContainsSubstring("outside the stack")));
    }
    SECTION("the properties of a group") {
        document.rename_layer(sample.glow, "Halo");
        CHECK(document.history().back().description == "Rename the group 'Glow' to 'Halo'");
        // Showing and hiding a group is no step.
        const std::size_t steps = document.history().size();
        document.set_layer_visible(sample.glow, false);
        CHECK_FALSE(document.layer(sample.glow).visible());
        CHECK(document.history().size() == steps);
        document.set_layer_visible(sample.glow, true);
        CHECK(document.history().size() == steps);
        document.set_layer_opacity(sample.glow, 0.25);
        CHECK(document.history().back().description ==
              "Set the opacity of the group 'Halo' to 0.25");
        document.set_layer_mask(sample.glow, weight_image(width, height, 14));
        CHECK(document.history().back().description == "Add a mask to the group 'Halo'");
        CHECK(same_samples(picture(document), reference_composite(document)));
        document.set_active_layer(sample.glow, true);
        document.remove_layer_mask(sample.glow);
        CHECK(!document.mask_selected());
        for (std::size_t i = 0; i < 4; ++i) {
            document.undo();
        }
        CHECK(same_state(snapshot(document), before));
    }
}

TEST_CASE("removing and duplicating a group takes everything in it", "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    document.set_layer_opacity(sample.glow, 0.5);
    document.set_layer_mask(sample.glow, weight_image(width, height, 15));
    document.set_active_layer(sample.lift);
    const DocumentSnapshot before = snapshot(document);
    const Image picture_before = picture(document);

    SECTION("remove") {
        document.remove_layer(sample.glow);
        CHECK(document.layer_ids() == std::vector<LayerId>{sample.base, sample.stars});
        CHECK(document.active_layer() == sample.stars);
        CHECK(document.history().back().description == "Remove the group 'Glow'");
        check_undo_redo(document, before, picture_before);
    }
    SECTION("a group that holds every pixel layer stays") {
        const LayerId all = document.group_layer(sample.base, "All");
        document.move_layer(sample.stars, all, 1);
        CHECK_THROWS_MATCHES(document.remove_layer(all), DocumentError,
                             MessageMatches(ContainsSubstring("holds every pixel layer")));
        document.remove_layer(sample.glow);
    }
    SECTION("duplicate") {
        const LayerId copy = document.duplicate_layer(sample.glow);
        CHECK(document.active_layer() == copy);
        const Document& d = document;
        CHECK(d.layer(copy).name() == "Glow copy");
        CHECK(d.layer(copy).kind() == LayerKind::group);
        CHECK(d.layer(copy).parent() == LayerId{});
        CHECK(d.layer(copy).mask() == d.layer(sample.glow).mask());
        const std::vector<LayerId> inside = d.children(copy);
        REQUIRE(inside.size() == 2);
        CHECK(d.layer(inside[0]).name() == "Darken");
        CHECK(d.layer(inside[1]).name() == "Lift");
        CHECK(inside[0] != sample.darken);
        CHECK(d.layer(inside[0]).mask() == d.layer(sample.darken).mask());
        CHECK(d.position_of(copy) == d.position_of(sample.glow) + 3);
        CHECK(d.history().back().description == "Duplicate the group 'Glow'");
        CHECK(same_samples(picture(document), reference_composite(document)));
        check_undo_redo(document, before, picture_before);
        // A nested group is copied with the copies of its layers in it.
        const LayerId inner = document.group_layer(sample.lift, "Inner");
        const LayerId second = document.duplicate_layer(sample.glow);
        const std::vector<LayerId> copied = document.children(second);
        REQUIRE(copied.size() == 2);
        CHECK(document.layer(copied[1]).kind() == LayerKind::group);
        CHECK(copied[1] != inner);
        REQUIRE(document.children(copied[1]).size() == 1);
        CHECK(document.layer(document.children(copied[1])[0]).name() == "Lift");
        CHECK(same_samples(picture(document), reference_composite(document)));
    }
}

TEST_CASE("merging a group keeps the picture exactly", "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    document.set_layer_opacity(sample.glow, 0.6);
    document.set_layer_mask(sample.glow, weight_image(width, height, 16));
    const DocumentSnapshot before = snapshot(document);
    const Image picture_before = picture(document);

    const LayerId merged = document.merge_group(sample.glow);
    CHECK(merged == sample.glow);
    CHECK(document.layer(merged).kind() == LayerKind::pixel);
    CHECK(document.layer(merged).opacity() == 0.6);
    CHECK(document.layer(merged).mask() != nullptr);
    CHECK(document.layer_ids() == std::vector<LayerId>{sample.base, sample.stars, sample.glow});
    CHECK(document.active_layer() == sample.glow);
    CHECK(document.history().back().kind == StepKind::merge_group);
    CHECK(document.history().back().description == "Merge the group 'Glow' into one layer");
    CHECK(same_samples(picture(document), picture_before));
    check_undo_redo(document, before, picture_before);

    SECTION("a hidden group merges as if it showed") {
        document.undo();
        Document shown = document;
        shown.set_layer_visible(sample.glow, true);
        document.set_layer_visible(sample.glow, false);
        const Image hidden_picture = picture(document);
        document.merge_group(sample.glow);
        CHECK(same_samples(picture(document), hidden_picture));
        CHECK(!document.layer(sample.glow).visible());
        document.set_layer_visible(sample.glow, true);
        CHECK(same_samples(picture(document), picture(shown)));
    }
    SECTION("an empty group and a layer are refused") {
        const LayerId empty = document.add_group("Empty", 0);
        CHECK_THROWS_MATCHES(document.merge_group(empty), DocumentError,
                             MessageMatches(ContainsSubstring("is empty")));
        CHECK_THROWS_MATCHES(document.merge_group(sample.stars), DocumentError,
                             MessageMatches(ContainsSubstring("is not a group")));
    }
}

TEST_CASE("merge down, flattening and flattening the image with groups", "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    document.set_layer_opacity(sample.glow, 0.5);

    CHECK_THROWS_MATCHES(document.merge_down(sample.darken), DocumentError,
                         MessageMatches(ContainsSubstring("bottom layer of the group 'Glow'")));
    CHECK_THROWS_MATCHES(document.merge_down(sample.glow), DocumentError,
                         MessageMatches(ContainsSubstring("is a group")));
    const LayerId top =
        document.add_pixel_layer(varied_image(width, height, 3, 31), "Top", document.layer_count());
    CHECK_THROWS_MATCHES(document.merge_down(top), DocumentError,
                         MessageMatches(ContainsSubstring("is a group and has no pixels")));
    // The adjustment layers in the group act on what lies below it.
    CHECK(document.flatten_problem(sample.lift).has_value());
    CHECK_THAT(*document.flatten_problem(sample.lift),
               ContainsSubstring("do not cover what lies below the group"));
    CHECK_THROWS_AS(document.flatten_adjustment_layer(sample.lift), DocumentError);

    SECTION("with a covering layer in the group, flattening stays in the group") {
        const LayerId cover =
            document.add_pixel_layer(varied_image(width, height, 3, 32), "Cover", 2);
        document.move_layer(cover, sample.glow, 0);
        const Image picture_before = picture(document);
        const DocumentSnapshot before = snapshot(document);
        CHECK(document.flatten_target(sample.lift) == cover);
        document.flatten_adjustment_layer(sample.lift);
        CHECK(same_samples(picture(document), picture_before));
        CHECK(document.layer(cover).parent() == sample.glow);
        CHECK(!document.contains(sample.lift));
        check_undo_redo(document, before, picture_before);
        // Merge down within the group.
        const LayerId patch = document.add_pixel_layer(varied_image(width, height, 3, 33), "Patch",
                                                       document.position_of(cover) + 1);
        CHECK(document.layer(patch).parent() == sample.glow);
        document.move_layer(patch, 1);
        CHECK(!document.merge_down_problem(patch));
        const Image picture_merge = picture(document);
        CHECK(document.merge_down(patch) == cover);
        CHECK(same_samples(picture(document), picture_merge));
    }
    SECTION("a group that shows lies in the way of flattening a layer above it") {
        const LayerId adjust =
            document.add_adjustment_layer(sample.offset, sample.offset.with_offset(0.5), "Above",
                                          document.position_of(sample.glow) + 1);
        CHECK_THAT(*document.flatten_problem(adjust), ContainsSubstring("The group 'Glow'"));
        document.set_layer_visible(sample.glow, false);
        CHECK(!document.flatten_problem(adjust));
        const Image picture_before = picture(document);
        document.flatten_adjustment_layer(adjust);
        CHECK(same_samples(picture(document), picture_before));
    }
    SECTION("flatten the image") {
        document.set_layer_mask(sample.glow, weight_image(width, height, 17));
        const Image picture_before = picture(document);
        const LayerId kept = document.flatten_image();
        CHECK(kept == sample.base);
        CHECK(document.layer_count() == 1);
        CHECK(document.layer(kept).parent() == LayerId{});
        CHECK(same_samples(*document.layer(kept).pixels(), picture_before));
    }
    SECTION("flattening keeps a layer outside a hidden group") {
        Document other(varied_image(width, height, 3, 40));
        const LayerId bottom = other.active_layer();
        const LayerId hidden = other.group_layer(bottom, "Hidden");
        other.set_layer_visible(hidden, false);
        const LayerId visible =
            other.add_pixel_layer(varied_image(width, height, 3, 41), "Shown", 2);
        CHECK(other.flatten_image() == visible);
    }
}

TEST_CASE("what the tools and processes do with a group", "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    const std::vector<double> grey{0.5, 0.5, 0.5};
    const Target pixels{sample.glow, TargetPart::pixels};
    const Target mask{sample.glow, TargetPart::mask};

    CHECK_THROWS_MATCHES(document.paint_stroke(covering_stroke(), grey, pixels), DocumentError,
                         MessageMatches(ContainsSubstring("is a group and has no pixels")));
    CHECK_THROWS_MATCHES(document.fill(grey, 1.0, pixels), DocumentError,
                         MessageMatches(ContainsSubstring("is a group and has no pixels")));
    CHECK_THROWS_MATCHES(document.paint_gradient(Gradient{.start = {0.0, 0.0}, .end = {8.0, 0.0}},
                                                 grey, grey, pixels),
                         DocumentError,
                         MessageMatches(ContainsSubstring("is a group and has no pixels")));
    CHECK_THROWS_MATCHES(
        document.clone_stroke(covering_stroke(), PixelOffset{1, 0}, CloneSource::layer, pixels),
        DocumentError, MessageMatches(ContainsSubstring("is a group and has no pixels")));
    CHECK_THROWS_MATCHES(
        document.transform_layer(sample.glow, LayerTransform::translation(1.0, 0.0)), DocumentError,
        MessageMatches(ContainsSubstring("is a group")));
    CHECK_THROWS_MATCHES(document.apply(sample.offset, sample.offset.with_offset(0.1), pixels),
                         DocumentError,
                         MessageMatches(ContainsSubstring("is a group and has no pixels")));

    // The eraser hides the group where it goes, through a mask it adds.
    const std::size_t steps = document.history().size();
    CHECK(document.erase_stroke(covering_stroke(), pixels));
    REQUIRE(document.layer(sample.glow).mask());
    CHECK(document.history().size() == steps + 1);
    CHECK(same_samples(picture(document), reference_composite(document)));

    // Its mask takes paint, a fill, a gradient and processes.
    CHECK(document.fill(std::vector<double>{0.25}, 1.0, mask));
    CHECK(document.paint_stroke(covering_stroke(), std::vector<double>{0.75}, mask));
    CHECK(document.paint_gradient(Gradient{.start = {0.0, 0.0}, .end = {8.0, 0.0}},
                                  std::vector<double>{0.0}, std::vector<double>{1.0}, mask));
    document.apply(listed("gaussian_blur"), listed("gaussian_blur").default_parameters(), mask);
    CHECK(same_samples(picture(document), reference_composite(document)));

    // The target rule: the next pixel layer below the group's entry.
    document.set_active_layer(sample.glow);
    CHECK(document.target() == Target{sample.stars, TargetPart::pixels});
    const LayerId inside = document.add_pixel_layer(varied_image(width, height, 3, 50), "Inside",
                                                    document.position_of(sample.darken) + 1);
    CHECK(document.layer(inside).parent() == sample.glow);
    document.set_active_layer(sample.glow);
    CHECK(document.target() == Target{inside, TargetPart::pixels});
    document.set_active_layer(sample.glow, true);
    CHECK(document.target() == mask);

    // A group with nothing below it has no target.
    Document lone(varied_image(width, height, 3, 51));
    const LayerId group = lone.add_group("Lone", 0);
    CHECK_THROWS_MATCHES(lone.target(), DocumentError,
                         MessageMatches(ContainsSubstring("is a group, and there is no pixel")));
    CHECK_THROWS_MATCHES(lone.erase_stroke(covering_stroke(), Target{group, TargetPart::pixels}),
                         DocumentError,
                         MessageMatches(ContainsSubstring("starts at the bottom of the stack")));
}

TEST_CASE("the clone source image closes the groups of the target above it", "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    document.set_layer_opacity(sample.glow, 0.5);
    document.set_layer_mask(sample.glow, weight_image(width, height, 18));
    // A retouch layer in the group, between the two adjustment layers, at half opacity.
    const LayerId retouch = document.add_pixel_layer(varied_image(width, height, 3, 60), "Retouch",
                                                     document.position_of(sample.lift));
    REQUIRE(document.layer(retouch).parent() == sample.glow);
    document.set_layer_opacity(retouch, 0.5);
    // Expected: the document with what lies above the retouch layer, but the group, removed.
    Document expected = document;
    expected.remove_layer(sample.lift);
    const Image source = picture(expected);

    REQUIRE(document.clone_stroke(covering_stroke(), PixelOffset{0, 0}, CloneSource::image,
                                  Target{retouch, TargetPart::pixels}));
    CHECK(same_samples(*document.layer(retouch).pixels(), source));
}

TEST_CASE("a step that changes the size takes the masks of groups along", "[document][groups]") {
    Sample sample;
    Document& document = *sample.document;
    const Image mask = weight_image(width, height, 19);
    document.set_layer_mask(sample.glow, mask);
    document.set_layer_opacity(sample.glow, 0.5);
    const DocumentSnapshot before = snapshot(document);
    const Image picture_before = picture(document);

    const Process& crop = listed("crop");
    ParameterSet parameters = crop.default_parameters();
    parameters.set("left", std::int64_t{2});
    parameters.set("top", std::int64_t{1});
    parameters.set("width", std::int64_t{5});
    parameters.set("height", std::int64_t{4});
    document.apply(crop, parameters);
    REQUIRE(document.width() == 5);
    const auto& cropped = document.layer(sample.glow).mask();
    REQUIRE(cropped);
    CHECK(cropped->width() == 5);
    CHECK(cropped->height() == 4);
    for (std::size_t y = 0; y < 4; ++y) {
        for (std::size_t x = 0; x < 5; ++x) {
            CHECK(cropped->at(x, y, 0) == mask.at(x + 2, y + 1, 0));
        }
    }
    CHECK(document.layer(sample.lift).parent() == sample.glow);
    CHECK(same_samples(picture(document), reference_composite(document)));
    check_undo_redo(document, before, picture_before);
}

TEST_CASE("the history storage keeps groups exactly in every tier", "[document][groups]") {
    const HistoryStorage storage(
        HistorySettings{.memory_budget = 0,
                        .directory = starbench::test::fresh_directory("document-groups"),
                        .disk_budget = starbench::default_history_disk_budget,
                        .recompute_limit = 1e9});
    Sample sample(storage);
    Document& document = *sample.document;
    std::vector<DocumentSnapshot> states{snapshot(document)};
    document.set_layer_mask(sample.glow, weight_image(width, height, 20));
    states.push_back(snapshot(document));
    document.apply(listed("gaussian_blur"), listed("gaussian_blur").default_parameters(),
                   Target{sample.glow, TargetPart::mask});
    states.push_back(snapshot(document));
    document.set_layer_opacity(sample.glow, 0.5);
    states.push_back(snapshot(document));
    document.duplicate_layer(sample.glow);
    states.push_back(snapshot(document));
    document.merge_group(sample.glow);
    states.push_back(snapshot(document));
    storage.wait_until_idle();

    for (std::size_t i = states.size() - 1; i-- > 0;) {
        document.undo();
        CHECK(same_state(snapshot(document), states[i]));
        CHECK(same_samples(picture(document), reference_composite(document)));
    }
    for (std::size_t i = 1; i < states.size(); ++i) {
        document.redo();
        CHECK(same_state(snapshot(document), states[i]));
    }
}
