// SPDX-License-Identifier: GPL-3.0-or-later

// Showing and hiding layers and groups, which is no step of the history: the history keeps its
// steps and its position, the steps that were undone stay redoable, undo, redo and move_to keep
// the visibility as it is, and whatever reads visibility follows it, also while the history
// storage keeps states on disk or recomputes them.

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
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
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
    static const OffsetProcess process("test_visibility_offset");
    return process;
}

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// The composite, checked against the plain reference flattening.
Image picture(Document& document) {
    Image composite = *document.render();
    CHECK(same_samples(composite, reference_composite(document)));
    return composite;
}

Target pixels_of(LayerId id) { return Target{id, TargetPart::pixels}; }

/// Keeps a snapshot of every state and the visibility each layer had when the document last
/// held it, which is the visibility undo, redo and move_to give it.
class Expected {
  public:
    explicit Expected(const Document& document) { recorded(document); }

    /// After a step.
    void recorded(const Document& document) {
        states_.resize(document.history_position());
        states_.push_back(snapshot(document));
        shown_or_hidden(document);
    }

    /// After layers were shown or hidden, which is no step.
    void shown_or_hidden(const Document& document) {
        for (const LayerId id : document.layer_ids()) {
            visibility_[id] = document.layer(id).visible();
        }
    }

    [[nodiscard]] DocumentSnapshot state(std::size_t position) const {
        DocumentSnapshot state = states_.at(position);
        for (auto& layer : state.layers) {
            layer.visible = visibility_.at(layer.id);
        }
        return state;
    }

  private:
    std::vector<DocumentSnapshot> states_;
    std::map<LayerId, bool> visibility_;
};

} // namespace

TEST_CASE("showing and hiding a layer is no step and keeps the steps that can be redone",
          "[document][visibility]") {
    Document document(varied_image(width, height, 3, 1));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 2), "Top", 1);
    document.set_layer_opacity(top, 0.5);
    document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom));
    document.undo();
    document.undo();
    REQUIRE(document.history().size() == 3);
    REQUIRE(document.history_position() == 1);
    const std::size_t memory = document.history_memory();

    document.set_layer_visible(top, false);
    CHECK_FALSE(document.layer(top).visible());
    CHECK(document.history().size() == 3);
    CHECK(document.history_position() == 1);
    CHECK(document.can_redo());
    CHECK(document.history_memory() == memory);
    // A call that changes nothing does nothing.
    document.set_layer_visible(top, false);
    document.set_layer_visible(bottom, false);
    document.set_layer_visible(bottom, true);
    CHECK(document.history().size() == 3);
    CHECK(document.history_position() == 1);
    for (const auto& step : document.history()) {
        CHECK(step.description.find("Hide") == std::string::npos);
        CHECK(step.description.find("Show") == std::string::npos);
    }
    CHECK_THROWS_MATCHES(document.set_layer_visible(LayerId{99}, false), DocumentError,
                         MessageMatches(ContainsSubstring("99")));

    // The steps that were undone are redone, with the visibility as it is.
    document.redo();
    CHECK(document.layer(top).opacity() == 0.5);
    CHECK_FALSE(document.layer(top).visible());
    document.redo();
    CHECK(document.history_position() == 3);
    CHECK(document.history()[2].kind == StepKind::process);
    CHECK_FALSE(document.layer(top).visible());
    CHECK(same_samples(picture(document), *document.layer(bottom).pixels()));
    // And undone again: the layer stays hidden.
    document.undo();
    CHECK_FALSE(document.layer(top).visible());
    CHECK(same_samples(picture(document), *document.layer(bottom).pixels()));
}

TEST_CASE("render and flattened_image follow the visibility, also when it is toggled back",
          "[document][visibility]") {
    Document document(varied_image(width, height, 3, 3));
    const LayerId bottom = document.layer_at(0).id();
    const OffsetProcess& offset = offset_process();
    const LayerId adjust =
        document.add_adjustment_layer(offset, offset.with_offset(0.25), "Adjust", 1);
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 4), "Top", 2);
    document.set_layer_opacity(top, 0.5);
    const Image shown = picture(document);

    document.set_layer_visible(top, false);
    const Image without_top = *document.render();
    // The composite below the hidden layer was cached: nothing is computed.
    CHECK(document.last_render_statistics().computed_layers == 0);
    CHECK(same_samples(without_top, reference_composite(document)));
    CHECK_FALSE(same_samples(without_top, shown));
    CHECK(same_samples(document.flattened_image(), without_top));

    document.set_layer_visible(adjust, false);
    CHECK(same_samples(picture(document), *document.layer(bottom).pixels()));
    CHECK(same_samples(document.flattened_image(), *document.layer(bottom).pixels()));

    document.set_layer_visible(adjust, true);
    CHECK(same_samples(picture(document), without_top));
    document.set_layer_visible(top, true);
    CHECK(same_samples(*document.render(), shown));
    CHECK(document.last_render_statistics().computed_layers == 1);
    CHECK(same_samples(document.flattened_image(), shown));
    CHECK(document.history().size() == 3);
}

TEST_CASE("undo, redo and move_to keep the visibility of the layers the states share",
          "[document][visibility]") {
    Document document(varied_image(width, height, 3, 5));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 6), "Top", 1);
    document.rename_layer(top, "Renamed");
    document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom));
    document.set_layer_opacity(top, 0.5);
    // Snapshots of every state, taken before any layer was hidden.
    Document walk = document;
    walk.move_to(0);
    Expected states(walk);
    while (walk.history_position() < walk.history().size()) {
        walk.redo();
        states.recorded(walk);
    }

    document.set_layer_visible(top, false);
    states.shown_or_hidden(document);
    document.undo();
    CHECK_FALSE(document.layer(top).visible());
    CHECK(same_state(snapshot(document), states.state(3)));
    picture(document);
    document.undo();
    CHECK_FALSE(document.layer(top).visible());
    CHECK(same_state(snapshot(document), states.state(2)));
    document.move_to(0);
    CHECK_FALSE(document.contains(top));
    // The bottom layer is hidden in the first state; it stays hidden in the others.
    document.set_layer_visible(bottom, false);
    states.shown_or_hidden(document);
    CHECK(same_samples(picture(document), Image(width, height, 3)));
    document.move_to(4);
    CHECK_FALSE(document.layer(bottom).visible());
    // The top layer was hidden when the document last held it.
    CHECK_FALSE(document.layer(top).visible());
    CHECK(same_state(snapshot(document), states.state(4)));
    document.set_layer_visible(top, true);
    states.shown_or_hidden(document);
    document.move_to(1);
    CHECK(document.layer(top).visible());
    CHECK_FALSE(document.layer(bottom).visible());
    CHECK(same_state(snapshot(document), states.state(1)));
    picture(document);

    // The direct way and the long way agree, from every state to every state.
    for (std::size_t from = 0; from <= 4; ++from) {
        for (std::size_t to = 0; to <= 4; ++to) {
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
            CHECK(same_state(snapshot(direct), states.state(to)));
        }
    }
}

TEST_CASE("a layer that undo or redo brings back has the visibility it had when it left",
          "[document][visibility]") {
    Document document(varied_image(width, height, 3, 7));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 8), "Top", 1);
    document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom));
    document.set_layer_visible(top, false);
    document.remove_layer(top);
    const Image without_top = picture(document);

    // Removed while hidden: undo brings it back hidden.
    document.undo();
    REQUIRE(document.contains(top));
    CHECK_FALSE(document.layer(top).visible());
    CHECK(same_samples(picture(document), without_top));
    // Shown, removed by redo, brought back by undo: shown.
    document.set_layer_visible(top, true);
    const Image with_top = picture(document);
    document.redo();
    CHECK_FALSE(document.contains(top));
    document.undo();
    CHECK(document.layer(top).visible());
    CHECK(same_samples(picture(document), with_top));

    // Hidden again, then left for the state without it: the states before take that too, so
    // that the direct way back gives what undo, one step after the other, gives.
    document.set_layer_visible(top, false);
    document.redo();
    Document direct = document;
    direct.move_to(1);
    CHECK_FALSE(direct.layer(top).visible());
    Document stepwise = document;
    stepwise.undo();
    stepwise.undo();
    CHECK(same_state(snapshot(direct), snapshot(stepwise)));
    picture(direct);

    // A layer that redo makes again.
    document.move_to(1);
    const LayerId made_again =
        document.add_pixel_layer(varied_image(width, height, 3, 9), "Made again", 2);
    document.set_layer_visible(made_again, false);
    document.undo();
    CHECK_FALSE(document.contains(made_again));
    document.redo();
    CHECK_FALSE(document.layer(made_again).visible());
    picture(document);
}

TEST_CASE("groups are shown and hidden without a step, and keep it through undo and redo",
          "[document][visibility][groups]") {
    Document document(varied_image(width, height, 3, 10));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId inside = document.add_pixel_layer(varied_image(width, height, 3, 11), "In", 1);
    document.set_layer_opacity(inside, 0.5);
    const LayerId group = document.group_layer(inside, "Group");
    document.set_layer_mask(group, weight_image(width, height, 12));
    const std::size_t steps = document.history().size();
    const Image shown = picture(document);

    document.set_layer_visible(group, false);
    CHECK(document.history().size() == steps);
    CHECK(same_samples(picture(document), *document.layer(bottom).pixels()));
    document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom));
    const Image stretched_bottom = *document.layer(bottom).pixels();
    CHECK(same_samples(picture(document), stretched_bottom));
    document.undo();
    CHECK_FALSE(document.layer(group).visible());
    document.redo();
    CHECK_FALSE(document.layer(group).visible());
    CHECK(same_samples(picture(document), stretched_bottom));

    // Before the group was made and the mask given: the group is gone, its layer shows.
    document.move_to(2);
    CHECK_FALSE(document.contains(group));
    CHECK(document.layer(inside).visible());
    picture(document);
    // Hidden there, the layer is hidden in the group too when the group comes back hidden.
    document.set_layer_visible(inside, false);
    document.redo();
    CHECK_FALSE(document.layer(group).visible());
    CHECK_FALSE(document.layer(inside).visible());
    document.set_layer_visible(group, true);
    CHECK(same_samples(picture(document), *document.layer(bottom).pixels()));
    document.set_layer_visible(inside, true);
    document.undo();
    CHECK(document.history_position() == 2);
    document.redo();
    document.redo();
    CHECK(same_samples(picture(document), shown));
    document.redo();
    CHECK(document.history_position() == steps + 1);
    picture(document);
}

TEST_CASE("undo and redo restore pixels exactly in every tier of the history storage while "
          "layers are shown and hidden",
          "[document][visibility][storage]") {
    const std::size_t bytes = width * height * 3 * sizeof(float);
    const auto folder = [](const std::string& name) {
        return starbench::test::fresh_directory("visibility-" + name);
    };
    struct Tier {
        std::string name;
        HistorySettings settings;
    };
    const auto settings = [](std::size_t memory, std::filesystem::path directory,
                             double recompute_limit) {
        HistorySettings result;
        result.memory_budget = memory;
        result.directory = std::move(directory);
        result.recompute_limit = recompute_limit;
        return result;
    };
    const std::vector<Tier> tiers{
        {"memory", settings(1000 * bytes, {}, 1e9)},
        {"recomputed", settings(0, folder("recomputed"), 1e9)},
        {"disk", settings(0, folder("disk"), 0.0)},
        {"mixed", settings(2 * bytes, folder("mixed"), 1e9)},
    };
    const OffsetProcess& offset = offset_process();
    for (const Tier& tier : tiers) {
        CAPTURE(tier.name);
        const HistoryStorage storage(tier.settings);
        Document document(varied_image(width, height, 3, 20), storage);
        Expected expected(document);
        const LayerId bottom = document.layer_at(0).id();
        const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 21), "Top", 1);
        expected.recorded(document);
        document.set_layer_opacity(top, 0.5);
        expected.recorded(document);
        for (int i = 0; i < 6; ++i) {
            document.apply(process("midtone_stretch"), stretch(0.25 + 0.05 * i), pixels_of(bottom));
            expected.recorded(document);
            if (i % 2 == 0) {
                document.apply(offset, offset.with_offset(0.125), pixels_of(top));
                expected.recorded(document);
            }
            if (i % 3 == 1) {
                document.set_layer_visible(top, !document.layer(top).visible());
                expected.shown_or_hidden(document);
            }
        }
        storage.wait_until_idle();
        std::vector<StateLocation> seen;
        for (std::size_t position = 0; position < document.history().size(); ++position) {
            seen.push_back(document.state_info(position).location);
        }
        const auto has = [&](StateLocation location) {
            return std::find(seen.begin(), seen.end(), location) != seen.end();
        };
        if (tier.name == "recomputed") {
            CHECK(has(StateLocation::recomputed));
            CHECK(has(StateLocation::disk));
        } else if (tier.name == "disk") {
            CHECK(has(StateLocation::disk));
        } else if (tier.name == "mixed") {
            CHECK(has(StateLocation::recomputed));
        }

        // Back to the start and forward to the end, showing and hiding on the way.
        const std::size_t end = document.history_position();
        while (document.history_position() > 0) {
            storage.wait_until_idle();
            document.undo();
            CAPTURE(document.history_position());
            CHECK(same_state(snapshot(document), expected.state(document.history_position())));
            picture(document);
            const LayerId id = document.history_position() % 2 == 0 ? top : bottom;
            if (document.history_position() % 3 == 0 && document.contains(id)) {
                document.set_layer_visible(id, !document.layer(id).visible());
                expected.shown_or_hidden(document);
                picture(document);
            }
        }
        while (document.history_position() < end) {
            storage.wait_until_idle();
            document.redo();
            CAPTURE(document.history_position());
            CHECK(same_state(snapshot(document), expected.state(document.history_position())));
            picture(document);
            if (document.history_position() % 4 == 1) {
                document.set_layer_visible(top, !document.layer(top).visible());
                expected.shown_or_hidden(document);
            }
        }
        // Directly to every state.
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

TEST_CASE("a move that fails leaves the visibility as it is", "[document][visibility]") {
    SECTION("cancelled while it recomputes") {
        HistorySettings settings;
        settings.memory_budget = 0;
        settings.directory = starbench::test::fresh_directory("visibility-cancel");
        settings.recompute_limit = 1e9;
        const HistoryStorage storage(settings);
        Document document(varied_image(31, 23, 3, 30), storage);
        const LayerId bottom = document.layer_at(0).id();
        const LayerId top = document.add_pixel_layer(varied_image(31, 23, 3, 31), "Top", 1);
        document.set_layer_opacity(top, 0.5);
        for (int i = 0; i < 4; ++i) {
            document.apply(process("midtone_stretch"), stretch(0.3 + 0.1 * i), pixels_of(bottom));
        }
        storage.wait_until_idle();
        REQUIRE(document.state_info(5).location == StateLocation::recomputed);
        document.set_layer_visible(top, false);
        const DocumentSnapshot before = snapshot(document);
        const Image composite = picture(document);

        std::atomic<bool> late{false};
        ExecutionContext cancelled_in_recompute;
        cancelled_in_recompute.cancel = &late;
        int reports = 0;
        cancelled_in_recompute.progress = [&](double /*fraction*/) {
            if (++reports == 2) {
                late = true;
            }
        };
        CHECK_THROWS_AS(document.move_to(5, cancelled_in_recompute), ProcessCancelled);
        CHECK(document.history_position() == 6);
        CHECK(same_state(snapshot(document), before));
        CHECK(same_samples(picture(document), composite));
        // The move itself keeps the visibility.
        document.move_to(5);
        CHECK_FALSE(document.layer(top).visible());
        picture(document);
    }
    SECTION("a state that cannot be restored any more") {
        // Without a folder and memory, an image from outside that only the history holds is
        // lost.
        HistorySettings settings;
        settings.memory_budget = 0;
        const HistoryStorage storage(settings);
        Document document(varied_image(width, height, 3, 32), storage);
        const LayerId bottom = document.layer_at(0).id();
        const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 33), "Top", 1);
        document.remove_layer(top);
        document.rename_layer(bottom, "Renamed");
        storage.wait_until_idle();
        REQUIRE(document.state_info(1).location == StateLocation::unavailable);
        document.set_layer_visible(bottom, false);
        const DocumentSnapshot before = snapshot(document);
        CHECK_THROWS_MATCHES(document.move_to(1), DocumentError,
                             MessageMatches(ContainsSubstring("cannot be restored any more")));
        CHECK(same_state(snapshot(document), before));
        document.move_to(0);
        CHECK_FALSE(document.layer(bottom).visible());
        CHECK(same_samples(picture(document), Image(width, height, 3)));
    }
}

TEST_CASE("a step that shows a layer it keeps shows it in the states before it as well",
          "[document][visibility]") {
    // flatten_image keeps the lowest pixel layer, visible, when none is visible; undo keeps the
    // visibility as it is, as after any change of visibility.
    Document document(varied_image(width, height, 3, 40));
    const LayerId bottom = document.layer_at(0).id();
    const OffsetProcess& offset = offset_process();
    const LayerId adjust =
        document.add_adjustment_layer(offset, offset.with_offset(0.5), "Adjust", 1);
    document.set_layer_visible(bottom, false);
    CHECK(document.flatten_image() == bottom);
    CHECK(document.layer(bottom).visible());
    document.undo();
    CHECK(document.contains(adjust));
    CHECK(document.layer(bottom).visible());
    picture(document);
    document.move_to(0);
    CHECK(document.layer(bottom).visible());
    document.move_to(2);
    CHECK(document.layer(bottom).visible());
}

TEST_CASE("copies of a document show and hide layers on their own", "[document][visibility]") {
    Document document(varied_image(width, height, 3, 50));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(width, height, 3, 51), "Top", 1);
    document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom));
    const Image shown = picture(document);
    Document copy = document;
    copy.set_layer_visible(top, false);
    copy.undo();
    CHECK_FALSE(copy.layer(top).visible());
    CHECK(document.layer(top).visible());
    document.undo();
    CHECK(document.layer(top).visible());
    document.redo();
    CHECK(same_samples(picture(document), shown));
    copy.redo();
    CHECK(same_samples(picture(copy), *copy.layer(bottom).pixels()));
}

TEST_CASE("the picture after showing and hiding does not depend on the number of threads",
          "[document][visibility]") {
    const auto run = [](unsigned threads) {
        ExecutionContext context;
        context.thread_limit = threads;
        Document document(varied_image(37, 29, 3, 60));
        const LayerId bottom = document.layer_at(0).id();
        const LayerId middle = document.add_pixel_layer(varied_image(37, 29, 3, 61), "Middle", 1);
        document.set_layer_mask(middle, weight_image(37, 29, 62));
        const LayerId group = document.group_layer(middle, "Group");
        document.set_layer_opacity(group, 0.75);
        const LayerId top = document.add_pixel_layer(varied_image(37, 29, 3, 63), "Top", 2);
        document.set_layer_opacity(top, 0.5);
        document.apply(process("midtone_stretch"), stretch(0.3), pixels_of(bottom), context);
        std::vector<Image> pictures;
        document.set_layer_visible(top, false);
        pictures.push_back(*document.render(context));
        document.undo(context);
        document.set_layer_visible(group, false);
        pictures.push_back(*document.render(context));
        document.set_layer_visible(top, true);
        pictures.push_back(*document.render(context));
        document.redo(context);
        document.set_layer_visible(group, true);
        pictures.push_back(*document.render(context));
        pictures.push_back(document.flattened_image(context));
        return pictures;
    };
    const std::vector<Image> one = run(1);
    for (const unsigned threads : {3U, 8U}) {
        CAPTURE(threads);
        const std::vector<Image> other = run(threads);
        REQUIRE(other.size() == one.size());
        for (std::size_t i = 0; i < one.size(); ++i) {
            CAPTURE(i);
            CHECK(identical(other[i], one[i]));
        }
    }
}
