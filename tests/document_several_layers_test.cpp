// SPDX-License-Identifier: GPL-3.0-or-later

// Removing, duplicating, grouping and merging several layers in one step: what the named layers
// bring along, where copies and groups go, which clipped layers are released, which merges keep
// the picture and which are refused, one step each that undo and redo take back exactly; and
// stacks made at random, on which every one of these steps keeps the rules of the stack.

#include "document_test_support.h"
#include "test_random.h"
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
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::BlendMode;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::Layer;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::NewPixelLayer;
using starbench::ProcessCancelled;
using starbench::StateLocation;
using starbench::StepKind;
using starbench::test::DocumentSnapshot;
using starbench::test::identical;
using starbench::test::OffsetProcess;
using starbench::test::reference_composite;
using starbench::test::same_state;
using starbench::test::snapshot;
using starbench::test::TestRandom;
using starbench::test::varied_image;
using starbench::test::weight_image;

namespace {

constexpr std::size_t width = 9;
constexpr std::size_t height = 7;

using Ids = std::vector<LayerId>;

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// Equal as numbers, NaN to NaN: the renderer leaves out a group in which nothing shows, while
/// reference_composite mixes what lies below with itself, which turns -0 into 0 at a weight
/// between 0 and 1.
bool same_numbers(const Image& a, const Image& b) {
    return std::ranges::equal(a.samples(), b.samples(), [](float x, float y) {
        return x == y || (std::isnan(x) && std::isnan(y));
    });
}

/// Equal within the rounding of a merge by weights, where the samples are finite.
bool nearly_same(const Image& a, const Image& b) {
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        const double x = static_cast<double>(a.samples()[i]);
        const double y = static_cast<double>(b.samples()[i]);
        if (std::isfinite(x) && !(std::abs(x - y) <= 1e-4 * (1.0 + std::abs(x)))) {
            return false;
        }
    }
    return true;
}

Image picture(Document& document) { return *document.render(); }

/// The names of the stack from the bottom; a layer in a group with the group's name in front, a
/// clipped one with an arrow.
std::vector<std::string> stack(const Document& document) {
    std::vector<std::string> names;
    for (const LayerId id : document.layer_ids()) {
        const Layer& layer = document.layer(id);
        std::string name = layer.clipped() ? "^" + layer.name() : layer.name();
        if (layer.parent() != LayerId{}) {
            name = document.layer(layer.parent()).name() + "/" + name;
        }
        names.push_back(name);
    }
    return names;
}
using Stack = std::vector<std::string>;

/// The rules every stack keeps: identifiers of their own, every clipped layer on a base, and
/// everything in a group directly below its entry, without gaps.
void check_rules(const Document& document) {
    const Ids ids = document.layer_ids();
    std::set<LayerId> seen(ids.begin(), ids.end());
    CHECK(seen.size() == ids.size());
    CHECK(seen.contains(document.active_layer()));
    const auto lies_in = [&document](LayerId layer, LayerId group) {
        for (LayerId at = document.layer(layer).parent(); at != LayerId{};
             at = document.layer(at).parent()) {
            if (at == group) {
                return true;
            }
        }
        return false;
    };
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const Layer& layer = document.layer(ids[i]);
        if (layer.clipped()) {
            CHECK(document.clip_base(ids[i]).has_value());
        }
        if (layer.parent() != LayerId{}) {
            CHECK(document.layer(layer.parent()).kind() == LayerKind::group);
        }
        if (layer.kind() == LayerKind::group) {
            std::size_t inside = 0;
            for (const LayerId other : ids) {
                inside += lies_in(other, ids[i]) ? 1U : 0U;
            }
            std::size_t directly_below = 0;
            while (directly_below < i && lies_in(ids[i - directly_below - 1], ids[i])) {
                ++directly_below;
            }
            CHECK(inside == directly_below);
        }
    }
}

/// One step was recorded, and undo and redo take it back and forth exactly. A merge may give a
/// layer whose mask was switched off a new mask, which is on; undo leaves the switch there, as
/// the top of starbench/document.h says of every step.
void check_one_step(Document& document, const DocumentSnapshot& before, std::size_t position,
                    StepKind kind) {
    REQUIRE(document.history_position() == position + 1);
    CHECK(document.history().back().kind == kind);
    check_rules(document);
    const DocumentSnapshot after = snapshot(document);
    const Image shown = picture(document);
    CHECK(same_numbers(shown, reference_composite(document)));
    DocumentSnapshot expected = before;
    for (auto& layer : expected.layers) {
        layer.mask_enabled = layer.mask_enabled || (document.contains(layer.id) &&
                                                    document.layer(layer.id).mask() != nullptr &&
                                                    document.layer(layer.id).mask_enabled());
    }
    document.undo();
    CHECK(same_state(snapshot(document), expected));
    document.redo();
    CHECK(same_state(snapshot(document), after));
    CHECK(same_samples(picture(document), shown));
}

/// A document with a bottom layer "Image" and functions that add layers on top of the stack.
struct Stacked {
    OffsetProcess offset;
    Document document{varied_image(width, height, 3, 1)};
    LayerId image = document.active_layer();
    unsigned seed = 2;

    Stacked() { document.rename_layer(image, "Image"); }

    LayerId pixels(const std::string& name, bool clipped = false, double opacity = 1.0,
                   BlendMode mode = BlendMode::normal) {
        return document.add_pixel_layer(
            varied_image(width, height, 3, seed++), name, document.layer_count(),
            NewPixelLayer{
                .blend_mode = mode, .opacity = opacity, .source = {}, .clipped = clipped});
    }
    LayerId adjustment(const std::string& name, bool clipped = false) {
        return document.add_adjustment_layer(offset, offset.with_offset(0.125), name,
                                             document.layer_count(), clipped);
    }
    void mask(LayerId layer) {
        document.set_layer_mask(layer, weight_image(width, height, seed++));
    }

    /// Merging keeps the picture, into the layer, in one step.
    void check_merge(const Ids& ids, LayerId into, bool exact = true) {
        REQUIRE(document.merge_layers_problem(ids) == std::nullopt);
        const DocumentSnapshot before = snapshot(document);
        const std::size_t position = document.history_position();
        const Image shown = picture(document);
        CHECK(document.merge_layers(ids) == into);
        CHECK(document.active_layer() == into);
        CHECK_FALSE(document.mask_selected());
        CHECK(document.history().back().target->layer == into);
        const Image merged = picture(document);
        CHECK((exact ? same_samples(merged, shown) : nearly_same(shown, merged)));
        check_one_step(document, before, position, StepKind::merge_down);
    }

    /// Merging is refused with a reason that holds the words, and changes nothing.
    void check_refused(const Ids& ids, const std::string& words) {
        const DocumentSnapshot before = snapshot(document);
        const std::size_t position = document.history_position();
        const std::optional<std::string> problem = document.merge_layers_problem(ids);
        REQUIRE(problem.has_value());
        CHECK_THAT(*problem, ContainsSubstring(words));
        CHECK_THROWS_MATCHES(document.merge_layers(ids), DocumentError,
                             MessageMatches(ContainsSubstring(words)));
        CHECK(document.history_position() == position);
        CHECK(same_state(snapshot(document), before));
    }
};

} // namespace

TEST_CASE("several layers are named in any order, and what one brings counts once",
          "[document][several]") {
    Stacked s;
    Document& d = s.document;
    const LayerId stars = s.pixels("Stars", false, 0.5);
    const LayerId curves = s.adjustment("Curves", true);
    const LayerId glow = s.pixels("Glow", false, 0.5);

    SECTION("one entry is the step of the function for one layer") {
        Document single = d;
        const Ids copies = d.duplicate_layers(Ids{stars, stars});
        // The copies of both the base and its clipped layer, and the base's is active.
        REQUIRE(copies.size() == 2);
        CHECK(copies[0] == single.duplicate_layer(stars));
        CHECK(d.active_layer() == copies[0]);
        CHECK(d.layer(copies[1]).name() == "Curves");
        CHECK(d.clip_base(copies[1]) == copies[0]);
        CHECK(same_state(snapshot(d), snapshot(single)));
        CHECK(d.history().back().description == single.history().back().description);
        CHECK(d.group_layers(Ids{glow}, "Group") == single.group_layer(glow, "Group"));
        CHECK(same_state(snapshot(d), snapshot(single)));
        d.remove_layers(Ids{stars});
        single.remove_layer(stars);
        CHECK(same_state(snapshot(d), snapshot(single)));
    }

    SECTION("unknown layers and none at all are mistakes") {
        const DocumentSnapshot before = snapshot(d);
        const LayerId unknown{999};
        CHECK_THROWS_AS(d.remove_layers(Ids{stars, unknown}), DocumentError);
        CHECK_THROWS_AS(d.duplicate_layers(Ids{unknown, glow}), DocumentError);
        CHECK_THROWS_AS(d.group_layers(Ids{}, "Group"), DocumentError);
        CHECK_THROWS_AS(d.merge_layers(Ids{}), DocumentError);
        CHECK_THROWS_AS(d.merge_layers_problem(Ids{stars, unknown}), DocumentError);
        CHECK_THROWS_AS(d.merge_layers_problem(Ids{}), DocumentError);
        CHECK(same_state(snapshot(d), before));
    }

    SECTION("the description names the entries, of many only the first") {
        d.duplicate_layers(Ids{glow, s.image, stars, curves});
        CHECK(d.history().back().description ==
              "Duplicate the layers 'Image', 'Stars' and 'Glow' and the layers clipped to them");
        d.undo();
        const LayerId group = d.group_layers(Ids{s.image, stars}, "Both");
        CHECK(
            d.history().back().description ==
            "Put the layers 'Image' and 'Stars' and the layers clipped to them into the new group "
            "'Both'");
        d.remove_layers(Ids{group, curves});
        CHECK(d.history().back().description == "Remove the group 'Both'");
    }

    SECTION("with groups among them, and more than four") {
        const LayerId group = d.group_layer(glow, "Group");
        d.duplicate_layers(Ids{stars, group, glow});
        CHECK(d.history().back().description ==
              "Duplicate the layers and groups 'Stars' and 'Group' and the layers clipped to them");
        d.undo();
        const LayerId b = s.pixels("B");
        const LayerId c = s.pixels("C");
        const LayerId e = s.pixels("E");
        d.remove_layers(Ids{stars, group, b, c, e});
        CHECK(d.history().back().description ==
              "Remove the layers and groups 'Stars', 'Group', 'B' and 2 more");
    }
}

TEST_CASE("removing several layers is one step", "[document][several]") {
    Stacked s;
    Document& d = s.document;
    const LayerId stars = s.pixels("Stars", false, 0.5);
    const LayerId glow = s.pixels("Glow", false, 0.5);
    const LayerId curves = s.adjustment("Curves", true);
    const LayerId dust = s.pixels("Dust", false, 0.5);
    const LayerId group = d.group_layer(dust, "Group");

    SECTION("the next entry below that stays becomes active") {
        d.set_active_layer(dust);
        const DocumentSnapshot before = snapshot(d);
        const std::size_t position = d.history_position();
        d.remove_layers(Ids{group, curves});
        CHECK(stack(d) == Stack{"Image", "Stars", "Glow"});
        CHECK(d.active_layer() == glow);
        check_one_step(d, before, position, StepKind::remove_layer);
        CHECK(d.history().back().target->layer == group);
    }

    SECTION("past other removed ones, and to the new bottom layer") {
        d.set_active_layer(glow);
        d.remove_layers(Ids{stars, glow});
        // The layer clipped to a removed base clips to the next one below.
        CHECK(stack(d) == Stack{"Image", "^Curves", "Group/Dust", "Group"});
        CHECK(d.active_layer() == s.image);
        d.undo();
        d.set_active_layer(stars);
        d.remove_layers(Ids{s.image, stars});
        CHECK(stack(d) == Stack{"Glow", "^Curves", "Group/Dust", "Group"});
        CHECK(d.active_layer() == glow);
    }

    SECTION("an active layer that stays stays active, with its mask selected") {
        s.mask(stars);
        d.set_active_layer(stars, true);
        d.remove_layers(Ids{glow, group});
        CHECK(d.active_layer() == stars);
        CHECK(d.mask_selected());
    }

    SECTION("a pixel layer has to stay") {
        const DocumentSnapshot before = snapshot(d);
        CHECK_THROWS_MATCHES(d.remove_layers(Ids{s.image, stars, glow, group}), DocumentError,
                             MessageMatches(ContainsSubstring("every pixel layer would go")));
        CHECK(same_state(snapshot(d), before));
    }
}

TEST_CASE("copies of several layers lie together above the topmost of them",
          "[document][several]") {
    Stacked s;
    Document& d = s.document;

    SECTION("above the unit of the topmost layer, with what they bring") {
        const LayerId nebula = s.pixels("Nebula", false, 0.5);
        const LayerId stars = s.pixels("Stars", false, 0.5, BlendMode::screen);
        s.mask(stars);
        s.adjustment("Curves", true);
        s.pixels("Top", false, 0.5);
        const DocumentSnapshot before = snapshot(d);
        const std::size_t position = d.history_position();
        const Ids copies = d.duplicate_layers(Ids{stars, s.image});
        CHECK(stack(d) == Stack{"Image", "Nebula", "Stars", "^Curves", "Image copy", "Stars copy",
                                "^Curves", "Top"});
        // The copy of the clipped layer is told too: removing all of them leaves nothing behind.
        REQUIRE(copies.size() == 3);
        CHECK(d.layer(copies[0]).name() == "Image copy");
        CHECK(d.layer(copies[1]).name() == "Stars copy");
        CHECK(d.layer(copies[2]).name() == "Curves");
        CHECK(d.active_layer() == copies[1]);
        CHECK(d.layer(copies[1]).blend_mode() == BlendMode::screen);
        // No image is copied.
        CHECK(d.layer(copies[1]).pixels() == d.layer(stars).pixels());
        CHECK(d.layer(copies[1]).mask() == d.layer(stars).mask());
        CHECK(d.layer(nebula).name() == "Nebula");
        check_one_step(d, before, position, StepKind::duplicate_layer);
        CHECK(d.history().back().target->layer == copies[1]);

        // The case the command is for: the copies become one layer. The stars' clipped layer
        // goes with them, and what lies below does not matter, since the image's copy covers it.
        s.check_merge(Ids{copies[0], copies[1]}, copies[0]);
        CHECK(d.history().back().description ==
              "Merge the layer 'Stars copy' down into 'Image copy', with the layers clipped to "
              "them");
        CHECK(stack(d) == Stack{"Image", "Nebula", "Stars", "^Curves", "Image copy", "Top"});
    }

    SECTION("a clipped layer without its base is not clipped to another copy") {
        const LayerId stars = s.pixels("Stars", false, 0.5);
        const LayerId curves = s.adjustment("Curves", true);
        s.adjustment("Levels", true);
        const Ids copies = d.duplicate_layers(Ids{curves, s.image});
        CHECK(stack(d) ==
              Stack{"Image", "Stars", "^Curves", "^Levels", "Image copy", "Curves copy"});
        CHECK(d.active_layer() == copies[1]);
        CHECK(d.clip_base(curves) == stars);
    }

    SECTION("layers of one unit stay in it") {
        const LayerId stars = s.pixels("Stars", false, 0.5);
        const LayerId curves = s.adjustment("Curves", true);
        const LayerId tint = s.pixels("Tint", true, 0.5);
        s.adjustment("Levels", true);
        const Ids copies = d.duplicate_layers(Ids{curves, tint});
        CHECK(stack(d) ==
              Stack{"Image", "Stars", "^Curves", "^Tint", "^Curves copy", "^Tint copy", "^Levels"});
        CHECK(d.clip_base(copies[0]) == stars);
    }

    SECTION("the copies of all that were named are returned, in groups too") {
        const LayerId a = s.pixels("A", false, 0.5);
        const LayerId b = s.pixels("B", false, 0.5);
        const LayerId group = d.group_layers(Ids{a, b}, "Group");
        for (const Ids& ids : {Ids{group, b}, Ids{group, b, s.image}}) {
            const Ids copies = d.duplicate_layers(ids);
            REQUIRE(copies.size() == ids.size());
            CHECK(d.active_layer() == copies.back());
            CHECK(d.layer(copies.back()).name() == "Group copy");
            CHECK(d.layer(copies[copies.size() - 2]).name() == "B");
            CHECK(d.layer(copies[copies.size() - 2]).parent() == copies.back());
            d.undo();
        }
    }

    SECTION("groups, nested ones too, and layers of different groups") {
        const LayerId a = s.pixels("A", false, 0.5);
        const LayerId b = s.pixels("B", false, 0.5);
        const LayerId inner = d.group_layer(a, "Inner");
        const LayerId outer = d.group_layer(inner, "Outer");
        d.move_layer(b, outer, 1);
        REQUIRE(stack(d) == Stack{"Image", "Inner/A", "Outer/Inner", "Outer/B", "Outer"});
        d.duplicate_layers(Ids{inner, a, s.image});
        CHECK(stack(d) == Stack{"Image", "Inner/A", "Outer/Inner", "Outer/Image copy",
                                "Inner copy/A", "Outer/Inner copy", "Outer/B", "Outer"});
        check_rules(d);
        d.undo();
        d.duplicate_layers(Ids{outer, s.image});
        CHECK(stack(d) == Stack{"Image", "Inner/A", "Outer/Inner", "Outer/B", "Outer", "Image copy",
                                "Inner/A", "Outer copy/Inner", "Outer copy/B", "Outer copy"});
        check_rules(d);
    }

    SECTION("identifiers are not given again after undo") {
        const LayerId a = s.pixels("A");
        const Ids first = d.duplicate_layers(Ids{s.image, a});
        d.undo();
        const Ids second = d.duplicate_layers(Ids{s.image, a});
        CHECK(std::ranges::find(first, second[0]) == first.end());
        CHECK(std::ranges::find(first, second[1]) == first.end());
    }
}

TEST_CASE("several layers go into a new group at the place of the topmost", "[document][several]") {
    Stacked s;
    Document& d = s.document;

    SECTION("neighbours keep the picture exactly") {
        const LayerId nebula = s.pixels("Nebula", false, 0.5, BlendMode::multiply);
        const LayerId stars = s.pixels("Stars", false, 0.5, BlendMode::screen);
        s.adjustment("Curves", true);
        s.pixels("Top", false, 0.5);
        const DocumentSnapshot before = snapshot(d);
        const std::size_t position = d.history_position();
        const Image shown = picture(d);
        const LayerId group = d.group_layers(Ids{stars, nebula}, "Both");
        CHECK(stack(d) ==
              Stack{"Image", "Both/Nebula", "Both/Stars", "Both/^Curves", "Both", "Top"});
        CHECK(d.active_layer() == group);
        CHECK(same_samples(picture(d), shown));
        check_one_step(d, before, position, StepKind::group_layer);
        CHECK(d.history().back().target->layer == group);
    }

    SECTION("others are brought together, in their order") {
        const LayerId a = s.pixels("A", false, 0.5);
        s.pixels("B", false, 0.5);
        const LayerId c = s.pixels("C", false, 0.5);
        d.group_layers(Ids{c, a}, "Group");
        CHECK(stack(d) == Stack{"Image", "B", "Group/A", "Group/C", "Group"});
    }

    SECTION("a clipped layer without its base is released, and the rest of the unit stays") {
        const LayerId stars = s.pixels("Stars", false, 0.5);
        const LayerId curves = s.adjustment("Curves", true);
        const LayerId levels = s.adjustment("Levels", true);
        d.group_layers(Ids{s.image, curves}, "Group");
        CHECK(stack(d) == Stack{"Stars", "^Levels", "Group/Image", "Group/Curves", "Group"});
        CHECK(d.clip_base(levels) == stars);
        check_rules(d);
        d.undo();
        d.group_layers(Ids{curves, levels}, "Group");
        CHECK(stack(d) == Stack{"Image", "Stars", "Group/Curves", "Group/Levels", "Group"});
    }

    SECTION("into the group of the topmost one; the group a layer leaves stays") {
        const LayerId a = s.pixels("A", false, 0.5);
        const LayerId first = d.group_layer(a, "First");
        const LayerId b = s.pixels("B", false, 0.5);
        const LayerId second = d.group_layer(b, "Second");
        d.group_layers(Ids{a, b, s.image}, "New");
        CHECK(stack(d) == Stack{"First", "New/Image", "New/A", "New/B", "Second/New", "Second"});
        CHECK(d.children(first).empty());
        CHECK(d.children(second).size() == 1);
        check_rules(d);
        d.undo();
        // Whole groups, one of them with the layer in it named too.
        d.group_layers(Ids{first, second, b}, "New");
        CHECK(stack(d) == Stack{"Image", "First/A", "New/First", "Second/B", "New/Second", "New"});
        check_rules(d);
    }
}

TEST_CASE("merging several layers keeps the picture", "[document][several]") {
    Stacked s;
    Document& d = s.document;

    SECTION("over a layer that covers what lies below it: any modes, adjustments, groups") {
        const LayerId base = s.pixels("Base");
        const LayerId screen = s.pixels("Screen", false, 0.7, BlendMode::screen);
        s.mask(screen);
        const LayerId curves = s.adjustment("Curves");
        const LayerId inner = s.pixels("Inner", false, 0.5);
        const LayerId group = d.group_layer(inner, "Group");
        s.mask(group);
        s.pixels("Top", false, 0.5);
        s.check_merge(Ids{group, curves, screen, base}, base);
        CHECK(stack(d) == Stack{"Image", "Base", "Top"});
        CHECK(d.history().back().description ==
              "Merge the layers and groups 'Screen', 'Curves' and 'Group' down into 'Base'");
        CHECK(d.layer(base).opacity() == 1.0);
        CHECK(d.layer(base).mask() == nullptr);
        CHECK(d.history().back().replayable == false);
    }

    SECTION("a group over a covering layer, which Merge Down refuses") {
        const LayerId inner = s.pixels("Inner", false, 0.5);
        const LayerId group = d.group_layer(inner, "Group");
        REQUIRE(d.merge_down_problem(group).has_value());
        s.check_merge(Ids{s.image, group}, s.image);
        CHECK(stack(d) == Stack{"Image"});
    }

    SECTION("where a layer in the middle covers, the lowest keeps its name") {
        const LayerId old = s.pixels("Old", false, 0.5, BlendMode::multiply);
        s.mask(old);
        const LayerId covering = s.pixels("Covering");
        const LayerId curves = s.adjustment("Curves");
        s.check_merge(Ids{old, covering, curves}, old);
        CHECK(stack(d) == Stack{"Image", "Old"});
        CHECK(d.layer(old).blend_mode() == BlendMode::normal);
        CHECK(d.layer(old).mask() == nullptr);
    }

    SECTION("where a layer covers inside a group that changes nothing") {
        const LayerId old = s.pixels("Old", false, 0.5);
        const LayerId covering = s.pixels("Covering");
        const LayerId veil = s.pixels("Veil", false, 0.5, BlendMode::screen);
        const LayerId inner = d.group_layers(Ids{covering, veil}, "Inner");
        const LayerId outer = d.group_layer(inner, "Outer");
        s.check_merge(Ids{old, outer}, old);
        d.undo();
        // Not if one of the groups lets what lies below show through.
        d.set_layer_opacity(inner, 0.9);
        s.check_refused(Ids{old, outer}, "would change the picture");
        d.set_layer_opacity(inner, 1.0);
        s.mask(outer);
        s.check_refused(Ids{old, outer}, "would change the picture");
        d.remove_layer_mask(outer);
        // Nor if the layer is clipped there: it covers only what its base shows.
        d.set_layer_opacity(veil, 1.0);
        d.set_layer_blend_mode(veil, BlendMode::normal);
        d.set_layer_clipped(veil, true);
        d.set_layer_opacity(covering, 0.5);
        s.check_refused(Ids{old, outer}, "would change the picture");
    }

    SECTION("a base brings its clipped layers, named or not") {
        const LayerId nebula = s.pixels("Nebula", false, 0.5);
        const LayerId stars = s.pixels("Stars", false, 0.5, BlendMode::screen);
        s.mask(stars);
        const LayerId curves = s.adjustment("Curves", true);
        s.check_merge(Ids{s.image, nebula, stars}, s.image);
        CHECK(stack(d) == Stack{"Image"});
        d.undo();
        s.check_merge(Ids{s.image, nebula, stars, curves}, s.image);
        CHECK(stack(d) == Stack{"Image"});
    }

    SECTION("normal layers that let what lies below show through, by their weights") {
        const LayerId a = s.pixels("A", false, 0.5);
        const LayerId b = s.pixels("B", false, 0.25);
        const LayerId c = s.pixels("C", false, 0.75);
        SECTION("opacities give an opacity") {
            s.check_merge(Ids{a, b, c}, a, false);
            CHECK(d.layer(a).mask() == nullptr);
            CHECK(d.layer(a).opacity() == 1.0 - 0.5 * 0.75 * 0.25);
        }
        SECTION("masks give a mask") {
            s.mask(a);
            s.mask(c);
            s.check_merge(Ids{a, b, c}, a, false);
            CHECK(d.layer(a).mask() != nullptr);
            CHECK(d.layer(a).opacity() == 1.0);
        }
        SECTION("a mask that is switched off counts as none") {
            s.mask(b);
            d.set_layer_mask_enabled(b, false);
            s.check_merge(Ids{a, b, c}, a, false);
            CHECK(d.layer(a).mask() == nullptr);
        }
        CHECK(stack(d) == Stack{"Image", "A"});
    }

    SECTION("two layers merge as Merge Down merges them") {
        const LayerId curves = s.adjustment("Curves");
        Document single = d;
        CHECK(d.merge_layers(Ids{curves, s.image}) == single.merge_down(curves));
        CHECK(same_state(snapshot(d), snapshot(single)));
        CHECK(d.history().back().description == single.history().back().description);
    }

    SECTION("inside a unit") {
        const LayerId stars = s.pixels("Stars", false, 0.6, BlendMode::screen);
        s.mask(stars);
        const LayerId curves = s.adjustment("Curves", true);
        const LayerId tint = s.pixels("Tint", true, 0.7, BlendMode::multiply);
        s.mask(tint);
        const LayerId levels = s.adjustment("Levels", true);
        SECTION("from the base, which keeps its mixing; the rest stays clipped to it") {
            s.check_merge(Ids{tint, stars, curves}, stars);
            CHECK(stack(d) == Stack{"Image", "Stars", "^Levels"});
            CHECK(d.layer(stars).blend_mode() == BlendMode::screen);
            CHECK(d.layer(stars).opacity() == 0.6);
            CHECK(d.layer(stars).mask() != nullptr);
        }
        SECTION("clipped layers over one that covers the rest of the unit") {
            d.set_layer_blend_mode(tint, BlendMode::normal);
            d.set_layer_opacity(tint, 1.0);
            d.remove_layer_mask(tint);
            const LayerId haze = s.pixels("Haze", true, 0.4, BlendMode::add);
            s.check_merge(Ids{tint, levels, haze}, tint);
            CHECK(stack(d) == Stack{"Image", "Stars", "^Curves", "^Tint"});
        }
        SECTION("normal clipped pixel layers by their weights") {
            d.set_layer_blend_mode(tint, BlendMode::normal);
            d.remove_layer(levels);
            const LayerId haze = s.pixels("Haze", true, 0.4);
            const LayerId veil = s.pixels("Veil", true, 0.3);
            s.check_merge(Ids{tint, haze, veil}, tint, false);
            CHECK(stack(d) == Stack{"Image", "Stars", "^Curves", "^Tint"});
        }
        SECTION("refused where the unit below shows through, or with a gap") {
            s.check_refused(Ids{tint, levels}, "would change the picture");
            s.check_refused(Ids{curves, tint, levels}, "has no pixels to merge into");
            s.check_refused(Ids{curves, tint, levels}, "together with the layer below it");
            s.check_refused(Ids{stars, tint}, "'Curves' lies between");
            d.set_layer_visible(curves, false);
            s.check_refused(Ids{stars, tint}, "'Curves' is hidden and lies between");
        }
    }

    SECTION("inside a group") {
        const LayerId a = s.pixels("A");
        const LayerId b = s.pixels("B", false, 0.5, BlendMode::screen);
        const LayerId c = s.adjustment("C");
        const LayerId group = d.group_layers(Ids{a, b, c}, "Group");
        d.set_layer_opacity(group, 0.5);
        s.check_merge(Ids{a, b, c}, a);
        CHECK(stack(d) == Stack{"Image", "Group/A", "Group"});
    }
}

TEST_CASE("merges of several layers that would change the picture are refused",
          "[document][several]") {
    Stacked s;
    Document& d = s.document;
    const LayerId a = s.pixels("A", false, 0.5);
    const LayerId b = s.pixels("B", false, 0.5);
    const LayerId c = s.pixels("C", false, 0.5);

    s.check_refused(Ids{a}, "at least two layers");
    s.check_refused(Ids{a, c}, "'B' lies between");
    s.check_refused(Ids{s.image, c}, "'A' lies between");

    SECTION("hidden ones, also those a base brings") {
        d.set_layer_visible(b, false);
        s.check_refused(Ids{a, b, c}, "'B' is hidden");
        d.set_layer_visible(b, true);
        d.set_layer_clipped(c, true);
        d.set_layer_visible(c, false);
        s.check_refused(Ids{s.image, a, b}, "'C', which is clipped to 'B', is hidden");
    }
    SECTION("a mode or an adjustment that depends on what lies below") {
        d.set_layer_blend_mode(b, BlendMode::screen);
        s.check_refused(Ids{a, b, c}, "merge the group");
        d.set_layer_blend_mode(b, BlendMode::normal);
        const LayerId curves = s.adjustment("Curves");
        s.check_refused(Ids{a, b, c, curves}, "merge the group");
        // As the message says.
        const Image shown = picture(d);
        const LayerId group = d.group_layers(Ids{a, b, c, curves}, "Group");
        d.merge_group(group);
        CHECK(same_samples(picture(d), shown));
    }
    SECTION("a clipped layer covers only inside its unit") {
        d.set_layer_clipped(b, true);
        d.set_layer_opacity(b, 1.0);
        s.check_refused(Ids{a, b, c}, "merge the group");
        d.set_layer_visible(a, false);
        s.check_refused(Ids{a, b}, "'A' is hidden");
    }
    SECTION("a clipped layer without its base") {
        d.set_layer_clipped(b, true);
        s.check_refused(Ids{b, c}, "'B' is clipped to 'A'");
        s.check_refused(Ids{s.image, b}, "'B' is clipped to 'A'");
    }
    SECTION("nothing to merge into at the bottom") {
        const LayerId group = d.group_layer(a, "Group");
        s.check_refused(Ids{group, b}, "is a group and has no pixels");
        s.check_refused(Ids{group, a}, "Merge Group");
        s.check_refused(Ids{a, b}, "not in the same group");
        s.check_refused(Ids{s.image, b}, "The group 'Group' lies between");
        const LayerId curves = s.adjustment("Curves");
        const LayerId top = s.pixels("Top");
        s.check_refused(Ids{curves, top}, "is an adjustment layer and has no pixels");
        s.check_refused(Ids{curves, top}, "together with the layer below it");
        // What a refusal advises is possible: here nothing lies below in the group.
        const LayerId veil = s.pixels("Veil", true, 0.5, BlendMode::screen);
        const LayerId haze = s.pixels("Haze", true, 0.5);
        const LayerId both = d.group_layers(Ids{curves, top}, "Both");
        s.check_refused(Ids{curves, top}, "into a group and merge the group");
        s.check_refused(Ids{veil, haze}, "together with 'Top'");
        d.ungroup(both);
        d.move_layer(top, LayerId{}, 0);
        REQUIRE(d.clip_base(veil) == curves);
        s.check_refused(Ids{veil, haze}, "Put 'Curves', which they are clipped to, into a group");
        s.check_refused(Ids{curves, veil}, "takes the layers clipped to it along");
    }
}

TEST_CASE("after a step on several layers the pixels of a layer are selected, not its mask",
          "[document][several]") {
    Stacked s;
    Document& d = s.document;
    const LayerId a = s.pixels("A", false, 0.5);
    const LayerId b = s.pixels("B", false, 0.5);
    for (const LayerId layer : {s.image, a, b}) {
        s.mask(layer);
    }
    d.set_active_layer(b, true);
    SECTION("duplicating") { d.duplicate_layers(Ids{a, b}); }
    SECTION("grouping") { d.group_layers(Ids{a, b}, "Group"); }
    SECTION("removing") { d.remove_layers(Ids{a, b}); }
    SECTION("merging") { d.merge_layers(Ids{s.image, a, b}); }
    CHECK_FALSE(d.mask_selected());
}

TEST_CASE("two layers merge as a step that the history can compute again", "[document][several]") {
    const HistoryStorage storage(
        HistorySettings{.memory_budget = 0,
                        .directory = starbench::test::fresh_directory("document-several-recompute"),
                        .disk_budget = starbench::default_history_disk_budget,
                        .recompute_limit = 1e9});
    Document document(varied_image(width, height, 3, 7), storage);
    const LayerId base = document.active_layer();
    const starbench::Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    starbench::ParameterSet parameters = stretch->default_parameters();
    parameters.set("midtone", 0.2);
    const LayerId curves = document.add_adjustment_layer(*stretch, parameters, "Stretch", 1);
    const Image shown = picture(document);
    document.merge_layers(Ids{base, curves});
    document.undo();
    storage.wait_until_idle();
    // As after merge_down: the pixels are computed again rather than kept on disk.
    CHECK(document.state_info(document.history_position() + 1).location ==
          StateLocation::recomputed);
    document.redo();
    CHECK(same_samples(picture(document), shown));
}

TEST_CASE("the history keeps steps on several layers in every tier", "[document][several]") {
    for (const std::size_t memory : {std::size_t{0}, starbench::default_history_memory_budget()}) {
        CAPTURE(memory);
        const HistoryStorage storage(
            HistorySettings{.memory_budget = memory,
                            .directory = starbench::test::fresh_directory("document-several-tiers"),
                            .disk_budget = starbench::default_history_disk_budget});
        Document document(varied_image(width, height, 3, 8), storage);
        const LayerId base = document.active_layer();
        const LayerId upper = document.add_pixel_layer(
            varied_image(width, height, 3, 9), "Upper", 1,
            NewPixelLayer{
                .blend_mode = BlendMode::screen, .opacity = 0.5, .source = {}, .clipped = false});
        const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 10), "Top", 2);
        document.set_layer_opacity(top, 0.5);
        std::vector<DocumentSnapshot> states{snapshot(document)};
        const std::size_t first = document.history_position();
        document.duplicate_layers(Ids{base, upper});
        states.push_back(snapshot(document));
        document.merge_layers(Ids{base, upper, document.layer_at(2).id()});
        states.push_back(snapshot(document));
        document.group_layers(Ids{base, top}, "Group");
        states.push_back(snapshot(document));
        document.remove_layers(Ids{base, document.layer_at(0).id()});
        states.push_back(snapshot(document));
        storage.wait_until_idle();
        for (std::size_t i = states.size(); i-- > 0;) {
            document.move_to(first + i);
            CHECK(same_state(snapshot(document), states[i]));
        }
        document.move_to(first + states.size() - 1);
        CHECK(same_state(snapshot(document), states.back()));
    }
}

TEST_CASE("a merge of several layers that is cancelled leaves the document as it was",
          "[document][several]") {
    Stacked s;
    Document& d = s.document;
    const LayerId a = s.pixels("A", false, 0.5);
    const LayerId b = s.pixels("B", false, 0.5);
    const LayerId c = s.pixels("C", false, 0.5);
    const DocumentSnapshot before = snapshot(d);
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(d.merge_layers(Ids{a, b, c}, context), ProcessCancelled);
    CHECK_THROWS_AS(d.merge_layers(Ids{s.image, a, b, c}, context), ProcessCancelled);
    CHECK(same_state(snapshot(d), before));
}

TEST_CASE("on stacks made at random the steps on several layers keep every rule",
          "[document][several]") {
    TestRandom random(20270101);
    const auto below = [&random](std::size_t count) { return random.index(count); };
    const auto chance = [&below](std::size_t percent) { return below(100) < percent; };
    constexpr std::array modes{BlendMode::normal, BlendMode::normal,   BlendMode::normal,
                               BlendMode::screen, BlendMode::multiply, BlendMode::add};
    constexpr int rounds = 400;
    std::size_t merged = 0;
    std::size_t refused = 0;
    std::size_t kept_by_group = 0;
    for (int round = 0; round < rounds; ++round) {
        CAPTURE(round);
        Stacked s;
        Document& d = s.document;
        const std::size_t layers = 3 + below(6);
        for (std::size_t n = 0; n < layers; ++n) {
            const std::string name(1, static_cast<char>('A' + n));
            const bool clipped =
                chance(35) && d.layer_at(d.layer_count() - 1).kind() != LayerKind::group;
            // One random number after the other: as arguments of a call, compilers would draw them
            // in different orders and make different stacks.
            const bool adjusts = chance(25);
            const double opacity = chance(50) ? 1.0 : 0.5;
            const BlendMode mode = modes[below(6)];
            const LayerId id =
                adjusts ? s.adjustment(name, clipped) : s.pixels(name, clipped, opacity, mode);
            if (chance(20)) {
                s.mask(id);
                if (chance(40)) {
                    d.set_layer_mask_enabled(id, false);
                }
            }
            if (chance(10)) {
                d.set_layer_opacity(id, 0.0);
            }
            if (chance(8)) {
                d.set_layer_visible(id, false);
            }
            if (chance(25)) {
                const Ids all = d.layer_ids();
                const LayerId group = d.group_layer(all[below(all.size())], "G" + name);
                if (chance(30)) {
                    d.set_layer_opacity(group, 0.5);
                }
            }
        }
        // Siblings above each other more often than layers from anywhere, so that merges are
        // possible.
        const Ids all = d.layer_ids();
        Ids ids;
        if (chance(75)) {
            const Ids siblings = d.children(d.layer(all[below(all.size())]).parent());
            const std::size_t first = below(siblings.size());
            const std::size_t count = 2 + below(3);
            for (std::size_t i = first; i < std::min(siblings.size(), first + count); ++i) {
                ids.push_back(siblings[i]);
            }
        } else {
            for (const LayerId id : all) {
                if (chance(40)) {
                    ids.push_back(id);
                }
            }
        }
        if (ids.empty()) {
            ids.push_back(all.front());
        }
        for (std::size_t i = ids.size(); i > 1; --i) {
            std::swap(ids[i - 1], ids[below(i)]);
        }
        CAPTURE(stack(d));
        std::vector<std::string> named;
        for (const LayerId id : ids) {
            named.push_back(d.layer(id).name());
        }
        CAPTURE(named);
        check_rules(d);

        const DocumentSnapshot before = snapshot(d);
        const std::size_t position = d.history_position();
        const Image shown = picture(d);

        {
            Document changed = d;
            const Ids copies = changed.duplicate_layers(ids);
            check_one_step(changed, before, position, StepKind::duplicate_layer);
            // The originals are there as they were, in their order.
            Ids originals;
            for (const LayerId id : changed.layer_ids()) {
                if (d.contains(id)) {
                    originals.push_back(id);
                    CHECK(changed.layer(id).parent() == d.layer(id).parent());
                    CHECK(changed.clip_base(id) == d.clip_base(id));
                }
            }
            CHECK(originals == all);
            // The copies lie in one run.
            const Ids after = changed.layer_ids();
            const auto is_new = [&d](LayerId id) { return !d.contains(id); };
            const auto first = std::ranges::find_if(after, is_new);
            const auto end = std::find_if_not(first, after.end(), is_new);
            CHECK(std::find_if(end, after.end(), is_new) == after.end());
            // At least one for each layer named, and never one of a layer that was there.
            CHECK(copies.size() >= ids.size());
            CHECK(std::ranges::none_of(copies, [&d](LayerId copy) { return d.contains(copy); }));
            CHECK(std::ranges::find(copies, changed.active_layer()) != copies.end());
        }
        {
            Document changed = d;
            const LayerId group = changed.group_layers(ids, "New");
            check_one_step(changed, before, position, StepKind::group_layer);
            CHECK(changed.layer_count() == d.layer_count() + 1);
            CHECK(changed.active_layer() == group);
            // Siblings that lay directly above each other, none released, show the same.
            bool plain = true;
            std::optional<std::size_t> last;
            for (const LayerId child : changed.children(group)) {
                plain = plain && d.layer(child).parent() == d.layer(ids.front()).parent() &&
                        d.layer(child).clipped() == changed.layer(child).clipped();
            }
            for (const LayerId id : changed.layer_ids()) {
                if (id == group || !d.contains(id)) {
                    continue;
                }
                const std::size_t at = d.position_of(id);
                plain = plain && (!last || *last + 1 == at);
                last = at;
            }
            if (plain) {
                ++kept_by_group;
                CHECK(same_samples(picture(changed), shown));
            }
        }
        {
            Document changed = d;
            if (const auto problem = changed.merge_layers_problem(ids)) {
                ++refused;
                CHECK_THROWS_AS(changed.merge_layers(ids), DocumentError);
                CHECK(same_state(snapshot(changed), before));
            } else {
                ++merged;
                changed.merge_layers(ids);
                CHECK(nearly_same(shown, picture(changed)));
                check_one_step(changed, before, position, StepKind::merge_down);
            }
        }
        {
            Document changed = d;
            try {
                changed.remove_layers(ids);
                check_one_step(changed, before, position, StepKind::remove_layer);
                for (const LayerId id : ids) {
                    CHECK_FALSE(changed.contains(id));
                }
            } catch (const DocumentError&) {
                CHECK(same_state(snapshot(changed), before));
            }
        }
    }
    // The stacks are such that each of these happens often.
    CHECK(merged > 30);
    CHECK(refused > 30);
    CHECK(kept_by_group > 30);
}
