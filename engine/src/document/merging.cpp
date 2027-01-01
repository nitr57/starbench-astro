// SPDX-License-Identifier: GPL-3.0-or-later

// Merging layers: flattening an adjustment layer into the pixels, merging a layer down and
// flattening the image (see "Merging layers" in starbench/document.h).

#include "document/document_implementation.h"
#include "document/pixel_metadata.h"
#include "process/parallel.h"

#include <starbench/document.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

using detail::covers_below;
using detail::DocumentAccess;
using detail::DocumentState;
using detail::structure_step;

namespace {

/// The positions of the layers that contribute to the composite below the layer at position,
/// from the bottom: the topmost of them that covers everything below itself, if any, and the
/// visible layers with an opacity above 0 above it (see Document::render). They are looked for
/// among the layers of the layer's group; hidden groups among them, and groups with an opacity of
/// 0, are passed over. name is the layer's label for messages. Throws DocumentError where a group
/// that shows lies among them, or where they do not cover what lies below the group, since the
/// composite then holds layers that are not in the group.
std::vector<std::size_t> contributors(const DocumentState& state, std::size_t position,
                                      const std::string& name) {
    const auto& layers = state.layers;
    const LayerId group = layers[position]->parent();
    std::vector<std::size_t> found;
    bool covered = false;
    std::size_t i = position;
    while (i > 0 && layers[i - 1]->parent() == group) {
        const std::size_t j = i - 1;
        const Layer& entry = *layers[j];
        if (entry.kind() == LayerKind::group) {
            const std::size_t block = detail::block_start(layers, j);
            if (entry.visible() && entry.opacity() > 0.0 && block < j) {
                throw DocumentError("The group '" + entry.name() + "' lies below " + name +
                                    " and shows: what is in it cannot be merged with layers "
                                    "outside it. Merge the group into one layer first, or move "
                                    "it.");
            }
            i = block;
            continue;
        }
        if (const std::optional<std::size_t> base = detail::clip_base(layers, j)) {
            // The top of a unit: its clipped layers contribute with their base, which decides
            // below whether the unit covers what lies below it; with a base that does not take
            // part, none of them does.
            if (detail::shows(*layers[*base])) {
                for (std::size_t k = j; k > *base; --k) {
                    if (detail::shows(*layers[k])) {
                        found.push_back(k);
                    }
                }
            }
            i = *base + 1;
            continue;
        }
        if (covers_below(entry)) {
            found.push_back(j);
            covered = true;
            break;
        }
        if (entry.visible() && entry.opacity() > 0.0) {
            found.push_back(j);
        }
        i = j;
    }
    if (!covered && group != LayerId{}) {
        std::string group_name;
        for (const auto& entry : layers) {
            if (entry->id() == group) {
                group_name = entry->name();
            }
        }
        throw DocumentError("The layers below " + name + " in the group '" + group_name +
                            "' do not cover what lies below the group, so it acts on layers "
                            "outside the group too, and flattening it would merge them into the "
                            "group. Move it out of the group first, or give the group a pixel "
                            "layer below it that covers everything (opacity 1, no mask, normal).");
    }
    std::reverse(found.begin(), found.end());
    return found;
}

/// A changed copy of a layer (Implementation::changed_copy) with these pixels, mask and opacity,
/// visible, in the normal mode and not clipped. A mask it gets is switched on; a mask the layer
/// had is dropped, and without a new one the switch stays as it is, as for a removed mask.
std::shared_ptr<Layer> with_pixels(std::shared_ptr<Layer> changed,
                                   std::shared_ptr<const Image> pixels,
                                   std::shared_ptr<const Image> mask = nullptr,
                                   double opacity = 1.0) {
    DocumentAccess::set_pixels(*changed, std::move(pixels));
    if (mask) {
        DocumentAccess::set_mask_on(*changed, std::move(mask));
    } else {
        DocumentAccess::set_mask(*changed, nullptr);
    }
    DocumentAccess::set_opacity(*changed, opacity);
    DocumentAccess::set_blend_mode(*changed, BlendMode::normal);
    DocumentAccess::set_visible(*changed, true);
    DocumentAccess::set_clipped(*changed, false);
    return changed;
}

/// A changed copy of a layer with other pixels and every other property kept.
std::shared_ptr<Layer> with_only_pixels(std::shared_ptr<Layer> changed,
                                        std::shared_ptr<const Image> pixels) {
    DocumentAccess::set_pixels(*changed, std::move(pixels));
    return changed;
}

/// Whether a layer that the clipped layer at position lies directly above in its unit gives the
/// clipped layer exactly its own samples as the content: the base, which starts the content
/// with its samples whatever its blend mode, opacity and mask, or a clipped pixel layer that
/// covers what lies below it in the unit (normal, opaque, without mask).
bool covers_in_unit(const detail::LayerStack& layers, std::size_t lower) {
    const Layer& layer = *layers[lower];
    if (layer.kind() != LayerKind::pixel) {
        return false;
    }
    return !layer.clipped() || covers_below(layer);
}

/// A changed copy of a layer made to render alone as the plain layer it is in a unit: not
/// clipped and, for the layer the content starts from, visible, normal, opaque and without
/// mask, so that a stack of the two gives exactly what the unit gives inside. Its new revision
/// keeps the render cache from taking a composite of the layer as it is for it.
std::shared_ptr<const Layer> plain(std::shared_ptr<Layer> copy, bool start) {
    DocumentAccess::set_clipped(*copy, false);
    if (start) {
        DocumentAccess::set_visible(*copy, true);
        DocumentAccess::set_blend_mode(*copy, BlendMode::normal);
        DocumentAccess::set_opacity(*copy, 1.0);
        DocumentAccess::set_mask(*copy, nullptr);
    }
    return copy;
}

/// The pixels of a state's only pixel layer, without the grid (sky coordinates) they may hold for
/// themselves: it goes into the header of the document, which it describes now.
std::shared_ptr<const Image> with_grid_in_header(DocumentState& state,
                                                 std::shared_ptr<const Image> pixels) {
    if (pixels->metadata().keywords.empty()) {
        return pixels;
    }
    state.metadata =
        std::make_shared<const ImageMetadata>(metadata_for_pixels(*pixels, *state.metadata));
    Image clean = *pixels;
    clean.metadata() = {};
    return std::make_shared<const Image>(std::move(clean));
}

bool holds_one_pixel_layer(const detail::LayerStack& layers) {
    return std::ranges::count_if(
               layers, [](const auto& entry) { return entry->kind() == LayerKind::pixel; }) == 1;
}

/// Why layers do not merge past an entry that lies between them and is not to be merged.
DocumentError lies_between(const Layer& entry) {
    const std::string what =
        (entry.kind() == LayerKind::group ? "The group '" : "The layer '") + entry.name() + "'";
    return DocumentError(
        what + (entry.visible()
                    ? " lies between the layers to merge. Merge it with them, or move it."
                    : " is hidden and lies between the layers to merge. Show it and merge it with "
                      "them, or move or remove it."));
}

} // namespace

// --- Flattening an adjustment layer ---

Document::Implementation::FlattenPlan Document::Implementation::flatten_plan(LayerId id) const {
    const DocumentState& state = current();
    const std::size_t position = position_of(id);
    const Layer& layer = *state.layers[position];
    const std::string name = layer_label(layer);
    if (layer.kind() != LayerKind::adjustment) {
        throw DocumentError(
            "The layer " + name +
            (layer.kind() == LayerKind::group ? " is a group" : " is a pixel layer") +
            "; only an adjustment layer can be flattened into the pixels.");
    }
    if (!layer.visible()) {
        throw DocumentError("The adjustment layer " + name +
                            " is hidden, so it has no effect to flatten into the pixels. Show it "
                            "first, or remove it.");
    }
    if (!(layer.opacity() > 0.0)) {
        throw DocumentError("The adjustment layer " + name +
                            " has an opacity of 0, so it has no effect to flatten into the "
                            "pixels. Raise its opacity first, or remove it.");
    }
    if (detail::unit_end(state.layers, position) > position) {
        throw DocumentError("Layers are clipped to the adjustment layer " + name +
                            " and act on what it makes; flattened, it would no longer be there "
                            "for them. Release them, or remove them, first.");
    }
    if (const std::optional<std::size_t> base = detail::clip_base(state.layers, position)) {
        // Inside its unit: only into the layer the content comes from directly below it, which
        // takes exactly what the adjustment layer makes of it.
        std::optional<std::size_t> into;
        for (std::size_t i = position; i-- > *base;) {
            if (i == *base || detail::shows(*state.layers[i])) {
                into = i;
                break;
            }
        }
        if (!into || !covers_in_unit(state.layers, *into)) {
            const std::string base_name = layer_label(*state.layers[*base]);
            throw DocumentError(
                "The adjustment layer " + name + " is clipped to " + base_name +
                " and can be flattened only into the layer its unit's content comes from "
                "directly below it: the base " +
                base_name +
                " if that is a pixel layer, or a clipped pixel layer that is normal, opaque and "
                "without mask. Merge the layers between first, or release " +
                name + ".");
        }
        FlattenPlan plan;
        plan.adjustment = position;
        plan.into = *into;
        plan.within_unit = true;
        return plan;
    }
    const std::vector<std::size_t> below = contributors(state, position, name);
    const auto into = std::find_if(below.begin(), below.end(), [&](std::size_t i) {
        return state.layers[i]->kind() == LayerKind::pixel;
    });
    if (into == below.end()) {
        throw DocumentError("No visible pixel layer lies below the adjustment layer " + name +
                            " for it to be flattened into.");
    }
    FlattenPlan plan;
    plan.adjustment = position;
    plan.into = *into;
    for (const std::size_t i : below) {
        if (i != plan.into) {
            plan.merged.push_back(i);
        }
    }
    return plan;
}

LayerId Document::Implementation::flatten(const FlattenPlan& plan, StepKind kind,
                                          std::string description,
                                          const ExecutionContext& context) {
    const DocumentState& now = current();
    const Layer& adjustment = *now.layers[plan.adjustment];
    const Layer& into = *now.layers[plan.into];
    const LayerId into_id = into.id();
    // Within a unit the layer flattened into gives the content as its samples, whatever its
    // blend mode, opacity and mask (which stay, as the unit's mixing).
    const bool alone = plan.within_unit || (plan.merged.empty() && covers_below(into));

    std::shared_ptr<const Image> pixels;
    std::vector<detail::PendingRecipe> recipes;
    // The history recomputes only what the CPU computed (history.h), so a step it can recompute
    // is computed on the CPU, also when the context names a device: for a process without a GPU
    // implementation or with tolerance 0, computed with the reference, that is the device's
    // composite as well. For a process whose device result differs from the CPU's, and for one
    // that the render computes with its fast variant (layer_runs_fast), the composite is the
    // device's where the context names one, or where the composite the image shows came from
    // one: the picture must stay exactly as it is, and that composite is kept rather than
    // recomputed.
    ExecutionContext on_cpu = context;
    on_cpu.gpu = {};
    const Process& process = *adjustment.process();
    const bool fast = detail::fast_layers(context);
    bool recomputable = alone && adjustment.blend_mode() == BlendMode::normal &&
                        adjustment.opacity() == 1.0 && detail::step_is_repeatable(process, on_cpu);
    if (recomputable &&
        (detail::differs_on_device(process) || detail::layer_runs_fast(process, context))) {
        std::vector<std::uint64_t> chain;
        detail::append_link(chain, into, now.metadata_revision, fast);
        detail::append_link(chain, adjustment, now.metadata_revision, fast);
        const bool shown_from_device =
            !plan.within_unit && std::any_of(cache.entries.begin(), cache.entries.end(),
                                             [&](const detail::CacheEntry& entry) {
                                                 return entry.layer == adjustment.id() &&
                                                        entry.chain == chain && !entry.cpu;
                                             });
        recomputable = context.gpu.device == nullptr && !shown_from_device;
    }
    if (recomputable) {
        // Exactly a process step on the layer's pixels through the mask, as through a selection,
        // and exactly what render computes for the layer on the CPU: the history can recompute
        // it. A mask that is switched off takes no part, as in render.
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const Image* mask = detail::shown_mask(adjustment);
        const auto start = std::chrono::steady_clock::now();
        auto input = now.metadata;
        if (!into.pixels()->metadata().keywords.empty()) {
            input = std::make_shared<const ImageMetadata>(
                metadata_for_pixels(*into.pixels(), *now.metadata));
        }
        Image work = detail::compute_step(*into.pixels(), input.get(), mask, false, process,
                                          *adjustment.parameters(), on_cpu);
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        work.metadata() = detail::mixed_grid(
            into.pixels().get(),
            detail::result_grid(process, *input, work.metadata(), into.pixels().get()), mask, false,
            true);
        pixels = std::make_shared<const Image>(std::move(work));
        recipes.push_back(detail::PendingRecipe{.result = pixels.get(),
                                                .input = into.pixels().get(),
                                                .selection = mask,
                                                .selection_inverted = false,
                                                .metadata = input,
                                                .process = adjustment.process(),
                                                .parameters = *adjustment.parameters(),
                                                .seconds = seconds});
    } else if (plan.within_unit) {
        // The two as the plain layers they are inside the unit.
        pixels = composite_of_layers(
            {plain(changed_copy(into), true), plain(changed_copy(adjustment), false)}, context);
    } else if (alone) {
        pixels = composite_of_layers({now.layers[plan.into], now.layers[plan.adjustment]}, context);
    } else {
        pixels = composite_of_layers(
            {now.layers.begin(),
             now.layers.begin() + static_cast<std::ptrdiff_t>(plan.adjustment) + 1},
            context);
    }

    DocumentState state = now;
    if (holds_one_pixel_layer(now.layers)) {
        pixels = with_grid_in_header(state, std::move(pixels));
        if (!recipes.empty()) {
            recipes.front().result = pixels.get();
        }
    }
    // Alone, the layer keeps its properties: those of a layer that covers what lies below it,
    // or those it has in its unit.
    state.layers[plan.into] = alone ? with_only_pixels(changed_copy(into), std::move(pixels))
                                    : with_pixels(changed_copy(into), std::move(pixels));
    std::vector<std::size_t> removed = plan.merged;
    removed.push_back(plan.adjustment);
    // From the top, so that the positions below stay valid.
    std::sort(removed.begin(), removed.end(), std::greater<>());
    for (const std::size_t position : removed) {
        state.layers.erase(state.layers.begin() + static_cast<std::ptrdiff_t>(position));
    }
    state.active = into_id;
    state.mask_selected = false;
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state),
                                     structure_step(kind, std::move(description), into_id),
                                     std::move(recipes),
                                     {}});
    record(std::move(changes), context);
    return into_id;
}

LayerId Document::flatten_adjustment_layer(LayerId id, const ExecutionContext& context) {
    Implementation& self = implementation();
    const Implementation::FlattenPlan plan = self.flatten_plan(id);
    const DocumentState& now = self.current();
    std::string description = "Flatten the adjustment layer " +
                              self.layer_label(*now.layers[plan.adjustment]) + " into " +
                              self.layer_label(*now.layers[plan.into]);
    for (std::size_t i = 0; i < plan.merged.size(); ++i) {
        description +=
            (i == 0 ? ", merging " : ", ") + self.layer_label(*now.layers[plan.merged[i]]);
    }
    return self.flatten(plan, StepKind::flatten_adjustment_layer, std::move(description), context);
}

std::optional<std::string> Document::flatten_problem(LayerId id) const {
    const Implementation& self = implementation();
    static_cast<void>(self.position_of(id));
    try {
        static_cast<void>(self.flatten_plan(id));
    } catch (const DocumentError& error) {
        return std::string(error.what());
    }
    return std::nullopt;
}

LayerId Document::flatten_target(LayerId id) const {
    const Implementation& self = implementation();
    return self.current().layers[self.flatten_plan(id).into]->id();
}

// --- Merging down ---

std::size_t Document::Implementation::merge_down_position(LayerId id) const {
    const DocumentState& state = current();
    const std::size_t position = position_of(id);
    const Layer& upper = *state.layers[position];
    const std::string name = layer_label(upper);
    if (upper.kind() == LayerKind::group) {
        throw DocumentError(name + " is a group. Merge Group makes a group one layer; merging "
                                   "down merges a layer into the one below it.");
    }
    if (position == 0) {
        throw DocumentError("The layer " + name +
                            " is the bottom layer: there is no layer below it to merge it into.");
    }
    if (state.layers[position - 1]->parent() != upper.parent()) {
        throw DocumentError("The layer " + name + " is the bottom layer of the group " +
                            layer_label(layer(upper.parent())) +
                            ": there is no layer below it in the group to merge it into.");
    }
    if (!upper.visible()) {
        throw DocumentError("The layer " + name +
                            " is hidden. Show it before merging it down, or remove it.");
    }
    if (detail::unit_end(state.layers, position) > position) {
        throw DocumentError("Layers are clipped to " + name +
                            " and act on its content; merged down, it would no longer be there "
                            "for them. Merge them into it first, or release them.");
    }
    const Layer& lower = *state.layers[position - 1];
    const std::string below = layer_label(lower);
    if (!upper.clipped() && lower.clipped()) {
        const std::optional<std::size_t> base = detail::clip_base(state.layers, position - 1);
        throw DocumentError("The layer below " + name + ", " + below + ", is clipped to " +
                            (base ? layer_label(*state.layers[*base]) : std::string("its base")) +
                            " and shows only through it, so " + name +
                            " cannot be merged into it. Merge " + below +
                            " into its base first, or release it.");
    }
    if (lower.kind() == LayerKind::group) {
        throw DocumentError("The layer below " + name + ", " + below +
                            ", is a group and has no pixels to merge into. Merge the group into "
                            "one layer first, or move " +
                            name + ".");
    }
    if (lower.kind() != LayerKind::pixel) {
        throw DocumentError("The layer below " + name + ", " + below +
                            ", is an adjustment layer and has no pixels to merge into. Flatten " +
                            below + " into the pixels first, or move " + name + ".");
    }
    if (!lower.visible()) {
        throw DocumentError("The layer below " + name + ", " + below +
                            ", is hidden: merged into it, " + name + " would be hidden too. Show " +
                            below + " first.");
    }
    if (covers_below(lower) || (upper.clipped() && covers_in_unit(state.layers, position - 1))) {
        return position;
    }
    if (upper.kind() == LayerKind::adjustment) {
        throw DocumentError("The adjustment layer " + name +
                            (upper.clipped() ? " acts on everything below it in its unit, but "
                                             : " acts on everything below it, but ") +
                            below +
                            " lets what lies below it show through (by its opacity, mask or "
                            "blend mode), so merging would change the picture. Flatten " +
                            name + " into the pixels instead, which merges the layers it acts on.");
    }
    if (upper.blend_mode() != BlendMode::normal || lower.blend_mode() != BlendMode::normal) {
        const Layer& blended = upper.blend_mode() != BlendMode::normal ? upper : lower;
        throw DocumentError("Merging " + name + " down would change the picture: " + below +
                            " lets what lies below it show through, and with the blend mode " +
                            std::string(blend_mode_name(blended.blend_mode())) + " of " +
                            layer_label(blended) + " the result would depend on the layers below " +
                            below + ". Use the normal mode for both, or give " + below +
                            " opacity 1 and no mask.");
    }
    return position;
}

std::optional<std::string> Document::merge_down_problem(LayerId id) const {
    const Implementation& self = implementation();
    static_cast<void>(self.position_of(id));
    try {
        static_cast<void>(self.merge_down_position(id));
    } catch (const DocumentError& error) {
        return std::string(error.what());
    }
    return std::nullopt;
}

std::shared_ptr<Layer>
Document::Implementation::merged_by_weights(const Layer& lower, const Layer& upper,
                                            const ExecutionContext& context) {
    const DocumentState& now = current();
    // Both in the normal mode: one layer that gives over any composite c what the two give,
    // c + (lower - c) a, then + (upper - that) b, which is c + (merged - c) w.
    const std::size_t plane = now.width * now.height;
    const std::size_t channels = now.channels;
    const float* lower_samples = lower.pixels()->samples().data();
    const float* upper_samples = upper.pixels()->samples().data();
    // Masks that are switched off take no part, as in render, and go with the step.
    const Image* lower_shown = detail::shown_mask(lower);
    const Image* upper_shown = detail::shown_mask(upper);
    const float* lower_mask = lower_shown != nullptr ? lower_shown->samples().data() : nullptr;
    const float* upper_mask = upper_shown != nullptr ? upper_shown->samples().data() : nullptr;
    const double lower_opacity = lower.opacity();
    const double upper_opacity = upper.opacity();
    const bool masked = lower_mask != nullptr || upper_mask != nullptr;
    // Every sample is written below.
    Image pixels = Image::uninitialized(now.width, now.height, channels);
    Image weights = masked ? Image::uninitialized(now.width, now.height, 1) : Image();
    float* out = pixels.samples().data();
    float* out_weights = masked ? weights.samples().data() : nullptr;
    constexpr std::size_t pixels_per_block = std::size_t{1} << 14U;
    detail::parallel_for(plane, pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t p = begin; p < end; ++p) {
            const double a =
                lower_opacity * (lower_mask != nullptr ? static_cast<double>(lower_mask[p]) : 1.0);
            const double b =
                upper_opacity * (upper_mask != nullptr ? static_cast<double>(upper_mask[p]) : 1.0);
            // 1 - (1 - a)(1 - b) = a + b - a b, written so that it never leaves 0 to 1.
            const double w = 1.0 - (1.0 - a) * (1.0 - b);
            if (out_weights != nullptr) {
                out_weights[p] = static_cast<float>(w);
            }
            for (std::size_t c = 0; c < channels; ++c) {
                const std::size_t i = c * plane + p;
                if (b >= 1.0 || (a <= 0.0 && b > 0.0)) {
                    // Only the upper layer shows (w = b): mixed as render mixes it.
                    out[i] = upper_samples[i];
                } else if (b <= 0.0) {
                    // Only the lower layer shows (w = a), or neither (w = 0).
                    out[i] = lower_samples[i];
                } else {
                    out[i] =
                        static_cast<float>((static_cast<double>(lower_samples[i]) * a * (1.0 - b) +
                                            static_cast<double>(upper_samples[i]) * b) /
                                           w);
                }
            }
        }
    });
    if (upper_opacity == 0.0) {
        pixels.metadata() = lower.pixels()->metadata();
    } else {
        const bool lower_empty =
            lower_opacity == 0.0 ||
            (lower_shown &&
             std::ranges::all_of(lower_shown->samples(), [](float v) { return v == 0.F; }));
        pixels.metadata() = detail::mixed_grid(lower_empty ? nullptr : lower.pixels().get(),
                                               upper.pixels()->metadata(), upper_shown, false,
                                               upper_opacity == 1.0);
    }
    const double opacity = masked ? 1.0 : 1.0 - (1.0 - lower_opacity) * (1.0 - upper_opacity);
    auto merged =
        with_pixels(changed_copy(lower), std::make_shared<const Image>(std::move(pixels)),
                    masked ? std::make_shared<const Image>(std::move(weights)) : nullptr, opacity);
    // Two clipped layers merge into one that stays in their unit.
    DocumentAccess::set_clipped(*merged, lower.clipped());
    return merged;
}

LayerId Document::merge_down(LayerId id, const ExecutionContext& context) {
    Implementation& self = implementation();
    const std::size_t position = self.merge_down_position(id);
    const DocumentState& now = self.current();
    const Layer& upper = *now.layers[position];
    const Layer& lower = *now.layers[position - 1];
    const LayerId lower_id = lower.id();
    std::string description =
        "Merge the layer " + self.layer_label(upper) + " down into " + self.layer_label(lower);
    if (upper.kind() == LayerKind::adjustment) {
        // The lower layer covers what lies below it (in the unit, for a clipped layer), so it
        // alone makes what the adjustment layer acts on: flattening changes that layer only.
        Implementation::FlattenPlan plan;
        plan.adjustment = position;
        plan.into = position - 1;
        plan.within_unit = upper.clipped();
        return self.flatten(plan, StepKind::merge_down, std::move(description), context);
    }

    std::shared_ptr<Layer> merged;
    if (upper.clipped() && covers_in_unit(now.layers, position - 1)) {
        // Inside the unit the lower layer starts the content (as the base) or covers it, so the
        // upper one acts on its samples alone: exactly what the unit computes, and the lower
        // layer keeps its blend mode, opacity, mask and place in the unit.
        merged = with_only_pixels(self.changed_copy(lower),
                                  self.composite_of_layers({plain(self.changed_copy(lower), true),
                                                            plain(self.changed_copy(upper), false)},
                                                           context));
    } else if (covers_below(lower)) {
        // The upper layer over the lower one, as render computes it.
        merged = with_pixels(
            self.changed_copy(lower),
            self.composite_of_layers({now.layers[position - 1], now.layers[position]}, context));
    } else {
        merged = self.merged_by_weights(lower, upper, context);
    }

    DocumentState state = now;
    state.layers[position - 1] = std::move(merged);
    state.layers.erase(state.layers.begin() + static_cast<std::ptrdiff_t>(position));
    state.active = lower_id;
    state.mask_selected = false;
    self.record(std::move(state),
                structure_step(StepKind::merge_down, std::move(description), lower_id), context);
    return lower_id;
}

// --- Merging several layers ---

Document::Implementation::MergePlan
Document::Implementation::merge_plan_in_unit(const std::vector<std::size_t>& entries) const {
    const auto& layers = current().layers;
    MergePlan plan;
    plan.first = entries.front();
    plan.last = entries.back();
    plan.upper.assign(entries.begin() + 1, entries.end());
    const Layer& lowest = *layers[plan.first];
    bool covers = false;
    bool normal_pixels = true;
    for (std::size_t i = plan.first; i <= plan.last; ++i) {
        const Layer& entry = *layers[i];
        if (!std::ranges::binary_search(entries, i)) {
            throw lies_between(entry);
        }
        if (!entry.visible()) {
            throw DocumentError("The layer " + layer_label(entry) +
                                " is hidden. Show it before merging it, or remove it.");
        }
        covers = covers || covers_below(entry);
        normal_pixels = normal_pixels && entry.kind() == LayerKind::pixel &&
                        entry.blend_mode() == BlendMode::normal;
    }
    if (lowest.kind() != LayerKind::pixel) {
        throw DocumentError("The lowest of the layers, " + layer_label(lowest) +
                            ", is an adjustment layer and has no pixels to merge into. " +
                            (lowest.clipped() ? "Merge it together with the layer below it."
                                              : "Put it into a group and merge the group, which "
                                                "takes the layers clipped to it along."));
    }
    if (!lowest.clipped()) {
        plan.way = MergePlan::Way::base;
    } else if (covers) {
        plan.way = MergePlan::Way::cover;
    } else if (normal_pixels) {
        plan.way = MergePlan::Way::weights;
    } else {
        // Every clipped layer has a base.
        const Layer& base = *layers[detail::clip_base(layers, plan.first).value()];
        throw DocumentError(
            "Merging " + named(entries) + " would change the picture: " + layer_label(lowest) +
            " lets what lies below it in its unit show through (by its opacity, mask or blend "
            "mode), and the layers above it depend on that. " +
            (base.kind() == LayerKind::pixel
                 ? "Merge them together with " + layer_label(base) + ", which they are clipped to."
                 : "Put " + layer_label(base) +
                       ", which they are clipped to, into a group and merge the group, which "
                       "takes them along."));
    }
    return plan;
}

Document::Implementation::MergePlan
Document::Implementation::merge_plan(std::span<const LayerId> ids) const {
    const auto& layers = current().layers;
    const std::vector<std::size_t> named_ones = entries_of(ids, false);
    if (named_ones.size() == 1) {
        const Layer& only = *layers[named_ones.front()];
        throw DocumentError(
            only.kind() == LayerKind::group
                ? "The group " + layer_label(only) +
                      " holds everything that is to be merged. Merge Group makes a group one layer."
                : "Merging needs at least two layers, and only " + layer_label(only) +
                      " is named.");
    }
    // Two layers that Merge Down takes merge as it merges them.
    if (named_ones.size() == 2 && named_ones[0] + 1 == named_ones[1]) {
        try {
            static_cast<void>(merge_down_position(layers[named_ones[1]]->id()));
            return MergePlan{.way = MergePlan::Way::down,
                             .first = named_ones[0],
                             .last = named_ones[1],
                             .upper = {named_ones[1]}};
        } catch (const DocumentError&) {
            // The rules below take more; where they refuse too, they say why.
        }
    }
    const std::size_t lowest_base =
        detail::clip_base(layers, named_ones.front()).value_or(named_ones.front());
    if (std::ranges::all_of(named_ones, [&](std::size_t entry) {
            return entry == lowest_base || detail::clip_base(layers, entry) == lowest_base;
        })) {
        return merge_plan_in_unit(named_ones);
    }

    // Layers and groups beside each other, each base with the layers clipped to it.
    const std::vector<std::size_t> entries = entries_of(ids, true);
    const Layer& lowest = *layers[entries.front()];
    MergePlan plan;
    plan.first = entries.front();
    plan.last = detail::unit_end(layers, entries.back());
    plan.upper.assign(entries.begin() + 1, entries.end());
    bool covers = false;
    bool normal_pixels = true;
    std::optional<std::size_t> below;
    for (const std::size_t entry : entries) {
        const Layer& layer = *layers[entry];
        if (layer.parent() != lowest.parent()) {
            throw DocumentError("The layers " + layer_label(lowest) + " and " + layer_label(layer) +
                                " are not in the same group. Move them into one group, or out of "
                                "it, before merging them.");
        }
        if (const std::optional<std::size_t> base = detail::clip_base(layers, entry)) {
            throw DocumentError("The layer " + layer_label(layer) + " is clipped to " +
                                layer_label(*layers[*base]) +
                                " and shows only through it. Merge it together with that layer, "
                                "or release it first.");
        }
        const std::size_t start = detail::block_start(layers, entry);
        if (below && *below + 1 != start) {
            // The entry beside them that lies in the gap: the layers of a group lie below it.
            std::size_t between = *below + 1;
            while (layers[between]->parent() != lowest.parent()) {
                ++between;
            }
            throw lies_between(*layers[between]);
        }
        const std::size_t end = detail::unit_end(layers, entry);
        for (std::size_t i = entry; i <= end; ++i) {
            if (!layers[i]->visible()) {
                throw DocumentError(
                    (layers[i]->kind() == LayerKind::group ? "The group " : "The layer ") +
                    layer_label(*layers[i]) +
                    (i == entry ? "" : ", which is clipped to " + layer_label(layer) + ",") +
                    " is hidden. Show it before merging it, or remove it.");
            }
        }
        // Everything above a layer that covers what lies below it is computed from that layer; so
        // it is where the layer lies in groups of the run that change nothing.
        for (std::size_t i = start; i <= entry && !covers; ++i) {
            covers = covers_below(*layers[i]) && !layers[i]->clipped();
            for (LayerId group = layers[i]->parent(); covers && group != lowest.parent();) {
                const Layer& around = this->layer(group);
                covers = detail::group_is_clear(around);
                group = around.parent();
            }
        }
        normal_pixels = normal_pixels && end == entry && layer.kind() == LayerKind::pixel &&
                        layer.blend_mode() == BlendMode::normal;
        below = end;
    }
    if (lowest.kind() != LayerKind::pixel) {
        const bool group = lowest.kind() == LayerKind::group;
        const bool has_below =
            plan.first > 0 && layers[plan.first - 1]->parent() == lowest.parent();
        throw DocumentError("The lowest of the layers, " + layer_label(lowest) + ", is " +
                            (group ? "a group" : "an adjustment layer") +
                            " and has no pixels to merge into. " +
                            (group       ? "Merge the group into one layer first."
                             : has_below ? "Merge it together with the layer below it."
                                         : "Put the layers into a group and merge the group."));
    }
    if (covers) {
        plan.way = MergePlan::Way::cover;
    } else if (normal_pixels) {
        plan.way = MergePlan::Way::weights;
    } else {
        throw DocumentError(
            "Merging " + named(entries) +
            " would change the picture: none of them covers what "
            "lies below them (normal, opaque and without mask), so the result would depend on it. "
            "Put them into a group and merge the group, which takes in what lies below, or merge "
            "them together with a layer that covers.");
    }
    return plan;
}

std::optional<std::string> Document::merge_layers_problem(std::span<const LayerId> ids) const {
    const Implementation& self = implementation();
    // An unknown layer is no reason but a mistake.
    static_cast<void>(self.entries_of(ids, false));
    try {
        static_cast<void>(self.merge_plan(ids));
    } catch (const DocumentError& error) {
        return std::string(error.what());
    }
    return std::nullopt;
}

LayerId Document::merge_layers(std::span<const LayerId> ids, const ExecutionContext& context) {
    Implementation& self = implementation();
    using Way = Implementation::MergePlan::Way;
    const Implementation::MergePlan plan = self.merge_plan(ids);
    const DocumentState& now = self.current();
    if (plan.way == Way::down) {
        return merge_down(now.layers[plan.last]->id(), context);
    }
    const Layer& lowest = *now.layers[plan.first];
    const LayerId into = lowest.id();
    std::shared_ptr<Layer> merged;
    if (plan.way == Way::weights) {
        const std::size_t count = plan.last - plan.first;
        std::shared_ptr<const Layer> below = now.layers[plan.first];
        for (std::size_t i = 1; i <= count; ++i) {
            merged = self.merged_by_weights(
                *below, *now.layers[plan.first + i],
                context.part(static_cast<double>(i - 1) / static_cast<double>(count),
                             static_cast<double>(i) / static_cast<double>(count)));
            below = merged;
        }
    } else {
        // In a unit as the plain layers they are inside it, a base with its own samples.
        const bool base = plan.way == Way::base;
        const bool in_unit = base || lowest.clipped();
        detail::LayerStack run;
        for (std::size_t i = plan.first; i <= plan.last; ++i) {
            run.push_back(in_unit
                              ? plain(self.changed_copy(*now.layers[i]), base && i == plan.first)
                              : now.layers[i]);
        }
        std::shared_ptr<const Image> pixels = self.composite_of_layers(std::move(run), context);
        merged = base ? with_only_pixels(self.changed_copy(lowest), std::move(pixels))
                      : with_pixels(self.changed_copy(lowest), std::move(pixels));
        DocumentAccess::set_clipped(*merged, lowest.clipped());
    }
    std::string description =
        "Merge " + self.named(plan.upper) + " down into " + self.layer_label(lowest);
    // Inside a unit every layer that goes is named.
    const auto brings = [&now](std::size_t entry) {
        return detail::unit_end(now.layers, entry) > entry;
    };
    if (plan.way == Way::cover && (brings(plan.first) || std::ranges::any_of(plan.upper, brings))) {
        description += ", with the layers clipped to them";
    }

    DocumentState state = now;
    state.layers.erase(state.layers.begin() + static_cast<std::ptrdiff_t>(plan.first) + 1,
                       state.layers.begin() + static_cast<std::ptrdiff_t>(plan.last) + 1);
    state.layers[plan.first] = merged;
    if (holds_one_pixel_layer(state.layers)) {
        DocumentAccess::set_pixels(*merged, with_grid_in_header(state, merged->pixels()));
    }
    state.active = into;
    state.mask_selected = false;
    self.record(std::move(state),
                structure_step(StepKind::merge_down, std::move(description), into), context);
    return into;
}

// --- Flattening the image ---

LayerId Document::flatten_image(const ExecutionContext& context,
                                std::shared_ptr<const Image> pixels) {
    Implementation& self = implementation();
    const DocumentState& now = self.current();
    // A single layer whose mask is switched off covers everything as well, but flattening drops
    // the mask, as it gives one layer without mask.
    if (now.layers.size() == 1 && covers_below(*now.layers.front()) &&
        now.layers.front()->pixels()->metadata().keywords.empty() && !now.layers.front()->mask()) {
        return now.layers.front()->id();
    }
    // A layer in a hidden group counts as hidden.
    const auto shown = [&now](std::size_t position) {
        for (LayerId group = now.layers[position]->parent(); group != LayerId{};) {
            const auto found =
                std::find_if(now.layers.begin(), now.layers.end(),
                             [group](const auto& entry) { return entry->id() == group; });
            if (!(*found)->visible()) {
                return false;
            }
            group = (*found)->parent();
        }
        return now.layers[position]->visible();
    };
    const Layer* kept = nullptr;
    bool kept_shown = false;
    for (std::size_t i = 0; i < now.layers.size(); ++i) {
        const Layer& layer = *now.layers[i];
        if (layer.kind() != LayerKind::pixel) {
            continue;
        }
        const bool layer_shown = shown(i);
        if (kept == nullptr || (layer_shown && !kept_shown)) {
            kept = &layer;
            kept_shown = layer_shown;
        }
    }
    // A document always has a pixel layer.
    const LayerId id = kept->id();
    if (!pixels) {
        pixels = self.composite_of_layers(now.layers, context);
    } else if (pixels->width() != width() || pixels->height() != height() ||
               pixels->channels() != channels()) {
        throw DocumentError("The composite must have the dimensions of the document.");
    }
    DocumentState state = now;
    pixels = with_grid_in_header(state, std::move(pixels));
    const auto flat = with_pixels(self.changed_copy(*kept), std::move(pixels));
    DocumentAccess::set_parent(*flat, LayerId{});
    state.layers = {flat};
    state.active = id;
    state.mask_selected = false;
    self.record(std::move(state), structure_step(StepKind::flatten_image, "Flatten the image", id),
                context);
    return id;
}

} // namespace starbench
