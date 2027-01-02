// SPDX-License-Identifier: GPL-3.0-or-later

// The inside of starbench::Document: the state of a document, the history of states, and the
// render cache. Shared by the source files in this directory; see starbench/document.h and
// starbench/history.h for the rules they implement.

#pragma once

#include "document/history_store.h"

#include <starbench/document.h>
#include <starbench/history.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace detail {

/// Creates and changes layers and selections, whose members are private to the public classes.
struct DocumentAccess {
    [[nodiscard]] static std::shared_ptr<Layer> new_layer() {
        return std::shared_ptr<Layer>(new Layer());
    }
    [[nodiscard]] static std::uint64_t revision(const Layer& layer) noexcept {
        return layer.revision_;
    }
    /// The revision of everything but the name, visibility and mask switch
    /// (Layer::content_revision_).
    [[nodiscard]] static std::uint64_t content_revision(const Layer& layer) noexcept {
        return layer.content_revision_;
    }
    static void set_id(Layer& layer, LayerId id) noexcept { layer.id_ = id; }
    /// For a new layer or a changed copy: a new revision, of the content as well.
    static void set_revision(Layer& layer, std::uint64_t revision) noexcept {
        layer.revision_ = revision;
        layer.content_revision_ = revision;
    }
    /// For a change of name, visibility or mask switch only: a new
    /// revision, the same content.
    static void set_revision_only(Layer& layer, std::uint64_t revision) noexcept {
        layer.revision_ = revision;
    }
    static void set_name(Layer& layer, std::string name) noexcept { layer.name_ = std::move(name); }
    static void set_kind(Layer& layer, LayerKind kind) noexcept { layer.kind_ = kind; }
    static void set_parent(Layer& layer, LayerId parent) noexcept { layer.parent_ = parent; }
    static void set_visible(Layer& layer, bool visible) noexcept { layer.visible_ = visible; }
    static void set_opacity(Layer& layer, double opacity) noexcept { layer.opacity_ = opacity; }
    static void set_blend_mode(Layer& layer, BlendMode mode) noexcept { layer.blend_mode_ = mode; }
    static void set_clipped(Layer& layer, bool clipped) noexcept { layer.clipped_ = clipped; }
    static void set_mask(Layer& layer, std::shared_ptr<const Image> mask) noexcept {
        layer.mask_ = std::move(mask);
    }
    static void set_mask_enabled(Layer& layer, bool enabled) noexcept {
        layer.mask_enabled_ = enabled;
    }
    /// The switch of the mask as it is kept, also for a layer without a mask (Layer::
    /// mask_enabled_), which Layer::mask_enabled reports as on.
    [[nodiscard]] static bool mask_switch(const Layer& layer) noexcept {
        return layer.mask_enabled_;
    }
    /// For a step that gives a layer another mask: the mask, switched on.
    static void set_mask_on(Layer& layer, std::shared_ptr<const Image> mask) noexcept {
        layer.mask_ = std::move(mask);
        layer.mask_enabled_ = true;
    }
    static void set_pixels(Layer& layer, std::shared_ptr<const Image> pixels) noexcept {
        layer.pixels_ = std::move(pixels);
    }
    static void set_process(Layer& layer, const Process* process, ParameterSet parameters) {
        layer.process_ = process;
        layer.parameters_ = std::move(parameters);
    }

    [[nodiscard]] static Selection make_selection(std::shared_ptr<const Image> image, bool inverted,
                                                  bool enabled = true) {
        Selection selection;
        selection.image_ = std::move(image);
        selection.inverted_ = inverted;
        selection.enabled_ = enabled;
        return selection;
    }
};

/// Gives the document model the storage behind a HistoryStorage handle.
struct HistoryAccess {
    [[nodiscard]] static const std::shared_ptr<HistoryStore>&
    store(const HistoryStorage& storage) noexcept {
        return storage.store_;
    }
    [[nodiscard]] static HistoryStorage storage(std::shared_ptr<HistoryStore> store) noexcept {
        return HistoryStorage(std::move(store));
    }
};

/// Everything that undo and redo restore, with the images. Layers and images are shared between
/// states; a state is changed only by replacing a layer, the selection or the metadata as a
/// whole.
struct DocumentState {
    /// The size of every pixel layer (width, height, channels) and of every mask and the
    /// selection (width, height). Only a whole-image step changes it.
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    /// From the bottom to the top.
    std::vector<std::shared_ptr<const Layer>> layers;
    std::optional<Selection> selection;
    std::shared_ptr<const ImageMetadata> metadata;
    /// The revision of the metadata, from the document's revisions (Implementation::
    /// next_revision), for the render cache: a state that is recorded with other metadata than
    /// the state before it gets a new one (Implementation::record), and undo and redo restore
    /// it with the metadata.
    std::uint64_t metadata_revision = 0;
    LayerId active{};
    bool mask_selected = false;
};

/// One layer of a stored state: the layer without its images, and the records of the images.
struct StoredLayer {
    /// The layer with null pixels and mask; it has the revision of the layer it was made from.
    std::shared_ptr<const Layer> properties;
    std::shared_ptr<HistoryImage> pixels;
    std::shared_ptr<HistoryImage> mask;
};

/// A state as the history keeps it: everything that undo and redo restore, with the images
/// replaced by their records, so that the storage decides where the images are kept (see
/// starbench/history.h). Records and properties are shared between states and copies.
struct StoredState {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    /// From the bottom to the top.
    std::vector<StoredLayer> layers;
    /// The selection's image, or null without a selection.
    std::shared_ptr<HistoryImage> selection;
    bool selection_inverted = false;
    bool selection_enabled = true;
    std::shared_ptr<const ImageMetadata> metadata;
    std::uint64_t metadata_revision = 0;
    LayerId active{};
    bool mask_selected = false;
};

/// The records of every image of a stored state, each record once.
[[nodiscard]] std::vector<const HistoryImage*> records_of(const StoredState& state);

/// What looking changes of a layer without a step (see "Showing and hiding layers" and
/// "Switching a mask off and on" in starbench/document.h): its visibility and the switch of its
/// mask. Undo, redo and move_to keep both as they are, by one mechanism; "visibility" in the
/// names of that mechanism (visibility_copy, visibility_changes, VisibilityChange) means both.
struct Look {
    bool visible = true;
    bool mask_enabled = true;

    friend bool operator==(const Look&, const Look&) = default;
};

/// The look of a layer, with the switch of its mask as it is kept, also for a layer without a
/// mask (and for the properties of a stored layer, which hold no images).
[[nodiscard]] inline Look look_of(const Layer& layer) noexcept {
    return Look{.visible = layer.visible(), .mask_enabled = DocumentAccess::mask_switch(layer)};
}

/// The mask of a layer as the composite uses it: its mask while it is switched on, otherwise
/// null, as for a layer without a mask.
[[nodiscard]] inline const Image* shown_mask(const Layer& layer) noexcept {
    return layer.mask_enabled() ? layer.mask().get() : nullptr;
}

/// A layer of a stored state that takes another look: the properties it gets instead.
struct VisibilityChange {
    StoredLayer* layer = nullptr;
    std::shared_ptr<const Layer> properties;
};

/// What recomputing one image that a process step made needs, with the images of the states
/// before and after the step, which the history turns into a Recipe when it records the step.
/// Only for steps that are exactly repeatable (see starbench/history.h). A step on a layer makes
/// one image; a whole-image step makes one for every distinct image of the state, each from its
/// own image before the step and without a selection.
struct PendingRecipe {
    /// The image the step made, in the state after it.
    const Image* result = nullptr;
    /// The target's image and the selection's image (or null) in the state before it.
    const Image* input = nullptr;
    const Image* selection = nullptr;
    bool selection_inverted = false;
    /// The metadata the process saw; null for a mask.
    std::shared_ptr<const ImageMetadata> metadata;
    const Process* process = nullptr;
    std::optional<ParameterSet> parameters;
    double seconds = 0.0;
    /// Whether the process acted on a mask or the selection (ExecutionContext::mask).
    bool mask = false;
};

/// A state to record, with its step and the recipes of the images the step made.
struct Change {
    DocumentState state;
    HistoryStep step;
    std::vector<PendingRecipe> recipes;
    /// Images the step made on the way that the state does not hold, in the order they were
    /// made, such as the result of a process that a new selection was combined from. The
    /// history records them before the images of the state, with their recipes, so that the
    /// recipes of the state's images can refer to them; the records live as long as a recipe
    /// refers to them.
    std::vector<std::shared_ptr<const Image>> intermediates;
};

/// The image a process step makes: the process applied to original (with metadata for
/// a layer's pixels, without for a mask), mixed with original by the selection's weights if
/// there is a selection. The result carries the metadata the process gave it. Document::apply
/// and recomputing a dropped image both use this function, so that they give the same samples.
/// Where model is not null, the process runs through Process::result_keeping_model and model
/// receives its model (not mixed). Throws what Process::apply throws.
[[nodiscard]] Image compute_step(const Image& original, const ImageMetadata* metadata,
                                 const Image* selection, bool selection_inverted,
                                 const Process& process, const ParameterSet& parameters,
                                 const ExecutionContext& context, Image* model = nullptr);

/// One cached composite: the composite of the layers up to and including a layer.
struct CacheEntry {
    LayerId layer{};
    /// The content revisions of the layers that make up the composite, from the bottom: the
    /// opaque pixel layer it starts from (if it does not start from black) and every layer that
    /// takes part up to this one, with marks where a unit begins and ends (see render.cpp). A
    /// change other than name or look gets a new content revision. Every layer in a
    /// chain takes part, so its visibility is fixed, and a layer whose mask is switched off is
    /// followed by a mark of that (append_link), so the switch is fixed too; an entry is valid
    /// exactly when its chain equals the chain of the current layers. An adjustment layer whose
    /// process reads the metadata is followed by the revision of the metadata, and one computed
    /// with its fast variant (layer_runs_fast) by a mark of the variant (append_link): a
    /// composite of the variant is taken only by a render that computes the layer with it
    /// again, and one of the reference only by a render that does not.
    std::vector<std::uint64_t> chain;
    std::shared_ptr<const Image> composite;
    /// Whether the composite is what the CPU computes, bit for bit: no process of a layer in it
    /// ran on a GPU device (runs_on_device). The key does not hold the device, so a composite
    /// computed with the reference (or the fast variant) is reused whatever device the next
    /// render names for it; this says where it came from.
    bool cpu = true;
    /// Whether the last render kept the entry for a layer that did not take part (hidden, or
    /// with a hidden group or base) because it is valid once the layer is shown again, or for a
    /// layer with a mask because it is valid once the mask is switched back. The cache gives
    /// such entries up before those of layers that take part; a layer has at most one entry
    /// that is not standby, and one that is.
    bool standby = false;
};

struct RenderCache {
    std::vector<CacheEntry> entries;
    /// The black image of a document without any visible layer, once it was needed.
    std::shared_ptr<const Image> black;
    std::size_t limit = Document::default_render_cache_limit;
    RenderStatistics last;
};

/// Records of images by the image they stand for, while the images are alive.
using RecordMap = std::vector<std::pair<const Image*, std::shared_ptr<HistoryImage>>>;

/// Appends to the chain of a cached composite (CacheEntry::chain) what fixes the effect of a
/// pixel or adjustment layer or of a group: its content revision, a mark when it has a mask that
/// is switched off, which no revision equals, and for an adjustment layer whose process
/// reads the metadata (ProcessDeclaration::reads_metadata) the revision of the metadata after
/// it. A revision of the metadata never equals one of a layer, since both come from the
/// document's revisions, and the layer's content revision fixes its process, so a chain reads
/// one way only. With fast (fast_layers of the render's context), an adjustment layer that the
/// render computes with its fast variant (layer_runs_fast) is followed by a mark of the variant,
/// which no revision equals.
void append_link(std::vector<std::uint64_t>& chain, const Layer& layer,
                 std::uint64_t metadata_revision, bool fast);

/// Whether a layer is a visible pixel layer that covers everything below it: in the normal mode
/// (every other mode combines it with what lies below), opaque and without mask (or with its mask
/// switched off).
[[nodiscard]] bool covers_below(const Layer& layer);

/// The step of a change of the layers, which is not replayable, with the layer as its target.
[[nodiscard]] HistoryStep structure_step(StepKind kind, std::string description, LayerId layer);

/// A stack of layers from the bottom to the top, as a state holds it.
using LayerStack = std::vector<std::shared_ptr<const Layer>>;

/// The position of the lowest entry of the block of the entry at position: the entry itself for
/// a layer, the lowest layer in it for a group (see "Groups" in starbench/document.h). Works on
/// every stack whose groups have their layers directly below them, also on a part of a state's
/// stack in which some groups are missing.
[[nodiscard]] std::size_t block_start(const LayerStack& layers, std::size_t position);

/// Whether the entry at position lies in the group, directly or deeper.
[[nodiscard]] bool lies_in(const LayerStack& layers, std::size_t position, LayerId group);

/// Whether a group changes nothing: it is visible, opaque and without mask (or with its mask
/// switched off).
[[nodiscard]] bool group_is_clear(const Layer& group);

/// For each entry of a stack, whether the groups it is in let it show (all visible with an
/// opacity above 0), and whether they change nothing (all clear). A group that is missing from
/// the stack counts as clear.
struct GroupPassage {
    std::vector<bool> shown;
    std::vector<bool> clear;
};
[[nodiscard]] GroupPassage group_passage(const LayerStack& layers);

/// Whether the entry at position takes part in the composite: it is visible with an opacity
/// above 0 and so are the groups it is in.
[[nodiscard]] bool takes_part(const LayerStack& layers, std::size_t position);

/// The layers up to and including the one at position, with the groups it is in closed right
/// above it: what render computes as the composite up to that layer.
[[nodiscard]] LayerStack stack_up_to(const LayerStack& layers, std::size_t position);

/// The position of the base of the entry at position (see "Clipping" in starbench/document.h):
/// for a clipped pixel or adjustment layer, the first entry below it, walking down over clipped
/// layers of its group, that is not clipped, if that is a pixel or adjustment layer of the same
/// group. Nothing for a layer that is not clipped, a group, and a clipped layer without such a
/// base (which a state of a document never holds, see release_unbased; on a part of a stack,
/// render treats such a layer as not clipped). Works on parts of a state's stack too.
[[nodiscard]] std::optional<std::size_t> clip_base(const LayerStack& layers, std::size_t position);

/// The position of the top entry of the unit of the entry at position: the last of the clipped
/// layers directly above it whose base it is, or position itself if no layer is clipped to it
/// (always for a clipped layer and a group).
[[nodiscard]] std::size_t unit_end(const LayerStack& layers, std::size_t position);

/// Whether the layer takes part in a composite by its own properties: visible with an opacity
/// above 0.
[[nodiscard]] bool shows(const Layer& layer);

/// Why a layer that is not a pixel layer has no pixels for an operation, as the end of a
/// sentence that starts with the layer's label: " is an adjustment layer and has no pixels of its
/// own" or " is a group and has no pixels of its own".
[[nodiscard]] std::string no_pixels(const Layer& layer);

/// Whether a step of the process computed with the context can be recomputed exactly: a
/// repeatable process of the process list that runs on the CPU (see starbench/history.h).
[[nodiscard]] bool step_is_repeatable(const Process& process, const ExecutionContext& context);

/// Whether Process::apply runs the process on the context's GPU device: the context names one
/// and the process has a GPU implementation, or with GpuAccuracy::fast a fast variant.
[[nodiscard]] bool runs_on_device(const Process& process, const ExecutionContext& context);

/// Whether the process can give another result on a GPU device than on the CPU: it has a GPU
/// implementation whose tolerance is above 0. A tolerance of 0 gives the CPU's samples, bit for
/// bit apart from the bits of NaN.
[[nodiscard]] bool differs_on_device(const Process& process);

/// Whether a render with the context computes the adjustment layers whose process allows it with
/// their fast variants: the context names a device and asks for GpuAccuracy::fast.
[[nodiscard]] bool fast_layers(const ExecutionContext& context);

/// Whether a render with the context computes an adjustment layer of the process with its fast
/// variant: fast_layers, and the process has a fast variant that may be kept
/// (FastGpuImplementation::may_be_kept). Every other adjustment layer is computed with the
/// reference, also where the context asks for the fast variant.
[[nodiscard]] bool layer_runs_fast(const Process& process, const ExecutionContext& context);

/// The context with which a render computes an adjustment layer of the process: the given one,
/// with GpuAccuracy::reference unless layer_runs_fast.
[[nodiscard]] ExecutionContext layer_context(const Process& process,
                                             const ExecutionContext& context);

} // namespace detail

struct Document::Implementation {
    Implementation() = default;
    Implementation(const Implementation& other) = default;
    Implementation& operator=(const Implementation& other) = delete;
    Implementation(Implementation&& other) = delete;
    Implementation& operator=(Implementation&& other) = delete;
    /// Destroys the states from the newest to the oldest, so that no long chain of recipes is
    /// released recursively, and lets the storage know that images may be free now.
    ~Implementation();

    /// states[p] is the state after the first p steps; it has steps.size() + 1 elements.
    std::vector<detail::StoredState> states;
    /// states[current_position] with its images: what the document shows and works on. Its
    /// layers are in the same order as those of the stored state.
    detail::DocumentState current_state;
    std::shared_ptr<const ProjectArchive> archive;
    std::vector<HistoryStep> steps;
    std::size_t current_position = 0;
    /// Where the images of the history are kept; shared with copies of the document.
    std::shared_ptr<detail::HistoryStore> store;
    /// Tells the time of new steps; empty for the system clock. Copies take it along.
    StepClock clock;

    /// Never reused within the document, also not after undo.
    std::uint64_t next_layer_id = 1;
    std::uint64_t next_revision = 1;

    detail::RenderCache cache;

    [[nodiscard]] detail::DocumentState& current() { return current_state; }
    [[nodiscard]] const detail::DocumentState& current() const { return current_state; }

    // --- Layers (document.cpp) ---

    [[nodiscard]] std::size_t position_of(LayerId id) const;
    [[nodiscard]] const Layer& layer(LayerId id) const;

    /// Adds a pixel layer with the pixels, of the document's size, and the mask (null for none,
    /// otherwise checked by the caller) and records the step (Document::add_pixel_layer and
    /// add_image_layer); details follow the source in the description. Throws DocumentError.
    LayerId add_pixel_layer(Image pixels, std::shared_ptr<const Image> mask, std::string name,
                            std::size_t position, const NewPixelLayer& settings,
                            const std::string& details);

    /// A copy of a layer with a new revision, to be changed and put into a new state.
    [[nodiscard]] std::shared_ptr<Layer> changed_copy(const Layer& layer);
    /// A copy of a layer that is shown or hidden, or whose mask is switched: a new revision, but
    /// the content revision of the layer, since nothing else changes (see "Render cache" at
    /// Document::render).
    [[nodiscard]] std::shared_ptr<Layer> visibility_copy(const Layer& layer, detail::Look look);

    /// The current state with the layer at a position replaced.
    [[nodiscard]] detail::DocumentState with_layer(std::size_t at,
                                                   std::shared_ptr<const Layer> layer) const;

    /// Checks an image that is to become a mask or the selection of the current state. Throws
    /// DocumentError.
    void check_weights(const Image& image, const std::string& what) const;

    [[nodiscard]] std::string layer_label(const Layer& layer) const;
    /// "the layer 'Stars'" or "the group 'Glow'".
    [[nodiscard]] std::string named(const Layer& layer) const;

    /// Moves the block of a layer into group at index (see Document::move_layer) and records
    /// the step; nothing if it stays where it is.
    void move_block(LayerId id, LayerId group, std::size_t index);

    // --- Several layers at once (several_layers.cpp) ---

    /// The entries of the current stack that ids stand for, by position from the bottom, each
    /// once: a layer in a group that is among them is left out, since the group brings it. With
    /// units, a clipped layer whose base is among them is left out too, since a base brings the
    /// layers clipped to it. Throws DocumentError for an unknown layer and for no layer at all.
    [[nodiscard]] std::vector<std::size_t> entries_of(std::span<const LayerId> ids,
                                                      bool units) const;
    /// The entries in words: "the layers 'Stars' and 'Glow'", "the groups ...", "the layers and
    /// groups ..."; of more than four, the first three and the number of the others. With units
    /// it says that the layers clipped to them go along, if there are any.
    [[nodiscard]] std::string named(const std::vector<std::size_t>& entries,
                                    bool units = false) const;

    // --- Clipping (clipping.cpp) ---

    /// Releases every clipped layer of the stack that has no base (clip_base): each becomes a
    /// changed copy that is not clipped. Decided on the stack as it is, before any is released,
    /// so that the layers of a unit whose base went away are all released together. record
    /// calls it for every state it records, so that no state holds such a layer.
    void release_unbased(detail::LayerStack& layers);

    /// Why the layer at position of the current state cannot be clipped, or nothing if it can;
    /// for a new layer at position (new_layer), why it cannot be added clipped there.
    [[nodiscard]] std::optional<std::string>
    clip_problem(std::size_t position, bool new_layer = false, const std::string& name = {}) const;

    // --- Processes (document.cpp) ---

    /// The target of the target rule. Throws DocumentError.
    [[nodiscard]] Target default_target() const;

    /// Applies a process to a target in state, which is changed only if this returns. Returns
    /// the history step, and sets recipes to what recomputing the step needs if the step is
    /// exactly repeatable (otherwise to nothing). Throws as Document::apply.
    HistoryStep apply_to_state(detail::DocumentState& state, const Process& process,
                               const ParameterSet& parameters, const Target& target,
                               const ExecutionContext& context,
                               std::vector<detail::PendingRecipe>& recipes, Image* model = nullptr);

    /// Lays the correction of a process that fits a model as a layer above a target in state
    /// (Document::apply_keeping_model with ModelKept::layer); state is changed only if this
    /// returns. Returns the history step and sets recipes as apply_to_state does. Throws as
    /// Document::apply_keeping_model.
    HistoryStep apply_as_layer(detail::DocumentState& state, const Process& process,
                               const ParameterSet& parameters, const Target& target,
                               const ExecutionContext& context,
                               std::vector<detail::PendingRecipe>& recipes);

    /// Applies a process to the pixels of every pixel layer of state (see
    /// Document::apply_to_all_layers); state is changed only if this returns. Returns the
    /// history step and sets recipes as apply_to_state does, one for each layer's result that
    /// can be recomputed. Throws as Document::apply_to_all_layers.
    HistoryStep apply_to_all_in_state(detail::DocumentState& state, const Process& process,
                                      const ParameterSet& parameters,
                                      const ExecutionContext& context,
                                      std::vector<detail::PendingRecipe>& recipes);

    /// Applies a process that changes only the header (ProcessDeclaration::header_only) to the
    /// metadata of state, which is changed only if this returns. Returns the step: of kind
    /// set_metadata, with the process, replayable. Throws as Document::apply.
    HistoryStep apply_to_header(detail::DocumentState& state, const Process& process,
                                const ParameterSet& parameters, const ExecutionContext& context);

    /// Applies a process that changes the image size to the whole image in state: every pixel
    /// layer, every mask and the selection (see Document::apply). state is changed only if this
    /// returns. Returns the history step and sets recipes as apply_to_state does. Throws as
    /// Document::apply.
    HistoryStep apply_to_whole_image(detail::DocumentState& state, const Process& process,
                                     const ParameterSet& parameters,
                                     const ExecutionContext& context,
                                     std::vector<detail::PendingRecipe>& recipes);

    /// Makes the selection of state from the result of a process that makes a selection (see
    /// Document::select); state is changed only if this returns. Returns the history step, and
    /// sets recipes and intermediates to what recomputing the step's images needs. Throws as
    /// Document::select.
    HistoryStep select_in_state(detail::DocumentState& state, const Process& process,
                                const ParameterSet& parameters, SelectionCombination combination,
                                const ExecutionContext& context,
                                std::vector<detail::PendingRecipe>& recipes,
                                std::vector<std::shared_ptr<const Image>>& intermediates);

    /// Applies a process to the weights of the selection of state (see
    /// Document::apply_to_selection), as select_in_state does.
    HistoryStep
    apply_to_selection_in_state(detail::DocumentState& state, const Process& process,
                                const ParameterSet& parameters, const ExecutionContext& context,
                                std::vector<detail::PendingRecipe>& recipes,
                                std::vector<std::shared_ptr<const Image>>& intermediates);

    /// Replays a sequence: on target, or by the target rule and the whole-image rule of
    /// Document::apply if target is empty. Throws as Document::replay.
    void replay(const ProcessSequence& sequence, const std::optional<Target>& target,
                const ExecutionContext& context, const ProcessResolver& resolver);

    // --- History (history.cpp) ---

    /// Starts the history with the state of a new document.
    void start(detail::DocumentState state);

    /// Records steps with the states after each, after the current position: the undone steps
    /// are discarded, the new last state becomes current, the stored states take the visibility
    /// of its layers (visibility_changes), and the storage is asked to bring the histories
    /// within its budgets. Either everything is recorded or, if this throws
    /// (std::bad_alloc only), nothing.
    void record(std::vector<detail::Change> changes, const ExecutionContext& context = {});
    void record(detail::DocumentState state, HistoryStep step,
                const ExecutionContext& context = {});

    /// Whether a change of the parameters of the layer continues the last step (see
    /// Document::set_adjustment_parameters with ParameterEdit::continue_step).
    [[nodiscard]] bool continues_parameter_step(LayerId id) const;
    /// Replaces the state after the last step, which is the current one, by state; the step
    /// stays. state must differ from the state before that step only in images that one of the
    /// two holds. Either everything is replaced or, if this throws (std::bad_alloc only),
    /// nothing.
    void replace_last_state(detail::DocumentState state);
    /// Removes the last step, which is the current one, and makes state current: the state
    /// before that step, as the caller made it again, with the active layer of the current
    /// state. Throws nothing.
    void remove_last_step(detail::DocumentState state) noexcept;

    /// The stored form of state: the records that records knows for its images, new records
    /// (which records then knows too) for the others, with the recipe among recipes that made
    /// them, if any, and the properties of the layers of previous where they are unchanged. The
    /// intermediates (see Change) are recorded first.
    [[nodiscard]] detail::StoredState
    store_state(const detail::DocumentState& state, const detail::StoredState& previous,
                detail::RecordMap& records, std::span<const detail::PendingRecipe> recipes,
                std::span<const std::shared_ptr<const Image>> intermediates);

    /// A stored state with its images: layers that the current state has unchanged are taken
    /// from it, images are restored by the storage. Throws as HistoryStore::restore.
    [[nodiscard]] detail::DocumentState materialize(const detail::StoredState& stored,
                                                    const ExecutionContext& context) const;

    /// Makes the state at a position current. The layers it shares (by identifier) with the
    /// current state keep the look (visibility and switch of the mask) they have in the current
    /// state (see "History" in starbench/document.h). Throws DocumentError with the message
    /// unavailable if the state cannot be restored, and as materialize; then nothing changed.
    void move_to(std::size_t position, const ExecutionContext& context, const char* unavailable);

    /// Makes state current in place, without a step: state is the current state with the look
    /// of layers changed (each such layer a visibility_copy with a new revision). The stored
    /// states take the look as visibility_changes says. Either everything changes
    /// or, if this throws (std::bad_alloc only), nothing.
    void change_visibility(detail::DocumentState state);

    /// What makes the stored states in targets agree with state on the look of layers
    /// (detail::Look): each layer of a stored state that state also holds (by identifier) gets
    /// the visibility and switch of its mask it has in state. stored is the stored form of
    /// state, among targets; its layers whose revision differs from state's (copies that differ
    /// in their look only) get the properties of
    /// state's layers, and every stored layer that shares their properties gets the same.
    /// Other layers that change get new properties with a new revision (and their content
    /// revision), shared where they were shared. Nothing changes until the result is applied
    /// with apply_visibility; the pointers in it stay valid as long as targets are not moved or
    /// resized. Throws std::bad_alloc.
    [[nodiscard]] std::vector<detail::VisibilityChange>
    visibility_changes(const detail::DocumentState& state, const detail::StoredState& stored,
                       std::span<detail::StoredState* const> targets);
    static void apply_visibility(std::vector<detail::VisibilityChange>& changes) noexcept;

    /// Whether the state at a position can be restored. Cheap; never touches the disk.
    [[nodiscard]] bool available(std::size_t position) const;

    /// Marks the current state's images as just used, and asks the storage to bring the
    /// histories within its budgets. Never throws.
    void current_changed() const noexcept;

    // --- Rendering (render.cpp) ---

    [[nodiscard]] std::shared_ptr<const Image> render(const ExecutionContext& context);
    /// The composite of a state with a render cache: the document's own for the current state
    /// (trimmed to its limit afterwards), or one of the caller's. With input_of, the position of
    /// an adjustment layer that takes part in the state, the render stops below the layer and
    /// gives what it hands the layer's process (Document::adjustment_input): null for black.
    [[nodiscard]] std::shared_ptr<const Image>
    render_state(const detail::DocumentState& state, detail::RenderCache& cache,
                 const ExecutionContext& context, std::optional<std::size_t> input_of = {});
    /// The composite of a state: render for a state with the current layers, otherwise
    /// render_state with a cache of its own that is dropped afterwards.
    [[nodiscard]] std::shared_ptr<const Image> composite_of(const detail::DocumentState& state,
                                                            const ExecutionContext& context);
    [[nodiscard]] std::size_t render_cache_memory() const;

    /// Drops cached composites until the cache is within its limit; see set_render_cache_limit.
    /// Returns how many composites of layers that take part it dropped (those of layers no
    /// longer in the document and those kept as standby are not counted).
    std::size_t trim_render_cache() noexcept;
    /// See Document::take_composites.
    void take_composites(const Implementation& other);

    /// The composite of a stack of layers of the document's size, which are layers of the
    /// current state in their order: rendered with a copy of the render cache, so that cached
    /// composites of these layers are reused and the cache stays as it is.
    [[nodiscard]] std::shared_ptr<const Image>
    composite_of_layers(std::vector<std::shared_ptr<const Layer>> layers,
                        const ExecutionContext& context);

    // --- Merging layers (merging.cpp) ---

    /// What flattening an adjustment layer does (see Document::flatten_adjustment_layer):
    /// positions in the current state. Throws DocumentError.
    struct FlattenPlan {
        std::size_t adjustment = 0;
        std::size_t into = 0;
        /// The other layers that contribute to the composite below it, from the bottom.
        std::vector<std::size_t> merged;
        /// Whether the adjustment layer is clipped and flattens into a layer of its unit: the
        /// base, or a clipped pixel layer that covers what lies below it in the unit. Only that
        /// layer's pixels change; it keeps its other properties.
        bool within_unit = false;
    };
    [[nodiscard]] FlattenPlan flatten_plan(LayerId id) const;
    /// Checks merge_down; returns the position of the layer. Throws DocumentError.
    [[nodiscard]] std::size_t merge_down_position(LayerId id) const;

    /// What Document::merge_layers does with a run of the stack.
    struct MergePlan {
        enum class Way {
            down,    ///< Two layers that merge_down takes, with its plan.
            base,    ///< From a base upwards in its unit: its pixels become the content.
            cover,   ///< A layer of the run covers what lies below it: the run's composite.
            weights, ///< Pixel layers in the normal mode: one layer with their joint weight.
        };
        Way way = Way::down;
        /// The run, with the layers that groups and bases bring. The lowest receives the result.
        std::size_t first = 0;
        std::size_t last = 0;
        /// The entries that merge into the lowest, for the description.
        std::vector<std::size_t> upper;
    };
    /// Throws DocumentError where the layers cannot be merged (Document::merge_layers_problem).
    [[nodiscard]] MergePlan merge_plan(std::span<const LayerId> ids) const;
    /// The same for layers of one unit, entries in it from the bottom.
    [[nodiscard]] MergePlan merge_plan_in_unit(const std::vector<std::size_t>& entries) const;

    /// Two pixel layers in the normal mode as one that gives over any composite what the two
    /// give (see Document::merge_down): a changed copy of the lower one, clipped as it is.
    [[nodiscard]] std::shared_ptr<Layer> merged_by_weights(const Layer& lower, const Layer& upper,
                                                           const ExecutionContext& context);
    /// Flattens as planned and records the step of the kind with the description.
    LayerId flatten(const FlattenPlan& plan, StepKind kind, std::string description,
                    const ExecutionContext& context);
};

} // namespace starbench
