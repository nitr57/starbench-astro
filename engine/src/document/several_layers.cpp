// SPDX-License-Identifier: GPL-3.0-or-later

// Removing and duplicating layers, one or several in one step, and grouping several (see "Several
// layers at once" in starbench/document.h); merging several is in merging.cpp.

#include "document/document_implementation.h"

#include <starbench/document.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace starbench {

using detail::DocumentAccess;
using detail::DocumentState;
using detail::LayerStack;
using detail::structure_step;

namespace {

/// The position directly above the unit of the entry at position: that of its base for a clipped
/// layer, its own for a base, and the entry itself otherwise.
std::size_t above_unit(const LayerStack& layers, std::size_t position) {
    return detail::unit_end(layers, detail::clip_base(layers, position).value_or(position)) + 1;
}

/// What goes with an entry: a group with everything in it, a base with the layers clipped to it.
struct Block {
    std::size_t first = 0;
    std::size_t last = 0;
};
Block block_of(const LayerStack& layers, std::size_t entry) {
    return {detail::block_start(layers, entry), detail::unit_end(layers, entry)};
}

} // namespace

// --- Which entries are meant ---

std::vector<std::size_t> Document::Implementation::entries_of(std::span<const LayerId> ids,
                                                              bool units) const {
    if (ids.empty()) {
        throw DocumentError("No layer is named.");
    }
    const LayerStack& layers = current().layers;
    std::vector<bool> named_entry(layers.size(), false);
    for (const LayerId id : ids) {
        named_entry[position_of(id)] = true;
    }
    std::vector<std::size_t> entries;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (!named_entry[i]) {
            continue;
        }
        bool brought =
            std::ranges::any_of(ids, [&](LayerId id) { return detail::lies_in(layers, i, id); });
        if (const auto base = detail::clip_base(layers, i); units && base) {
            brought = brought || named_entry[*base];
        }
        if (!brought) {
            entries.push_back(i);
        }
    }
    return entries;
}

std::string Document::Implementation::named(const std::vector<std::size_t>& entries,
                                            bool units) const {
    const LayerStack& layers = current().layers;
    const bool brings = units && std::ranges::any_of(entries, [&layers](std::size_t entry) {
                            return detail::unit_end(layers, entry) > entry;
                        });
    if (entries.size() == 1) {
        return named(*layers[entries.front()]) + (brings ? " and the layers clipped to it" : "");
    }
    const auto groups =
        static_cast<std::size_t>(std::ranges::count_if(entries, [&layers](std::size_t entry) {
            return layers[entry]->kind() == LayerKind::group;
        }));
    std::string text = groups == 0                ? "the layers "
                       : groups == entries.size() ? "the groups "
                                                  : "the layers and groups ";
    // A step with many layers stays one line that can be read.
    constexpr std::size_t most = 4;
    const std::size_t shown = entries.size() > most ? most - 1 : entries.size();
    for (std::size_t i = 0; i < shown; ++i) {
        if (i > 0) {
            text += i + 1 == entries.size() ? " and " : ", ";
        }
        text += layer_label(*layers[entries[i]]);
    }
    if (shown < entries.size()) {
        text += " and " + std::to_string(entries.size() - shown) + " more";
    }
    return text + (brings ? " and the layers clipped to them" : "");
}

// --- Operations ---

void Document::remove_layers(std::span<const LayerId> ids) {
    Implementation& self = implementation();
    const std::vector<std::size_t> entries = self.entries_of(ids, false);
    const LayerStack& layers = self.current().layers;
    std::vector<bool> removed(layers.size(), false);
    for (const std::size_t entry : entries) {
        for (std::size_t i = detail::block_start(layers, entry); i <= entry; ++i) {
            removed[i] = true;
        }
    }
    bool pixels_remain = false;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        pixels_remain = pixels_remain || (!removed[i] && layers[i]->kind() == LayerKind::pixel);
    }
    if (!pixels_remain) {
        const Layer& top = *layers[entries.back()];
        const std::string rule = ", and a document needs at least one. ";
        throw DocumentError(
            entries.size() > 1 ? "With " + self.named(entries) + " every pixel layer would go" +
                                     rule + "Keep a pixel layer, or add one, before removing these."
            : top.kind() == LayerKind::pixel
                ? self.layer_label(top) + " is the only pixel layer" + rule +
                      "Add another pixel layer before removing this one."
                : "The group " + self.layer_label(top) +
                      " holds every pixel layer of the document" + rule +
                      "Move a pixel layer out of it, or add one, before removing the group.");
    }
    std::string description = "Remove " + self.named(entries);

    DocumentState state = self.current();
    state.layers.clear();
    // The entry below what goes with the active layer becomes active, or the new bottom layer.
    std::size_t active = self.position_of(self.current().active);
    const bool removes_active = removed[active];
    while (active > 0 && removed[active]) {
        --active;
    }
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (!removed[i]) {
            state.layers.push_back(layers[i]);
        }
    }
    if (removes_active) {
        state.active = removed[active] ? state.layers.front()->id() : layers[active]->id();
        state.mask_selected = false;
    }
    const LayerId target = layers[entries.back()]->id();
    self.record(std::move(state),
                structure_step(StepKind::remove_layer, std::move(description), target));
}

std::vector<LayerId> Document::duplicate_layers(std::span<const LayerId> ids) {
    Implementation& self = implementation();
    const std::vector<std::size_t> entries = self.entries_of(ids, true);
    const LayerStack& layers = self.current().layers;
    // The identifiers of the copies are given first: a group's entry lies above its layers, which
    // name it.
    std::unordered_map<LayerId, LayerId> copied;
    std::vector<LayerId> made;
    for (const std::size_t entry : entries) {
        const Block block = block_of(layers, entry);
        for (std::size_t i = block.first; i <= block.last; ++i) {
            const LayerId id = layers[i]->id();
            const LayerId copy{self.next_layer_id + copied.size()};
            copied.emplace(id, copy);
            // What is not named is told too where nothing else names it: a group stands for what
            // is in it, but a base does not stand for the layers clipped to it.
            if (i >= entry || std::ranges::find(ids, id) != ids.end()) {
                made.push_back(copy);
            }
        }
    }
    // Copies of layers that are all clipped to one base stay in its unit; other copies go above
    // the unit of the topmost entry, never into the middle of it.
    const std::size_t top = entries.back();
    const std::optional<std::size_t> base = detail::clip_base(layers, top);
    const bool in_unit = base && std::ranges::all_of(entries, [&](std::size_t entry) {
                             return detail::clip_base(layers, entry) == base;
                         });
    const std::size_t at = in_unit ? top + 1 : above_unit(layers, top);
    const LayerId parent = layers[top]->parent();

    LayerStack copies;
    for (const std::size_t entry : entries) {
        const Block block = block_of(layers, entry);
        for (std::size_t i = block.first; i <= block.last; ++i) {
            const Layer& original = *layers[i];
            const auto copy = self.changed_copy(original);
            DocumentAccess::set_id(*copy, copied.at(original.id()));
            if (i == entry) {
                DocumentAccess::set_name(*copy, original.name() + " copy");
                // Without its base it would clip to whatever copy lies below it.
                if (!in_unit) {
                    DocumentAccess::set_clipped(*copy, false);
                }
            }
            const auto group = copied.find(original.parent());
            // The layers in a copied group lie in its copy, everything else beside the top entry.
            DocumentAccess::set_parent(*copy, group != copied.end() ? group->second : parent);
            copies.push_back(copy);
        }
    }
    std::string description = "Duplicate " + self.named(entries, true);
    const LayerId top_copy = copied.at(layers[top]->id());

    DocumentState state = self.current();
    state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(at), copies.begin(),
                        copies.end());
    state.active = top_copy;
    state.mask_selected = false;
    self.record(std::move(state),
                structure_step(StepKind::duplicate_layer, std::move(description), top_copy));
    self.next_layer_id += copies.size();
    return made;
}

LayerId Document::group_layers(std::span<const LayerId> ids, std::string name) {
    Implementation& self = implementation();
    const std::vector<std::size_t> entries = self.entries_of(ids, true);
    const DocumentState& current = self.current();
    const LayerStack& layers = current.layers;
    if (entries.size() == 1) {
        return group_layer(layers[entries.front()]->id(), std::move(name));
    }
    const std::size_t top = entries.back();
    const LayerId group_id{self.next_layer_id};
    const auto group = DocumentAccess::new_layer();
    DocumentAccess::set_id(*group, group_id);
    DocumentAccess::set_revision(*group, self.next_revision++);
    DocumentAccess::set_kind(*group, LayerKind::group);
    DocumentAccess::set_parent(*group, layers[top]->parent());
    std::string description =
        "Put " + self.named(entries, true) + " into the new group '" + name + "'";
    DocumentAccess::set_name(*group, std::move(name));

    std::vector<bool> taken(layers.size(), false);
    LayerStack members;
    for (const std::size_t entry : entries) {
        const Block block = block_of(layers, entry);
        for (std::size_t i = block.first; i <= block.last; ++i) {
            taken[i] = true;
            // What lies in a group of the block stays in it; the rest lies in the new group.
            if (i < entry) {
                members.push_back(layers[i]);
                continue;
            }
            const auto moved = self.changed_copy(*layers[i]);
            DocumentAccess::set_parent(*moved, group_id);
            // Without its base it would clip to whatever layer lies below it in the group.
            if (i == entry) {
                DocumentAccess::set_clipped(*moved, false);
            }
            members.push_back(moved);
        }
    }
    members.push_back(group);

    // The group goes above the unit of the topmost entry, so that layers clipped to a base that
    // stays keep it.
    const std::size_t at = above_unit(layers, top);
    DocumentState state = current;
    state.layers.clear();
    for (std::size_t i = 0; i <= layers.size(); ++i) {
        if (i == at) {
            state.layers.insert(state.layers.end(), members.begin(), members.end());
        }
        if (i < layers.size() && !taken[i]) {
            state.layers.push_back(layers[i]);
        }
    }
    state.active = group_id;
    state.mask_selected = false;
    self.record(std::move(state),
                structure_step(StepKind::group_layer, std::move(description), group_id));
    ++self.next_layer_id;
    return group_id;
}

} // namespace starbench
