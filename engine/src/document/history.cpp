// SPDX-License-Identifier: GPL-3.0-or-later

// The history of a document: recording steps as stored states, restoring a stored state for
// undo and redo, and the queries about the states. Where the images of the states are kept is
// decided by the history storage (history_store.cpp).

#include "document/document_implementation.h"

#include <starbench/project_file.h>
#include <starbench/version.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace starbench {

using detail::DocumentAccess;
using detail::DocumentState;
using detail::HistoryImage;
using detail::RecordMap;
using detail::StoredLayer;
using detail::StoredState;

// Recording relies on moving states and steps into reserved space without any exception.
static_assert(std::is_nothrow_move_constructible_v<DocumentState>);
static_assert(std::is_nothrow_move_assignable_v<DocumentState>);
static_assert(std::is_nothrow_move_constructible_v<StoredState>);
static_assert(std::is_nothrow_move_assignable_v<StoredState>);
static_assert(std::is_nothrow_move_constructible_v<HistoryStep>);

namespace detail {

std::vector<const HistoryImage*> records_of(const StoredState& state) {
    std::vector<const HistoryImage*> records;
    const auto add = [&](const std::shared_ptr<HistoryImage>& record) {
        if (record && std::find(records.begin(), records.end(), record.get()) == records.end()) {
            records.push_back(record.get());
        }
    };
    for (const StoredLayer& layer : state.layers) {
        add(layer.pixels);
        add(layer.mask);
    }
    add(state.selection);
    return records;
}

} // namespace detail

namespace {

const std::shared_ptr<HistoryImage>* find_record(const RecordMap& records, const Image* image) {
    for (const auto& [known, record] : records) {
        if (known == image) {
            return &record;
        }
    }
    return nullptr;
}

/// A copy of a layer without its images, with the same revision.
std::shared_ptr<const Layer> properties_of(const Layer& layer) {
    auto copy = std::make_shared<Layer>(layer);
    DocumentAccess::set_pixels(*copy, nullptr);
    DocumentAccess::set_mask(*copy, nullptr);
    return copy;
}

/// The records of the images of the current state, from its stored form.
RecordMap current_records(const DocumentState& state, const StoredState& stored) {
    RecordMap records;
    for (std::size_t i = 0; i < state.layers.size(); ++i) {
        if (const auto& pixels = state.layers[i]->pixels()) {
            records.emplace_back(pixels.get(), stored.layers[i].pixels);
        }
        if (const auto& mask = state.layers[i]->mask()) {
            records.emplace_back(mask.get(), stored.layers[i].mask);
        }
    }
    if (state.selection) {
        records.emplace_back(state.selection->image().get(), stored.selection);
    }
    return records;
}

} // namespace

Document::Implementation::~Implementation() {
    current_state = {};
    // Newest first: each record releases the input of its recipe while an older state still
    // holds it, so no chain of records is destroyed recursively.
    while (!states.empty()) {
        states.pop_back();
    }
    if (store) {
        store->request_trim();
    }
}

void Document::Implementation::start(DocumentState state) {
    state.metadata_revision = next_revision++;
    RecordMap records;
    const StoredState empty;
    states.push_back(store_state(state, empty, records, {}, {}));
    current_state = std::move(state);
    current_changed();
}

StoredState
Document::Implementation::store_state(const DocumentState& state, const StoredState& previous,
                                      RecordMap& records,
                                      std::span<const detail::PendingRecipe> recipes,
                                      std::span<const std::shared_ptr<const Image>> intermediates) {
    const auto record_for = [&](const std::shared_ptr<const Image>& image) {
        std::shared_ptr<HistoryImage> result;
        if (!image) {
            return result;
        }
        if (const auto* known = find_record(records, image.get())) {
            return *known;
        }
        std::optional<detail::Recipe> made_by;
        const auto recipe =
            std::find_if(recipes.begin(), recipes.end(), [&](const detail::PendingRecipe& made) {
                return made.result == image.get();
            });
        if (recipe != recipes.end()) {
            const auto* input = find_record(records, recipe->input);
            const auto* selection =
                recipe->selection != nullptr ? find_record(records, recipe->selection) : nullptr;
            if (input != nullptr && (recipe->selection == nullptr || selection != nullptr)) {
                made_by = detail::Recipe{.input = *input,
                                         .selection = selection != nullptr ? *selection : nullptr,
                                         .selection_inverted = recipe->selection_inverted,
                                         .metadata = recipe->metadata,
                                         .process = recipe->process,
                                         .parameters = *recipe->parameters,
                                         .seconds = recipe->seconds,
                                         .mask = recipe->mask};
            }
        }
        result = store->add(image, std::move(made_by));
        records.emplace_back(image.get(), result);
        return result;
    };

    // Images made on the way come first, so that the recipes of the state's images find them.
    for (const auto& image : intermediates) {
        static_cast<void>(record_for(image));
    }

    StoredState stored;
    stored.width = state.width;
    stored.height = state.height;
    stored.channels = state.channels;
    stored.layers.reserve(state.layers.size());
    for (const auto& layer : state.layers) {
        StoredLayer entry;
        const std::uint64_t revision = DocumentAccess::revision(*layer);
        for (const StoredLayer& before : previous.layers) {
            if (DocumentAccess::revision(*before.properties) == revision) {
                entry.properties = before.properties;
                break;
            }
        }
        if (!entry.properties) {
            entry.properties = properties_of(*layer);
        }
        entry.pixels = record_for(layer->pixels());
        entry.mask = record_for(layer->mask());
        stored.layers.push_back(std::move(entry));
    }
    if (state.selection) {
        stored.selection = record_for(state.selection->image());
        stored.selection_inverted = state.selection->inverted();
        stored.selection_enabled = state.selection->enabled();
    }
    stored.metadata = state.metadata;
    stored.metadata_revision = state.metadata_revision;
    stored.active = state.active;
    stored.mask_selected = state.mask_selected;
    return stored;
}

void Document::Implementation::record(std::vector<detail::Change> changes,
                                      const ExecutionContext& context) {
    if (changes.empty()) {
        return;
    }
    // Every clipped layer keeps a base: where a step took it away, the layer is released in the
    // same step (see "Clipping" in starbench/document.h).
    for (detail::Change& change : changes) {
        release_unbased(change.state.layers);
    }
    // Metadata that is not the metadata of the state before gets a revision of its own, for the
    // render cache (DocumentState::metadata_revision), whichever step replaced it. Both are
    // alive here, so equal addresses mean the same metadata.
    const DocumentState* before = &current_state;
    for (detail::Change& change : changes) {
        if (change.step.process) {
            auto& switches = change.step.visibility.emplace();
            for (const auto& layer : before->layers) {
                if (!layer->visible()) {
                    switches.hidden.push_back(layer->id());
                }
                if (layer->mask() && !layer->mask_enabled()) {
                    switches.disabled_masks.push_back(layer->id());
                }
            }
        }
        if (change.state.metadata != before->metadata) {
            change.state.metadata_revision = next_revision++;
        } else {
            change.state.metadata_revision = before->metadata_revision;
        }
        before = &change.state;
    }
    // Everything that can fail happens here, before anything changes: the stored states are
    // made, with new records for the new images.
    RecordMap records = current_records(current_state, states[current_position]);
    std::vector<StoredState> stored;
    stored.reserve(changes.size());
    for (const detail::Change& change : changes) {
        const StoredState& previous = stored.empty() ? states[current_position] : stored.back();
        stored.push_back(
            store_state(change.state, previous, records, change.recipes, change.intermediates));
    }
    steps.reserve(current_position + changes.size());
    states.reserve(current_position + 1 + changes.size());
    // A step may change the visibility of a layer it keeps (flatten_image shows the layer it
    // keeps), or switch its mask on (a mask that is set is on); the states that are kept take
    // it, as after any change of visibility, since undo and redo leave visibility and the switch
    // of masks as they are.
    std::vector<StoredState*> targets;
    targets.reserve(current_position + 1 + stored.size());
    for (std::size_t i = 0; i <= current_position; ++i) {
        targets.push_back(&states[i]);
    }
    for (StoredState& state : stored) {
        targets.push_back(&state);
    }
    std::vector<detail::VisibilityChange> visibility =
        visibility_changes(changes.back().state, stored.back(), targets);
    // The steps of one call are recorded at one moment.
    const StepTime now = clock ? clock() : std::chrono::system_clock::now();
    for (detail::Change& change : changes) {
        change.step.recorded = now;
        change.step.program = version();
    }

    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    // From here on nothing throws: the visibility is aligned, the undone steps are destroyed,
    // newest first, and the new ones are moved into the reserved space.
    apply_visibility(visibility);
    while (states.size() > current_position + 1) {
        states.pop_back();
    }
    while (steps.size() > current_position) {
        steps.pop_back();
    }
    for (std::size_t i = 0; i < changes.size(); ++i) {
        states.push_back(std::move(stored[i]));
        steps.push_back(std::move(changes[i].step));
    }
    current_state = std::move(changes.back().state);
    current_position = steps.size();
    current_changed();
}

void Document::Implementation::record(DocumentState state, HistoryStep step,
                                      const ExecutionContext& context) {
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state), std::move(step), {}, {}});
    record(std::move(changes), context);
}

bool Document::Implementation::continues_parameter_step(LayerId id) const {
    if (current_position == 0 || current_position != steps.size()) {
        return false;
    }
    const HistoryStep& last = steps.back();
    return last.kind == StepKind::set_adjustment_parameters && last.target &&
           last.target->layer == id;
}

void Document::Implementation::replace_last_state(DocumentState state) {
    if (state.metadata != current_state.metadata) {
        state.metadata_revision = next_revision++;
    }
    // Made before anything changes; the state before the step gives the properties of the layers
    // that are unchanged, the current one the records of the images, which stay the same.
    RecordMap records = current_records(current_state, states[current_position]);
    StoredState stored = store_state(state, states[current_position - 1], records, {}, {});
    states[current_position] = std::move(stored);
    current_state = std::move(state);
    current_changed();
}

void Document::Implementation::remove_last_step(DocumentState state) noexcept {
    states.pop_back();
    steps.pop_back();
    --current_position;
    // The active layer is not a step: it stays where the user left it.
    StoredState& stored = states[current_position];
    stored.active = state.active;
    stored.mask_selected = state.mask_selected;
    state.metadata_revision =
        state.metadata == stored.metadata ? stored.metadata_revision : next_revision++;
    current_state = std::move(state);
    current_changed();
}

DocumentState Document::Implementation::materialize(const StoredState& stored,
                                                    const ExecutionContext& context) const {
    // Layers the current state has unchanged (same revision) are taken as they are; the others
    // are made from their properties and restored images.
    std::vector<std::shared_ptr<const Layer>> unchanged(stored.layers.size());
    std::size_t restores = stored.selection ? 1U : 0U;
    for (std::size_t i = 0; i < stored.layers.size(); ++i) {
        const std::uint64_t revision = DocumentAccess::revision(*stored.layers[i].properties);
        for (const auto& layer : current_state.layers) {
            if (DocumentAccess::revision(*layer) == revision) {
                unchanged[i] = layer;
                break;
            }
        }
        if (!unchanged[i]) {
            restores += (stored.layers[i].pixels ? 1U : 0U) + (stored.layers[i].mask ? 1U : 0U);
        }
    }
    std::size_t done = 0;
    const auto restore = [&](const std::shared_ptr<HistoryImage>& record) {
        const auto count = static_cast<double>(restores);
        const ExecutionContext part =
            context.part(static_cast<double>(done) / count, static_cast<double>(done + 1) / count);
        ++done;
        return store->restore(record, part);
    };

    DocumentState state;
    state.width = stored.width;
    state.height = stored.height;
    state.channels = stored.channels;
    state.layers.reserve(stored.layers.size());
    for (std::size_t i = 0; i < stored.layers.size(); ++i) {
        if (unchanged[i]) {
            state.layers.push_back(unchanged[i]);
            continue;
        }
        const StoredLayer& entry = stored.layers[i];
        auto layer = std::make_shared<Layer>(*entry.properties);
        if (entry.pixels) {
            DocumentAccess::set_pixels(*layer, restore(entry.pixels));
        }
        if (entry.mask) {
            DocumentAccess::set_mask(*layer, restore(entry.mask));
        }
        state.layers.push_back(std::move(layer));
    }
    if (stored.selection) {
        state.selection = DocumentAccess::make_selection(
            restore(stored.selection), stored.selection_inverted, stored.selection_enabled);
    }
    state.metadata = stored.metadata;
    state.metadata_revision = stored.metadata_revision;
    state.active = stored.active;
    state.mask_selected = stored.mask_selected;
    context.report_progress(1.0);
    return state;
}

void Document::Implementation::move_to(std::size_t position, const ExecutionContext& context,
                                       const char* unavailable) {
    DocumentState state;
    std::vector<detail::VisibilityChange> visibility;
    {
        // Checked and held at once: the background thread cannot drop for good what the restore
        // needs between the check and the restore (see "Holds" in history_store.h).
        std::optional<detail::HistoryHold> held = store->hold(detail::records_of(states[position]));
        if (!held) {
            throw DocumentError(unavailable);
        }
        try {
            state = materialize(states[position], context);
            // Visibility and the switch of masks are not steps: the layers that the state being
            // left holds as well keep the look they have in it. The stored states agree with the
            // current one on the look already (see visibility_changes), so this changes nothing
            // unless they do not.
            std::unordered_map<LayerId, detail::Look> looks;
            for (const auto& layer : current_state.layers) {
                looks.emplace(layer->id(), detail::look_of(*layer));
            }
            for (auto& layer : state.layers) {
                const auto found = looks.find(layer->id());
                if (found == looks.end()) {
                    continue;
                }
                if (found->second != detail::look_of(*layer)) {
                    layer = visibility_copy(*layer, found->second);
                }
            }
            // The layers that only the new state holds have the look stored with it; the
            // other stored states take it too, so that every way back to them gives the same.
            std::vector<StoredState*> targets;
            targets.reserve(states.size());
            for (StoredState& target : states) {
                targets.push_back(&target);
            }
            visibility = visibility_changes(state, states[position], targets);
        } catch (...) {
            // Images restored before the failure are in memory; the storage moves them out again
            // if they exceed its budget.
            held.reset();
            store->request_trim();
            throw;
        }
    }
    apply_visibility(visibility);
    current_state = std::move(state);
    current_position = position;
    current_changed();
}

void Document::Implementation::change_visibility(DocumentState state) {
    std::vector<StoredState*> targets;
    targets.reserve(states.size());
    for (StoredState& target : states) {
        targets.push_back(&target);
    }
    std::vector<detail::VisibilityChange> visibility =
        visibility_changes(state, states[current_position], targets);
    // Nothing throws from here on. The images of the current state stay the same, so the
    // storage has nothing to learn.
    apply_visibility(visibility);
    current_state = std::move(state);
}

std::vector<detail::VisibilityChange>
Document::Implementation::visibility_changes(const DocumentState& state, const StoredState& stored,
                                             std::span<StoredState* const> targets) {
    std::unordered_map<LayerId, detail::Look> looks;
    for (const auto& layer : state.layers) {
        looks.emplace(layer->id(), detail::look_of(*layer));
    }
    // The properties each stored layer gets, by the properties it has, so that stored layers
    // that shared their properties share the new ones (with one revision for one layer).
    std::unordered_map<const Layer*, std::shared_ptr<const Layer>> replaced;
    for (std::size_t i = 0; i < state.layers.size(); ++i) {
        const Layer& layer = *state.layers[i];
        const Layer* before = stored.layers[i].properties.get();
        if (DocumentAccess::revision(*before) != DocumentAccess::revision(layer)) {
            replaced.emplace(before, properties_of(layer));
        }
    }
    std::vector<detail::VisibilityChange> changes;
    for (StoredState* target : targets) {
        for (StoredLayer& entry : target->layers) {
            const Layer* properties = entry.properties.get();
            if (const auto found = replaced.find(properties); found != replaced.end()) {
                changes.push_back(detail::VisibilityChange{&entry, found->second});
                continue;
            }
            const auto found = looks.find(properties->id());
            if (found == looks.end()) {
                continue;
            }
            if (found->second == detail::look_of(*properties)) {
                continue;
            }
            auto copy = std::make_shared<Layer>(*properties);
            DocumentAccess::set_visible(*copy, found->second.visible);
            DocumentAccess::set_mask_enabled(*copy, found->second.mask_enabled);
            DocumentAccess::set_revision_only(*copy, next_revision++);
            replaced.emplace(properties, copy);
            changes.push_back(detail::VisibilityChange{&entry, std::move(copy)});
        }
    }
    return changes;
}

void Document::Implementation::apply_visibility(
    std::vector<detail::VisibilityChange>& changes) noexcept {
    for (detail::VisibilityChange& change : changes) {
        change.layer->properties = std::move(change.properties);
    }
}

bool Document::Implementation::available(std::size_t position) const {
    return store->available(detail::records_of(states[position]));
}

void Document::Implementation::current_changed() const noexcept {
    try {
        store->touch(detail::records_of(states[current_position]));
    } catch (...) {
        // Only memory for the list can run out; the order of use is a preference.
    }
    store->request_trim();
}

Document Document::copy_of_current_state() const {
    const Implementation& self = implementation();
    auto copy = std::make_unique<Implementation>();
    copy->store = self.store;
    copy->clock = self.clock;
    // The stored form of the current state becomes the copy's first state: its records are
    // shared, so the storage counts every image once, and nothing is hashed or written again.
    copy->states.push_back(self.states[self.current_position]);
    copy->current_state = self.current_state;
    copy->next_layer_id = self.next_layer_id;
    copy->next_revision = self.next_revision;
    copy->cache = self.cache;
    copy->current_changed();
    return Document(std::move(copy));
}

Document Document::reduced_copy(std::size_t width, std::size_t height,
                                const std::function<Image(const Image& image)>& reduce,
                                const HistoryStorage& storage) const {
    const Implementation& self = implementation();
    const DocumentState& current = self.current();
    auto copy = std::make_unique<Implementation>();
    copy->store = detail::HistoryAccess::store(storage);
    copy->clock = self.clock;
    copy->next_layer_id = self.next_layer_id;
    copy->next_revision = self.next_revision;

    std::unordered_map<const Image*, std::shared_ptr<const Image>> reduced;
    const auto reduced_of = [&](const std::shared_ptr<const Image>& image,
                                std::size_t channels) -> std::shared_ptr<const Image> {
        if (!image) {
            return nullptr;
        }
        if (const auto found = reduced.find(image.get()); found != reduced.end()) {
            return found->second;
        }
        Image result = reduce(*image);
        if (result.width() != width || result.height() != height || result.channels() != channels) {
            throw DocumentError("A reduced copy of the image must be " + std::to_string(width) +
                                " x " + std::to_string(height) + " pixels with " +
                                std::to_string(channels) + " channels.");
        }
        auto shared = std::make_shared<const Image>(std::move(result));
        reduced.emplace(image.get(), shared);
        return shared;
    };
    DocumentState state = current;
    state.width = width;
    state.height = height;
    for (auto& layer : state.layers) {
        const auto changed = copy->changed_copy(*layer);
        DocumentAccess::set_pixels(*changed, reduced_of(layer->pixels(), current.channels));
        DocumentAccess::set_mask(*changed, reduced_of(layer->mask(), 1));
        layer = changed;
    }
    if (current.selection) {
        state.selection = DocumentAccess::make_selection(reduced_of(current.selection->image(), 1),
                                                         current.selection->inverted(),
                                                         current.selection->enabled());
    }
    copy->start(std::move(state));
    return Document(std::move(copy));
}

void Document::set_step_clock(StepClock clock) { implementation().clock = std::move(clock); }

// --- Queries of Document ------------------------------------------------------------------------

const ProjectArchive& Document::archive() const {
    static const ProjectArchive empty;
    const auto& stored = implementation().archive;
    return stored ? *stored : empty;
}

std::uint64_t Document::next_layer_id() const { return implementation().next_layer_id; }

void Document::reserve_layer_ids_through(LayerId id) {
    const auto number = static_cast<std::uint64_t>(id);
    if (number > largest_layer_id) {
        throw DocumentError("Invalid reserved layer identifier.");
    }
    auto& next = implementation().next_layer_id;
    next = std::max(next, number + 1);
}

void Document::set_archive(ProjectArchive archive) {
    implementation().archive = std::make_shared<const ProjectArchive>(std::move(archive));
}

std::vector<HistoryStep> Document::applied_steps() const {
    auto result = archive().steps;
    const auto applied = history().first(history_position());
    result.insert(result.end(), applied.begin(), applied.end());
    return result;
}

void Document::comment_step(std::size_t index, std::string text) {
    if (index < archive().steps.size()) {
        auto updated = archive();
        updated.steps[index].comment = std::move(text);
        set_archive(std::move(updated));
    } else {
        implementation().steps.at(index - archive().steps.size()).comment = std::move(text);
    }
}

void Document::link_step(std::size_t index, std::string identifier) {
    implementation().steps.at(index).workflow_step = std::move(identifier);
}

std::optional<std::size_t> snapshot_position(const Document& document,
                                             const ProjectSnapshot& snapshot) {
    const auto& saved = document.archive().steps;
    const auto live = document.history();
    const auto& prefix =
        snapshot.source ? snapshot.source->steps : snapshot.document->archive().steps;
    if (prefix.size() > saved.size() + live.size())
        return std::nullopt;
    // Comments and workflow links may change after a snapshot. Undo followed by an edit
    // can put a different step at the same position, even with the same description.
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const auto& a = prefix[i];
        const auto& b = i < saved.size() ? saved[i] : live[i - saved.size()];
        if (a.kind != b.kind || a.recorded != b.recorded || a.description != b.description ||
            a.target != b.target || a.process != b.process || a.visibility != b.visibility)
            return std::nullopt;
    }
    return prefix.size();
}

void Document::add_snapshot(std::string name, std::shared_ptr<const Image> composite) {
    if (name.empty() || !composite || composite->width() != width() ||
        composite->height() != height() || composite->channels() != channels()) {
        throw DocumentError("invalid snapshot name or composite");
    }
    auto snapshot = copy_of_current_state();
    snapshot.implementation().cache = {};
    snapshot.set_archive({applied_steps(), {}, archive().workflow});
    auto updated = archive();
    updated.snapshots.push_back(
        {std::move(name), std::make_shared<const Document>(std::move(snapshot)),
         std::move(composite),
         implementation().clock ? implementation().clock() : std::chrono::system_clock::now()});
    set_archive(std::move(updated));
}

std::span<const HistoryStep> Document::history() const { return implementation().steps; }

std::size_t Document::history_position() const { return implementation().current_position; }

bool Document::can_undo() const {
    const Implementation& self = implementation();
    return self.current_position > 0 && self.available(self.current_position - 1);
}

bool Document::can_redo() const {
    const Implementation& self = implementation();
    return self.current_position + 1 < self.states.size() &&
           self.available(self.current_position + 1);
}

void Document::undo(const ExecutionContext& context) {
    Implementation& self = implementation();
    if (self.current_position == 0) {
        throw DocumentError("There is nothing to undo.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    self.move_to(self.current_position - 1, context,
                 "The step cannot be undone any more: the history dropped the state before it to "
                 "stay within its memory budget, and it could neither be recomputed nor written "
                 "to disk.");
}

void Document::redo(const ExecutionContext& context) {
    Implementation& self = implementation();
    if (self.current_position + 1 == self.states.size()) {
        throw DocumentError("There is nothing to redo.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    self.move_to(self.current_position + 1, context,
                 "The step cannot be redone any more: the history dropped the state after it to "
                 "stay within its memory budget, and it could neither be recomputed nor written "
                 "to disk.");
}

bool Document::can_move_to(std::size_t position) const {
    const Implementation& self = implementation();
    return position < self.states.size() &&
           (position == self.current_position || self.available(position));
}

void Document::move_to(std::size_t position, const ExecutionContext& context) {
    Implementation& self = implementation();
    if (position >= self.states.size()) {
        throw DocumentError("The history has no state " + std::to_string(position) +
                            "; its states are numbered 0 to " +
                            std::to_string(self.states.size() - 1) + ".");
    }
    if (position == self.current_position) {
        return;
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    self.move_to(position, context,
                 "That state cannot be restored any more: the history dropped it to stay within "
                 "its memory budget, and it could neither be recomputed nor written to disk.");
}

ProcessSequence Document::process_sequence() const {
    const Implementation& self = implementation();
    return starbench::process_sequence(
        std::span<const HistoryStep>(self.steps).first(self.current_position));
}

StateInfo Document::state_info(std::size_t position) const {
    const Implementation& self = implementation();
    if (position >= self.states.size()) {
        throw DocumentError("The history has no state " + std::to_string(position) +
                            "; its states are numbered 0 to " +
                            std::to_string(self.states.size() - 1) + ".");
    }
    if (position == self.current_position) {
        return StateInfo{};
    }
    return self.store->info(detail::records_of(self.states[position]));
}

namespace {

/// The records of all states of a history, each once, except those of the state skipped.
std::vector<const HistoryImage*> all_records(const std::vector<StoredState>& states,
                                             const StoredState* skipped) {
    std::unordered_set<const HistoryImage*> seen;
    if (skipped != nullptr) {
        for (const HistoryImage* record : detail::records_of(*skipped)) {
            seen.insert(record);
        }
    }
    std::vector<const HistoryImage*> records;
    for (const StoredState& state : states) {
        for (const HistoryImage* record : detail::records_of(state)) {
            if (seen.insert(record).second) {
                records.push_back(record);
            }
        }
    }
    return records;
}

} // namespace

std::size_t Document::history_memory() const {
    const Implementation& self = implementation();
    return self.store->memory_of(all_records(self.states, &self.states[self.current_position]));
}

std::size_t Document::history_disk() const {
    const Implementation& self = implementation();
    return self.store->disk_of(all_records(self.states, nullptr));
}

HistoryStorage Document::history_storage() const {
    return detail::HistoryAccess::storage(implementation().store);
}

} // namespace starbench
