// SPDX-License-Identifier: GPL-3.0-or-later

// Clipping layers to the layer below them: how a unit is found in the stack, the rule that keeps
// every clipped layer on a base, and the operations (see "Clipping" in starbench/document.h).

#include "document/document_implementation.h"

#include <starbench/document.h>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

using detail::DocumentAccess;
using detail::DocumentState;
using detail::LayerStack;

namespace {

/// Whether an entry can be in a unit above a base of the group: a clipped layer of the group.
bool clipped_in(const Layer& entry, LayerId group) {
    return entry.clipped() && entry.kind() != LayerKind::group && entry.parent() == group;
}

} // namespace

// --- The units of the stack ---

std::optional<std::size_t> detail::clip_base(const LayerStack& layers, std::size_t position) {
    const Layer& layer = *layers[position];
    if (!layer.clipped() || layer.kind() == LayerKind::group) {
        return std::nullopt;
    }
    const LayerId group = layer.parent();
    for (std::size_t i = position; i-- > 0;) {
        const Layer& entry = *layers[i];
        if (entry.parent() != group || entry.kind() == LayerKind::group) {
            return std::nullopt;
        }
        if (!entry.clipped()) {
            return i;
        }
    }
    return std::nullopt;
}

std::size_t detail::unit_end(const LayerStack& layers, std::size_t position) {
    const Layer& base = *layers[position];
    if (base.clipped() || base.kind() == LayerKind::group) {
        return position;
    }
    std::size_t end = position;
    while (end + 1 < layers.size() && clipped_in(*layers[end + 1], base.parent())) {
        ++end;
    }
    return end;
}

bool detail::shows(const Layer& layer) { return layer.visible() && layer.opacity() > 0.0; }

void Document::Implementation::release_unbased(LayerStack& layers) {
    std::vector<std::size_t> released;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (layers[i]->clipped() && !detail::clip_base(layers, i)) {
            released.push_back(i);
        }
    }
    for (const std::size_t i : released) {
        const auto copy = changed_copy(*layers[i]);
        DocumentAccess::set_clipped(*copy, false);
        layers[i] = copy;
    }
}

std::optional<std::string> Document::Implementation::clip_problem(std::size_t position,
                                                                  bool new_layer,
                                                                  const std::string& name) const {
    const LayerStack& layers = current().layers;
    // A new layer goes into the group of the entry below its position, beside that entry.
    const std::string label = new_layer ? "'" + name + "'" : layer_label(*layers[position]);
    if (!new_layer && layers[position]->kind() == LayerKind::group) {
        return "The group " + label +
               " cannot be clipped: only a pixel or adjustment layer can be clipped to the layer "
               "below it.";
    }
    if (position == 0) {
        return "The layer " + label +
               (new_layer ? " would be the bottom layer" : std::string(" is the bottom layer")) +
               ": there is no layer below it to clip it to.";
    }
    const Layer& below = *layers[position - 1];
    if (!new_layer && below.parent() != layers[position]->parent()) {
        return "The layer " + label + " is the bottom layer of the group " +
               layer_label(layer(layers[position]->parent())) +
               ": there is no layer below it in the group to clip it to.";
    }
    if (below.kind() == LayerKind::group) {
        return "The layer below " + label + ", " + layer_label(below) +
               ", is a group, and a layer can only be clipped to a pixel or adjustment layer. "
               "Merge the group into one layer first, or move " +
               label + ".";
    }
    return std::nullopt;
}

// --- Operations ---

void Document::set_layer_clipped(LayerId id, bool clipped) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const DocumentState& now = self.current();
    const Layer& layer = *now.layers[position];
    if (layer.clipped() == clipped) {
        return;
    }
    if (clipped) {
        if (const std::optional<std::string> problem = self.clip_problem(position)) {
            throw DocumentError(*problem);
        }
    }
    const auto copy = self.changed_copy(layer);
    DocumentAccess::set_clipped(*copy, clipped);
    DocumentState state = self.with_layer(position, copy);
    // The base that the layer clips to, or clipped to before.
    const std::optional<std::size_t> base =
        detail::clip_base(clipped ? state.layers : now.layers, position);
    const std::string base_label =
        base ? self.layer_label(*now.layers[*base]) : std::string("the layer below");
    std::string description =
        clipped ? "Clip the layer " + self.layer_label(layer) + " to " + base_label
                : "Release the layer " + self.layer_label(layer) + " from " + base_label;
    self.record(std::move(state),
                HistoryStep{.kind = clipped ? StepKind::clip_layer : StepKind::release_layer,
                            .description = std::move(description),
                            .target = Target{id, TargetPart::pixels},
                            .process = std::nullopt,
                            .replayable = false});
}

std::optional<std::string> Document::clip_problem(LayerId id) const {
    const Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    if (self.current().layers[position]->clipped()) {
        return std::nullopt;
    }
    return self.clip_problem(position);
}

std::optional<LayerId> Document::clip_base(LayerId id) const {
    const Implementation& self = implementation();
    const LayerStack& layers = self.current().layers;
    const std::optional<std::size_t> base = detail::clip_base(layers, self.position_of(id));
    if (!base) {
        return std::nullopt;
    }
    return layers[*base]->id();
}

std::vector<LayerId> Document::clipped_layers(LayerId base) const {
    const Implementation& self = implementation();
    const LayerStack& layers = self.current().layers;
    const std::size_t position = self.position_of(base);
    std::vector<LayerId> found;
    for (std::size_t i = position + 1; i <= detail::unit_end(layers, position); ++i) {
        found.push_back(layers[i]->id());
    }
    return found;
}

} // namespace starbench
