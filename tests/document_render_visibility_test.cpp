// SPDX-License-Identifier: GPL-3.0-or-later

// The render cache when layers are shown and hidden: a layer shown again finds the composites it
// had, a change below a hidden layer or of the hidden layer itself is computed once, units,
// groups, opacity 0, undo and redo, the cache limit and copies of the document. Every composite
// is compared bit for bit with a render without cache and with the plain reference flattening.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <random>
#include <vector>

using starbench::BlendMode;
using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_composite;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 12;
constexpr std::size_t height = 8;
constexpr std::size_t image_bytes = width * height * 3 * sizeof(float);

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// The composite, compared bit for bit with a render of a copy without cache and with the plain
/// reference flattening (both of which run the processes as well). before_render is called
/// right before the document renders, after_render right after.
std::shared_ptr<const Image> checked_render(Document& document,
                                            const std::function<void()>& before_render = {},
                                            const std::function<void()>& after_render = {}) {
    if (before_render) {
        before_render();
    }
    const std::shared_ptr<const Image> result = document.render();
    if (after_render) {
        after_render();
    }
    const starbench::RenderStatistics statistics = document.last_render_statistics();
    Document fresh = document;
    fresh.drop_render_cache();
    CHECK(same_samples(*result, *fresh.render()));
    CHECK(same_samples(*result, reference_composite(document)));
    CHECK(document.last_render_statistics().computed_layers == statistics.computed_layers);
    return result;
}

/// checked_render, and the number of layers the render computed.
std::shared_ptr<const Image> render_computing(Document& document, std::size_t computed) {
    std::shared_ptr<const Image> result = checked_render(document);
    CHECK(document.last_render_statistics().computed_layers == computed);
    return result;
}

using Runs = std::vector<std::size_t>;

/// From the bottom: Image, A, B, C, three adjustment layers with processes of their own.
struct ThreeAdjustments {
    OffsetProcess a_process{"test_render_visibility_a"};
    OffsetProcess b_process{"test_render_visibility_b"};
    OffsetProcess c_process{"test_render_visibility_c"};
    Document document{varied_image(width, height, 3, 1)};
    LayerId a = document.add_adjustment_layer(a_process, a_process.with_offset(0.125), "A", 1);
    LayerId b = document.add_adjustment_layer(b_process, b_process.with_offset(0.25), "B", 2);
    LayerId c = document.add_adjustment_layer(c_process, c_process.with_offset(-0.0625), "C", 3);

    /// render_computing, with the runs of the three processes during the render in last_runs.
    std::shared_ptr<const Image> render(std::size_t computed) {
        Runs before;
        const auto count = [this] {
            return Runs{a_process.runs(), b_process.runs(), c_process.runs()};
        };
        std::shared_ptr<const Image> result = checked_render(
            document, [&] { before = count(); },
            [&] {
                const Runs after = count();
                last_runs = Runs{after[0] - before[0], after[1] - before[1], after[2] - before[2]};
            });
        CHECK(document.last_render_statistics().computed_layers == computed);
        return result;
    }
    Runs last_runs;
};

} // namespace

TEST_CASE("hiding and showing the top adjustment layer computes nothing",
          "[document][render][visibility]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    const auto shown = stack.render(3);
    CHECK(stack.last_runs == Runs{1, 1, 1});

    document.set_layer_visible(stack.c, false);
    const auto hidden = render_computing(document, 0);
    CHECK_FALSE(same_samples(*hidden, *shown));
    // The composite of C is kept while C is hidden.
    CHECK(document.render_cache_memory() == 3 * image_bytes);

    document.set_layer_visible(stack.c, true);
    CHECK(render_computing(document, 0) == shown);
    document.set_layer_visible(stack.c, false);
    CHECK(render_computing(document, 0) == hidden);
    document.set_layer_visible(stack.c, true);
    CHECK(stack.render(0) == shown);
    CHECK(stack.last_runs == Runs{0, 0, 0});
}

TEST_CASE("hiding and showing an adjustment layer in the middle computes only those above it",
          "[document][render][visibility]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    const auto shown = render_computing(document, 3);

    document.set_layer_visible(stack.b, false);
    stack.render(1);
    CHECK(stack.last_runs == Runs{0, 0, 1});
    // A, C as it is now, and B kept for when it is shown again.
    CHECK(document.render_cache_memory() == 3 * image_bytes);

    document.set_layer_visible(stack.b, true);
    const auto again = stack.render(1);
    CHECK(stack.last_runs == Runs{0, 0, 1});
    CHECK(same_samples(*again, *shown));
}

TEST_CASE("a change below a hidden layer is computed once and drops its kept composite",
          "[document][render][visibility]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    render_computing(document, 3);
    document.set_layer_visible(stack.c, false);
    render_computing(document, 0);

    document.set_adjustment_parameters(stack.a, stack.a_process.with_offset(0.5));
    stack.render(2);
    CHECK(stack.last_runs == Runs{1, 1, 0});
    // The composite of C was computed from the old A: it is gone, not kept.
    CHECK(document.render_cache_memory() == 2 * image_bytes);

    document.set_layer_visible(stack.c, true);
    stack.render(1);
    CHECK(stack.last_runs == Runs{0, 0, 1});
    render_computing(document, 0);
}

TEST_CASE("a hidden layer whose mask, parameters, blend mode or opacity change is computed again",
          "[document][render][visibility]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    render_computing(document, 3);
    const int change = GENERATE(0, 1, 2, 3);
    document.set_layer_visible(stack.b, false);
    render_computing(document, 1);

    switch (change) {
    case 0:
        document.set_layer_mask(stack.b, weight_image(width, height, 5));
        break;
    case 1:
        document.set_adjustment_parameters(stack.b, stack.b_process.with_offset(0.375));
        break;
    case 2:
        document.set_layer_blend_mode(stack.b, BlendMode::screen);
        break;
    default:
        document.set_layer_opacity(stack.b, 0.5);
        break;
    }
    // Hidden, it changes nothing: nothing is computed, and its kept composite is gone.
    render_computing(document, 0);
    CHECK(document.render_cache_memory() == 2 * image_bytes);

    document.set_layer_visible(stack.b, true);
    stack.render(2);
    CHECK(stack.last_runs == Runs{0, 1, 1});
}

TEST_CASE("opacity 0 and back computes the layer again, with the right result",
          "[document][render][visibility]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    const auto shown = render_computing(document, 3);

    // The opacity is part of the layer, not its visibility: back at 1 it is a changed layer.
    document.set_layer_opacity(stack.b, 0.0);
    render_computing(document, 1);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    document.set_layer_opacity(stack.b, 1.0);
    const auto again = stack.render(2);
    CHECK(stack.last_runs == Runs{0, 1, 1});
    CHECK(same_samples(*again, *shown));
}

TEST_CASE("units: a clipped layer that becomes the top of its unit is not taken for what it was",
          "[document][render][visibility][clip]") {
    // A base with two clipped layers; hiding the upper one makes the lower one the top of the
    // unit, which mixes the content with what lies below the unit. Its chain of layers is the
    // same as before, so the role must be in the key.
    const OffsetProcess lower("test_render_visibility_lower");
    const OffsetProcess upper("test_render_visibility_upper");
    const bool pixel_base = GENERATE(true, false);
    Document document(varied_image(width, height, 3, 1));
    const LayerId base =
        pixel_base ? document.add_pixel_layer(varied_image(width, height, 3, 2), "Base", 1)
                   : document.add_adjustment_layer(lower, lower.with_offset(0.0625), "Base", 1);
    document.set_layer_opacity(base, 0.5);
    const LayerId first = document.add_adjustment_layer(lower, lower.with_offset(0.25), "Lower", 2);
    const LayerId second =
        document.add_adjustment_layer(upper, upper.with_offset(-0.125), "Upper", 3);
    document.set_layer_clipped(first, true);
    document.set_layer_clipped(second, true);
    const auto shown = render_computing(document, pixel_base ? 3 : 3);

    document.set_layer_visible(second, false);
    // The lower clipped layer, now the top, with the base's mixing.
    const auto hidden = render_computing(document, pixel_base ? 2 : 1);
    CHECK_FALSE(same_samples(*hidden, *shown));

    // Shown again: the top's composite was kept.
    document.set_layer_visible(second, true);
    CHECK(render_computing(document, 0) == shown);
    document.set_layer_visible(second, false);
    render_computing(document, pixel_base ? 2 : 1);
}

TEST_CASE("units: hiding and showing the clipped layer or its base",
          "[document][render][visibility][clip]") {
    const OffsetProcess clipped_process("test_render_visibility_clipped");
    const OffsetProcess base_process("test_render_visibility_base");
    const bool pixel_base = GENERATE(true, false);
    Document document(varied_image(width, height, 3, 1));
    const LayerId base =
        pixel_base ? document.add_pixel_layer(varied_image(width, height, 3, 2), "Base", 1)
                   : document.add_adjustment_layer(base_process, base_process.with_offset(0.125),
                                                   "Base", 1);
    document.set_layer_opacity(base, 0.75);
    const LayerId clipped = document.add_adjustment_layer(
        clipped_process, clipped_process.with_offset(0.25), "Clipped", 2);
    document.set_layer_clipped(clipped, true);
    const auto shown = render_computing(document, 2);

    // Without its clipped layer the base acts alone, a composite not computed before.
    document.set_layer_visible(clipped, false);
    const auto alone = render_computing(document, 1);
    document.set_layer_visible(clipped, true);
    CHECK(render_computing(document, 0) == shown);

    // Hiding the base leaves out its unit; shown again, the unit's composite is there.
    document.set_layer_visible(base, false);
    render_computing(document, 0);
    document.set_layer_visible(base, true);
    CHECK(render_computing(document, 0) == shown);
    static_cast<void>(alone);
}

TEST_CASE("hiding and showing a group computes only what lies above it",
          "[document][render][visibility][group]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    // A and B in a group, C above it.
    const LayerId group = document.group_layer(stack.a, "Group");
    document.move_layer(stack.b, group, 1);
    const bool mixing = GENERATE(false, true);
    if (mixing) {
        document.set_layer_opacity(group, 0.5);
    }
    const auto shown = render_computing(document, mixing ? 4 : 3);

    document.set_layer_visible(group, false);
    stack.render(1);
    CHECK(stack.last_runs == Runs{0, 0, 1});
    document.set_layer_visible(group, true);
    const auto again = stack.render(1);
    CHECK(stack.last_runs == Runs{0, 0, 1});
    CHECK(same_samples(*again, *shown));

    // The top layer of the group, and the group with C hidden.
    document.set_layer_visible(stack.c, false);
    const auto without_c = render_computing(document, 0);
    document.set_layer_visible(group, false);
    render_computing(document, 0);
    document.set_layer_visible(group, true);
    CHECK(stack.render(0) == without_c);
    CHECK(stack.last_runs == Runs{0, 0, 0});
}

TEST_CASE("undo and redo while a layer is hidden keep its composite where it stays valid",
          "[document][render][visibility][history]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    const auto shown = render_computing(document, 3);
    document.set_layer_visible(stack.c, false);
    render_computing(document, 0);

    // A step above the hidden layer and its undo leave C's composite valid.
    const OffsetProcess top_process("test_render_visibility_top");
    const LayerId top =
        document.add_adjustment_layer(top_process, top_process.with_offset(0.5), "Top", 4);
    render_computing(document, 1);
    document.undo();
    render_computing(document, 0);
    document.set_layer_visible(stack.c, true);
    CHECK(render_computing(document, 0) == shown);
    // Redo brings the layer back above C, which stays shown.
    document.redo();
    CHECK(document.layer(stack.c).visible());
    render_computing(document, 1);
    document.undo();
    CHECK(render_computing(document, 0) == shown);

    // A step on the hidden layer, undone and redone while it is hidden.
    document.set_layer_visible(stack.c, false);
    render_computing(document, 0);
    document.set_adjustment_parameters(stack.c, stack.c_process.with_offset(0.25));
    render_computing(document, 0);
    document.undo();
    render_computing(document, 0);
    document.set_layer_visible(stack.c, true);
    // C's composite was dropped when its parameters changed.
    CHECK(same_samples(*render_computing(document, 1), *shown));
    document.set_layer_visible(stack.c, false);
    render_computing(document, 0);
    document.redo();
    document.set_layer_visible(stack.c, true);
    render_computing(document, 1);
    document.set_layer_visible(stack.c, false);
    render_computing(document, 0);
    document.undo();
    render_computing(document, 0);
    document.set_layer_visible(stack.c, true);
    render_computing(document, 1);
    static_cast<void>(top);
}

TEST_CASE("the cache limit gives up kept composites of hidden layers first",
          "[document][render][visibility]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    document.set_render_cache_limit(3 * image_bytes);
    render_computing(document, 3);
    document.set_active_layer(stack.c);

    // Within the limit: C is kept while hidden.
    document.set_layer_visible(stack.c, false);
    render_computing(document, 0);
    CHECK(document.render_cache_memory() == 3 * image_bytes);

    // Two images: C's kept composite goes first, A and B (the final composite) stay.
    document.set_render_cache_limit(2 * image_bytes);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    render_computing(document, 0);
    document.set_layer_visible(stack.c, true);
    render_computing(document, 1);
    CHECK(document.render_cache_memory() == 2 * image_bytes);

    // That trimmed A, which lies below B, the input of the active layer C. Hiding B in the
    // middle computes A and C; then B's kept composite goes, and A and C stay.
    document.set_layer_visible(stack.b, false);
    render_computing(document, 2);
    CHECK(document.render_cache_memory() == 2 * image_bytes);
    document.set_layer_visible(stack.c, false);
    render_computing(document, 0);
}

TEST_CASE("a copy of the document keeps the composites of hidden layers on its own",
          "[document][render][visibility]") {
    ThreeAdjustments stack;
    Document& document = stack.document;
    const auto shown = render_computing(document, 3);
    document.set_layer_visible(stack.c, false);
    const auto hidden = render_computing(document, 0);

    Document copy = document;
    copy.set_layer_visible(stack.c, true);
    CHECK(render_computing(copy, 0) == shown);
    CHECK(render_computing(document, 0) == hidden);
    copy.set_adjustment_parameters(stack.b, stack.b_process.with_offset(0.75));
    render_computing(copy, 2);
    document.set_layer_visible(stack.c, true);
    CHECK(render_computing(document, 0) == shown);
}

TEST_CASE("random stacks with groups and units give the right composite while layers are shown "
          "and hidden",
          "[document][render][visibility]") {
    const OffsetProcess offset("test_render_visibility_random");
    const Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    const unsigned seed = GENERATE(range(1U, 41U));
    std::mt19937 generator(seed);
    const auto chance = [&](int percent) {
        return std::uniform_int_distribution<int>(0, 99)(generator) < percent;
    };
    const auto pick = [&](std::size_t count) {
        return std::uniform_int_distribution<std::size_t>(0, count - 1)(generator);
    };
    Document document(varied_image(width, height, 3, seed));
    const std::size_t count = 3 + pick(5);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t position = 1 + pick(document.layer_count());
        LayerId id{};
        if (chance(35)) {
            id = document.add_pixel_layer(
                varied_image(width, height, 3, seed * 17U + static_cast<unsigned>(i)), "Pixel",
                position);
        } else if (chance(50)) {
            ParameterSet parameters = stretch->default_parameters();
            parameters.set("midtone", 0.3);
            id = document.add_adjustment_layer(*stretch, parameters, "Stretch", position);
        } else {
            id = document.add_adjustment_layer(offset, offset.with_offset(0.125), "Offset",
                                               position);
        }
        if (chance(40)) {
            document.set_layer_opacity(id, chance(50) ? 0.5 : 0.75);
        }
        if (chance(40) && !document.clip_problem(id)) {
            document.set_layer_clipped(id, true);
        }
        if (chance(20)) {
            const LayerId group = document.group_layer(id, "Group");
            if (chance(50)) {
                document.set_layer_opacity(group, 0.5);
            }
        }
    }

    for (int operation = 0; operation < 30; ++operation) {
        const std::vector<LayerId> ids = document.layer_ids();
        const LayerId id = ids[pick(ids.size())];
        const int what = std::uniform_int_distribution<int>(0, 9)(generator);
        if (what < 6) {
            // Shown or hidden, and back: the composite is as it was.
            const auto before = checked_render(document);
            const bool visible = document.layer(id).visible();
            document.set_layer_visible(id, !visible);
            checked_render(document);
            if (chance(50)) {
                document.set_layer_visible(id, visible);
                CHECK(same_samples(*checked_render(document), *before));
            }
        } else if (what == 6) {
            document.set_layer_opacity(id, chance(30) ? 0.0 : 0.5);
        } else if (what == 7 && document.layer(id).kind() == LayerKind::adjustment &&
                   document.layer(id).process() == &offset) {
            document.set_adjustment_parameters(id, offset.with_offset(0.0625 * operation));
        } else if (what == 8 && document.history_position() > 0) {
            document.undo();
        } else if (document.history_position() < document.history().size()) {
            document.redo();
        }
        checked_render(document);
    }
}
