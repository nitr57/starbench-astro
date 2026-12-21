// SPDX-License-Identifier: GPL-3.0-or-later

// Switching the mask of a layer or a group off and on (Document::set_layer_mask_enabled), which
// is no step of the history, by the rules of showing and hiding layers: a layer whose mask is off
// renders exactly as the same layer without the mask, the history keeps its steps and its
// position, undo, redo and move_to keep the switch as it is, the render cache keeps what stays
// valid, the steps that merge or flatten keep the picture, and the mask stays a mask that can be
// chosen, painted on and processed.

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

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::BlendMode;
using starbench::Brush;
using starbench::BrushStroke;
using starbench::Document;
using starbench::DocumentError;
using starbench::Gradient;
using starbench::GradientShape;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::LayerTransform;
using starbench::ParameterSet;
using starbench::Process;
using starbench::StateLocation;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::DocumentSnapshot;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_composite;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 13;
constexpr std::size_t height = 9;

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

ParameterSet stretch(double midtone) {
    ParameterSet set = process("midtone_stretch").default_parameters();
    set.set("midtone", midtone);
    return set;
}

const OffsetProcess& offset_process() {
    // Adjustment layers refer to their process, which must outlive every document.
    static const OffsetProcess process("test_mask_switch_offset");
    return process;
}

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// The composite, checked against a render without cache and the plain reference flattening.
Image picture(Document& document) {
    Image composite = *document.render();
    Document fresh = document;
    fresh.drop_render_cache();
    CHECK(same_samples(composite, *fresh.render()));
    CHECK(same_samples(composite, reference_composite(document)));
    return composite;
}

/// The composite of a copy of the document in which the layer has no mask at all.
Image picture_without_mask(const Document& document, LayerId id) {
    Document bare = document;
    bare.remove_layer_mask(id);
    bare.drop_render_cache();
    return *bare.render();
}

Target pixels_of(LayerId id) { return Target{id, TargetPart::pixels}; }
Target mask_of(LayerId id) { return Target{id, TargetPart::mask}; }

BrushStroke stroke_through(double y) {
    return BrushStroke{.points = {{1.0, y}, {11.0, y}},
                       .brush =
                           Brush{.diameter = 4.0, .hardness = 1.0, .opacity = 1.0, .flow = 1.0}};
}

/// Every kind of layer with a mask, in one stack: from the bottom Image; Cover (a pixel layer that
/// covers what lies below it but for its mask); Screen (a pixel layer in the screen mode at
/// opacity 0.75); Adjust (an adjustment layer at opacity 0.5); a group Glow at opacity 0.8 with
/// Inside in it; Base with Clipped (a pixel layer) and Clipped adjust clipped to it. Each has a
/// mask of its own.
struct Stack {
    Document document{varied_image(width, height, 3, 1)};
    LayerId image = document.layer_at(0).id();
    LayerId cover = document.add_pixel_layer(varied_image(width, height, 3, 2), "Cover", 1);
    LayerId screen = document.add_pixel_layer(varied_image(width, height, 3, 3), "Screen", 2);
    LayerId adjust = document.add_adjustment_layer(offset_process(),
                                                   offset_process().with_offset(0.25), "Adjust", 3);
    LayerId inside = document.add_pixel_layer(varied_image(width, height, 3, 4), "Inside", 4);
    LayerId glow = document.group_layer(inside, "Glow");
    LayerId base = document.add_pixel_layer(varied_image(width, height, 3, 5), "Base", 6);
    LayerId clipped = document.add_pixel_layer(
        varied_image(width, height, 3, 6), "Clipped", 7,
        {.blend_mode = BlendMode::normal, .opacity = 0.5, .source = {}, .clipped = true});
    LayerId clipped_adjust = document.add_adjustment_layer(
        offset_process(), offset_process().with_offset(-0.125), "Clipped adjust", 8, true);

    Stack() {
        document.set_layer_blend_mode(screen, BlendMode::screen);
        document.set_layer_opacity(screen, 0.75);
        document.set_layer_opacity(adjust, 0.5);
        document.set_layer_opacity(glow, 0.8);
        document.set_layer_opacity(base, 0.6);
        unsigned seed = 20;
        for (const LayerId id :
             {cover, screen, adjust, inside, glow, base, clipped, clipped_adjust}) {
            document.set_layer_mask(id, weight_image(width, height, seed++));
        }
    }

    [[nodiscard]] std::vector<LayerId> masked() const {
        return {cover, screen, adjust, inside, glow, base, clipped, clipped_adjust};
    }
};

/// Snapshots of every state and the look each layer had when the document last held it, which
/// is the look undo, redo and move_to give it. The switch of a mask is what it was when the
/// document last held the layer with a mask; a layer without a mask reports it on.
class Expected {
  public:
    explicit Expected(const Document& document) { recorded(document); }

    void recorded(const Document& document) {
        states_.resize(document.history_position());
        states_.push_back(snapshot(document));
        looked(document);
    }

    void looked(const Document& document) {
        for (const LayerId id : document.layer_ids()) {
            visible_[id] = document.layer(id).visible();
            if (document.layer(id).mask()) {
                enabled_[id] = document.layer(id).mask_enabled();
            }
        }
    }

    [[nodiscard]] DocumentSnapshot state(std::size_t position) const {
        DocumentSnapshot state = states_.at(position);
        for (auto& layer : state.layers) {
            layer.visible = visible_.at(layer.id);
            const auto found = enabled_.find(layer.id);
            layer.mask_enabled = !layer.mask || found == enabled_.end() || found->second;
        }
        return state;
    }

  private:
    std::vector<DocumentSnapshot> states_;
    std::map<LayerId, bool> visible_;
    std::map<LayerId, bool> enabled_;
};

} // namespace

TEST_CASE("a layer whose mask is off renders exactly as the same layer without the mask",
          "[document][mask_switch]") {
    Stack stack;
    Document& document = stack.document;
    const Image with_masks = picture(document);
    for (const LayerId id : stack.masked()) {
        CAPTURE(document.layer(id).name());
        Document off = document;
        CHECK(off.layer(id).mask_enabled());
        off.set_layer_mask_enabled(id, false);
        CHECK_FALSE(off.layer(id).mask_enabled());
        REQUIRE(off.layer(id).mask() == document.layer(id).mask());
        const Image switched = picture(off);
        CHECK(same_samples(switched, picture_without_mask(document, id)));
        CHECK_FALSE(same_samples(switched, with_masks));
        CHECK(same_samples(off.flattened_image(), switched));
        // On again: exactly the picture with the mask.
        off.set_layer_mask_enabled(id, true);
        CHECK(same_samples(picture(off), with_masks));
    }
    // All of them off at once: as without any mask.
    Document off = document;
    Document bare = document;
    for (const LayerId id : stack.masked()) {
        off.set_layer_mask_enabled(id, false);
        bare.remove_layer_mask(id);
    }
    CHECK(same_samples(picture(off), picture(bare)));
    // A document whose masks are all on renders as before.
    CHECK(same_samples(*document.render(), with_masks));
}

TEST_CASE("switching a mask is no step, keeps the steps that can be redone and is refused "
          "without a mask",
          "[document][mask_switch]") {
    Document document(varied_image(width, height, 3, 30));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 31), "Top", 1);
    document.set_layer_mask(top, weight_image(width, height, 32));
    document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom));
    document.undo();
    REQUIRE(document.history().size() == 3);
    REQUIRE(document.history_position() == 2);
    const std::size_t memory = document.history_memory();

    document.set_layer_mask_enabled(top, false);
    CHECK_FALSE(document.layer(top).mask_enabled());
    CHECK(document.history().size() == 3);
    CHECK(document.history_position() == 2);
    CHECK(document.can_redo());
    CHECK(document.history_memory() == memory);
    // A call that changes nothing does nothing.
    document.set_layer_mask_enabled(top, false);
    CHECK(document.history().size() == 3);
    CHECK(same_samples(picture(document), picture_without_mask(document, top)));

    // The mask can still be chosen, and is what processes act on then.
    document.set_active_layer(top, true);
    CHECK(document.mask_selected());
    CHECK(document.target() == mask_of(top));

    // Without a mask, or for a layer the document does not have, it is refused.
    CHECK_THROWS_MATCHES(document.set_layer_mask_enabled(bottom, false), DocumentError,
                         MessageMatches(ContainsSubstring("has no mask to switch off")));
    CHECK_THROWS_MATCHES(document.set_layer_mask_enabled(bottom, true), DocumentError,
                         MessageMatches(ContainsSubstring("has no mask to switch on")));
    CHECK_THROWS_AS(document.set_layer_mask_enabled(LayerId{99}, false), DocumentError);
    CHECK(document.layer(bottom).mask_enabled());

    // The step that was undone is redone with the mask as it is, and there is nothing to replay
    // from a switch.
    const auto sequence = document.process_sequence();
    document.redo();
    CHECK_FALSE(document.layer(top).mask_enabled());
    CHECK(document.history_position() == 3);
    CHECK(document.process_sequence().steps.size() == sequence.steps.size() + 1);
    for (const auto& step : document.history()) {
        CHECK(step.description.find("witch") == std::string::npos);
    }
    picture(document);
}

TEST_CASE("undo, redo and move_to keep the switch of the masks the states share",
          "[document][mask_switch]") {
    Document document(varied_image(width, height, 3, 40));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 41), "Top", 1);
    document.set_layer_opacity(top, 0.75);
    document.set_layer_mask(top, weight_image(width, height, 42));
    const LayerId group = document.group_layer(top, "Group");
    document.set_layer_mask(group, weight_image(width, height, 43));
    document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom));
    document.rename_layer(top, "Renamed");
    // Snapshots of every state, taken before any mask was switched.
    Document walk = document;
    walk.move_to(0);
    Expected states(walk);
    while (walk.history_position() < walk.history().size()) {
        walk.redo();
        states.recorded(walk);
    }
    const std::size_t end = document.history().size();

    document.set_layer_mask_enabled(top, false);
    document.set_layer_visible(bottom, false);
    states.looked(document);
    document.undo();
    CHECK_FALSE(document.layer(top).mask_enabled());
    CHECK(same_state(snapshot(document), states.state(end - 1)));
    picture(document);
    document.set_layer_mask_enabled(group, false);
    states.looked(document);
    document.move_to(5);
    CHECK_FALSE(document.layer(top).mask_enabled());
    CHECK_FALSE(document.layer(group).mask_enabled());
    CHECK(same_state(snapshot(document), states.state(5)));
    picture(document);
    // Before the group got its mask, and before the group was made: its mask comes back off.
    document.move_to(4);
    CHECK(document.layer(group).mask() == nullptr);
    CHECK(document.layer(group).mask_enabled());
    CHECK(same_state(snapshot(document), states.state(4)));
    picture(document);
    document.move_to(3);
    CHECK_FALSE(document.contains(group));
    document.redo();
    document.redo();
    CHECK_FALSE(document.layer(group).mask_enabled());
    document.move_to(end);
    CHECK_FALSE(document.layer(group).mask_enabled());
    CHECK(same_state(snapshot(document), states.state(end)));

    // The direct way and the long way agree, from every state to every state.
    for (std::size_t from = 0; from <= end; ++from) {
        for (std::size_t to = 0; to <= end; ++to) {
            CAPTURE(from, to);
            Document direct = document;
            direct.move_to(from);
            Document stepwise = direct;
            direct.move_to(to);
            while (stepwise.history_position() > to) {
                stepwise.undo();
            }
            while (stepwise.history_position() < to) {
                stepwise.redo();
            }
            CHECK(same_state(snapshot(direct), snapshot(stepwise)));
        }
    }
    // Copies of a document switch on their own.
    Document copy = document;
    copy.set_layer_mask_enabled(group, true);
    CHECK_FALSE(document.layer(group).mask_enabled());
    copy.undo();
    CHECK(copy.layer(group).mask_enabled());
    CHECK_FALSE(document.layer(group).mask_enabled());
}

TEST_CASE("a mask that is set or replaced is on, and one that is removed or undone comes back as "
          "it was left",
          "[document][mask_switch]") {
    Document document(varied_image(width, height, 3, 50));
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 51), "Top", 1);
    CHECK(document.layer(top).mask_enabled());
    document.set_layer_mask(top, weight_image(width, height, 52));
    CHECK(document.layer(top).mask_enabled());
    document.set_layer_mask_enabled(top, false);

    // Replaced while off: the new mask is on; undo keeps the switch as it is, on.
    document.set_layer_mask(top, weight_image(width, height, 53));
    CHECK(document.layer(top).mask_enabled());
    document.undo();
    CHECK(document.layer(top).mask_enabled());
    CHECK(identical(*document.layer(top).mask(), weight_image(width, height, 52)));
    picture(document);

    // Removed while off: the layer without a mask reports it on, and the mask undo brings back
    // is off, as it was left; the picture does not change on the way.
    document.set_layer_mask_enabled(top, false);
    const Image off = picture(document);
    document.remove_layer_mask(top);
    CHECK(document.layer(top).mask_enabled());
    CHECK(same_samples(picture(document), off));
    document.undo();
    CHECK(document.layer(top).mask() != nullptr);
    CHECK_FALSE(document.layer(top).mask_enabled());
    CHECK(same_samples(picture(document), off));

    // Back to the state without the mask and forward again, directly or step by step: the mask
    // is off, as it was left.
    document.undo();
    CHECK(document.layer(top).mask() == nullptr);
    CHECK(document.layer(top).mask_enabled());
    document.redo();
    CHECK_FALSE(document.layer(top).mask_enabled());
    document.move_to(1);
    document.move_to(2);
    CHECK_FALSE(document.layer(top).mask_enabled());
    // Switched on without a mask, where it is refused, it stays as it was left.
    document.move_to(1);
    CHECK_THROWS_AS(document.set_layer_mask_enabled(top, true), DocumentError);
    document.move_to(2);
    CHECK_FALSE(document.layer(top).mask_enabled());
    picture(document);
}

TEST_CASE("switching a mask back and forth recomputes no more than showing and hiding",
          "[document][mask_switch][render]") {
    const OffsetProcess a_process("test_mask_switch_a");
    const OffsetProcess b_process("test_mask_switch_b");
    const OffsetProcess c_process("test_mask_switch_c");
    Document document(varied_image(width, height, 3, 60));
    const LayerId a =
        document.add_adjustment_layer(a_process, a_process.with_offset(0.125), "A", 1);
    const LayerId b = document.add_adjustment_layer(b_process, b_process.with_offset(0.25), "B", 2);
    const LayerId c =
        document.add_adjustment_layer(c_process, c_process.with_offset(-0.0625), "C", 3);
    document.set_layer_mask(a, weight_image(width, height, 61));
    document.set_layer_mask(c, weight_image(width, height, 62));
    // The layers the document's own render computes, and how often A's process ran in it.
    std::size_t a_runs = 0;
    const auto computed = [&] {
        const std::size_t before = a_process.runs();
        static_cast<void>(document.render());
        a_runs = a_process.runs() - before;
        const std::size_t count = document.last_render_statistics().computed_layers;
        picture(document);
        return count;
    };
    CHECK(computed() == 3);
    const Image shown = *document.render();

    // Hiding and showing A computes B and C each time.
    document.set_layer_visible(a, false);
    CHECK(computed() == 2);
    document.set_layer_visible(a, true);
    CHECK(computed() == 2);
    CHECK(same_samples(*document.render(), shown));

    // The first switch of A computes A once; from then on only B and C, as for visibility.
    document.set_layer_mask_enabled(a, false);
    CHECK(computed() == 3);
    CHECK(a_runs == 1);
    const Image off = *document.render();
    document.set_layer_mask_enabled(a, true);
    CHECK(computed() == 2);
    CHECK(a_runs == 0);
    CHECK(same_samples(*document.render(), shown));
    document.set_layer_mask_enabled(a, false);
    CHECK(computed() == 2);
    CHECK(same_samples(*document.render(), off));
    document.set_layer_mask_enabled(a, true);
    CHECK(computed() == 2);
    CHECK(a_runs == 0);

    // The top layer: after the first time nothing is computed, as when it is shown and hidden.
    document.set_layer_mask_enabled(c, false);
    CHECK(computed() == 1);
    document.set_layer_mask_enabled(c, true);
    CHECK(computed() == 0);
    document.set_layer_mask_enabled(c, false);
    CHECK(computed() == 0);
    document.set_layer_visible(c, false);
    CHECK(computed() == 0);
    document.set_layer_visible(c, true);
    CHECK(computed() == 0);

    // A change below a layer drops the composite kept for its other switch.
    document.set_adjustment_parameters(b, b_process.with_offset(0.375));
    CHECK(computed() == 2);
    document.set_layer_mask_enabled(c, true);
    CHECK(computed() == 1);
    // The cache holds both composites of C and of A now (nothing below A changed), and B's.
    const std::size_t image_bytes = width * height * 3 * sizeof(float);
    CHECK(document.render_cache_memory() == 5 * image_bytes);
    // Given up first when the cache is limited: the composites kept for the other switch.
    document.set_render_cache_limit(3 * image_bytes);
    CHECK(document.render_cache_memory() == 3 * image_bytes);
    document.set_layer_mask_enabled(c, false);
    CHECK(computed() == 1);
}

TEST_CASE("a group whose mask is off weighs by its opacity alone, and one opaque changes nothing",
          "[document][mask_switch][groups]") {
    Document document(varied_image(width, height, 3, 70));
    const LayerId inside = document.add_pixel_layer(varied_image(width, height, 3, 71), "In", 1);
    document.set_layer_opacity(inside, 0.5);
    const LayerId group = document.group_layer(inside, "Group");
    document.set_layer_mask(group, weight_image(width, height, 72));
    const Image masked = picture(document);
    document.set_layer_mask_enabled(group, false);
    // Opaque and with its mask off, the group changes nothing.
    Document ungrouped = document;
    ungrouped.ungroup(group);
    CHECK(same_samples(picture(document), picture(ungrouped)));
    document.set_layer_opacity(group, 0.5);
    CHECK(same_samples(picture(document), picture_without_mask(document, group)));
    document.set_layer_mask_enabled(group, true);
    CHECK_FALSE(same_samples(picture(document), masked));
}

TEST_CASE("merging and flattening treat a mask that is off as no mask and keep the picture",
          "[document][mask_switch][merge]") {
    SECTION("merge_down of a layer whose mask is off, onto one that covers what lies below") {
        Document document(varied_image(width, height, 3, 80));
        const LayerId bottom = document.layer_at(0).id();
        const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 81), "Top", 1);
        document.set_layer_opacity(top, 0.5);
        document.set_layer_mask(top, weight_image(width, height, 82));
        const LayerId above =
            document.add_pixel_layer(varied_image(width, height, 3, 83), "Above", 2);
        document.set_layer_mask(above, weight_image(width, height, 84));
        document.set_layer_mask_enabled(above, false);
        document.set_layer_mask_enabled(top, false);
        const Image before = picture(document);
        CHECK(document.merge_down(top) == bottom);
        CHECK(same_samples(picture(document), before));
        CHECK(document.layer(bottom).mask() == nullptr);
        // The layer the step keeps keeps its mask and its switch.
        CHECK(document.layer(above).mask() != nullptr);
        CHECK_FALSE(document.layer(above).mask_enabled());
    }
    SECTION("merge_down onto a layer whose mask is off") {
        Document document(varied_image(width, height, 3, 85));
        const LayerId lower =
            document.add_pixel_layer(varied_image(width, height, 3, 86), "Lower", 1);
        document.set_layer_mask(lower, weight_image(width, height, 87));
        const LayerId upper =
            document.add_pixel_layer(varied_image(width, height, 3, 88), "Upper", 2);
        document.set_layer_opacity(upper, 0.5);
        document.set_layer_mask(upper, weight_image(width, height, 89));
        document.set_layer_mask_enabled(lower, false);
        CHECK_FALSE(document.merge_down_problem(upper).has_value());
        const Image before = picture(document);
        Document bare = document;
        bare.remove_layer_mask(lower);
        bare.merge_down(upper);
        document.merge_down(upper);
        // Exactly what the same merge gives without that mask: the lower layer covers below.
        CHECK(same_samples(picture(document), before));
        CHECK(same_state(snapshot(document), snapshot(bare)));
        CHECK(document.layer(lower).mask() == nullptr);
        CHECK(document.layer(lower).mask_enabled());
    }
    SECTION("merge_down of two layers that let what lies below show through") {
        Document document(varied_image(width, height, 3, 90));
        const LayerId lower =
            document.add_pixel_layer(varied_image(width, height, 3, 91), "Lower", 1);
        document.set_layer_opacity(lower, 0.5);
        document.set_layer_mask(lower, weight_image(width, height, 92));
        const LayerId upper =
            document.add_pixel_layer(varied_image(width, height, 3, 93), "Upper", 2);
        document.set_layer_opacity(upper, 0.75);
        document.set_layer_mask(upper, weight_image(width, height, 94));
        document.set_layer_mask_enabled(lower, false);
        Document bare = document;
        bare.remove_layer_mask(lower);
        bare.merge_down(upper);
        document.merge_down(upper);
        // The mask that is off took no part; the mask made from the weights is on.
        REQUIRE(document.layer(lower).mask() != nullptr);
        CHECK(document.layer(lower).mask_enabled());
        CHECK(identical(*document.layer(lower).mask(), *bare.layer(lower).mask()));
        CHECK(same_samples(*document.layer(lower).pixels(), *bare.layer(lower).pixels()));
        picture(document);
    }
    SECTION("flatten_adjustment_layer") {
        Document document(varied_image(width, height, 3, 95));
        const LayerId image = document.layer_at(0).id();
        const LayerId into =
            document.add_pixel_layer(varied_image(width, height, 3, 96), "Into", 1);
        document.set_layer_mask(into, weight_image(width, height, 97));
        const LayerId adjust = document.add_adjustment_layer(
            offset_process(), offset_process().with_offset(0.25), "Adjust", 2);
        document.set_layer_mask(adjust, weight_image(width, height, 98));
        document.set_layer_mask_enabled(adjust, false);
        document.set_layer_mask_enabled(into, false);
        const Image before = picture(document);
        CHECK(document.flatten_target(adjust) == into);
        CHECK(document.flatten_adjustment_layer(adjust) == into);
        CHECK(same_samples(picture(document), before));
        // Flattened into that layer alone, which keeps its mask and its switch.
        CHECK(document.contains(image));
        REQUIRE(document.layer(into).mask() != nullptr);
        CHECK_FALSE(document.layer(into).mask_enabled());
        document.set_layer_mask_enabled(into, true);
        picture(document);
    }
    SECTION("merge_group keeps the group's mask and its switch, ungroup drops them") {
        Document document(varied_image(width, height, 3, 100));
        const LayerId inside =
            document.add_pixel_layer(varied_image(width, height, 3, 101), "In", 1);
        document.set_layer_opacity(inside, 0.5);
        document.set_layer_mask(inside, weight_image(width, height, 102));
        document.set_layer_mask_enabled(inside, false);
        const LayerId group = document.group_layer(inside, "Group");
        document.set_layer_opacity(group, 0.75);
        document.set_layer_mask(group, weight_image(width, height, 103));
        document.set_layer_mask_enabled(group, false);
        const Image before = picture(document);
        Document ungrouped = document;
        ungrouped.set_layer_opacity(group, 1.0);
        const Image opaque = picture(ungrouped);
        ungrouped.ungroup(group);
        CHECK(same_samples(picture(ungrouped), opaque));
        CHECK_FALSE(ungrouped.layer(inside).mask_enabled());
        CHECK(document.merge_group(group) == group);
        CHECK(same_samples(picture(document), before));
        REQUIRE(document.layer(group).mask() != nullptr);
        CHECK_FALSE(document.layer(group).mask_enabled());
    }
    SECTION("flatten_image drops the masks that are off, also of a single layer") {
        Stack stack;
        Document& document = stack.document;
        for (const LayerId id : stack.masked()) {
            document.set_layer_mask_enabled(id, false);
        }
        const Image before = picture(document);
        const LayerId flat = document.flatten_image();
        CHECK(same_samples(picture(document), before));
        CHECK(document.layer(flat).mask() == nullptr);
        CHECK(document.layer(flat).mask_enabled());

        Document single(varied_image(width, height, 3, 104));
        const LayerId only = single.layer_at(0).id();
        single.set_layer_mask(only, weight_image(width, height, 105));
        single.set_layer_mask_enabled(only, false);
        const Image shown = picture(single);
        const auto pixels = single.layer(only).pixels();
        const std::size_t steps = single.history().size();
        CHECK(single.flatten_image() == only);
        CHECK(single.history().size() == steps + 1);
        CHECK(single.layer(only).mask() == nullptr);
        CHECK(single.layer(only).pixels() == pixels);
        CHECK(same_samples(picture(single), shown));
        // Undone, the mask comes back as it was left: off.
        single.undo();
        CHECK_FALSE(single.layer(only).mask_enabled());
        CHECK(same_samples(picture(single), shown));
    }
}

TEST_CASE("a copy of a layer takes the switch of its mask", "[document][mask_switch]") {
    Stack stack;
    Document& document = stack.document;
    document.set_layer_mask_enabled(stack.inside, false);
    document.set_layer_mask_enabled(stack.base, false);
    const LayerId group_copy = document.duplicate_layer(stack.glow);
    const std::vector<LayerId> in_copy = document.children(group_copy);
    REQUIRE(in_copy.size() == 1);
    CHECK_FALSE(document.layer(in_copy.front()).mask_enabled());
    CHECK(document.layer(group_copy).mask_enabled());
    const LayerId base_copy = document.duplicate_layer(stack.base);
    CHECK_FALSE(document.layer(base_copy).mask_enabled());
    CHECK(document.layer(base_copy).mask() == document.layer(stack.base).mask());
    picture(document);
    // The copy switches on its own.
    document.set_layer_mask_enabled(base_copy, true);
    CHECK_FALSE(document.layer(stack.base).mask_enabled());
    picture(document);
}

TEST_CASE("the mask switch keeps its rules while the history keeps states on disk or "
          "recomputes them",
          "[document][mask_switch][storage]") {
    const std::size_t bytes = width * height * 3 * sizeof(float);
    const auto settings = [](std::size_t memory, std::filesystem::path directory,
                             double recompute_limit) {
        HistorySettings result;
        result.memory_budget = memory;
        result.directory = std::move(directory);
        result.recompute_limit = recompute_limit;
        return result;
    };
    struct Tier {
        std::string name;
        HistorySettings settings;
    };
    const std::vector<Tier> tiers{
        {"memory", settings(1000 * bytes, {}, 1e9)},
        {"recomputed",
         settings(0, starbench::test::fresh_directory("mask-switch-recomputed"), 1e9)},
        {"disk", settings(0, starbench::test::fresh_directory("mask-switch-disk"), 0.0)},
    };
    for (const Tier& tier : tiers) {
        CAPTURE(tier.name);
        const HistoryStorage storage(tier.settings);
        Document document(varied_image(width, height, 3, 110), storage);
        Expected expected(document);
        const LayerId bottom = document.layer_at(0).id();
        const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 111), "Top", 1);
        expected.recorded(document);
        document.set_layer_mask(top, weight_image(width, height, 112));
        expected.recorded(document);
        for (int i = 0; i < 5; ++i) {
            document.apply(process("midtone_stretch"), stretch(0.25 + 0.05 * i), pixels_of(bottom));
            expected.recorded(document);
            if (i % 2 == 1) {
                document.set_layer_mask_enabled(top, !document.layer(top).mask_enabled());
                expected.looked(document);
            }
        }
        storage.wait_until_idle();
        if (tier.name == "disk") {
            CHECK(document.state_info(3).location == StateLocation::disk);
        }
        const std::size_t end = document.history_position();
        while (document.history_position() > 0) {
            storage.wait_until_idle();
            document.undo();
            CAPTURE(document.history_position());
            CHECK(same_state(snapshot(document), expected.state(document.history_position())));
            picture(document);
            if (document.history_position() % 2 == 0 && document.contains(top) &&
                document.layer(top).mask()) {
                document.set_layer_mask_enabled(top, !document.layer(top).mask_enabled());
                expected.looked(document);
            }
        }
        while (document.history_position() < end) {
            storage.wait_until_idle();
            document.redo();
            CAPTURE(document.history_position());
            CHECK(same_state(snapshot(document), expected.state(document.history_position())));
            picture(document);
        }
        document.set_layer_mask_enabled(top, false);
        expected.looked(document);
        for (std::size_t position = 0; position <= end; ++position) {
            CAPTURE(position);
            storage.wait_until_idle();
            Document direct = document;
            direct.move_to(position);
            CHECK(same_state(snapshot(direct), expected.state(position)));
            picture(direct);
        }
    }
}

TEST_CASE("a mask that is off is painted on, filled, processed and transformed as a mask",
          "[document][mask_switch][paint]") {
    Document document(varied_image(width, height, 3, 120));
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 121), "Top", 1);
    document.set_layer_mask(top, weight_image(width, height, 122));
    document.set_layer_mask_enabled(top, false);
    const Image unmasked = picture(document);
    const auto unchanged_picture = [&] {
        CHECK_FALSE(document.layer(top).mask_enabled());
        CHECK(same_samples(picture(document), unmasked));
    };
    const auto last_on_mask = [&](StepKind kind) {
        CHECK(document.history().back().kind == kind);
        CHECK(document.history().back().target == mask_of(top));
    };

    const Image painted_before = *document.layer(top).mask();
    const std::vector<double> grey{0.0};
    CHECK(document.paint_stroke(stroke_through(4.0), grey, mask_of(top)));
    last_on_mask(StepKind::paint);
    CHECK_FALSE(identical(*document.layer(top).mask(), painted_before));
    unchanged_picture();

    const std::vector<double> from{0.0};
    const std::vector<double> to{1.0};
    CHECK(document.paint_gradient(Gradient{.shape = GradientShape::linear,
                                           .start = {0.0, 0.0},
                                           .end = {12.0, 0.0},
                                           .smooth = false,
                                           .opacity = 0.5},
                                  from, to, mask_of(top)));
    last_on_mask(StepKind::gradient);
    unchanged_picture();

    const std::vector<double> half{0.5};
    CHECK(document.fill(half, 0.5, mask_of(top)));
    last_on_mask(StepKind::fill);
    unchanged_picture();

    document.apply(process("invert"), process("invert").default_parameters(), mask_of(top));
    last_on_mask(StepKind::process);
    unchanged_picture();

    // Erasing on the mask itself paints 0 into it, as on any mask.
    CHECK(document.erase_stroke(stroke_through(6.0), mask_of(top)));
    last_on_mask(StepKind::paint);
    unchanged_picture();

    CHECK(document.transform_layer(top, LayerTransform::translation(2.0, 1.0)));
    CHECK(document.history().back().kind == StepKind::transform_layer);
    CHECK_FALSE(document.layer(top).mask_enabled());
    const Image transformed = picture(document);
    CHECK(same_samples(transformed, picture_without_mask(document, top)));

    // Switched on, the mask with all that weighs the layer.
    document.set_layer_mask_enabled(top, true);
    CHECK_FALSE(same_samples(picture(document), transformed));
}

TEST_CASE("the eraser refuses a layer whose mask is off", "[document][mask_switch][paint]") {
    Document document(varied_image(width, height, 3, 130));
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 131), "Top", 1);
    document.set_layer_mask(top, weight_image(width, height, 132));
    document.set_layer_mask_enabled(top, false);
    const DocumentSnapshot before = snapshot(document);
    CHECK_THROWS_MATCHES(document.erase_stroke(stroke_through(4.0), pixels_of(top)), DocumentError,
                         MessageMatches(ContainsSubstring("is switched off") &&
                                        ContainsSubstring("Switch the mask on first")));
    CHECK(same_state(snapshot(document), before));
    // On again, the stroke hides the layer through its mask.
    document.set_layer_mask_enabled(top, true);
    CHECK(document.erase_stroke(stroke_through(4.0), pixels_of(top)));
    CHECK(document.layer(top).mask_enabled());
    picture(document);
    // A layer without a mask gets one, switched on.
    const LayerId other = document.add_pixel_layer(varied_image(width, height, 3, 133), "Other", 2);
    CHECK(document.erase_stroke(stroke_through(4.0), pixels_of(other)));
    CHECK(document.layer(other).mask_enabled());
}
