// SPDX-License-Identifier: GPL-3.0-or-later

// Document: layers, the active layer and the target rule, the selection, processes and replay.
// The history is in history.cpp, flattening and the render cache in render.cpp.

#include "document/document_implementation.h"
#include "document/mixing.h"
#include "document/pixel_metadata.h"
#include "image_with_metadata.h"
#include "process/parallel.h"
#include "processes/brightness.h"

#include <starbench/background_model_check.h>
#include <starbench/document.h>
#include <starbench/flux_scale.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

using detail::DocumentAccess;
using detail::DocumentState;

namespace {

/// Share of the progress of a process step taken by the process when the result is mixed with
/// the selection afterwards; mixing is a single fast pass.
constexpr double process_share = 0.9;

/// Share of the progress of a step taken by settling the parameters with the star catalogue or
/// other images (Process::settle), which asks the catalogue or reads the images and fits; the
/// step that follows is quick.
constexpr double settle_share = 0.9;

std::string in_quotes(std::string_view text) { return "'" + std::string(text) + "'"; }

std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

std::string size_text(std::size_t width, std::size_t height, std::size_t channels) {
    return std::to_string(width) + " x " + std::to_string(height) + " pixels with " +
           std::to_string(channels) + (channels == 1 ? " channel" : " channels");
}

std::string size_text(const Image& image) {
    return image.empty() ? std::string("empty")
                         : size_text(image.width(), image.height(), image.channels());
}

void check_keeps_size(const Process& process) {
    if (!process.declaration().keeps_size) {
        throw ProcessError(process.declaration().label +
                           ": this process changes the image size, so it acts on the whole image "
                           "and can neither be applied to a single layer or mask nor be an "
                           "adjustment layer.");
    }
}

void check_parameters(const Process& process, const ParameterSet& parameters) {
    if (const auto problem = process.check(parameters)) {
        throw ParameterError(*problem);
    }
}

/// The same for an adjustment layer of a document of this size, with the conditions on the size and
/// the channels: a layer that they refuse could not be rendered.
void check_layer_parameters(const Process& process, const ParameterSet& parameters,
                            const DocumentState& state) {
    if (const auto problem =
            process.check_for(parameters, ImageSize{state.width, state.height, state.channels})) {
        throw ParameterError(*problem);
    }
}

/// Whether a step of the process can be recomputed exactly: a repeatable process of the process
/// list that runs on the CPU (see starbench/history.h). A step computed on a device is not, with
/// the reference or the fast variant (GpuAccuracy::fast, for a preview or a step of a process
/// whose fast variant may be kept): its result is kept as it came out. Neither is a
/// step that had the star catalogue at hand: what the catalogue answers can change, and it may
/// not be reachable when the step would be computed again. Nor is a step that had other images
/// at hand (a process that reads them without settling them, ProcessDeclaration::settles_images),
/// which may have changed or been closed since. Nor is a step given what an earlier run measured
/// (ExecutionContext::measured): the step does not keep it, and computed again the process would
/// measure its input instead.
bool repeatable(const Process& process, const ExecutionContext& context) {
    const bool listed = find_process(process.declaration().identifier) == &process;
    return listed && !context.approximate && !detail::runs_on_device(process, context) &&
           process.declaration().repeatable && context.catalogue == nullptr && !context.images &&
           !context.measured.has_value();
}

/// Whether a step on one layer settles its parameters before it runs (Process::settle): what the
/// star catalogue's access gives, or other images, with a context that gives them and a process
/// that writes what it took from them into its parameters.
bool settles_first(const Process& process, const ParameterSet& parameters,
                   const ExecutionContext& context) {
    const ProcessDeclaration& declaration = process.declaration();
    return (context.catalogue != nullptr && declaration.settles_catalogue &&
            process.needs_catalogue(parameters)) ||
           (context.images && declaration.settles_images && process.needs_images(parameters));
}

/// Adjustment layers are computed again whenever the document is rendered, which only a
/// repeatable process can do, without the star catalogue and without other images (a process
/// that reads them can be one with parameters that read none where it says so,
/// ProcessDeclaration::layer_without_images).
void check_repeatable(const Process& process, const ParameterSet& parameters) {
    if (measures_selection(parameters)) {
        throw ProcessError("Gradient Removal: an adjustment layer cannot follow a changing "
                           "selection. Apply to the pixels or keep a correction layer.");
    }
    if (process.declaration().header_only) {
        throw ProcessError(process.declaration().label +
                           ": this process changes the header of the image, not its pixels, so "
                           "it cannot be an adjustment layer. Apply it to the image instead.");
    }
    if (process.declaration().every_layer) {
        throw ProcessError(process.declaration().label +
                           ": this process converts the pixels of every layer together with the "
                           "header of the image, so it cannot be an adjustment layer. Apply it "
                           "to the image instead.");
    }
    if (process.declaration().uses_catalogue) {
        throw ProcessError(process.declaration().label +
                           ": this process asks the star catalogue, which a layer computed at "
                           "every change cannot do, so it cannot be an adjustment layer. Apply "
                           "it to a layer instead.");
    }
    if (process.declaration().uses_images && process.declaration().layer_without_images) {
        if (process.needs_images(parameters)) {
            std::string named;
            for (const std::string& name : process.images_read(parameters)) {
                named += (named.empty() ? "" : ", ") + name;
            }
            throw ProcessError(process.declaration().label +
                               ": these settings read another image (" + named +
                               "), which a layer computed at every change cannot do (that image "
                               "may change or be closed), so they cannot be an adjustment layer. "
                               "Apply them to a layer instead.");
        }
    } else if (process.declaration().uses_images) {
        throw ProcessError(process.declaration().label +
                           ": this process reads another image, which a layer computed at every "
                           "change cannot do (that image may change or be closed), so it cannot "
                           "be an adjustment layer. Apply it to a layer instead.");
    }
    if (!process.declaration().repeatable) {
        throw ProcessError(process.declaration().label +
                           ": this process runs an external program, whose result can differ "
                           "from run to run, so it cannot be an adjustment layer. Apply it to a "
                           "layer instead.");
    }
}

/// Refuses a mask as the target of a process that acts on the pixels of every layer
/// (ProcessDeclaration::every_layer).
void check_not_a_mask(const Process& process, const Target& target) {
    if (target.part == TargetPart::mask) {
        throw DocumentError(process.declaration().label +
                            " acts on the pixels of every layer, not on a mask. Choose the "
                            "layer's pixels first.");
    }
}

/// The parameters with the files they, or the header of the image the process acts on, read
/// settled into them (ProcessDeclaration::settle_files), for a step or an adjustment layer, which
/// must give the same result whatever the files come to hold.
ParameterSet with_files_settled(const Process& process, const ParameterSet& parameters,
                                const ImageMetadata& metadata) {
    const auto& settle = process.declaration().settle_files;
    return settle ? settle(parameters, metadata) : parameters;
}

/// A process of the process list that the document uses for its own operations.
const Process& listed_process(std::string_view identifier) {
    const Process* process = find_process(identifier);
    if (process == nullptr) {
        throw std::logic_error("the process list lacks " + std::string(identifier));
    }
    return *process;
}

/// Parameters of pixel_math with the expression.
ParameterSet expression_parameters(const Process& pixel_math, const char* expression) {
    ParameterSet parameters = pixel_math.default_parameters();
    parameters.set("expression", std::string(expression));
    return parameters;
}

/// Checks the result of a step for the selection. Throws DocumentError.
void check_selection_result(const Image& result, const DocumentState& state,
                            const std::string& label) {
    if (result.channels() != 1 || result.width() != state.width ||
        result.height() != state.height) {
        throw DocumentError(label + " gave " + size_text(result) +
                            ", but a selection must be a single-channel image of the "
                            "document's size, " +
                            std::to_string(state.width) + " x " + std::to_string(state.height) +
                            " pixels.");
    }
    if (const auto problem = detail::sample_outside_unit_range(result)) {
        throw DocumentError(label +
                            " would give the selection a value outside 0 to 1: " + *problem +
                            ". A selection holds values from 0 to 1, and they are not clamped.");
    }
}

/// The words of a step that applied a process to the selection.
std::string selection_process_description(const Process& process, const ParameterSet& parameters) {
    const std::string& identifier = process.declaration().identifier;
    if (identifier == "gaussian_blur") {
        return "Feather the selection (radius " + number_text(parameters.real("radius")) + " px)";
    }
    if (identifier == "morphological_filter") {
        const std::string& operation = parameters.choice("operation");
        const std::string radius = number_text(parameters.real("radius"));
        if (operation == "dilate") {
            return "Grow the selection by " + radius + " px";
        }
        if (operation == "erode") {
            return "Shrink the selection by " + radius + " px";
        }
    }
    return process.declaration().label + " on the selection";
}

/// The words of a step that made the selection with a process.
std::string select_description(const std::string& label, SelectionCombination combination) {
    switch (combination) {
    case SelectionCombination::replace:
        break;
    case SelectionCombination::add:
        return "Add " + label + " to the selection";
    case SelectionCombination::subtract:
        return "Subtract " + label + " from the selection";
    case SelectionCombination::intersect:
        return "Intersect the selection with " + label;
    }
    return "Select with " + label;
}

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

std::size_t find_position(const DocumentState& state, LayerId id) {
    for (std::size_t i = 0; i < state.layers.size(); ++i) {
        if (state.layers[i]->id() == id) {
            return i;
        }
    }
    throw DocumentError("The document has no layer with identifier " +
                        std::to_string(static_cast<std::uint64_t>(id)) +
                        "; it may have been removed.");
}

void check_new_position(const DocumentState& state, std::size_t position) {
    if (position > state.layers.size()) {
        throw DocumentError("Position " + std::to_string(position) +
                            " is outside the stack: a new layer can go to positions 0 to " +
                            std::to_string(state.layers.size()) + ".");
    }
}

/// The name of the base of the clipped layer at position, in quotes, for a description.
std::string clipped_to(const detail::LayerStack& layers, std::size_t position) {
    const std::optional<std::size_t> base = detail::clip_base(layers, position);
    return base ? in_quotes(layers[*base]->name()) : std::string("the layer below");
}

} // namespace

bool detail::step_is_repeatable(const Process& process, const ExecutionContext& context) {
    return repeatable(process, context);
}

bool detail::runs_on_device(const Process& process, const ExecutionContext& context) {
    const ProcessDeclaration& declaration = process.declaration();
    const bool fast = context.gpu.accuracy == GpuAccuracy::fast && declaration.fast_gpu;
    return context.gpu.device != nullptr && (declaration.gpu.has_value() || fast);
}

bool detail::differs_on_device(const Process& process) {
    const ProcessDeclaration& declaration = process.declaration();
    return declaration.gpu.has_value() && declaration.gpu->tolerance > 0.0;
}

bool detail::fast_layers(const ExecutionContext& context) {
    return context.gpu.device != nullptr && context.gpu.accuracy == GpuAccuracy::fast;
}

bool detail::layer_runs_fast(const Process& process, const ExecutionContext& context) {
    const std::optional<FastGpuImplementation>& fast = process.declaration().fast_gpu;
    return fast_layers(context) && fast && fast->may_be_kept;
}

ExecutionContext detail::layer_context(const Process& process, const ExecutionContext& context) {
    ExecutionContext layer = context;
    if (!layer_runs_fast(process, context)) {
        layer.gpu.accuracy = GpuAccuracy::reference;
    }
    return layer;
}

// --- Implementation helpers ---

std::size_t Document::Implementation::position_of(LayerId id) const {
    return find_position(current(), id);
}

const Layer& Document::Implementation::layer(LayerId id) const {
    return *current().layers[position_of(id)];
}

std::shared_ptr<Layer> Document::Implementation::changed_copy(const Layer& layer) {
    auto copy = std::make_shared<Layer>(layer);
    DocumentAccess::set_revision(*copy, next_revision++);
    return copy;
}

std::shared_ptr<Layer> Document::Implementation::visibility_copy(const Layer& layer,
                                                                 detail::Look look) {
    auto copy = std::make_shared<Layer>(layer);
    DocumentAccess::set_revision_only(*copy, next_revision++);
    DocumentAccess::set_visible(*copy, look.visible);
    DocumentAccess::set_mask_enabled(*copy, look.mask_enabled);
    return copy;
}

DocumentState Document::Implementation::with_layer(std::size_t at,
                                                   std::shared_ptr<const Layer> layer) const {
    DocumentState state = current();
    state.layers[at] = std::move(layer);
    return state;
}

void Document::Implementation::check_weights(const Image& image, const std::string& what) const {
    const std::size_t width = current().width;
    const std::size_t height = current().height;
    if (image.channels() != 1 || image.width() != width || image.height() != height) {
        throw DocumentError(what + " is " + size_text(image) +
                            ", but it must be a single-channel image of the document's size, " +
                            std::to_string(width) + " x " + std::to_string(height) + " pixels.");
    }
    if (const auto problem = detail::sample_outside_unit_range(image)) {
        throw DocumentError(what + " must hold values from 0 to 1, but " + *problem +
                            ". Values outside 0 to 1 are not clamped.");
    }
}

std::string Document::Implementation::layer_label(const Layer& layer) const {
    return in_quotes(layer.name());
}

// --- Steps ---

namespace {

/// The header after a step that puts the process between the pixels and what the document
/// shows without running it on the header (an adjustment layer added or changed, a layer made
/// by a process): without the flux calibration where the process does not keep what a sample
/// unit stands for with these parameters (ProcessDeclaration::keeps_flux_scale,
/// changes_flux_scale_with), otherwise the same header.
std::shared_ptr<const ImageMetadata>
without_stale_flux_scale(std::shared_ptr<const ImageMetadata> metadata,
                         const ProcessDeclaration& declaration, const ParameterSet& parameters) {
    if (!metadata || !holds_flux_scale(*metadata)) {
        return metadata;
    }
    ImageMetadata changed = *metadata;
    if (!remove_stale_flux_scale(changed, declaration, parameters)) {
        return metadata;
    }
    return std::make_shared<const ImageMetadata>(std::move(changed));
}

} // namespace

Image detail::compute_step(const Image& original, const ImageMetadata* metadata,
                           const Image* selection, bool selection_inverted, const Process& process,
                           const ParameterSet& parameters, const ExecutionContext& context,
                           Image* model) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    // The process only reads the original, which stays for undo, so no copy is made. It sees the
    // metadata of the step, not those of the image.
    const ImageWithMetadata input(original, metadata != nullptr ? *metadata : ImageMetadata{});
    const bool sampling = measures_selection(parameters);
    const bool mixing = selection != nullptr && !sampling;
    ExecutionContext process_context = mixing ? context.part(0.0, process_share) : context;
    if (sampling) {
        process_context.measurement_selection = selection;
        process_context.measurement_inverted = selection_inverted;
    }
    Image work = model != nullptr ? process.result_keeping_model(input.image(), parameters,
                                                                 process_context, *model)
                                  : process.result_for(input.image(), parameters, process_context);
    if (mixing) {
        mix_images(original.samples().data(), work.samples().data(), work.samples().data(),
                   work.plane_size(), work.channels(),
                   MixWeights{.factor = 1.0,
                              .values = selection->samples().data(),
                              .inverted = selection_inverted},
                   context.part(process_share, 1.0));
    }
    return work;
}

// --- Construction ---

Document::Document(Image image, const HistoryStorage& storage)
    : implementation_(std::make_unique<Implementation>()) {
    if (image.empty()) {
        throw DocumentError("A document cannot be made from an empty image.");
    }
    Implementation& self = *implementation_;
    self.store = detail::HistoryAccess::store(storage);

    DocumentState state;
    state.width = image.width();
    state.height = image.height();
    state.channels = image.channels();
    state.metadata = std::make_shared<const ImageMetadata>(std::move(image.metadata()));
    image.metadata() = {};

    const auto layer = DocumentAccess::new_layer();
    const LayerId id{self.next_layer_id++};
    DocumentAccess::set_id(*layer, id);
    DocumentAccess::set_revision(*layer, self.next_revision++);
    DocumentAccess::set_name(*layer, std::string(default_layer_name));
    DocumentAccess::set_kind(*layer, LayerKind::pixel);
    DocumentAccess::set_pixels(*layer, std::make_shared<const Image>(std::move(image)));
    state.layers.push_back(layer);
    state.active = id;
    self.start(std::move(state));
}

Document Document::assemble(DocumentContents contents, const HistoryStorage& storage) {
    if (contents.width == 0 || contents.height == 0 || contents.channels == 0) {
        throw DocumentError("A document cannot be made with a size of " +
                            size_text(contents.width, contents.height, contents.channels) + ".");
    }
    auto implementation = std::make_unique<Implementation>();
    Implementation& self = *implementation;
    self.store = detail::HistoryAccess::store(storage);
    DocumentState state;
    state.width = contents.width;
    state.height = contents.height;
    state.channels = contents.channels;
    state.metadata = std::make_shared<const ImageMetadata>(std::move(contents.metadata));
    // check_weights reads the size of the current state.
    self.current_state.width = contents.width;
    self.current_state.height = contents.height;

    std::uint64_t largest = 0;
    std::size_t pixel_layers = 0;
    for (LayerContents& entry : contents.layers) {
        const auto number = static_cast<std::uint64_t>(entry.id);
        const std::string label = in_quotes(entry.name);
        if (number == 0) {
            throw DocumentError("The layer " + label + " has the identifier 0.");
        }
        if (number > largest_layer_id) {
            throw DocumentError("The layer " + label + " has the identifier " +
                                std::to_string(number) + ", above the largest a document takes, " +
                                std::to_string(largest_layer_id) + ".");
        }
        for (const auto& made : state.layers) {
            if (made->id() == entry.id) {
                throw DocumentError("The layers " + in_quotes(made->name()) + " and " + label +
                                    " have the same identifier " + std::to_string(number) + ".");
            }
        }
        largest = std::max(largest, number);
        if (!(entry.opacity >= 0.0 && entry.opacity <= 1.0)) {
            throw DocumentError("The opacity of the layer " + label + " is not from 0 to 1.");
        }
        if (blend_mode_identifier(entry.blend_mode).empty()) {
            throw DocumentError("The layer " + label + " has no known blend mode.");
        }
        const auto layer = DocumentAccess::new_layer();
        DocumentAccess::set_id(*layer, entry.id);
        DocumentAccess::set_revision(*layer, self.next_revision++);
        DocumentAccess::set_kind(*layer, entry.kind);
        DocumentAccess::set_parent(*layer, entry.parent);
        DocumentAccess::set_visible(*layer, entry.visible);
        DocumentAccess::set_opacity(*layer, entry.opacity);
        DocumentAccess::set_blend_mode(*layer, entry.blend_mode);
        DocumentAccess::set_clipped(*layer, entry.clipped);
        switch (entry.kind) {
        case LayerKind::pixel:
            if (!entry.pixels || entry.pixels->width() != contents.width ||
                entry.pixels->height() != contents.height ||
                entry.pixels->channels() != contents.channels) {
                throw DocumentError(
                    "The pixels of the layer " + label + " are " +
                    (entry.pixels ? size_text(*entry.pixels) : std::string("missing")) +
                    ", but a pixel layer has the document's size, " +
                    size_text(contents.width, contents.height, contents.channels) + ".");
            }
            if (entry.process != nullptr) {
                throw DocumentError("The pixel layer " + label + " has a process.");
            }
            DocumentAccess::set_pixels(*layer, std::move(entry.pixels));
            ++pixel_layers;
            break;
        case LayerKind::adjustment: {
            if (entry.process == nullptr || !entry.parameters ||
                entry.parameters->declaration().identifier !=
                    entry.process->declaration().identifier ||
                entry.pixels) {
                throw DocumentError("The adjustment layer " + label +
                                    " has no process with parameters, or pixels of its own.");
            }
            const Process& process = *entry.process;
            check_keeps_size(process);
            check_repeatable(process, *entry.parameters);
            if (process.declaration().makes_selection) {
                throw ProcessError(process.declaration().label +
                                   ": this process makes a selection, so it cannot be an "
                                   "adjustment layer.");
            }
            check_parameters(process, *entry.parameters);
            DocumentAccess::set_process(*layer, &process, std::move(*entry.parameters));
            break;
        }
        case LayerKind::group:
            if (entry.pixels || entry.process != nullptr || entry.clipped ||
                entry.blend_mode != BlendMode::normal) {
                throw DocumentError("The group " + label +
                                    " has pixels, a process, a blend mode or clipping, which a "
                                    "group cannot have.");
            }
            break;
        }
        if (entry.mask) {
            self.check_weights(*entry.mask, "The mask of the layer " + label);
            DocumentAccess::set_mask(*layer, std::move(entry.mask));
        }
        DocumentAccess::set_mask_enabled(*layer, entry.mask_enabled);
        DocumentAccess::set_name(*layer, std::move(entry.name));
        state.layers.push_back(layer);
    }
    if (pixel_layers == 0) {
        throw DocumentError("A document needs at least one pixel layer.");
    }
    // Every layer lies in a group above it, inside the group's block; every clipped layer has a
    // base.
    const detail::LayerStack& layers = state.layers;
    for (std::size_t position = 0; position < layers.size(); ++position) {
        const Layer& layer = *layers[position];
        if (layer.parent() != LayerId{}) {
            const auto group = std::find_if(layers.begin(), layers.end(), [&](const auto& entry) {
                return entry->id() == layer.parent();
            });
            const auto at = static_cast<std::size_t>(group - layers.begin());
            if (group == layers.end() || (*group)->kind() != LayerKind::group || at <= position ||
                detail::block_start(layers, at) > position) {
                throw DocumentError("The layer " + in_quotes(layer.name()) +
                                    " is not directly below the group it is in.");
            }
        }
        if (layer.clipped() && !detail::clip_base(layers, position)) {
            throw DocumentError("The layer " + in_quotes(layer.name()) +
                                " is clipped, but has no pixel or adjustment layer below it in "
                                "its group to clip to.");
        }
    }
    const auto active = std::find_if(layers.begin(), layers.end(), [&](const auto& entry) {
        return entry->id() == contents.active;
    });
    if (active == layers.end()) {
        throw DocumentError("The active layer is not among the layers.");
    }
    if (contents.mask_selected && !(*active)->mask()) {
        throw DocumentError("The mask of the active layer is chosen, but it has none.");
    }
    state.active = contents.active;
    state.mask_selected = contents.mask_selected;
    if (contents.selection) {
        self.check_weights(*contents.selection, "The selection");
        state.selection = DocumentAccess::make_selection(
            std::move(contents.selection), contents.selection_inverted, contents.selection_enabled);
    }
    self.next_layer_id = largest + 1;
    self.start(std::move(state));
    return Document(std::move(implementation));
}

Document::Document(const Document& other)
    : implementation_(std::make_unique<Implementation>(other.implementation())) {}

Document& Document::operator=(const Document& other) {
    if (this != &other) {
        implementation_ = std::make_unique<Implementation>(other.implementation());
    }
    return *this;
}

Document::Document(std::unique_ptr<Implementation> implementation) noexcept
    : implementation_(std::move(implementation)) {}

Document::Document(Document&& other) noexcept = default;
Document& Document::operator=(Document&& other) noexcept = default;
Document::~Document() = default;

Document::Implementation& Document::implementation() {
    if (!implementation_) {
        throw std::logic_error("the document was moved from");
    }
    return *implementation_;
}

const Document::Implementation& Document::implementation() const {
    if (!implementation_) {
        throw std::logic_error("the document was moved from");
    }
    return *implementation_;
}

std::size_t Document::width() const { return implementation().current().width; }
std::size_t Document::height() const { return implementation().current().height; }
std::size_t Document::channels() const { return implementation().current().channels; }

const ImageMetadata& Document::metadata() const { return *implementation().current().metadata; }

void Document::set_metadata(ImageMetadata metadata, std::string description) {
    Implementation& self = implementation();
    if (metadata == *self.current().metadata) {
        return;
    }
    DocumentState state = self.current();
    state.metadata = std::make_shared<const ImageMetadata>(std::move(metadata));
    self.record(std::move(state), HistoryStep{.kind = StepKind::set_metadata,
                                              .description = std::move(description),
                                              .target = std::nullopt,
                                              .process = std::nullopt,
                                              .replayable = false});
}

// --- Layers ---

std::size_t Document::layer_count() const { return implementation().current().layers.size(); }

bool Document::layer_takes_part(std::size_t position) const {
    static_cast<void>(layer_at(position));
    return detail::takes_part(implementation().current().layers, position);
}

const Layer& Document::layer_at(std::size_t position) const {
    const auto& layers = implementation().current().layers;
    if (position >= layers.size()) {
        throw DocumentError("There is no layer at position " + std::to_string(position) +
                            "; the document has " + std::to_string(layers.size()) +
                            (layers.size() == 1 ? " layer." : " layers."));
    }
    return *layers[position];
}

const Layer& Document::layer(LayerId id) const { return implementation().layer(id); }

std::size_t Document::position_of(LayerId id) const { return implementation().position_of(id); }

bool Document::contains(LayerId id) const {
    for (const auto& layer : implementation().current().layers) {
        if (layer->id() == id) {
            return true;
        }
    }
    return false;
}

std::vector<LayerId> Document::layer_ids() const {
    std::vector<LayerId> ids;
    for (const auto& layer : implementation().current().layers) {
        ids.push_back(layer->id());
    }
    return ids;
}

LayerId Document::add_pixel_layer(Image pixels, std::string name, std::size_t position) {
    return add_pixel_layer(std::move(pixels), std::move(name), position, NewPixelLayer{});
}

LayerId Document::add_pixel_layer(Image pixels, std::string name, std::size_t position,
                                  const NewPixelLayer& settings) {
    return implementation().add_pixel_layer(std::move(pixels), nullptr, std::move(name), position,
                                            settings, {});
}

LayerId Document::Implementation::add_pixel_layer(Image pixels, std::shared_ptr<const Image> mask,
                                                  std::string name, std::size_t position,
                                                  const NewPixelLayer& settings,
                                                  const std::string& details) {
    const std::string_view mode_name = blend_mode_name(settings.blend_mode);
    if (mode_name.empty()) {
        throw DocumentError("There is no blend mode with the number " +
                            std::to_string(static_cast<int>(settings.blend_mode)) + ".");
    }
    if (!(settings.opacity >= 0.0 && settings.opacity <= 1.0)) {
        throw DocumentError("The opacity must be a number from 0 to 1, not " +
                            number_text(settings.opacity) + ".");
    }
    const DocumentState& state_before = current();
    if (pixels.width() != state_before.width || pixels.height() != state_before.height ||
        pixels.channels() != state_before.channels) {
        throw DocumentError(
            "The image for the layer " + in_quotes(name) + " is " + size_text(pixels) +
            ", but a pixel layer must have the document's " + "size, " +
            size_text(state_before.width, state_before.height, state_before.channels) + ".");
    }
    check_new_position(state_before, position);
    if (settings.clipped) {
        if (const auto problem = clip_problem(position, true, name)) {
            throw DocumentError(*problem);
        }
    }
    pixels.metadata() = {};

    const LayerId id{next_layer_id};
    const auto layer = DocumentAccess::new_layer();
    DocumentAccess::set_id(*layer, id);
    DocumentAccess::set_revision(*layer, next_revision++);
    DocumentAccess::set_kind(*layer, LayerKind::pixel);
    DocumentAccess::set_parent(*layer, position == 0 ? LayerId{}
                                                     : state_before.layers[position - 1]->parent());
    DocumentAccess::set_pixels(*layer, std::make_shared<const Image>(std::move(pixels)));
    DocumentAccess::set_mask(*layer, std::move(mask));
    DocumentAccess::set_blend_mode(*layer, settings.blend_mode);
    DocumentAccess::set_opacity(*layer, settings.opacity);
    DocumentAccess::set_clipped(*layer, settings.clipped);
    std::string description = "Add the pixel layer " + in_quotes(name);
    if (!settings.source.empty()) {
        description += " from " + in_quotes(settings.source);
    }
    description += details;
    if (settings.blend_mode != BlendMode::normal) {
        description += ", blend mode " + std::string(mode_name);
    }
    if (settings.opacity != 1.0) {
        description += ", opacity " + number_text(settings.opacity);
    }
    DocumentAccess::set_name(*layer, std::move(name));

    DocumentState state = current();
    state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(position), layer);
    if (settings.clipped) {
        description += ", clipped to " + clipped_to(state.layers, position);
    }
    state.active = id;
    state.mask_selected = false;
    record(std::move(state), HistoryStep{.kind = StepKind::add_layer,
                                         .description = std::move(description),
                                         .target = Target{id, TargetPart::pixels},
                                         .process = std::nullopt,
                                         .replayable = false});
    ++next_layer_id;
    return id;
}

PixelOffset centred_placement(std::size_t width, std::size_t height, std::size_t document_width,
                              std::size_t document_height) noexcept {
    // floor(d / 2) of a difference d of either sign: halving rounds towards zero, which for a
    // negative odd d is half a pixel too far right (down), so one more is taken off then.
    const auto centred = [](std::size_t size, std::size_t document_size) {
        const auto difference =
            static_cast<std::int64_t>(document_size) - static_cast<std::int64_t>(size);
        return difference / 2 - (difference < 0 && difference % 2 != 0 ? 1 : 0);
    };
    return PixelOffset{.x = centred(width, document_width), .y = centred(height, document_height)};
}

LayerId Document::add_image_layer(const Image& image, std::string name, std::size_t position,
                                  const NewPixelLayer& settings, const ExecutionContext& context) {
    Implementation& self = implementation();
    const DocumentState& state = self.current();
    if (image.empty()) {
        throw DocumentError("The image for the layer " + in_quotes(name) +
                            " is empty: it has no pixels to take.");
    }
    const bool to_grey = state.channels == 1 && image.channels() == 3;
    if (image.channels() != state.channels && image.channels() != 1 && !to_grey) {
        throw DocumentError("The image for the layer " + in_quotes(name) + " has " +
                            std::to_string(image.channels()) + " channels and the document " +
                            std::to_string(state.channels) +
                            "; a layer takes an image with the document's channels, a grey one, "
                            "or a colour one into a grey document.");
    }
    check_new_position(state, position);
    // The plane of the image that goes into each channel of the layer: its own, its only one,
    // or its luminance.
    std::vector<float> luminance;
    if (to_grey) {
        luminance = detail::brightness_plane(image, context);
    }
    const auto source_plane = [&](std::size_t channel) -> std::span<const float> {
        if (to_grey) {
            return luminance;
        }
        return image.plane(image.channels() == 1 ? 0 : channel);
    };

    const PixelOffset offset =
        centred_placement(image.width(), image.height(), state.width, state.height);
    // The rectangle of the document the image covers, and where it starts in the image.
    const auto span_of = [](std::int64_t start, std::size_t size, std::size_t document_size) {
        const std::int64_t first = std::max<std::int64_t>(start, 0);
        const std::int64_t end = std::min(start + static_cast<std::int64_t>(size),
                                          static_cast<std::int64_t>(document_size));
        return std::pair{static_cast<std::size_t>(first), static_cast<std::size_t>(end)};
    };
    const auto [left, right] = span_of(offset.x, image.width(), state.width);
    const auto [top, bottom] = span_of(offset.y, image.height(), state.height);
    const bool covers = left == 0 && top == 0 && right == state.width && bottom == state.height;
    // Samples outside what the image covers stay 0.
    Image pixels = covers ? Image::uninitialized(state.width, state.height, state.channels)
                          : Image(state.width, state.height, state.channels);
    const std::size_t columns = right - left;
    const auto from_x = static_cast<std::size_t>(static_cast<std::int64_t>(left) - offset.x);
    constexpr std::size_t rows_per_block = 64;
    for (std::size_t channel = 0; channel < state.channels; ++channel) {
        const std::span<const float> from = source_plane(channel);
        const std::span<float> to = pixels.plane(channel);
        detail::parallel_for(
            bottom - top, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t row = top + begin; row < top + end; ++row) {
                    const auto from_y =
                        static_cast<std::size_t>(static_cast<std::int64_t>(row) - offset.y);
                    const auto source = from.subspan(from_y * image.width() + from_x, columns);
                    std::copy(source.begin(), source.end(),
                              to.begin() + static_cast<std::ptrdiff_t>(row * state.width + left));
                }
            });
    }
    std::shared_ptr<const Image> mask;
    if (!covers && position > 0) {
        Image coverage(state.width, state.height, 1);
        const std::span<float> weights = coverage.plane(0);
        for (std::size_t row = top; row < bottom; ++row) {
            std::fill_n(weights.begin() + static_cast<std::ptrdiff_t>(row * state.width + left),
                        columns, 1.0F);
        }
        mask = std::make_shared<const Image>(std::move(coverage));
    }
    std::string details;
    if (image.width() != state.width || image.height() != state.height) {
        details += ", " + std::to_string(image.width()) + " x " + std::to_string(image.height()) +
                   " pixels placed centred with its top-left pixel at (" +
                   std::to_string(offset.x) + ", " + std::to_string(offset.y) + ")";
    }
    if (to_grey) {
        details += ", as grey by its luminance";
    }
    return self.add_pixel_layer(std::move(pixels), std::move(mask), std::move(name), position,
                                settings, details);
}

namespace {

/// The weights of a selection as a layer mask. A selection already holds validated, immutable
/// weights: they are shared with the previous history state unless inversion needs new samples.
std::shared_ptr<const Image> mask_of(const Selection& selection) {
    return selection.inverted() ? std::make_shared<const Image>(selection.weights())
                                : selection.image();
}

} // namespace

LayerId Document::add_adjustment_layer(const Process& process, ParameterSet parameters,
                                       std::string name, std::size_t position, bool clipped,
                                       bool mask_from_selection) {
    Implementation& self = implementation();
    check_keeps_size(process);
    check_repeatable(process, parameters);
    if (process.declaration().makes_selection) {
        throw ProcessError(process.declaration().label +
                           ": this process makes a selection, so it cannot be an adjustment "
                           "layer.");
    }
    check_layer_parameters(process, parameters, self.current());
    parameters = with_files_settled(process, parameters, metadata());
    check_new_position(self.current(), position);
    if (clipped) {
        if (const auto problem = self.clip_problem(position, true, name)) {
            throw DocumentError(*problem);
        }
    }

    const LayerId id{self.next_layer_id};
    const auto layer = DocumentAccess::new_layer();
    DocumentAccess::set_id(*layer, id);
    DocumentAccess::set_revision(*layer, self.next_revision++);
    DocumentAccess::set_kind(*layer, LayerKind::adjustment);
    DocumentAccess::set_parent(
        *layer, position == 0 ? LayerId{} : self.current().layers[position - 1]->parent());
    DocumentAccess::set_process(*layer, &process, std::move(parameters));
    DocumentAccess::set_clipped(*layer, clipped);
    std::string description = "Add the adjustment layer " + in_quotes(name) + " (" +
                              process.source_declaration().label + ")";
    DocumentAccess::set_name(*layer, std::move(name));

    DocumentState state = self.current();
    state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(position), layer);
    if (clipped) {
        description += ", clipped to " + clipped_to(state.layers, position);
    }
    if (mask_from_selection && state.selection && state.selection->enabled()) {
        DocumentAccess::set_mask_on(*layer, mask_of(*state.selection));
        state.selection.reset();
        description += ", with the selection as its mask";
    }
    state.active = id;
    state.mask_selected = false;
    // What the document shows now runs through the process: a flux calibration it does not
    // keep goes with the step, and undo brings it back.
    state.metadata = without_stale_flux_scale(std::move(state.metadata), process.declaration(),
                                              *layer->parameters());
    self.record(std::move(state), HistoryStep{.kind = StepKind::add_layer,
                                              .description = std::move(description),
                                              .target = Target{id, TargetPart::pixels},
                                              .process = std::nullopt,
                                              .replayable = false});
    ++self.next_layer_id;
    return id;
}

void Document::remove_layer(LayerId id) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const auto& layers = self.current().layers;
    const Layer& layer = *layers[position];
    // A group goes with everything in it.
    const std::size_t start = detail::block_start(layers, position);
    std::size_t pixel_layers = 0;
    std::size_t removed_pixel_layers = 0;
    bool removes_active = false;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const bool pixel = layers[i]->kind() == LayerKind::pixel;
        const bool removed = i >= start && i <= position;
        pixel_layers += pixel ? 1U : 0U;
        removed_pixel_layers += pixel && removed ? 1U : 0U;
        removes_active = removes_active || (removed && layers[i]->id() == self.current().active);
    }
    if (removed_pixel_layers > 0 && removed_pixel_layers == pixel_layers) {
        if (layer.kind() == LayerKind::pixel) {
            throw DocumentError(self.layer_label(layer) +
                                " is the only pixel layer, and a document needs at least one. "
                                "Add another pixel layer before removing this one.");
        }
        throw DocumentError("The group " + self.layer_label(layer) +
                            " holds every pixel layer of the document, and a document needs at "
                            "least one. Move a pixel layer out of it, or add one, before removing "
                            "the group.");
    }
    std::string description = "Remove " + self.named(layer);

    DocumentState state = self.current();
    state.layers.erase(state.layers.begin() + static_cast<std::ptrdiff_t>(start),
                       state.layers.begin() + static_cast<std::ptrdiff_t>(position) + 1);
    if (removes_active) {
        state.active = state.layers[start > 0 ? start - 1 : 0]->id();
        state.mask_selected = false;
    }
    self.record(std::move(state), HistoryStep{.kind = StepKind::remove_layer,
                                              .description = std::move(description),
                                              .target = Target{id, TargetPart::pixels},
                                              .process = std::nullopt,
                                              .replayable = false});
}

LayerId Document::duplicate_layer(LayerId id) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const auto& layers = self.current().layers;
    const Layer& original = *layers[position];
    const std::size_t unit_end = detail::unit_end(layers, position);
    if (unit_end > position) {
        // A base is copied with the layers clipped to it, and the copies go above the unit, so
        // that the original keeps its clipped layers and the copies clip to the base's copy.
        std::vector<std::shared_ptr<const Layer>> copies;
        for (std::size_t i = position; i <= unit_end; ++i) {
            const auto copy = self.changed_copy(*layers[i]);
            DocumentAccess::set_id(*copy, LayerId{self.next_layer_id + (i - position)});
            if (i == position) {
                DocumentAccess::set_name(*copy, original.name() + " copy");
            }
            copies.push_back(copy);
        }
        const LayerId copy_id = copies.front()->id();
        std::string description =
            "Duplicate " + self.named(original) + " and the layers clipped to it";
        DocumentState state = self.current();
        state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(unit_end) + 1,
                            copies.begin(), copies.end());
        state.active = copy_id;
        state.mask_selected = false;
        self.record(std::move(state), HistoryStep{.kind = StepKind::duplicate_layer,
                                                  .description = std::move(description),
                                                  .target = Target{copy_id, TargetPart::pixels},
                                                  .process = std::nullopt,
                                                  .replayable = false});
        self.next_layer_id += copies.size();
        return copy_id;
    }
    // A group is copied with everything in it; the copies of groups hold the copies of their
    // layers.
    const std::size_t start = detail::block_start(layers, position);
    // A group's entry lies above its layers, so the ids of the copies are known first.
    const auto copy_id_of = [&](LayerId original_id) -> std::optional<LayerId> {
        for (std::size_t i = start; i <= position; ++i) {
            if (layers[i]->id() == original_id) {
                return LayerId{self.next_layer_id + (i - start)};
            }
        }
        return std::nullopt;
    };
    std::vector<std::shared_ptr<const Layer>> copies;
    for (std::size_t i = start; i <= position; ++i) {
        const Layer& entry = *layers[i];
        const auto copy = self.changed_copy(entry);
        DocumentAccess::set_id(*copy, LayerId{self.next_layer_id + (i - start)});
        if (i == position) {
            DocumentAccess::set_name(*copy, entry.name() + " copy");
        } else if (const std::optional<LayerId> parent = copy_id_of(entry.parent())) {
            DocumentAccess::set_parent(*copy, *parent);
        }
        copies.push_back(copy);
    }
    const LayerId copy_id = copies.back()->id();
    std::string description = "Duplicate " + self.named(original);

    DocumentState state = self.current();
    state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(position) + 1,
                        copies.begin(), copies.end());
    state.active = copy_id;
    state.mask_selected = false;
    self.record(std::move(state), HistoryStep{.kind = StepKind::duplicate_layer,
                                              .description = std::move(description),
                                              .target = Target{copy_id, TargetPart::pixels},
                                              .process = std::nullopt,
                                              .replayable = false});
    self.next_layer_id += copies.size();
    return copy_id;
}

void Document::rename_layer(LayerId id, std::string name) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *self.current().layers[position];
    if (layer.name() == name) {
        return;
    }
    std::string description = "Rename " + self.named(layer) + " to " + in_quotes(name);
    // History distinguishes the two names, but all composites are still valid.
    auto copy = std::make_shared<Layer>(layer);
    DocumentAccess::set_revision_only(*copy, self.next_revision++);
    DocumentAccess::set_name(*copy, std::move(name));
    self.record(self.with_layer(position, copy),
                HistoryStep{.kind = StepKind::rename_layer,
                            .description = std::move(description),
                            .target = Target{id, TargetPart::pixels},
                            .process = std::nullopt,
                            .replayable = false});
}

void Document::set_layer_visible(LayerId id, bool visible) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *self.current().layers[position];
    if (layer.visible() == visible) {
        return;
    }
    // Not a step (see the top of document.h): the current state changes in place, and so do
    // the stored states that hold the layer, since undo and redo leave visibility as it is. The
    // copy has a new revision but keeps its content revision, by which the render cache finds
    // the composites the layer had when it was shown before.
    detail::Look look = detail::look_of(layer);
    look.visible = visible;
    self.change_visibility(self.with_layer(position, self.visibility_copy(layer, look)));
}

void Document::set_layer_mask_enabled(LayerId id, bool enabled) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *self.current().layers[position];
    if (!layer.mask()) {
        throw DocumentError((layer.kind() == LayerKind::group ? "The group " : "The layer ") +
                            self.layer_label(layer) + " has no mask to switch " +
                            (enabled ? "on." : "off."));
    }
    if (layer.mask_enabled() == enabled) {
        return;
    }
    // Not a step, by the same means as set_layer_visible: the current state and the stored
    // states that hold the layer change in place, and the copy keeps its content revision; the
    // render cache tells the composites with and without the mask apart by a mark in their key.
    detail::Look look = detail::look_of(layer);
    look.mask_enabled = enabled;
    self.change_visibility(self.with_layer(position, self.visibility_copy(layer, look)));
}

void Document::set_layer_opacity(LayerId id, double opacity) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    if (!(opacity >= 0.0 && opacity <= 1.0)) {
        throw DocumentError("The opacity must be a number from 0 to 1, not " +
                            number_text(opacity) + ".");
    }
    const Layer& layer = *self.current().layers[position];
    if (layer.opacity() == opacity) {
        return;
    }
    std::string description =
        "Set the opacity of " + self.named(layer) + " to " + number_text(opacity);
    const auto copy = self.changed_copy(layer);
    DocumentAccess::set_opacity(*copy, opacity);
    self.record(self.with_layer(position, copy),
                HistoryStep{.kind = StepKind::set_opacity,
                            .description = std::move(description),
                            .target = Target{id, TargetPart::pixels},
                            .process = std::nullopt,
                            .replayable = false});
}

void Document::set_layer_blend_mode(LayerId id, BlendMode mode) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const std::string_view name = blend_mode_name(mode);
    if (name.empty()) {
        throw DocumentError("There is no blend mode with the number " +
                            std::to_string(static_cast<int>(mode)) + ".");
    }
    const Layer& layer = *self.current().layers[position];
    if (layer.blend_mode() == mode) {
        return;
    }
    if (layer.kind() == LayerKind::group) {
        throw DocumentError("The group " + self.layer_label(layer) +
                            " has no blend mode of its own: the layers in it blend with what lies "
                            "below the group. Set the blend mode of a layer in it instead.");
    }
    std::string description =
        "Set the blend mode of the layer " + self.layer_label(layer) + " to " + std::string(name);
    const auto copy = self.changed_copy(layer);
    DocumentAccess::set_blend_mode(*copy, mode);
    self.record(self.with_layer(position, copy),
                HistoryStep{.kind = StepKind::set_blend_mode,
                            .description = std::move(description),
                            .target = Target{id, TargetPart::pixels},
                            .process = std::nullopt,
                            .replayable = false});
}

void Document::set_layer_mask(LayerId id, Image mask) { set_layer_mask(id, std::move(mask), {}); }

void Document::set_layer_mask(LayerId id, Image mask, const std::string& source) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *self.current().layers[position];
    self.check_weights(mask, "The mask for " + self.named(layer));
    mask.metadata() = {};
    std::string description;
    if (source.empty()) {
        description =
            (layer.mask() ? "Replace the mask of " : "Add a mask to ") + self.named(layer);
    } else if (layer.mask()) {
        description =
            "Replace the mask of " + self.named(layer) + " with one from " + in_quotes(source);
    } else {
        description = "Add a mask from " + in_quotes(source) + " to " + self.named(layer);
    }
    // A mask that is set or replaced is on (see the top of document.h).
    const auto copy = self.changed_copy(layer);
    DocumentAccess::set_mask_on(*copy, std::make_shared<const Image>(std::move(mask)));
    self.record(self.with_layer(position, copy), HistoryStep{.kind = StepKind::set_mask,
                                                             .description = std::move(description),
                                                             .target = Target{id, TargetPart::mask},
                                                             .process = std::nullopt,
                                                             .replayable = false});
}

void Document::set_layer_mask_from_selection(LayerId id) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const auto& selection = self.current().selection;
    if (!selection) {
        throw DocumentError("There is no selection to use as a layer mask.");
    }
    const Layer& layer = *self.current().layers[position];
    const auto copy = self.changed_copy(layer);
    DocumentAccess::set_mask_on(*copy, mask_of(*selection));
    DocumentState state = self.with_layer(position, copy);
    state.selection.reset();
    self.record(std::move(state),
                HistoryStep{.kind = StepKind::set_mask,
                            .description = "Use the selection as the mask of " + self.named(layer),
                            .target = Target{id, TargetPart::mask},
                            .process = std::nullopt,
                            .replayable = false});
}

void Document::remove_layer_mask(LayerId id) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *self.current().layers[position];
    if (!layer.mask()) {
        throw DocumentError("The layer " + self.layer_label(layer) + " has no mask to remove.");
    }
    std::string description = "Remove the mask of " + self.named(layer);
    // The switch stays as it is, so that a mask that undo brings back is as the user left it.
    const auto copy = self.changed_copy(layer);
    DocumentAccess::set_mask(*copy, nullptr);
    DocumentState state = self.with_layer(position, copy);
    if (state.active == id) {
        state.mask_selected = false;
    }
    self.record(std::move(state), HistoryStep{.kind = StepKind::remove_mask,
                                              .description = std::move(description),
                                              .target = Target{id, TargetPart::mask},
                                              .process = std::nullopt,
                                              .replayable = false});
}

void Document::set_adjustment_parameters(LayerId id, ParameterSet parameters, ParameterEdit edit) {
    Implementation& self = implementation();
    const std::size_t position = self.position_of(id);
    const Layer& layer = *self.current().layers[position];
    if (layer.kind() != LayerKind::adjustment) {
        throw DocumentError(
            "The layer " + self.layer_label(layer) +
            (layer.kind() == LayerKind::group ? " is a group" : " is a pixel layer") +
            "; only adjustment layers have process parameters.");
    }
    check_layer_parameters(*layer.process(), parameters, self.current());
    parameters = with_files_settled(*layer.process(), parameters, metadata());
    if (parameters == *layer.parameters()) {
        return;
    }
    check_repeatable(*layer.process(), parameters);
    if (edit == ParameterEdit::continue_step && self.continues_parameter_step(id)) {
        // The layer as it was before the run: its properties in the state before the step,
        // with the mask it has, which the run did not change.
        const detail::StoredState& before = self.states[self.current_position - 1];
        for (const detail::StoredLayer& stored : before.layers) {
            if (stored.properties->id() == id && stored.properties->parameters() == parameters) {
                auto original = std::make_shared<Layer>(*stored.properties);
                DocumentAccess::set_mask(*original, layer.mask());
                // The header too is what it was before the run, a flux calibration included.
                DocumentState restored = self.with_layer(position, std::move(original));
                restored.metadata = before.metadata;
                self.remove_last_step(std::move(restored));
                return;
            }
        }
        const auto copy = self.changed_copy(layer);
        DocumentAccess::set_process(*copy, layer.process(), std::move(parameters));
        // The header is the one before the run, less a flux calibration that the last
        // parameters do not keep, whatever those in between did.
        DocumentState continued = self.with_layer(position, copy);
        continued.metadata = without_stale_flux_scale(
            before.metadata, layer.process()->declaration(), *copy->parameters());
        self.replace_last_state(std::move(continued));
        return;
    }
    std::string description = "Change the parameters of the layer " + self.layer_label(layer);
    const auto copy = self.changed_copy(layer);
    const ProcessDeclaration& declaration = layer.process()->declaration();
    DocumentAccess::set_process(*copy, layer.process(), std::move(parameters));
    // A flux calibration measured through the layer as it was holds no more where the layer's
    // process does not keep what a sample unit stands for.
    DocumentState changed = self.with_layer(position, copy);
    changed.metadata =
        without_stale_flux_scale(std::move(changed.metadata), declaration, *copy->parameters());
    self.record(std::move(changed), HistoryStep{.kind = StepKind::set_adjustment_parameters,
                                                .description = std::move(description),
                                                .target = Target{id, TargetPart::pixels},
                                                .process = std::nullopt,
                                                .replayable = false});
}

// --- Active layer and target ---

LayerId Document::active_layer() const { return implementation().current().active; }

bool Document::mask_selected() const { return implementation().current().mask_selected; }

void Document::set_active_layer(LayerId id, bool select_mask) {
    Implementation& self = implementation();
    const Layer& layer = self.layer(id);
    if (select_mask && !layer.mask()) {
        throw DocumentError("The layer " + self.layer_label(layer) + " has no mask to select.");
    }
    // Not a step: the current state changes in place, and so does its stored form, which undo
    // and redo restore (see the top of document.h).
    DocumentState& state = self.current();
    state.active = id;
    state.mask_selected = select_mask;
    detail::StoredState& stored = self.states[self.current_position];
    stored.active = id;
    stored.mask_selected = select_mask;
}

Target Document::Implementation::default_target() const {
    const DocumentState& state = current();
    const std::size_t position = position_of(state.active);
    const Layer& active = *state.layers[position];
    if (state.mask_selected) {
        return Target{active.id(), TargetPart::mask};
    }
    if (active.kind() == LayerKind::pixel) {
        return Target{active.id(), TargetPart::pixels};
    }
    for (std::size_t i = position; i-- > 0;) {
        if (state.layers[i]->kind() == LayerKind::pixel) {
            return Target{state.layers[i]->id(), TargetPart::pixels};
        }
    }
    if (active.kind() == LayerKind::group) {
        throw DocumentError("The active layer " + layer_label(active) +
                            " is a group, and there is no pixel layer in it or below it for a "
                            "process to act on.");
    }
    throw DocumentError("The active layer " + layer_label(active) +
                        " is an adjustment layer, and there is no pixel layer below it for a "
                        "process to act on.");
}

Target Document::target() const { return implementation().default_target(); }

// --- Selection ---

const std::optional<Selection>& Document::selection() const {
    return implementation().current().selection;
}

void Document::set_selection(Image weights) {
    set_selection(std::move(weights), "Set the selection");
}

void Document::set_selection(Image weights, std::string description) {
    Implementation& self = implementation();
    self.check_weights(weights, "The selection");
    weights.metadata() = {};
    DocumentState state = self.current();
    state.selection =
        DocumentAccess::make_selection(std::make_shared<const Image>(std::move(weights)), false);
    self.record(std::move(state), HistoryStep{.kind = StepKind::set_selection,
                                              .description = std::move(description),
                                              .target = std::nullopt,
                                              .process = std::nullopt,
                                              .replayable = false});
}

void Document::clear_selection() {
    Implementation& self = implementation();
    if (!self.current().selection) {
        return;
    }
    DocumentState state = self.current();
    state.selection.reset();
    self.record(std::move(state), HistoryStep{.kind = StepKind::clear_selection,
                                              .description = "Clear the selection",
                                              .target = std::nullopt,
                                              .process = std::nullopt,
                                              .replayable = false});
}

void Document::invert_selection() {
    Implementation& self = implementation();
    const auto& selection = self.current().selection;
    if (!selection) {
        throw DocumentError("There is no selection to invert.");
    }
    DocumentState state = self.current();
    state.selection = DocumentAccess::make_selection(selection->image(), !selection->inverted(),
                                                     selection->enabled());
    self.record(std::move(state), HistoryStep{.kind = StepKind::invert_selection,
                                              .description = "Invert the selection",
                                              .target = std::nullopt,
                                              .process = std::nullopt,
                                              .replayable = false});
}

void Document::set_selection_enabled(bool enabled) {
    Implementation& self = implementation();
    const auto& selection = self.current().selection;
    if (!selection) {
        throw DocumentError(enabled ? "There is no selection to switch on."
                                    : "There is no selection to switch off.");
    }
    if (selection->enabled() == enabled) {
        return;
    }
    DocumentState state = self.current();
    state.selection =
        DocumentAccess::make_selection(selection->image(), selection->inverted(), enabled);
    self.record(std::move(state), HistoryStep{.kind = StepKind::switch_selection,
                                              .description = enabled ? "Switch the selection on"
                                                                     : "Switch the selection off",
                                              .target = std::nullopt,
                                              .process = std::nullopt,
                                              .replayable = false});
}

void Document::select(const Process& process, const ParameterSet& parameters,
                      SelectionCombination combination, const ExecutionContext& context) {
    Implementation& self = implementation();
    DocumentState state = self.current();
    std::vector<detail::PendingRecipe> recipes;
    std::vector<std::shared_ptr<const Image>> intermediates;
    HistoryStep step = self.select_in_state(state, process, parameters, combination, context,
                                            recipes, intermediates);
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state), std::move(step), std::move(recipes),
                                     std::move(intermediates)});
    self.record(std::move(changes), context);
}

void Document::apply_to_selection(const Process& process, const ParameterSet& parameters,
                                  const ExecutionContext& context) {
    Implementation& self = implementation();
    DocumentState state = self.current();
    std::vector<detail::PendingRecipe> recipes;
    std::vector<std::shared_ptr<const Image>> intermediates;
    HistoryStep step = self.apply_to_selection_in_state(state, process, parameters, context,
                                                        recipes, intermediates);
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state), std::move(step), std::move(recipes),
                                     std::move(intermediates)});
    self.record(std::move(changes), context);
}

void Document::feather_selection(double radius, const ExecutionContext& context) {
    const Process& blur = listed_process("gaussian_blur");
    ParameterSet parameters = blur.default_parameters();
    parameters.set("radius", radius);
    apply_to_selection(blur, parameters, context);
}

void Document::grow_selection(double radius, const ExecutionContext& context) {
    const Process& filter = listed_process("morphological_filter");
    ParameterSet parameters = filter.default_parameters();
    parameters.set("operation", std::string("dilate"));
    parameters.set("radius", radius);
    apply_to_selection(filter, parameters, context);
}

void Document::shrink_selection(double radius, const ExecutionContext& context) {
    const Process& filter = listed_process("morphological_filter");
    ParameterSet parameters = filter.default_parameters();
    parameters.set("operation", std::string("erode"));
    parameters.set("radius", radius);
    apply_to_selection(filter, parameters, context);
}

// --- Processes ---

HistoryStep Document::Implementation::apply_to_state(DocumentState& state, const Process& process,
                                                     const ParameterSet& parameters,
                                                     const Target& target,
                                                     const ExecutionContext& context,
                                                     std::vector<detail::PendingRecipe>& recipes,
                                                     Image* model) {
    recipes.clear();
    check_keeps_size(process);
    check_parameters(process, parameters);
    const std::size_t position = find_position(state, target.layer);
    const Layer& layer = *state.layers[position];
    const std::string& label = process.declaration().label;
    const bool on_mask = target.part == TargetPart::mask;
    if (!on_mask && layer.kind() != LayerKind::pixel) {
        throw DocumentError("The layer " + layer_label(layer) + detail::no_pixels(layer) + " for " +
                            label + " to act on.");
    }
    if (on_mask && !layer.mask()) {
        throw DocumentError("The layer " + layer_label(layer) + " has no mask for " + label +
                            " to act on.");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const Image& original = on_mask ? *layer.mask() : *layer.pixels();
    // A selection that is switched off does not limit the process.
    const bool limited = state.selection && state.selection->enabled();
    const Image* selection = limited ? state.selection->image().get() : nullptr;
    const bool inverted = limited && state.selection->inverted();

    // A process that asks the star catalogue or reads other images settles first, on the pixels
    // with the document's metadata; the step then runs, and is kept, with the settled
    // parameters, which give the same result without the catalogue and the other images and can
    // be computed again. A process that does not settle the images it reads
    // (ProcessDeclaration::settles_images) reads them in the step, and one that does not settle
    // what the catalogue says (ProcessDeclaration::settles_catalogue) runs with the catalogue at
    // hand; either step is then kept and never computed again (see repeatable). So is a step
    // whose settled parameters still read other images (the continuum images of a continuum
    // subtraction, whose weights were settled): it reads them in the step.
    std::optional<Settlement> settled;
    std::shared_ptr<const ImageMetadata> input_metadata = on_mask ? nullptr : state.metadata;
    if (!on_mask && !original.metadata().keywords.empty()) {
        input_metadata =
            std::make_shared<const ImageMetadata>(metadata_for_pixels(original, *state.metadata));
    }
    const auto before_settling = input_metadata;
    ExecutionContext step_context = context;
    if (settles_first(process, parameters, context)) {
        Image asked = detail::copy_image(original, context);
        if (input_metadata) {
            asked.metadata() = *input_metadata;
        }
        settled = process.settle(asked, parameters, context.part(0.0, settle_share));
        if (settled->metadata) {
            input_metadata = std::make_shared<const ImageMetadata>(*settled->metadata);
        }
        step_context = context.part(settle_share, 1.0);
        step_context.catalogue = nullptr;
        if (!process.needs_images(settled->parameters)) {
            step_context.images = nullptr;
            step_context.headers = nullptr;
        }
    }
    // The files the parameters read are settled into them, so that the history computes the
    // step again with what it read (ProcessDeclaration::settle_files).
    const ParameterSet kept =
        with_files_settled(process, settled ? settled->parameters : parameters,
                           input_metadata ? *input_metadata : ImageMetadata{});

    step_context.immutable_input = on_mask ? layer.mask() : layer.pixels();
    // The run time of the step decides whether its result is recomputed or stored when the
    // history moves it out of memory (see starbench/history.h).
    const auto start = std::chrono::steady_clock::now();
    Image work = detail::compute_step(original, input_metadata.get(), selection, inverted, process,
                                      kept, step_context, model);
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (work.channels() != original.channels()) {
        // A process that makes a selection gives one channel.
        throw DocumentError(label + " gives an image with " + std::to_string(work.channels()) +
                            " channel" + (work.channels() == 1 ? "" : "s") + ", but " +
                            (on_mask ? "the mask of " : "the pixels of ") + layer_label(layer) +
                            " have " + std::to_string(original.channels()) + "." +
                            (process.declaration().makes_selection
                                 ? " It makes a selection: use it to select instead."
                                 : ""));
    }
    if (on_mask) {
        if (const auto problem = detail::sample_outside_unit_range(work)) {
            throw DocumentError(label + " would give the mask of the layer " + layer_label(layer) +
                                " a value outside 0 to 1: " + *problem +
                                ". A mask holds values from 0 to 1, and they are not clamped.");
        }
    }

    std::shared_ptr<const ImageMetadata> metadata = state.metadata;
    ImageMetadata grid;
    if (!on_mask) {
        // A calibration process may solve the picture while settling its parameters.
        // On a reframed layer that solution belongs to this layer alone.
        if (!original.metadata().keywords.empty() &&
            process.declaration().identifier != "annotate") {
            grid = original.metadata();
            if (work.metadata() != *before_settling) {
                const auto changed = detail::pixel_grid(work.metadata());
                if (changed != detail::pixel_grid(*before_settling)) {
                    grid = changed;
                }
                detail::replace_grid(work.metadata(), detail::pixel_grid(*state.metadata));
            } else {
                work.metadata() = *state.metadata;
            }
        } else {
            const auto computed =
                detail::result_grid(process, *input_metadata, work.metadata(), &original);
            grid = detail::mixed_grid(&original, computed, selection, inverted, true);
            if (computed != original.metadata()) {
                // Only a fully replaced, single photograph can move the shared sky grid.
                const bool shared = std::ranges::any_of(state.layers, [&](const auto& other) {
                    return other->kind() == LayerKind::pixel && other->id() != layer.id();
                });
                if (!shared && grid == computed) {
                    grid = {};
                } else {
                    work.metadata() = *state.metadata;
                    if (grid != original.metadata()) {
                        (void)remove_stale_flux_scale(work.metadata(), process.declaration(), kept);
                    }
                }
            } else if (!grid.keywords.empty()) {
                work.metadata() = *state.metadata;
                (void)remove_stale_flux_scale(work.metadata(), process.declaration(), kept);
            }
        }
    }
    if (!on_mask && work.metadata() != *state.metadata) {
        metadata = std::make_shared<const ImageMetadata>(std::move(work.metadata()));
        // Process::apply took a flux calibration out that the process does not keep.
        report_flux_scale_removed(holds_flux_scale(*state.metadata), *metadata, label, context);
    }
    work.metadata() = std::move(grid);
    auto result = std::make_shared<const Image>(std::move(work));

    // A step is exactly repeatable when a process of the process list ran on the CPU (see
    // starbench/history.h); only then can the history recompute its result.
    std::vector<detail::PendingRecipe> pending;
    if (repeatable(process, step_context)) {
        pending.push_back(detail::PendingRecipe{.result = result.get(),
                                                .input = &original,
                                                .selection = selection,
                                                .selection_inverted = inverted,
                                                .metadata = input_metadata,
                                                .process = &process,
                                                .parameters = kept,
                                                .seconds = seconds});
    }
    const auto changed = changed_copy(layer);
    if (on_mask) {
        DocumentAccess::set_mask(*changed, std::move(result));
    } else {
        DocumentAccess::set_pixels(*changed, std::move(result));
    }
    std::string description = label + (on_mask ? " on the mask of " : " on ") + layer_label(layer);
    if (const std::string summary = process.change_summary(kept); !summary.empty()) {
        description += " (" + summary + ")";
    }
    HistoryStep step{.kind = StepKind::process,
                     .description = description,
                     .target = target,
                     .process = ProcessStep::from_parameters(kept, std::move(description)),
                     .replayable = true};

    state.layers[position] = changed;
    state.metadata = std::move(metadata);
    recipes = std::move(pending);
    return step;
}

HistoryStep Document::Implementation::apply_to_header(DocumentState& state, const Process& process,
                                                      const ParameterSet& parameters,
                                                      const ExecutionContext& context) {
    if (!process.declaration().header_only) {
        throw std::logic_error("apply_to_header is for processes that change only the header");
    }
    check_parameters(process, parameters);
    ImageMetadata metadata = process.apply_to_metadata(
        *state.metadata, parameters, ImageSize{state.width, state.height, state.channels}, context);
    const std::string summary = process.change_summary(parameters);
    std::string description = process.declaration().label;
    if (!summary.empty()) {
        description += " (" + summary + ")";
    }
    HistoryStep step{.kind = StepKind::set_metadata,
                     .description = description,
                     .target = std::nullopt,
                     .process = ProcessStep::from_parameters(parameters, std::move(description)),
                     .replayable = true};
    if (metadata != *state.metadata) {
        report_flux_scale_edited(*state.metadata, metadata, process.declaration().label, context);
        state.metadata = std::make_shared<const ImageMetadata>(std::move(metadata));
    }
    return step;
}

HistoryStep Document::Implementation::apply_to_whole_image(
    DocumentState& state, const Process& process, const ParameterSet& parameters,
    const ExecutionContext& context, std::vector<detail::PendingRecipe>& recipes) {
    recipes.clear();
    if (process.declaration().keeps_size) {
        throw std::logic_error("apply_to_whole_image is for processes that change the size");
    }
    check_parameters(process, parameters);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const std::string& label = process.declaration().label;

    // A process that reads other images and settles them (the fields of a mosaic that choose its
    // sky grid) settles once, on the bottom pixel layer with the document's metadata, as
    // apply_to_state does on its layer: every image of the step then runs with the settled
    // parameters, which the history keeps and can compute again.
    ParameterSet settled_parameters = parameters;
    ExecutionContext step_context = context;
    if (context.images && process.declaration().settles_images &&
        process.needs_images(parameters)) {
        const auto bottom =
            std::find_if(state.layers.begin(), state.layers.end(),
                         [](const std::shared_ptr<const Layer>& layer) { return layer->pixels(); });
        if (bottom == state.layers.end()) {
            throw DocumentError("The image has no pixel layer for " + label + " to act on.");
        }
        Image asked = detail::copy_image(*(*bottom)->pixels(), context);
        asked.metadata() = metadata_for_pixels(*(*bottom)->pixels(), *state.metadata);
        settled_parameters =
            process.settle(asked, parameters, context.part(0.0, settle_share)).parameters;
        step_context = context.part(settle_share, 1.0);
        step_context.catalogue = nullptr;
        step_context.images = nullptr;
        step_context.headers = nullptr;
    }

    // Every distinct image of the state once: the pixels of the pixel layers first (they decide
    // the new size), then the masks, then the selection. Layers that share an image (duplicates)
    // share the result too.
    // A reprojection reads the solution to place the pixels. A mask uses its own
    // layer's placement, including when a duplicate still shares the same mask.
    const bool header_for_all = process.declaration().needs_solution;
    struct Job {
        const Image* original = nullptr;
        bool pixels = false;
        bool selection = false;
        const Image* grid_source = nullptr;
        std::shared_ptr<const Image> result;
        std::shared_ptr<const ImageMetadata> header{};
        double seconds = 0.0;
    };
    std::vector<Job> jobs;
    const auto grid_for = [&](const Layer& layer) -> const Image* {
        const auto& pixels = layer.pixels();
        return header_for_all && pixels && !pixels->metadata().keywords.empty() ? pixels.get()
                                                                                : nullptr;
    };
    const auto add = [&](const std::shared_ptr<const Image>& image, bool pixels, bool selection,
                         const Image* grid_source = nullptr) {
        if (!image) {
            return;
        }
        for (const Job& job : jobs) {
            if (job.original == image.get() && job.pixels == pixels &&
                job.grid_source == grid_source) {
                return;
            }
        }
        jobs.push_back(Job{.original = image.get(),
                           .pixels = pixels,
                           .selection = selection,
                           .grid_source = grid_source,
                           .result = nullptr,
                           .seconds = 0.0});
    };
    for (const auto& layer : state.layers) {
        add(layer->pixels(), true, false);
    }
    for (const auto& layer : state.layers) {
        add(layer->mask(), false, false, grid_for(*layer));
    }
    if (state.selection) {
        add(state.selection->image(), false, true);
    }
    const auto result_for = [&](const std::shared_ptr<const Image>& image, bool pixels,
                                const Image* grid_source = nullptr) {
        for (const Job& job : jobs) {
            if (job.original == image.get() && job.pixels == pixels &&
                job.grid_source == grid_source) {
                return job.result;
            }
        }
        throw std::logic_error("apply_to_whole_image: an image of the state was not processed");
    };

    // Progress in shares by the number of samples of each image.
    double total = 0.0;
    for (const Job& job : jobs) {
        total += static_cast<double>(job.original->sample_count());
    }
    double done = 0.0;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    std::optional<ImageMetadata> result_metadata;
    // Masks and the selection take the values the declaration gives for them (such as a fill of
    // 0 for an expanded canvas).
    ParameterSet mask_parameters = settled_parameters;
    for (const auto& [identifier, value] : process.declaration().mask_parameters) {
        mask_parameters.set(identifier, value);
    }
    // Prefer a layer on the shared grid for the new document header.
    const auto shared_grid = std::ranges::find_if(jobs, [](const Job& job) {
        return job.pixels && job.original->metadata().keywords.empty();
    });
    if (shared_grid != jobs.end()) {
        std::iter_swap(jobs.begin(), shared_grid);
    }
    for (Job& job : jobs) {
        const auto share = static_cast<double>(job.original->sample_count());
        ExecutionContext part = step_context.part(done / total, (done + share) / total);
        part.mask = !job.pixels;
        done += share;
        // The run time decides between recomputing and storing, as for a step on a layer.
        const auto start = std::chrono::steady_clock::now();
        job.header = job.pixels || header_for_all ? state.metadata : nullptr;
        const bool local = job.pixels && !job.original->metadata().keywords.empty();
        if (local || job.grid_source) {
            job.header = std::make_shared<const ImageMetadata>(
                metadata_for_pixels(local ? *job.original : *job.grid_source, *state.metadata));
        }
        Image work = detail::compute_step(*job.original, job.header.get(), nullptr, false, process,
                                          job.pixels ? settled_parameters : mask_parameters, part);
        ImageMetadata grid;
        if (local) {
            grid = detail::pixel_grid(work.metadata());
            if (grid.keywords.empty()) {
                grid = job.original->metadata();
            }
        }
        job.seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (!result_metadata) {
            // The first job is always a pixel layer.
            width = work.width();
            height = work.height();
            channels = work.channels();
            result_metadata = std::move(work.metadata());
        } else if (job.pixels) {
            if (work.width() != width || work.height() != height || work.channels() != channels) {
                throw DocumentError(label + " gave the pixel layers different sizes (" +
                                    size_text(width, height, channels) + " and " + size_text(work) +
                                    "), so it cannot act on the whole image.");
            }
        } else {
            const std::string what = job.selection ? "the selection" : "a layer mask";
            if (work.channels() != 1 || work.width() != width || work.height() != height) {
                throw DocumentError(label + " would make " + what + " " + size_text(work) +
                                    ", but it must be a single-channel image of the document's "
                                    "new size, " +
                                    std::to_string(width) + " x " + std::to_string(height) +
                                    " pixels.");
            }
            if (const auto problem = detail::sample_outside_unit_range(work)) {
                throw DocumentError(label + " would give " + what +
                                    " a value outside 0 to 1: " + *problem +
                                    ". It holds values from 0 to 1, and they are not "
                                    "clamped.");
            }
        }
        work.metadata() = std::move(grid);
        job.result = std::make_shared<const Image>(std::move(work));
    }

    // The new state. Every layer becomes a changed copy, adjustment layers too, since their
    // composites change size with the image.
    DocumentState next = state;
    next.width = width;
    next.height = height;
    next.channels = channels;
    for (auto& layer : next.layers) {
        const auto changed = changed_copy(*layer);
        if (layer->pixels()) {
            DocumentAccess::set_pixels(*changed, result_for(layer->pixels(), true));
        }
        if (layer->mask()) {
            DocumentAccess::set_mask(*changed, result_for(layer->mask(), false, grid_for(*layer)));
        }
        layer = changed;
    }
    if (state.selection) {
        next.selection =
            DocumentAccess::make_selection(result_for(state.selection->image(), false),
                                           state.selection->inverted(), state.selection->enabled());
    }
    if (*result_metadata != *state.metadata) {
        next.metadata = std::make_shared<const ImageMetadata>(std::move(*result_metadata));
        report_flux_scale_removed(holds_flux_scale(*state.metadata), *next.metadata, label,
                                  context);
    }

    // Each image is recomputed from its own image before the step, as it was computed here.
    std::vector<detail::PendingRecipe> pending;
    if (repeatable(process, step_context)) {
        for (const Job& job : jobs) {
            pending.push_back(detail::PendingRecipe{.result = job.result.get(),
                                                    .input = job.original,
                                                    .selection = nullptr,
                                                    .selection_inverted = false,
                                                    .metadata = job.header,
                                                    .process = &process,
                                                    .parameters = job.pixels ? settled_parameters
                                                                             : mask_parameters,
                                                    .seconds = job.seconds,
                                                    .mask = !job.pixels});
        }
    }
    std::string description = label + " on the whole image";
    if (const std::string summary = process.change_summary(settled_parameters); !summary.empty()) {
        description += " (" + summary + ")";
    }
    HistoryStep step{.kind = StepKind::whole_image_process,
                     .description = description,
                     .target = std::nullopt,
                     .process =
                         ProcessStep::from_parameters(settled_parameters, std::move(description)),
                     .replayable = true};
    state = std::move(next);
    recipes = std::move(pending);
    return step;
}

HistoryStep Document::Implementation::select_in_state(
    DocumentState& state, const Process& process, const ParameterSet& parameters,
    SelectionCombination combination, const ExecutionContext& context,
    std::vector<detail::PendingRecipe>& recipes,
    std::vector<std::shared_ptr<const Image>>& intermediates) {
    recipes.clear();
    intermediates.clear();
    const std::string& label = process.declaration().label;
    if (!process.declaration().makes_selection) {
        throw ProcessError(label + ": this process does not make a selection. Apply it to the "
                                   "image, or select with a process that makes a selection.");
    }
    check_parameters(process, parameters);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const std::optional<Selection>& before = state.selection;
    const bool combine = before.has_value() && combination != SelectionCombination::replace;
    constexpr double render_share = 0.1;
    const double made_share = combine ? 0.9 : 1.0;

    const std::shared_ptr<const Image> composite =
        composite_of(state, context.part(0.0, render_share));
    auto start = std::chrono::steady_clock::now();
    auto header = state.metadata;
    if (!composite->metadata().keywords.empty()) {
        header =
            std::make_shared<const ImageMetadata>(metadata_for_pixels(*composite, *state.metadata));
    }
    Image made_image = detail::compute_step(*composite, header.get(), nullptr, false, process,
                                            parameters, context.part(render_share, made_share));
    const double made_seconds = seconds_since(start);
    check_selection_result(made_image, state, label);
    made_image.metadata() = {};
    const auto made = std::make_shared<const Image>(std::move(made_image));

    std::vector<detail::PendingRecipe> pending;
    if (repeatable(process, context)) {
        // Found by the history only if the composite is a layer's own samples.
        pending.push_back(detail::PendingRecipe{.result = made.get(),
                                                .input = composite.get(),
                                                .selection = nullptr,
                                                .selection_inverted = false,
                                                .metadata = header,
                                                .process = &process,
                                                .parameters = parameters,
                                                .seconds = made_seconds});
    }

    std::shared_ptr<const Image> image = made;
    bool inverted = !before && combination == SelectionCombination::subtract;
    if (combine) {
        // The new weights from the stored samples s of the selection: s + (c - s) x with x the
        // result r or 1 - r (see Document::select). An inverted selection, whose weights are
        // 1 - s, stays inverted, and its samples follow De Morgan's laws: adding to 1 - s is
        // subtracting from s, and so on.
        const bool before_inverted = before->inverted();
        const bool to_one = (combination == SelectionCombination::add) != before_inverted;
        const bool through_complement = combination == SelectionCombination::intersect;
        const Process& pixel_math = listed_process("pixel_math");
        const ParameterSet constant = expression_parameters(pixel_math, to_one ? "1" : "0");
        start = std::chrono::steady_clock::now();
        Image combined =
            detail::compute_step(*before->image(), nullptr, made.get(), through_complement,
                                 pixel_math, constant, context.part(made_share, 1.0));
        const double combine_seconds = seconds_since(start);
        check_selection_result(combined, state, label);
        combined.metadata() = {};
        image = std::make_shared<const Image>(std::move(combined));
        inverted = before_inverted;
        intermediates.push_back(made);
        pending.push_back(detail::PendingRecipe{.result = image.get(),
                                                .input = before->image().get(),
                                                .selection = made.get(),
                                                .selection_inverted = through_complement,
                                                .metadata = nullptr,
                                                .process = &pixel_math,
                                                .parameters = constant,
                                                .seconds = combine_seconds});
    }

    std::string description = select_description(label, combination);
    ProcessStep recorded = ProcessStep::from_parameters(parameters, description);
    recorded.selection_combination = combination;
    HistoryStep step{.kind = StepKind::select_by_process,
                     .description = std::move(description),
                     .target = std::nullopt,
                     .process = std::move(recorded),
                     .replayable = true};
    state.selection = DocumentAccess::make_selection(std::move(image), inverted, true);
    recipes = std::move(pending);
    return step;
}

HistoryStep Document::Implementation::apply_to_selection_in_state(
    DocumentState& state, const Process& process, const ParameterSet& parameters,
    const ExecutionContext& context, std::vector<detail::PendingRecipe>& recipes,
    std::vector<std::shared_ptr<const Image>>& intermediates) {
    recipes.clear();
    intermediates.clear();
    const std::string& label = process.declaration().label;
    if (process.declaration().header_only) {
        throw ProcessError(label + ": this process changes the header of the image, which a "
                                   "selection does not have.");
    }
    if (process.declaration().every_layer) {
        throw ProcessError(label + ": this process acts on the pixels of every layer, not on the "
                                   "selection.");
    }
    if (!state.selection) {
        throw DocumentError("There is no selection for " + label + " to act on.");
    }
    check_keeps_size(process);
    check_parameters(process, parameters);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const Selection& before = *state.selection;
    std::vector<detail::PendingRecipe> pending;
    std::shared_ptr<const Image> input = before.image();
    double done = 0.0;
    if (before.inverted()) {
        // The process acts on the weights, 1 - s, made first as an image of their own.
        constexpr double weights_share = 0.1;
        const Process& pixel_math = listed_process("pixel_math");
        const ParameterSet complement = expression_parameters(pixel_math, "1 - v");
        const auto start = std::chrono::steady_clock::now();
        Image weights = detail::compute_step(*before.image(), nullptr, nullptr, false, pixel_math,
                                             complement, context.part(0.0, weights_share));
        weights.metadata() = {};
        input = std::make_shared<const Image>(std::move(weights));
        intermediates.push_back(input);
        pending.push_back(detail::PendingRecipe{.result = input.get(),
                                                .input = before.image().get(),
                                                .selection = nullptr,
                                                .selection_inverted = false,
                                                .metadata = nullptr,
                                                .process = &pixel_math,
                                                .parameters = complement,
                                                .seconds = seconds_since(start)});
        done = weights_share;
    }
    const auto start = std::chrono::steady_clock::now();
    Image result = detail::compute_step(*input, nullptr, nullptr, false, process, parameters,
                                        context.part(done, 1.0));
    const double seconds = seconds_since(start);
    check_selection_result(result, state, label);
    result.metadata() = {};
    auto image = std::make_shared<const Image>(std::move(result));
    if (repeatable(process, context)) {
        pending.push_back(detail::PendingRecipe{.result = image.get(),
                                                .input = input.get(),
                                                .selection = nullptr,
                                                .selection_inverted = false,
                                                .metadata = nullptr,
                                                .process = &process,
                                                .parameters = parameters,
                                                .seconds = seconds});
    }
    std::string description = selection_process_description(process, parameters);
    ProcessStep recorded = ProcessStep::from_parameters(parameters, description);
    recorded.on_selection = true;
    HistoryStep step{.kind = StepKind::process_on_selection,
                     .description = std::move(description),
                     .target = std::nullopt,
                     .process = std::move(recorded),
                     .replayable = true};
    state.selection = DocumentAccess::make_selection(std::move(image), false, true);
    recipes = std::move(pending);
    return step;
}

void Document::apply(const Process& process, const ParameterSet& parameters,
                     const ExecutionContext& context) {
    Implementation& self = implementation();
    DocumentState state = self.current();
    std::vector<detail::PendingRecipe> recipes;
    if (process.declaration().every_layer && state.mask_selected) {
        // The target rule names the mask. It is not asked for more: the process also acts where
        // it names nothing, as with an adjustment layer below all pixel layers.
        check_not_a_mask(process, Target{state.active, TargetPart::mask});
    }
    HistoryStep step =
        process.declaration().header_only
            ? self.apply_to_header(state, process, parameters, context)
        : process.declaration().every_layer
            ? self.apply_to_all_in_state(state, process, parameters, context, recipes)
        : process.declaration().keeps_size
            ? self.apply_to_state(state, process, parameters, self.default_target(), context,
                                  recipes)
            : self.apply_to_whole_image(state, process, parameters, context, recipes);
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state), std::move(step), std::move(recipes), {}});
    self.record(std::move(changes), context);
}

std::optional<Image> Document::apply_keeping_model(const Process& process,
                                                   const ParameterSet& parameters, ModelKept kept,
                                                   const ExecutionContext& context) {
    Implementation& self = implementation();
    if (kept == ModelKept::none) {
        apply(process, parameters, context);
        return std::nullopt;
    }
    check_keeps_size(process);
    check_parameters(process, parameters);
    if (!process.fitted_model(parameters)) {
        throw DocumentError(process.declaration().label +
                            " keeps no model with these settings: only a process that fits a "
                            "model to the image and gives the corrected image can keep it.");
    }
    const Target target = self.default_target();
    if (target.part != TargetPart::pixels) {
        throw DocumentError(process.declaration().label +
                            " keeps its model only beside the pixels of a layer, not with a "
                            "mask.");
    }
    DocumentState state = self.current();
    std::vector<detail::PendingRecipe> recipes;
    std::optional<Image> model;
    HistoryStep step = [&] {
        if (kept == ModelKept::layer) {
            return self.apply_as_layer(state, process, parameters, target, context, recipes);
        }
        model.emplace();
        HistoryStep made =
            self.apply_to_state(state, process, parameters, target, context, recipes, &*model);
        made.process->kept_model = ModelKept::separate_image;
        return made;
    }();
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state), std::move(step), std::move(recipes), {}});
    self.record(std::move(changes), context);
    return model;
}

HistoryStep Document::Implementation::apply_as_layer(DocumentState& state, const Process& process,
                                                     const ParameterSet& parameters,
                                                     const Target& target,
                                                     const ExecutionContext& context,
                                                     std::vector<detail::PendingRecipe>& recipes) {
    recipes.clear();
    check_parameters(process, parameters);
    const std::string& label = process.declaration().label;
    std::optional<FittedModel> fitted = process.fitted_model(parameters);
    if (!fitted) {
        throw DocumentError(label + " keeps no model with these settings: only a process that "
                                    "fits a model to the image and gives the corrected image can "
                                    "keep it.");
    }
    const std::size_t position = find_position(state, target.layer);
    const Layer& layer = *state.layers[position];
    if (target.part != TargetPart::pixels || layer.kind() != LayerKind::pixel) {
        throw DocumentError(label +
                            " lays its correction as a layer only above the pixels of a "
                            "pixel layer, not above " +
                            (target.part == TargetPart::mask ? "the mask of " : "") +
                            layer_label(layer) + ".");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    const Image& original = *layer.pixels();
    const std::shared_ptr<const ImageMetadata> metadata = state.metadata;

    // A process that reads other images or asks the star catalogue (a survey's map as the
    // reference) settles first, as in apply_to_state, so that the layer and the step hold what it
    // settled and the step needs neither any more.
    ParameterSet used = parameters;
    ExecutionContext step_context = context;
    if (settles_first(process, parameters, context)) {
        Image asked = detail::copy_image(original, context);
        if (metadata) {
            asked.metadata() = *metadata;
        }
        used = process.settle(asked, parameters, context.part(0.0, settle_share)).parameters;
        fitted = process.fitted_model(used);
        step_context = context.part(settle_share, 1.0);
        step_context.catalogue = nullptr;
        if (!process.needs_images(used)) {
            step_context.images = nullptr;
            step_context.headers = nullptr;
        }
    }

    // A selection used to measure the sky belongs to the recipe. Otherwise it masks the layer.
    const bool active = state.selection && state.selection->enabled();
    const bool sampling = active && measures_selection(fitted->correction);
    const Image* area = sampling ? state.selection->image().get() : nullptr;
    const bool inverted_area = sampling && state.selection->inverted();
    const auto start = std::chrono::steady_clock::now();
    Image correction = detail::compute_step(original, metadata.get(), area, inverted_area, process,
                                            fitted->correction, step_context);
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    correction.metadata() = {};
    auto pixels = std::make_shared<const Image>(std::move(correction));

    std::shared_ptr<const Image> mask;
    const bool limited = active && !sampling;
    if (limited && !state.selection->inverted()) {
        mask = state.selection->image();
    } else if (limited) {
        const Image& weights = *state.selection->image();
        Image inverted(weights.width(), weights.height(), 1);
        for (std::size_t i = 0; i < weights.sample_count(); ++i) {
            inverted.samples()[i] =
                static_cast<float>(1.0 - static_cast<double>(weights.samples()[i]));
        }
        mask = std::make_shared<const Image>(std::move(inverted));
    }

    // Above the target, clipped to it unless the target covers the black at the bottom of the
    // stack by itself.
    const std::size_t above = position + 1;
    const bool covers_black = position == 0 && layer.visible() &&
                              layer.blend_mode() == BlendMode::normal && layer.opacity() == 1.0 &&
                              detail::shown_mask(layer) == nullptr &&
                              !(above < state.layers.size() && state.layers[above]->clipped());
    const bool clipped = !covers_black;
    // A name that no layer has: "Background", else "Background 2" and so on.
    std::string name = fitted->name;
    const auto taken = [&](const std::string& candidate) {
        return std::any_of(state.layers.begin(), state.layers.end(),
                           [&](const auto& other) { return other->name() == candidate; });
    };
    for (int number = 2; taken(name); ++number) {
        name = fitted->name + " " + std::to_string(number);
    }
    const BlendMode mode = fitted->divides ? BlendMode::divide : BlendMode::subtract;

    const LayerId id{next_layer_id};
    const auto added = DocumentAccess::new_layer();
    DocumentAccess::set_id(*added, id);
    DocumentAccess::set_revision(*added, next_revision++);
    DocumentAccess::set_kind(*added, LayerKind::pixel);
    DocumentAccess::set_parent(*added, layer.parent());
    DocumentAccess::set_pixels(*added, pixels);
    DocumentAccess::set_mask(*added, std::move(mask));
    DocumentAccess::set_blend_mode(*added, mode);
    DocumentAccess::set_clipped(*added, clipped);
    DocumentAccess::set_name(*added, name);

    std::string description = label + " on " + layer_label(layer) + " as the layer " +
                              in_quotes(name) + " (" + std::string(blend_mode_name(mode));
    if (clipped) {
        description += ", clipped";
    }
    if (limited) {
        description += ", masked by the selection";
    }
    description += ")";
    if (const std::string summary = process.change_summary(used); !summary.empty()) {
        description += " (" + summary + ")";
    }
    std::vector<detail::PendingRecipe> pending;
    if (repeatable(process, step_context)) {
        pending.push_back(detail::PendingRecipe{.result = pixels.get(),
                                                .input = &original,
                                                .selection = area,
                                                .selection_inverted = inverted_area,
                                                .metadata = metadata,
                                                .process = &process,
                                                .parameters = fitted->correction,
                                                .seconds = seconds});
    }
    ProcessStep recorded = ProcessStep::from_parameters(used, description);
    recorded.kept_model = ModelKept::layer;
    HistoryStep step{.kind = StepKind::process,
                     .description = std::move(description),
                     .target = target,
                     .process = std::move(recorded),
                     .replayable = true};
    state.layers.insert(state.layers.begin() + static_cast<std::ptrdiff_t>(above), added);
    ++next_layer_id;
    recipes = std::move(pending);
    return step;
}

AllLayersExclusion all_layers_exclusion(const ProcessDeclaration& declaration) noexcept {
    if (declaration.makes_selection) {
        return AllLayersExclusion::makes_selection;
    }
    if (declaration.header_only) {
        return AllLayersExclusion::header_only;
    }
    if (!declaration.keeps_size) {
        return AllLayersExclusion::changes_size;
    }
    return AllLayersExclusion::none;
}

std::vector<LayerId> Document::pixel_layers() const {
    std::vector<LayerId> layers;
    for (const auto& layer : implementation().current().layers) {
        if (layer->kind() == LayerKind::pixel) {
            layers.push_back(layer->id());
        }
    }
    return layers;
}

HistoryStep Document::Implementation::apply_to_all_in_state(
    DocumentState& state, const Process& process, const ParameterSet& parameters,
    const ExecutionContext& context, std::vector<detail::PendingRecipe>& recipes) {
    recipes.clear();
    const std::string& label = process.declaration().label;
    switch (all_layers_exclusion(process.declaration())) {
    case AllLayersExclusion::none:
        break;
    case AllLayersExclusion::makes_selection:
        throw ProcessError(label + " makes a selection of the image, so it cannot act on all "
                                   "layers.");
    case AllLayersExclusion::header_only:
        throw ProcessError(label + " changes only the header, which the image has once, so it "
                                   "cannot act on all layers.");
    case AllLayersExclusion::changes_size:
        throw ProcessError(label + " changes the image size, so it acts on the whole image, "
                                   "every layer included, already.");
    }
    check_parameters(process, parameters);
    // A process that always acts on the whole image (ProcessDeclaration::every_layer).
    const bool whole = process.declaration().every_layer;
    if (state.mask_selected && !whole) {
        throw DocumentError(label +
                            " cannot act on all layers while the mask of the active layer is "
                            "chosen (Edit Mask): all layers means their pixels. Choose the "
                            "layer's pixels first.");
    }
    std::vector<std::size_t> positions;
    for (std::size_t position = 0; position < state.layers.size(); ++position) {
        if (state.layers[position]->kind() == LayerKind::pixel) {
            positions.push_back(position);
        }
    }
    // Each layer as a step on it alone, from the bottom up, on a working state, so that a
    // failure in any layer leaves state as it was.
    DocumentState work = state;
    if (whole) {
        // Not limited by the selection, which comes back at the end.
        work.selection.reset();
    }
    // Such a process speaks for the whole image: what it says of a layer names the layer, and
    // what is the same for each is said once.
    ExecutionContext heard = context;
    std::string speaking;
    std::vector<std::string> cautioned;
    if (whole && positions.size() > 1) {
        if (context.messages) {
            heard.messages = [&context, &speaking](std::string_view message) {
                context.messages("Layer " + speaking + ": " + std::string(message));
            };
        }
        if (context.cautions || context.messages) {
            heard.cautions = [&context, &cautioned](std::string_view message) {
                if (std::find(cautioned.begin(), cautioned.end(), message) == cautioned.end()) {
                    cautioned.emplace_back(message);
                    context.report_caution(message);
                }
            };
        }
    }
    std::vector<detail::PendingRecipe> pending;
    // The results by the pixels and the metadata they were made from, with the metadata they
    // left: a layer that shares its pixels with one computed before, and comes to the same
    // metadata, shares the result, which its own step would give bit for bit. Where the metadata
    // differ (a process that reads a keyword and changes it), the layer is computed by itself.
    struct Made {
        const Image* original = nullptr;
        std::shared_ptr<const ImageMetadata> metadata_before;
        std::shared_ptr<const Image> result;
        std::shared_ptr<const ImageMetadata> metadata_after;
    };
    std::vector<Made> made;
    std::optional<std::vector<ParameterAssignment>> kept;
    bool same_kept = true;
    const auto count = static_cast<double>(positions.size());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const std::size_t position = positions[i];
        if (whole) {
            // The step on the layer before changed the metadata that explain this layer too.
            work.metadata = state.metadata;
        }
        const Layer& layer = *work.layers[position];
        speaking = layer_label(layer);
        const Image* original = layer.pixels().get();
        const auto shared = std::find_if(made.begin(), made.end(), [&](const Made& entry) {
            return entry.original == original && (entry.metadata_before == work.metadata ||
                                                  *entry.metadata_before == *work.metadata);
        });
        if (shared != made.end()) {
            const auto changed = changed_copy(layer);
            DocumentAccess::set_pixels(*changed, shared->result);
            work.layers[position] = changed;
            work.metadata = shared->metadata_after;
            context.report_progress(static_cast<double>(i + 1) / count);
            continue;
        }
        const ExecutionContext part =
            heard.part(static_cast<double>(i) / count, static_cast<double>(i + 1) / count);
        std::vector<detail::PendingRecipe> one;
        std::shared_ptr<const ImageMetadata> before = work.metadata;
        const HistoryStep step = apply_to_state(work, process, parameters,
                                                Target{layer.id(), TargetPart::pixels}, part, one);
        made.push_back(Made{.original = original,
                            .metadata_before = std::move(before),
                            .result = work.layers[position]->pixels(),
                            .metadata_after = work.metadata});
        if (!kept) {
            kept = step.process->parameters;
        } else if (*kept != step.process->parameters) {
            same_kept = false;
        }
        pending.insert(pending.end(), one.begin(), one.end());
    }
    if (whole) {
        work.selection = state.selection;
    }
    // A cancellation requested after the last layer's process looked for one (during its last
    // progress report, or while layers that share a result were taken) keeps the document as
    // it was, as one in any layer does.
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    // The parameters every layer kept, or those given where the layers settled them each in
    // their own way, so that a replay settles them again on each layer.
    ProcessStep recorded = same_kept && kept
                               ? ProcessStep{.process = process.declaration().identifier,
                                             .label = {},
                                             .parameters = *kept,
                                             .selection_combination = std::nullopt,
                                             .on_selection = false,
                                             .kept_model = ModelKept::none,
                                             .all_layers = true}
                               : ProcessStep::from_parameters(
                                     with_files_settled(process, parameters, *state.metadata), {});
    recorded.all_layers = true;
    std::string description =
        label + (positions.size() == 1 ? std::string(whole ? "" : " on all layers (1)")
                                       : " on all " + std::to_string(positions.size()) + " layers");
    if (const std::string summary = process.change_summary(recorded.parameter_set(process));
        !summary.empty()) {
        description += " (" + summary + ")";
    }
    recorded.label = description;
    HistoryStep step{.kind = StepKind::process,
                     .description = std::move(description),
                     .target = std::nullopt,
                     .process = std::move(recorded),
                     .replayable = true};
    state = std::move(work);
    recipes = std::move(pending);
    return step;
}

void Document::apply_to_all_layers(const Process& process, const ParameterSet& parameters,
                                   const ExecutionContext& context) {
    Implementation& self = implementation();
    DocumentState state = self.current();
    std::vector<detail::PendingRecipe> recipes;
    HistoryStep step = self.apply_to_all_in_state(state, process, parameters, context, recipes);
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state), std::move(step), std::move(recipes), {}});
    self.record(std::move(changes), context);
}

void Document::apply(const Process& process, const ParameterSet& parameters, const Target& target,
                     const ExecutionContext& context) {
    Implementation& self = implementation();
    DocumentState state = self.current();
    std::vector<detail::PendingRecipe> recipes;
    // A process that changes only the header acts on the document's metadata, whatever the
    // target, and one that acts on every layer on all of them, whichever is named.
    if (process.declaration().every_layer) {
        static_cast<void>(find_position(state, target.layer));
        check_not_a_mask(process, target);
    }
    HistoryStep step =
        process.declaration().header_only
            ? self.apply_to_header(state, process, parameters, context)
        : process.declaration().every_layer
            ? self.apply_to_all_in_state(state, process, parameters, context, recipes)
            : self.apply_to_state(state, process, parameters, target, context, recipes);
    std::vector<detail::Change> changes;
    changes.push_back(detail::Change{std::move(state), std::move(step), std::move(recipes), {}});
    self.record(std::move(changes), context);
}

void Document::replay(const ProcessSequence& sequence, const ExecutionContext& context,
                      const ProcessResolver& resolver) {
    implementation().replay(sequence, std::nullopt, context, resolver);
}

void Document::replay(const ProcessSequence& sequence, const Target& target,
                      const ExecutionContext& context, const ProcessResolver& resolver) {
    implementation().replay(sequence, target, context, resolver);
}

void Document::Implementation::replay(const ProcessSequence& sequence,
                                      const std::optional<Target>& target,
                                      const ExecutionContext& context,
                                      const ProcessResolver& resolver) {
    // Every step is resolved and checked before any is applied.
    struct Resolved {
        const Process* process;
        ParameterSet parameters;
        const ProcessStep* step;
    };
    std::vector<Resolved> resolved;
    resolved.reserve(sequence.steps.size());
    bool on_layer = false;
    for (const ProcessStep& step : sequence.steps) {
        const Process* process = resolver ? resolver(step.process) : find_process(step.process);
        if (process == nullptr) {
            throw ProcessError("The sequence uses the process " + in_quotes(step.process) +
                               ", which this version of Starbench does not have.");
        }
        const bool on_image = !step.selection_combination && !step.on_selection;
        if (target || !on_image || step.kept_model == ModelKept::layer || step.all_layers) {
            check_keeps_size(*process);
        }
        if (step.all_layers &&
            all_layers_exclusion(process->declaration()) != AllLayersExclusion::none) {
            throw ProcessError("The sequence applies " + process->declaration().label +
                               " to all layers, which it cannot act on at once.");
        }
        if (step.selection_combination && !process->declaration().makes_selection) {
            throw ProcessError("The sequence makes the selection with " +
                               process->declaration().label + ", which does not make a selection.");
        }
        const bool on_all = step.all_layers || process->declaration().every_layer;
        if (process->declaration().every_layer && !step.all_layers && target) {
            check_not_a_mask(*process, *target);
        }
        on_layer = on_layer || (on_image && !on_all && process->declaration().keeps_size &&
                                !process->declaration().header_only);
        ParameterSet parameters = step.parameter_set(*process);
        check_parameters(*process, parameters);
        if (const auto reason = process->unavailable_reason()) {
            throw ProcessError(*reason);
        }
        resolved.push_back(Resolved{process, std::move(parameters), &step});
    }
    if (resolved.empty()) {
        return;
    }
    // By the target rule, the target is the one it names when the replay starts; layers keep
    // their identifiers through whole-image steps, so it stays valid.
    std::optional<Target> layer_target = target;
    if (!layer_target && on_layer) {
        layer_target = default_target();
    }

    // All steps are computed on a working state and recorded together at the end, so that a
    // failure leaves the document as it was, also the identifier of the next layer, which a step
    // that keeps its model as a layer takes. (Revisions taken stay taken: a render cache may
    // have seen them.)
    DocumentState state = current();
    std::vector<detail::Change> changes;
    changes.reserve(resolved.size());
    struct NextLayerId {
        std::uint64_t& next;
        const std::uint64_t first;
        bool kept = false;
        ~NextLayerId() {
            if (!kept) {
                next = first;
            }
        }
    } next_id{next_layer_id, next_layer_id};
    const auto count = static_cast<double>(resolved.size());
    for (std::size_t i = 0; i < resolved.size(); ++i) {
        const ExecutionContext part =
            context.part(static_cast<double>(i) / count, static_cast<double>(i + 1) / count);
        const Process& process = *resolved[i].process;
        const ParameterSet& parameters = resolved[i].parameters;
        const ProcessStep& recorded = *resolved[i].step;
        std::vector<detail::PendingRecipe> recipes;
        std::vector<std::shared_ptr<const Image>> intermediates;
        HistoryStep step = [&] {
            if (recorded.selection_combination) {
                return select_in_state(state, process, parameters, *recorded.selection_combination,
                                       part, recipes, intermediates);
            }
            if (recorded.on_selection) {
                return apply_to_selection_in_state(state, process, parameters, part, recipes,
                                                   intermediates);
            }
            if (recorded.all_layers || process.declaration().every_layer) {
                return apply_to_all_in_state(state, process, parameters, part, recipes);
            }
            if (process.declaration().header_only) {
                return apply_to_header(state, process, parameters, part);
            }
            if (recorded.kept_model == ModelKept::layer) {
                return apply_as_layer(state, process, parameters, *layer_target, part, recipes);
            }
            return process.declaration().keeps_size
                       ? apply_to_state(state, process, parameters, *layer_target, part, recipes)
                       : apply_to_whole_image(state, process, parameters, part, recipes);
        }();
        changes.push_back(
            detail::Change{state, std::move(step), std::move(recipes), std::move(intermediates)});
    }
    record(std::move(changes), context);
    next_id.kept = true;
}

// --- Flattening ---

std::shared_ptr<const Image> Document::render(const ExecutionContext& context) {
    return implementation().render(context);
}

Image Document::flattened_image(const ExecutionContext& context) {
    const std::shared_ptr<const Image> composite = render(context);
    Image image = detail::copy_image(*composite, context);
    image.metadata() = metadata_for_pixels(*composite, metadata());
    return image;
}

RenderStatistics Document::last_render_statistics() const { return implementation().cache.last; }

std::size_t Document::render_cache_memory() const { return implementation().render_cache_memory(); }

std::size_t Document::render_cache_limit() const { return implementation().cache.limit; }

void Document::set_render_cache_limit(std::size_t bytes) {
    Implementation& self = implementation();
    self.cache.limit = bytes;
    static_cast<void>(self.trim_render_cache());
}

void Document::take_composites(const Document& other) {
    implementation().take_composites(other.implementation());
}

void Document::drop_render_cache() {
    Implementation& self = implementation();
    self.cache.entries.clear();
    self.cache.black.reset();
}

// --- Weights from an image ---

Image grey_weights(const Image& image, const ExecutionContext& context) {
    if (image.empty()) {
        throw DocumentError("A selection cannot be made from an empty image.");
    }
    const std::size_t channels = image.channels();
    // Every sample is written below.
    Image weights = Image::uninitialized(image.width(), image.height(), 1);
    const auto target = weights.plane(0);
    const auto limited = [](double value) {
        // NaN fails both comparisons and gives 0.
        return value >= 1.0 ? 1.0F : (value > 0.0 ? static_cast<float>(value) : 0.0F);
    };
    constexpr std::size_t samples_per_block = std::size_t{1} << 16U;
    detail::parallel_for(image.plane_size(), samples_per_block, context,
                         [&](std::size_t begin, std::size_t end) {
                             if (channels >= 3) {
                                 const auto r = image.plane(0);
                                 const auto g = image.plane(1);
                                 const auto b = image.plane(2);
                                 for (std::size_t i = begin; i < end; ++i) {
                                     // Infinities of opposite signs give NaN, which gives 0.
                                     target[i] = limited(0.2126 * static_cast<double>(r[i]) +
                                                         0.7152 * static_cast<double>(g[i]) +
                                                         0.0722 * static_cast<double>(b[i]));
                                 }
                                 return;
                             }
                             const auto first = image.plane(0);
                             for (std::size_t i = begin; i < end; ++i) {
                                 target[i] = limited(static_cast<double>(first[i]));
                             }
                         });
    return weights;
}

} // namespace starbench
