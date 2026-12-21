// SPDX-License-Identifier: GPL-3.0-or-later

// The history of a document: undo and redo against saved copies of the state, over long random
// sequences of operations, also while a small memory budget moves the images between memory,
// recomputation and disk; shared data between states; the memory budget; and replay of process
// steps on other documents. The history storage itself is tested in document_storage_test.cpp.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::Layer;
using starbench::LayerId;
using starbench::LayerKind;
using starbench::ParameterError;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::ProcessSequence;
using starbench::ProcessStep;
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

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

ParameterSet stretch_parameters(double black, double midtone, double white) {
    ParameterSet set = process("midtone_stretch").default_parameters();
    set.set("black_point", black);
    set.set("midtone", midtone);
    set.set("white_point", white);
    return set;
}

bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return identical(x, y);
}

/// Every image object the document's current state holds.
std::set<const Image*> images_of(const Document& document) {
    std::set<const Image*> images;
    for (const LayerId id : document.layer_ids()) {
        const Layer& layer = document.layer(id);
        if (layer.pixels()) {
            images.insert(layer.pixels().get());
        }
        if (layer.mask()) {
            images.insert(layer.mask().get());
        }
    }
    if (document.selection()) {
        images.insert(document.selection()->image().get());
    }
    return images;
}

/// Runs random operations on a document and checks undo and redo against saved snapshots. The
/// visibility of layers is not a step: a snapshot is expected with the visibility each layer had
/// when the document last held it (see "History" in document.h).
class RandomSession {
  public:
    /// With full_reach, undo and redo must reach every state; without, they may stop where the
    /// storage dropped a state for good.
    RandomSession(unsigned seed, std::size_t width, std::size_t height, std::size_t channels,
                  const HistoryStorage& storage = HistoryStorage::shared(), bool full_reach = true)
        : generator_(seed), channels_(channels), full_reach_(full_reach),
          document_(varied_image(width, height, channels, seed), storage) {
        expected_.push_back(snapshot(document_));
    }

    void run(std::size_t operations) {
        for (std::size_t i = 0; i < operations; ++i) {
            CAPTURE(i);
            step();
            REQUIRE(document_.history_position() + 1 <= expected_.size());
            REQUIRE(same_state(snapshot(document_), expected(document_.history_position())));
            REQUIRE(document_.history().size() + 1 == expected_.size());
            remember_visibility();
            if (i % 7 == 0) {
                // The cache must follow every change, undo and redo included.
                REQUIRE(same_samples(*document_.render(), reference_composite(document_)));
            }
        }
        // Back to the start and forward to the end.
        while (document_.can_undo() && undo_or_redo(true)) {
            REQUIRE(same_state(snapshot(document_), expected(document_.history_position())));
            remember_visibility();
        }
        CHECK((document_.history_position() == 0 || !full_reach_));
        while (document_.can_redo() && undo_or_redo(false)) {
            REQUIRE(same_state(snapshot(document_), expected(document_.history_position())));
            remember_visibility();
        }
        CHECK((document_.history_position() == document_.history().size() || !full_reach_));
        CHECK(same_samples(*document_.render(), reference_composite(document_)));
    }

  private:
    std::size_t pick(std::size_t count) {
        return std::uniform_int_distribution<std::size_t>(0, count - 1)(generator_);
    }
    LayerId any_layer() { return document_.layer_at(pick(document_.layer_count())).id(); }

    /// Undoes (or redoes) after can_undo (or can_redo) said yes; whether it moved. Without full
    /// reach, the storage may drop the state for good between the query and the undo, which then
    /// throws and changes nothing (see "Threads" in document.h). A state that undo found it could
    /// restore must never be lost halfway, though.
    bool undo_or_redo(bool undo) {
        const std::size_t position = document_.history_position();
        try {
            if (undo) {
                document_.undo();
            } else {
                document_.redo();
            }
            return true;
        } catch (const DocumentError& error) {
            const std::string_view gone =
                undo ? "The step cannot be undone any more" : "The step cannot be redone any more";
            if (full_reach_ || !std::string_view(error.what()).starts_with(gone)) {
                throw;
            }
        }
        REQUIRE(document_.history_position() == position);
        REQUIRE(same_state(snapshot(document_), expected(position)));
        REQUIRE_FALSE((undo ? document_.can_undo() : document_.can_redo()));
        return false;
    }

    /// The expected state at a position, with the visibility the layers had when the document
    /// last held them.
    DocumentSnapshot expected(std::size_t position) const {
        DocumentSnapshot state = expected_[position];
        for (auto& layer : state.layers) {
            if (const auto found = visibility_.find(layer.id); found != visibility_.end()) {
                layer.visible = found->second;
            }
        }
        return state;
    }

    void remember_visibility() {
        for (const LayerId id : document_.layer_ids()) {
            visibility_[id] = document_.layer(id).visible();
        }
    }

    /// Records the expected state after an operation that is a step.
    void recorded() {
        expected_.resize(document_.history_position());
        expected_.push_back(snapshot(document_));
    }

    void step() {
        const std::size_t choice = pick(21);
        const std::size_t steps = document_.history().size();
        const std::size_t position = document_.history_position();
        const LayerId id = any_layer();
        // Images of layers other than the one changed must stay the same objects.
        const auto before = images_of(document_);

        switch (choice) {
        case 0:
        case 1:
            if (document_.can_undo()) {
                (void)undo_or_redo(true);
            }
            return;
        case 2:
            if (document_.can_redo()) {
                (void)undo_or_redo(false);
            }
            return;
        case 3:
            (void)document_.add_pixel_layer(varied_image(document_.width(), document_.height(),
                                                         channels_,
                                                         static_cast<unsigned>(pick(1000))),
                                            "Pixel", pick(document_.layer_count() + 1));
            break;
        case 4: {
            const OffsetProcess& adjust = pick(2) == 0 ? offset_ : other_offset_;
            (void)document_.add_adjustment_layer(
                adjust, adjust.with_offset(static_cast<double>(pick(9)) * 0.125 - 0.5), "Adjust",
                pick(document_.layer_count() + 1));
            break;
        }
        case 5:
            try {
                document_.remove_layer(id);
            } catch (const DocumentError&) {
                // The only pixel layer: nothing changed.
                REQUIRE(document_.history().size() == steps);
                return;
            }
            break;
        case 6:
            if (document_.layer_count() < 2) {
                return;
            }
            document_.move_layer(id, pick(document_.layer_count()));
            break;
        case 7:
            (void)document_.duplicate_layer(id);
            break;
        case 8:
            document_.rename_layer(id, "Name " + std::to_string(pick(3)));
            break;
        case 9: {
            // Not a step: undone steps stay redoable, and undo and redo keep the visibility.
            const bool visible = pick(3) != 0;
            document_.set_layer_visible(id, visible);
            visibility_[id] = visible;
            REQUIRE(document_.history_position() == position);
            break;
        }
        case 10: {
            const std::array<double, 4> opacities{0.0, 1.0, 0.5, 0.875};
            document_.set_layer_opacity(id, opacities[pick(4)]);
            break;
        }
        case 11:
            document_.set_layer_mask(id, weight_image(document_.width(), document_.height(),
                                                      static_cast<unsigned>(pick(99))));
            break;
        case 12:
            if (!document_.layer(id).mask()) {
                return;
            }
            document_.remove_layer_mask(id);
            break;
        case 13:
            if (document_.layer(id).kind() != LayerKind::adjustment) {
                return;
            }
            document_.set_adjustment_parameters(
                id, offset_for(id).with_offset(static_cast<double>(pick(5)) * 0.25));
            break;
        case 14: {
            // Not a step: the expected state at this position changes in place.
            const bool select_mask = document_.layer(id).mask() != nullptr && pick(2) == 0;
            document_.set_active_layer(id, select_mask);
            expected_[document_.history_position()] = snapshot(document_);
            return;
        }
        case 15:
            document_.set_selection(weight_image(document_.width(), document_.height(),
                                                 static_cast<unsigned>(pick(99))));
            break;
        case 16:
            document_.clear_selection();
            break;
        case 17:
            if (!document_.selection()) {
                return;
            }
            document_.invert_selection();
            break;
        case 18: {
            // A crop of the whole image by up to a quarter on each side, down to 3 x 3 pixels.
            const std::size_t width = document_.width();
            const std::size_t height = document_.height();
            if (width < 5 || height < 5) {
                return;
            }
            ParameterSet crop = process("crop").default_parameters();
            const std::size_t left = pick(width / 4 + 1);
            const std::size_t top = pick(height / 4 + 1);
            crop.set("left", static_cast<std::int64_t>(left));
            crop.set("top", static_cast<std::int64_t>(top));
            crop.set("width", static_cast<std::int64_t>(width - left - pick(width / 4 + 1)));
            crop.set("height", static_cast<std::int64_t>(height - top - pick(height / 4 + 1)));
            document_.apply(process("crop"), crop);
            REQUIRE(document_.history().back().kind == StepKind::whole_image_process);
            recorded();
            // Every image is replaced.
            return;
        }
        default:
            try {
                document_.apply(
                    process("midtone_stretch"),
                    stretch_parameters(0.0625 * static_cast<double>(pick(3)), 0.3, 1.0));
            } catch (const DocumentError&) {
                // An adjustment layer without a pixel layer below it is active.
                REQUIRE(document_.history().size() == steps);
                return;
            }
            break;
        }
        if (document_.history_position() == position) {
            // The call recorded no step: it changed nothing (for example a layer got its own
            // name), or it showed or hid a layer, which is no step.
            REQUIRE(document_.history().size() == steps);
            return;
        }
        REQUIRE(document_.history_position() == position + 1);
        recorded();

        // A step replaces at most one image (a layer's pixels or mask, or the selection) and
        // shares all others.
        const auto after = images_of(document_);
        std::size_t new_images = 0;
        for (const Image* image : after) {
            new_images += before.contains(image) ? 0U : 1U;
        }
        CHECK(new_images <= 1);
    }

    const OffsetProcess& offset_for(LayerId id) const {
        return document_.layer(id).process() == &offset_ ? offset_ : other_offset_;
    }

    std::mt19937 generator_;
    std::size_t channels_;
    bool full_reach_;
    OffsetProcess offset_{"test_offset"};
    OffsetProcess other_offset_{"test_other_offset"};
    Document document_;
    /// expected_[p] is the state after the first p steps, with the visibility it was recorded
    /// with.
    std::vector<DocumentSnapshot> expected_;
    /// The visibility of each layer when the document last held it.
    std::map<LayerId, bool> visibility_;
};

} // namespace

TEST_CASE("undo and redo restore the document exactly", "[document][history]") {
    Document document(varied_image(31, 17, 3, 1));
    const auto initial = snapshot(document);
    const auto pixels = document.layer_at(0).pixels();
    document.apply(process("midtone_stretch"), stretch_parameters(0.1, 0.25, 0.9));
    const auto stretched = snapshot(document);
    CHECK(document.can_undo());
    CHECK_FALSE(document.can_redo());

    document.undo();
    CHECK(same_state(snapshot(document), initial));
    // The very same samples, not a copy.
    CHECK(document.layer_at(0).pixels() == pixels);
    CHECK(document.history().size() == 1);
    CHECK(document.history_position() == 0);
    CHECK_FALSE(document.can_undo());
    CHECK(document.can_redo());
    CHECK_THROWS_MATCHES(document.undo(), DocumentError,
                         MessageMatches(ContainsSubstring("There is nothing to undo.")));

    document.redo();
    CHECK(same_state(snapshot(document), stretched));
    CHECK_THROWS_MATCHES(document.redo(), DocumentError,
                         MessageMatches(ContainsSubstring("There is nothing to redo.")));
}

TEST_CASE("a copy of the current state shares its images and has a history of its own",
          "[document][history]") {
    Document document(varied_image(31, 17, 3, 1));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(31, 17, 3, 2), "Top", 1);
    document.set_layer_mask(top, weight_image(31, 17, 3));
    const LayerId group = document.group_layer(top, "Group");
    document.set_layer_opacity(group, 0.75);
    const LayerId adjustment = document.add_adjustment_layer(
        process("midtone_stretch"), stretch_parameters(0.0, 0.3, 1.0), "Stretch", 3);
    document.set_selection(weight_image(31, 17, 4));
    document.set_active_layer(bottom);
    // A step that was undone stays redoable in the original only.
    document.rename_layer(top, "Renamed");
    document.undo();
    const auto state = snapshot(document);
    const auto composite = document.render();
    const std::size_t steps = document.history().size();

    Document copy = document.copy_of_current_state();
    CHECK(same_state(snapshot(copy), state));
    CHECK(copy.history().empty());
    CHECK(copy.history_position() == 0);
    CHECK_FALSE(copy.can_undo());
    CHECK_FALSE(copy.can_redo());
    CHECK(copy.history_memory() == 0);
    // The very same images: nothing was copied.
    CHECK(images_of(copy) == images_of(document));
    // The render cache is shared too: the composite is the cached one.
    CHECK(copy.render() == composite);
    CHECK(copy.layer(adjustment).kind() == LayerKind::adjustment);
    CHECK(copy.active_layer() == bottom);

    // Changing the copy leaves the original alone, and the other way round.
    copy.apply(process("midtone_stretch"), stretch_parameters(0.1, 0.25, 0.9),
               Target{bottom, TargetPart::pixels});
    const LayerId added = copy.add_pixel_layer(varied_image(31, 17, 3, 5), "Added", 0);
    CHECK_FALSE(document.contains(added));
    for (const LayerId id : document.layer_ids()) {
        CHECK(id != added);
    }
    CHECK(same_state(snapshot(document), state));
    CHECK(document.history().size() == steps);
    REQUIRE(document.can_redo());
    document.redo();
    CHECK(copy.layer(top).name() == "Top");
    CHECK(document.layer(top).name() == "Renamed");

    // Undo in the copy goes back to the state it was copied from, and no further.
    copy.undo();
    copy.undo();
    CHECK(same_state(snapshot(copy), state));
    CHECK_FALSE(copy.can_undo());
    CHECK(same_samples(*copy.render(), *composite));
}

TEST_CASE("a new step after undo discards the undone steps", "[document][history]") {
    Document document(varied_image(31, 17, 3, 1));
    const LayerId id = document.layer_at(0).id();
    document.rename_layer(id, "One");
    document.rename_layer(id, "Two");
    document.rename_layer(id, "Three");
    document.undo();
    document.undo();
    CHECK(document.history().size() == 3);
    CHECK(document.history_position() == 1);
    document.set_layer_opacity(id, 0.5);
    REQUIRE(document.history().size() == 2);
    CHECK(document.history()[0].description == "Rename the layer 'Image' to 'One'");
    CHECK(document.history()[1].kind == StepKind::set_opacity);
    CHECK_FALSE(document.can_redo());
}

TEST_CASE("each step keeps the time it was recorded at", "[document][history]") {
    using starbench::StepTime;
    using std::chrono::seconds;
    Document document(varied_image(31, 17, 3, 1));
    const LayerId id = document.layer_at(0).id();

    // Without a clock of its own the document asks the system clock.
    const StepTime before = std::chrono::system_clock::now();
    document.rename_layer(id, "One");
    const StepTime after = std::chrono::system_clock::now();
    REQUIRE(document.history()[0].recorded.has_value());
    CHECK(*document.history()[0].recorded >= before);
    CHECK(*document.history()[0].recorded <= after);

    // A clock of the caller's: each step takes its time, undo and redo keep them.
    StepTime now = StepTime{} + seconds(1'800'000'000);
    document.set_step_clock([&now] { return now; });
    now += seconds(5);
    document.rename_layer(id, "Two");
    now += seconds(7);
    document.set_layer_opacity(id, 0.5);
    const StepTime start = StepTime{} + seconds(1'800'000'000);
    REQUIRE(document.history().size() == 3);
    CHECK(document.history()[1].recorded == start + seconds(5));
    CHECK(document.history()[2].recorded == start + seconds(12));
    document.undo();
    document.redo();
    CHECK(document.history()[2].recorded == start + seconds(12));

    // A new step after undo is recorded at its own time.
    document.undo();
    now += seconds(30);
    document.set_layer_opacity(id, 0.25);
    REQUIRE(document.history().size() == 3);
    CHECK(document.history()[2].recorded == start + seconds(42));

    // An editing run of an adjustment layer is one step, at the time it began.
    const Process& stretch = process("midtone_stretch");
    const LayerId adjustment =
        document.add_adjustment_layer(stretch, stretch_parameters(0.0, 0.5, 1.0), "Stretch", 1);
    now += seconds(60);
    document.set_adjustment_parameters(adjustment, stretch_parameters(0.0, 0.4, 1.0),
                                       starbench::ParameterEdit::continue_step);
    const std::size_t run = document.history().size() - 1;
    CHECK(document.history()[run].recorded == start + seconds(102));
    now += seconds(3);
    document.set_adjustment_parameters(adjustment, stretch_parameters(0.0, 0.3, 1.0),
                                       starbench::ParameterEdit::continue_step);
    REQUIRE(document.history().size() == run + 1);
    CHECK(document.history()[run].recorded == start + seconds(102));

    // Copies take the clock along, also a copy of the current state.
    Document copy = document;
    Document fresh = document.copy_of_current_state();
    now += seconds(1);
    copy.rename_layer(id, "Copy");
    fresh.rename_layer(id, "Fresh");
    CHECK(copy.history().back().recorded == start + seconds(106));
    CHECK(fresh.history().back().recorded == start + seconds(106));

    // A step that no document recorded has no time.
    CHECK_FALSE(starbench::HistoryStep{}.recorded.has_value());
}

TEST_CASE("the active layer is restored as the user left each state", "[document][history]") {
    Document document(varied_image(31, 17, 3, 1));
    const LayerId bottom = document.layer_at(0).id();
    const LayerId top = document.add_pixel_layer(varied_image(31, 17, 3, 2), "Top", 1);
    CHECK(document.active_layer() == top);
    document.set_active_layer(bottom);
    document.rename_layer(top, "Renamed");
    document.set_active_layer(top);
    document.undo();
    // As it was before the renaming: the bottom layer active.
    CHECK(document.active_layer() == bottom);
    document.redo();
    CHECK(document.active_layer() == top);
    document.undo();
    document.undo();
    // Before the layer was added.
    CHECK(document.active_layer() == bottom);
    document.redo();
    CHECK(document.active_layer() == bottom);
}

TEST_CASE("random sequences of operations round-trip through undo and redo",
          "[document][history]") {
    for (const unsigned seed : {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U}) {
        CAPTURE(seed);
        const std::size_t channels = seed % 2 == 0 ? 1 : 3;
        RandomSession session(seed, 11 + seed, 5 + seed % 3, channels);
        session.run(400);
    }
}

TEST_CASE("random sequences round-trip while a small budget moves images between tiers",
          "[document][history]") {
    for (const unsigned seed : {11U, 12U, 13U, 14U}) {
        CAPTURE(seed);
        const std::size_t channels = seed % 2 == 0 ? 1 : 3;
        const std::size_t bytes = (11 + seed) * (5 + seed % 3) * channels * sizeof(float);
        const auto directory =
            starbench::test::fresh_directory("random-tiers-" + std::to_string(seed));
        // Room for two images in memory; half of the steps recomputed, the others on disk.
        HistoryStorage storage(
            HistorySettings{.memory_budget = 2 * bytes,
                            .directory = seed % 2 == 0 ? directory : std::filesystem::path(),
                            .disk_budget = 10000 * bytes,
                            .recompute_limit = seed < 13 ? 0.0 : 1.0});
        {
            // Without a directory, added layers, masks and selections are dropped for good.
            RandomSession session(seed, 11 + seed, 5 + seed % 3, channels, storage, seed % 2 == 0);
            session.run(300);
        }
        storage.wait_until_idle();
        CHECK(storage.usage().disk == 0);
        CHECK(storage.usage().memory == 0);
    }
}

TEST_CASE("the history holds only the images that steps replaced", "[document][history]") {
    const std::size_t bytes = 31 * 17 * 3 * sizeof(float);
    const std::size_t mask_bytes = 31 * 17 * sizeof(float);
    Document document(varied_image(31, 17, 3, 1));
    const LayerId id = document.layer_at(0).id();
    CHECK(document.history_memory() == 0);

    // Steps without images cost no image memory.
    document.rename_layer(id, "Renamed");
    document.set_layer_opacity(id, 0.5);
    const LayerId copy = document.duplicate_layer(id);
    CHECK(document.history_memory() == 0);

    // A process step keeps the replaced samples.
    document.apply(process("midtone_stretch"), stretch_parameters(0.1, 0.3, 1.0),
                   Target{id, TargetPart::pixels});
    // The duplicate still shares the original samples, so the history holds nothing extra.
    CHECK(document.history_memory() == 0);
    document.remove_layer(copy);
    CHECK(document.history_memory() == bytes);
    document.apply(process("midtone_stretch"), stretch_parameters(0.1, 0.3, 1.0));
    CHECK(document.history_memory() == 2 * bytes);
    document.set_layer_mask(id, weight_image(31, 17, 1));
    document.set_layer_mask(id, weight_image(31, 17, 2));
    CHECK(document.history_memory() == 2 * bytes + mask_bytes);

    // Undo and redo allocate nothing: the memory moves between current and history.
    document.undo();
    CHECK(document.history_memory() == 2 * bytes + mask_bytes);
    document.redo();
    CHECK(document.history_memory() == 2 * bytes + mask_bytes);
}

TEST_CASE("without a history directory, states that cannot be recomputed are dropped oldest first",
          "[document][history]") {
    const std::size_t bytes = 31 * 17 * 3 * sizeof(float);
    // Steps of a process outside the process list cannot be recomputed.
    const OffsetProcess offset;
    HistorySettings settings;
    settings.memory_budget = 3 * bytes;
    HistoryStorage storage(settings);
    Document document(varied_image(31, 17, 3, 1), storage);
    CHECK(document.history_storage() == storage);
    std::vector<DocumentSnapshot> states{snapshot(document)};
    for (int i = 0; i < 6; ++i) {
        document.apply(offset, offset.with_offset(0.01 * (i + 1)));
        storage.wait_until_idle();
        states.push_back(snapshot(document));
        CHECK(document.history_memory() <= 3 * bytes);
        CHECK(storage.usage().memory <= 3 * bytes);
    }
    CHECK(document.history().size() == 6);
    CHECK(document.process_sequence().steps.size() == 6);
    CHECK(document.state_info(2).location == StateLocation::unavailable);
    CHECK(document.state_info(3).location == StateLocation::memory);
    // Three states back are held.
    for (std::size_t back = 1; back <= 3; ++back) {
        REQUIRE(document.can_undo());
        document.undo();
        CHECK(same_state(snapshot(document), states[6 - back]));
    }
    CHECK_FALSE(document.can_undo());
    CHECK_THROWS_MATCHES(document.undo(), DocumentError,
                         MessageMatches(ContainsSubstring("cannot be undone any more")));
    while (document.can_redo()) {
        document.redo();
    }
    CHECK(document.history_position() == 6);

    // A smaller budget trims soon; the states used least recently go first.
    document.undo();
    document.undo();
    HistorySettings smaller = storage.settings();
    smaller.memory_budget = bytes;
    storage.set_settings(smaller);
    storage.wait_until_idle();
    CHECK(document.history_memory() <= bytes);
    CHECK_FALSE(document.can_undo());
    CHECK(document.can_redo());
    document.redo();
    CHECK(same_state(snapshot(document), states[5]));
    CHECK_FALSE(document.can_redo());
    CHECK_THROWS_MATCHES(document.redo(), DocumentError,
                         MessageMatches(ContainsSubstring("cannot be redone any more")));

    // No budget: no undo of such steps, but the steps stay.
    smaller.memory_budget = 0;
    storage.set_settings(smaller);
    storage.wait_until_idle();
    CHECK(document.history_memory() == 0);
    CHECK_FALSE(document.can_undo());
    CHECK_FALSE(document.can_redo());
    document.apply(offset, offset.with_offset(0.5));
    storage.wait_until_idle();
    CHECK_FALSE(document.can_undo());
    CHECK(document.history().size() == 6);
    CHECK(document.history_memory() == 0);
    // Steps without images can still be undone with budget 0.
    document.rename_layer(document.layer_at(0).id(), "Cheap");
    storage.wait_until_idle();
    CHECK(document.can_undo());
}

TEST_CASE("process sequences hold the replayable steps as plain data", "[document][history]") {
    Document document(varied_image(31, 17, 3, 1));
    const LayerId id = document.layer_at(0).id();
    const ParameterSet first = stretch_parameters(0.05, 0.3, 0.95);
    const ParameterSet second = process("arcsinh_stretch").default_parameters();
    document.apply(process("midtone_stretch"), first);
    document.rename_layer(id, "Renamed");
    document.set_selection(weight_image(31, 17, 1));
    document.apply(process("arcsinh_stretch"), second);
    document.clear_selection();

    const ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 2);
    CHECK(sequence.steps[0].process == "midtone_stretch");
    CHECK(sequence.steps[0].label == "Histogram Stretch on 'Image'");
    CHECK(sequence.steps[1].process == "arcsinh_stretch");
    CHECK(sequence.steps[1].label == "Arcsinh Stretch on 'Renamed'");
    CHECK(sequence.steps[0].parameter_set(process("midtone_stretch")) == first);
    CHECK(sequence.steps[1].parameter_set(process("arcsinh_stretch")) == second);
    // The three points, Each channel by itself, the points of green and blue and those of the
    // single channels' own stretches.
    REQUIRE(sequence.steps[0].parameters.size() == 19);
    CHECK(sequence.steps[0].parameters[0].parameter == "black_point");
    CHECK(sequence.steps[0].parameters[0].value == starbench::ParameterValue{0.05});

    // A range of the history.
    const auto part = starbench::process_sequence(document.history().subspan(1, 3));
    REQUIRE(part.steps.size() == 1);
    CHECK(part.steps[0] == sequence.steps[1]);
    // Only the applied steps.
    document.undo();
    document.undo();
    CHECK(document.process_sequence().steps.size() == 1);
    CHECK(starbench::process_sequence(document.history()).steps.size() == 2);

    // Every value survives a text round trip, as a file would store it.
    for (const ProcessStep& step : sequence.steps) {
        const Process& owner = process(step.process.c_str());
        ParameterSet read = owner.default_parameters();
        for (const auto& assignment : step.parameters) {
            const ParameterSet set = step.parameter_set(owner);
            read.set_from_text(assignment.parameter, set.to_text(assignment.parameter));
        }
        CHECK(read == step.parameter_set(owner));
    }

    // Parameters the step does not list keep their defaults; unknown ones are refused.
    ProcessStep partial{.process = "midtone_stretch",
                        .label = "",
                        .parameters = {},
                        .selection_combination = {},
                        .on_selection = false};
    CHECK(partial.parameter_set(process("midtone_stretch")) ==
          process("midtone_stretch").default_parameters());
    partial.parameters.push_back({"gamma", 2.0});
    CHECK_THROWS_AS(partial.parameter_set(process("midtone_stretch")), ParameterError);
    CHECK_THROWS_AS(partial.parameter_set(process("auto_stretch")), ParameterError);
}

TEST_CASE("replay gives another document the same result", "[document][history]") {
    const Image image = varied_image(61, 37, 3, 1);
    Document source(image);
    const LayerId source_id = source.layer_at(0).id();
    source.apply(process("midtone_stretch"), stretch_parameters(0.05, 0.3, 0.95));
    source.set_layer_opacity(source_id, 0.5);
    source.apply(process("arcsinh_stretch"), process("arcsinh_stretch").default_parameters());
    source.apply(process("auto_stretch"), process("auto_stretch").default_parameters());
    const ProcessSequence sequence = source.process_sequence();
    REQUIRE(sequence.steps.size() == 3);

    Document target(image);
    const LayerId target_id = target.layer_at(0).id();
    const auto original = target.layer_at(0).pixels();
    target.replay(sequence);
    CHECK(same_samples(*target.layer(target_id).pixels(), *source.layer(source_id).pixels()));
    REQUIRE(target.history().size() == 3);
    for (const auto& step : target.history()) {
        CHECK(step.kind == StepKind::process);
        CHECK(step.replayable);
        CHECK(step.target == Target{target_id, TargetPart::pixels});
    }
    CHECK(target.process_sequence() == sequence);
    // Each replayed step can be undone on its own.
    target.undo();
    target.undo();
    target.undo();
    CHECK(target.layer_at(0).pixels() == original);

    // Onto a mask, with an explicit target.
    Document masked(image);
    const LayerId masked_id = masked.layer_at(0).id();
    const Image mask = weight_image(61, 37, 3);
    masked.set_layer_mask(masked_id, mask);
    ProcessSequence stretch_only;
    stretch_only.steps.push_back(sequence.steps[0]);
    masked.replay(stretch_only, Target{masked_id, TargetPart::mask});
    Image expected = mask;
    process("midtone_stretch").apply(expected, stretch_parameters(0.05, 0.3, 0.95));
    CHECK(same_samples(*masked.layer(masked_id).mask(), expected));
    CHECK(masked.history().back().description == "Histogram Stretch on the mask of 'Image'");

    // An empty sequence does nothing.
    masked.replay(ProcessSequence{});
    CHECK(masked.history().size() == 2);
}

TEST_CASE("steps with point lists and texts are undone, recomputed, stored and replayed",
          "[document][history]") {
    const Image image = varied_image(29, 13, 3, 5);
    ParameterSet curve = process("curves").default_parameters();
    curve.set_from_text("points", "0,0; 0.3,0.45; 0.8,0.85; 1,1");
    curve.set_from_text("acts_on", "luminance");
    ParameterSet formula = process("pixel_math").default_parameters();
    formula.set("expression",
                std::string("if(v > median(v), sqrt(v), v)\n\t* by_channel(1, 0.9, 1.1)"));
    ParameterSet second_curve = process("curves").default_parameters();
    second_curve.set("points", starbench::PointList{{0.1, 0.0}, {1.0, 0.9}});

    const std::size_t bytes = 29 * 13 * 3 * sizeof(float);
    for (const bool to_disk : {false, true}) {
        CAPTURE(to_disk);
        const auto directory = starbench::test::fresh_directory("lists-and-texts");
        // Nothing stays in memory: the replaced images are recomputed or written to disk.
        HistoryStorage storage(
            HistorySettings{.memory_budget = 0,
                            .directory = to_disk ? directory : std::filesystem::path(),
                            .disk_budget = 100 * bytes,
                            .recompute_limit = to_disk ? 0.0 : 1000.0});
        Document document(image, storage);
        std::vector<DocumentSnapshot> states{snapshot(document)};
        document.apply(process("curves"), curve);
        states.push_back(snapshot(document));
        document.apply(process("pixel_math"), formula);
        states.push_back(snapshot(document));
        document.apply(process("curves"), second_curve);
        states.push_back(snapshot(document));
        storage.wait_until_idle();
        CHECK(storage.usage().memory == 0);
        CHECK((storage.usage().disk > 0) == to_disk);

        while (document.can_undo()) {
            document.undo();
            storage.wait_until_idle();
            REQUIRE(same_state(snapshot(document), states[document.history_position()]));
        }
        while (document.can_redo()) {
            document.redo();
            storage.wait_until_idle();
            REQUIRE(same_state(snapshot(document), states[document.history_position()]));
        }

        // The sequence holds the values; as text, as a file would store them, they read back
        // the same.
        const ProcessSequence sequence = document.process_sequence();
        REQUIRE(sequence.steps.size() == 3);
        CHECK(sequence.steps[0].parameter_set(process("curves")) == curve);
        CHECK(sequence.steps[1].parameter_set(process("pixel_math")) == formula);
        CHECK(sequence.steps[2].parameter_set(process("curves")) == second_curve);
        ProcessSequence read_back = sequence;
        for (ProcessStep& step : read_back.steps) {
            const Process& owner = process(step.process.c_str());
            const ParameterSet set = step.parameter_set(owner);
            ParameterSet read = owner.default_parameters();
            for (auto& assignment : step.parameters) {
                read.set_from_text(assignment.parameter, set.to_text(assignment.parameter));
                assignment.value = read.value(assignment.parameter);
            }
            CHECK(read == set);
        }
        CHECK(read_back == sequence);

        // Replayed on another document: the same result.
        Document other(image);
        other.replay(read_back);
        CHECK(same_samples(*other.layer_at(0).pixels(), *document.layer_at(0).pixels()));
    }
}

TEST_CASE("replay is all or nothing", "[document][history]") {
    const OffsetProcess offset;
    const OffsetProcess widen("test_widen", false);
    const starbench::ProcessResolver resolver = [&](std::string_view identifier) -> const Process* {
        if (identifier == "test_offset") {
            return &offset;
        }
        if (identifier == "test_widen") {
            return &widen;
        }
        return starbench::find_process(identifier);
    };
    Document document(varied_image(201, 77, 3, 1));
    document.apply(process("midtone_stretch"), stretch_parameters(0.1, 0.3, 1.0));
    document.undo();
    const auto before = snapshot(document);
    const std::size_t steps = document.history().size();
    const auto check_untouched = [&] {
        CHECK(same_state(snapshot(document), before));
        CHECK(document.history().size() == steps);
        CHECK(document.history_position() == 0);
        CHECK(document.can_redo());
    };

    ProcessStep good = ProcessStep::from_parameters(offset.with_offset(0.25), "Offset");
    ProcessStep failing = good;
    failing.parameters[1].value = true;

    // A failing step after a good one: the good one is not kept.
    const std::size_t runs = offset.runs();
    CHECK_THROWS_MATCHES(
        document.replay(ProcessSequence{{good, good, failing}}, ExecutionContext{}, resolver),
        ProcessError, MessageMatches(ContainsSubstring("failing as the test asked")));
    CHECK(offset.runs() == runs + 3);
    check_untouched();

    // Problems found before anything runs.
    ProcessStep unknown = good;
    unknown.process = "no_such_process";
    CHECK_THROWS_MATCHES(
        document.replay(ProcessSequence{{good, unknown}}, ExecutionContext{}, resolver),
        ProcessError,
        MessageMatches(ContainsSubstring("The sequence uses the process 'no_such_process', "
                                         "which this version of Starbench does not have.")));
    ProcessStep out_of_range = good;
    out_of_range.parameters[0].value = 20.0;
    CHECK_THROWS_AS(
        document.replay(ProcessSequence{{good, out_of_range}}, ExecutionContext{}, resolver),
        ParameterError);
    ProcessStep bad_combination =
        ProcessStep::from_parameters(stretch_parameters(0.1, 0.3, 1.0), "Stretch");
    bad_combination.parameters[0].value = 0.9;
    bad_combination.parameters[2].value = 0.5;
    CHECK_THROWS_AS(
        document.replay(ProcessSequence{{good, bad_combination}}, ExecutionContext{}, resolver),
        ParameterError);
    // A step that changes the size cannot act on an explicit target (replay without a target
    // applies it to the whole image).
    ProcessStep changes_size = ProcessStep::from_parameters(widen.default_parameters(), "Widen");
    CHECK_THROWS_MATCHES(document.replay(ProcessSequence{{good, changes_size}}, document.target(),
                                         ExecutionContext{}, resolver),
                         ProcessError, MessageMatches(ContainsSubstring("changes the image size")));
    // A whole-image step that fails after a good step on a layer: neither is kept.
    starbench::ParameterSet too_far = process("crop").default_parameters();
    too_far.set("left", std::int64_t{500});
    const ProcessStep crop_too_far = ProcessStep::from_parameters(too_far, "Crop");
    CHECK_THROWS_MATCHES(
        document.replay(ProcessSequence{{good, crop_too_far}}, ExecutionContext{}, resolver),
        ProcessError, MessageMatches(ContainsSubstring("the image is 201 x 77 pixels")));
    // Without the resolver, the test process is unknown.
    CHECK_THROWS_AS(document.replay(ProcessSequence{{good}}), ProcessError);
    CHECK(offset.runs() == runs + 4);
    check_untouched();

    // Cancelled in the second step.
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    // One thread: the calling thread reports the progress of every block.
    context.thread_limit = 1;
    context.progress = [&](double fraction) {
        if (fraction > 0.6) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(document.replay(ProcessSequence{{good, good}}, context, resolver),
                    ProcessCancelled);
    check_untouched();

    // A target without pixels.
    const auto adjustment = process("midtone_stretch").default_parameters();
    Document other(varied_image(21, 7, 1, 2));
    const LayerId adjustment_id =
        other.add_adjustment_layer(process("midtone_stretch"), adjustment, "Adjust", 1);
    CHECK_THROWS_AS(
        other.replay(ProcessSequence{{good}}, Target{adjustment_id}, ExecutionContext{}, resolver),
        DocumentError);
    CHECK(other.history().size() == 1);
}

TEST_CASE("a replay that fails gives no layer identifier away", "[document][history]") {
    const OffsetProcess offset;
    const starbench::ProcessResolver resolver = [&](std::string_view identifier) -> const Process* {
        return identifier == "test_offset" ? &offset : starbench::find_process(identifier);
    };
    Document document(varied_image(64, 48, 3, 3));
    // A step that keeps its model as a new layer.
    const Process& removal = process("gradient_removal");
    static_cast<void>(document.apply_keeping_model(removal, removal.default_parameters(),
                                                   starbench::ModelKept::layer));
    REQUIRE(document.history().back().process);
    const ProcessStep as_layer = *document.history().back().process;
    document.undo();
    ProcessStep failing = ProcessStep::from_parameters(offset.with_offset(0.25), "Offset");
    failing.parameters[1].value = true;

    // The layer the document would add next.
    Document copy = document.copy_of_current_state();
    const LayerId next = copy.add_pixel_layer(varied_image(64, 48, 3, 4), "Next", 1);
    CHECK_THROWS_AS(
        document.replay(ProcessSequence{{as_layer, failing}}, ExecutionContext{}, resolver),
        ProcessError);
    CHECK(document.add_pixel_layer(varied_image(64, 48, 3, 4), "Next", 1) == next);

    // A replay that succeeds gives the identifiers that applying its steps gives.
    document.undo();
    Document applied = document.copy_of_current_state();
    static_cast<void>(applied.apply_keeping_model(removal, removal.default_parameters(),
                                                  starbench::ModelKept::layer));
    document.replay(ProcessSequence{{as_layer}}, ExecutionContext{}, resolver);
    REQUIRE(document.layer_count() == 2);
    CHECK(document.layer_at(1).id() == applied.layer_at(1).id());
    // And the next layer gets the identifier after it, not the one the replay took.
    CHECK(document.add_pixel_layer(varied_image(64, 48, 3, 4), "After", 2) ==
          applied.add_pixel_layer(varied_image(64, 48, 3, 4), "After", 2));
}
