// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/process.h"

#include "starbench/data_numbers.h"
#include "starbench/flux_scale.h"
#include "starbench/gpu.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace starbench {

unsigned ExecutionContext::thread_count() const noexcept {
    if (thread_limit != 0) {
        return thread_limit;
    }
    const unsigned cores = std::thread::hardware_concurrency();
    return cores == 0 ? 1 : cores;
}

ExecutionContext ExecutionContext::part(double begin, double end) const {
    ExecutionContext result;
    result.cancel = cancel;
    result.thread_limit = thread_limit;
    result.gpu = gpu;
    result.catalogue = catalogue;
    result.images = images;
    result.headers = headers;
    result.target_name = target_name;
    result.messages = messages;
    result.cautions = cautions;
    result.findings = findings;
    result.measurements = measurements;
    result.measured = measured;
    result.immutable_input = immutable_input;
    result.waiting = waiting;
    result.composite = composite;
    result.mask = mask;
    result.approximate = approximate;
    result.measurement_selection = measurement_selection;
    result.measurement_inverted = measurement_inverted;
    if (progress) {
        result.progress = [whole = progress, begin, end](double fraction) {
            // The minimum guards against rounding above end, which would make the report of
            // fraction 1 a step backwards.
            whole(fraction >= 1.0 ? end : std::min(end, begin + fraction * (end - begin)));
        };
    }
    return result;
}

namespace {

DeclarationTranslator& declaration_translator() {
    static DeclarationTranslator translate;
    return translate;
}

/// The English declaration when a translator is set, null otherwise.
std::shared_ptr<const ProcessDeclaration> source_copy(const ProcessDeclaration& declaration) {
    return declaration_translator() ? std::make_shared<const ProcessDeclaration>(declaration)
                                    : nullptr;
}

ProcessDeclaration with_translation(ProcessDeclaration declaration) {
    const DeclarationTranslator& translate = declaration_translator();
    return translate ? translated_declaration(std::move(declaration), translate)
                     : std::move(declaration);
}

} // namespace

void set_declaration_translator(DeclarationTranslator translate) {
    declaration_translator() = std::move(translate);
}

Process::Process(ProcessDeclaration declaration)
    : declaration_(with_translation(declaration)), source_declaration_(source_copy(declaration)) {}

std::optional<std::string> Process::check(const ParameterSet& parameters) const {
    if (auto problem = check_problem(parameters)) {
        return std::move(problem->message);
    }
    return std::nullopt;
}

std::optional<ParameterProblem> Process::check_problem(const ParameterSet& parameters) const {
    if (parameters.declaration().identifier != declaration_.identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + declaration_.identifier);
    }
    return check_combination_problem(parameters);
}

std::optional<std::string> Process::check_combination(const ParameterSet& /*parameters*/) const {
    return std::nullopt;
}

std::optional<ParameterProblem>
Process::check_combination_problem(const ParameterSet& parameters) const {
    if (auto message = check_combination(parameters)) {
        return ParameterProblem{.message = std::move(*message), .position = std::nullopt};
    }
    return std::nullopt;
}

std::optional<std::string> Process::check_for(const ParameterSet& parameters,
                                              const ImageSize& size) const {
    if (auto problem = check(parameters)) {
        return problem;
    }
    return check_size(parameters, size);
}

std::optional<ParameterProblem> Process::check_problem_for(const ParameterSet& parameters,
                                                           const ImageSize& size) const {
    if (auto problem = check_problem(parameters)) {
        return problem;
    }
    if (auto message = check_size(parameters, size)) {
        return ParameterProblem{.message = std::move(*message), .position = std::nullopt};
    }
    return std::nullopt;
}

std::optional<std::string> Process::check_size(const ParameterSet& /*parameters*/,
                                               const ImageSize& /*size*/) const {
    return std::nullopt;
}

std::optional<std::string> Process::check_images(const ParameterSet& parameters,
                                                 const ImageSize& size,
                                                 std::span<const NamedImageSize> images) const {
    if (parameters.declaration().identifier != declaration_.identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + declaration_.identifier);
    }
    for (const NamedImageSize& image : images) {
        if (auto problem = check_read_image(parameters, image, size)) {
            return problem;
        }
        if (!declaration_.images_of_any_size &&
            (image.size.width != size.width || image.size.height != size.height)) {
            return source_declaration().label + ": the image " + image.name + " is " +
                   std::to_string(image.size.width) + " x " + std::to_string(image.size.height) +
                   " pixels, and the image it acts on " + std::to_string(size.width) + " x " +
                   std::to_string(size.height) +
                   ". The images must have the same size: register them onto each other first, "
                   "and crop them alike.";
        }
    }
    return std::nullopt;
}

std::shared_ptr<const OtherImageHeader> image_header_of(const ExecutionContext& context,
                                                        std::string_view name) {
    if (context.headers) {
        if (std::shared_ptr<const OtherImageHeader> header = context.headers(name)) {
            return header;
        }
    }
    if (context.images) {
        if (const std::shared_ptr<const Image> image = context.images(name)) {
            auto header = std::make_shared<OtherImageHeader>();
            header->metadata = image->metadata();
            header->width = image->width();
            header->height = image->height();
            header->channels = image->channels();
            return header;
        }
    }
    throw ProcessError("There is no image " + std::string(name) + " to read the header of.");
}

std::optional<std::string> Process::check_read_image(const ParameterSet& /*parameters*/,
                                                     const NamedImageSize& /*image*/,
                                                     const ImageSize& /*size*/) const {
    return std::nullopt;
}

std::optional<std::string> Process::unavailable_reason() const { return check_available(); }

std::optional<std::string> Process::check_available() const { return std::nullopt; }

bool Process::needs_catalogue(const ParameterSet& parameters) const {
    if (parameters.declaration().identifier != declaration_.identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + declaration_.identifier);
    }
    return declaration_.uses_catalogue && asks_catalogue(parameters);
}

bool Process::asks_catalogue(const ParameterSet& /*parameters*/) const {
    return declaration_.uses_catalogue;
}

std::vector<std::string> Process::images_read(const ParameterSet& parameters) const {
    if (parameters.declaration().identifier != declaration_.identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + declaration_.identifier);
    }
    if (!declaration_.uses_images) {
        return {};
    }
    return names_of_images(parameters);
}

bool Process::needs_images(const ParameterSet& parameters) const {
    return !images_read(parameters).empty();
}

std::vector<std::string> Process::names_of_images(const ParameterSet& /*parameters*/) const {
    return {};
}

std::optional<std::string> Process::takes_out(const ParameterSet& parameters) const {
    return part_taken_out(parameters);
}

std::optional<std::string> Process::part_taken_out(const ParameterSet& /*parameters*/) const {
    return std::nullopt;
}

bool Process::computes_on_gpu(const ParameterSet& parameters) const {
    return declaration_.gpu.has_value() && on_gpu_with(parameters);
}

bool Process::on_gpu_with(const ParameterSet& /*parameters*/) const {
    return declaration_.gpu.has_value();
}

std::optional<FittedModel> Process::fitted_model(const ParameterSet& parameters) const {
    return model_fitted(parameters);
}

std::optional<FittedModel> Process::model_fitted(const ParameterSet& /*parameters*/) const {
    return std::nullopt;
}

Image Process::apply_keeping_model(Image& image, const ParameterSet& parameters,
                                   const ExecutionContext& context) const {
    Image model;
    image = finished_with_model(image, parameters, context, model);
    context.report_progress(1.0);
    return model;
}

Image Process::result_keeping_model(const Image& image, const ParameterSet& parameters,
                                    const ExecutionContext& context, Image& model) const {
    Image made;
    Image result = finished_with_model(image, parameters, context, made);
    context.report_progress(1.0);
    model = std::move(made);
    return result;
}

Image Process::finished_with_model(const Image& image, const ParameterSet& parameters,
                                   const ExecutionContext& context, Image& model) const {
    if (!fitted_model(parameters)) {
        throw std::logic_error(declaration_.identifier +
                               ": apply_keeping_model is for parameters with a fitted model");
    }
    check_before_compute(image, parameters, context);
    Image result = compute_with_model(image, parameters, context, model);
    const auto same_size = [&](const Image& other) {
        return other.width() == image.width() && other.height() == image.height() &&
               other.channels() == image.channels();
    };
    if (!same_size(result) || !same_size(model)) {
        throw ProcessError(source_declaration().label +
                           ": internal error: the result does not have the size of the image");
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    remove_stale_flux_scale(result.metadata(), declaration_, parameters);
    return result;
}

Image Process::compute_with_model(const Image& input, const ParameterSet& parameters,
                                  const ExecutionContext& context, Image& model) const {
    const std::optional<FittedModel> fitted = fitted_model(parameters);
    Image result = compute(input, parameters, context.part(0.0, 0.5));
    model = compute(input, fitted->model, context.part(0.5, 1.0));
    return result;
}

Image Process::compute_on_gpu(const Image& /*input*/, const ParameterSet& /*parameters*/,
                              const ExecutionContext& /*context*/) const {
    throw std::logic_error(declaration_.identifier +
                           ": the declaration has a GPU implementation, but the process does not "
                           "define compute_on_gpu");
}

Image Process::compute_fast_on_gpu(const Image& /*input*/, const ParameterSet& /*parameters*/,
                                   const ExecutionContext& /*context*/) const {
    throw std::logic_error(declaration_.identifier +
                           ": the declaration has a fast GPU variant, but the process does not "
                           "define compute_fast_on_gpu");
}

Image Process::compute_reference(const Image& input, const ParameterSet& parameters,
                                 const ExecutionContext& context) const {
    return context.gpu.device != nullptr && declaration_.gpu
               ? compute_on_gpu(input, parameters, context)
               : compute(input, parameters, context);
}

Settlement Process::settle(const Image& image, const ParameterSet& parameters,
                           const ExecutionContext& context) const {
    if (needs_catalogue(parameters)) {
        check_before_compute(image, parameters, context);
        if (!declaration_.settles_catalogue) {
            return Settlement{.parameters = parameters, .metadata = std::nullopt};
        }
        return settle_with_catalogue(image, parameters, context);
    }
    if (declaration_.settles_images && needs_images(parameters)) {
        check_before_compute(image, parameters, context);
        return settle_with_images(image, parameters, context);
    }
    return Settlement{.parameters = parameters, .metadata = std::nullopt};
}

Settlement Process::settle_with_catalogue(const Image& /*image*/,
                                          const ParameterSet& /*parameters*/,
                                          const ExecutionContext& /*context*/) const {
    throw std::logic_error(declaration_.identifier +
                           ": the process asks the star catalogue, but does not define "
                           "settle_with_catalogue");
}

Settlement Process::settle_with_images(const Image& /*image*/, const ParameterSet& /*parameters*/,
                                       const ExecutionContext& /*context*/) const {
    throw std::logic_error(declaration_.identifier +
                           ": the process reads other images, but does not define "
                           "settle_with_images");
}

void Process::apply(Image& image, const ParameterSet& parameters,
                    const ExecutionContext& context) const {
    if (declaration_.header_only) {
        check_before_compute(image, parameters, context);
        // Only the header changes: the samples stay where they are, and none is copied. The
        // report before the work is the chance to cancel it.
        context.report_progress(0.0);
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        ImageMetadata metadata =
            compute_metadata(image.metadata(), parameters,
                             ImageSize{image.width(), image.height(), image.channels()});
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        image.metadata() = std::move(metadata);
        context.report_progress(1.0);
        return;
    }
    image = finished(image, parameters, context);
    context.report_progress(1.0);
}

Image Process::result_for(const Image& image, const ParameterSet& parameters,
                          const ExecutionContext& context) const {
    if (declaration_.header_only) {
        Image result = image;
        apply(result, parameters, context);
        return result;
    }
    Image result = finished(image, parameters, context);
    context.report_progress(1.0);
    return result;
}

Image Process::finished(const Image& image, const ParameterSet& parameters,
                        const ExecutionContext& context) const {
    check_before_compute(image, parameters, context);
    const bool fast = context.gpu.device != nullptr && context.gpu.accuracy == GpuAccuracy::fast &&
                      declaration_.fast_gpu;
    // Where the work goes is seen through a record of this process's own, so that the caller's
    // record learns whether this process, given the device, computed there.
    GpuUse own;
    ExecutionContext watched = context;
    GpuUse* const caller_use = context.gpu.device != nullptr ? context.gpu.use : nullptr;
    if (caller_use != nullptr) {
        watched.gpu.use = &own;
    }
    // The highest fraction reported by a run that may compute on the device, from which the CPU
    // goes on where it takes over below, so that the progress does not go back (progress is
    // reported on this thread only). The reports go on through watched's own copy of the
    // caller's function, as in every other run.
    double reported = 0.0;
    if (watched.progress && context.gpu.device != nullptr &&
        (fast || computes_on_gpu(parameters))) {
        watched.progress = [&reported, forward = std::move(watched.progress)](double fraction) {
            reported = std::max(reported, fraction);
            forward(fraction);
        };
    }
    bool left_device = false;
    std::optional<Image> computed;
    try {
        computed.emplace(fast ? compute_fast_on_gpu(image, parameters, watched)
                              : compute_reference(image, parameters, watched));
    } catch (const GpuMemoryError& error) {
        // The device refused memory it had reported free when the process decided (another
        // program took it meanwhile): the CPU computes the result, as where the device has too
        // little memory free from the start.
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        std::string reason = error.what();
        if (reason.ends_with('.')) {
            reason.pop_back();
        }
        context.report_caution(source_declaration().label + " ran on the processor: " + reason +
                               ".");
        ExecutionContext on_cpu = context;
        on_cpu.gpu = {};
        on_cpu.progress = context.part(reported, 1.0).progress;
        computed.emplace(compute(image, parameters, on_cpu));
        left_device = true;
    }
    if (caller_use != nullptr) {
        // A process that computes on the device with its parameters did so unless it handed its
        // work to the CPU (ExecutionContext::report_processor) or the device refused memory, which
        // leaves all of it to the CPU; a reservation of device memory (gpu/gpu_common.h) marks
        // work on the device as well.
        const bool processor =
            left_device || own.processor.load() || !(fast || computes_on_gpu(parameters));
        if (!left_device && (own.device.load() || !processor)) {
            caller_use->device.store(true);
        }
        if ((fast && left_device) || own.fast_fallback.load()) {
            caller_use->fast_fallback.store(true);
        }
        if (!left_device && own.reference_kernel.load()) {
            caller_use->reference_kernel.store(true);
        }
        if (processor) {
            caller_use->processor.store(true);
        }
    }
    Image result = std::move(*computed);
    const std::size_t channels = declaration_.makes_selection ? 1 : image.channels();
    if (declaration_.keeps_size &&
        (result.width() != image.width() || result.height() != image.height() ||
         result.channels() != channels)) {
        throw ProcessError(source_declaration().label +
                           ": internal error: the result does not have the size of the image");
    }
    // A cancellation requested after the last poll of the computation, for example during its
    // last progress report, still keeps the image as it was.
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    // A flux calibration in the header holds only while a sample unit stands for the same light.
    remove_stale_flux_scale(result.metadata(), declaration_, parameters);
    return result;
}

ImageMetadata Process::apply_to_metadata(const ImageMetadata& metadata,
                                         const ParameterSet& parameters, const ImageSize& size,
                                         const ExecutionContext& context) const {
    if (!declaration_.header_only) {
        throw std::logic_error(declaration_.identifier +
                               ": apply_to_metadata is for processes that change only the header");
    }
    if (const auto problem = check(parameters)) {
        throw ParameterError(*problem);
    }
    if (const auto problem = check_size(parameters, size)) {
        throw ProcessError(*problem);
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    ImageMetadata result = compute_metadata(metadata, parameters, size);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    context.report_progress(1.0);
    return result;
}

std::string Process::change_summary(const ParameterSet& parameters) const {
    return summarise_change(parameters);
}

ImageMetadata Process::compute_metadata(const ImageMetadata& /*metadata*/,
                                        const ParameterSet& /*parameters*/,
                                        const ImageSize& /*size*/) const {
    throw std::logic_error(declaration_.identifier +
                           ": the declaration says the process changes only the header, but the "
                           "process does not define compute_metadata");
}

std::string Process::summarise_change(const ParameterSet& /*parameters*/) const { return {}; }

bool Process::runs_measured(const ParameterSet& parameters, const std::any& measurement) const {
    if (parameters.declaration().identifier != declaration_.identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + declaration_.identifier);
    }
    return measurement.has_value() && can_run_measured(parameters, measurement);
}

bool Process::can_run_measured(const ParameterSet& /*parameters*/,
                               const std::any& /*measurement*/) const {
    return false;
}

void Process::check_before_compute(const Image& image, const ParameterSet& parameters,
                                   const ExecutionContext& context) const {
    if (const auto problem = check(parameters)) {
        throw ParameterError(*problem);
    }
    if (image.empty()) {
        throw ProcessError(source_declaration().label + ": there is no image to process");
    }
    if (const auto reason = check_available()) {
        throw ProcessError(*reason);
    }
    if (context.catalogue == nullptr && needs_catalogue(parameters)) {
        throw ProcessError(source_declaration().label +
                           ": these settings ask the star catalogue for the stars of the image, "
                           "or its access for a survey's map, and none was given. Run it where "
                           "the catalogue is opened for it: in the program or with "
                           "'starbench-cli apply' (--local, --cache, --offline); in Python, the "
                           "colour calibration with starbench.calibrate_colour, the flux "
                           "calibration with starbench.calibrate_flux, a survey as the reference "
                           "with starbench.remove_gradient_by_reference.");
    }
    if (!context.images) {
        if (const std::vector<std::string> names = images_read(parameters); !names.empty()) {
            std::string named;
            for (const std::string& name : names) {
                named += (named.empty() ? "" : ", ") + (name.empty() ? "(none chosen)" : name);
            }
            throw ProcessError(
                source_declaration().label + ": these settings read another image (" + named +
                "), and no images were given to read. Run it where they are "
                "given: in the program, which reads the open images, with "
                "'starbench-cli apply', which reads files, or in Python with the "
                "function that takes the images, such as starbench.fit_to_reference, or "
                "starbench.convolve_with_image for the kernel of Convolution.");
        }
    }
    if (const auto problem =
            check_size(parameters, ImageSize{image.width(), image.height(), image.channels()})) {
        throw ProcessError(*problem);
    }
    if (declaration_.assumes_unit_range && !context.composite) {
        require_unit_range(image, source_declaration().label, context);
    }
}

} // namespace starbench
