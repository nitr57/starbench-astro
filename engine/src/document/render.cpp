// SPDX-License-Identifier: GPL-3.0-or-later

// Flattening a document and the render cache (see Document::render in starbench/document.h).

#include "document/blending.h"
#include "document/document_implementation.h"
#include "document/mixing.h"
#include "document/pixel_metadata.h"
#include "gpu/tiled_kernel.h"
#include "image_with_metadata.h"

#include <starbench/world_coordinates.h>

#include <algorithm>
#include <any>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench {

using detail::CacheEntry;
using detail::covers_below;
using detail::DocumentAccess;
using detail::DocumentState;

namespace {

/// Share of the progress of an adjustment layer taken by its process when the result is mixed
/// with the composite below afterwards; mixing is a single fast pass.
constexpr double process_share = 0.8;

/// Marks in a chain where the content of a unit begins, after the revision of its base (see
/// "Clipping" in starbench/document.h), so that the composite of a base alone and the content
/// of a base with clipped layers are never taken for each other. Revisions are never 0.
constexpr std::uint64_t unit_mark = 0;

/// The mark in a chain after an adjustment layer computed with its fast variant (append_link).
/// Revisions count up from 1 and never reach it.
constexpr std::uint64_t fast_mark = std::numeric_limits<std::uint64_t>::max();

/// The mark in a chain after a layer or group whose mask is switched off (append_link), so that
/// its composites with and without its mask are never taken for each other. Revisions never
/// reach it either.
constexpr std::uint64_t mask_off_mark = std::numeric_limits<std::uint64_t>::max() - 1;

/// A reduced preview may reuse a shortened search only in another approximate render.
constexpr std::uint64_t approximate_mark = std::numeric_limits<std::uint64_t>::max() - 2;

std::size_t bytes_of(const Image& image) { return image.sample_count() * sizeof(float); }

/// What a level of a render computes.
enum class Role {
    /// A layer that is not in a unit, or a base whose clipped layers are all left out: it acts
    /// on the composite below it.
    layer,
    /// A group that mixes what its layers gave with what lay below it.
    group,
    /// The content of an adjustment base with clipped layers: its process on the composite
    /// below the unit, not mixed.
    content,
    /// A clipped layer below the top one of its unit: it acts on the unit's content.
    clipped,
    /// The top clipped layer of a unit that takes part: it acts on the unit's content, which
    /// is then mixed with the composite below the unit as the base mixes its samples.
    unit_top,
};

/// One visible layer above the starting point of a render, a group that mixes, or a part of a
/// unit. Its composite is cached under the identifier of the layer at its position.
struct Level {
    std::size_t position = 0;
    Role role = Role::layer;
    std::vector<std::uint64_t> chain;
    /// The composite up to this layer, if the cache holds a valid one.
    std::shared_ptr<const Image> cached;
    /// For a group and the top of a unit: the level whose composite lies below the group's
    /// block or the unit, or nothing if that is the composite the render starts from.
    std::optional<std::size_t> below;
    /// For the parts of a unit: the position of its base.
    std::size_t base = 0;
    /// For the lowest clipped layer of a unit with a pixel base: the content it acts on is the
    /// base's samples rather than the composite of the level below.
    bool on_base_samples = false;
    /// How many layers the level computes, for the statistics: 2 for the top of a unit with a
    /// pixel base, whose mixing it does as well.
    std::size_t counted = 1;
    /// Whether the cached composite is what the CPU computes (CacheEntry::cpu).
    bool cached_cpu = true;
};

/// A simple stack can pass a tile straight to the next adjustment wherever the
/// intermediate composite would be discarded. Keep the highest composites that fit,
/// and always protect the input to the active layer (trim_render_cache). Scratch
/// renders have no persistent cache. Groups and clipped units can refer back to a
/// lower level, so leave those stacks to the ordinary loop.
std::size_t chain_limit(const std::vector<Level>& levels, const DocumentState& state,
                        const Image& input, const detail::RenderCache* cache) {
    if (levels.size() < 2 || !std::all_of(levels.begin(), levels.end(), [](const Level& level) {
            return level.role == Role::layer;
        })) {
        return 0;
    }
    if (!cache) {
        return levels.size();
    }
    const auto fit = cache->limit / bytes_of(input);
    if (fit == 0) {
        return levels.size();
    }
    if (fit >= levels.size()) {
        return 0;
    }
    std::size_t end = levels.size() - fit + 1;
    const auto active =
        std::find_if(state.layers.begin(), state.layers.end(),
                     [&](const auto& layer) { return layer->id() == state.active; });
    const auto position = static_cast<std::size_t>(active - state.layers.begin());
    for (std::size_t k = 1; k < end; ++k) {
        if (levels[k - 1].position < position && levels[k].position >= position) {
            return k;
        }
    }
    return end;
}

std::vector<detail::TileOperation> adjustment_chain(const std::vector<Level>& levels,
                                                    const DocumentState& state, std::size_t first,
                                                    std::size_t end) {
    std::vector<detail::TileOperation> operations;
    for (std::size_t i = first; i < end; ++i) {
        const Layer& layer = *state.layers[levels[i].position];
        if (layer.kind() != LayerKind::adjustment || layer.blend_mode() != BlendMode::normal ||
            layer.opacity() != 1.0 || detail::shown_mask(layer)) {
            break;
        }
        const auto* adjustment = dynamic_cast<const detail::PointwiseAdjustment*>(layer.process());
        if (!adjustment) {
            break;
        }
        auto step =
            adjustment->prepare({state.width, state.height, state.channels}, *layer.parameters());
        if (!step) {
            break;
        }
        operations.push_back(std::move(*step));
    }
    return operations;
}

const float* samples_or_black(const std::shared_ptr<const Image>& image) {
    return image ? image->samples().data() : nullptr;
}

detail::MixWeights weights_of(const Layer& layer) {
    const Image* mask = detail::shown_mask(layer);
    return detail::MixWeights{.factor = layer.opacity(),
                              .values = mask != nullptr ? mask->samples().data() : nullptr,
                              .inverted = false};
}

/// The context of the process of an adjustment layer in a render, from the render's part for
/// it: the composite as it is, the fast variant where the process allows it (layer_runs_fast),
/// what it finds and measures reported with its layer (LayerFindings), and of the
/// measurements the render gives (LayerMeasurements) its own alone.
ExecutionContext adjustment_context(const Layer& layer, const ExecutionContext& part,
                                    const std::shared_ptr<const Image>& below) {
    ExecutionContext composite = detail::layer_context(*layer.process(), part);
    composite.composite = true;
    composite.immutable_input = below;
    composite.measured.reset();
    if (const auto* given = std::any_cast<LayerMeasurements>(&part.measured)) {
        if (const auto found = given->layers.find(layer.id()); found != given->layers.end()) {
            composite.measured = found->second;
        }
    }
    if (part.findings) {
        composite.findings = [&part, id = layer.id()](const std::any& found) {
            part.findings(std::any(LayerFindings{.layer = id, .found = found}));
        };
    }
    if (part.measurements) {
        composite.measurements = [&part, id = layer.id()](const std::any& measurement) {
            part.measurements(std::any(LayerFindings{.layer = id, .found = measurement}));
        };
    }
    return composite;
}

/// What the process of an adjustment layer gives for below (null for black), which stays cached:
/// the process reads the sky grid of the pixels below, even for cached composites.
Image adjusted(const Layer& layer, const std::shared_ptr<const Image>& below,
               const DocumentState& state, const ExecutionContext& context) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    Image work;
    const auto metadata = below ? metadata_for_pixels(*below, *state.metadata) : *state.metadata;
    if (below) {
        const detail::ImageWithMetadata input(*below, metadata);
        work = layer.process()->result_for(input.image(), *layer.parameters(), context);
    } else {
        work = Image(state.width, state.height, state.channels);
        work.metadata() = *state.metadata;
        layer.process()->apply(work, *layer.parameters(), context);
    }
    work.metadata() = detail::result_grid(*layer.process(), metadata, work.metadata(), below.get());
    return work;
}

/// What a pixel or adjustment layer gives over below (null for black): every layer of a render
/// is computed here, at the top of the stack and in a unit alike, so that the two agree bit for
/// bit.
Image layer_result(const Layer& layer, const std::shared_ptr<const Image>& below,
                   const DocumentState& state, const ExecutionContext& part) {
    const std::size_t plane = state.width * state.height;
    const detail::MixWeights weights = weights_of(layer);
    if (layer.kind() == LayerKind::pixel) {
        // Every sample is written by the mixing. The normal mode takes the mixing alone, as it
        // always did.
        Image mixed = Image::uninitialized(state.width, state.height, state.channels);
        if (layer.blend_mode() == BlendMode::normal) {
            detail::mix_images(samples_or_black(below), layer.pixels()->samples().data(),
                               mixed.samples().data(), plane, state.channels, weights, part);
        } else {
            detail::blend_images(samples_or_black(below), layer.pixels()->samples().data(),
                                 mixed.samples().data(), plane, state.channels, layer.blend_mode(),
                                 weights, part);
        }
        mixed.metadata() = detail::mixed_grid(
            below.get(), layer.pixels()->metadata(), detail::shown_mask(layer), false,
            layer.opacity() == 1.0 && layer.blend_mode() == BlendMode::normal);
        return mixed;
    }
    const bool mixing = layer.blend_mode() != BlendMode::normal || layer.opacity() != 1.0 ||
                        detail::shown_mask(layer) != nullptr;
    // With the fast variant where the process allows it (layer_runs_fast), else the reference.
    const ExecutionContext process_part = mixing ? part.part(0.0, process_share) : part;
    Image work = adjusted(layer, below, state, adjustment_context(layer, process_part, below));
    if (mixing) {
        work.metadata() =
            detail::mixed_grid(below.get(), work.metadata(), detail::shown_mask(layer), false,
                               layer.opacity() == 1.0 && layer.blend_mode() == BlendMode::normal);
        // Blended with the composite below and mixed in one pass, in place.
        detail::blend_images(samples_or_black(below), work.samples().data(), work.samples().data(),
                             plane, state.channels, layer.blend_mode(), weights,
                             part.part(process_share, 1.0));
    }
    return work;
}

/// The content an adjustment base gives its unit: its process on below (null for black), not
/// mixed.
Image base_content(const Layer& base, const std::shared_ptr<const Image>& below,
                   const DocumentState& state, const ExecutionContext& part) {
    return adjusted(base, below, state, adjustment_context(base, part, below));
}

/// Mixes the content of a unit with below (null for black), in place, exactly as the base
/// alone mixes its own samples (a pixel base) or its process's result (an adjustment base).
void mix_unit(const Layer& base, const std::shared_ptr<const Image>& below, Image& content,
              const DocumentState& state, const ExecutionContext& part) {
    const std::size_t plane = state.width * state.height;
    const detail::MixWeights weights = weights_of(base);
    float* samples = content.samples().data();
    content.metadata() =
        detail::mixed_grid(below.get(), content.metadata(), detail::shown_mask(base), false,
                           base.opacity() == 1.0 && base.blend_mode() == BlendMode::normal);
    if (base.kind() == LayerKind::pixel) {
        if (covers_below(base)) {
            // Mixing with the weight 1 gives the content, bit for bit.
            return;
        }
        if (base.blend_mode() == BlendMode::normal) {
            detail::mix_images(samples_or_black(below), samples, samples, plane, state.channels,
                               weights, part);
        } else {
            detail::blend_images(samples_or_black(below), samples, samples, plane, state.channels,
                                 base.blend_mode(), weights, part);
        }
        return;
    }
    if (base.blend_mode() != BlendMode::normal || base.opacity() != 1.0 ||
        detail::shown_mask(base) != nullptr) {
        detail::blend_images(samples_or_black(below), samples, samples, plane, state.channels,
                             base.blend_mode(), weights, part);
    }
}

/// The levels a render of a stack computes, from the bottom, and the composite it starts from.
struct Plan {
    /// The composite the render starts from: the samples of the top layer that covers
    /// everything below it, or null for black.
    std::shared_ptr<const Image> start_composite;
    /// The chain of the start composite: the link of the layer it is, empty for black.
    std::vector<std::uint64_t> start_chain;
    std::vector<Level> levels;
};

/// What a render of the stack computes with the metadata of the revision, without looking at a
/// cache; fast is fast_layers of the render's context (append_link).
Plan plan_render(const detail::LayerStack& layers, std::uint64_t metadata_revision, bool fast) {
    // Whether the groups each layer is in let it show, and whether they change nothing.
    const detail::GroupPassage passage = detail::group_passage(layers);

    // The base of every clipped layer; such a layer is computed with its base. The clipped
    // layers of a base that take part are those that are visible with an opacity above 0.
    std::vector<std::optional<std::size_t>> bases(layers.size());
    for (std::size_t i = 0; i < layers.size(); ++i) {
        bases[i] = detail::clip_base(layers, i);
    }
    const auto members_of = [&layers](std::size_t base) {
        std::vector<std::size_t> members;
        for (std::size_t j = base + 1; j <= detail::unit_end(layers, base); ++j) {
            if (detail::shows(*layers[j])) {
                members.push_back(j);
            }
        }
        return members;
    };

    // The composite starts from the top layer that covers everything below it, or from black. A
    // layer in a group covers what lies below only if its groups change nothing; a clipped
    // layer covers only its unit's content. A base that covers, with clipped layers that take
    // part, starts the composite with its unit, whose mixing gives the content as it is.
    Plan plan;
    std::size_t start = 0;
    std::vector<std::uint64_t> chain;
    for (std::size_t i = layers.size(); i-- > 0;) {
        if (!bases[i] && covers_below(*layers[i]) && passage.clear[i]) {
            if (members_of(i).empty()) {
                start = i + 1;
                plan.start_composite = layers[i]->pixels();
                detail::append_link(chain, *layers[i], metadata_revision, fast);
            } else {
                start = i;
            }
            break;
        }
    }
    plan.start_chain = chain;

    // The layers that take part above it, each with the chain of content revisions its
    // composite depends on. The chain holds every group that shows as well, those that change
    // nothing included: each revision fixes the group its layer is in, so the chain fixes how
    // the layers are grouped. Each revision also fixes whether its layer is clipped, and the
    // marks around the clipped layers of a base fix which layers are clipped to it. Every layer
    // in a chain takes part, so the visibility, which the content revision leaves out, is the
    // same wherever the chain is the same. The revision of the metadata follows each layer whose
    // process reads it (append_link), so a change of the metadata leaves every other composite.
    auto& levels = plan.levels;
    for (std::size_t i = start; i < layers.size(); ++i) {
        const Layer& layer = *layers[i];
        if (bases[i]) {
            // Computed with its base, or not at all where the base does not take part.
            continue;
        }
        if (!passage.shown[i] || !layer.visible() || layer.opacity() == 0.0) {
            continue;
        }
        detail::append_link(chain, layer, metadata_revision, fast);
        if (layer.kind() != LayerKind::group) {
            const std::vector<std::size_t> members = members_of(i);
            if (!members.empty()) {
                // A unit: the content of an adjustment base, each clipped layer acting on the
                // content, and the top one mixing the content with what lies below the unit.
                const std::optional<std::size_t> below =
                    levels.empty() ? std::nullopt : std::optional<std::size_t>(levels.size() - 1);
                const bool pixel_base = layer.kind() == LayerKind::pixel;
                chain.push_back(unit_mark);
                // The content of a unit with a pixel base starts from the base's samples, so the
                // clipped layers below the top one depend on the unit alone: their chains start
                // with the mark and the base, and leave out what lies below the unit. The top
                // one mixes with that, and its chain, as those above it, holds everything.
                std::vector<std::uint64_t> content_chain;
                if (pixel_base) {
                    content_chain.push_back(unit_mark);
                    content_chain.push_back(DocumentAccess::content_revision(layer));
                }
                if (!pixel_base) {
                    levels.push_back(Level{.position = i,
                                           .role = Role::content,
                                           .chain = chain,
                                           .cached = nullptr,
                                           .below = std::nullopt,
                                           .base = i,
                                           .on_base_samples = false,
                                           .counted = 1,
                                           .cached_cpu = true});
                }
                for (std::size_t m = 0; m < members.size(); ++m) {
                    detail::append_link(chain, *layers[members[m]], metadata_revision, fast);
                    if (pixel_base) {
                        detail::append_link(content_chain, *layers[members[m]], metadata_revision,
                                            fast);
                    }
                    const bool top = m + 1 == members.size();
                    if (top) {
                        chain.push_back(unit_mark);
                    }
                    levels.push_back(Level{.position = members[m],
                                           .role = top ? Role::unit_top : Role::clipped,
                                           .chain = pixel_base && !top ? content_chain : chain,
                                           .cached = nullptr,
                                           .below = top ? below : std::nullopt,
                                           .base = i,
                                           .on_base_samples = pixel_base && m == 0,
                                           .counted = top && pixel_base ? 2U : 1U,
                                           .cached_cpu = true});
                }
                i = detail::unit_end(layers, i);
                continue;
            }
        }
        Level level{.position = i,
                    .role = Role::layer,
                    .chain = chain,
                    .cached = nullptr,
                    .below = std::nullopt,
                    .base = 0,
                    .on_base_samples = false,
                    .counted = 1,
                    .cached_cpu = true};
        if (layer.kind() == LayerKind::group) {
            // A group mixes only with an opacity below 1 or a mask, and only if a layer in it
            // shows; its block lies above the start, since a layer in it covers what lies below
            // only if the group changes nothing.
            const std::size_t block = detail::block_start(layers, i);
            if (detail::group_is_clear(layer) || levels.empty() || levels.back().position < block) {
                continue;
            }
            level.role = Role::group;
            for (std::size_t k = levels.size(); k-- > 0;) {
                if (levels[k].position < block) {
                    level.below = k;
                    break;
                }
            }
        }
        levels.push_back(std::move(level));
    }
    return plan;
}

/// The chain of the level the layer at position would have if it were shown, with the groups
/// it is in and the base it is clipped to, and everything else as it is; nothing if it would
/// have no level even so (with an opacity of 0, or as a pixel base of clipped layers).
std::optional<std::vector<std::uint64_t>> chain_if_shown(const detail::LayerStack& layers,
                                                         std::size_t position,
                                                         std::uint64_t metadata_revision,
                                                         bool fast) {
    detail::LayerStack shown = layers;
    const auto show = [&shown](std::size_t at) {
        if (!shown[at]->visible()) {
            auto copy = std::make_shared<Layer>(*shown[at]);
            DocumentAccess::set_visible(*copy, true);
            shown[at] = std::move(copy);
        }
    };
    // A group lies above everything in it; a base lies below its clipped layers, in their group.
    const auto show_with_groups = [&](std::size_t at) {
        show(at);
        for (std::size_t g = at + 1; g < shown.size() && shown[at]->parent() != LayerId{}; ++g) {
            if (shown[g]->id() == shown[at]->parent()) {
                show(g);
                at = g;
            }
        }
    };
    show_with_groups(position);
    if (const std::optional<std::size_t> base = detail::clip_base(shown, position)) {
        show(*base);
    }
    for (const Level& level : plan_render(shown, metadata_revision, fast).levels) {
        if (level.position == position) {
            return level.chain;
        }
    }
    return std::nullopt;
}

/// The chain of the level the layer at position would have with its mask switched the other
/// way, and everything else as it is; nothing if it would have no level then (a group that
/// changes nothing without its mask, a pixel layer that then covers what lies below it and
/// starts the composite, or a layer that does not take part).
std::optional<std::vector<std::uint64_t>> chain_if_switched(const detail::LayerStack& layers,
                                                            std::size_t position,
                                                            std::uint64_t metadata_revision,
                                                            bool fast) {
    detail::LayerStack switched = layers;
    auto copy = std::make_shared<Layer>(*switched[position]);
    DocumentAccess::set_mask_enabled(*copy, !copy->mask_enabled());
    switched[position] = std::move(copy);
    for (const Level& level : plan_render(switched, metadata_revision, fast).levels) {
        if (level.position == position) {
            return level.chain;
        }
    }
    return std::nullopt;
}

/// Throws DocumentError unless the layer, whose label is given, is an adjustment layer.
void check_adjustment(const Layer& layer, const std::string& label) {
    if (layer.kind() != LayerKind::adjustment) {
        throw DocumentError(
            "The layer " + label +
            (layer.kind() == LayerKind::group ? " is a group" : " is a pixel layer") +
            "; only an adjustment layer has a process that receives an image.");
    }
}

/// The stack whose render gives what the process of the adjustment layer at position receives
/// (Document::adjustment_input): the layers up to it with the groups it is in closed above it
/// (stack_up_to), where the layer, those groups and its base take part, shown and with an
/// opacity of 1 where theirs is 0. Their content revisions stay, so the composites cached below
/// are found: none of these changes alters what lies below the layer.
detail::LayerStack input_stack(const detail::LayerStack& layers, std::size_t position) {
    detail::LayerStack stack = detail::stack_up_to(layers, position);
    const auto take_part = [&stack](std::size_t at) {
        const Layer& layer = *stack[at];
        if (layer.visible() && layer.opacity() != 0.0) {
            return;
        }
        auto copy = std::make_shared<Layer>(layer);
        DocumentAccess::set_visible(*copy, true);
        if (copy->opacity() == 0.0) {
            DocumentAccess::set_opacity(*copy, 1.0);
        }
        stack[at] = std::move(copy);
    };
    // The groups lie above the layer, closed in the order from the innermost.
    for (std::size_t at = position; at < stack.size(); ++at) {
        take_part(at);
    }
    if (const std::optional<std::size_t> base = detail::clip_base(stack, position)) {
        take_part(*base);
    }
    return stack;
}

/// The index of the level of the layer at position in a plan of an input_stack. Every such
/// layer has a level.
std::size_t level_of(const Plan& plan, std::size_t position) {
    const auto found = std::find_if(plan.levels.begin(), plan.levels.end(),
                                    [position](const Level& l) { return l.position == position; });
    return static_cast<std::size_t>(std::distance(plan.levels.begin(), found));
}

} // namespace

void Document::set_rendered_solution(const Image& rendered, const ImageMetadata& solved,
                                     std::string description) {
    auto& self = implementation();
    DocumentState state = self.current();
    const auto solution = read_world_coordinates(solved).solution;
    if (!solution) {
        throw DocumentError("The solved picture has no usable astrometric solution.");
    }
    const auto& grid = rendered.metadata();
    if (grid.keywords.empty()) {
        auto header = *state.metadata;
        write_world_coordinates(header, *solution);
        set_metadata(std::move(header), std::move(description));
        return;
    }
    // A chain of editable posters amounts to one scale and translation from
    // the contributing photograph. Its reference pixel follows that same map.
    const auto plan = plan_render(state.layers, state.metadata_revision, false);
    const auto& base = plan.start_composite;
    const bool local = base && !base->metadata().keywords.empty();
    auto header = local ? base->metadata() : *state.metadata;
    auto source = *solution;
    if (!local || grid != header) {
        const auto before = read_world_coordinates(header).solution;
        const auto after = read_world_coordinates(grid).solution;
        if (!before || !after) {
            throw DocumentError("This picture combines different sky grids. Flatten it before "
                                "solving the combined pixels.");
        }
        const double ratio = after->pixel_scale() / before->pixel_scale();
        source = with_pixels_moved(*solution, {ratio, 0, 0, ratio},
                                   {before->reference_pixel.x - ratio * after->reference_pixel.x,
                                    before->reference_pixel.y - ratio * after->reference_pixel.y});
    }
    write_world_coordinates(header, source);
    if (!local) {
        set_metadata(std::move(header), std::move(description));
        return;
    }
    // An opaque duplicate can share the original's samples. Change only the
    // visible copy, and leave the grid of hidden siblings alone.
    const auto passage = detail::group_passage(state.layers);
    for (std::size_t i = state.layers.size(); i-- > 0;) {
        const auto& layer = state.layers[i];
        if (layer->pixels() == base && passage.clear[i] && detail::covers_below(*layer) &&
            !layer->clipped()) {
            auto changed = self.changed_copy(*layer);
            auto copy = std::make_shared<Image>(*base);
            copy->metadata() = detail::pixel_grid(header);
            DocumentAccess::set_pixels(*changed, std::move(copy));
            state.layers[i] = std::move(changed);
            self.record(std::move(state), HistoryStep{.kind = StepKind::set_metadata,
                                                      .description = std::move(description),
                                                      .target = std::nullopt,
                                                      .process = std::nullopt,
                                                      .replayable = false});
            return;
        }
    }
    throw DocumentError("The solved photograph is no longer visible.");
}

bool detail::covers_below(const Layer& layer) {
    return layer.visible() && layer.kind() == LayerKind::pixel &&
           layer.blend_mode() == BlendMode::normal && layer.opacity() == 1.0 &&
           shown_mask(layer) == nullptr;
}

void detail::append_link(std::vector<std::uint64_t>& chain, const Layer& layer,
                         std::uint64_t metadata_revision, bool fast) {
    chain.push_back(DocumentAccess::content_revision(layer));
    // The content revision leaves the switch of the mask out; a layer with its mask on has the
    // chain it always had.
    if (layer.mask() && !layer.mask_enabled()) {
        chain.push_back(mask_off_mark);
    }
    if (layer.kind() != LayerKind::adjustment) {
        return;
    }
    const ProcessDeclaration& declaration = layer.process()->declaration();
    if (declaration.reads_metadata) {
        chain.push_back(metadata_revision);
    }
    if (fast && declaration.fast_gpu && declaration.fast_gpu->may_be_kept) {
        chain.push_back(fast_mark);
    }
}

std::shared_ptr<const Image> Document::Implementation::render(const ExecutionContext& context) {
    return render_state(current(), cache, context);
}

bool Document::depends_on_accuracy() const {
    // The chain of the top level holds every layer that takes part, each adjustment layer that a
    // render asking for the fast variants computes with one followed by its mark (append_link).
    const DocumentState& state = implementation().current();
    const Plan plan = plan_render(state.layers, state.metadata_revision, true);
    return !plan.levels.empty() &&
           std::find(plan.levels.back().chain.begin(), plan.levels.back().chain.end(), fast_mark) !=
               plan.levels.back().chain.end();
}

bool Document::adjustment_runs_in_render(std::size_t position) const {
    if (layer_at(position).kind() != LayerKind::adjustment) {
        return false;
    }
    // An adjustment layer computes in its own level: a layer of the stack, the content of a unit
    // whose base it is, or a layer clipped to a base. The variants change no level.
    const DocumentState& state = implementation().current();
    const Plan plan = plan_render(state.layers, state.metadata_revision, false);
    return std::any_of(plan.levels.begin(), plan.levels.end(),
                       [position](const Level& level) { return level.position == position; });
}

std::shared_ptr<const Image>
Document::Implementation::composite_of(const DocumentState& state,
                                       const ExecutionContext& context) {
    const DocumentState& now = current();
    if (state.width == now.width && state.height == now.height && state.layers == now.layers &&
        state.metadata == now.metadata) {
        return render(context);
    }
    // A state on the way through a replay, such as one after a header step (whose metadata has
    // no revision of its own until it is recorded): rendered without touching the document's
    // cache.
    detail::RenderCache scratch;
    return render_state(state, scratch, context);
}

std::shared_ptr<const Image>
Document::Implementation::composite_of_layers(std::vector<std::shared_ptr<const Layer>> layers,
                                              const ExecutionContext& context) {
    DocumentState state;
    state.width = current().width;
    state.height = current().height;
    state.channels = current().channels;
    state.layers = std::move(layers);
    state.metadata = current().metadata;
    state.metadata_revision = current().metadata_revision;
    // A cached composite names every layer it is made of (its chain), and the metadata where a
    // layer reads it, so it is taken only where this stack is made of the same layers.
    detail::RenderCache scratch;
    scratch.entries = cache.entries;
    scratch.limit = cache.limit;
    return render_state(state, scratch, context);
}

std::shared_ptr<const Image>
Document::Implementation::render_state(const DocumentState& state, detail::RenderCache& into,
                                       const ExecutionContext& context,
                                       std::optional<std::size_t> input_of) {
    const bool own_cache = &into == &cache;
    const auto& layers = state.layers;

    // A composite computed with the fast variant of a layer (layer_runs_fast) is taken only by a
    // render that computes the layer with it again, and one of the reference only by a render
    // that does not: the variant is part of the chain (append_link). The composites below the
    // first such layer serve both.
    const bool fast = detail::fast_layers(context);
    Plan plan = plan_render(layers, state.metadata_revision, fast);
    const std::shared_ptr<const Image> start_composite = plan.start_composite;
    std::shared_ptr<const Image> composite = start_composite;
    std::vector<Level>& levels = plan.levels;
    if (context.approximate) {
        for (auto& level : levels) {
            level.chain.push_back(approximate_mark);
        }
    }
    if (input_of) {
        // What the process of the layer receives: the samples of a pixel base for the lowest
        // layer clipped to it, otherwise the composite of the level below the layer's own, so
        // that only the levels below are computed.
        const std::size_t own = level_of(plan, *input_of);
        if (own == levels.size()) {
            return nullptr;
        }
        if (levels[own].on_base_samples) {
            return layers[levels[own].base]->pixels();
        }
        // A layer clipped above another of a unit with a pixel base receives the unit's content,
        // which starts from the base's samples: the levels below the unit are not needed.
        std::size_t unit_start = 0;
        const Level& level = levels[own];
        if ((level.role == Role::clipped || level.role == Role::unit_top) &&
            layers[level.base]->kind() == LayerKind::pixel) {
            unit_start = own;
            while (unit_start > 0 && levels[unit_start - 1].role == Role::clipped &&
                   levels[unit_start - 1].base == level.base) {
                --unit_start;
            }
        }
        levels.erase(levels.begin() + static_cast<std::ptrdiff_t>(own), levels.end());
        levels.erase(levels.begin(), levels.begin() + static_cast<std::ptrdiff_t>(unit_start));
        if (levels.empty()) {
            return start_composite;
        }
    }
    for (Level& level : levels) {
        const LayerId id = layers[level.position]->id();
        for (const CacheEntry& entry : into.entries) {
            if (entry.layer == id && entry.chain == level.chain) {
                level.cached = entry.composite;
                level.cached_cpu = entry.cpu;
                break;
            }
        }
    }

    // Entries that do not match the current layers are dropped before anything is computed, so
    // that the composite a layer had before its change is gone before the new one is made. Such
    // an entry would become valid again only if undo restored exactly the layers it was computed
    // from. The document's own cache keeps, as standby, the entry of a layer that does not take
    // part (hidden, or with a hidden group or base) if it is what the layer would have if it
    // were shown now: showing the layer again then computes nothing. In the same way it keeps
    // the entry of a layer with a mask that is what the layer would have with its mask switched
    // the other way, so that switching it back computes nothing of the layer. A change below
    // such a layer, or of the layer itself, drops it as well.
    std::vector<bool> keep(into.entries.size(), false);
    for (std::size_t e = 0; e < into.entries.size(); ++e) {
        CacheEntry& entry = into.entries[e];
        const auto level = std::find_if(levels.begin(), levels.end(), [&](const Level& l) {
            return layers[l.position]->id() == entry.layer;
        });
        if (level != levels.end() && level->chain == entry.chain) {
            keep[e] = true;
            entry.standby = false;
            continue;
        }
        if (!own_cache) {
            continue;
        }
        const auto at = std::find_if(layers.begin(), layers.end(),
                                     [&](const auto& layer) { return layer->id() == entry.layer; });
        if (at == layers.end()) {
            continue;
        }
        const auto position = static_cast<std::size_t>(std::distance(layers.begin(), at));
        if (level == levels.end()) {
            const auto shown = chain_if_shown(layers, position, state.metadata_revision, fast);
            keep[e] = shown && *shown == entry.chain;
        }
        if (!keep[e] && (*at)->mask()) {
            const auto switched =
                chain_if_switched(layers, position, state.metadata_revision, fast);
            keep[e] = switched && *switched == entry.chain;
        }
        entry.standby = keep[e];
    }
    std::size_t kept = 0;
    for (std::size_t e = 0; e < into.entries.size(); ++e) {
        if (keep[e]) {
            if (kept != e) {
                into.entries[kept] = std::move(into.entries[e]);
            }
            ++kept;
        }
    }
    into.entries.erase(into.entries.begin() + static_cast<std::ptrdiff_t>(kept),
                       into.entries.end());

    // Only the layers above the highest valid cached composite are computed, from one where every
    // group whose block it lies in, and every unit it lies in, finds the composite below the
    // group or the unit as well.
    const auto usable = [&levels](std::size_t k) {
        if (!levels[k].cached) {
            return false;
        }
        for (std::size_t g = k + 1; g < levels.size(); ++g) {
            const std::optional<std::size_t> below = levels[g].below;
            if (below && *below < k && !levels[*below].cached) {
                return false;
            }
        }
        return true;
    };
    std::size_t first = 0;
    for (std::size_t k = levels.size(); k-- > 0;) {
        if (usable(k)) {
            composite = levels[k].cached;
            first = k + 1;
            break;
        }
    }
    // The composites of the levels, as far as they are known, for the groups and units that mix
    // with them.
    std::vector<std::shared_ptr<const Image>> composites(levels.size());
    // Whether each of them is what the CPU computes (CacheEntry::cpu); the composite the render
    // starts from is samples of a layer, or black.
    std::vector<bool> cpus(levels.size(), true);
    bool composite_cpu = first == 0 || levels[first - 1].cached_cpu;
    RenderStatistics statistics{.computed_layers = 0,
                                .reused_layers = 0,
                                .processed_layers = 0,
                                .device_layers = 0,
                                .dropped_composites = 0};
    for (std::size_t k = 0; k < first; ++k) {
        composites[k] = levels[k].cached;
        cpus[k] = levels[k].cached_cpu;
        statistics.reused_layers += levels[k].counted;
    }

    bool direct = context.gpu.device && !fast && !context.approximate;
    const std::size_t chain_end =
        composite && direct ? chain_limit(levels, state, *composite, own_cache ? &into : nullptr)
                            : 0;
    bool keep_composites = true;
    const auto total = static_cast<double>(levels.size() - first);
    try {
        for (std::size_t k = first; k < levels.size(); ++k) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            ExecutionContext part = context.part(static_cast<double>(k - first) / total,
                                                 static_cast<double>(k - first + 1) / total);
            // Where the layer's process computed (Process::apply), for the statistics; the
            // caller's record learns it as well.
            GpuUse layer_use;
            if (part.gpu.device != nullptr) {
                part.gpu.use = &layer_use;
            }
            std::shared_ptr<const Image> chained;
            if (direct && composite && levels[k].role == Role::layer) {
                // Even a single eligible step can read the original composite directly.
                const auto operations =
                    adjustment_chain(levels, state, k, std::max(k + 1, chain_end));
                if (!operations.empty()) {
                    auto run =
                        context.part(static_cast<double>(k - first) / total,
                                     static_cast<double>(k - first + operations.size()) / total);
                    run.gpu.use = &layer_use;
                    try {
                        Image result = detail::run_tile_chain(*composite, operations, run);
                        if (context.cancel_requested()) {
                            throw ProcessCancelled();
                        }
                        result.metadata() = composite->metadata();
                        chained = std::make_shared<const Image>(std::move(result));
                        // Publish only the last composite. The ordinary loop records its
                        // cache key and propagates the device use to the caller.
                        const auto skipped = operations.size() - 1;
                        k += skipped;
                        statistics.processed_layers += skipped;
                        statistics.device_layers += skipped;
                        statistics.computed_layers += skipped;
                        if (own_cache) {
                            statistics.dropped_composites += skipped;
                        }
                    } catch (const GpuMemoryError&) {
                        // Retry from the untouched host composite. Process::apply handles
                        // memory pressure and reports a CPU fallback for each layer.
                        layer_use.device.store(false);
                        direct = false;
                    }
                }
            }
            const Level& level = levels[k];
            const Layer& layer = *layers[level.position];
            // What lies below a group's block or a unit.
            const auto under = [&]() -> const std::shared_ptr<const Image>& {
                return level.below ? composites[*level.below] : start_composite;
            };
            const bool under_cpu = !level.below || cpus[*level.below];
            // Where the process of an adjustment layer runs, for the statistics and for whether
            // the composite is the CPU's.
            const auto processed = [&](const Layer& by) {
                if (by.kind() != LayerKind::adjustment) {
                    return true;
                }
                ++statistics.processed_layers;
                // A process that would run on the device and computed on the processor instead
                // (for want of memory, or for the image) gives the CPU's composite.
                const bool left = layer_use.processor.load() && !layer_use.device.load();
                if (!left && detail::runs_on_device(*by.process(),
                                                    detail::layer_context(*by.process(), part))) {
                    ++statistics.device_layers;
                    return false;
                }
                return true;
            };
            bool next_cpu = composite_cpu;

            std::shared_ptr<const Image> next;
            switch (level.role) {
            case Role::group: {
                // What the layers in the group gave, mixed with what lay below the group.
                Image mixed = Image::uninitialized(state.width, state.height, state.channels);
                detail::mix_images(samples_or_black(under()), composite->samples().data(),
                                   mixed.samples().data(), state.width * state.height,
                                   state.channels, weights_of(layer), part);
                mixed.metadata() =
                    detail::mixed_grid(under().get(), composite->metadata(),
                                       detail::shown_mask(layer), false, layer.opacity() == 1.0);
                next = std::make_shared<const Image>(std::move(mixed));
                next_cpu = composite_cpu && under_cpu;
                break;
            }
            case Role::layer:
                next = chained ? std::move(chained)
                               : std::make_shared<const Image>(
                                     layer_result(layer, composite, state, part));
                next_cpu = processed(layer) && composite_cpu;
                break;
            case Role::content:
                next = std::make_shared<const Image>(base_content(layer, composite, state, part));
                next_cpu = processed(layer) && composite_cpu;
                break;
            case Role::clipped:
            case Role::unit_top: {
                const Layer& base = *layers[level.base];
                const std::shared_ptr<const Image>& content =
                    level.on_base_samples ? base.pixels() : composite;
                const bool content_cpu = level.on_base_samples || composite_cpu;
                if (level.role == Role::clipped) {
                    next = std::make_shared<const Image>(layer_result(layer, content, state, part));
                    next_cpu = processed(layer) && content_cpu;
                    break;
                }
                Image unit = layer_result(layer, content, state, part.part(0.0, process_share));
                next_cpu = processed(layer) && content_cpu && under_cpu;
                mix_unit(base, under(), unit, state, part.part(process_share, 1.0));
                next = std::make_shared<const Image>(std::move(unit));
                break;
            }
            }

            // The plan assumes every requested fast variant ran. After a fallback the
            // remaining composites may depend on a mixture of variants.
            if (layer_use.fast_fallback.load()) {
                keep_composites = false;
                if (context.gpu.use) {
                    context.gpu.use->fast_fallback.store(true);
                }
            }
            if (context.gpu.use != nullptr) {
                if (layer_use.device.load()) {
                    context.gpu.use->device.store(true);
                }
                if (layer_use.processor.load()) {
                    context.gpu.use->processor.store(true);
                }
                if (layer_use.reference_kernel.load()) {
                    context.gpu.use->reference_kernel.store(true);
                }
            }

            if (keep_composites) {
                // Kept at once: a composite stays valid even if a layer above it fails. It replaces
                // the layer's entry that takes part, if any; an entry kept as standby stays.
                auto entry = std::find_if(
                    into.entries.begin(), into.entries.end(),
                    [&](const CacheEntry& e) { return e.layer == layer.id() && !e.standby; });
                if (entry == into.entries.end()) {
                    into.entries.push_back(CacheEntry{.layer = layer.id(),
                                                      .chain = level.chain,
                                                      .composite = next,
                                                      .cpu = next_cpu});
                } else {
                    // Copied first, so that a failure leaves the entry as it was.
                    std::vector<std::uint64_t> entry_chain = level.chain;
                    entry->chain = std::move(entry_chain);
                    entry->composite = next;
                    entry->cpu = next_cpu;
                    entry->standby = false;
                }
            }
            composites[k] = next;
            cpus[k] = next_cpu;
            composite = std::move(next);
            composite_cpu = next_cpu;
            statistics.computed_layers += level.counted;
        }
    } catch (...) {
        if (own_cache) {
            statistics.dropped_composites += trim_render_cache();
        }
        into.last = statistics;
        throw;
    }

    if (composite) {
        into.black.reset();
    } else {
        // A black image of another size is left from before a whole-image step or its undo.
        if (!into.black || into.black->width() != state.width ||
            into.black->height() != state.height || into.black->channels() != state.channels) {
            into.black =
                std::make_shared<const Image>(Image(state.width, state.height, state.channels));
        }
        composite = into.black;
    }

    if (own_cache) {
        statistics.dropped_composites += trim_render_cache();
    }
    into.last = statistics;
    context.report_progress(1.0);
    return composite;
}

std::shared_ptr<const Image> Document::adjustment_input(LayerId id,
                                                        const ExecutionContext& context) {
    Implementation& self = implementation();
    const DocumentState& now = self.current();
    const std::size_t position = self.position_of(id);
    check_adjustment(*now.layers[position], self.layer_label(*now.layers[position]));
    DocumentState state;
    state.width = now.width;
    state.height = now.height;
    state.channels = now.channels;
    state.layers = input_stack(now.layers, position);
    state.metadata = now.metadata;
    state.metadata_revision = now.metadata_revision;
    // From a copy of the render cache, as the steps that merge layers compute (a cached
    // composite names every layer it is made of, so it is taken only where it is what this
    // stack gives), so that the document's own cache stays as it is.
    detail::RenderCache scratch;
    scratch.entries = self.cache.entries;
    scratch.limit = self.cache.limit;
    return self.render_state(state, scratch, context, position);
}

std::vector<std::uint64_t> Document::adjustment_input_key(LayerId id, bool fast_variants) const {
    const Implementation& self = implementation();
    const DocumentState& state = self.current();
    const std::size_t position = self.position_of(id);
    check_adjustment(*state.layers[position], self.layer_label(*state.layers[position]));
    const detail::LayerStack stack = input_stack(state.layers, position);
    const Plan plan = plan_render(stack, state.metadata_revision, fast_variants);
    const std::size_t own = level_of(plan, position);
    if (own == plan.levels.size()) {
        return {};
    }
    const Level& level = plan.levels[own];
    if (level.on_base_samples) {
        // The base's samples: the chain of a composite that starts with the mark (the content
        // of a unit with a pixel base) holds a clipped layer after the base, so this is no chain
        // of a composite.
        return {unit_mark, DocumentAccess::content_revision(*stack[level.base])};
    }
    // The chain of the composite below, the cache's key of it.
    return own == 0 ? plan.start_chain : plan.levels[own - 1].chain;
}

bool Document::adjustment_input_depends_on(LayerId id, LayerId other) const {
    const Implementation& self = implementation();
    const std::uint64_t revision = DocumentAccess::content_revision(self.layer(other));
    // A chain holds the content revisions of the layers that make the composite; its marks and
    // the revisions of the metadata never equal one of a layer.
    const std::vector<std::uint64_t> key = adjustment_input_key(id);
    return std::find(key.begin(), key.end(), revision) != key.end();
}

std::size_t Document::Implementation::render_cache_memory() const {
    std::size_t bytes = cache.black ? bytes_of(*cache.black) : 0;
    for (const CacheEntry& entry : cache.entries) {
        bytes += bytes_of(*entry.composite);
    }
    return bytes;
}

void Document::Implementation::take_composites(const Implementation& other) {
    if (&other == this) {
        return;
    }
    const DocumentState& state = current();
    const DocumentState& theirs = other.current();
    if (state.width != theirs.width || state.height != theirs.height ||
        state.channels != theirs.channels || state.metadata != theirs.metadata ||
        state.metadata_revision != theirs.metadata_revision) {
        return;
    }
    // Revisions are unique within a document and its history only: copies of one document that
    // change a layer each may give it the same new revision. The layers themselves tell: a copy
    // shares them, and a changed layer is a new one. A level's chain holds only layers at or
    // below its position (the composite it starts from, the groups closed below it, the base of
    // its unit), so where the stacks hold the same layers up to it, an entry of the other with
    // the chain of the level is what this document computes there.
    std::size_t same = 0;
    while (same < state.layers.size() && same < theirs.layers.size() &&
           state.layers[same] == theirs.layers[same]) {
        ++same;
    }
    bool taken = false;
    for (const bool fast : {false, true}) {
        for (const Level& level : plan_render(state.layers, state.metadata_revision, fast).levels) {
            if (level.position >= same) {
                continue;
            }
            const LayerId id = state.layers[level.position]->id();
            const auto found =
                std::find_if(other.cache.entries.begin(), other.cache.entries.end(),
                             [&](const CacheEntry& entry) {
                                 if (entry.layer != id || entry.standby) {
                                     return false;
                                 }
                                 // Transfer the entry with its mark intact.
                                 auto chain = std::span(entry.chain);
                                 if (!chain.empty() && chain.back() == approximate_mark) {
                                     chain = chain.first(chain.size() - 1);
                                 }
                                 return std::ranges::equal(chain, level.chain);
                             });
            if (found == other.cache.entries.end()) {
                continue;
            }
            const auto own = std::find_if(
                cache.entries.begin(), cache.entries.end(),
                [&](const CacheEntry& entry) { return entry.layer == id && !entry.standby; });
            if (own == cache.entries.end()) {
                cache.entries.push_back(*found);
            } else if (own->chain != found->chain) {
                *own = *found;
            } else {
                continue;
            }
            taken = true;
        }
    }
    if (taken) {
        static_cast<void>(trim_render_cache());
    }
}

std::size_t Document::Implementation::trim_render_cache() noexcept {
    std::size_t dropped = 0;
    try {
        std::size_t bytes = render_cache_memory();
        if (bytes <= cache.limit) {
            return 0;
        }
        const DocumentState& state = current();
        const auto& layers = state.layers;

        // Entries are given up in this order: those of layers that are no longer in the
        // document, those kept as standby for layers that do not take part, those of the layers
        // that take part from the bottom of the stack upwards, then the composite below the
        // active layer (that of the highest layer below it), which a live preview of the active
        // layer needs, and last the final composite (that of the highest layer). Where the final
        // composite is the active layer's own, a change of that layer replaces it anyway, and
        // the composite below the active layer is what such a change starts from: the two swap.
        // Within a tier, from the bottom of the stack upwards.
        enum Tier : std::uint8_t { gone, standby, taking_part, second_last, last };
        std::size_t active = 0;
        for (std::size_t i = 0; i < layers.size(); ++i) {
            if (layers[i]->id() == state.active) {
                active = i;
            }
        }
        const auto position_of = [&](LayerId id) -> std::optional<std::size_t> {
            for (std::size_t i = 0; i < layers.size(); ++i) {
                if (layers[i]->id() == id) {
                    return i;
                }
            }
            return std::nullopt;
        };
        std::optional<std::size_t> highest_below_active;
        std::optional<std::size_t> highest;
        for (const CacheEntry& entry : cache.entries) {
            const std::optional<std::size_t> at = position_of(entry.layer);
            if (!at || entry.standby) {
                continue;
            }
            if (*at < active && (!highest_below_active || *at > *highest_below_active)) {
                highest_below_active = at;
            }
            if (!highest || *at > *highest) {
                highest = at;
            }
        }
        const bool top_is_active = highest == active;

        std::vector<std::tuple<Tier, std::size_t, LayerId, bool>> order;
        for (const CacheEntry& entry : cache.entries) {
            const std::optional<std::size_t> at = position_of(entry.layer);
            Tier tier = taking_part;
            if (!at) {
                tier = gone;
            } else if (entry.standby) {
                tier = standby;
            } else if (at == highest) {
                tier = top_is_active ? second_last : last;
            } else if (at == highest_below_active) {
                tier = top_is_active ? last : second_last;
            }
            order.emplace_back(tier, at.value_or(0), entry.layer, entry.standby);
        }
        std::sort(order.begin(), order.end());
        for (const auto& [tier, at, id, standing_by] : order) {
            if (bytes <= cache.limit) {
                break;
            }
            // A layer has at most one entry that is standby and one that is not.
            const auto entry =
                std::find_if(cache.entries.begin(), cache.entries.end(),
                             [layer = id, standing = standing_by](const CacheEntry& e) {
                                 return e.layer == layer && e.standby == standing;
                             });
            bytes -= bytes_of(*entry->composite);
            cache.entries.erase(entry);
            if (tier != gone && tier != standby) {
                ++dropped;
            }
        }
        if (bytes > cache.limit && cache.black) {
            cache.black.reset();
        }
    } catch (...) {
        // Only the bookkeeping can fail (std::bad_alloc); the cache then stays above its limit
        // until the next render.
    }
    return dropped;
}

} // namespace starbench
