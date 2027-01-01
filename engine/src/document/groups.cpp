// SPDX-License-Identifier: GPL-3.0-or-later

// Groups of layers: how the stack is made of blocks, and the operations on groups (see "Groups"
// in starbench/document.h).

#include "document/document_implementation.h"

#include <starbench/document.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench {

using detail::DocumentAccess;
using detail::DocumentState;
using detail::LayerStack;
using detail::structure_step;

namespace {

std::string in_quotes(std::string_view text) { return "'" + std::string(text) + "'"; }

/// The position of the entry with the identifier above position, if there is one.
std::optional<std::size_t> find_above(const LayerStack& layers, std::size_t position, LayerId id) {
    for (std::size_t i = position + 1; i < layers.size(); ++i) {
        if (layers[i]->id() == id) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace

// --- The structure of the stack ---

HistoryStep detail::structure_step(StepKind kind, std::string description, LayerId layer) {
    return HistoryStep{.kind = kind,
                       .description = std::move(description),
                       .target = Target{layer, TargetPart::pixels},
                       .process = std::nullopt,
                       .replayable = false};
}

std::size_t detail::block_start(const LayerStack& layers, std::size_t position) {
    if (layers[position]->kind() != LayerKind::group) {
        return position;
    }
    // Walking down, every entry of the block finds the group it is in above it in the block.
    std::vector<LayerId> groups{layers[position]->id()};
    std::size_t start = position;
    while (start > 0 &&
           std::find(groups.begin(), groups.end(), layers[start - 1]->parent()) != groups.end()) {
        --start;
        if (layers[start]->kind() == LayerKind::group) {
            groups.push_back(layers[start]->id());
        }
    }
    return start;
}

bool detail::lies_in(const LayerStack& layers, std::size_t position, LayerId group) {
    std::size_t at = position;
    LayerId parent = layers[at]->parent();
    while (parent != LayerId{}) {
        if (parent == group) {
            return true;
        }
        const std::optional<std::size_t> above = find_above(layers, at, parent);
        if (!above) {
            return false;
        }
        at = *above;
        parent = layers[at]->parent();
    }
    return false;
}

bool detail::group_is_clear(const Layer& group) {
    return group.visible() && group.opacity() == 1.0 && shown_mask(group) == nullptr;
}

detail::GroupPassage detail::group_passage(const LayerStack& layers) {
    const std::size_t count = layers.size();
    GroupPassage passage{.shown = std::vector<bool>(count, true),
                         .clear = std::vector<bool>(count, true)};
    // A group lies above everything in it, so walking down finds each group before its layers.
    std::unordered_map<std::uint64_t, std::size_t> groups;
    for (std::size_t i = count; i-- > 0;) {
        const Layer& layer = *layers[i];
        if (layer.parent() != LayerId{}) {
            const auto found = groups.find(static_cast<std::uint64_t>(layer.parent()));
            if (found != groups.end()) {
                const std::size_t at = found->second;
                const Layer& group = *layers[at];
                passage.shown[i] = passage.shown[at] && group.visible() && group.opacity() > 0.0;
                passage.clear[i] = passage.clear[at] && group_is_clear(group);
            }
        }
        if (layer.kind() == LayerKind::group) {
            groups.emplace(static_cast<std::uint64_t>(layer.id()), i);
        }
    }
    return passage;
}

bool detail::takes_part(const LayerStack& layers, std::size_t position) {
    std::size_t at = position;
    while (true) {
        const Layer& layer = *layers[at];
        if (!layer.visible() || !(layer.opacity() > 0.0)) {
            return false;
        }
        if (layer.parent() == LayerId{}) {
            return true;
        }
        const std::optional<std::size_t> above = find_above(layers, at, layer.parent());
        if (!above) {
            return true;
        }
        at = *above;
    }
}

LayerStack detail::stack_up_to(const LayerStack& layers, std::size_t position) {
    LayerStack stack(layers.begin(), layers.begin() + static_cast<std::ptrdiff_t>(position) + 1);
    // The groups it is in, from the innermost, which lies lowest.
    std::size_t at = position;
    while (layers[at]->parent() != LayerId{}) {
        const std::optional<std::size_t> above = find_above(layers, at, layers[at]->parent());
        if (!above) {
            break;
        }
        at = *above;
        stack.push_back(layers[at]);
    }
    return stack;
}

std::string detail::no_pixels(const Layer& layer) {
    return layer.kind() == LayerKind::group
               ? " is a group and has no pixels of its own"
               : " is an adjustment layer and has no pixels of its own";
}

std::string Document::Implementation::named(const Layer& layer) const {
    return (layer.kind() == LayerKind::group ? "the group " : "the layer ") + layer_label(layer);
}

// --- Operations on groups ---

std::vector<LayerId> Document::children(LayerId group) const {
    const Implementation& self = implementation();
    if (group != LayerId{}) {
        const Layer& layer = self.layer(group);
        if (layer.kind() != LayerKind::group) {
            throw DocumentError("The layer " + self.layer_label(layer) +
                                " is not a group, so it holds no layers.");
        }
    }
    std::vector<LayerId> found;
    for (const auto& layer : self.current().layers) {
        if (layer->parent() == group) {
            found.push_back(layer->id());
        }
    }
    return found;
}

LayerId Document::add_group(std::string name, std::size_t position) {
    Implementation& self = implementation();
    const DocumentState& current = self.current();
    if (position > current.layers.size()) {
        throw DocumentError("Position " + std::to_string(position) +
                            " is outside the stack: a new group can go to positions 0 to " +
                            std::to_string(current.layers.size()) + ".");
    }
    const LayerId id{self.next_layer_id};
    const auto group = DocumentAccess::new_layer();
    DocumentAccess::set_id(*group, id);
    DocumentAccess::set_revision(*group, self.next_revision++);
    DocumentAccess::set_kind(*group, LayerKind::group);
    DocumentAccess::set_parent(*group,
                               position == 0 ? LayerId{} : current.layers[position - 1]->parent());
    std::string description = "Add the group " + in_quotes(name);
    DocumentAccess::set_name(*group, std::move(name));

    DocumentState state = current;
    state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(position), group);
    state.active = id;
    state.mask_selected = false;
    self.record(std::move(state), structure_step(StepKind::add_group, std::move(description), id));
    ++self.next_layer_id;
    return id;
}

LayerId Document::group_layer(LayerId id, std::string name) {
    Implementation& self = implementation();
    const DocumentState& current = self.current();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *current.layers[position];

    const LayerId group_id{self.next_layer_id};
    const auto group = DocumentAccess::new_layer();
    DocumentAccess::set_id(*group, group_id);
    DocumentAccess::set_revision(*group, self.next_revision++);
    DocumentAccess::set_kind(*group, LayerKind::group);
    DocumentAccess::set_parent(*group, layer.parent());
    // A base goes in with the layers clipped to it, so that the picture stays the same.
    const std::size_t end = detail::unit_end(current.layers, position);
    std::string description = "Put " + self.named(layer) +
                              (end > position ? " and the layers clipped to it" : "") +
                              " into the new group " + in_quotes(name);
    DocumentAccess::set_name(*group, std::move(name));

    DocumentState state = current;
    for (std::size_t i = position; i <= end; ++i) {
        const auto moved = self.changed_copy(*current.layers[i]);
        DocumentAccess::set_parent(*moved, group_id);
        state.layers[i] = moved;
    }
    state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(end) + 1, group);
    state.active = group_id;
    state.mask_selected = false;
    self.record(std::move(state),
                structure_step(StepKind::group_layer, std::move(description), group_id));
    ++self.next_layer_id;
    return group_id;
}

void Document::ungroup(LayerId group) {
    Implementation& self = implementation();
    const DocumentState& current = self.current();
    const std::size_t position = self.position_of(group);
    const Layer& layer = *current.layers[position];
    if (layer.kind() != LayerKind::group) {
        throw DocumentError("The layer " + self.layer_label(layer) +
                            " is not a group, so there is nothing to ungroup.");
    }
    const std::size_t start = detail::block_start(current.layers, position);
    std::string description = "Ungroup " + self.layer_label(layer);

    DocumentState state = current;
    for (std::size_t i = start; i < position; ++i) {
        if (state.layers[i]->parent() == group) {
            const auto moved = self.changed_copy(*state.layers[i]);
            DocumentAccess::set_parent(*moved, layer.parent());
            state.layers[i] = moved;
        }
    }
    state.layers.erase(state.layers.begin() + static_cast<std::ptrdiff_t>(position));
    if (state.active == group) {
        // Its top layer, or the entry below an empty group.
        state.active = state.layers[position > 0 ? position - 1 : 0]->id();
        state.mask_selected = false;
    }
    self.record(std::move(state), structure_step(StepKind::ungroup, std::move(description), group));
}

void Document::Implementation::move_block(LayerId id, LayerId group, std::size_t index) {
    const DocumentState& now = current();
    const std::size_t position = position_of(id);
    const Layer& layer = *now.layers[position];
    const std::size_t start = detail::block_start(now.layers, position);
    const Layer* into = nullptr;
    if (group != LayerId{}) {
        const std::size_t at = position_of(group);
        into = now.layers[at].get();
        if (into->kind() != LayerKind::group) {
            throw DocumentError("The layer " + layer_label(*into) +
                                " is not a group; layers can only be moved into a group.");
        }
        if (at >= start && at <= position) {
            throw DocumentError("The group " + layer_label(layer) +
                                " cannot be moved into itself or into a group inside it.");
        }
    }

    // The stack without the block, and the entries directly in the group there.
    LayerStack rest(now.layers.begin(), now.layers.begin() + static_cast<std::ptrdiff_t>(start));
    rest.insert(rest.end(), now.layers.begin() + static_cast<std::ptrdiff_t>(position) + 1,
                now.layers.end());
    LayerStack block(now.layers.begin() + static_cast<std::ptrdiff_t>(start),
                     now.layers.begin() + static_cast<std::ptrdiff_t>(position) + 1);
    std::vector<std::size_t> members;
    for (std::size_t i = 0; i < rest.size(); ++i) {
        if (rest[i]->parent() == group) {
            members.push_back(i);
        }
    }
    if (index > members.size()) {
        throw DocumentError(
            "Position " + std::to_string(index) + " is outside " +
            (into != nullptr ? "the group " + layer_label(*into) : std::string("the stack")) +
            ": " + named(layer) + " can go to positions 0 to " + std::to_string(members.size()) +
            " there.");
    }
    std::size_t insert_at = 0;
    if (index < members.size()) {
        // Directly below the block of the entry that is to lie above it.
        insert_at = detail::block_start(rest, members[index]);
    } else if (group == LayerId{}) {
        insert_at = rest.size();
    } else {
        // At the top of the group: directly below the group's own entry.
        insert_at = static_cast<std::size_t>(
            std::find_if(rest.begin(), rest.end(),
                         [group](const auto& entry) { return entry->id() == group; }) -
            rest.begin());
    }
    LayerStack moved = rest;
    moved.insert(moved.begin() + static_cast<std::ptrdiff_t>(insert_at), block.begin(),
                 block.end());
    if (layer.parent() == group && moved == now.layers) {
        return;
    }

    std::string description = "Move " + named(layer);
    if (layer.parent() != group) {
        if (into != nullptr) {
            description += " into the group " + layer_label(*into);
        } else {
            description += " out of the group " + layer_label(this->layer(layer.parent()));
        }
        const auto changed = changed_copy(layer);
        DocumentAccess::set_parent(*changed, group);
        moved[insert_at + block.size() - 1] = changed;
    }
    DocumentState state = now;
    state.layers = std::move(moved);
    record(std::move(state), structure_step(StepKind::move_layer, std::move(description), id));
}

void Document::move_layer(LayerId id, std::size_t position) {
    Implementation& self = implementation();
    const Layer& layer = self.layer(id);
    const LayerId group = layer.parent();
    std::size_t count = 0;
    for (const auto& entry : self.current().layers) {
        count += entry->parent() == group ? 1U : 0U;
    }
    if (position >= count) {
        if (group == LayerId{}) {
            throw DocumentError("Position " + std::to_string(position) +
                                " is outside the stack: a layer can move to positions 0 to " +
                                std::to_string(count - 1) + ".");
        }
        throw DocumentError("Position " + std::to_string(position) + " is outside the group " +
                            self.layer_label(self.layer(group)) +
                            ": a layer in it can move to positions 0 to " +
                            std::to_string(count - 1) + ".");
    }
    self.move_block(id, group, position);
}

void Document::move_layer(LayerId id, LayerId group, std::size_t position) {
    implementation().move_block(id, group, position);
}

LayerId Document::merge_group(LayerId group, const ExecutionContext& context) {
    Implementation& self = implementation();
    const DocumentState& now = self.current();
    const std::size_t position = self.position_of(group);
    const Layer& layer = *now.layers[position];
    if (layer.kind() != LayerKind::group) {
        throw DocumentError("The layer " + self.layer_label(layer) +
                            " is not a group; only a group can be merged into one layer.");
    }
    const std::size_t start = detail::block_start(now.layers, position);
    if (start == position) {
        throw DocumentError("The group " + self.layer_label(layer) +
                            " is empty: there is nothing in it to merge.");
    }
    // The composite at the top of the block: the stack below the group's entry, where the
    // missing groups (this one and those it is in) change nothing.
    std::shared_ptr<const Image> pixels = self.composite_of_layers(
        LayerStack(now.layers.begin(), now.layers.begin() + static_cast<std::ptrdiff_t>(position)),
        context);
    const auto merged = self.changed_copy(layer);
    DocumentAccess::set_kind(*merged, LayerKind::pixel);
    DocumentAccess::set_pixels(*merged, std::move(pixels));
    DocumentAccess::set_blend_mode(*merged, BlendMode::normal);
    std::string description = "Merge the group " + self.layer_label(layer) + " into one layer";

    DocumentState state = now;
    state.layers.erase(state.layers.begin() + static_cast<std::ptrdiff_t>(start),
                       state.layers.begin() + static_cast<std::ptrdiff_t>(position));
    state.layers[start] = merged;
    state.active = group;
    state.mask_selected = false;
    self.record(std::move(state),
                structure_step(StepKind::merge_group, std::move(description), group));
    return group;
}

} // namespace starbench
