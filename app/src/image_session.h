// SPDX-License-Identifier: GPL-3.0-or-later

// One open image: its document with the history of steps, what the windows show of it, the step
// running on it, its live preview, and saving it.
//
// This class is the only place of the program that owns image data and starts computations on
// it; windows show what it holds and ask it to do things. Its interface (what is shown, previews,
// steps, undo and redo, saving) is the boundary between the windows and the document model
// (starbench/document.h). Every applied process is a step of the document's history.
//
// Threads. The session lives on the GUI thread and all its functions are called there. It owns
// one Document, which only the GUI thread uses, and never hands it to another thread. Work on
// the document runs on threads of a thread pool, each on its own copy of the document, made on
// the GUI thread when the work starts (a copy shares every image and costs only the bookkeeping
// of the layers and the history):
// - a step (applying a process, undo, redo, a move to another state of the history) changes its
//   copy and renders it; when it has succeeded, the copy and its render come back through
//   background.h and replace the session's document and what is shown. A step that fails or is
//   cancelled is simply dropped, so the document, its history and what is shown stay exactly as
//   they were. One step runs at a time; while it runs, the session's document is the state
//   before the step, and undo, redo and other steps are refused.
// - a preview applies the process to its copy, renders it and drops the copy; only the render is
//   kept.
// - saving flattens its copy and writes the result.
// The GUI thread therefore never waits for a computation, and it reads the session's document
// (the history, for undo labels) at any time. What the windows show are shared pointers to
// immutable images, the document's render: they stay valid while work runs, and are replaced, not
// changed, when a step has succeeded.

#pragma once

#include "background.h"
#include "compute_devices.h"
#include "layer_id_stream.h"
#include "quick_preview.h"
#include "source_texts.h"

#include <starbench/document.h>
#include <starbench/external_tools.h>
#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/project_file.h>
#include <starbench/removed_part.h>
#include <starbench/statistics.h>

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <any>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench::app {

class Log;

using Statistics = std::vector<ChannelStatistics>;

/// The selection of a state of a document, as the windows show it (starbench/layer.h): its
/// stored samples, whether they are inverted, and whether it is switched on. weights is null if
/// the state has no selection.
struct SelectionView {
    std::shared_ptr<const Image> weights;
    bool inverted = false;
    bool enabled = true;

    friend bool operator==(const SelectionView&, const SelectionView&) = default;
};

/// The selection of the document's current state.
[[nodiscard]] SelectionView selection_view(const Document& document);

/// The mask that processes act on by the document's target rule (Document::target): the mask of
/// the active layer while it is chosen in the layers panel; null while they act on pixels or
/// there is no target.
[[nodiscard]] std::shared_ptr<const Image> chosen_mask(const Document& document);

/// An image together with the statistics of its channels, and the selection of the state it is
/// the render of.
/// Where work given a GPU device computed (GpuUse), as plain values once the work has ended.
struct ComputedOn {
    /// Some of it computed on the device.
    bool device = false;
    /// Some of it that would compute on the device computed on the processor instead.
    bool processor = false;

    [[nodiscard]] static ComputedOn of(const GpuUse& use) noexcept {
        return ComputedOn{use.device.load(), use.processor.load()};
    }
};

/// Where work given the GPU device of that name ran, as a step's line names it: the device; the
/// CPU where all of it that could run on the device ran on the processor; both where some did.
[[nodiscard]] QString computed_where(const QString& device, ComputedOn computed);

/// What the process of an adjustment layer measured while a render of a document computed the
/// layer (ExecutionContext::measurements, reported only by processes that can run with it again:
/// Process::runs_measured), with what the layer's input depended on then
/// (Document::adjustment_input_key with the variants the render asked for), so that the quick
/// pass of a preview can run the layer with it on a reduced copy (ImageSession, "Quick pass").
struct LayerMeasurement {
    LayerId layer{};
    std::vector<std::uint64_t> input_key;
    std::any measurement;
};

struct Rendition {
    std::shared_ptr<const Image> image;
    std::shared_ptr<const Statistics> statistics;
    /// Time it took to compute, in seconds.
    double seconds = 0.0;
    SelectionView selection;
    /// The active layer’s mask in the rendered state, including any preview transformation.
    std::shared_ptr<const Image> mask{};
    /// Why the adjustment layers of the render, asked for on a device, were computed on the CPU
    /// instead (apply_to_document); empty if they were not.
    std::optional<std::string> layers_fallback{};
    /// Where the process of the step computed, given a device (apply_to_document).
    ComputedOn process_computed{};
    /// What the processes of the adjustment layers that the render computed measured
    /// (render_document); none for the layers whose composites came from the render cache.
    std::vector<LayerMeasurement> measurements{};
    /// Which variant the samples hold. A fallback holds the reference in place of a fast variant
    /// that failed, in the previewed process or in some of the layers.
    enum class Variant { reference, fast, fallback };
    Variant variant = Variant::reference;
    /// The changed header of a direct preview, whose document copy goes away.
    std::shared_ptr<const ImageMetadata> preview_header{};
};

/// Statistics measured earlier, with the image they belong to. A render that hands out the same
/// image again, as undo and redo do, takes them instead of measuring again.
struct KnownStatistics {
    std::weak_ptr<const Image> image;
    std::shared_ptr<const Statistics> statistics;
};

/// A document and its render, as work on a worker thread hands it to the GUI thread. The worker
/// no longer uses the document once it has handed it over.
struct RenderedDocument {
    std::shared_ptr<Document> document;
    Rendition rendition;
};

/// Whether the render of the document depends only on its pixel layers, groups, masks and
/// opacities (it has no adjustment layer): then every render of one state of its history gives
/// the same samples, bit for bit, since the history restores the images exactly and mixing is
/// exact.
[[nodiscard]] bool render_is_exact(const Document& document);

/// Renders the document (Document::render) and measures the statistics of the render, on the
/// calling thread. Statistics in known that belong to the rendered image are taken as they are,
/// and so are of_state, the statistics of an earlier render of the same state of the history,
/// when render_is_exact holds; otherwise they are measured. What the processes of the adjustment
/// layers it computed measured goes to Rendition::measurements. Throws what Document::render
/// throws.
[[nodiscard]] Rendition render_document(Document& document, const ExecutionContext& context,
                                        std::span<const KnownStatistics> known = {},
                                        std::shared_ptr<const Statistics> of_state = nullptr);

/// What the file of an image holds, as far as the program knows (starbench/project_file.h).
enum class FileContents {
    /// An image file of the composite: FITS, TIFF, or XISF without layers. Saving a document
    /// with layers to it flattens them.
    picture,
    /// A Starbench project: XISF with the layers, which the image was opened from or saved to.
    project,
    /// A Starbench project whose layers this build could not read (written by a newer
    /// Starbench, with a process it does not have, or damaged), opened as its composite: saving
    /// to it replaces its layers.
    unread_project,
};

/// What of a Starbench project was not read when it was opened, so that saving over its file loses
/// it (starbench/project_file.h, ProjectReading).
struct UnreadParts {
    /// For a project opened as its composite: why this build cannot read its layers, with the
    /// process and parameter it does not know, or why they are damaged, as the engine says it.
    ProjectProblem problem = ProjectProblem::none;
    QString process;
    QString parameter;
    QString damage;
    /// For a project read with its layers: the snapshots and variants left out.
    std::vector<LeftOutSnapshot> left_out;
    /// Whether a newer Starbench wrote the file, so that parts of it may have been passed over.
    bool newer_format = false;
};

/// What becomes of the part a process takes out of the image (Process::takes_out, the stars of a
/// star removal): nothing; a pixel layer of its own directly above the layer the process acted
/// on, to be added to it or screened onto it (removed_part.h), so that the two layers together
/// show the image as it was; or an image of its own (image_added, image_screened), the same
/// part in the same two forms, which the program opens in a window beside the image.
enum class RemovedPart { discarded, added, screened, image_added, image_screened };

/// What a new process window, and an icon with the defaults of a process, do with the part of a
/// process that takes one out: the layer for screen blending puts it back on a linear image and
/// on a stretched one alike, as long as nothing lies above white.
inline constexpr RemovedPart standard_removed_part = RemovedPart::screened;

/// The part to keep, for apply_to_document: its form and the name of its layer.
struct KeptPart {
    RemovedPartForm form = RemovedPartForm::added;
    std::string layer_name;
};

/// Applies a process to the document by the rule of Document::apply (on the target of the
/// target rule, or on the whole image for a process that changes the size), renders the
/// document and measures the statistics of the render, on the calling thread: with all cores,
/// or on the GPU device of the pool with the given index, with the given accuracy
/// (GpuExecution::accuracy). A process that makes a selection
/// (ProcessDeclaration::makes_selection) makes the document's selection instead, combined with
/// the one it has by combination (Document::select); its render is then the render before,
/// whose statistics are taken from known if they are there. Used by previews and steps alike,
/// with the accuracy of the step (step_accuracy) a preview is computed exactly as the step.
/// Steps use GpuAccuracy::fast only for a process whose fast variant may be kept; previews use
/// it on a copy of the document that is dropped. With kept,
/// for a process applied to the pixels of a layer, the part the process took out of that layer
/// becomes a pixel layer directly above it with the blend mode of its form (Add or Screen), as
/// two more steps of the history, and the layer the process acted on stays the active one; with
/// separate as well, the part goes there instead and the document gets no layer for it. With
/// model other than ModelKept::none, for a process that fits a model with these parameters
/// (Process::fitted_model, the background of Gradient Removal) and acts on the pixels of a layer,
/// the step is Document::apply_keeping_model: the model as an image of its own in separate
/// (which must then be given), or the correction as a layer above the target, in one step. Throws
/// what Document::apply, Document::select, Document::render and GpuDevicePool::device throw; the
/// document may then hold the applied step without its render, so callers work on a copy and
/// drop it. The catalogue, if given, is the one of ExecutionContext::catalogue, findings
/// receives ExecutionContext::findings, messages ExecutionContext::messages, images is
/// ExecutionContext::images, cautions ExecutionContext::cautions, headers
/// ExecutionContext::headers, own_name ExecutionContext::target_name (the name of the open
/// image, by which images and headers know it) and waiting ExecutionContext::waiting. The
/// adjustment layers render on the device with the accuracy layers, whatever the step's accuracy:
/// the session's choice (ComputeChoice::accuracy), with which every render of the session computes
/// them. If that render throws GpuError, with either accuracy, the layers render again on the CPU
/// with the reference and Rendition::layers_fallback holds the reason: the step itself has
/// succeeded. With all_layers, a process that does not make a selection acts on the pixels of
/// every pixel layer (Document::apply_to_all_layers), and kept and model change nothing.
[[nodiscard]] Rendition apply_to_document(
    Document& document, const Process& process, const ParameterSet& parameters,
    std::optional<std::size_t> gpu_index, GpuDevicePool& devices, const std::atomic<bool>* cancel,
    const std::function<void(double)>& progress,
    SelectionCombination combination = SelectionCombination::replace,
    std::span<const KnownStatistics> known = {}, GpuAccuracy accuracy = GpuAccuracy::reference,
    const std::optional<KeptPart>& kept = std::nullopt, std::optional<Image>* separate = nullptr,
    const StarCatalogue* catalogue = nullptr, std::any* findings = nullptr,
    const std::function<void(std::string_view)>& messages = {},
    const std::function<std::shared_ptr<const Image>(std::string_view)>& images = {},
    ModelKept model = ModelKept::none, const std::function<void(std::string_view)>& cautions = {},
    const std::function<std::shared_ptr<const OtherImageHeader>(std::string_view)>& headers = {},
    GpuAccuracy layers = GpuAccuracy::reference, const std::string& own_name = {},
    const std::function<void(const std::optional<ExecutionWait>&)>& waiting = {},
    bool all_layers = false);

/// Runs work on the calling thread with the threads, cancellation, progress and messages of base:
/// on the GPU device of the pool with the given index and accuracy (ComputeChoice::accuracy), or
/// on the CPU without one. If the device cannot be opened, or work throws GpuError, work runs
/// again on the CPU, with the reference, and the reason is returned; nothing if work ran where it
/// was meant to. This is how a session renders its layers (Document::render runs adjustment
/// layers on the device, with GpuAccuracy::fast the fast variant of a process that may keep it):
/// a render is never left undone because of the device. work must leave what it changes as it
/// was when it throws, or start anew in each run. Throws what work throws on the CPU, and what
/// it throws on the device other than GpuError (ProcessCancelled among others).
[[nodiscard]] std::optional<std::string>
run_on_device(std::optional<std::size_t> gpu_index, GpuAccuracy accuracy, GpuDevicePool& devices,
              const ExecutionContext& base,
              const std::function<void(const ExecutionContext&)>& work);

/// The console's warning that rendering the layers of the image failed on the GPU device named
/// device for the reason given, and ran on the CPU instead (run_on_device).
[[nodiscard]] QString render_fallback_text(const QString& image, const QString& device,
                                           const std::string& reason);

/// A document made from the image, whose samples move into it without a copy, with its render
/// and the render's statistics; on the calling thread.
[[nodiscard]] RenderedDocument make_rendered_document(Image image);

/// Whether the process can be an adjustment layer, by its declaration: it keeps the image size, is
/// repeatable, does not make a selection, does not ask the star catalogue, reads no other image
/// (or only with parameters a layer refuses, ProcessDeclaration::layer_without_images), does not
/// run an external program, changes the pixels, not only the header, and runs with its defaults
/// (ProcessDeclaration::defaults_incomplete).
[[nodiscard]] bool suits_adjustment_layer(const ProcessDeclaration& declaration);

/// What a process that keeps the size acts on by the document's target rule (Document::target),
/// for the user: the layer's name, or "<name> › mask" for its mask; nothing if the rule finds no
/// target (an adjustment layer without a pixel layer below it).
[[nodiscard]] std::optional<QString> target_name(const Document& document);

/// Why the target rule finds no target, for the user; empty if it finds one.
[[nodiscard]] QString no_target_reason(const Document& document);

/// Why the process cannot act on all layers of the document at once
/// (Document::apply_to_all_layers), for the user; empty where it can. The process excludes it
/// (all_layers_exclusion: it makes a selection, changes only the header, or changes the size,
/// which acts on every layer already), or the active layer's mask is chosen (Edit Mask). For a
/// process that always acts on every layer (ProcessDeclaration::every_layer) this is why it
/// cannot act at all, with a single layer too.
[[nodiscard]] QString all_layers_problem(const Document& document, const Process& process);

/// What "all layers" names for the user, with the number of pixel layers of the document:
/// "All layers (3)" for a choice, and with lower_case "all 3 layers" in a sentence.
[[nodiscard]] QString all_layers_text(const Document& document, bool lower_case = false);

/// What the brush and the eraser paint on (paint_tools.h): the active layer's mask if it is
/// selected, otherwise the active layer itself. Unlike the target rule of processes, an
/// adjustment layer stays the target, so that a stroke never lands on another layer than the one
/// the layers panel shows as active.
[[nodiscard]] Target paint_target(const Document& document);

/// Why a stroke of the brush (or, with erase, of the eraser) cannot be painted on paint_target
/// now, for the user; empty if it can. The brush needs pixels or a mask (not an adjustment layer
/// itself), the eraser a layer above the bottom one or a mask (see Document::erase_stroke), and
/// both a visible layer, since a stroke on a hidden layer would not be seen.
[[nodiscard]] QString paint_problem(const Document& document, bool erase);

/// Why the clone stamp cannot paint on paint_target now, for the user; empty if it can: it needs
/// the pixels of a visible pixel layer (Document::clone_stroke paints no masks).
[[nodiscard]] QString clone_problem(const Document& document, CloneMode mode = CloneMode::copy);

/// The group the layer is in that is hidden, the lowest one if several are; nothing if every
/// group it is in shows (or it is in none).
[[nodiscard]] std::optional<LayerId> hidden_group_of(const Document& document, LayerId layer);

/// The number of groups the layer is in: 0 at the top level of the stack.
[[nodiscard]] std::size_t group_depth(const Document& document, LayerId layer);

/// Whether removing the layers, groups with everything in them, would leave the document without
/// a pixel layer, which it needs.
[[nodiscard]] bool removes_every_pixel_layer(const Document& document,
                                             const std::vector<LayerId>& layers);

/// The index of the layer among the layers of its group (Document::children of its parent),
/// counted from the bottom: the position Document::move_layer takes.
[[nodiscard]] std::size_t index_in_group(const Document& document, LayerId layer);

/// Why the layer cannot be moved or transformed now (the move tool, Layer > Transform and the
/// MCP tool transform_layer), for the user; empty if it can: it needs a visible layer that is
/// not a group and not in a hidden group, and an adjustment layer a mask, the only thing of it
/// that Document::transform_layer moves.
[[nodiscard]] QString transform_problem(const Document& document, LayerId layer);

/// The console's note that transforming one of several pixel layers of the image removed its
/// astrometric solution.
[[nodiscard]] QString transform_drops_solution_text(const QString& image);

/// The name for a new layer: base, or base followed by the first number from 2 on that no layer
/// of the document has as its name.
[[nodiscard]] QString new_layer_name(const Document& document, const QString& base);

/// The name of a blend mode for the user, such as "Soft light".
[[nodiscard]] QString blend_mode_text(BlendMode mode);

/// How far two pixel scales may differ, as a share of the smaller one, and still count as the
/// same for a layer from another image: 1 %, well above the rounding of header values and the
/// scatter of plate solutions of one setup, well below what another camera, focal length or
/// binning makes.
inline constexpr double pixel_scale_tolerance = 0.01;

/// The pixel scale of an image in arcseconds per pixel, from its metadata: the astrometric
/// solution's (WorldCoordinates::pixel_scale), which describes the pixels as they are, also
/// after a resampling that carried the solution along; else what the acquisition keywords give
/// (approximate_pointing: FOCALLEN with the pixel size, else PIXSCALE or SCALE). The pixel size
/// XPIXSZ is the size after binning, as the SBIG FITS extension defines it, so a binned image
/// has the scale of its binned pixels without XBINNING being applied again. Nothing when the
/// metadata gives no scale.
[[nodiscard]] std::optional<double> image_pixel_scale(const ImageMetadata& metadata);

/// Whether two pixel scales differ by more than pixel_scale_tolerance of the smaller one.
[[nodiscard]] bool pixel_scales_differ(double a, double b);

/// Why image, the composite of another image named source whose metadata is source_metadata,
/// cannot become a pixel layer of the document of the image named target
/// (ImageSession::add_layer_from_image), for the user; empty if it can. It needs pixels, the
/// document's width and height, and, where both have one (image_pixel_scale), the document's
/// pixel scale within pixel_scale_tolerance: a layer of other pixels would not lie on the same
/// sky, so the two images must be registered to each other first. Where one or both give no
/// scale, the size alone decides. Channels: the document's number, or a single one, which goes
/// into every channel of a colour document, which changes no sample; a colour image of three
/// channels goes into a grey document as its luminance, the grey the blend modes measure.
/// Other numbers of channels have no rule. Every open image holds 32-bit floating-point samples
/// whatever its file held, so the sample format never stands in the way, and an image has no
/// transparency of its own: the masks of its layers are part of its composite.
[[nodiscard]] QString layer_from_image_problem(const Document& document, const QString& target,
                                               const Image& image,
                                               const ImageMetadata& source_metadata,
                                               const QString& source);

/// How image becomes a layer of the document beyond a plain copy, for the user: "as grey by its
/// luminance" for a colour image going into a grey document; empty otherwise.
[[nodiscard]] QString layer_from_image_conversion(const Document& document, const Image& image);

/// Why New Image from Layer cannot make an image of the layer (layer_image), for the user; empty
/// if it can. An adjustment layer has no pixels of its own, and an empty group shows nothing.
[[nodiscard]] QString layer_image_problem(const Document& document, LayerId layer);

/// The metadata an image made from the document takes: the document's own, header keywords,
/// astrometric solution and ICC profile, as File > Duplicate keeps them (ImageSession::make_copy
/// copies the document). New Image from Layer takes them from here.
[[nodiscard]] ImageMetadata copied_metadata(const Document& document);

/// The pixels of a layer as an image of their own (New Image from Layer), from document, a copy
/// of the image's current state (Document::copy_of_current_state, as File > Duplicate makes one),
/// which this changes; with copied_metadata. A pixel layer gives its samples as they are, without
/// its opacity, blend mode and mask: a document has no transparency, so where the layer shows
/// nothing its samples are what they are (0 where a move left it empty). A group
/// gives what its layers make on their own, over the black a composite starts from
/// (Document::merge_group with every layer outside it hidden), again without its opacity and
/// mask; layers hidden in it stay out. Requires a layer without layer_image_problem. Throws what
/// Document::merge_group throws.
[[nodiscard]] Image layer_image(Document& document, LayerId layer, const ExecutionContext& context);

/// Why image, the composite of another image named source, cannot become the mask of a layer of
/// the document of the image named target (ImageSession::set_mask_from_image), for the user;
/// empty if it can. It needs the document's width and height; any number of channels does, since
/// the mask is its grey (grey_weights). The words say what to do: a mask image made before its
/// image was cropped, rotated or resampled is made again from the image as it is now.
[[nodiscard]] QString mask_from_image_problem(const Document& document, const QString& target,
                                              const Image& image, const QString& source);

/// The same for the selection of the document (ImageSession::set_selection_from_image).
[[nodiscard]] QString selection_from_image_problem(const Document& document, const QString& target,
                                                   const Image& image, const QString& source);

/// Whether an image file of the document holds less than the document: it has more than one
/// layer, or its only layer has a mask, an opacity below 1 or is hidden. Image files hold one
/// image, so saving writes the composite (Document::flattened_image) and the layers stay only
/// in the program.
[[nodiscard]] bool saving_flattens(const Document& document);

/// Whether ImageSession::move_to can reach each state of the document's history, by position
/// (0, the state it was opened in, to history().size()): Document::can_move_to, so the current
/// state and every state that can still be restored (Document::state_info does not say
/// StateLocation::unavailable), whatever the states between it and the current one hold, since a
/// move restores only the state it goes to. Cheap; never touches the disk.
[[nodiscard]] std::vector<bool> reachable_states(const Document& document);

/// A run that a step waits or waited for (ExecutionContext::waiting), for the user.
struct StepWait {
    /// Whether the step waited for memory of its GPU device that other runs of the program held,
    /// rather than for one run (process and image are empty then).
    bool device_memory = false;
    /// The process of that run, as the program shows it, and in English.
    QString process;
    QString english_process;
    /// The image it runs on; empty where it has none.
    QString image;
    /// How long the step waited for that run, in seconds; while it waits, how long so far.
    double seconds = 0.0;
    /// How long it waited in all, for that run and the runs before it, in seconds.
    double total_seconds = 0.0;
    /// For how many runs it waited, that one included.
    int runs = 1;
};

/// How a step ended.
struct StepResult {
    /// moved: the image went back or forward several steps of its history at once (one step is
    /// undone or redone).
    /// exported: written to a PNG or JPEG file by export_image, which leaves the session as it
    /// was.
    enum class Kind {
        applied,
        undone,
        redone,
        moved,
        saved,
        exported,
        failed,
        cancelled,
        gpu_failed
    };
    Kind kind = Kind::applied;
    /// For the user: what happened, or what went wrong.
    QString message;
    /// The same in English, where the session knows it: the message itself for a step whose
    /// owner asks for source texts (source_texts.h), the English of a step that applied a
    /// process; empty otherwise.
    QString english_message;
    /// The process and parameters of a step that applied a process, so that it can be run again
    /// (on the CPU after a GPU failure); null for undo, redo and saving.
    const Process* process = nullptr;
    std::shared_ptr<const ParameterSet> parameters;
    /// For a process that makes a selection, how it was combined with the selection.
    SelectionCombination combination = SelectionCombination::replace;
    /// For an applied step on a layer (a layer added, changed or removed, its mask, a process on
    /// a layer): the layer it acted on, as the history step names it; for a new layer its
    /// identifier. Empty otherwise.
    std::optional<LayerId> layer;
    /// What the process found besides its result, as ExecutionContext::findings gives it: the
    /// fit of a colour calibration with the star catalogue; for a change of the layers (an
    /// adjustment layer added or its settings changed) what the process of the layer changed
    /// found (not those of the layers above it), such as a result of Pixel Math outside 0 to 1.
    /// Empty otherwise.
    std::any findings;
    /// The run the step had to wait for before it could start (an external tool that uses the
    /// graphics card waits for another one, ExecutionContext::waiting), or that it waited for
    /// memory of the GPU device that other runs of the program held (also for a change of the
    /// layers); the message says so too. Empty when it did not wait.
    std::optional<StepWait> waited;
    /// For a step that applied a process: where the process computed, as the message names it
    /// ("CPU", the name of the GPU device, or both where the process left part of its work on
    /// the device to the processor); empty otherwise.
    QString computed_on;
    /// For a save: what the file's format does not hold of the image and what the replaced file
    /// held beside its image, a sentence each (save_losses.h), in the owner's language. The
    /// message repeats only what the image was not told before. For an export: that the image has
    /// a colour profile other than sRGB (export_profile_text), as the message says too.
    QStringList notes;
};

/// The step that runs on an image, for those who decide whether to wait for it or stop it.
struct RunningStep {
    /// What runs (busy_text).
    QString text;
    /// The same in English, where the session knows it (as StepResult::english_message).
    std::optional<QString> english_text;
    /// The device it computes on, for a step that applies a process or recomputes the layers
    /// ("CPU" or the name of the GPU device); empty for saving and exporting, and for an external
    /// tool that may run its model on a graphics card (tool_device).
    QString device;
    /// For a step that runs an external tool: where the tool runs its model.
    std::optional<ExternalToolDevice> tool_device;
    /// When it started, in UTC.
    QDateTime started;
    /// How long it has run, in seconds.
    double seconds = 0.0;
    /// Whether it can be stopped (cancel_step); a save or an export cannot once it writes.
    bool can_cancel = false;
    /// How long ago it was asked to stop, in seconds, if it was.
    std::optional<double> cancel_asked;
    /// The run it waits for before it can start, if it waits.
    std::optional<StepWait> waiting;
    /// The share of its work done, from 0 to 1, as it last reported it; nothing for a step that
    /// reports none (exporting) or has reported none yet. The text says what it does at
    /// the moment where the session knows it (waiting for another run, reading from disk).
    std::optional<double> progress;
    /// Who started it; null when it is gone.
    QObject* owner = nullptr;
};

/// What a layer shows as that is no step of the history: whether it is visible and whether its
/// mask is on (Layer::mask_enabled, on for a layer without a mask).
struct LayerLook {
    bool visible = true;
    bool mask_enabled = true;
    friend bool operator==(const LayerLook&, const LayerLook&) = default;
};

class ImageSession : public QObject {
    Q_OBJECT

  public:
    /// What the image windows show: the preview if there is one, otherwise the document's render.
    struct Shown {
        std::shared_ptr<const Image> image;
        std::shared_ptr<const Statistics> statistics;
        /// Whether a preview is active (its result may still be computing).
        bool preview = false;
        /// Whether image is the preview's result; false while the first result is computing.
        bool preview_result = false;
        /// Whether the latest request of the active preview failed or could not run; image is
        /// then the document's render, unchanged.
        bool preview_failed = false;
        /// Why the preview failed, for the user; empty unless preview_failed.
        QString preview_problem;
        /// The selection of the state shown: of the preview's result, or of the document.
        SelectionView selection;
        /// Whether the selection is the preview's result: the preview is of a process that makes
        /// a selection, so the selection is what the preview shows.
        bool selection_preview = false;
        /// Whether the preview shows new settings of an adjustment layer, which its window
        /// stores in the layer once they have settled (show_adjustment_preview).
        bool layer_preview = false;
        /// Whether the windows show the quick pass of the preview (quick_preview): its result
        /// for the pixels the view shows, drawn over image where it covers the view, while the
        /// exact result of the latest request is computing. image is then an earlier state (the
        /// last exact result, or the document's render) that gives the size and shows only where
        /// the quick result does not reach; its samples are not what is shown, so readers of
        /// values take them from shown_samples.
        bool quick = false;
        /// Whether image is the render of the state the image's file holds (see
        /// file_display_function), not a preview's result.
        bool opened_state = false;
        /// The active layer's mask for the overlay, including a preview's result. A selection
        /// takes precedence unless the mask is the editing target. A new selection preview
        /// always takes precedence. The overlay never changes what processes act on.
        std::shared_ptr<const Image> mask{};
        QString mask_layer{};
        /// Whether that mask is switched off (Layer::mask_enabled), so that it weighs nothing in
        /// the picture while the views show it.
        bool mask_off = false;
        /// Whether image is the result of a preview of a stretch (ProcessDeclaration::stretches)
        /// applied to the image, or the quick pass of one is shown: the views show it as it is,
        /// without the display stretch, as the step will leave the image (display_stretch.h,
        /// "Stretches"). False for a preview of an adjustment layer.
        bool stretch_preview = false;
        /// Whether the active preview is of a process that acts on the whole image, whatever is
        /// selected: one that changes its size, or one that always acts on every layer
        /// (ProcessDeclaration::every_layer).
        bool whole_image_preview = false;
        /// Whether the active preview is of a process that changes the size of the image, so that
        /// the picture has other coordinates than the image.
        bool size_preview = false;
    };

    /// A session for an image read from file_path, with the document made from it and its
    /// render (see make_rendered_document). The pool runs the work; devices open the GPU
    /// devices; steps and errors are written to log.
    ImageSession(const QString& file_path, RenderedDocument opened,
                 std::shared_ptr<GpuDevicePool> devices, QThreadPool& pool, Log& log,
                 QObject* parent = nullptr);
    ~ImageSession() override;

    /// Where steps whose parameters ask the star catalogue get it (see apply): called on the GUI
    /// thread, it returns the catalogue or throws with a reason for the user. A copy of the
    /// image (make_copy) has the same source. None by default.
    using CatalogueSource = std::function<std::shared_ptr<const StarCatalogue>()>;
    void set_catalogue_source(CatalogueSource source) { catalogue_source_ = std::move(source); }

    /// Where steps whose parameters read other images (Process::needs_images, the linear fit to
    /// a reference) get them, by the names the parameters give: called on the GUI thread, it
    /// returns the render of the open image of that name, or null if there is none. A copy of
    /// the image (make_copy) has the same source. None by default.
    using ImageSource = std::function<std::shared_ptr<const Image>(const QString& name)>;
    void set_image_source(ImageSource source) { image_source_ = std::move(source); }

    /// Where such steps get the headers and sizes of those images (ExecutionContext::headers),
    /// for a process that reads their astrometric solutions (ProcessDeclaration::needs_solution,
    /// the fields of a mosaic): called on the GUI thread, it returns those of the open image of
    /// that name, or null. A copy of the image has the same source. None by default.
    using HeaderSource =
        std::function<std::shared_ptr<const OtherImageHeader>(const QString& name)>;
    void set_header_source(HeaderSource source) { header_source_ = std::move(source); }

    /// Where the session renders its layers after a change of them, an undo, a redo or a move in
    /// the history, and where it flattens them for saving: called on the GUI thread when such
    /// work starts, it gives the device chosen then (the Device menu, ComputeDevices::current).
    /// Adjustment layers whose process has a GPU implementation run there, with the choice's
    /// accuracy: with GpuAccuracy::fast (a GPU device in the Device menu) a process whose fast
    /// variant may be kept runs that variant, every other one the reference. Every render of
    /// the session does so (the preview of a layer being edited, a change, undo, redo, a move
    /// in the history, flattening, merging, saving, exporting, and the render after a step and
    /// in its preview), so what the image shows is what flattening and saving write. The rest
    /// of a change (selections, painting, transforms) runs on the CPU, as do steps of the
    /// history that are recomputed. If the device fails, the work runs again on the CPU with
    /// the reference, also the render after a step, and the console says so once in each
    /// failure episode (report_render_fallback). The CPU without a source. A copy of the image
    /// (make_copy) has the same source.
    using DeviceSource = std::function<ComputeChoice()>;
    void set_device_source(DeviceSource source) { device_source_ = std::move(source); }
    /// The device that device_source gives now; the CPU without a source.
    [[nodiscard]] ComputeChoice render_device() const;

    /// To be called when the choice that the device source gives has changed (the Device menu).
    /// It ends a failure episode (report_render_fallback). If the picture of the layers depends
    /// on the accuracy (Document::depends_on_accuracy) and the image shows a render that asked
    /// for the fast variants while the new choice asks for the reference, or the other way
    /// round, the layers are rendered again at once with the new choice, as a change that is no
    /// step: the history stays as it is, and none of its steps is computed again. So what the
    /// image shows is what saving and exporting write. Every other image is left as it is: the
    /// render cache gives it the same composite under either choice (a fast variant computed on
    /// one GPU device serves every other). While a step or a render of the image runs, the
    /// render follows when it has ended (busy_changed). A preview follows by itself: the window
    /// that shows it asks for it again with the new choice.
    void device_choice_changed();

    ImageSession(const ImageSession&) = delete;
    ImageSession& operator=(const ImageSession&) = delete;
    ImageSession(ImageSession&&) = delete;
    ImageSession& operator=(ImageSession&&) = delete;

    /// A copy of the session's image as a new session without a file, named name: the
    /// document's current state with all its layers, masks, groups, adjustment layers and
    /// selection, sharing every image (Document::copy_of_current_state), with a history whose
    /// only state is that one, described as a copy of this image (start_text). What is shown is
    /// the same render with its statistics, so nothing is computed. The copy counts as modified,
    /// since it is in no file. While a step runs, the copy is of the state before the step; a
    /// preview is not copied. The caller owns the copy. Once the event loop runs, the copy
    /// follows the device choice by itself (as device_choice_changed does), in case the render
    /// it took was of an earlier choice whose render for the new one had not ended.
    ///
    /// With with_history, the copy takes the whole history along instead (the Document is
    /// copied, which shares every state's images, recipes and files in the history storage),
    /// with the statistics of the states' renders: the same steps at the same position, with
    /// undo and redo, the steps undone included; it is independent of this image from then on.
    /// A shared image stays as long as either holds it, within the storage's budgets, which
    /// drop it for both as they would for one image (starbench/history.h). Its first state
    /// says where that history began and that it came from this image (start_text).
    [[nodiscard]] ImageSession* make_copy(const QString& name, bool with_history = false) const;

    /// The image's name, for titles, buttons, panels, messages, the console and the MCP tools:
    /// at first default_name, or what the program or the user gave it (set_name). The main
    /// window keeps the names of the open images unique.
    [[nodiscard]] const QString& name() const noexcept { return name_; }
    /// Whether the user chose the name; otherwise the program gave it, from the file
    /// (default_name) or as the name of a copy, and saving under another file name gives the
    /// image the default name of that file.
    [[nodiscard]] bool name_chosen() const noexcept { return name_chosen_; }
    /// Names the image; emits name_changed if the name changes. Not a step of the history, and
    /// it does not make the image modified. The caller checks the name (trimmed, not empty,
    /// unique among the open images).
    void set_name(const QString& name, bool chosen);
    /// The file of the image, empty for a copy that was not saved yet.
    [[nodiscard]] const QString& file_path() const noexcept { return file_path_; }
    /// What the file holds (a picture unless the image was opened from or saved to a Starbench
    /// project); the main window sets it for an image it opened, save_as when the image is saved.
    [[nodiscard]] FileContents file_contents() const noexcept { return file_contents_; }
    void set_file_contents(FileContents contents, std::optional<std::string> identity,
                           std::optional<std::string> digest = {});
    [[nodiscard]] const std::optional<std::string>& saved_digest() const {
        return saved_digest_;
    }
    [[nodiscard]] const std::optional<std::string>& saved_identity() const {
        return saved_identity_;
    }
    /// Keep the compression of a reopened project even before its first Save.
    void set_opened_compression(bool compressed) { opened_compressed_ = compressed; }
    [[nodiscard]] bool compress_xisf() const {
        return last_save_ ? last_save_->compress_xisf : opened_compressed_;
    }
    /// The same for the checksums of the file.
    void set_opened_checksums(bool checksums) { opened_checksums_ = checksums; }
    [[nodiscard]] bool checksum_xisf() const {
        return last_save_ ? last_save_->checksum_xisf : opened_checksums_;
    }
    /// The format of the last successful save. Opening a picture alone never authorises
    /// overwriting it with Save.
    [[nodiscard]] const std::optional<SaveOptions>& last_save() const noexcept {
        return last_save_;
    }
    /// What kind of file the image's file is, for the user: "Starbench project (XISF with
    /// layers)", "XISF, flat picture", or for a project whose layers were not read, that they
    /// were not; empty for FITS and TIFF files and without a file.
    [[nodiscard]] QString file_contents_text() const;
    /// How many images the image's file holds (an XISF unit can hold several, of which this is
    /// one); 1 unless the main window says otherwise. Saving to a file of several replaces all.
    [[nodiscard]] std::size_t file_image_count() const noexcept { return file_image_count_; }
    void set_file_image_count(std::size_t count) noexcept { file_image_count_ = count; }
    /// What of the image's file was not read when it was opened; nothing once a save succeeded.
    [[nodiscard]] const UnreadParts& file_unread() const noexcept { return file_unread_; }
    void set_file_unread(UnreadParts unread) { file_unread_ = std::move(unread); }
    /// Whether the path leads to the image's own file, which is there.
    [[nodiscard]] bool is_own_file(const QString& path) const;
    /// When the image's file says it was written, as the file gives it (file_written: DATE of a
    /// FITS file, in UTC, XISF:CreationTime of an XISF file); empty without a file and where
    /// the file does not say. The main window sets it for an image it opened, a save reads it
    /// from the file it wrote. Setting another emits file_path_changed.
    [[nodiscard]] const QString& file_written() const noexcept { return file_written_; }
    void set_file_written(const QString& written);
    /// The file name without the directory; empty without a file.
    [[nodiscard]] QString file_name() const;
    /// The name the image has from its file: the file name without the directory and without
    /// the extension of an image file format (name_without_extension), "M31" for
    /// "/data/M31.fits"; empty without a file. A name equal to it is not one the user chose.
    [[nodiscard]] QString default_name() const;
    /// For the user: the file of the image with native separators, or that it has none.
    [[nodiscard]] QString file_text() const;
    /// The name of the image this one is a copy of (make_copy), as it was then; empty for an
    /// image that was opened from a file.
    [[nodiscard]] const QString& copied_from() const noexcept {
        return SourceTexts::active() ? copied_from_.english : copied_from_.shown;
    }
    /// The new image of a command has a generated origin in place of a source image name.
    [[nodiscard]] ImageSession* make_derived(const QString& name, const ImageOrigin& origin) const;
    /// Whether the image is a copy that took the history of copied_from along (make_copy with
    /// with_history).
    [[nodiscard]] bool history_copied() const noexcept { return history_copied_; }
    /// The words for the first state of the history: "Opened", or "Copy of <name>"; for a copy
    /// that took the history along, those of the first state of that history with the image it
    /// came from: "Opened (history of <name>)".
    [[nodiscard]] QString start_text() const;
    /// A sentence about the first state of the history, for explanations.
    [[nodiscard]] QString start_explanation() const;
    /// Whether the image differs from the state it was opened or last saved in: false again when
    /// undo or redo return to that state, as long as the history still leads there. Showing or
    /// hiding a layer is no step, but it changes what saving writes: the image is modified while
    /// a layer of the current state is shown or hidden otherwise than when it was opened or last
    /// saved, also at that state's position.
    /// So it is after a save as a plain picture while the document has more than the picture:
    /// layers, a selection, applied steps, snapshots, comments or a workflow (has_project_data).
    [[nodiscard]] bool modified() const noexcept { return modified_; }
    /// What closing the image would lose: nothing if a file holds the state shown with all that
    /// belongs to it (the file it was opened from or last saved to, or the project it was saved to
    /// before, while those are unchanged on disk); more_than_picture if the image's file holds the
    /// picture, but no file the layers, steps and other parts that only a project keeps; else
    /// changes.
    enum class ClosingLoss { nothing, more_than_picture, changes };
    [[nodiscard]] ClosingLoss closing_loss() const;

    /// Project changes persist independently of live undo positions.
    void save_snapshot(const QString& name = {});
    void rename_snapshot(std::size_t index, const QString& name);
    void restore_snapshot(std::size_t index);
    /// Repeats a contiguous range in a newly opened snapshot session.
    bool recompute_steps(QObject* owner, std::vector<HistoryStep> steps);
    void remove_snapshot(std::size_t index);
    /// Delivers a new session on the GUI thread after measuring the snapshot on a worker.
    void open_snapshot(std::size_t index, std::function<void(ImageSession*)> ready);
    /// The project to write, with the live edits captured in its active variant.
    [[nodiscard]] std::shared_ptr<Document> project_document() const;
    /// Run reads for a side-by-side comparison on the same pool as snapshot restores.
    [[nodiscard]] QThreadPool& background_pool() const noexcept { return pool_; }
    /// Branch from a live position or a stored snapshot plus checked process steps.
    struct VariantStart {
        std::size_t position = 0;
        std::optional<std::size_t> snapshot = {};
        std::vector<HistoryStep> steps = {};
    };
    void branch_variant(VariantStart start, const QString& name, const QString& comment);
    void switch_variant(std::string id);
    void edit_variant(const std::string& id, const QString& name, const QString& comment);
    void mark_main_variant(const std::string& id);
    void remove_variant(const std::string& id);

    void set_step_comment(std::size_t index, const QString& text);
    /// Draft parameter changes affect the project, but leave the history and step list intact.
    void set_workflow(std::string json, bool draft = false);
    void guide_step(QObject* owner, std::string process, std::string id,
                    std::optional<Target> target);
    [[nodiscard]] bool has_project_data() const;

    /// The document, for reading on the GUI thread. It changes only when a step has succeeded.
    [[nodiscard]] const Document& document() const noexcept { return document_; }

    /// Bytes the document's render cache holds (Document::render_cache_memory), with the reduced
    /// copy and the result of the quick pass of a preview while it serves, the kept result of a
    /// preview that ended (preview_kept), and the measurements of adjustment layers kept for the
    /// quick pass (a few numbers each).
    [[nodiscard]] std::size_t render_cache_memory() const;
    /// Limits the document's render cache (Document::set_render_cache_limit), which drops
    /// composites at once to keep it; the steps that start afterwards render with the limit.
    /// The kept result of a preview gives way first: it is dropped when it no longer fits beside
    /// the composites. RenderCacheBudget sets the limit from the budget of all open images.
    void set_render_cache_limit(std::size_t bytes);

    /// The document's render and its statistics.
    [[nodiscard]] const std::shared_ptr<const Image>& image() const noexcept {
        return image_.image;
    }
    [[nodiscard]] const std::shared_ptr<const Statistics>& statistics() const noexcept {
        return image_.statistics;
    }
    [[nodiscard]] Shown shown() const;
    /// The sky grid shown, including a preview's own solution.
    [[nodiscard]] const ImageMetadata& shown_sky_grid() const;
    /// What shown() gives for the document's current state when no preview is active: its
    /// render, with whether it is the state the file holds. Saving writes this state, also while
    /// a preview shows another, and a preview is shown with its display stretch
    /// (display_stretch.h).
    [[nodiscard]] Shown document_shown() const;

    /// The display function of the file the image was opened from (XISF only; see
    /// display_stretch.h), which describes the state the file holds: the first state of the
    /// history with every layer shown or hidden as when the image was opened. None for a file
    /// without one. A copy has it if it was made of that state, which shows the same picture;
    /// a copy with the history (make_copy with with_history) has the source's, whatever state
    /// it was made in, since its first state is that state, which undo reaches. Saving does not
    /// change it: it stays the description of that state.
    [[nodiscard]] const std::optional<DisplayFunction>& file_display_function() const noexcept {
        return file_display_function_;
    }
    /// Whether the document's current state is the one file_display_function describes; false
    /// without one.
    [[nodiscard]] bool at_opened_state() const;

    /// The switch of the display stretch of the window that shows the image, for the steps that
    /// set it (display_stretch.h, "Stretches"): on says whether it is on, set switches it
    /// without that counting as the user's doing. The image's view gives it (image_view.h); a
    /// session without one leaves the display stretch alone.
    ///
    /// A stretch applied to the image (apply with a process that declares stretches) switches
    /// the display stretch off if it is on, since the image is now as it is meant to be seen
    /// and would be brightened a second time, and the session remembers the state of the
    /// history that step made. From then on going to a state before it (undo, a move in the
    /// history) switches the display stretch on again, and going to that state or one after it
    /// (redo) off again; the result's message says each. That ends when the user sets the
    /// switch (display_stretch_set_by_user), when a new step replaces the stretch in the
    /// history, and with a snapshot restored. A stretch applied while the display stretch is
    /// off changes nothing, and neither does a stretch of a mask or of the selection, nor an
    /// adjustment layer of a stretch.
    struct DisplayStretchSwitch {
        std::function<bool()> on;
        std::function<void(bool on)> set;
    };
    void set_display_stretch_switch(DisplayStretchSwitch display_stretch);
    /// The user switched the display stretch on or off: it stays as set, whatever state of the
    /// history the image goes to.
    void display_stretch_set_by_user() noexcept { stretch_position_.reset(); }
    /// The state of the history (Document::history_position) made by the stretch that switched
    /// the display stretch off, while going back and forth in the history still follows it.
    [[nodiscard]] std::optional<std::size_t> display_stretch_off_since() const noexcept {
        return stretch_position_;
    }

    // --- Preview ------------------------------------------------------------------------------

    /// The object (a process window) whose preview is active, or null.
    [[nodiscard]] QObject* preview_owner() const noexcept { return preview_owner_; }
    /// Whether a preview result is being computed for the active preview.
    [[nodiscard]] bool preview_busy() const noexcept;
    /// The number of the latest preview request: it counts requests, ends and changes of the
    /// document, so that a result can say which request it belongs to (QuickPreview::generation,
    /// exact_generation). For tests and measurements.
    [[nodiscard]] std::uint64_t preview_generation() const noexcept { return preview_generation_; }
    /// The number of the request whose exact result the windows show; 0 for none.
    [[nodiscard]] std::uint64_t exact_generation() const noexcept { return exact_generation_; }

    /// Shows the result of the process with these parameters as the preview of owner: the
    /// document's render after applying the process, computed on a worker thread from the
    /// document as it is when the computation starts. A preview of another owner ends (at most
    /// one per image). A computation still running for an earlier request is cancelled; only the
    /// latest request is kept, and a result is shown only if no newer request was made and the
    /// document did not change in the meantime. While a new result computes, the last result
    /// stays shown, marked as updating. When undo or redo change the document, the preview stays
    /// active and is computed again from the new state; until that result is there, the windows
    /// show the new state's render, marked as a preview that is computing, except for a process
    /// that changes the size: its last result stays shown, marked as updating, so that the view
    /// does not change to the full size and back. A failure of the computation is shown
    /// (Shown::preview_failed, with the reason, and the signal preview_failed) until the next
    /// request or the end of the preview. With choice.fast_gpu_index, the preview is computed
    /// with the fast variant of the process on that device (GpuAccuracy::fast), and as the step
    /// would be if that fails with a GpuError; the result is shown only, never kept: apply
    /// computes the step again, with the reference or, for a process whose fast variant may be
    /// kept, with the same variant on the same device, which gives the preview's samples bit for
    /// bit (step_accuracy). A process that reads other images without
    /// settling them (ProcessDeclaration::settles_images, an LRGB combination) reads the open
    /// images that its parameters name, as they are when the preview is asked for.
    ///
    /// A preview asked for again with what the kept result of an ended preview was computed
    /// from (end_preview, preview_kept) shows that result at once, with its findings, and
    /// computes nothing: no quick pass, no exact pass, nothing new in the console. Any other
    /// request drops the kept result.
    ///
    /// With all_layers, the preview is the render after applying the process to all layers
    /// (Document::apply_to_all_layers), computed as the step would be: every pixel layer by the
    /// process at full size, then the composite. It costs one run of the process per pixel layer
    /// and the render of the layers above the lowest one, so it takes about as many times longer
    /// than a preview of one layer as there are pixel layers. Its quick pass applies the process
    /// to every pixel layer of the reduced copy (see "Quick pass" below).
    void show_preview(QObject* owner, const Process& process, const ParameterSet& parameters,
                      const PreviewChoice& choice,
                      SelectionCombination combination = SelectionCombination::replace,
                      bool all_layers = false);

    /// Makes owner's preview the active one without computing anything, because it cannot run
    /// with its parameters (for example a rectangle that does not fit the image): a running
    /// computation stops, no result is shown, and Shown says that the preview failed, with the
    /// reason, until the next show_preview or end_preview. Emits preview_failed.
    void refuse_preview(QObject* owner, const QString& reason);

    /// Ends the preview of owner, if it is the active one. A computation still running is
    /// cancelled. If the windows showed the exact result of the latest request, the session
    /// keeps it, with its findings, with the request (the process or adjustment layer, the
    /// parameters, the devices and accuracies) and with the state of the document it was
    /// computed from (QuickSource::same), so that switching the preview off and on again
    /// computes nothing (show_preview). Not kept: a quick result, a failure, and the result of a
    /// process that reads other open images without settling them. The kept result counts in
    /// render_cache_memory and is kept only while it fits in the render cache's limit beside
    /// the composites. It is dropped by any change of the document (a step, undo, redo, a move
    /// in the history, showing or hiding a layer, switching a mask, another active layer), by
    /// another preview that computes on the image, by a step that ends a preview, when the limit
    /// can no longer hold it, and with the image. Apply may adopt a full reference step
    /// with the same inputs, including the state of the history and project.
    void end_preview(QObject* owner);

    /// Whether the session keeps the result of an ended preview (end_preview). For tests and
    /// measurements.
    [[nodiscard]] bool preview_kept() const noexcept { return kept_preview_.has_value(); }

    /// What the process of the preview found besides its result (ExecutionContext::findings, as
    /// StepResult::findings holds it for a step), for the exact result of the latest request
    /// while it is shown; empty before it is there, while a newer request computes, after a
    /// failure and for the preview of an adjustment layer. shown_changed says when it comes.
    /// Halo Removal's window shows its measurement from it (halo_panel.h).
    [[nodiscard]] const std::any& preview_findings() const noexcept;

    // --- Quick pass: the reduced preview (quick_preview.h) ------------------------------------
    //
    // A preview that may be computed on a reduced copy of the document shows first the result of
    // such a copy (the quick pass), computed on a worker thread on the CPU in milliseconds, and
    // then the exact result of the whole image, which replaces it. The copy is the document
    // reduced to a grid at the preview resolution (set_preview_resolution): where everything is
    // exact on a reduced copy, the blocks over what the view shows, at stride 1 (from 50 % up)
    // single pixels, which give exactly the samples of the exact result there, at a larger
    // stride the means of blocks of stride by stride pixels, which give about what the exact
    // picture shows at that zoom and are exact nowhere, marked as reduced; where anything
    // scales, the means of the blocks of the whole image, with the lengths of the process and of
    // every adjustment layer that scales scaled alike (reduced_parameters), marked as such, at a
    // stride no larger than every one of them allows (largest_reduction, limited_stride), so that
    // no length becomes too short on the copy to show what it does. The
    // quick pass is used when every one of these holds; otherwise only the exact result is
    // computed:
    // - the resolution is not PreviewResolution::full;
    // - the preview is of a process that keeps the size and makes no selection, on the target or
    //   on all layers (each pixel layer of the copy then gets the process, as the step does), or
    //   of new settings of an adjustment layer; and its reduced preview with the parameters
    //   (reduced_preview_with) is exact or scaled, or, for new settings of an adjustment layer
    //   that measures the image, its process can run with a kept measurement of the layer (see
    //   below) and these settings (Process::runs_measured), which leaves it exact: its input is
    //   the same whatever its own settings;
    // - every other adjustment layer of the document that takes part in the render (not hidden,
    //   not in a hidden group) is exact on a reduced copy with its parameters, or scales, or
    //   measures the image and its process can run with a kept measurement of it; and so is
    //   the adjustment layer whose new settings are previewed, with the settings it has, which
    //   the comparison with the state before the edit (compare_preview) renders on the same
    //   copy, a measuring one with the kept measurement that its new settings run with;
    // - anything that scales (the process or another layer) leaves a stride of 2 or more, at
    //   the view's stride limited by what the parameters of each allow (limited_stride);
    // - a view has said what it shows (show_view_area), and it shows some of the image.
    // A change of the view that leaves these unmet before the request has a quick result stops
    // the quick pass and starts the exact one, as a request made at that view would.
    // Kept measurements. Each render of the document that the session adopts (opening, a step,
    // undo, redo, a change of a layer) reports what the processes of the adjustment layers it
    // computed measured (Rendition::measurements: Statistical Stretch reports the skies of its
    // input), with what the layer's input depended on (Document::adjustment_input_key). The
    // session keeps the last few for each layer; a layer runs in the quick pass with the one
    // whose key is that of its input now. Where the request cannot change that input
    // (Document::adjustment_input_depends_on: it changes a layer above it, outside its unit, or
    // the layer's own settings) it is what the exact pass measures, and the quick result is as
    // exact as without it (at stride 1 only); where the request can (it changes a layer below the
    // measuring layer), the quick result is an approximation (QuickPreview::approximate), marked
    // as one that scales is: the readout says "reduced preview", the view and the process window
    // say "approximate". A
    // layer that measures without a kept measurement for its input, or whose process cannot run
    // with one (every measuring process but Statistical Stretch), leaves the preview to the
    // exact pass, as does a process that measures for a preview on its target or on all layers.
    // Requests of both passes follow latest wins. The exact pass starts once the parameters have
    // rested for exact_preview_delay (a moment without a new request), so that while a point is
    // dragged the threads go to the quick pass; preview_busy is true until the exact result is
    // there. It starts on its own only while it is affordable (full_preview_on_request);
    // otherwise the quick result stays shown, marked, until compute_full_preview asks for it.
    // Zooming and panning ask for a quick result of the new area (show_view_area) until the exact
    // result is there. No quick result, and no measurement it ran with, enters the document, the
    // history, a saved file or a copy of the image. Only the full reference computation
    // can supply the step to Apply. The reduced copy is kept while the preview serves
    // the same grid, state and measurements, and counted in
    // render_cache_memory, as are the kept measurements.

    /// The resolution of the quick pass, for every preview of this image; Automatic unless set.
    /// A change asks the active preview again.
    void set_preview_resolution(PreviewResolution resolution);
    [[nodiscard]] PreviewResolution preview_resolution() const noexcept {
        return preview_resolution_;
    }
    /// The longest an exact pass may be expected to take for it to start on its own once the
    /// parameters rest: 2 s unless set (for tests and measurements).
    void set_full_preview_budget(std::chrono::milliseconds budget) { full_budget_ = budget; }
    /// Whether the exact pass of the latest request waits for compute_full_preview: it was
    /// expected to take longer than the budget, from the last exact pass of the process on this
    /// image or, without one, from the quick pass scaled by the pixels. Only during the quick
    /// pass.
    [[nodiscard]] bool full_preview_on_request() const noexcept;
    /// Starts the exact pass of owner's preview if it waits for a request. The request is for
    /// this pass: later passes of the process on the image wait again unless this one proves
    /// to take no more than a quarter of the budget (full_preview_waits).
    void compute_full_preview(QObject* owner);

    /// Tells the session what the view of the image shows. During the quick pass, a result for
    /// an area its grid does not serve (quick_preview.h) is computed. Cheap; emits nothing.
    void show_view_area(const ViewArea& area);
    /// The quick result the windows show (Shown::quick), or null.
    [[nodiscard]] std::shared_ptr<const QuickPreview> quick_preview() const;
    /// Snapshot of the displayed pointwise request. The returned function can run on a worker
    /// after a new request has arrived. Scaled previews already cover the whole field.
    using SamplePreview = std::function<std::shared_ptr<const Image>(
        std::span<const std::size_t>, std::span<const std::size_t>)>;
    [[nodiscard]] SamplePreview sample_preview() const;
    /// Render the same reduced document before the edit on a worker. Reuse its render while
    /// only the preview parameters change.
    using ComparePreview = std::function<std::shared_ptr<const ComparisonGrid>()>;
    [[nodiscard]] ComparePreview
    compare_preview(const std::shared_ptr<const ComparisonGrid>& cached) const;
    /// The samples of the state shown in the rectangle of image pixels clipped to the image, as
    /// an image of the clipped size: from Shown::image, or during the quick pass of a process
    /// that is exact on a reduced copy computed for those pixels from the document as the exact
    /// pass computes them, the step's samples also where the view shows the means of blocks;
    /// during that of a process that scales, the quick result's sample of the block each pixel
    /// lies in, which is not the step's value (the readout says "reduced preview"). For the
    /// readout of values and for picking colours.
    [[nodiscard]] Image shown_samples(QRect area) const;
    /// How long the parameters of a preview with a quick pass rest before the exact pass
    /// starts: 150 ms unless set otherwise (for tests and measurements; 0 starts it at once).
    [[nodiscard]] std::chrono::milliseconds exact_preview_delay() const noexcept {
        return exact_delay_;
    }
    void set_exact_preview_delay(std::chrono::milliseconds delay);
    /// For tests: holds the exact pass back while hold is true (it starts when released), so
    /// that the quick pass can be seen alone.
    void hold_exact_preview(bool hold);

    // --- Steps --------------------------------------------------------------------------------

    /// Whether a step (applying a process, undo, redo, a move in the history, or saving) is
    /// running.
    [[nodiscard]] bool busy() const noexcept { return step_.has_value(); }
    /// Whether a step runs that closing the image would cancel; a save or an export goes on.
    [[nodiscard]] bool closing_ends_step() const noexcept { return step_ && !step_->writes_file; }
    /// The owner of the running step: who started it (and hears its end); null when no step
    /// runs or its owner is gone.
    [[nodiscard]] QObject* step_owner() const noexcept {
        return step_ ? step_->owner.data() : nullptr;
    }
    /// Whether what runs is the render that follows a new device choice (device_choice_changed):
    /// no step of the history, announced by no step_started; it ends by itself, which
    /// busy_changed(false) says, and a step that waits for it then can start.
    [[nodiscard]] bool following_device() const noexcept {
        return step_.has_value() && step_->follows_device;
    }
    /// What is running, for messages; empty when nothing is.
    [[nodiscard]] QString busy_text() const;
    /// The running step: what, since when, where, whether it can be stopped and what it waits
    /// for; nothing when no step runs.
    [[nodiscard]] std::optional<RunningStep> running_step() const;

    /// Applies the process to the document on a worker thread, as a new step of its history
    /// (steps that were undone are dropped). On success the document and what is shown are
    /// replaced, the preview ends and the step is logged; the message of a step that changed the
    /// size gives the new size and the old one. On failure or cancellation the document, its
    /// history and what is shown stay exactly as they were. Refuses (returns false, emits
    /// step_refused) while another step is running or if the parameters fail the process's
    /// check. Parameters that do not fit the image (Process::check_for) are not refused here:
    /// the step fails with the process's message, as on the command line.
    ///
    /// With removed other than discarded, and a process that takes a part out of the image with
    /// these parameters and acts on the pixels of a layer, the part is kept in the same run: a
    /// pixel layer named after it ("Stars") directly above that layer, with the blend mode Add
    /// or Screen, as two more steps of the history; the layer the process acted on stays the
    /// active one. With image_added or image_screened the part becomes an image instead, which
    /// part_taken_out hands over when the step has ended well; the history gets the step of the
    /// process only. Otherwise removed changes nothing.
    ///
    /// With model other than ModelKept::none, and a process that fits a model with these
    /// parameters (Process::fitted_model, the background of Gradient Removal) and acts on the
    /// pixels of a layer, the step is Document::apply_keeping_model, one step of the history:
    /// with ModelKept::separate_image the model becomes an image, which part_taken_out hands over
    /// under the model's name ("Background") when the step has ended well; with ModelKept::layer
    /// the layer stays as it was and the correction lies as a layer above it. Otherwise model
    /// changes nothing.
    ///
    /// Parameters that ask the star catalogue (Process::needs_catalogue, the colour calibration
    /// that fits its factors) take the catalogue from the catalogue source, here on the GUI
    /// thread before the step starts, which may ask the user; without a source, or when it
    /// throws, the step is refused with the reason. The step settles the parameters with it
    /// (Document::apply): the history keeps the settled ones, which the result's parameters
    /// and its message give, and the result's findings hold what the process found. Parameters
    /// that read other images (Process::needs_images) take them from the image source in the
    /// same way, as they are when the step starts; a name that no open image has refuses the
    /// step. What such a process reports (its messages) goes to the console as information.
    ///
    /// With all_layers, the process acts on the pixels of every pixel layer as one step
    /// (Document::apply_to_all_layers), and the message names "all 3 layers"; removed and model
    /// change nothing then. Refused with all_layers_problem's reason.
    bool apply(QObject* owner, const Process& process, const ParameterSet& parameters,
               const ComputeChoice& device,
               SelectionCombination combination = SelectionCombination::replace,
               RemovedPart removed = RemovedPart::discarded, ModelKept model = ModelKept::none,
               bool all_layers = false);

    // --- Selection ----------------------------------------------------------------------------
    //
    // Making a selection with a process is apply (or show_preview) with a process that makes a
    // selection. The functions below change the selection as steps of the history, on a worker
    // thread, with the guarantees of apply: refused (false, step_refused) while another step
    // runs or when there is nothing to change; on failure or cancellation nothing changes.

    /// Inverts the selection (Document::invert_selection).
    bool invert_selection(QObject* owner);
    /// Removes the selection (Document::clear_selection).
    bool clear_selection(QObject* owner);
    /// Switches the selection on or off (Document::set_selection_enabled).
    bool set_selection_enabled(QObject* owner, bool enabled);
    /// Feathers, grows or shrinks the selection by the radius in pixels
    /// (Document::feather_selection, grow_selection, shrink_selection).
    bool feather_selection(QObject* owner, double radius);
    bool grow_selection(QObject* owner, double radius);
    bool shrink_selection(QObject* owner, double radius);
    /// Sets the selection from an image of the same width and height, such as the render of
    /// another open image (grey_weights: the luminance of a colour image, limited to 0..1), named
    /// source in the step's description. The weights are stored, not recomputed: the step does
    /// not depend on the other image afterwards. Refused if the sizes differ.
    bool set_selection_from_image(QObject* owner, std::shared_ptr<const Image> image,
                                  const QString& source);
    /// Makes the selection from a shape drawn on the image (in image pixels), feathered by the
    /// radius in pixels (0 for none) and combined with the selection there is
    /// (Document::select_shape). Refused if the shape cannot be used (shape_problem).
    bool select_shape(QObject* owner, const SelectionShape& shape, double feather,
                      SelectionCombination combination);

    // --- Painting -----------------------------------------------------------------------------

    /// Whether a stroke of the brush (or the eraser) may start now: true, or false after
    /// refusing (step_refused) with paint_problem or because a step runs.
    bool may_paint(QObject* owner, bool erase);
    /// Paints a stroke on paint_target as a step of the history (Document::paint_stroke with
    /// paint, one value per channel of the pixels or one grey value for a mask, or with erase
    /// Document::erase_stroke), with the guarantees of apply. Refused as may_paint refuses; a
    /// stroke that paints no pixel (outside the image or the selection) fails with a message
    /// and changes nothing.
    bool paint_stroke(QObject* owner, const BrushStroke& stroke, bool erase,
                      std::vector<double> paint);
    /// Whether a stroke of the clone stamp may start now: true, or false after refusing with
    /// what to do when it has no source yet (has_source false), with clone_problem, or because
    /// a step runs.
    bool may_clone(QObject* owner, bool has_source, CloneMode mode = CloneMode::copy);
    /// Paints a clone stroke on paint_target as a step of the history (Document::clone_stroke),
    /// with the guarantees of apply. Refused as may_clone refuses with a source; a stroke that
    /// paints no pixel fails with a message and changes nothing.
    bool clone_stroke(QObject* owner, const BrushStroke& stroke, PixelOffset offset,
                      CloneSource source, CloneMode mode = CloneMode::copy);
    /// Paints a gradient on paint_target from start to end (Document::paint_gradient; one value
    /// per channel of the pixels or one grey for a mask, each), and fills paint_target with a
    /// value at an opacity (Document::fill), with the guarantees of apply
    /// (image_session_gradient.cpp). Refused as may_paint refuses the brush, and a gradient
    /// for which gradient_problem names a problem; one that paints no pixel (the selection
    /// excludes everything) fails with a message and changes nothing.
    bool paint_gradient(QObject* owner, const Gradient& gradient, std::vector<double> start,
                        std::vector<double> end);
    bool fill(QObject* owner, std::vector<double> value, double opacity);
    /// Makes the selection from the pixels similar to a seed, measured on the composite, combined
    /// with the selection there is (Document::select_similar), as select_shape does; refused if
    /// similar_pixels_problem names a problem.
    bool select_similar(QObject* owner, const SimilarPixels& similar, double feather,
                        SelectionCombination combination);
    /// Moves, scales, rotates or flips a layer as a step of the history
    /// (Document::transform_layer, image_session_transform.cpp), with the guarantees of apply.
    /// Refused while a step runs, for a layer the document does not have, with
    /// transform_problem or layer_transform_problem, and for a transform that changes nothing.
    /// Transforming the image's only pixel layer moves its astrometric solution with it;
    /// transforming one of several pixel layers removes the solution in the same step, and the
    /// console says so.
    bool transform_layer(QObject* owner, LayerId layer, const LayerTransform& transform,
                         Interpolation interpolation);
    /// Whether a transform of the layer may start now: true, or false after refusing as
    /// transform_layer refuses before it looks at the transform.
    bool may_transform_layer(QObject* owner, LayerId layer);

    /// Replaces the header keywords and the rest of the metadata (Document::set_metadata) as a
    /// step of the history described by description (English, as the engine's descriptions
    /// are), with the guarantees of apply; done is the message of the step. Refused while a
    /// step runs and for metadata equal to the document's. Plate Solve writes its solution so.
    bool set_metadata(QObject* owner, ImageMetadata metadata, const QString& description,
                      const QString& done, bool rendered_solution = false);

    // --- Layers -------------------------------------------------------------------------------
    //
    // Every change of the layers is a step of the history (one step per call), on a worker
    // thread, with the guarantees of apply: refused (false, step_refused) while another step
    // runs, for a layer the document does not have, and when there is nothing to change; on
    // failure or cancellation nothing changes. The message of a step is its description in the
    // history. New layers go directly above the active layer and become the active layer, as the
    // engine makes them.

    /// Adds a pixel layer: with from_composite a copy of the composite (what the image shows,
    /// Document::flattened_image), otherwise a black one. A pixel layer covers what lies below it
    /// by its opacity and mask; the document has no transparency of its own.
    bool add_pixel_layer(QObject* owner, bool from_composite);
    /// Adds a pixel layer that holds a copy of image, the composite of another open image (its
    /// render: its visible layers flattened, without display stretch and without a preview)
    /// named source, whose document has source_metadata, as one step described with the source
    /// (Document::add_image_layer): "Add the pixel layer 'M42_stars' from 'M42_stars'". The
    /// layer is named name, or new_layer_name of source if name is empty, and has the blend mode
    /// and opacity given. A single-channel image goes into every channel of a colour document, a
    /// colour image into a grey one as its luminance. The layer does not depend on the other
    /// image afterwards. With clipped, the layer is clipped to the layer below it. Refused with
    /// layer_from_image_problem (another size or pixel scale among others), for an opacity
    /// outside 0 to 1, and with Document::clip_problem's reason where it cannot be clipped.
    bool add_layer_from_image(QObject* owner, std::shared_ptr<const Image> image,
                              const ImageMetadata& source_metadata, const QString& source,
                              const QString& name = {}, BlendMode mode = BlendMode::normal,
                              double opacity = 1.0, bool clipped = false);
    /// Adds an adjustment layer of the process with the parameters, named name (new_layer_name of
    /// the process's label if empty), clipped to the layer below it with clipped (new adjustment
    /// layers of the program are not). A selection that is switched on becomes the mask of the
    /// layer and is cleared, in the same step. Refused for a process that suits_adjustment_layer
    /// refuses, for parameters that the process refuses for this image or that read another
    /// image, and where the layer cannot be clipped.
    bool add_adjustment_layer(QObject* owner, const Process& process,
                              const ParameterSet& parameters, const QString& name = {},
                              bool clipped = false);
    /// Why add_adjustment_layer would refuse the process with the parameters, in its words (the
    /// whole message); empty where it would add the layer (a running step aside).
    [[nodiscard]] QString adjustment_layer_problem(const Process& process,
                                                   const ParameterSet& parameters) const;
    /// Removes the layer, a group with everything in it; refused for the only pixel layer and
    /// for a group that holds every pixel layer.
    bool remove_layer(QObject* owner, LayerId layer);
    /// Adds a copy of the layer directly above it (Document::duplicate_layer); a group is copied
    /// with copies of its layers.
    bool duplicate_layer(QObject* owner, LayerId layer);

    // The same for several layers, each as one step (Document::remove_layers, duplicate_layers,
    // group_layers and merge_layers, which say what the layers bring along and where the result
    // goes). Refused as for one layer; merge_layers with the engine's reason
    // (Document::merge_layers_problem).
    bool remove_layers(QObject* owner, const std::vector<LayerId>& layers);
    /// The copies are selected together afterwards (selected_layers), that of the topmost layer
    /// active.
    bool duplicate_layers(QObject* owner, const std::vector<LayerId>& layers);
    bool group_layers(QObject* owner, const std::vector<LayerId>& layers, const QString& name = {});
    bool merge_layers(QObject* owner, const std::vector<LayerId>& layers);

    /// Renames the layer; refused for an empty name or the name it has.
    bool rename_layer(QObject* owner, LayerId layer, const QString& name);
    /// Moves the layer (a group with everything in it) into the group (LayerId{} for the top
    /// level of the stack) at the index among the group's layers without it, counted from the
    /// bottom (Document::move_layer). Refused where it is already, for an index outside the
    /// group, a group that is not one and a group moved into itself.
    bool move_layer(QObject* owner, LayerId layer, LayerId group, std::size_t index);
    /// Adds an empty group (Document::add_group), named name (new_layer_name of "Group" if
    /// empty), directly above the active layer, beside it in the group it is in.
    bool add_group(QObject* owner, const QString& name = {});
    /// Puts the layer into a new group at its place (Document::group_layer), named as by
    /// add_group; the group becomes the active layer.
    bool group_layer(QObject* owner, LayerId layer, const QString& name = {});
    /// Removes the group and leaves its layers where it was (Document::ungroup); its opacity,
    /// visibility and mask go with it. Refused for a layer that is not a group.
    bool ungroup(QObject* owner, LayerId group);
    /// Makes the group one pixel layer (Document::merge_group). Refused for a layer that is not
    /// a group and an empty group.
    bool merge_group(QObject* owner, LayerId group);
    /// Shows or hides a layer or a group (Document::set_layer_visible) on a worker thread, which
    /// renders the result. Not a step: the history keeps its steps and its position, and the
    /// steps that can be redone stay; history_changed is emitted all the same, since what is
    /// shown and the layers follow the change. Undo and redo leave visibility as it is.
    bool set_layer_visible(QObject* owner, LayerId layer, bool visible);
    /// Switches the mask of a layer or a group on or off (Document::set_layer_mask_enabled) on a
    /// worker thread, which renders the result; a layer whose mask is off shows as without it.
    /// Not a step, as for set_layer_visible. Refused for a layer without a mask and where the
    /// mask is so already.
    bool set_layer_mask_enabled(QObject* owner, LayerId layer, bool enabled);
    /// Sets the opacity, from 0 to 1.
    bool set_layer_opacity(QObject* owner, LayerId layer, double opacity);
    /// Sets how the layer mixes with what lies below it.
    bool set_layer_blend_mode(QObject* owner, LayerId layer, BlendMode mode);
    /// Clips the layer to the layer below it, or releases it (Document::set_layer_clipped).
    /// Refused where it is so already, and with Document::clip_problem's reason where it cannot
    /// be clipped.
    bool set_layer_clipped(QObject* owner, LayerId layer, bool clipped);
    /// With from_selection, turns the selection into a mask and clears it in one step
    /// (Document::set_layer_mask_from_selection). Otherwise sets a white mask that hides nothing
    /// and keeps any selection.
    bool add_layer_mask(QObject* owner, LayerId layer, bool from_selection);
    /// Gives the layer (a pixel layer, an adjustment layer or a group) a mask from image, the
    /// composite of another open image named source (its render, as add_layer_from_image takes
    /// it), or replaces its mask, as one step described with the source (Document::set_layer_mask
    /// with a source): "Add a mask from 'Lum' to the layer 'Stars'", or "Replace the mask of the
    /// layer 'Stars' with one from 'Lum'". The mask is the grey of the image as a selection from
    /// another image takes it (grey_weights): a single channel as it is, colour by its luminance,
    /// limited to 0 to 1. Refused with mask_from_image_problem.
    bool set_mask_from_image(QObject* owner, LayerId layer, std::shared_ptr<const Image> image,
                             const QString& source);
    bool remove_layer_mask(QObject* owner, LayerId layer);
    /// Replaces the mask by its inverse, 1 - m per pixel; refused for a layer without a mask.
    bool invert_layer_mask(QObject* owner, LayerId layer);
    /// Stores the parameters in the adjustment layer (Document::set_adjustment_parameters); with
    /// ParameterEdit::continue_step a change that continues the last step of the layer replaces
    /// it rather than adding one (the editing run of the layer's process window).
    bool set_adjustment_parameters(QObject* owner, LayerId layer, const ParameterSet& parameters,
                                   ParameterEdit edit = ParameterEdit::new_step);
    /// Flattens the adjustment layer into the pixels (Document::flatten_adjustment_layer);
    /// refused with the engine's reason (Document::flatten_problem).
    bool flatten_adjustment_layer(QObject* owner, LayerId layer);
    /// Merges the layer into the layer below it (Document::merge_down); refused with the
    /// engine's reason (Document::merge_down_problem).
    bool merge_down(QObject* owner, LayerId layer);
    /// Replaces all layers by one pixel layer of the composite (Document::flatten_image);
    /// refused when the image is a single layer that covers everything already.
    bool flatten_image(QObject* owner);

    /// Makes the layer active, with its mask selected or not: what process windows act on. Not a
    /// step (see starbench/document.h); it happens at once on the GUI thread, emits
    /// active_layer_changed and computes an active preview again. Refused (false, step_refused)
    /// while a step runs, whose result would otherwise bring the old choice back, for a layer the
    /// document does not have, and for a mask the layer does not have. Choosing what is chosen
    /// already returns true. Either way the layer is then the only selected one.
    bool set_active_layer(QObject* owner, LayerId layer, bool mask = false);

    /// The layers selected together for the commands that act on several (LayerActions), in the
    /// order of the stack from the bottom: always the active layer, and usually only that.
    /// Everything else, processes and painting above all, acts on the active layer alone.
    ///
    /// A matter of the view: neither in the document nor in its files. It is kept for each state
    /// of the history, so that undo brings back what was selected there. A step keeps the
    /// selection as long as the active layer stays in it.
    [[nodiscard]] std::vector<LayerId> selected_layers() const;
    /// Selects layers together, one of them the active one. If that is active already, its mask
    /// stays selected or not and a running step does not matter; otherwise it becomes active as
    /// by set_active_layer, which may refuse. Emits active_layer_changed or, if only the others
    /// changed, selected_layers_changed.
    bool select_layers(QObject* owner, const std::vector<LayerId>& layers, LayerId active);

    /// Shows the render of the document with the parameters stored in the adjustment layer as
    /// the preview of owner, as show_preview does for a process: the live preview of an
    /// adjustment layer's process window. The process is the layer's.
    void show_adjustment_preview(QObject* owner, LayerId layer, const ParameterSet& parameters,
                                 const PreviewChoice& choice);

    /// The description of the step that undo would undo (step_description, history_text.h), or
    /// nothing if undo cannot move: at the start of the history, or when the history dropped the
    /// state before for good (see undo_limit_text).
    [[nodiscard]] std::optional<QString> undo_description() const;
    /// The description of the step that redo would redo, or nothing.
    [[nodiscard]] std::optional<QString> redo_description() const;
    /// Why undo cannot move although there are applied steps (the history dropped the state
    /// before for good), for the user; empty if it can move or there is nothing to undo.
    [[nodiscard]] QString undo_limit_text() const;

    /// Undoes or redoes one step of the history, as a step of the session on a worker thread:
    /// restoring the state (reading it back from disk or recomputing it, see
    /// starbench/history.h) and rendering the document can take time, and can be cancelled.
    /// When it takes longer than status_delay(), the text of the step says what it does (see
    /// history_move_text) and step_text_changed is emitted. Success replaces what is shown, logs
    /// the step and computes an active preview again; failure or cancellation leaves everything
    /// as it was. Refuses (returns false, emits step_refused) while another step is running or
    /// if there is nothing to undo or redo.
    bool undo(QObject* owner);
    bool redo(QObject* owner);

    /// Moves the image to the state after the first position steps of its history (0 is the
    /// state it was opened in): several undos or redos at once, as one step of the session on a
    /// worker thread, with the guarantees of undo and redo. The worker moves its copy of the
    /// document directly to that state (Document::move_to), restoring only that state, renders
    /// it, and the session adopts it: what is shown, the history position, the log and the
    /// preview change only when the move has succeeded, and a failure or cancellation leaves
    /// everything as it was. A move of one step is undo or redo, with their texts. Refuses
    /// (returns false, emits step_refused) while another step is running, for a position beyond
    /// the history, and for a state that reachable_states says cannot be reached; returns false
    /// without doing anything for the current position.
    bool move_to(QObject* owner, std::size_t position);
    /// Saves the flattened document (Document::flattened_image) on a worker thread; afterwards
    /// it is the file of the session. A save as a picture leaves the image modified where
    /// it has more than the picture (see modified).
    /// When saving_flattens, the message says that the file holds the layers flattened and that
    /// the layers stay only in the program. Refuses while a step is running.
    ///
    /// display_function is what the file records of how the image is shown (XISF only; the
    /// other formats have no place for it): the view's display stretch of the document's state
    /// (display_function_to_save), or none. It replaces the display function of the document's
    /// metadata in the file; the document itself is not changed.
    ///
    /// With project, the file is a Starbench project instead (save_project of
    /// starbench/project_file.h): the composite, flattened as above, with the layers, masks,
    /// adjustment layers and selection of the document as they are, and view, the settings of
    /// the window's view it keeps; options give no more than the file name then. The message
    /// says so, and the image's file holds its layers from then on (file_contents).
    bool save_as(QObject* owner, const QString& file_path, const SaveOptions& options,
                 std::optional<DisplayFunction> display_function, bool project = false,
                 ProjectViewSettings view = {});
    /// Exports the flattened document (Document::flattened_image), as save_as flattens it, to a
    /// PNG or JPEG file for sharing (export_image of starbench/image_export.h) on a worker
    /// thread; options.transfers are the view's display stretch for "As shown", or none. Unlike
    /// save_as it changes nothing of the session: its file, name, saved state and history stay
    /// as they were. The message gives the file, its format and size, and says when the layers
    /// were flattened, data numbers divided by 65535 or the image has a colour profile that the
    /// file does not follow. Refuses while a step is running.
    bool export_image(QObject* owner, const QString& file_path, const ExportOptions& options);

    /// Asks the running step to stop, as Cancel in its window does. Saving and exporting cannot
    /// be cancelled. Returns whether the step can be stopped (false also when none runs).
    bool cancel_step();

    /// How long undo and redo run before their text says that they read from disk or
    /// recompute: half a second unless set otherwise (for tests).
    [[nodiscard]] std::chrono::milliseconds status_delay() const noexcept { return status_delay_; }
    void set_status_delay(std::chrono::milliseconds delay) noexcept { status_delay_ = delay; }

  signals:
    /// Synchronous, on the GUI thread. Bound layer editors with an edit yet to be stored
    /// set pending to true before the session replaces the document.
    void check_pending_adjustments(bool& pending) const;
    /// What shown() returns has changed.
    void shown_changed();
    void preview_owner_changed(QObject* owner);
    void preview_busy_changed(bool busy);
    /// The latest preview request failed; the preview shows the image without a result.
    void preview_failed(QObject* owner, const starbench::app::Failure& failure);
    /// The quick result (quick_preview), or whether one is shown, changed. shown_changed is not
    /// emitted for it: the image, its size and statistics stay.
    void quick_preview_changed();
    /// Whether the exact pass waits for compute_full_preview (full_preview_on_request) changed.
    void full_preview_waits_changed(bool waits);

    void busy_changed(bool busy);
    void step_started(QObject* owner, const QString& text);
    /// The text of the running step changed (busy_text).
    void step_text_changed(QObject* owner, const QString& text);
    void step_progress(QObject* owner, double fraction);
    void step_finished(QObject* owner, const starbench::app::StepResult& result);
    void step_refused(QObject* owner, const QString& reason);
    /// A step kept the part its process took out as an image of its own (RemovedPart::
    /// image_added, image_screened), or the model it fitted (ModelKept::separate_image): the
    /// image as a document with its render, and the name of the part or model ("Stars",
    /// "Background"). Emitted after step_finished.
    void part_taken_out(const std::shared_ptr<starbench::app::RenderedDocument>& image,
                        const QString& part);

    /// The document's history or position in it changed (a step was applied, undone or
    /// redone): what undo and redo would do has changed.
    void history_changed();
    /// The render cache took composites that a preview computed on a copy of the document
    /// (Document::take_composites) and holds more than before, or the result of an ended preview
    /// was kept (preview_kept), without a change of the history.
    void render_cache_grown();
    /// The active layer, or whether its mask is selected, changed without a step
    /// (set_active_layer); after steps, undo and redo history_changed says so.
    void active_layer_changed();
    /// Other layers are selected together with the active one (selected_layers), which stayed as
    /// it was; active_layer_changed and history_changed say so too where they are emitted.
    void selected_layers_changed();
    void modified_changed(bool modified);
    void file_path_changed();
    /// The name changed (set_name).
    void name_changed();

  private:
    /// The copy of source named name (make_copy).
    ImageSession(const ImageSession& source, const QString& name, bool with_history);

    struct PreviewRequest {
        const Process* process;
        ParameterSet parameters;
        std::optional<std::size_t> gpu_index;
        SelectionCombination combination = SelectionCombination::replace;
        std::optional<std::size_t> fast_gpu_index;
        /// For the preview of an adjustment layer: the layer whose parameters are previewed.
        std::optional<LayerId> adjustment;
        /// The other images the parameters read, as they were when the preview was asked for
        /// (preview_images); empty for none.
        std::function<std::shared_ptr<const Image>(std::string_view)> images = {};
        /// The accuracy with which the adjustment layers render on a device: the session's
        /// (render_device), as every render of the session computes them.
        GpuAccuracy layers = GpuAccuracy::reference;
        /// For the console: the name of the device of gpu_index (ComputeChoice::name).
        QString device_name = {};
        /// Whether the process acts on all layers (Document::apply_to_all_layers).
        bool all_layers = false;
    };
    /// For a preview of a process that reads other images without settling them
    /// (ProcessDeclaration::settles_images): the open images that the parameters name, as the
    /// image source gives them now; empty if they name none, or the process settles them. A
    /// name that no open image has is left out, and the preview then fails with the reason.
    [[nodiscard]] std::function<std::shared_ptr<const Image>(std::string_view)>
    preview_images(const Process& process, const ParameterSet& parameters) const;
    /// Where change computes: on the CPU, or, for a change that computes the composite of layers
    /// (merging, flattening, a pixel layer from the composite), on the render device, so that
    /// the pixels it makes are the composite the image shows.
    /// keep_render is for a rename: no change to pixels, mask, selection or statistics.
    enum class ChangeCompute { cpu, render_device, keep_render };
    /// Runs change on a copy of the document on a worker thread as a step described by text
    /// ("inverting the selection"), and adopts the result as a new step with the message done,
    /// or, if done is empty, the description of the step in the history. With in_place, the
    /// change is no step but shows or hides that layer (done must be given): the result is
    /// adopted with Adoption::in_place and names that layer. The document is rendered on the
    /// render device (render_device, run_on_device); the message says where when an adjustment
    /// layer was computed. With follows_device, the change is the render that follows a new
    /// device choice (following_device): no step, so step_started is not emitted for it.
    bool change_document(QObject* owner, const QString& refused, const QString& text,
                         const QString& done,
                         std::function<void(Document&, const ExecutionContext&)> change,
                         std::optional<LayerId> in_place = std::nullopt,
                         ChangeCompute compute = ChangeCompute::cpu, bool follows_device = false);
    /// Refuses a change of a layer the document does not have; true if it has it.
    [[nodiscard]] bool has_layer_or_refuse(QObject* owner, LayerId layer, const QString& refused);
    [[nodiscard]] bool has_layers_or_refuse(QObject* owner, const std::vector<LayerId>& layers,
                                            const QString& refused);
    /// The name of a new group: the given one, or new_layer_name of "Group" if it is empty.
    [[nodiscard]] std::string new_group_name(const QString& name) const;
    /// Makes layer active, with its mask selected or not, and selects the others with it
    /// (set_active_layer, select_layers).
    bool choose_layers(QObject* owner, const std::vector<LayerId>& together, LayerId layer,
                       bool mask);
    /// Keeps the layers as those selected in the present state of the history.
    void keep_selected(const std::vector<LayerId>& layers);
    /// "'Stars' in M31", for the texts of layer steps.
    [[nodiscard]] QString layer_text(LayerId layer) const;
    /// Refuses a change of the selection when there is none; true if there is one.
    [[nodiscard]] bool has_selection_or_refuse(QObject* owner, const QString& refused);
    /// Makes owner the preview's owner, ending another owner's preview.
    void take_preview(QObject* owner);
    /// Forgets a failure of the preview; with notify, tells the windows if there was one.
    void clear_preview_failure(bool notify);
    struct Step {
        QPointer<QObject> owner;
        QString text;
        std::shared_ptr<std::atomic<bool>> cancel;
        /// Counts the steps, so that a delayed change of the text finds its own step.
        std::uint64_t number = 0;
        /// See RunningStep.
        QString device = {};
        QDateTime started = QDateTime::currentDateTimeUtc();
        std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
        std::optional<std::chrono::steady_clock::time_point> cancel_asked = {};
        /// The text in English, where it is known (RunningStep::english_text).
        QString english_text = {};
        std::optional<ExternalToolDevice> tool_device = {};
        /// The label of the process a step applies, and in English; empty for other steps.
        QString process = {};
        QString english_process = {};
        /// The run it waits for, with the times the wait and the wait for that run began; the
        /// texts before the wait.
        std::optional<StepWait> waiting = {};
        std::chrono::steady_clock::time_point waiting_since = {};
        std::chrono::steady_clock::time_point holder_since = {};
        QString text_before_wait = {};
        QString english_before_wait = {};
        /// The last wait, for StepResult::waited.
        std::optional<StepWait> waited = {};
        /// See RunningStep.
        std::optional<double> progress = {};
        /// See following_device.
        bool follows_device = false;
        /// Whether it stopped the exact preview (pause_preview_for_step).
        bool paused_preview = false;
        /// Whether it saves or exports the image: it goes on after the image was closed.
        bool writes_file = false;
        /// The layers that are selected together once it has ended, which its work names; null
        /// for the step of most commands, which keeps what is selected.
        std::shared_ptr<const std::vector<LayerId>> selects = {};
    };
    /// A state of the history that a file holds whole.
    struct FiledState {
        QString path;
        std::string identity;
        std::size_t position = 0;
        std::map<LayerId, LayerLook> looks;
    };
    /// The image's file has just been read or written: it holds the state shown whole, or not.
    void note_filed_state(bool whole, std::size_t position, std::map<LayerId, LayerLook> looks);
    /// The files hold nothing of the states from that position of the history on.
    void forget_filed_states(std::size_t first = 0);
    /// Keeps the fraction that the step of that number reported (RunningStep::progress); a
    /// report of a step that has ended changes nothing.
    void note_progress(std::uint64_t number, double fraction);
    /// Makes text (and english) the text of the step of that number, if it still runs.
    void show_step_text(std::uint64_t number, const QString& text, const QString& english);
    /// What a step says while it waits for the run of another process or for memory of its GPU
    /// device (ExecutionContext::waiting), and when its turn has come; on the GUI thread.
    /// at: when the work saw the change, on its thread.
    void step_waits(std::uint64_t number, const std::optional<ExecutionWait>& run,
                    std::chrono::steady_clock::time_point at);
    /// The ExecutionContext::waiting of the step of that number: hands what the work says to
    /// step_waits, through the application object, which outlives the session.
    [[nodiscard]] std::function<void(const std::optional<ExecutionWait>&)>
    step_wait_reporter(std::uint64_t number);
    /// Stops the exact preview that the step starting now makes obsolete, so that it gives its
    /// device memory to the step (Step::paused_preview); a step that ends without changing the
    /// image starts it again (end_failed_step). Until the step has ended no pass of the preview
    /// starts (request_passes, begin_exact): what was asked meanwhile computes once afterwards,
    /// with the latest request.
    void pause_preview_for_step();
    /// Ends a step that did not change the image: no step runs any more, and a preview it
    /// stopped starts again.
    void end_failed_step();
    void start_preview(PreviewRequest request);
    void preview_done(std::uint64_t generation, Outcome<Rendition> outcome, std::any findings = {});
    /// Starts the computations of the latest request: the quick pass and the exact pass after
    /// the delay if the request suits the quick pass, otherwise the exact pass at once (after
    /// the running computation, latest wins).
    void request_passes();
    /// How the quick pass computes the latest request in the document as it is (see "Quick
    /// pass" above).
    struct QuickPlan {
        /// exact: on the view's grid, its pixels at stride 1 and the means of its blocks at a
        /// larger stride; scaled: on the means of the blocks of the whole image, with the lengths
        /// scaled.
        ReducedPreview kind = ReducedPreview::exact;
        /// Whether an adjustment layer runs with a kept measurement that the request can change
        /// (QuickPreview::approximate).
        bool approximate = false;
        /// The adjustment layers that run with a kept measurement, each with the serial of the
        /// one it runs with (KeptMeasurement::serial), by layer; empty where none measures.
        std::vector<std::pair<LayerId, std::uint64_t>> measured;
        /// For kind scaled: the largest reduction the parameters of the process and of every
        /// adjustment layer that scales allow (largest_reduction), the least of them.
        double largest_reduction = std::numeric_limits<double>::infinity();
    };
    /// The plan of the latest request: nothing if it does not suit the quick pass.
    [[nodiscard]] std::optional<QuickPlan> quick_plan() const;
    [[nodiscard]] bool quick_suits() const { return quick_plan().has_value(); }
    /// The stride of a quick computation of the latest request for the view's area, the one
    /// place that decides it: the view's stride at the preview resolution (reduced_stride),
    /// limited for kind scaled to what the parameters allow (limited_stride with largest,
    /// QuickPlan::largest_reduction). Below 2 for kind scaled: no reduced copy serves.
    [[nodiscard]] std::size_t quick_stride_for(const ViewArea& area, ReducedPreview kind,
                                               double largest) const;
    /// The grid of a quick computation of the latest request for the view's area.
    [[nodiscard]] QuickGrid quick_grid_for(const ViewArea& area, ReducedPreview kind,
                                           double largest) const;
    /// Whether a quick computation of the latest request serves the view's area: for kind
    /// scaled a stride of 2 or more (quick_stride_for), and a grid with some of the image. The
    /// one decision for a new request (quick_plan) and for a change of the view
    /// (show_view_area).
    [[nodiscard]] bool quick_serves(const ViewArea& area, ReducedPreview kind,
                                    double largest) const;
    /// The process of the latest request: its own, or the adjustment layer's.
    [[nodiscard]] const Process* request_process() const;
    /// Whether the exact pass of the latest request is expected to take longer than the budget;
    /// nothing while that cannot be told yet (no exact pass of the process on this image, and no
    /// quick result of the request).
    [[nodiscard]] std::optional<bool> full_preview_costly() const;
    /// Starts the exact pass of the latest request, after the running computation (latest wins).
    void begin_exact();
    /// Sets whether the exact pass waits for a request, telling the windows of a change.
    void set_full_waits(bool waits);
    /// Asks for a quick result of the latest request for the view's area, latest wins.
    void request_quick();
    void start_quick();
    /// What a quick computation hands back: the reduced copy if it made one, the result, and the
    /// seconds the process and the render took.
    struct QuickWork {
        QuickPreview quick;
        double seconds = 0.0;
    };
    /// The reduced copy a quick request made (none where it took the kept one) and the copy it
    /// computed on (start_quick).
    struct QuickCopies {
        std::shared_ptr<std::vector<float>> fractions;
        std::shared_ptr<Document> made;
        std::shared_ptr<Document> work;
    };
    void quick_done(std::uint64_t number, std::uint64_t generation, QuickSource source,
                    Outcome<QuickWork> outcome);
    /// Drops the quick result and the computations of the quick pass; with notify, tells the
    /// windows if one was shown.
    void clear_quick(bool notify);
    /// Starts the exact pass that waits for the parameters to rest, unless it is held or a mouse
    /// button is down (a slider or a curve point being dragged).
    void start_exact();
    /// An exact pass of the process that was stopped after the seconds took at least that long:
    /// a time kept for it that is shorter grows to them.
    void exact_cancelled(const std::string& process, bool all_layers, double seconds);
    /// Drops the preview and its pending work; with notify, tells the windows if anything
    /// changed. With keep, its exact result is kept (keep_preview) before it goes.
    void clear_preview(bool notify = true, bool keep = false);
    struct PreparedStep;
    /// The exact result of an ended preview, with what it was computed from (end_preview).
    struct KeptPreview {
        PreviewRequest request;
        QuickSource source;
        std::shared_ptr<PreparedStep> step;
        Rendition rendition;
        std::any findings;
        /// Its images that the document's render does not hold already.
        std::size_t bytes = 0;
    };
    /// Keeps the active preview's exact result if it is that of the latest request and fits in
    /// the render cache's limit; leaves the kept result as it is if there is no such result.
    void keep_preview();
    /// Shows the kept result as owner's preview if it was computed from request and the
    /// document as it is, and returns true; otherwise drops it and returns false.
    bool show_kept_preview(QObject* owner, PreviewRequest& request);
    void drop_kept_preview() noexcept { kept_preview_.reset(); }
    /// Takes into the document's render cache the composites that a preview computed on its
    /// copy rendered and that the document's render would take (Document::take_composites):
    /// those below what the request changed, also of a computation that was cancelled when a
    /// newer request came. Without it every preview would start from the composites the
    /// document holds, and compute the layers below again where it holds none (the first
    /// preview after opening, or after the limit dropped them), and lose them again.
    void take_preview_composites(const Document& rendered);
    /// Tells the console once, as a warning, that the render cache cannot hold the composites
    /// of every layer that takes part within its limit (RenderStatistics::dropped_composites of
    /// the last render of document_), so that changing a layer computes some layers below it
    /// again; told again only after the limit has changed.
    void report_render_cache();
    /// Whether a result of request a serves request b: the same process or adjustment layer,
    /// parameters, devices and accuracies, and no other images read.
    [[nodiscard]] static bool same_request(const PreviewRequest& a, const PreviewRequest& b);
    /// The bytes of the images of rendition that the document's render does not hold.
    [[nodiscard]] std::size_t kept_bytes(const Rendition& rendition) const;
    /// Computes the active preview again from the current document, after undo or redo.
    void restart_preview();
    void update_preview_busy();

    /// Whether a step may start; if not, logs and emits step_refused with what was refused.
    [[nodiscard]] bool may_start_step(QObject* owner, const QString& refused);
    void step_done(const QPointer<QObject>& owner, const Process& process,
                   const std::shared_ptr<const ParameterSet>& parameters,
                   const ComputeChoice& device, SelectionCombination combination, ImageSize before,
                   const QString& where, const QString& english_where, const QString& kept,
                   const QString& part,
                   const std::shared_ptr<std::optional<RenderedDocument>>& separate, bool settled,
                   ModelKept model, std::any findings, Outcome<RenderedDocument> outcome);
    /// Refuses with reason: logs it and emits step_refused.
    void refuse(QObject* owner, const QString& reason);
    /// Starts the move to the state at position, which reachable_states allows.
    void start_move(QObject* owner, std::size_t position);
    /// The words for the state at position: "the state after <step>" or the opened state.
    [[nodiscard]] QString state_text(std::size_t position) const;
    void move_done(const QPointer<QObject>& owner, std::size_t from, std::size_t to,
                   const QString& description, Outcome<RenderedDocument> outcome);
    /// How the document that adopt takes differs from the session's.
    enum class Adoption {
        /// It recorded one step after the current position, or continued or removed the last
        /// step of an editing run (ParameterEdit::continue_step).
        new_step,
        /// It went to another state of the history (undo, redo, move_to).
        move,
        /// It showed or hid layers, which is no step: the history is the same.
        in_place,
    };
    /// Makes the document and render that a step computed the session's.
    void adopt(RenderedDocument&& changed, Adoption adoption);
    /// After a stretch became the last step of the history: switches the display stretch off
    /// and remembers the state, if it is on (set_display_stretch_switch). Whether it did.
    bool end_display_stretch_for_stretch();
    /// After a move in the history: switches the display stretch as the state asks, on before
    /// the remembered stretch and off from it on. What it switched it to, or nothing if it
    /// left it as it was.
    std::optional<bool> follow_stretch_in_history();
    void remember_statistics(const Rendition& rendition);
    /// Tells the console, as a warning (render_fallback_text), that a render of the layers left
    /// the GPU device named device for the CPU (run_on_device), if fallback holds the reason:
    /// once in a failure episode, not at each render that fails again, such as each move of a
    /// control of an adjustment layer (a failure for another device or reason is told as well).
    /// An episode ends when worked is true, that is when a render of the layers for the image
    /// or its preview (after a change, a move in the history, a step, a new choice, or in a
    /// preview) computed an adjustment layer on the GPU device without failing; and when the
    /// choice in the Device menu changes (device_choice_changed). A render that computed no
    /// adjustment layer there, as one that took every composite from the render cache, or
    /// saving and exporting, leaves the episode as it is.
    void report_render_fallback(const QString& device, const std::optional<std::string>& fallback,
                                bool worked = false);
    /// Whether the last render of the document, asked for on the GPU device of the choice,
    /// computed an adjustment layer there without failing: what ends a failure episode
    /// (report_render_fallback).
    [[nodiscard]] static bool worked_on_device(const ComputeChoice& device,
                                               const std::optional<std::string>& fallback,
                                               const Document& rendered);
    /// Renders the layers again if the image shows a render asked for another variant than the
    /// device source gives now and the picture depends on it (device_choice_changed); nothing
    /// while a step runs.
    void follow_render_device();
    /// Whether every layer of document_ is shown or hidden, and has its mask on or off, as when
    /// the image was opened or last saved.
    [[nodiscard]] bool visibility_as_saved() const;
    void update_modified();
    [[nodiscard]] bool adjustment_pending() const;
    void prepare_snapshot(std::size_t index, std::function<void(RenderedDocument)> ready,
                          bool replace = true);
    void adopt_snapshot(RenderedDocument restored, bool keep_current = true);
    void activate_variant(RenderedDocument state, std::string id, const QString& name = {},
                          const QString& comment = {});
    static void replay_steps(Document& document, const ExecutionContext& context,
                             const std::vector<HistoryStep>& steps);
    // Detached histories share the document's storage budget, never its snapshot list.
    std::map<std::string, Document> variant_histories_;
    // A file-backed variant visited without editing can go back to on-demand loading.
    std::optional<std::uint64_t> restored_variant_revision_;
    void project_changed();
    QPointer<QObject> workflow_owner_;
    std::string workflow_process_;
    std::string workflow_id_;
    std::optional<Target> workflow_target_;
    void set_modified(bool modified);

    QString file_path_;
    std::optional<SaveOptions> last_save_;
    bool opened_compressed_ = false;
    bool opened_checksums_ = false;
    std::optional<std::string> saved_identity_;
    std::optional<std::string> saved_digest_;
    FileContents file_contents_ = FileContents::picture;
    std::size_t file_image_count_ = 1;
    UnreadParts file_unread_;
    /// What the last save lost for want of a place in its format, which is told once.
    std::optional<std::pair<FileFormat, std::vector<FormatLoss>>> told_losses_;
    QString file_written_;
    QString name_;
    bool name_chosen_ = false;
    ImageOrigin copied_from_;
    /// See history_copied; start_origin_ is then what the first state of the history was copied
    /// from (empty for a state that was opened), as copied_from_ is for a plain copy.
    bool history_copied_ = false;
    ImageOrigin start_origin_;
    /// Used by the GUI thread only; work on other threads gets copies.
    Document document_;
    /// The render of document_.
    Rendition image_;
    /// Statistics of renders of this document that are still held (by the history).
    std::vector<KnownStatistics> known_statistics_;
    /// Statistics of the renders of states of the history, by position, for states whose render
    /// is exact (render_is_exact): a state that the history restored has new images with the
    /// same samples, so its statistics need not be measured again.
    std::map<std::size_t, std::shared_ptr<const Statistics>> state_statistics_;
    /// The layers selected together in the states of the history, by position; a state in which
    /// only the active layer is selected has none (selected_layers).
    std::map<std::size_t, std::vector<LayerId>> selections_;
    /// The history position of the state that was opened or last saved; empty if a new step
    /// dropped that state from the history or a flat save omitted the layers.
    std::optional<std::size_t> saved_position_ = 0;
    /// The state whose picture the image's file holds, but not its steps, layers and other parts.
    std::optional<std::size_t> picture_position_;
    /// See closing_loss; at most one state per file.
    std::vector<FiledState> filed_states_;
    /// Whether each layer of the state at saved_position_ was visible, and had its mask on, when
    /// the image was opened or last saved.
    std::map<LayerId, LayerLook> saved_visibility_;
    /// See file_display_function; opened_visibility_ is whether each layer of the first state
    /// was visible, and had its mask on, when the image was opened (or copied).
    std::optional<DisplayFunction> file_display_function_;
    std::map<LayerId, LayerLook> opened_visibility_;
    /// See set_display_stretch_switch: the switch of the window's display stretch, and the
    /// state of the history that the stretch made which switched it off (the states from that
    /// position on hold the stretch), while the session still follows it.
    DisplayStretchSwitch display_stretch_;
    std::optional<std::size_t> stretch_position_;
    std::shared_ptr<GpuDevicePool> devices_;
    QThreadPool& pool_;
    Log& log_;
    CatalogueSource catalogue_source_;
    ImageSource image_source_;
    HeaderSource header_source_;
    DeviceSource device_source_;
    /// The warning of report_render_fallback in the current failure episode; empty outside one.
    QString reported_fallback_;
    /// The limit of the render cache at which report_render_cache last told the console.
    std::optional<std::size_t> reported_cache_limit_;
    /// Whether the render the image shows asked for the fast variants (on a GPU device with
    /// GpuAccuracy::fast), also if it then left the device for the CPU: asking again would only
    /// fail again.
    bool requested_fast_ = false;
    bool modified_ = false;

    QObject* preview_owner_ = nullptr;
    QMetaObject::Connection preview_owner_destroyed_;
    /// Counts preview requests, ends and changes of the document; a result is shown only if it
    /// belongs to the latest.
    std::uint64_t preview_generation_ = 0;
    /// The cancellation flag of the running preview computation; null if none runs.
    std::shared_ptr<std::atomic<bool>> preview_cancel_;
    /// The latest request of the active preview, computed again when the document changes.
    std::optional<PreviewRequest> preview_request_;
    /// Whether preview_request_ waits for the running computation to stop.
    bool preview_pending_ = false;
    Rendition preview_;
    // The full reference computation includes the history step on the preview's copy.
    std::shared_ptr<PreparedStep> prepared_;
    // Includes changes that leave pixels alone, e.g. comments, snapshots and workflows.
    std::uint64_t document_revision_ = 0;
    /// What the process of preview_ found (preview_findings).
    std::any preview_findings_;
    /// Whether the latest preview request failed or could not run, and why.
    bool preview_failed_ = false;
    QString preview_problem_;
    bool preview_busy_reported_ = false;
    /// The generation of the request whose exact result preview_ is; 0 for none.
    std::uint64_t exact_generation_ = 0;
    /// The result of the preview that ended last (end_preview), while it can still be right.
    std::optional<KeptPreview> kept_preview_;

    // The quick pass.
    /// Whether the latest request uses the quick pass.
    bool quick_pass_ = false;
    /// What the view shows, as it last said.
    std::optional<ViewArea> view_area_;
    /// The quick result shown: of the latest request, or of an earlier one until the latest's is
    /// there.
    std::shared_ptr<const QuickPreview> quick_;
    /// Full-resolution inputs of the displayed generation, independent of pending requests.
    struct QuickReadout {
        QuickSource source;
        PreviewRequest request;
        std::shared_ptr<const LayerMeasurements> measured;
    };
    std::optional<QuickReadout> quick_readout_;
    /// The cancellation flag of the running quick computation; null if none runs.
    std::shared_ptr<std::atomic<bool>> quick_cancel_;
    /// Whether a quick computation waits for the running one to stop.
    bool quick_pending_ = false;
    /// Counts the quick computations asked for; a result is shown only if it is the latest.
    std::uint64_t quick_count_ = 0;
    /// The grid of the latest quick computation asked for.
    QuickGrid quick_grid_;
    /// Whether the latest quick computation is of a process or layer that scales: on the blocks
    /// of the whole image, with the lengths scaled (QuickPlan::kind).
    bool quick_scaled_ = false;
    /// The largest reduction the latest quick computation that scales allows
    /// (QuickPlan::largest_reduction).
    double quick_largest_ = std::numeric_limits<double>::infinity();
    /// Whether the latest quick computation runs an adjustment layer with a kept measurement that
    /// the request can change (QuickPlan::approximate).
    bool quick_approximate_ = false;
    /// The kept measurements the adjustment layers of the reduced copy run with
    /// (QuickPlan::measured, LayerMeasurements), made once for each choice of them, so that the
    /// reduced copy, whose render cache holds composites computed with them, is kept as long as
    /// they stay; null where no layer runs with one.
    std::vector<std::pair<LayerId, std::uint64_t>> quick_measured_choice_;
    std::shared_ptr<const LayerMeasurements> quick_measured_;
    /// The reduced copy of the latest grid and source, kept while they stay.
    struct QuickDocument {
        QuickSource source;
        QuickGrid grid;
        /// The measurements its adjustment layers ran with (quick_measured_).
        std::shared_ptr<const LayerMeasurements> measured;
        /// Shares of the bright pixels for a pointwise adjustment (split_adjustment_blocks).
        std::shared_ptr<std::vector<float>> fractions;
        /// Changed only on the GUI thread: by take_composites after each request, whose work
        /// computed on a copy of it.
        std::shared_ptr<Document> document;
        /// Its images and its render cache.
        std::size_t bytes = 0;
    };
    std::optional<QuickDocument> quick_document_;
    /// The history storage of the small documents, which keep nothing of their histories.
    HistoryStorage quick_storage_;
    /// Waits for the parameters to rest before the exact pass starts.
    QTimer exact_timer_;
    std::chrono::milliseconds exact_delay_{150};
    bool exact_held_ = false;
    /// Whether the exact pass of the latest request waits for the delay or the hold.
    bool exact_waiting_ = false;
    /// The resolution of the quick pass.
    PreviewResolution preview_resolution_ = PreviewResolution::automatic;
    /// The time an exact pass may be expected to take to start on its own.
    std::chrono::milliseconds full_budget_{2000};
    /// Whether the exact pass of the latest request waits for compute_full_preview.
    bool full_waits_ = false;
    /// The time the last exact pass of a process took on this image, by the process's
    /// identifier (of the layer's process for an adjustment layer), the image's size and whether
    /// it acted on all layers (PreviewRequest::all_layers), which takes about as many times
    /// longer as there are pixel layers.
    struct ExactTime {
        std::string process;
        std::size_t width = 0;
        std::size_t height = 0;
        double seconds = 0.0;
        bool all_layers = false;

        /// Whether it is of the process on an image of that size, on all layers or one.
        [[nodiscard]] bool of(const std::string& identifier, std::size_t image_width,
                              std::size_t image_height, bool all) const noexcept {
            return process == identifier && width == image_width && height == image_height &&
                   all_layers == all;
        }
    };
    std::optional<ExactTime> exact_time_;
    /// The process and image size for which the exact pass was last asked for with
    /// compute_full_preview (the seconds are not used): full_preview_waits.
    std::optional<ExactTime> full_asked_;
    /// The seconds the latest quick result took, with its grid's pixels.
    double quick_seconds_ = 0.0;
    std::size_t quick_pixels_ = 0;

    /// What the processes of the adjustment layers measured in the renders of the document
    /// (Rendition::measurements of the renders the session adopted; never of a preview's), by
    /// layer, newest first: at most kept_measurements_per_layer for each, with different input
    /// keys, so that undo and redo, whose renders take the composites from the render cache and
    /// measure nothing, still find the measurement of the input they lead back to.
    struct KeptMeasurement {
        std::vector<std::uint64_t> input_key;
        std::any measurement;
        /// Counts the measurements kept, so that a choice of them can be told from another.
        std::uint64_t serial = 0;
    };
    static constexpr std::size_t kept_measurements_per_layer = 4;
    std::map<LayerId, std::vector<KeptMeasurement>> measurements_;
    std::uint64_t measurement_count_ = 0;
    /// Keeps the measurements of a render of the document and forgets those of layers it no
    /// longer has.
    void keep_measurements(const Rendition& rendition);
    /// The kept measurement of the adjustment layer of document_ that was made on its input as
    /// it is now and with which its process runs with these parameters
    /// (Process::runs_measured); null for none.
    [[nodiscard]] const KeptMeasurement* kept_measurement(LayerId layer, const Process& process,
                                                          const ParameterSet& parameters) const;
    /// The bytes the kept measurements are counted with in render_cache_memory: their keys and
    /// what they hold, which is a few numbers each (estimated as measurement_bytes).
    [[nodiscard]] std::size_t measurement_memory() const noexcept;
    static constexpr std::size_t measurement_bytes = 256;

    std::optional<Step> step_;
    std::uint64_t step_count_ = 0;
    std::chrono::milliseconds status_delay_{500};
};

/// The text of undo (back) or redo of the step with this description while it runs: what
/// restoring the state costs (StateInfo, from Document::state_info), when it reads the state
/// back from disk or recomputes it, in the words of history_jump_text.
[[nodiscard]] QString history_move_text(bool back, const QString& description,
                                        const StateInfo& state);

/// The text of a move of steps (more than one) back or forward to the state described by
/// target ("the state after Histogram Stretch") while it runs, with what restoring that state
/// costs (StateInfo, from Document::state_info): the bytes to read back from disk and the time
/// that the steps to recompute took when they ran. That time leaves out reading, checking and
/// rendering, so the text says what it is rather than promise a duration.
[[nodiscard]] QString history_jump_text(bool back, std::size_t steps, const QString& target,
                                        const StateInfo& state);

} // namespace starbench::app
