// SPDX-License-Identifier: GPL-3.0-or-later

// The document model: an image as a stack of layers, with a selection, one history of steps, undo
// and redo, flattening with a render cache, and replay of process steps.
//
// Structure. A document has a width, height and number of channels, and holds the image's
// metadata (header keywords and ICC profile). Its layers are stacked from the bottom (position 0)
// to the top. Every pixel layer has the document's size and number of channels; every layer mask
// and the selection are single-channel images of the document's width and height with values
// from 0 to 1. A document always has at least one pixel layer. The size is part of the state:
// only a whole-image step (a process that changes the size, such as crop; see apply) changes it,
// for every layer, mask and the selection at once, and undo and redo restore it with them.
//
// Flattening. The composite is built from the bottom to the top, starting from black (0 in every
// sample). Invisible layers are skipped. Each layer has a blend mode (BlendMode, see layer.h)
// that combines the sample below, b, with the layer's sample s into the blended sample B(b, s);
// for an adjustment layer s is process(below), the layer's process applied with its parameters
// to the whole composite of the layers below it. With the weight a = opacity x mask value (the
// mask value is 1 without a mask, and while the mask is switched off, see below), the layer gives
//     out = below + (B(below, s) - below) * a.
// In the normal mode, which every new layer has, B(b, s) = s: a pixel layer gives
//     out = below + (layer - below) * a
// and an adjustment layer gives
//     out = below + (process(below) - below) * a.
// The same mixing rule, with the selection's weight, limits where a process acts
// (Document::apply). Mixing is exact at the ends: a = 0 gives exactly the sample below and a = 1
// exactly the blended sample (in the normal mode the layer's or the process's sample), bit for
// bit, whatever the samples are. For 0 < a < 1, finite samples are mixed in double precision and
// rounded once to 32-bit floating point, so the result lies between the two samples; special
// values are decided without arithmetic: if either sample is NaN the result is NaN (the upper
// sample's NaN if it is one, else the lower one's), if both are the same infinity the result is
// that infinity, if they are opposite infinities it is NaN, and if exactly one is infinite the
// result is that infinity.
//
// Groups. A group (LayerKind::group) is an entry of the stack that holds layers and other
// groups. The stack stays one list from the bottom to the top: the layers of a group come
// directly below the group's own entry, in their order, so that a group with everything in it is
// one contiguous block whose top entry is the group, and positions, layer_at, layer_count and
// layer_ids count every layer and every group. Each layer names the group it is in
// (Layer::parent; LayerId{} at the top level). The composite passes through a group: the layers
// in it act on the composite below the group exactly as if they were not grouped, giving the
// composite c at the top of the group's block; the group then gives
//     out = below + (c - below) * a,
// with a = opacity x mask value of the group and below the composite under the group's block,
// mixed by the rule above. So a group that is visible, opaque and without mask changes nothing
// (out = c, bit for bit); a hidden group, or one with an opacity of 0, gives exactly below and
// its layers are not computed; and a group dims, masks or switches off a set of layers,
// adjustment layers included, all at once. A group has no blend mode of its own. The functions
// below say what they do with groups.
//
// Clipping. A pixel or adjustment layer can be clipped to the layer below it (Layer::clipped,
// set_layer_clipped). Its base is the nearest layer below it in the same group that is not
// clipped itself (clip_base); several clipped layers in a row above one base all clip to it. A
// base is a pixel or adjustment layer: a group is never clipped and never a base, and the
// bottom entry of the stack or of a group is never clipped. The base with its clipped layers is
// a unit, and the unit acts on what lies below it, b, as the base alone would, with the unit's
// content c in place of the base's samples:
//     c = the base's samples (for an adjustment base: process(b), its process on b);
//     for each clipped layer from the bottom up, as a layer acts on what lies below it:
//         c = c + (B(c, s) - c) * a,
//         with s the clipped layer's samples, or process(c) for an adjustment layer, and a its
//         opacity x mask value;
//     out = b + (B'(b, c) - b) * a',
// with B' the base's blend mode and a' its opacity x mask value, every step by the blending
// and mixing rules above. So the clipped layers act on the base's own content, not on the
// composite below, and show only where the base shows. A clipped layer that is hidden or has
// an opacity of 0 is left out, so a unit whose clipped layers are all left out gives exactly,
// bit for bit, what the base alone gives; a base that is hidden or has an opacity of 0 gives
// exactly b, and none of its clipped layers is computed. Every step that changes the stack
// keeps the rule that a clipped layer clips to the nearest layer below it that is not clipped:
// where that is a group or there is none (its base was removed or moved away and the next
// entry below is a group or lies outside the group, or a group was put below it), the clipped
// layer is released in the same step, together with the other clipped layers of the same unit.
// The functions below say what else they do with clipped layers and bases.
//
// Blending. The blended sample of the modes normal, darken and lighten is one of the two samples,
// bit for bit. The other modes compute it in double precision from the two 32-bit samples, by
// the formulas of BlendMode in the order written there, and round it once to 32-bit floating
// point; it is then mixed as above. Nothing is clipped to 0 to 1: samples outside it (linear
// data brighter than 1, negative values after a subtraction) go through the formulas as they
// are, and the result may lie outside 0 to 1 as well (beyond the range of 32-bit floating point
// it becomes infinite). For screen, overlay, soft light, hard light, exclusion, linear burn and
// linear light, whose formulas are meant for 0 to 1, that is what their algebra gives outside
// it: the screen of two samples above 1, for example, is darker than either. Colour dodge,
// colour burn, vivid light and pin light, whose formulas cap the result at 0 or 1 or divide by a
// quantity that reaches 0, use the black and white of the sample below instead, min(0, b) and
// max(1, b) (see BlendMode): the result of vivid light and of the dodge and burn never leaves
// that range, so it is finite for finite samples; that of pin light lies in a range of that width
// moved by the layer (finite as far as floats reach, as for add). The result is continuous
// wherever the mode is: the dodge jumps only where b = 0 and s >= 1, the burn only where b = 1
// and s <= 0 (as the specification's modes do at s = 1 and s = 0), vivid light at the same
// places for s >= 1 and s <= 0. A neutral layer (0 for the dodge, 1 for the burn, 1/2 for vivid
// and pin light) leaves every sample as it is, bright cores above 1 too. Special values in the
// separable modes: if either sample is NaN, the blended
// sample is that NaN (the layer's NaN if both are), except in the normal mode, whose blended sample
// is the layer's sample whatever lies below; infinite samples go through the formula in IEEE 754
// double arithmetic, and an undefined form such as infinity minus infinity or zero times infinity
// gives NaN. So divide by a layer sample of 0 gives an infinity whose sign is that of the sample
// below times that of the zero (0 / 0 gives NaN), and a negative layer sample divides as it is,
// turning the sign; a sample to divide by should therefore be kept away from 0, as the layer
// that Gradient Removal makes is (apply_keeping_model).
//
// Hue, saturation, colour and luminosity, with three channels: the result is the colour source
// (the layer for colour, the composite below for luminosity; for hue the layer and for saturation
// the composite below, each set to the other pixel's saturation by the specification's procedure:
// the brightest channel becomes that saturation, the darkest 0, the middle one keeps its place
// between them, and a grey pixel becomes black) shifted in all three channels by the difference
// between the target luminance (that of the layer for luminosity, of the composite below for the
// others) and its own luminance. The saturation set is that of one of the two pixels, so the
// shifted pixel leaves the range below on one side at most. Where that takes
// a channel below lo, the smaller of 0 and the darkest of the six samples of the two pixels, or
// above hi, the larger of 1 and the brightest of the six, the pixel is moved towards the grey of
// the target luminance just far enough that the channel reaches lo or hi: it keeps its luminance
// and hue, only its saturation drops (a target luminance at lo or hi gives that grey). For two
// pixels with samples from 0 to 1 this is the specification's clipping into 0 to 1; samples
// outside widen the range instead of being clipped, so the bright cores of linear data keep
// their values. A pixel with a NaN or infinite sample in either of the two has no luminance: each
// of its channels is then treated as a grey image, hue, saturation and colour giving the sample
// below and luminosity the layer's, as in documents with other than three channels.
//
// History. Every change made through the document's functions is one step in the document's
// history, with a description, its kind and the layer or mask it acted on, except the choices
// below that are not steps; process steps also hold the process and its parameters and can be
// replayed on other images. Calls that would change nothing record no step where the function
// says so (for example renaming a layer to its own name). Undo and redo move through the steps;
// a new step after an undo discards the steps that were undone. Each step keeps the whole state
// of the document after it (layers, selection, metadata, active layer), but the states share
// every layer and image that a step did not change, so a step costs only the memory of the
// images it replaced. Where the images of older states are kept (in memory, recomputed when
// needed, or on disk) is decided by the document's history storage, which all documents of the
// process share unless a document is given its own: see history.h. Undo and redo restore states
// exactly, bit for bit, wherever their images were kept, with the visibility of layers and the
// switches of their masks as said below.
//
// The active layer, and whether its mask is selected, are part of the state but are not steps:
// choosing a layer is a matter of where the user looks, like scrolling, and undoing a click in the
// layers panel would surprise. Undo and redo restore them as they were when the user left that
// state. Changes of the selection are steps: a selection can take real work to build (a soft
// selection is image data), and losing it to a stray click must be undoable.
//
// Showing and hiding layers and groups (set_layer_visible) is not a step either. Toggling a
// layer's visibility is looking: the user switches a layer off and on to compare, and that must
// neither fill the history nor, after an undo, discard the steps that could be redone, as a new
// step would. The visibility changes the current state and its stored form in place. Undo, redo
// and move_to leave it as it is: every layer of the state they go to that the state they leave
// holds as well (the same LayerId) keeps the visibility it has now, and a layer that only the
// state they go to holds (one that undo brings back, or redo makes again) has the visibility it
// had when the document last was in a state that held it. So going to a state the long way,
// step by step, or directly gives the same visibility. Everything else undo and redo restore
// stays exact. Whatever reads visibility (render, flattened_image and the steps that merge or
// flatten layers) reads the current one. A step that changes the visibility of a layer it keeps
// (flatten_image makes the layer it keeps visible) changes it for every state of the history
// that holds the layer, as a change through set_layer_visible does.
//
// Switching a mask off and on (set_layer_mask_enabled) is looking in the same way, and follows
// the same rules: it is no step, changes the current state and its stored form in place, and
// undo, redo and move_to leave it as it is, exactly as said for visibility above (the switch of
// a layer's mask is part of what that paragraph calls its visibility). A layer whose mask is
// switched off is composed as if it had no mask: its mask value is 1 in the weights of
// "Flattening", "Groups" and "Clipping", so a group whose mask is off weighs by its opacity
// alone. The mask stays with the layer: it can be chosen (mask_selected), painted on, filled,
// processed, inverted and transformed as a mask that is on, and a copy of the layer
// (duplicate_layer) takes it with its switch. Whatever reads the picture (render,
// flattened_image and the steps that merge or flatten layers) reads the current switch, and the
// steps that merge or flatten treat a mask that is off as no mask, since what they keep is what
// render shows (see "Merging layers"). A mask that a step sets, replaces or makes is on: that of
// set_layer_mask, one made from weights (merge_down) and one a layer without a mask gets
// (erase_stroke, transform_layer); such a step switches it on for every state of the history
// that holds the layer, as a step that changes visibility does, so undoing it gives the mask
// before it switched on as well. A step that removes a mask (remove_layer_mask, and a merge that
// drops it) keeps the switch as it is: Layer::mask_enabled reports a layer without a mask as on,
// but the layer keeps the switch as the user left it, so that a mask that undo or redo brings
// back is as the user left it, as with visibility. Every other step keeps the mask and its
// switch of each layer it keeps, except where "Merging layers" says what a merge makes of the
// mask of the layer that receives the pixels. The eraser, which hides a layer through its mask,
// refuses a layer whose mask is off, since its stroke would not show (erase_stroke); on the mask
// itself it paints as on any mask.
//
// Memory. Images that the document holds are never modified once it holds them. Each change
// makes new images for what it changes and shares everything else, between the layers of a
// document, its history, its render cache, copies of the document and the caller (through the
// shared pointers that Layer, Selection and render hand out). Each function below says how many
// image-sized buffers it allocates; "image-sized" means the size of one layer of the document.
//
// Errors. Operations that the document refuses, such as a layer of the wrong size, an unknown
// layer or removing the last pixel layer, throw DocumentError with a message that says what is
// wrong in words a user can act on. Processes report their failures as ProcessError (and its
// kinds ParameterError and ProcessCancelled) and GpuError, which pass through unchanged. Every
// function either does all it says or, when it throws, leaves the document as it was: its layers,
// selection, metadata, active layer, history and render cache. Two exceptions: render drops cached
// composites that do not match the current layers and keeps those it completed before a failure,
// since they are valid; and should memory run out while the history or the cache is trimmed to
// its limit, it keeps more than its limit.
//
// Threads. A document may be used by one thread at a time: no function may run while another
// thread calls a function of the same document, except that const functions may run on several
// threads at once. render is not const, because it fills the render cache. Rendering, applying,
// undo and redo use the threads of the execution context internally and report progress on the
// calling thread. Images handed out by the document are immutable and may be read from any thread
// at any time, also while the document changes or is destroyed. Copies of a document are
// independent: different threads may use different copies at the same time, without any lock of
// the caller, also while the history storage moves the images that the copies share between
// memory, recomputation and disk. Three rules of the engine make that safe:
// - images never change, so a thread that holds one reads the same samples whatever happens to
//   the history's hold on it, and the image stays in memory while any thread holds it;
// - the tier of each shared image (and with it what can_undo and state_info report) is changed
//   and read only under the storage's own lock, which is never held while an image is computed,
//   written or read, so queries stay cheap;
// - a file is deleted only when no state refers to it and no thread is reading it.
// What the copies themselves hold (their layers, stored states and position) is their own. The
// tier of a state can change between a query and the undo that follows, for example when its
// file turns out to be unreadable; the undo then throws and changes nothing.
//
// Processes. Adjustment layers refer to their process; the process must outlive the document,
// its copies and its history. The processes of the process list (all_processes) live as long as
// the program.

#pragma once

#include <starbench/brush.h>
#include <starbench/gradient.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/selection_shape.h>
#include <starbench/similarity.h>

#include <any>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The document refused an operation. The message says what is wrong in words a user can act on.
class DocumentError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// What the process of an adjustment layer found while a render computed the layer
/// (ExecutionContext::findings of the render): the layer and what its process gave, so that a
/// caller that changed one layer can tell its findings from those of the layers above it, which
/// the same render computes again.
struct LayerFindings {
    LayerId layer{};
    std::any found;
};

/// What the processes of adjustment layers measured (ExecutionContext::measurements, which a
/// render reports as LayerFindings), by layer, for a render that runs them with it instead of
/// measuring (ExecutionContext::measured): a render whose context holds this gives the process
/// of each layer named here its measurement, and the processes of all other layers none. For a
/// preview on a reduced copy of a document, whose layers cannot be measured as the whole image
/// is (see Process::runs_measured for what the result is then). The render cache does not tell
/// the composites computed so from those of a render that measures: a document rendered with
/// these is to be rendered with the very same ones each time (a reduced copy kept for a
/// preview), never with others or without.
struct LayerMeasurements {
    std::map<LayerId, std::any> layers;
};

/// What a history step did.
enum class StepKind {
    process,                   ///< A process was applied to a layer's pixels or mask, or to
                               ///< the pixels of all layers (ProcessStep::all_layers).
    whole_image_process,       ///< A process that changes the size acted on the whole image.
    add_layer,                 ///< A pixel or adjustment layer was added.
    remove_layer,              ///< A layer was removed, or several at once.
    move_layer,                ///< A layer was moved to another position.
    duplicate_layer,           ///< A layer was duplicated, or several at once.
    rename_layer,              ///< A layer was renamed.
    set_opacity,               ///< The opacity of a layer was changed.
    set_blend_mode,            ///< The blend mode of a layer was changed.
    set_mask,                  ///< A layer got a mask, or its mask was replaced.
    remove_mask,               ///< A layer's mask was removed.
    set_adjustment_parameters, ///< The parameters of an adjustment layer were changed.
    set_selection,             ///< The selection was set.
    clear_selection,           ///< The selection was removed.
    invert_selection,          ///< The selection was inverted.
    set_metadata,              ///< The document's metadata was replaced.
    select_by_process,         ///< The selection was made from a process's result on the image.
    process_on_selection,      ///< A process acted on the weights of the selection.
    switch_selection,          ///< The selection was switched on or off.
    flatten_adjustment_layer,  ///< An adjustment layer was flattened into the pixels below it.
    merge_down,                ///< A layer was merged into the layer below it, or several.
    flatten_image,             ///< All layers were replaced by one pixel layer of the composite.
    paint,                     ///< A brush, eraser or clone stroke changed pixels or a mask.
    gradient,                  ///< A gradient was painted into a layer's pixels or mask.
    fill,                      ///< A layer's pixels or mask were filled with a value.
    transform_layer,           ///< A layer was moved, scaled, rotated or flipped.
    add_group,                 ///< An empty group was added.
    group_layer,               ///< A layer or group was put into a new group, or several.
    ungroup,                   ///< A group was dissolved; its layers took its place.
    merge_group,               ///< A group became one pixel layer of what it gives.
    clip_layer,                ///< A layer was clipped to the layer below it.
    release_layer,             ///< A clipped layer was released from the layer below it.
};

/// How Document::set_adjustment_parameters records a change.
enum class ParameterEdit {
    /// A step of its own.
    new_step,
    /// Continues the last step if it changed the parameters of the same layer, so that one
    /// editing run in the layer's process window is one step.
    continue_step,
};

/// A moment of the system clock, such as when a step was recorded.
using StepTime = std::chrono::system_clock::time_point;

/// What tells a document the time when it records a step (Document::set_step_clock).
using StepClock = std::function<StepTime()>;

/// One step of a document's history.
struct HistoryStep {
    StepKind kind = StepKind::process;

    /// What the step did, for the user, such as "Histogram Stretch on 'Image'" or "Rename the
    /// layer 'Stars' to 'Stars, reduced'".
    std::string description;

    /// The layer, or the layer's mask, the step acted on; empty for steps that concern the
    /// selection, the metadata, the whole image or all layers (Document::apply_to_all_layers).
    /// For a removed layer it names the layer that was removed.
    std::optional<Target> target;

    /// For process steps of both kinds and for steps of the kinds select_by_process and
    /// process_on_selection: the process and its parameters (with what the step did with the
    /// selection, see ProcessStep). Also for a step of kind set_metadata that a process which
    /// changes only the header made (ProcessDeclaration::header_only, such as Image Header).
    /// Empty for other steps.
    std::optional<ProcessStep> process;

    /// Whether the step can be replayed on another image: true for the steps that hold a
    /// process, false for all others (structural changes, layer properties, the selection set
    /// from an image, inverted, cleared or switched, and metadata set as a whole exist only in
    /// this image).
    bool replayable = false;

    /// When the document recorded the step, by its step clock; empty where that is not known,
    /// in a step that no document recorded. A step that an editing run continues
    /// (ParameterEdit::continue_step) keeps the time it was first recorded at. Like the rest of
    /// the step it is kept by project files.
    std::optional<StepTime> recorded = std::nullopt;
    /// Version that produced the edit, retained when another version saves the project.
    std::string program{};
    std::string comment{};
    /// Identifies a guided step when the user applied it through a workflow.
    std::string workflow_step{};

    /// Switches in effect at the input of this process. Visibility changes do not add steps.
    struct Visibility {
        std::vector<LayerId> hidden;
        std::vector<LayerId> disabled_masks;
        friend bool operator==(const Visibility&, const Visibility&) = default;
    };
    std::optional<Visibility> visibility = std::nullopt;
};

/// The replayable steps of a list of history steps, in their order, each with its description as
/// label. Pass a part of Document::history() to take a range.
[[nodiscard]] ProcessSequence process_sequence(std::span<const HistoryStep> steps);

/// The weights of a selection made from an image, such as another open image: a single-channel
/// image of the same width and height. A single-channel image gives its samples, an image with
/// three or more channels the luminance of its first three as red, green and blue with the
/// weights of Recommendation ITU-R BT.709-6 (2015), item 3.2: 0.2126 R + 0.7152 G + 0.0722 B,
/// and an image with two channels its first. Values are then limited to 0 to 1 on purpose, since
/// a selection holds weights: below 0 (and -infinity) gives 0, above 1 (and +infinity) gives 1,
/// and NaN gives 0. Computed in double precision and rounded once, on the threads of the
/// context. Throws DocumentError for an empty image and ProcessCancelled.
[[nodiscard]] Image grey_weights(const Image& image, const ExecutionContext& context = {});

/// Why a process cannot act on all layers at once (Document::apply_to_all_layers), by its
/// declaration; none where it can.
enum class AllLayersExclusion {
    none,
    /// It makes a selection (ProcessDeclaration::makes_selection): its result is one selection
    /// of the image, made from the composite, not something each layer could receive.
    makes_selection,
    /// It changes only the header (ProcessDeclaration::header_only), which the image has once.
    header_only,
    /// It changes the size (ProcessDeclaration::keeps_size is false): it acts on every layer,
    /// mask and the selection already (Document::apply, "Whole image").
    changes_size,
};

/// Why a process with this declaration cannot act on all layers at once; none where it can.
[[nodiscard]] AllLayersExclusion
all_layers_exclusion(const ProcessDeclaration& declaration) noexcept;

/// How Document::add_pixel_layer makes a pixel layer besides its pixels, name and position.
struct NewPixelLayer {
    /// How the layer mixes with what lies below it.
    BlendMode blend_mode = BlendMode::normal;
    /// From 0 to 1.
    double opacity = 1.0;
    /// Where the pixels came from, such as the name of another image, for the description of
    /// the step; empty for none.
    std::string source;
    /// Whether the new layer is clipped to the layer below it (see "Clipping" at the top of this
    /// file). New layers are not clipped unless asked.
    bool clipped = false;
};

/// Where an image of width x height pixels lies when Document::add_image_layer places it in a
/// document of document_width x document_height pixels: the column and row of the document under
/// the image's top-left pixel, floor((document_width - width) / 2) and floor((document_height -
/// height) / 2), negative where the image is the larger one. So the image is centred, pixel for
/// pixel: its centre lies on the document's centre, or half a pixel to the left of it (above it)
/// where the two widths (heights) differ by an odd number.
[[nodiscard]] PixelOffset centred_placement(std::size_t width, std::size_t height,
                                            std::size_t document_width,
                                            std::size_t document_height) noexcept;

/// A layer or group of DocumentContents, with everything the current state of a document holds
/// of it (see Layer).
struct LayerContents {
    /// Not 0, and unique within the contents.
    LayerId id{};
    LayerKind kind = LayerKind::pixel;
    std::string name;
    /// The group it is in; LayerId{} at the top level.
    LayerId parent{};
    bool visible = true;
    /// From 0 to 1.
    double opacity = 1.0;
    /// Normal for a group.
    BlendMode blend_mode = BlendMode::normal;
    /// Only a pixel or adjustment layer that has a base (see "Clipping" at the top of this file).
    bool clipped = false;
    /// The samples of a pixel layer, of the contents' size and channels. Only an override
    /// of the sky grid can travel with them. Null for an adjustment layer and a group.
    std::shared_ptr<const Image> pixels;
    /// The mask, a single-channel image of the contents' width and height with values from 0 to
    /// 1; null for none.
    std::shared_ptr<const Image> mask;
    /// Whether the mask takes part in the composite (Layer::mask_enabled).
    bool mask_enabled = true;
    /// The process of an adjustment layer and its parameters; null and empty otherwise.
    const Process* process = nullptr;
    std::optional<ParameterSet> parameters;
};

/// Everything the current state of a document holds, for Document::assemble: what a project
/// file keeps of a document (starbench/project_file.h).
struct DocumentContents {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    ImageMetadata metadata;
    /// From the bottom to the top, the layers of a group directly below the group's own entry
    /// (see "Groups" at the top of this file); at least one pixel layer.
    std::vector<LayerContents> layers;
    /// The active layer, and whether its mask is chosen rather than its pixels (the layer has a
    /// mask then).
    LayerId active{};
    bool mask_selected = false;
    /// The selection's samples as they were set (a single-channel image of the contents' width
    /// and height with values from 0 to 1), or null for none, with its flags (see Selection).
    std::shared_ptr<const Image> selection;
    bool selection_inverted = false;
    bool selection_enabled = true;
};

/// What the last call of Document::render did. Both count the visible layers with an opacity
/// above 0 above the layer the composite starts from (see Document::render), and the groups
/// among them whose opacity below 1 or mask make them mix (other groups change nothing and are
/// not counted). In a unit (see "Clipping" at the top of this file) each clipped layer that
/// takes part counts, and so does the base: a pixel base with its top clipped layer, whose
/// composite mixes the unit's content in, an adjustment base for its process.
struct RenderStatistics {
    /// Layers whose composite was computed (mixed, or processed and mixed).
    std::size_t computed_layers = 0;
    /// Layers that were not computed, because a valid composite at or above them was in the
    /// render cache.
    std::size_t reused_layers = 0;
    /// Of the computed layers, the adjustment layers whose process ran.
    std::size_t processed_layers = 0;
    /// Of the processed layers, those whose process ran on the context's GPU device: it has a
    /// GPU implementation (or, with GpuAccuracy::fast, a fast variant that may be kept) and the
    /// context names a device. A process that leaves some work to the CPU by itself counts as well;
    /// one that computed all of it on the processor instead (GpuUse::processor: for want of the
    /// device's memory, or for the image) does not.
    std::size_t device_layers = 0;
    /// Composites of layers that take part which the render cache gave up after the render to
    /// stay within its limit (Document::set_render_cache_limit): a change of a layer above such
    /// a composite computes it again. 0 when the limit holds every composite of the render.
    std::size_t dropped_composites = 0;
};

struct ProjectArchive;

/// An image as a stack of layers, with a selection and a history. See the top of this file for
/// the rules that hold for all functions: structure, flattening, history, memory, errors and
/// threads.
///
/// Copying a document copies no image: the copy shares the images, and its history and render
/// cache, with the original, and both are independent afterwards. A moved-from document may only
/// be destroyed or assigned to; its other functions throw std::logic_error.
class Document {
  public:
    /// The name of the layer that a document made from an image starts with.
    static constexpr std::string_view default_layer_name = "Image";

    /// The render cache's limit when nothing else is set: 2 GiB.
    static constexpr std::size_t default_render_cache_limit = std::size_t{2} << 30U;

    /// A document with one pixel layer, named default_layer_name, that holds the image's samples;
    /// the document takes the image's metadata. The image is moved into the layer, not copied
    /// (pass it with std::move; a copy is made only if the caller passes a copy). The layer is
    /// active and the history is empty. The history keeps its states in the storage given
    /// (copies of the document share it): the storage of the process unless another is given.
    ///
    /// Throws DocumentError if the image is empty.
    explicit Document(Image image, const HistoryStorage& storage = HistoryStorage::shared());

    Document(const Document& other);
    Document& operator=(const Document& other);
    Document(Document&& other) noexcept;
    Document& operator=(Document&& other) noexcept;
    ~Document();

    /// A copy that starts from the current state, as a document made from it would: the same
    /// layers (with their identifiers, names, kinds, groups, properties, masks, processes and
    /// parameters), selection, metadata, size and active layer, sharing every image and the
    /// render cache, but with an empty history whose only state is this one
    /// (history_position() == 0, nothing to undo or redo). The history storage is the same.
    /// Nothing is allocated but the bookkeeping of the layers; the original is not changed.
    [[nodiscard]] Document copy_of_current_state() const;

    /// A document whose current state is contents, as copy_of_current_state of the document it
    /// was taken from would be: the same layers with their identifiers, names, kinds, groups,
    /// properties, masks and switches, processes and parameters, the selection, metadata, size
    /// and active layer, and an empty history (history_position() == 0). New layers get
    /// identifiers above the largest in contents. The images are shared, not copied. Throws
    /// DocumentError if the contents break a rule of the document model (sizes, mask and
    /// selection values, identifiers: 0, twice, or above largest_layer_id; the order of groups,
    /// clipping without a base, an active layer it lacks), and ProcessError or ParameterError for
    /// an adjustment layer whose process cannot be one or whose parameters its check refuses.
    [[nodiscard]] static Document
    assemble(DocumentContents contents, const HistoryStorage& storage = HistoryStorage::shared());

    /// A copy of the current state at another size, for a preview on a reduced copy (see
    /// ReducedPreview in starbench/process_declaration.h): every distinct image of the state
    /// (the pixels of the pixel layers, the masks, the selection) is replaced by reduce of it,
    /// which must give an image of width x height pixels with the channels it had; images shared
    /// by several layers are reduced once. Everything else is as in copy_of_current_state, but
    /// the copy has a render cache of its own and keeps its history in storage. With reduce
    /// picking the same pixels of every image, rendering the copy gives exactly the render of
    /// the document at those pixels for as long as every layer above the bottom mixes pixel by
    /// pixel. Throws DocumentError if reduce gives an image of another size or channel count,
    /// and what reduce throws.
    [[nodiscard]] Document reduced_copy(std::size_t width, std::size_t height,
                                        const std::function<Image(const Image& image)>& reduce,
                                        const HistoryStorage& storage) const;

    [[nodiscard]] std::size_t width() const;
    [[nodiscard]] std::size_t height() const;
    [[nodiscard]] std::size_t channels() const;

    /// The image's metadata: header keywords and ICC profile.
    [[nodiscard]] const ImageMetadata& metadata() const;

    /// Replaces the metadata. A step of kind set_metadata with the description, such as "Plate
    /// Solve" for a new astrometric solution; none if the metadata is equal.
    void set_metadata(ImageMetadata metadata, std::string description = "Change the metadata");

    /// Record the solution of the visible render. Undo the framing of editable poster
    /// layers before writing the solution to the source photograph or its own layer.
    void set_rendered_solution(const Image& rendered, const ImageMetadata& solved,
                               std::string description = "Plate Solve");

    // --- Layers ---------------------------------------------------------------------------------
    //
    // Positions count from the bottom: 0 is the bottom layer, layer_count() - 1 the top layer;
    // they count groups and the layers in them (see "Groups" at the top of this file). Functions
    // that take a LayerId throw DocumentError if the document has no such layer; "layer" there
    // includes groups where a function does not say otherwise.

    [[nodiscard]] std::size_t layer_count() const;

    /// The layer at a position. Throws DocumentError for a position outside the stack. The
    /// reference stays valid until the next call of a non-const function of the document.
    [[nodiscard]] const Layer& layer_at(std::size_t position) const;

    /// Whether the layer at a position takes part in the render: it and every group around it
    /// are visible with an opacity above 0. Throws DocumentError for a position outside the
    /// stack.
    [[nodiscard]] bool layer_takes_part(std::size_t position) const;

    /// Whether a render of the current state runs the process of the adjustment layer at a
    /// position, by the render's own plan: the layer takes part (layer_takes_part), so does the
    /// base it is clipped to, and it lies above the composite the render starts from (the top
    /// layer that covers everything below it). False for a layer that is no adjustment layer.
    /// Whatever the device and accuracy of the render. Computes nothing. Throws DocumentError
    /// for a position outside the stack.
    [[nodiscard]] bool adjustment_runs_in_render(std::size_t position) const;

    /// The layer with the given identifier. Validity of the reference as for layer_at.
    [[nodiscard]] const Layer& layer(LayerId id) const;

    /// The position of a layer.
    [[nodiscard]] std::size_t position_of(LayerId id) const;

    /// Whether the document has a layer with this identifier.
    [[nodiscard]] bool contains(LayerId id) const;

    /// The identifiers of all layers, from the bottom to the top.
    [[nodiscard]] std::vector<LayerId> layer_ids() const;

    /// The layers and groups directly in a group, from the bottom to the top; with LayerId{}
    /// those at the top level of the stack. Throws DocumentError if the layer is not a group.
    [[nodiscard]] std::vector<LayerId> children(LayerId group = LayerId{}) const;

    /// Adds a pixel layer at a position (0 to layer_count(); the layers from there upwards move
    /// up by one). The new layer goes into the group of the entry directly below the position,
    /// beside that entry (beside a group, not into it), or to the top level at position 0; so
    /// a new layer at the position above a layer joins that layer's group. The image is moved
    /// into the layer, not copied; its metadata is dropped, since the document holds the
    /// metadata. The new layer is visible, opaque, without mask, and becomes the active layer. A
    /// step of kind add_layer.
    ///
    /// Throws DocumentError if the image does not have the document's width, height and number
    /// of channels, or the position is outside 0 to layer_count().
    LayerId add_pixel_layer(Image pixels, std::string name, std::size_t position);

    /// The same, in one step, with the blend mode and opacity of the new layer and, in its
    /// description, where the pixels came from: "Add the pixel layer 'Stars' from 'M42_stars'",
    /// followed by ", blend mode Add" for a mode other than normal and ", opacity 0.5" for an
    /// opacity below 1, and ", clipped to 'Image'" for a layer that settings.clipped clips to
    /// the layer below it. So stars taken from another image go back onto a starless image as
    /// one step that undo takes back at once. Throws DocumentError as above, for an opacity that
    /// is not a number from 0 to 1 or a mode that is not one of BlendMode's values, and when
    /// the layer is to be clipped where it cannot be (clip_problem gives the reasons: at the
    /// bottom of the stack or of a group, or directly above a group, beside it).
    LayerId add_pixel_layer(Image pixels, std::string name, std::size_t position,
                            const NewPixelLayer& settings);

    /// Adds a pixel layer that holds an image of any size and of the document's number of
    /// channels or another that has a grey of it, such as the composite of another open image,
    /// as add_pixel_layer with settings does, in one step. The image is not changed and its
    /// metadata is not taken.
    ///
    /// Channels. An image with the document's number of channels is taken as it is, a
    /// single-channel image goes into every channel, and an image with three channels (red,
    /// green, blue) goes into a single-channel document as its luminance Y = 0.2126 R + 0.7152 G
    /// + 0.0722 B (Recommendation ITU-R BT.709-6, item 3.2), the grey that the blend modes and
    /// extract_luminance with LuminanceKind::luminance measure, computed in double precision and
    /// rounded once. Other numbers of channels have no rule and are refused.
    ///
    /// Size. An image of the document's width and height fills the layer sample for sample.
    /// Another image is placed centred (centred_placement), pixel for pixel, without resampling:
    /// what reaches beyond the document is cut off, and the document keeps its size. Where the
    /// image does not reach, the layer's samples are 0 and the layer gets a mask that is 0 there
    /// and 1 where the image lies, so that the layers below show there; as in transform_layer,
    /// the layer at the bottom of the stack (position 0) gets no mask, since below it is only
    /// the black that the composite starts from, which its samples of 0 give already. An image
    /// that covers the whole document needs no mask. The layer can then be moved with
    /// transform_layer, which moves the mask with it.
    ///
    /// The description is add_pixel_layer's, with the placement after the source when the size
    /// differs and the grey when the image was in colour: "Add the pixel layer 'Stars' from
    /// 'M42', 1200 x 800 pixels placed centred with its top-left pixel at (100, -50), as grey by
    /// its luminance". Allocates one image-sized buffer for the pixels, one single-channel image
    /// for a mask, and a plane of the image's size for a luminance.
    ///
    /// Throws DocumentError for an empty image, numbers of channels without a rule, and as
    /// add_pixel_layer for the settings and the position; ProcessCancelled. In every case the
    /// document is left as it was.
    LayerId add_image_layer(const Image& image, std::string name, std::size_t position,
                            const NewPixelLayer& settings = {},
                            const ExecutionContext& context = {});

    /// Adds an adjustment layer at a position, as add_pixel_layer does, with the process and its
    /// parameters, clipped to the layer below it if clipped is true. No image is allocated. A
    /// step of kind add_layer, described as "Add the adjustment layer 'Curves' (Curves)", with
    /// ", clipped to 'Stars'" for a clipped layer.
    ///
    /// With mask_from_selection the selection becomes the mask of the new layer and is cleared in
    /// the same step, as set_layer_mask_from_selection does it; the description then ends with
    /// ", with the selection as its mask". Without a selection, or with one that is switched off,
    /// which stays, the layer gets no mask.
    ///
    /// Throws ProcessError if the process does not keep the image size or is not repeatable (only
    /// such processes can be adjustment layers, see ProcessDeclaration::repeatable),
    /// ParameterError if the parameters belong to another process or fail its check for the
    /// document's size (Process::check_for), and DocumentError for a position outside 0 to
    /// layer_count() and for a layer to be clipped where it cannot be (as add_pixel_layer).
    LayerId add_adjustment_layer(const Process& process, ParameterSet parameters, std::string name,
                                 std::size_t position, bool clipped = false,
                                 bool mask_from_selection = false);

    /// Adds an empty group at a position, as add_pixel_layer places a layer, and makes it the
    /// active layer. It is visible, opaque and without mask. No image is allocated. A step of
    /// kind add_group, described as "Add the group 'Group'". Throws DocumentError for a position
    /// outside 0 to layer_count().
    LayerId add_group(std::string name, std::size_t position);

    /// Puts a layer (or a group with everything in it) into a new group that takes its place in
    /// the stack, and makes the new group the active layer. The picture stays exactly the same,
    /// since a new group is visible, opaque and without mask. No image is allocated. A step of
    /// kind group_layer, described as "Put the layer 'Stars' into the new group 'Group'".
    /// Returns the group's identifier.
    ///
    /// A base goes into the group with the layers clipped to it ("Put the layer 'Stars' and the
    /// layers clipped to it into the new group 'Group'"), so the picture stays the same. A
    /// clipped layer goes in alone and is released, since it becomes the bottom layer of the
    /// group, and so are the clipped layers above it, which the group now lies below.
    LayerId group_layer(LayerId id, std::string name);

    /// Dissolves a group: the layers and groups directly in it take its place, in their order,
    /// in the group it was in. The group's visibility, opacity and mask are dropped with it; the
    /// layers keep their own. So the picture stays the same when the group was visible, opaque
    /// and without mask; otherwise what the group hid or dimmed shows fully. If the group was
    /// active, its top layer becomes active (the entry below it if it was empty). No image is
    /// allocated. A step of kind ungroup, described as "Ungroup 'Glow'". Throws DocumentError if
    /// the layer is not a group.
    void ungroup(LayerId group);

    /// Removes a layer, or a group with everything in it. If the active layer is removed, the
    /// entry that was below it becomes active, or the new bottom layer if it was at the bottom.
    /// A step of kind remove_layer. The layers clipped to a removed base stay clipped and clip to
    /// the next layer below in the group, the base of that layer if it is clipped itself; they
    /// are released where that is a group or there is none (see "Clipping" at the top of this
    /// file).
    ///
    /// Throws DocumentError if it is the only pixel layer, or a group that holds every pixel
    /// layer: a document always has one.
    void remove_layer(LayerId id);

    /// Moves a layer (a group with everything in it) within its group: to position among the
    /// layers and groups directly in that group (0 to their number - 1, from the bottom), counted
    /// in the resulting order. In a document without groups this is the position in the stack.
    /// A step of kind move_layer; none if the layer is there already. Throws DocumentError for a
    /// position outside the group.
    ///
    /// Clipping keeps its rule (see the top of this file): a moved clipped layer stays clipped
    /// and clips to the nearest layer below its new place that is not clipped, and is released
    /// where that is a group or there is none; the clipped layers of a moved base stay where
    /// they are and clip to the next layer below them in the same way; a layer that is not
    /// clipped and lands between a base and its clipped layers becomes the base of those above
    /// it (a group landing there releases them).
    void move_layer(LayerId id, std::size_t position);

    /// Moves a layer (a group with everything in it) into a group, LayerId{} for the top level,
    /// to position among the layers and groups directly in it (0 to their number, from the
    /// bottom, counted without the layer that moves). Moving within its own group is as above.
    /// A step of kind move_layer, described as "Move the layer 'Stars' into the group 'Glow'",
    /// "... out of the group 'Glow'" or "Move the layer 'Stars'"; none if the layer is there
    /// already. Clipping as above. Throws DocumentError if the group is not a group, is the
    /// layer itself or lies inside it, or the position is outside the group.
    void move_layer(LayerId id, LayerId group, std::size_t position);

    /// Adds a copy of a layer directly above it, named "<name> copy", and makes it the active
    /// layer. The copy shares the samples and the mask of the original (no image is copied); it
    /// has its own identifier. A group is copied with everything in it: the layers in the copy
    /// keep their names and get identifiers of their own. A copy of a clipped layer is clipped
    /// to the same base. A base is copied with the layers clipped to it (hidden ones included),
    /// which keep their names and are clipped to the copy; the copies go directly above the
    /// unit, so that the original keeps its clipped layers ("Duplicate the layer 'Stars' and the
    /// layers clipped to it"). A step of kind duplicate_layer. Returns the copy's identifier
    /// (of the base's copy).
    LayerId duplicate_layer(LayerId id);

    // --- Several layers at once ---
    //
    // remove_layers, duplicate_layers, group_layers and merge_layers do for several layers in one
    // step what the function for one layer does for one, with steps of the same kinds. ids names
    // the layers in any order; one named twice counts once. What a layer brings along need not be
    // named, and counts once if it is: a group brings everything in it, and a base the layers
    // clipped to it, except when they are removed or merged inside their unit, where only what is
    // named counts. What is left are the entries the step works on and its description names
    // ("Duplicate the layers 'Image' and 'Stars'"; of more than four the first three and the
    // number of the others, and that layers clipped to them go along, if there are any). If that
    // is one entry, the step is the one of the function for one layer, and merge_layers refuses.
    // All throw DocumentError for an unknown layer and if no layer is named.

    /// Removes the layers, groups with everything in them. If the active layer goes, the next
    /// entry below it that stays becomes active, or the new bottom layer. Clipped layers that
    /// stay behave as in remove_layer. The step's target is the topmost of the entries. Throws
    /// DocumentError if no pixel layer would remain.
    void remove_layers(std::span<const LayerId> ids);

    /// Adds copies of the layers, each as duplicate_layer makes them ("<name> copy", sharing the
    /// samples), as one run in the order of the originals, and makes that of the topmost active.
    /// The run goes directly above the topmost of the layers, in its group: above the whole unit
    /// of a layer with clipped layers, or clipped itself. Copies of layers that are all clipped to
    /// one base stay in its unit, directly above the topmost of them; otherwise the copy of a
    /// clipped layer whose base is not copied with it is not clipped. The originals stay as they
    /// are. Returns the copies from the bottom: of the layers named in ids and of the layers
    /// clipped to them; what is in a group only if it is named. The active layer and the target is
    /// the copy of the topmost entry.
    std::vector<LayerId> duplicate_layers(std::span<const LayerId> ids);

    /// Puts the layers into a new group, in their order, and makes it the active layer. The group
    /// goes to the place of the topmost of them, in its group: above the whole unit if that layer
    /// is clipped and its base is not among them. A clipped layer whose base is not among them is
    /// released. The picture stays exactly the same if the layers lie directly above each other
    /// in one group and no clipped layer is released; otherwise it can change, as when a layer is
    /// moved. Groups the layers come from stay, also empty. Returns the group's identifier.
    LayerId group_layers(std::span<const LayerId> ids, std::string name);

    /// Merges the layers into the lowest of them, which keeps its identifier and name and becomes
    /// the active layer: merge_down for a run of layers. The picture stays the same, exactly or
    /// within rounding as merge_down says, and what lies below the run never goes into the
    /// pixels. The layers lie directly above each other in one group (nothing that is not named
    /// lies between them), are visible, as are the layers clipped to them, and the lowest is a
    /// pixel layer:
    /// - two layers that merge_down takes merge as it merges them;
    /// - layers of one unit merge inside it. With the base, its pixels become the unit's content
    ///   up to the topmost of them, and it keeps its blend mode, opacity and mask; without it,
    ///   they become one clipped layer, by the two rules below within the unit;
    /// - if one of the layers is a pixel layer that covers what lies below it (normal, opaque,
    ///   without mask and not clipped, also in a group of the run that changes nothing), the
    ///   lowest gets the composite of the run, normal, opaque and without mask. Exact. There may
    ///   be adjustment layers and groups among them;
    /// - if all are pixel layers in the normal mode without clipped layers, the lowest gets the
    ///   samples and the weight that merge_down computes, pair by pair from the bottom;
    /// - anything else is refused, since the result would depend on what lies below the run. A
    ///   group of the layers can be merged then (merge_group), which takes that in.
    /// Sky coordinates that the pixels hold for themselves (a layer annotated on its own) go into
    /// the document's header if the merge leaves one pixel layer, as in flatten_image; merge_down
    /// of two pixel layers leaves them with the pixels.
    ///
    /// A step of kind merge_down with the target of the lowest layer, described as "Merge the
    /// layers 'Stars' and 'Glow' down into 'Image'". Returns the lowest layer's identifier.
    ///
    /// Throws DocumentError as merge_layers_problem says, and what render throws, including
    /// ProcessCancelled and GpuError.
    LayerId merge_layers(std::span<const LayerId> ids, const ExecutionContext& context = {});

    /// Why merge_layers(ids) would refuse, in the words of its DocumentError, or nothing if it can
    /// merge. Throws DocumentError for an unknown layer and if no layer is named.
    [[nodiscard]] std::optional<std::string>
    merge_layers_problem(std::span<const LayerId> ids) const;

    /// Renames a layer. Names need not be unique. A step of kind rename_layer; none if the name
    /// is the same.
    void rename_layer(LayerId id, std::string name);

    /// Shows or hides a layer or a group. Not a step (see the top of this file): the history
    /// keeps its steps and its position, and steps that were undone stay redoable. No image is
    /// allocated. The render cache recomputes only the composites above the layer; the
    /// composites of a layer that is hidden are kept as long as they stay valid, so showing it
    /// again computes nothing of it (see "Render cache" at render). The states of the history
    /// that hold the layer take the new visibility, so undo, redo and move_to keep it. Nothing
    /// happens if the layer is shown or hidden already.
    void set_layer_visible(LayerId id, bool visible);

    /// Switches the mask of a layer or a group off (enabled false) or on again, without removing
    /// it (see "Switching a mask off and on" at the top of this file). Not a step, by the rules
    /// of set_layer_visible: the history keeps its steps and its position, steps that were undone
    /// stay redoable, and the states of the history that hold the layer take the new switch, so
    /// undo, redo and move_to keep it. No image is allocated; the layer keeps sharing its samples
    /// and mask. The render cache recomputes only the composites at and above the layer, and
    /// keeps the layer's composite with the mask switched the other way as long as it stays
    /// valid, so switching back computes nothing of the layer (see "Render cache" at render).
    /// Nothing happens if the mask is off or on already.
    ///
    /// Throws DocumentError if the layer has no mask.
    void set_layer_mask_enabled(LayerId id, bool enabled);

    /// Sets the opacity of a layer. A step of kind set_opacity; none if nothing changes. Throws
    /// DocumentError if the opacity is not a number from 0 to 1.
    void set_layer_opacity(LayerId id, double opacity);

    /// Sets the blend mode of a layer (see BlendMode in layer.h). Only a property of the layer
    /// changes: no image is allocated, the layer keeps sharing its samples and mask, and the
    /// render cache recomputes the composites at and above the layer only. A step of kind
    /// set_blend_mode, described as "Set the blend mode of the layer 'Stars' to Screen"; none if
    /// nothing changes. Throws DocumentError if the mode is not one of BlendMode's values, or
    /// for a group with a mode other than normal (a group has no blend mode of its own).
    void set_layer_blend_mode(LayerId id, BlendMode mode);

    /// Clips a layer to the layer below it (clipped true) or releases it (see "Clipping" at the
    /// top of this file). Only a property of the layer changes: no image is allocated, and the
    /// render cache recomputes the unit and what lies above it only. A step of kind clip_layer,
    /// described as "Clip the layer 'Curves' to 'Stars'" with the base it clips to, or of kind
    /// release_layer, "Release the layer 'Curves' from 'Stars'"; none if nothing changes.
    /// Releasing a clipped layer from the middle of a unit makes it the base of the clipped
    /// layers above it, by the rule at the top of this file.
    ///
    /// Throws DocumentError, when clipping, as clip_problem says.
    void set_layer_clipped(LayerId id, bool clipped);

    /// Why set_layer_clipped(id, true) would refuse, in the words of its DocumentError, or
    /// nothing if the layer can be clipped (or is): it is a group (a group is never clipped), it
    /// is the bottom layer of the stack or of its group, or the entry directly below it is a
    /// group (a group is never a base). Throws DocumentError for an unknown layer.
    [[nodiscard]] std::optional<std::string> clip_problem(LayerId id) const;

    /// The base of a clipped layer: the nearest layer below it in its group that is not
    /// clipped, a pixel or adjustment layer. Nothing for a layer that is not clipped.
    [[nodiscard]] std::optional<LayerId> clip_base(LayerId id) const;

    /// The layers clipped to a layer, its unit without itself, from the bottom (hidden ones
    /// included); empty for a layer that is no base: a group, a clipped layer, or a layer with
    /// no clipped layer directly above it.
    [[nodiscard]] std::vector<LayerId> clipped_layers(LayerId base) const;

    /// Gives a layer a mask, or replaces its mask. The image is moved into the document, not
    /// copied; its metadata is dropped. The new mask is switched on, also where the mask it
    /// replaces was off. A step of kind set_mask.
    ///
    /// Throws DocumentError if the image is not single-channel with the document's width and
    /// height, or a sample is NaN or outside 0 to 1 (values are never clamped). The message names
    /// the first such sample.
    void set_layer_mask(LayerId id, Image mask);

    /// The same, with where the mask came from, such as the name of another image whose grey
    /// became the mask (grey_weights), in the description of the step: "Add a mask from 'Lum' to
    /// the layer 'Stars'", or "Replace the mask of the layer 'Stars' with one from 'Lum'" when
    /// the layer had a mask. An empty source describes the step as set_layer_mask(id, mask) does.
    void set_layer_mask(LayerId id, Image mask, const std::string& source);

    /// Uses the selection's weights as the layer's new mask and clears the selection in
    /// the same set_mask step. Takes account of inversion even for a disabled selection.
    /// Throws DocumentError if there is no selection or the layer does not exist.
    void set_layer_mask_from_selection(LayerId id);

    /// Removes a layer's mask. If the mask was selected, the layer's pixels are selected instead.
    /// The switch stays as it is (see the top of this file), so a mask that was off comes back
    /// off when the removal is undone. A step of kind remove_mask. Throws DocumentError if the
    /// layer has no mask.
    void remove_layer_mask(LayerId id);

    /// Changes the parameters of an adjustment layer. A step of kind set_adjustment_parameters,
    /// described as "Change the parameters of the layer 'Curves'"; none if they are equal.
    ///
    /// With ParameterEdit::continue_step, the change continues the last step instead of adding
    /// one when that step is a set_adjustment_parameters step of the same layer and is applied
    /// (history_position() == history().size(): nothing was undone after it). Any other step in
    /// between, or new_step, ends such a run, and so does an undo of the step as long as it is
    /// not redone; the document sees only its history, so a caller for which an undo and redo
    /// end the run as well passes new_step after them. Continuing replaces the state after that
    /// step by the state with these parameters, whose header is the one before the step less a
    /// flux calibration that these parameters do not keep (ProcessDeclaration::
    /// changes_flux_scale_with), whatever the parameters in between did; the step keeps its
    /// description, and undo goes back to the state before it, with the parameters from before
    /// the run. If the parameters
    /// equal those before the run, the step is removed instead (history_position() goes down by
    /// one) and the layer is again exactly the layer before the run. Neither allocates an image:
    /// adjustment layers hold no samples, so the history storage (history.h) has nothing new to
    /// keep, and the render cache recomputes the layer and those above it, as after any change
    /// of the parameters.
    ///
    /// Throws DocumentError if the layer is a pixel layer, and ParameterError if the parameters
    /// belong to another process or fail the process's check for the document's size.
    void set_adjustment_parameters(LayerId id, ParameterSet parameters,
                                   ParameterEdit edit = ParameterEdit::new_step);

    // --- Merging layers -------------------------------------------------------------------------
    //
    // Four operations, and merge_layers, which is merge_down for several layers (see "Several
    // layers at once"), put what layers do into pixels, each as one step that is not replayable.
    // They keep the picture: render() gives the same composite before and after, exactly where
    // said, otherwise within the rounding of 32-bit floating point for finite samples. The
    // selection does not limit them and stays as it is; hidden layers and layers with an opacity
    // of 0 that are not merged stay as they are. The layer that receives the pixels keeps its
    // identifier and name and becomes the active layer (its pixels, not its mask). The composites
    // are computed as render computes them (adjustment layers on the context's GPU device if it
    // names one), from a copy of the render cache, so composites cached below are reused and the
    // document's own render cache is not changed; its entries of the merged layers are dropped
    // at the next render. The new pixels (and the new mask of merge_down) are images of their
    // own for the history storage, kept in memory or written to disk; the pixels of a flattened
    // adjustment layer in the normal mode with opacity 1, on a single layer, computed on the
    // CPU, are recomputed like the result of a process step instead (see history.h). They are
    // computed on the CPU also when the context names a device if the process gives the same
    // samples there: it has no GPU implementation, or one with tolerance 0, and render computes
    // it with the reference. A process whose device result differs (tolerance above 0), or that
    // render computes with its fast variant (GpuAccuracy::fast, see render), is flattened from
    // the device's composite where the context names a device, or where the render cache holds
    // the composite of the layer from a device (a render before the device was changed), so
    // that the picture does not change; those pixels are kept, not recomputed. Each
    // allocates one image-sized buffer for the new pixels, plus what render allocates for the
    // layers it computes. On any exception the document, its history and its render cache are
    // left as they were.
    //
    // The composite below a layer is made of the layers that contribute to it: the topmost
    // visible pixel layer below it that covers everything below itself (normal mode, opacity 1,
    // no mask; the composite starts from it, or from black without one) and the visible layers
    // with an opacity above 0 between that one and the layer.
    //
    // With groups, flatten_adjustment_layer and merge_down work among the layers of one group:
    // the layers they merge are in the group of the layer they start from, and they refuse
    // where a group (visible, with an opacity above 0) lies among them, or where the layers of
    // a group below the layer do not cover what lies below the group, since the result would
    // then hold what lies outside the group. merge_group makes a group one pixel layer.
    //
    // With clipped layers (see "Clipping") a unit counts as one layer in the composite below a
    // layer: a visible base with an opacity above 0 brings its clipped layers along, a hidden one
    // none of them. merge_down and flatten_adjustment_layer of a clipped layer work inside its
    // unit, on the layer directly below it there: where that is the base (a pixel layer) or a
    // clipped pixel layer that is normal, opaque and without mask, the clipped layer acts on its
    // samples alone, so those pixels become exactly what the unit makes at that point, bit for
    // bit, and the layer keeps its blend mode, opacity, mask and clipping (the base keeps mixing
    // the content as before). Two clipped pixel layers in the normal mode otherwise merge as two
    // such layers do below (within rounding), and the result stays clipped. Refused: a layer, or
    // an adjustment layer, that has layers clipped to it (they would lose their base), a layer
    // that is not clipped onto a clipped one (it would then show only through the base), and a
    // clipped adjustment layer over a layer that lets the rest of the unit show through.
    // flatten_image always works and gives one layer that is not clipped.
    //
    // A mask that is switched off (see the top of this file) counts as no mask in all of them,
    // as it does in render, so that what a step keeps is what the user sees: "without mask"
    // below includes a mask that is off, and no step refuses because of one. The effect of a
    // layer goes into the pixels without its mask that is off, which goes with the layer. The
    // layer that receives the pixels keeps its mask and switch wherever the step keeps its other
    // properties (flatten_adjustment_layer into a layer alone or within its unit, merge_down
    // within a unit, merge_group's group); where the step makes it normal, opaque and without
    // mask, or gives it a mask from the weights (merge_down of two layers, flattening that
    // merges several layers, flatten_image), a mask that was off is dropped and a mask it makes
    // is on.

    /// Flattens an adjustment layer into the pixels: the layer is removed, and its effect (its
    /// process with its parameters, blend mode, opacity and mask) goes into the pixels of the
    /// layers that contribute to the composite below it. The pixels are those of the lowest
    /// pixel layer among them, the layer it flattens into (flatten_target):
    /// - if it is the only one and covers everything below itself (the usual case: a pixel layer
    ///   directly below, or with only hidden layers between), only that layer changes: its
    ///   pixels become exactly what the adjustment layer made of them, bit for bit as render
    ///   computes it;
    /// - otherwise its pixels become the composite up to and including the adjustment layer, bit
    ///   for bit, and it becomes visible, normal, opaque and without mask; the other layers that
    ///   contribute are removed, since the composite holds them. Their effect could not be kept
    ///   apart from the adjustment, which acts on all of them at once.
    /// Either way the picture stays exactly the same. A step of kind flatten_adjustment_layer
    /// with the target of the layer flattened into, described as "Flatten the adjustment layer
    /// 'Curves' into 'Image'", with ", merging 'Stars', 'Glow'" for the other layers. Returns the
    /// identifier of the layer flattened into.
    ///
    /// Throws DocumentError as flatten_problem says, and what render throws, including
    /// ProcessCancelled and GpuError.
    LayerId flatten_adjustment_layer(LayerId id, const ExecutionContext& context = {});

    /// Why flatten_adjustment_layer(id) would refuse, in the words of its DocumentError, or
    /// nothing if it can flatten: the layer is not an adjustment layer, it is hidden or has an
    /// opacity of 0 (it has no effect to flatten), no visible pixel layer contributes to the
    /// composite below it, or a group or clipping stands in the way (see "Merging layers").
    /// Throws DocumentError for an unknown layer.
    [[nodiscard]] std::optional<std::string> flatten_problem(LayerId id) const;

    /// The layer flatten_adjustment_layer(id) flattens into. Throws DocumentError as
    /// flatten_problem says.
    [[nodiscard]] LayerId flatten_target(LayerId id) const;

    /// Merges a layer into the layer directly below it in its group, which keeps its identifier
    /// and name and receives the result; the layer is removed. Both must be visible, and the
    /// lower one a pixel layer (neither may be a group; merge_group merges a group):
    /// - if the lower layer covers everything below itself (normal, opacity 1, no mask), its
    ///   pixels become the upper layer blended and mixed over them, with the upper layer's mode,
    ///   opacity and mask (for an adjustment layer: its process on those pixels), bit for bit as
    ///   render computes it, and it stays normal, opaque and without mask. Exact.
    /// - otherwise, if both are pixel layers in the normal mode, with weights a (lower) and b
    ///   (upper), each the opacity times the mask value, the result has the weight
    ///   w = 1 - (1 - a)(1 - b) and the samples (lower a (1 - b) + upper b) / w, computed in
    ///   double precision and rounded once: what the two give over any composite below. Where
    ///   only one layer shows (b is 1, or a is 0 and b above 0: the upper sample; b is 0: the
    ///   lower sample) the sample is taken as it is, also NaN and infinities. Its weight becomes
    ///   a mask (opacity 1) if either layer has a mask, otherwise its opacity. Within rounding of
    ///   the weight, and for finite samples where both layers show.
    /// - anything else is refused, since the result would depend on what lies below the lower
    ///   layer: an adjustment layer over a lower layer that does not cover what lies below it
    ///   (flatten_adjustment_layer handles that), and a blend mode other than normal on either
    ///   layer when the lower one does not cover what lies below it.
    /// A clipped layer merges inside its unit, and layers with clipped layers are refused (see
    /// "Merging layers").
    /// A step of kind merge_down with the target of the lower layer, described as "Merge the
    /// layer 'Stars' down into 'Image'". Returns the lower layer's identifier.
    ///
    /// Throws DocumentError as merge_down_problem says, and what render throws, including
    /// ProcessCancelled and GpuError.
    LayerId merge_down(LayerId id, const ExecutionContext& context = {});

    /// Why merge_down(id) would refuse, in the words of its DocumentError, or nothing if it can
    /// merge. Throws DocumentError for an unknown layer.
    [[nodiscard]] std::optional<std::string> merge_down_problem(LayerId id) const;

    /// Makes a group one pixel layer: its pixels are the composite at the top of the group's
    /// block (what the layers in it give over what lies below the group, computed as if the
    /// group were visible, opaque and without mask), and it keeps the group's identifier, name,
    /// place, visibility, opacity and mask, in the normal mode. So the picture stays the same,
    /// exactly as render computes it: the group mixed c with below by its opacity and mask, and
    /// the layer mixes the same c the same way. Where the layers in the group do not cover what
    /// lies below it (an adjustment layer acts on it, or a layer lets it show through), the
    /// pixels hold that too, as it showed through the group; they do not change when the
    /// layers below change afterwards. The new layer becomes the active layer (its pixels). A
    /// step of kind merge_group, not replayable, with the target of the new layer, described as
    /// "Merge the group 'Glow' into one layer". Allocates what render allocates for the layers
    /// it computes (nothing when c is a layer's own samples); the pixels are an image of their
    /// own for the history storage. Returns the identifier, which is the group's.
    ///
    /// Throws DocumentError if the layer is not a group or the group is empty, and what render
    /// throws, including ProcessCancelled and GpuError.
    LayerId merge_group(LayerId group, const ExecutionContext& context = {});

    /// Replaces all layers by one pixel layer that holds the composite (render): visible,
    /// normal, opaque, without mask. Hidden layers, layers with an opacity of 0, layers
    /// covered by a layer above them and every group are dropped with the others, since the
    /// composite holds what they give. The layer keeps the identifier and name of the lowest
    /// visible pixel layer (of the lowest pixel layer if none is visible; a layer in a hidden
    /// group counts as hidden). Exact. When the composite is a layer's own
    /// samples, the layer shares them and nothing is allocated. A step of kind flatten_image,
    /// described as "Flatten the image"; none if the document is a single pixel layer that
    /// covers everything (visible, normal, opaque, without mask; one with a mask that is
    /// switched off loses it in the step). Returns the layer's identifier. Throws what render
    /// throws.
    /// A caller displaying a render of the current state may supply that exact composite.
    LayerId flatten_image(const ExecutionContext& context = {},
                          std::shared_ptr<const Image> composite = {});

    // --- Active layer and target ----------------------------------------------------------------

    /// The active layer: the layer a process window that follows the layers panel acts on.
    [[nodiscard]] LayerId active_layer() const;

    /// Whether the active layer's mask, rather than the layer itself, is selected.
    [[nodiscard]] bool mask_selected() const;

    /// Makes a layer active, with its mask selected or not. Not a history step (see the top of
    /// this file). Throws DocumentError if the mask is to be selected and the layer has none.
    void set_active_layer(LayerId id, bool select_mask = false);

    /// What a process applied with apply(process, parameters, context) acts on, by the target
    /// rule:
    /// - if the active layer's mask is selected, its mask;
    /// - otherwise, if the active layer is a pixel layer, its pixels;
    /// - otherwise (an adjustment layer or a group, which have no pixels of its own), the pixels
    ///   of the next pixel layer below it in the stack. For a group that is the top pixel layer
    ///   in it (the layers of a group lie directly below its entry), or the next one below the
    ///   group if it holds none; the layers panel lists them in this order.
    /// Throws DocumentError if the active layer is an adjustment layer or a group without a
    /// pixel layer below it.
    [[nodiscard]] Target target() const;

    // --- Selection ------------------------------------------------------------------------------

    /// The selection, or nothing if no selection is set (then a process acts everywhere).
    [[nodiscard]] const std::optional<Selection>& selection() const;

    /// Sets the selection from a single-channel image of the document's width and height whose
    /// samples are the weights, from 0 to 1. The image is moved into the document, not copied;
    /// its metadata is dropped. A step of kind set_selection.
    ///
    /// Throws DocumentError if the image has another size or more than one channel, or a sample
    /// is NaN or outside 0 to 1: values are used as they are and never clamped, so that a weight
    /// the user did not ask for is never used. The message names the first such sample.
    void set_selection(Image weights);

    /// As set_selection(weights), with the description of the step given, such as "Set the
    /// selection from 'M31.fits'" for a selection made from another image (see grey_weights).
    void set_selection(Image weights, std::string description);

    /// Removes the selection. A step of kind clear_selection; none if there is no selection.
    void clear_selection();

    /// Inverts the selection: every weight w becomes 1 - w. Only a flag changes, no image is
    /// allocated, and inverting twice gives back exactly the selection that was set. A step of
    /// kind invert_selection. Throws DocumentError if there is no selection.
    void invert_selection();

    /// Switches the selection off (processes then act everywhere, as without a selection) or on
    /// again, without changing its weights. Only a flag changes, no image is allocated. A step
    /// of kind switch_selection; none if nothing changes. Throws DocumentError if there is no
    /// selection. Every step that makes a new selection image (set_selection, select,
    /// apply_to_selection) leaves the selection switched on; invert_selection and whole-image
    /// steps keep the flag.
    void set_selection_enabled(bool enabled);

    /// Makes the selection from the result of a process that makes a selection
    /// (ProcessDeclaration::makes_selection), such as star_selection, applied to the composite
    /// of the document (render, with the document's metadata), combined with the selection the
    /// document has by the rule of SelectionCombination (a selection that is switched off takes
    /// part as well). The new selection is switched on.
    ///
    /// The result r is computed with Process::result_for from the composite (on the context's
    /// GPU device if the process has a GPU implementation). With replace, or without a selection,
    /// r becomes the selection as it is (1 - r is stored as r inverted). Otherwise the new
    /// weights are computed from the stored samples s of the selection by the mixing rule at the
    /// top of this file, s + (c - s) x, with c 1 or 0 and x either r or 1 - r, which gives every
    /// combination exactly, also for an inverted selection (by De Morgan's laws). So both images
    /// of the step can be recomputed by the history like the result of any process step (see
    /// history.h): r from the composite when the composite is a layer's own samples (a document
    /// whose top visible layer is an opaque normal pixel layer without mask), and the new selection
    /// from the old one and r, which the history then keeps as an image of its own.
    ///
    /// A step of kind select_by_process, replayable, with the process, its parameters and the
    /// combination (ProcessStep::selection_combination). Allocates what render allocates, one
    /// image of the composite's size (the copy, released before the function returns) and one
    /// or two single-channel images.
    ///
    /// Throws ProcessError if the process does not make a selection, ParameterError if the
    /// parameters belong to another process or fail its check, DocumentError if the result is
    /// not single-channel with the document's width and height or holds a value outside 0 to 1
    /// or NaN, and whatever render and Process::apply throw, including ProcessCancelled and
    /// GpuError. In every case the document, its history and its render cache (apart from what
    /// render keeps, see render) are left as they were.
    void select(const Process& process, const ParameterSet& parameters,
                SelectionCombination combination, const ExecutionContext& context = {});

    /// Applies a process to the weights of the selection, such as a blur that feathers its edges
    /// (gaussian_blur) or a local maximum that grows it (morphological_filter). The process runs
    /// through Process::result_for on the stored samples; for an inverted selection it runs
    /// on the weights 1 - s, computed first by pixel_math, so that it always acts on what is
    /// selected. The result becomes the selection, not inverted and switched on; the selection
    /// does not limit a process that acts on itself. Both images can be recomputed by the
    /// history as process results.
    ///
    /// A step of kind process_on_selection, replayable (ProcessStep::on_selection), described
    /// in words of the operation for the processes the program offers for it: "Feather the
    /// selection (radius 3 px)" for gaussian_blur, "Grow the selection by 3 px" and "Shrink the
    /// selection by 3 px" for the local maximum and minimum of morphological_filter, "<label>
    /// on the selection" for other processes. Allocates one or two single-channel images (and
    /// the copy, released before the function returns).
    ///
    /// Throws DocumentError if there is no selection, or the result is not a single-channel
    /// image of the document's size with values from 0 to 1 (not clamped); ProcessError if the
    /// process does not keep the image size; ParameterError as apply; whatever Process::apply
    /// throws. In every case the document is left as it was.
    void apply_to_selection(const Process& process, const ParameterSet& parameters,
                            const ExecutionContext& context = {});

    /// Feathers the edges of the selection: apply_to_selection with gaussian_blur of the given
    /// radius (its standard deviation, 0.3 to 5000 pixels).
    void feather_selection(double radius, const ExecutionContext& context = {});

    /// Grows the selection by the radius (0.5 to 100 pixels): apply_to_selection with the local
    /// maximum of morphological_filter over a disk of that radius. Soft edges move outwards and
    /// keep their softness.
    void grow_selection(double radius, const ExecutionContext& context = {});

    /// Shrinks the selection by the radius: as grow_selection, with the local minimum.
    void shrink_selection(double radius, const ExecutionContext& context = {});

    /// Makes the selection from a shape drawn on the image (starbench/selection_shape.h): the
    /// shape's coverage r of the pixels (shape_coverage), feathered by gaussian_blur with the
    /// radius feather (0 for none, otherwise its standard deviation, 0.3 to 5000 pixels) and
    /// then limited to 0 to 1 against rounding, is combined with the selection the document has
    /// by the rule of SelectionCombination, exactly as select combines a process's result (a
    /// selection that is switched off takes part as well, an inverted one stays inverted). The
    /// new selection is switched on. A shape that covers nothing (outside the image, or without
    /// area) is no error: r is 0 everywhere, so replace selects nothing and add keeps the
    /// weights as they are.
    ///
    /// A step of kind set_selection, not replayable (the shape belongs to this image), described
    /// as "Rectangle selection", "Ellipse selection", "Polygon selection" or "Lasso selection",
    /// as "Add a rectangle to the selection", "Subtract an ellipse from the selection" or
    /// "Intersect the selection with a polygon" when combined, with " (feather 3 px)" at the end
    /// when feathered. Allocates one single-channel image for r, one more when combining, and
    /// what gaussian_blur allocates when feathering.
    ///
    /// Throws DocumentError if shape_problem names a problem or feather is outside its range,
    /// and ProcessCancelled; in every case the document is left as it was.
    void select_shape(const SelectionShape& shape, double feather, SelectionCombination combination,
                      const ExecutionContext& context = {});

    /// Makes the selection from the pixels similar to a seed (starbench/similarity.h), measured
    /// on the composite (render): their weights r (similar_pixel_weights), feathered and combined
    /// with the selection the document has exactly as select_shape does with a shape's coverage.
    /// The selection the document has does not limit what is measured. The new selection is
    /// switched on.
    ///
    /// A step of kind set_selection, not replayable (the seed belongs to this image), described
    /// as "Select similar to (120, 45)", "Add similar to (120, 45) to the selection", "Subtract
    /// similar to (120, 45) from the selection" or "Intersect the selection with similar to
    /// (120, 45)", with the seed pixel's column and row, followed by the settings in brackets:
    /// " (tolerance 0.1)", with ", softness 0.05", ", everywhere" (not contiguous), ", sample
    /// values" (not as shown stretched), ", smoothing 2 px" and ", feather 3 px" where they
    /// apply. Allocates what render allocates, the weights, a byte per pixel for the fill and
    /// what the smoothing needs (both released before the function returns, see
    /// starbench/similarity.h), one more single-channel image when combining, and what
    /// gaussian_blur allocates when feathering.
    ///
    /// Throws DocumentError if similar_pixels_problem names a problem, the seed pixel of the
    /// composite has no value (NaN, or measured as sample values an infinity) or feather is
    /// outside its range (as select_shape), what render throws, and ProcessCancelled; in every
    /// case the document is left as it was (apart from what render keeps, see render).
    void select_similar(const SimilarPixels& similar, double feather,
                        SelectionCombination combination, const ExecutionContext& context = {});

    // --- Painting -------------------------------------------------------------------------------

    /// Paints a brush stroke (starbench/brush.h) into a target: the pixels of a pixel layer, with
    /// one finite paint value per channel, or the mask of any layer, with one value from 0 to 1.
    /// The selection limits the stroke as it limits a process. One step of kind paint, not
    /// replayable, described as "Brush stroke on 'Stars'" or "Brush stroke on the mask of
    /// 'Stars'"; none when the stroke paints no pixel (it lies outside the image, its opacity or
    /// flow is 0, or the selection excludes it), and then this returns false. Allocates one
    /// image of the target's size; only the pixels within reach of the path are computed.
    ///
    /// Throws DocumentError if brush_stroke_problem names a problem, there is no such layer, its
    /// pixels are targeted and it is not a pixel layer (an adjustment layer or a group), its
    /// mask is targeted and it has none, or the paint does not fit the target; ProcessCancelled.
    /// In every case the document is left as it was.
    bool paint_stroke(const BrushStroke& stroke, std::span<const double> paint,
                      const Target& target, const ExecutionContext& context = {});

    /// Erases with a brush stroke. A document has no transparency, so erasing means hiding: on a
    /// mask (target part mask) the stroke paints 0 into it; on a layer (target part pixels, for
    /// pixel layers, adjustment layers and groups alike) it paints 0 into the layer's mask,
    /// which a layer without a mask first gets, showing everything (1), so that the layer stops
    /// covering what lies below it where the stroke goes. One step of kind paint with the layer's
    /// mask as target, described as "Eraser stroke on 'Stars'" (with " (adds a mask)" when it made
    /// the mask) or "Eraser stroke on the mask of 'Stars'"; none, and false, as for paint_stroke.
    ///
    /// Throws DocumentError, besides as paint_stroke does, for the layer at the bottom of the
    /// stack, or a group whose block starts there (target part pixels): below it is only the
    /// black the composite starts from, so erasing it would paint black; its mask can be
    /// painted on. Also for a layer whose mask is switched off (target part pixels): the stroke
    /// would hide nothing that shows, so the mask is to be switched on first, or chosen to be
    /// painted on. In every case the document is left as it was.
    bool erase_stroke(const BrushStroke& stroke, const Target& target,
                      const ExecutionContext& context = {});

    /// Paints a clone stroke (Cloning in starbench/brush.h) into the pixels of a pixel layer:
    /// each pixel p becomes v + (s - v) w, with v its sample, s the source's sample at p + offset
    /// and w the stroke's weight times the selection's weight, as for paint_stroke, channel by
    /// channel; where p + offset lies outside the image, p keeps its sample. The source is taken
    /// as it was before the stroke:
    /// - CloneSource::layer: the layer's own pixels;
    /// - CloneSource::image: the composite of the layers up to and including the target layer,
    ///   as render computes it for a stack that ends there (hidden layers, the target too if it is
    ///   hidden, and layers with an opacity of 0 left out; adjustment layers below applied; the
    ///   groups the target is in kept and closed right above it, so that they mix as they do in
    ///   the stack, while the other layers in them above the target are left out). The
    ///   layers above the target are left out on purpose: they act on what the target gives, so
    ///   taking them into the source would apply an adjustment layer above twice. The target is
    ///   in, so that a retouch layer can clone its own earlier strokes, and on a layer that
    ///   covers what lies below both sources are the same. The composite is taken from the
    ///   render cache where it holds it, otherwise computed as render computes it (on the
    ///   context's GPU device if it names one), without changing the render cache.
    /// In copy mode a hard brush at opacity 1 copies the source samples bit for bit.
    /// In heal mode the source texture follows the local background. Each channel gets a
    /// smoothly varying offset estimated from differences around the destination and source
    /// in the same pre-stroke image. No clipping to the display range is applied. A non-finite
    /// corrected sample leaves the corresponding target sample unchanged.
    /// In spot_heal mode pass a zero offset. The brush chooses nearby texture automatically,
    /// excluding the stroke from its samples. With no usable surroundings it returns false.
    /// Masks are not cloned on: their weights are no picture to copy parts of.
    ///
    /// One step of kind paint, not replayable, with the layer's pixels as target, described as
    /// "Clone stroke on 'Retouch' from the image, offset (12, -40)" or "Clone stroke on 'Image'
    /// from itself, offset (12, -40)"; none, and false, when the stroke paints no pixel: as for
    /// paint_stroke, and also when the sources of all pixels it reaches lie outside the image.
    /// Allocates one image of the layer's size, plus what render allocates for the composite;
    /// only the pixels within reach of the path are computed.
    ///
    /// Throws DocumentError if brush_stroke_problem names a problem, a part of the offset is
    /// beyond largest_clone_offset, the source is not a value of CloneSource, there is no such
    /// layer, a mask is targeted, or the layer is not a pixel layer; what render throws for the
    /// composite; ProcessCancelled. In every case the document is left as it was.
    bool clone_stroke(const BrushStroke& stroke, PixelOffset offset, CloneSource source,
                      const Target& target, const ExecutionContext& context = {},
                      CloneMode mode = CloneMode::copy);

    /// Paints a gradient (starbench/gradient.h) into a target, as paint_stroke paints a stroke:
    /// from start_value to end_value, one finite value per channel each for the pixels of a pixel
    /// layer, or one value from 0 to 1 each for the mask of any layer. Every pixel of the target
    /// is computed; the gradient's opacity and the selection limit it. One step of kind gradient,
    /// not replayable, described as "Linear gradient on 'Stars'" or "Radial gradient on the mask
    /// of 'Curves'"; none when it paints no pixel (its opacity is 0 or the selection excludes
    /// everything), and then this returns false. Allocates one image of the target's size.
    ///
    /// Throws DocumentError if gradient_problem names a problem, and otherwise as paint_stroke
    /// for the target and the values; ProcessCancelled. In every case the document is left as
    /// it was.
    bool paint_gradient(const Gradient& gradient, std::span<const double> start_value,
                        std::span<const double> end_value, const Target& target,
                        const ExecutionContext& context = {});

    /// Fills a target with a value: every pixel with sample v becomes v + (value - v) w by the
    /// mixing rule at the top of this file, with w = opacity (0 to 1) x the selection's weight,
    /// so a fill at opacity 1 without a selection makes every sample the value, bit for bit. The
    /// value is one finite number per channel for the pixels of a pixel layer, or one from 0 to
    /// 1 for the mask of any layer. One step of kind fill, not replayable, described as "Fill
    /// 'Stars'" or "Fill the mask of 'Stars'"; none, and false, when it fills no pixel (opacity
    /// 0, or the selection excludes everything). Allocates one image of the target's size.
    ///
    /// Throws DocumentError for an opacity outside 0 to 1, and as paint_stroke for the target and
    /// the value; ProcessCancelled. In every case the document is left as it was.
    bool fill(std::span<const double> value, double opacity, const Target& target,
              const ExecutionContext& context = {});

    // --- Transforming layers ---------------------------------------------------------------------

    /// Moves, scales, rotates or flips a layer (starbench/layer_transform.h): its pixels and its
    /// mask together, resampled with the interpolation, within the document's size, whatever
    /// the selection. Where the transformed layer no longer covers the image, a layer above the
    /// bottom one stops covering through its mask (added if it has none; a mask that is switched
    /// off takes that part on as well, which shows once it is switched on), the bottom one turns
    /// black; the header gives the exact rule. Translations by whole pixels, flips and rotations
    /// by multiples of 90 degrees that take pixel centres to pixel centres copy the samples bit
    /// for bit. One step of kind transform_layer, not replayable, with the layer's pixels as
    /// target (its mask for an adjustment layer), described by layer_transform_description,
    /// such as "Move the layer 'Stars' by (12, -40)"; none for a transform that leaves every
    /// point where it is (is_identity), and then this returns false. Allocates one image of the
    /// layer's size for the pixels, one single-channel image for the coverage, which becomes
    /// the mask if one is added, and one more for a mask the layer has; only the pixels the
    /// transformed layer covers are interpolated. Transforming the document's only pixel layer
    /// moves the whole image, and the document's astrometric solution moves with it exactly in
    /// the same step (with_pixels_moved of world_coordinates.h). Transforming a pixel layer
    /// while there are others removes the solution (the world coordinate keywords of the
    /// metadata, remove_world_coordinates) in the same step, since that layer's pixels no
    /// longer lie where the solution says; so do world coordinate keywords that
    /// read_world_coordinates cannot read.
    ///
    /// Throws DocumentError if layer_transform_problem names a problem, the interpolation is not
    /// one of Interpolation's values, the transformed frame reaches beyond
    /// largest_shape_coordinate, the layer is an adjustment layer without a mask, or it is a
    /// group (moving the layers of a group together is not offered); ProcessCancelled. In every
    /// case the document is left as it was.
    bool transform_layer(LayerId id, const LayerTransform& transform,
                         Interpolation interpolation = default_interpolation,
                         const ExecutionContext& context = {});

    // --- Processes ------------------------------------------------------------------------------

    /// Applies a process by the rule of the document: a process that keeps the image size acts
    /// on the target that target() names, as the overload with a target describes; a process
    /// that changes the size (ProcessDeclaration::keeps_size is false, such as crop) acts on the
    /// whole image.
    ///
    /// Header. A process that changes only the header (ProcessDeclaration::header_only) acts on
    /// the document's metadata through Process::apply_to_metadata, whatever the target (both
    /// overloads), and copies no pixels: one step of kind set_metadata, with the process,
    /// replayable, without a target, described as "<label> (<what changed>)", such as "Image
    /// Header (set FILTER)". Replay applies it the same way.
    ///
    /// Every layer. A process that always acts on the whole image
    /// (ProcessDeclaration::every_layer, such as Convert to sRGB) acts on the pixels of every
    /// pixel layer as apply_to_all_layers does, whichever layer is active or named as the target
    /// (both overloads, and a replay), with four differences: the selection does not limit it;
    /// every layer is computed with the metadata the document had before the step, also after
    /// the step on a layer below changed them; what the process says is given with the name of
    /// the layer where there are several, a repeated caution once; and Edit Mask (mask_selected)
    /// does not matter to a call that names a layer's pixels, to apply_to_all_layers or to a
    /// replay. The step is described as "<label>", with " on all 3 layers" for more than one.
    ///
    /// Only a mask as the target is refused, with DocumentError: named, or by the target rule
    /// while Edit Mask is on in the overload without a target. A step that is replayed ignores
    /// the target if it recorded that it acted on all layers (ProcessStep::all_layers), as every
    /// step of this kind that a document recorded does; see replay. Without that mark, a mask
    /// named as the target of the replay is refused.
    ///
    /// Whole image. The process is applied, through Process::result_for as below, to every
    /// distinct image of the document: the pixels of every pixel layer (with the document's
    /// metadata), then every mask of a layer or group and the selection (single-channel,
    /// without metadata), these with the parameters changed as the declaration's
    /// mask_parameters say (the geometric processes fill new parts of a mask with 0).
    /// Layers that share an image share the result. The selection does not limit where the
    /// process acts; it is processed like a mask and keeps its inversion and whether it is
    /// switched on. Adjustment layers stay
    /// as they are; their processes then act on the composite of the new size. The results of the
    /// pixel layers must all have one size, which becomes the document's width, height and number
    /// of channels; masks and the selection must come out single-channel with the new width and
    /// height and with values from 0 to 1 (not NaN), as always. The document takes the metadata
    /// of the bottom pixel layer's result if it differs. One step of kind whole_image_process,
    /// replayable, without a target, described as "<label> on the whole image". Allocates two
    /// buffers of each image's size per distinct image (the copy, released at once, and the
    /// result).
    ///
    /// Throws ParameterError if the parameters belong to another process or fail its check;
    /// DocumentError if the target rule finds no target (for a process that keeps the size) or
    /// the results break the rules above; whatever Process::apply throws, including
    /// ProcessCancelled and GpuError. In every case the document, its history and its render
    /// cache are left exactly as they were.
    void apply(const Process& process, const ParameterSet& parameters,
               const ExecutionContext& context = {});

    /// Applies a process to a target: the pixels of a pixel layer or the mask of any layer. The
    /// process runs through Process::result_for, which only reads the target's samples (a mask is a
    /// single-channel image), on the context's GPU device if it names one, and its result
    /// replaces the target. The process sees the document's metadata with a layer's pixels (and
    /// none with a mask); if the result's metadata differs, it becomes the document's metadata,
    /// as with a plain image. Poster keeps a changed sky grid on the pixels when other
    /// layers or a partial selection prevent changing the shared grid.
    ///
    /// Gradient Removal can use the enabled selection for measurement alone and correct the
    /// entire target. Otherwise an enabled selection mixes each result sample with the original
    /// by its pixel weight w as original + (processed - original) * w. The rule above keeps
    /// the original at w = 0 and the result at w = 1, bit for bit. This applies to masks too.
    /// See measures_selection in starbench/background_model_check.h for the sampling rule.
    /// A mask's result must lie in 0 to 1 and not be NaN. It is not clamped.
    ///
    /// A step of kind process, replayable, with the process's identifier and parameters.
    ///
    /// Parameters that ask the star catalogue (Process::needs_catalogue), with a context that
    /// gives one, are settled first (Process::settle) on a copy of the pixels with the document's
    /// metadata: the step runs and is kept with the settled parameters (the fitted factors of a
    /// colour calibration), so that the history can compute it again without the catalogue, and
    /// with the metadata the settling gave (a solution it found). Without a catalogue such
    /// parameters are refused as Process::apply refuses them. Parameters that read other images
    /// (Process::needs_images), with a context that gives them, are settled the same way (the
    /// fitted functions of a linear fit), so that the history needs the other images no more.
    /// A process that does not settle them (ProcessDeclaration::settles_images, an LRGB
    /// combination) reads them in the step, which the history keeps rather than computing it
    /// again; the step's parameters keep their names, so that a replay reads them again. So does
    /// a step whose settled parameters still read other images (Continuum Subtraction).
    ///
    /// Allocates two image-sized buffers (the target's size): the copy of the target, which
    /// Process::apply replaces by its result and which is released before this function returns
    /// (the original stays, for undo), and the result, which becomes the target. Mixing with the
    /// selection happens in the result's buffer. The process may allocate more for its own work.
    ///
    /// Throws ProcessError if the process does not keep the image size (processes that change it
    /// act on the whole image, through the overload without a target, and are never applied to
    /// a single layer or mask); ParameterError if the parameters
    /// belong to another process or fail its check (before anything is copied); DocumentError if
    /// there is no such layer, its pixels are targeted and it is not a pixel layer, or its mask
    /// is targeted and it has none, or the result for a mask has a value outside 0 to 1 or NaN;
    /// and whatever Process::apply throws, including ProcessCancelled and GpuError. In every case
    /// the document, its history and its render cache are left exactly as they were.
    void apply(const Process& process, const ParameterSet& parameters, const Target& target,
               const ExecutionContext& context = {});

    /// Applies a process that fits a model to the image (Process::fitted_model, the background
    /// of Gradient Removal) to the target of the target rule, keeping the model as kept says;
    /// one step of kind process, replayable, whose ProcessStep::kept_model is kept:
    /// - ModelKept::none: as apply; returns nothing.
    /// - ModelKept::separate_image: as apply, and returns the model of the target's pixels as
    ///   they were (what the process gives with fitted_model(parameters)->model, not mixed with
    ///   the selection), with the document's metadata, for the caller to keep as an image of its
    ///   own. Process::apply_keeping_model computes both in one run.
    /// - ModelKept::layer: the target's pixels stay as they are. A new pixel layer directly
    ///   above the target, named after the model ("Background", or "Background 2" and so on
    ///   where a layer has that name), holds the correction layer (what the process gives with
    ///   fitted_model(parameters)->correction on the target's pixels) with the blend mode
    ///   Subtract, or Divide for a model that divides. It is clipped to the target unless the
    ///   target lies at the bottom of the stack, visible, normal, opaque and without mask or
    ///   clipped layers (it then covers the black below it): so it acts on the target's own
    ///   samples, and the target with it mixes into what lies below as the corrected target
    ///   would. Unless used for measurement, the enabled selection masks the layer (for an
    ///   inverted selection 1 minus its samples, rounded to 32-bit floating point). The target
    ///   stays the active layer. The composite is then what apply would show, bit for bit, for
    ///   a process whose corrected image is its input blended with its correction layer (as
    ///   Gradient Removal's is) and a selection that is not inverted; with an inverted one
    ///   within the rounding of the weight. Not so where the target is itself clipped and not
    ///   normal, opaque and without mask: the layer then acts on what the target made of its
    ///   base. Merging the layer down (merge_down) gives the target the corrected pixels, bit
    ///   for bit as the composite. Returns nothing. Undo removes the layer.
    /// The step's description is apply's, followed for a layer by " as the layer 'Background'
    /// (Subtract)" or "(Divide)", with ", clipped" and ", masked by the selection" where so.
    ///
    /// Throws DocumentError for a kept model other than none where the process fits no model
    /// with these parameters or the target is a mask; otherwise as apply. In every case the
    /// document, its history and its render cache are left exactly as they were.
    std::optional<Image> apply_keeping_model(const Process& process, const ParameterSet& parameters,
                                             ModelKept kept, const ExecutionContext& context = {});

    /// The pixel layers of the current state, from the bottom to the top, hidden ones and those
    /// in groups included: what apply_to_all_layers acts on.
    [[nodiscard]] std::vector<LayerId> pixel_layers() const;

    /// Applies a process that keeps the size to the pixels of every pixel layer (pixel_layers),
    /// as ONE step of the history that one undo takes back and one redo gives again, for an image
    /// taken apart into layers (stars and starless, luminance and colour).
    ///
    /// The rules, chosen so that the result is that of applying the process to each layer by
    /// itself (apply with a target), from the bottom up, and depends on nothing but the layers'
    /// pixels:
    /// - Adjustment layers are skipped (they hold no pixels); groups are walked through, the
    ///   layers in them count as all others.
    /// - Hidden layers, and layers in hidden groups, are included: the result must not depend
    ///   on an eye symbol, which is looking (see the top of this file). Opacity, blend mode and
    ///   clipping do not matter either.
    /// - Layer masks stay untouched, and so do their switches: the process acts on pixels.
    /// - The selection limits every layer alike, by the rule of apply with a target.
    /// - Each layer is computed as apply with a target computes it: the process reads
    ///   the layer's pixels with the document's metadata, as the layer before it left it. A
    ///   process that measures on its input (an automatic stretch, a colour calibration that
    ///   settles its factors with the star catalogue) measures on each layer for itself. Layers
    ///   that share their pixels (a copy not changed since, duplicate_layer) share the result,
    ///   computed once, where the metadata before them are the same; where a layer between them
    ///   changed the metadata (a process that reads a keyword and changes it), the one above is
    ///   computed by itself, as its own step would be. A layer that shares a result leaves the
    ///   metadata as the layer it shares with left them.
    /// - The history recomputes a layer's result where a step on that layer alone would be
    ///   recomputed (see history.h); a process that is not repeatable (a bridge to an external
    ///   program, a script) keeps each layer's result, as its step on one layer does. The step
    ///   costs in the history what the changed layers' new pixels cost.
    /// - One layer at a time: allocates two buffers of a layer's size for the layer computing
    ///   (the copy, released before the next layer, and its result), so at most the results of
    ///   the layers plus one copy at once, besides what the process allocates for its own work.
    ///   Progress runs from 0 to 1 once, in equal shares per layer, a layer that shares a
    ///   result included.
    /// - The process acts on pixels only: while the active layer's mask is chosen
    ///   (mask_selected, Edit Mask) it is refused, since the two exclude each other.
    /// - For a process that always acts on every layer (ProcessDeclaration::every_layer) the
    ///   selection, the metadata of each layer and Edit Mask are treated as apply says.
    ///
    /// A step of kind process, replayable, without a target, whose ProcessStep::all_layers is
    /// set; replay applies it to every pixel layer of the document it replays on. Its
    /// parameters are those every layer's step kept (settled with the catalogue or the other
    /// images, see apply with a target) where all layers kept the same, otherwise those given,
    /// so that a replay settles them again on each layer. Described as "<label> on all 3
    /// layers" ("<label> on all layers (1)" for one), followed by the process's summary of the
    /// change in brackets, as apply's description.
    ///
    /// Throws ProcessError for a process that all_layers_exclusion excludes; ParameterError if
    /// the parameters belong to another process or fail its check; DocumentError while the mask
    /// is chosen (see above), and as apply with a target for a layer (a result with other
    /// channels); whatever Process::apply throws, including ProcessCancelled and GpuError. A
    /// failure or a cancel in any layer, or a cancel requested before the step is recorded (also
    /// while layers take a shared result), leaves the document, its history and its render cache
    /// exactly as they were: no layer is changed, nothing is half done.
    void apply_to_all_layers(const Process& process, const ParameterSet& parameters,
                             const ExecutionContext& context = {});

    /// Applies the steps of a sequence, one after the other, by the rule of apply without a
    /// target: steps whose process keeps the size act on the target that target() names when
    /// the call starts (layers keep their identifiers through whole-image steps), steps whose
    /// process changes the size act on the whole image. Otherwise as the overload with a target;
    /// target() is needed, and may throw DocumentError, only if a step acts on a layer. Steps
    /// that made or changed the selection (ProcessStep::selection_combination, on_selection) do
    /// so here too, as select and apply_to_selection do, and steps that acted on all layers
    /// (ProcessStep::all_layers) act on every pixel layer, as apply_to_all_layers does.
    void replay(const ProcessSequence& sequence, const ExecutionContext& context = {},
                const ProcessResolver& resolver = {});

    /// Applies the steps of a sequence, one after the other, to a target, each as apply does,
    /// and records each as its own step; steps that made or changed the selection act on the
    /// selection, as select and apply_to_selection do, and steps that acted on all layers on
    /// every pixel layer, whatever the target. Each step's process is found by its
    /// identifier through the resolver (find_process if it is empty).
    ///
    /// All or nothing: every step is resolved, its parameters checked and its process checked
    /// for whether it can run now (Process::unavailable_reason) before any is applied, and if a
    /// step fails or is cancelled, the steps before it are not kept: the document, its
    /// history and its render cache are left exactly as they were. Partial results would leave a
    /// state that no single step of the history describes as the outcome of the replay.
    ///
    /// Allocates per step what apply allocates; the result of every step stays in the history.
    /// Progress runs from 0 to 1 once over all steps. An empty sequence does nothing.
    ///
    /// Throws ProcessError if a process is unknown, cannot run now, or does not keep the image
    /// size (such a step cannot act on a single target; replay without a target applies it to
    /// the whole image), and otherwise as apply.
    void replay(const ProcessSequence& sequence, const Target& target,
                const ExecutionContext& context = {}, const ProcessResolver& resolver = {});

    // --- Flattening -----------------------------------------------------------------------------

    /// The composite of all layers (see the top of this file). Only an override of the sky
    /// grid can travel with the samples. Use metadata_for_pixels to get the full header.
    ///
    /// The result is shared and immutable. When the topmost visible layer is a pixel layer in the
    /// normal mode with opacity 1 and without mask, the result is that layer's samples
    /// themselves: no copy at all. In general the composite starts from the topmost such layer,
    /// and the layers below it are not computed, since they cannot show. The processes of
    /// adjustment layers see the document's metadata with the sky grid of their input.
    /// A reframed poster moves that grid for subsequent layers. A mix of different grids
    /// has no single astrometric solution. Other changes to metadata are ignored.
    ///
    /// Render cache: the composite up to each visible layer is kept, keyed by the identity of
    /// every layer that contributes to it (each change except a rename, showing or hiding a
    /// layer or switching its mask gives it a new content revision) and by its role in a unit. A
    /// render first looks for the highest cached composite that is still valid and computes
    /// only the layers above it.
    /// So when only the parameters, opacity, blend mode, visibility or mask of one layer change,
    /// nothing below that layer is computed again, and rendering an unchanged document computes
    /// nothing and allocates no image. The composite of a layer that does not take part (hidden,
    /// or in a hidden group, or clipped to a hidden base) is kept as long as it is what the
    /// layer would have if it were shown now: showing it again computes nothing of it, and
    /// hiding and showing the top layer computes nothing at all; the layers above a layer that
    /// is shown or hidden are computed again, since what lies below them changed. A change of
    /// the hidden layer itself or of anything below it drops its composite before anything is
    /// computed. A mask that is switched off or on (set_layer_mask_enabled) is part of the key
    /// as well, and the composite of a layer with its mask switched the other way is kept in the
    /// same way as long as it is what the layer would have with its mask switched back: switching
    /// a mask back and forth computes, after the first time each way, only the layers above it,
    /// as showing and hiding does. A change of the metadata (set_metadata, a step that changes
    /// only the header, a process whose result changes it, undo and redo of such a step)
    /// computes again the
    /// adjustment layers whose process reads the metadata (ProcessDeclaration::reads_metadata)
    /// and everything above them, and drops their kept composites; every other composite stays.
    /// Rendering with another GPU device, or
    /// none, reuses the cache too: results agree within the processes' tolerances, and a
    /// composite that is still valid is never computed again on another device, so the picture
    /// does not change when only the device does. The cache notes for each composite whether a
    /// process in it ran on a device (see flatten_adjustment_layer).
    ///
    /// GPU: an adjustment layer's process runs on the context's device if it names one (see
    /// Process::apply), with the reference. With GpuAccuracy::fast, a process whose fast variant
    /// may be kept (FastGpuImplementation::may_be_kept) runs that variant instead; every other
    /// process keeps the reference, also one with a fast variant that may not be kept. The
    /// variant is part of the key of a composite: one computed with it is taken only by a
    /// render that computes the layer with it again, and one computed with the reference only by
    /// a render that does not, so switching between the two computes the layers again from the
    /// first such layer up, and every composite below it stays. For a single adjustment layer in
    /// the normal mode, each sample of the composite then differs from the CPU composite by at
    /// most the tolerance of the process (or of its fast variant), plus one unit in the last
    /// place of the sample where the layer is mixed (weight below 1); in other modes the
    /// difference passes through the mode's formula, and across several adjustment layers
    /// through the processes and modes above.
    ///
    /// Allocates one image-sized buffer for each layer it computes: for a pixel layer the mixed
    /// composite; for an adjustment layer the process's result, blended and mixed in place (in
    /// one pass, which is skipped for a normal layer with opacity 1 and no mask), plus a copy of
    /// the composite below as the process's input, released before the next layer; for a group
    /// with an opacity below 1 or a mask the mix of its result with the composite below it
    /// (other groups are not computed, and a hidden group's layers neither). The composite
    /// starts from the topmost covering pixel layer whose groups change nothing (visible,
    /// opaque, without mask). The cache keys every composite by the layers and groups it
    /// depends on, the group each is in included. A document without any visible layer gives a
    /// black image, allocated once and cached.
    ///
    /// Progress runs from 0 to 1 once over the layers to compute, in equal shares; the mixing
    /// uses all threads of the context. Throws what an adjustment layer's process throws,
    /// including ProcessCancelled and GpuError; the document is unchanged then, and the
    /// composites completed before the failure stay in the cache, since they are valid.
    [[nodiscard]] std::shared_ptr<const Image> render(const ExecutionContext& context = {});

    /// The composite with the full header for the visible pixels: render, then one copy of the
    /// composite. Throws as render.
    [[nodiscard]] Image flattened_image(const ExecutionContext& context = {});

    /// What the process of an adjustment layer receives in the render (see "Flattening",
    /// "Groups" and "Clipping" at the top of this file), with any grid override: the composite of
    /// the layers below it, as the render hands it to the process, with the groups it is in
    /// passed through as the render passes through them; for a clipped layer, the content of
    /// its unit there: the samples of a pixel base for the lowest clipped layer, otherwise what
    /// the base and the clipped layers below it made of it. The layer is taken as if it took
    /// part, whatever its visibility, opacity, mask, blend mode and parameters, and so are the
    /// groups it is in and its base: a hidden layer, or one in a hidden group, gets what it
    /// would get if it were shown. The layers above it do not matter, also one that covers it.
    /// Where the layer takes part, this is the very image the render hands its process (computed
    /// with the same context: device and accuracy), bit for bit.
    ///
    /// Null where the render would hand the process the black the composite starts from: no
    /// layer below it takes part.
    ///
    /// Taken from the render cache where it holds it (or the layer's own samples), otherwise
    /// computed as render computes it, from a copy of the render cache, so that composites
    /// cached below are reused. The document, its history and its render cache are not
    /// changed. Allocates nothing where the cache holds the image, otherwise what render
    /// allocates for the layers it computes. Throws DocumentError for an unknown layer or one
    /// that is not an adjustment layer, and what render throws, ProcessCancelled included.
    [[nodiscard]] std::shared_ptr<const Image>
    adjustment_input(LayerId id, const ExecutionContext& context = {});

    /// What adjustment_input(id) depends on, without computing anything: the layers (by their
    /// content) that make it, in the same form as the keys of the render cache. Two states of
    /// the document (as it changes through steps, undo and redo) whose keys are equal give the
    /// same input, bit for bit, and a change that leaves the input as it is, such as one of the
    /// layer's own parameters, its visibility or a layer above it, leaves the key as it is.
    /// fast_variants says whether the render computes the adjustment layers with their fast
    /// variants where the process allows it (a context with a device and GpuAccuracy::fast, see
    /// render). Empty exactly where adjustment_input gives null. Throws DocumentError as
    /// adjustment_input.
    [[nodiscard]] std::vector<std::uint64_t> adjustment_input_key(LayerId id,
                                                                  bool fast_variants = false) const;

    /// Whether what adjustment_input(id) gives depends on the layer other: other takes part in
    /// making it (its content is part of adjustment_input_key), so that a change of other's
    /// content (its pixels, its mask, its parameters, opacity or mode) can change it. False for
    /// other being id, a layer above it, one outside its unit where it is clipped to a pixel
    /// layer (whose content starts from the base's samples, also for a clipped layer above
    /// other clipped layers), one below a pixel layer that covers everything below it, and a
    /// hidden one. Computes nothing. Throws DocumentError as adjustment_input_key does, and for
    /// an unknown other.
    [[nodiscard]] bool adjustment_input_depends_on(LayerId id, LayerId other) const;

    /// Whether the composite of the current state depends on the accuracy a render asks for: an
    /// adjustment layer whose process has a fast variant that may be kept takes part in it, so
    /// that a render with GpuAccuracy::fast on a device computes it with that variant (see
    /// render). Without such a layer every render gives what the cache holds whatever the
    /// accuracy. Computes nothing.
    [[nodiscard]] bool depends_on_accuracy() const;

    /// What the last render did.
    [[nodiscard]] RenderStatistics last_render_statistics() const;

    /// Bytes of samples held by the render cache. Composites that are a layer's own samples are
    /// not cached and cost nothing; at most one image is held per layer: per visible layer with
    /// an opacity above 0 that needs computing (adjustment layers, and pixel layers with an
    /// opacity below 1, a mask or a mode other than normal) above the layer the composite starts
    /// from, and per hidden layer whose composite is kept (see render), plus the black image
    /// when nothing is visible; a layer whose mask was switched off or on holds a second one,
    /// its composite with the mask switched the other way, as long as that is kept.
    [[nodiscard]] std::size_t render_cache_memory() const;

    [[nodiscard]] std::size_t render_cache_limit() const;

    /// Limits the bytes the render cache holds. Each render first drops the cached composites that
    /// do not match the current layers, apart from those kept for hidden layers (see render).
    /// After each render, and at once when the limit is set, composites are dropped until the
    /// cache is within the limit: first those of layers no longer in the document, then those
    /// kept for hidden layers, then those of the other layers from the bottom of the stack
    /// upwards, except the composite below the active layer (which a live preview of the active
    /// layer needs) and the final composite, which go last, in this order. Where the final
    /// composite is the active layer's own, which a change of that layer replaces anyway, it
    /// goes before the composite below the active layer, which is then the last to go: a limit
    /// of one composite keeps what a change of the top layer needs, so that it computes that
    /// layer alone. 0 keeps nothing. The program sets the limit of each open image from one
    /// budget for all of them. RenderStatistics::dropped_composites tells what a render gave up.
    void set_render_cache_limit(std::size_t bytes);

    /// Takes into the render cache the composites that the render cache of other holds and that
    /// a render of this document would take: other is a copy of this document (or of a copy of
    /// it) that has rendered since, such as a preview with other settings of a layer. A
    /// composite is taken where both documents hold the very same layers (the same objects, as
    /// a copy shares them) from the bottom of the stack up to and including its layer, with the
    /// same size and metadata, and its key matches what a render of this document asks for with
    /// either variant (see "GPU" at render); it replaces the entry of the layer that does not
    /// match. Composites kept for hidden layers, and those of layers that changed in other, are
    /// not taken. Then the cache is kept within its limit as after a render. Allocates no
    /// image: the composites are shared. Nothing happens for other being this document.
    void take_composites(const Document& other);

    /// Empties the render cache.
    void drop_render_cache();

    // --- History --------------------------------------------------------------------------------

    /// All steps, oldest first, including steps that were undone and can be redone.
    [[nodiscard]] std::span<const HistoryStep> history() const;
    /// Prior sessions are readable but never positions in the live undo history.
    [[nodiscard]] const ProjectArchive& archive() const;
    void set_archive(ProjectArchive archive);
    /// Retain the identifiers of removed layers across project saves and snapshot restores.
    [[nodiscard]] std::uint64_t next_layer_id() const;
    void reserve_layer_ids_through(LayerId id);
    [[nodiscard]] std::vector<HistoryStep> applied_steps() const;
    void comment_step(std::size_t index, std::string text);
    void link_step(std::size_t index, std::string identifier);
    /// Captures the current render with its stack and applied steps, excluding older snapshots.
    void add_snapshot(std::string name, std::shared_ptr<const Image> composite);

    /// Number of steps that are applied: the steps before this position are done, those from it
    /// on were undone.
    [[nodiscard]] std::size_t history_position() const;

    /// Whether undo and redo can move: the state they would restore can still be restored (its
    /// location is not StateLocation::unavailable, see state_info). Cheap; never touches the
    /// disk.
    [[nodiscard]] bool can_undo() const;
    [[nodiscard]] bool can_redo() const;

    /// Undoes the last applied step: the document becomes exactly as it was before it, with
    /// identical samples, layers, identifiers, names, masks, selection, metadata and active
    /// layer, except that the visibility of layers and the switches of their masks stay as they
    /// are now (see the top of this file). Images in memory are taken as they are, without a
    /// copy; images on disk are read back, and dropped images are recomputed, on the calling
    /// thread with the threads of the context, which also gives progress and cancellation (see
    /// history.h; state_info tells beforehand what it costs).
    ///
    /// Throws DocumentError if there is nothing to undo, if the state before the step can no
    /// longer be restored, or if it cannot be restored exactly now (a file cannot be read back,
    /// or a recomputed image differs from the one it replaces; the state is then unavailable
    /// from now on); ProcessCancelled if the context is cancelled; std::bad_alloc. In every case
    /// the document is left exactly as it was.
    void undo(const ExecutionContext& context = {});

    /// Redoes the first undone step: the document becomes exactly as it was after it, with the
    /// visibility of layers and switches of masks as undo keeps them. Restores images and throws
    /// as undo.
    void redo(const ExecutionContext& context = {});

    /// Whether move_to can go to the state after the first position steps: it is the current
    /// state, or it can still be restored (its location is not StateLocation::unavailable). The
    /// states between it and the current one do not matter, since move_to restores only the
    /// state it goes to; so move_to reaches every state that repeated undo or redo reach, and
    /// also those behind a state that cannot be restored any more. False for a position beyond
    /// history().size(). Cheap; never touches the disk.
    [[nodiscard]] bool can_move_to(std::size_t position) const;

    /// Goes to the state after the first position steps of the history (0 is the state before
    /// the first step, history().size() the state after the last) in one move: the document
    /// becomes exactly what undo or redo, repeated until they reach that position, would make
    /// it, with identical samples, layers, identifiers, names, masks, selection, size, metadata,
    /// active layer, visibility of layers and switches of masks (which undo and redo keep as
    /// they are, see the top of this file), and with history_position() == position; the
    /// history keeps all its steps. Only that state is restored, as undo restores the state
    /// before a step: its images are taken from memory, read back from disk or recomputed from
    /// the nearest image that is kept, whatever the states in between hold, and what that costs
    /// is what
    /// state_info(position) says. The storage counts that state as just used, as undo and redo
    /// do with the state they restore; the states in between are not touched. Nothing happens
    /// for the current position.
    ///
    /// Throws DocumentError for a position beyond history().size(), if the state can no longer
    /// be restored (can_move_to is false), or if it cannot be restored exactly now (as undo);
    /// ProcessCancelled if the context is cancelled, also before anything is restored;
    /// std::bad_alloc. In every case the document is left exactly as it was.
    void move_to(std::size_t position, const ExecutionContext& context = {});

    /// Where the state after the first position steps is kept, and what restoring it would cost
    /// (position 0 is the state before the first step, history().size() the state after the
    /// last): the cost of move_to(position), and for the states next to the current one the
    /// cost of undo and redo. The current state is always in memory. Cheap; never touches the
    /// disk. Throws DocumentError for a position beyond history().size().
    [[nodiscard]] StateInfo state_info(std::size_t position) const;

    /// The replayable steps among the applied steps (process_sequence over the first
    /// history_position() steps).
    [[nodiscard]] ProcessSequence process_sequence() const;

    /// Bytes of samples that the history keeps in memory: of the images in the states of the
    /// history, those the current state does not use and the storage holds in memory, each
    /// counted once. Images that copies of the document, the caller or the render cache also
    /// hold are counted too, since the history keeps them alive. Metadata and the small
    /// bookkeeping of each step are not counted. Cheap; never touches the disk.
    [[nodiscard]] std::size_t history_memory() const;

    /// Bytes of the files that hold images of the states of the history. Cheap; never touches
    /// the disk.
    [[nodiscard]] std::size_t history_disk() const;

    /// Sets what tells the time of the steps recorded from now on (HistoryStep::recorded), for
    /// this document and the copies made of it afterwards; an empty function stands for the
    /// system clock, which a new document starts with. Steps recorded before keep their time.
    void set_step_clock(StepClock clock);

    /// The storage that keeps the images of the history: its settings (memory budget, directory,
    /// disk budget) apply to every document that shares it, and its usage counts all of them.
    /// The steps themselves always stay in history() and remain readable and replayable; only
    /// how far undo and redo reach depends on the storage.
    [[nodiscard]] HistoryStorage history_storage() const;

  private:
    struct Implementation;
    explicit Document(std::unique_ptr<Implementation> implementation) noexcept;
    [[nodiscard]] Implementation& implementation();
    [[nodiscard]] const Implementation& implementation() const;

    std::unique_ptr<Implementation> implementation_;
};

} // namespace starbench
