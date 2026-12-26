// SPDX-License-Identifier: GPL-3.0-or-later

// Processes: parameter sets, the execution context, the process interface and the list of all
// processes.

#pragma once

#include <starbench/image.h>
#include <starbench/process_declaration.h>

#include <any>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// A process failed. The message says what went wrong in words a user can act on.
class ProcessError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// A parameter value or a combination of values is not allowed, or a parameter does not exist.
class ParameterError : public ProcessError {
  public:
    /// An error concerning one parameter. The message is "<parameter>: <problem>".
    ParameterError(std::string_view parameter, std::string_view problem);

    /// An error concerning the combination of several parameters.
    explicit ParameterError(std::string_view problem);

    /// Identifier of the parameter concerned; empty when the problem involves several parameters.
    [[nodiscard]] const std::string& parameter() const noexcept { return parameter_; }

    /// The problem without the parameter identifier, such as "1.5 is outside the allowed range
    /// 0 to 1".
    [[nodiscard]] const std::string& problem() const noexcept { return problem_; }

  private:
    std::string parameter_;
    std::string problem_;
};

/// A process stopped because cancellation was requested. The image was left unchanged.
class ProcessCancelled : public ProcessError {
  public:
    ProcessCancelled();
};

/// Values for the parameters of one process.
///
/// A parameter set always holds a valid value for every parameter of its declaration: values of
/// the wrong type and values outside the declared range are rejected with ParameterError and never
/// clamped, so that a value the user did not ask for is never used silently. Conditions that
/// involve several parameters are checked by the process (Process::check).
///
/// The set refers to its declaration, which must outlive it. Declarations of the processes in the
/// process list (all_processes) live as long as the program.
class ParameterSet {
  public:
    /// A set with the default value of every parameter.
    explicit ParameterSet(const ProcessDeclaration& declaration);

    [[nodiscard]] const ProcessDeclaration& declaration() const noexcept { return *declaration_; }

    /// Values in the order of the parameter declarations.
    [[nodiscard]] std::span<const ParameterValue> values() const noexcept { return values_; }

    /// The value of a parameter. Throws ParameterError if there is no such parameter.
    [[nodiscard]] const ParameterValue& value(std::string_view identifier) const;

    /// Typed access. Throws ParameterError if there is no such parameter or it has another type.
    [[nodiscard]] bool boolean(std::string_view identifier) const;
    [[nodiscard]] std::int64_t integer(std::string_view identifier) const;
    [[nodiscard]] double real(std::string_view identifier) const;
    [[nodiscard]] const std::string& choice(std::string_view identifier) const;
    [[nodiscard]] const PointList& points(std::string_view identifier) const;
    [[nodiscard]] const std::string& text(std::string_view identifier) const;

    /// Sets a value. Throws ParameterError, and leaves the set unchanged, if there is no such
    /// parameter, the value has the wrong type, a number is outside the declared range (or not
    /// finite), a choice is not one of the options, a point list has too few or too many points,
    /// a coordinate outside its range or x values that do not increase from point to point, or a
    /// text is too long, not UTF-8 or holds control characters other than tab and line breaks.
    /// A choice may also be given as a former option (ChoiceParameter::former_options): the
    /// parameter is then set to the option it is read as, and the parameters the former option
    /// names to their values. A parameter given counts as given from then on: a choice that was
    /// never given takes the option the parameter implies (ChoiceParameter::implied_by).
    void set(std::string_view identifier, const ParameterValue& value);

    /// Sets a value from text, independently of the locale of the program:
    /// - boolean: "true" or "false" (also "yes"/"no", "on"/"off", "1"/"0"; any letter case);
    /// - integer: an optional sign and digits;
    /// - real: a decimal number with '.' as decimal separator and an optional exponent, such as
    ///   "0.25", "-3" or "1e-7";
    /// - choice: the identifier of an option (or of a former option, as for set);
    /// - point list: the points as x,y with ';' between them, each coordinate a real as above,
    ///   such as "0,0; 0.25,0.3; 1,1"; spaces and tabs around the separators are allowed;
    /// - text: the text itself.
    /// Throws ParameterError as set does, and also if the text is not of the expected form.
    void set_from_text(std::string_view identifier, std::string_view text);

    /// The value as text that set_from_text reads back as the same value. Reals, also the
    /// coordinates of points, are written with the fewest digits that give back exactly the same
    /// double; points are written as "x,y" separated by "; ".
    [[nodiscard]] std::string to_text(std::string_view identifier) const;

    /// Sets are equal if they belong to processes with the same identifier and hold equal values.
    friend bool operator==(const ParameterSet& a, const ParameterSet& b);

  private:
    [[nodiscard]] std::size_t index_of(std::string_view identifier) const;

    /// Sets the parameter at the index as the former option says; leaves the set unchanged if a
    /// value it names is not valid.
    void set_former_option(std::size_t index, const FormerChoiceOption& former);
    /// The parameter at the index was given: the choices that were never given take the options
    /// it implies.
    void mark_given(std::size_t index);
    /// Throws ParameterError if a value that the option in value of the choice at the index also
    /// sets (ChoiceOption::also_sets) is not valid; run before anything of the set changes.
    void validate_option_companions(std::size_t index, const ParameterValue& value) const;
    /// The choice at the index was set: the parameters its option also sets take their values,
    /// checked before, where they were not given.
    void set_option_companions(std::size_t index);

    const ProcessDeclaration* declaration_;
    std::vector<ParameterValue> values_;
    /// Per parameter, whether it was given (set or set_from_text), for ImpliedOption; not part
    /// of the values, and not compared.
    std::vector<bool> given_;
};

/// The set that a stored set which lists no value for a parameter stands for: the defaults of the
/// declaration, but for a choice with a stored default (ChoiceParameter::stored_default) that
/// option, and for a boolean with one (BooleanParameter::stored_default) that value, given, so
/// that no option's also_sets changes it. The readers of stored sets (a process icon,
/// ProcessStep::parameter_set) start from it and set the values the stored set lists, so that a set
/// stored before a choice existed keeps its meaning after the choice's default changed.
[[nodiscard]] ParameterSet stored_defaults(const ProcessDeclaration& declaration);

/// Text of a single value of a parameter as ParameterSet::to_text writes it. Throws ParameterError
/// if the value has the wrong type for the parameter; the range is not checked.
[[nodiscard]] std::string parameter_value_text(const ParameterDeclaration& parameter,
                                               const ParameterValue& value);

/// Text of a value as ParameterSet::to_text writes it, without its declaration: the form follows
/// from the kind of the value (a string, choice or text, is written as it is).
[[nodiscard]] std::string parameter_value_text(const ParameterValue& value);

/// Whether the condition holds for these values (ParameterCondition): its own test or one of
/// its alternatives (any) holds, and all its further conditions (all) hold. A test holds while
/// its choice has one of the options, or its boolean is on or off as the test says, and that
/// parameter is used itself. Throws ParameterError if the condition names no parameter of the
/// set.
[[nodiscard]] bool condition_met(const ParameterCondition& condition,
                                 const ParameterSet& parameters);

/// Whether the parameter is used with these values (ParameterDeclaration::used_when): true for a
/// parameter without a condition and for one whose condition holds (condition_met). Throws
/// ParameterError if the condition names no parameter of the set.
[[nodiscard]] bool parameter_used(const ParameterDeclaration& parameter,
                                  const ParameterSet& parameters);

/// Whether the process of the parameters is pointwise with these values
/// (ProcessDeclaration::pointwise): it declares so, the values meet none of the conditions
/// under which it measures the image (ProcessDeclaration::measures_image_when), and its texts
/// do not make it measure the image (ProcessDeclaration::measures_image_with).
[[nodiscard]] bool pointwise_with(const ParameterSet& parameters);

/// Whether a linear image stays linear after the process of the parameters with these values:
/// it keeps linearity (ProcessDeclaration::keeps_linearity) and the values are none of those
/// with which its result counts as stretched (ProcessDeclaration::changes_linearity_with). The
/// one place that decides it for a run; the command line drops the display function of a
/// result by it.
[[nodiscard]] bool keeps_linearity_with(const ParameterSet& parameters);

/// How the process of the parameters may be previewed on a reduced copy of the image with these
/// values (ProcessDeclaration::reduced_preview): exact only while it is pointwise with them
/// (pointwise_with), scaled unless the process says these values have no counterpart on a
/// reduced copy (ProcessDeclaration::previewed_full_with), and full for a process that declares
/// nothing, exact without being pointwise with them or scaled with such values.
[[nodiscard]] ReducedPreview reduced_preview_with(const ParameterSet& parameters);

/// The parameters for a preview on a copy of the image reduced by factor (at least 1) in each
/// direction: every integer or real parameter with a scaling (ParameterDeclaration::scaling)
/// takes the value it stands for at that size, a length divided by factor, kept within its
/// range (an integer rounded to the nearest). The other values stay as they are. For a preview
/// only: a length clamped to its minimum stands for more than the full one, which the preview
/// says by being marked as reduced.
[[nodiscard]] ParameterSet reduced_parameters(const ParameterSet& parameters, double factor);

/// The largest factor by which a preview may reduce the image for the parameters: the smallest
/// value over its shortest length on a reduced copy (ParameterDeclaration::shortest_reduced) of
/// every length that has one, so that none becomes shorter there; infinity where none does. A
/// value that lies a rounding error below a whole factor counts as that factor (1.5 over 0.75
/// is 2).
[[nodiscard]] double largest_reduction(const ParameterSet& parameters);

class GpuDevice;
class StarCatalogue;

namespace detail {
class GpuMemoryReservation;
} // namespace detail

/// Where the work of runs given a GPU device went, for a caller that names the device that
/// computed (GpuExecution::use). The engine only ever sets the flags.
struct GpuUse {
    /// A process given the device computed (some of) its work there.
    std::atomic<bool> device{false};
    /// A process given the device computed on the processor instead: one that does not compute
    /// there with its parameters (Process::computes_on_gpu), or that handed its work to the CPU
    /// for the image it was given or for want of the device's memory
    /// (ExecutionContext::report_processor), or whose device refused memory while it ran.
    std::atomic<bool> processor{false};
    /// A fast computation was replaced by the reference after a device allocation failed.
    /// Its result and dependent results cannot be cached under the requested variant.
    std::atomic<bool> fast_fallback{false};
    /// A process asked for its fast variant computed on the device with its reference kernel
    /// instead, as Unsharp Mask does for settings or samples beyond the error bound of its fast
    /// kernel. The result is the reference's, within the tolerance of the fast variant; the
    /// other flags stay as they are.
    std::atomic<bool> reference_kernel{false};
};

/// Which GPU implementation of a process runs on a device: the reference, or the fast variant.
enum class GpuAccuracy {
    /// The GPU implementation of the declaration (ProcessDeclaration::gpu), within its tolerance
    /// of the CPU reference. The default: the command line, Python and MCP compute this way
    /// unless asked otherwise, so that their results are the same on every machine within that
    /// tolerance, and a program computes so every step of a process whose fast variant may not
    /// be kept (FastGpuImplementation::may_be_kept).
    reference,
    /// The fast variant (ProcessDeclaration::fast_gpu), within its larger tolerance: for previews,
    /// for the steps of a process whose fast variant may be kept, and where a caller asks for it.
    /// A process without a fast variant runs as with reference. A document keeps the result of
    /// a step computed so, as it keeps every result computed on a device, and never computes it
    /// again (Document::apply).
    fast,
};

/// Where a process runs: on the CPU, or on a GPU device.
struct GpuExecution {
    /// The device to run on; null runs the process on the CPU. Processes without a GPU
    /// implementation (ProcessDeclaration::gpu is empty) run on the CPU also when a device is
    /// given. The device must outlive the call of Process::apply; it may be used by other threads
    /// meanwhile.
    GpuDevice* device = nullptr;

    /// Most pixels of one tile, counted per channel and including the margins a process needs
    /// around each tile. 0 chooses the size from the device. A larger value than the device
    /// allows is reduced to what it allows; a value too small for the margins a process needs
    /// makes the process fail with GpuError. Results do not depend on the tile size. Dynamic Range
    /// Compression has no tiles while its planes stay on the device, and does not follow it then.
    std::size_t max_tile_pixels = 0;

    /// Which GPU implementation runs on the device; without a device the process runs on the
    /// CPU whatever this says.
    GpuAccuracy accuracy = GpuAccuracy::reference;

    /// Receives where the work went, if not null: Process::apply sets its flags for each process
    /// it computes with the device (the processes of adjustment layers included). It must
    /// outlive the call.
    GpuUse* use = nullptr;

    /// The device memory reserved for the run this work is part of (gpu/gpu_common.h,
    /// reserve_gpu_memory); the engine sets it, a caller leaves it null.
    const detail::GpuMemoryReservation* reservation = nullptr;
};

/// The header and size of another image that a process reads (ExecutionContext::headers).
struct OtherImageHeader {
    ImageMetadata metadata;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
};

/// The run a process waits for before it can start its work (ExecutionContext::waiting): an
/// external tool that uses the graphics card waits while another such run goes on; a run on a GPU
/// device waits while other runs of the program hold the device's memory it needs.
struct ExecutionWait {
    /// The identifier of the process of that run, such as "starnet_star_removal"; empty for a
    /// wait for device memory.
    std::string process;
    /// The ExecutionContext::target_name of that run; empty where it has none.
    std::string target;
    /// Whether the run waits for memory of its GPU device that other runs of the program hold
    /// or have reserved, rather than for one run (process and target are empty then).
    bool device_memory = false;

    friend bool operator==(const ExecutionWait&, const ExecutionWait&) = default;
};

/// How a process runs.
struct ExecutionContext {
    /// Receives the fraction of the work done, from 0 to 1. It is called only on the thread that
    /// called Process::apply, never concurrently, with fractions that never decrease. May be empty.
    std::function<void(double fraction)> progress;

    /// When another thread sets this flag, the process stops as soon as it can and throws
    /// ProcessCancelled. May be null.
    const std::atomic<bool>* cancel = nullptr;

    /// Most threads the process may use; 0 means one per processor core. The result on the CPU
    /// does not depend on it: every repeatable process gives the same samples, bit for bit, with
    /// any number of threads (tests/process_test.cpp checks this for every one of the list). The
    /// document history relies on it to recompute steps exactly (see history.h). Bridges
    /// (ProcessDeclaration::external_tool) leave the threads to their external program.
    unsigned thread_limit = 0;

    /// The GPU device to run on, if any, and how.
    GpuExecution gpu;

    /// The star catalogue, for a process that asks it (ProcessDeclaration::uses_catalogue);
    /// null for none, and such a process then refuses parameters that need it
    /// (Process::needs_catalogue) with a message that says so. It must outlive the call. A
    /// document keeps the result of a step that ran with a catalogue here, rather than
    /// computing it again, since what the catalogue says can change.
    const StarCatalogue* catalogue = nullptr;

    /// The other images a process reads (ProcessDeclaration::uses_images), by the names its
    /// parameters give (Process::images_read): in the program the open images, on the command
    /// line files. Returns the image, or throws ProcessError with a message for the user when
    /// there is no image of that name or it cannot be read. Empty for none, and such a process
    /// then refuses parameters that read other images. Called on the thread that called
    /// Process::apply or Process::settle. A document settles the parameters of such a step
    /// with it and keeps the settled ones, which need no other image.
    std::function<std::shared_ptr<const Image>(std::string_view name)> images;

    /// The headers and sizes of the other images that images gives, by the same names, for a
    /// process that needs what they say rather than their samples (the astrometric solutions
    /// of the fields of a mosaic): in the program the headers of the open images' documents,
    /// whose renders that images gives have none. Returns null where it does not know the name.
    /// Empty: such a process takes the header of the image that images gives (on the command
    /// line, the header of the file). Read it through image_header_of.
    std::function<std::shared_ptr<const OtherImageHeader>(std::string_view name)> headers;

    /// The name by which images and headers know the image the process acts on, where it is one
    /// of the images they can give: in the program the name of the open image, on the command
    /// line the path of the file as given; empty where it has none. A process that settles with
    /// other images (Process::settle) and keeps something for each image of a list, such as a
    /// correction for each field of a mosaic, learns by it which of them it acts on and refuses
    /// an image that is not among them. Its result must not depend on it otherwise: a document
    /// computes a settled step again without it.
    std::string target_name;

    /// Receives sentences about what the process does or found, for a log: the requests to the
    /// star catalogue, the factors a calibration fitted. Called on the thread that called
    /// Process::apply. May be empty.
    std::function<void(std::string_view message)> messages;

    /// Receives the sentences a user should not miss: the process did less than asked or
    /// something else (it left the image as it was, removed keywords it could not keep, ran on
    /// the processor although a GPU device was named), as opposed to what it measured or fitted,
    /// which goes to messages. Called on the thread that called Process::apply. If empty, these
    /// sentences go to messages, so a caller that sets only messages receives everything.
    std::function<void(std::string_view message)> cautions;

    /// Receives what the process found besides its result, for a caller that knows the process
    /// and shows it: the fit of a colour calibration with the catalogue, as a
    /// std::shared_ptr<const CatalogueColourCalibration>
    /// (starbench/catalogue_colour_calibration.h). Called on the
    /// thread that called Process::apply or Process::settle. May be empty.
    std::function<void(const std::any& found)> findings;

    /// Receives what a process that measures the image measured, in the form in which it can run
    /// with it again instead of measuring (measured, Process::runs_measured), such as the sky of
    /// each channel of Statistical Stretch. Only a process that can run so reports it, and only
    /// where it measured. Called on the thread that called Process::apply. May be empty. In a
    /// render of a document it receives what the processes of adjustment layers measured, each
    /// as a LayerFindings (starbench/document.h) that names its layer.
    std::function<void(const std::any& measurement)> measurements;

    /// What the process reported through measurements in an earlier run, for it to run with
    /// instead of measuring the image: for a preview on a reduced copy of an image, which
    /// cannot be measured as the whole image is. A process that can run with it and these
    /// parameters (Process::runs_measured) does so, and is pointwise then; every other process
    /// ignores it and measures. Where the image is the image measured, or a copy of some of its
    /// pixels (every k-th one in each direction), the result is the process's result there; on
    /// another image it is an approximation. Empty for most. In a render of a document it holds
    /// a LayerMeasurements (starbench/document.h), which gives each adjustment layer its own.
    std::any measured;

    /// Original immutable samples of the document when the process works on exactly them.
    /// Only the document sets this. A different input, including a reduced copy, needs its own
    /// identity. A weak reference lets old versions leave memory with the history.
    std::weak_ptr<const Image> immutable_input;

    /// Receives, while the process waits for its turn before it can start (an external tool that
    /// uses the graphics card waits for another such run, external_tools.h), the run it waits
    /// for, again when that changes, and nothing once its turn has come. Called on the thread
    /// that called Process::apply. May be empty.
    std::function<void(const std::optional<ExecutionWait>& run)> waiting;

    /// Set by a document when the image is the composite below an adjustment layer. The process
    /// then takes it as it is, without refusing an image that is not scaled to 0 to 1
    /// (ProcessDeclaration::assumes_unit_range): the layers below can bring a composite above 1,
    /// and a layer has to render whatever lies below it.
    bool composite = false;

    /// Set by a document when the image is a layer mask or the selection of a whole-image step
    /// (Document::apply): values from 0 to 1 that weigh what lies below, not light. A process
    /// that gives back the light its clamp against ringing changes (Rotate, Resample, Crop and
    /// Sky Grid Reprojection; starbench/layer_transform.h, "Ringing") then keeps the plain
    /// clamp, so that the values stay within 0 to 1, as a layer transform does with a mask.
    bool mask = false;

    /// Set by the quick pass of a preview, whose result stands in for the exact one only until
    /// that is computed: a process may then stop a search at the resolution of a float sample
    /// rather than of a double (the range rule of Curves), so that a dragged slider follows
    /// sooner. What it gives may differ from the exact result in the last bits of a sample.
    bool approximate = false;

    /// A one-channel map of the same dimensions as the input for processes that explicitly
    /// use the enabled selection to measure the background. Borrowed for this call only.
    const Image* measurement_selection = nullptr;
    bool measurement_inverted = false;

    [[nodiscard]] bool cancel_requested() const noexcept {
        return cancel != nullptr && cancel->load(std::memory_order_relaxed);
    }

    /// The number of threads to use: thread_limit, or the number of cores if that is 0.
    [[nodiscard]] unsigned thread_count() const noexcept;

    /// Calls progress if it is set.
    void report_progress(double fraction) const {
        if (progress) {
            progress(fraction);
        }
    }

    /// Calls messages if it is set.
    void report_message(std::string_view message) const {
        if (messages) {
            messages(message);
        }
    }

    /// Calls cautions if it is set, otherwise messages.
    void report_caution(std::string_view message) const {
        if (cautions) {
            cautions(message);
        } else if (messages) {
            messages(message);
        }
    }

    /// Calls findings if it is set.
    void report_findings(const std::any& found) const {
        if (findings) {
            findings(found);
        }
    }

    /// Calls measurements if it is set.
    void report_measurement(const std::any& measurement) const {
        if (measurements) {
            measurements(measurement);
        }
    }

    /// Says that the process given the device in gpu computes on the processor instead (for
    /// the image it was given, or for want of the device's memory): sets gpu.use's processor
    /// flag if there is one. Each GPU implementation that hands its work to the CPU calls it.
    void report_processor() const noexcept {
        if (gpu.device != nullptr && gpu.use != nullptr) {
            gpu.use->processor.store(true);
        }
    }

    /// Calls waiting if it is set.
    void report_waiting(const std::optional<ExecutionWait>& run) const {
        if (waiting) {
            waiting(run);
        }
    }

    /// A context for one part of the work, such as a measuring pass before the pass that writes
    /// the result: the same cancellation flag, thread limit and GPU settings, with the fractions
    /// 0 to 1 of the
    /// part reported as begin to end of the whole (1 exactly as end). Requires
    /// 0 <= begin <= end <= 1. Parts that follow each other with rising ranges keep the reported
    /// fractions rising.
    [[nodiscard]] ExecutionContext part(double begin, double end) const;
};

/// The header and size of the other image of that name, for a process that reads other images:
/// from the context's headers if it has them and they know the name, else from the image that
/// its images gives (its header and size). Throws ProcessError, naming the image, when neither
/// gives one; what images throws passes through.
[[nodiscard]] std::shared_ptr<const OtherImageHeader>
image_header_of(const ExecutionContext& context, std::string_view name);

/// The size of an image that a process is to act on, for checks before it runs.
struct ImageSize {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;

    friend bool operator==(const ImageSize&, const ImageSize&) = default;
};

/// Another image that a process reads (Process::images_read), by its name and size, for checks
/// before it runs (Process::check_images).
struct NamedImageSize {
    std::string name;
    ImageSize size;
};

/// A problem with a parameter set, as Process::check finds it, with the place in a text parameter
/// where it lies, for a user interface that marks it there.
struct ParameterProblem {
    /// A place in the value of a text parameter.
    struct TextPosition {
        /// Identifier of the text parameter.
        std::string parameter;
        /// Byte offset in its UTF-8 text; the length of the text for a problem at its end.
        std::size_t offset = 0;

        friend bool operator==(const TextPosition&, const TextPosition&) = default;
    };

    /// The message, the one check returns.
    std::string message;
    /// Where in a text the problem lies; empty for a problem that is not at a place in a text.
    std::optional<TextPosition> position;

    friend bool operator==(const ParameterProblem&, const ParameterProblem&) = default;
};

/// What a process that asks the star catalogue or reads other images settled for an image
/// (Process::settle).
struct Settlement {
    /// Parameters with which the process gives the same result without the catalogue and
    /// without other images.
    ParameterSet parameters;
    /// The image's metadata as the result has it, where the process changes it while it asks
    /// the catalogue (the astrometric solution of a calibration that solved the image first);
    /// nothing where it stays.
    std::optional<ImageMetadata> metadata;
};

/// The model a process fits to the image and takes off it, such as the background of a gradient
/// removal (Process::fitted_model): what a program needs to keep it beside the result, as an image
/// of its own or as a layer that does the correction.
struct FittedModel {
    /// The name of the model for an image or a layer that holds it, such as "Background".
    std::string name;
    /// The parameters with which the process gives the model itself instead of the corrected
    /// image.
    ParameterSet model;
    /// The parameters with which the process gives the correction layer: the image that, laid
    /// above the image with the blend mode Subtract (or Divide where divides is true), makes the
    /// composite the corrected image.
    ParameterSet correction;
    /// Whether the correction divides by the correction layer rather than subtracting it.
    bool divides = false;
};

/// A process: an operation on an image, described by its declaration.
///
/// Processes hold no state besides their declaration, so one instance can be used by several
/// threads at once.
class Process {
  public:
    virtual ~Process() = default;
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    Process(Process&&) = delete;
    Process& operator=(Process&&) = delete;

    [[nodiscard]] const ProcessDeclaration& declaration() const noexcept { return declaration_; }
    /// The declaration with its texts in the English of the source, as it was before the
    /// translator of set_declaration_translator; the same as declaration() without one. For a
    /// program whose interface shows another language but which gives some texts out in English
    /// all the same (the MCP server of the graphical program). Identifiers, types, ranges and
    /// defaults are those of declaration().
    [[nodiscard]] const ProcessDeclaration& source_declaration() const noexcept {
        return source_declaration_ ? *source_declaration_ : declaration_;
    }

    /// A parameter set with the defaults of this process.
    [[nodiscard]] ParameterSet default_parameters() const { return ParameterSet(declaration_); }

    /// The set a stored set that lists no value for a parameter stands for (stored_defaults).
    [[nodiscard]] ParameterSet stored_parameters() const { return stored_defaults(declaration_); }

    /// Checks conditions that involve several parameters, such as a black point below the white
    /// point. Returns a message a user can act on, or nothing if the set is acceptable. Throws
    /// ParameterError if the set belongs to another process.
    [[nodiscard]] std::optional<std::string> check(const ParameterSet& parameters) const;

    /// As check, with the place in a text parameter where the problem lies, if the process says
    /// it (such as the mistake in an expression). The message is the one check returns.
    [[nodiscard]] std::optional<ParameterProblem>
    check_problem(const ParameterSet& parameters) const;

    /// Checks the parameters for an image of the given size, before the process runs on it:
    /// first as check does, then the conditions that depend on the image, such as a rectangle
    /// that must lie inside it. Returns a message a user can act on, the same with which apply
    /// refuses such an image, or nothing if the process accepts the parameters for an image of
    /// this size (it may still fail on the samples or for want of memory). Throws ParameterError
    /// if the set belongs to another process.
    [[nodiscard]] std::optional<std::string> check_for(const ParameterSet& parameters,
                                                       const ImageSize& size) const;

    /// As check_for, with the place in a text parameter as check_problem gives it; problems that
    /// depend on the image have no place.
    [[nodiscard]] std::optional<ParameterProblem> check_problem_for(const ParameterSet& parameters,
                                                                    const ImageSize& size) const;

    /// Checks other images that these parameters read (images_read), given by their names and
    /// sizes, for an image of the given size: returns the message with which the process refuses
    /// the first that does not fit, naming it (another number of channels than the process takes
    /// for it, another width or height than the image), or nothing if they fit. Images are never
    /// resampled to fit. A user interface may say so before the process runs, with the images it
    /// has at hand; a process that reads the images checks them so itself. Throws ParameterError
    /// if the set belongs to another process.
    [[nodiscard]] std::optional<std::string>
    check_images(const ParameterSet& parameters, const ImageSize& size,
                 std::span<const NamedImageSize> images) const;
    /// Why the process cannot run on this computer now, or nothing if it can. Always nothing for
    /// the processes of Starbench itself. A bridge (ProcessDeclaration::external_tool) cannot run
    /// while its external program is not found; the message then says what to install and where
    /// to set the program's path. Cheap: it looks for the program but never runs it. apply
    /// refuses with this message before it starts.
    [[nodiscard]] std::optional<std::string> unavailable_reason() const;

    /// Whether applying the process with these parameters asks the star catalogue
    /// (ProcessDeclaration::uses_catalogue), so that the context must give one: false for every
    /// process that does not declare it, and for parameters with which such a process needs it
    /// not (a calibration whose factors are given). Throws ParameterError if the set belongs to
    /// another process.
    [[nodiscard]] bool needs_catalogue(const ParameterSet& parameters) const;

    /// The names of the other images that applying the process with these parameters reads
    /// (ProcessDeclaration::uses_images), in the order the process reads them, so that the
    /// context must give them (ExecutionContext::images): empty for every process that does not
    /// declare it, and for parameters with which such a process reads none (a linear fit whose
    /// functions are given). A name may be empty where the parameters name no image yet; the
    /// context then cannot give it. Throws ParameterError if the set belongs to another process.
    [[nodiscard]] std::vector<std::string> images_read(const ParameterSet& parameters) const;

    /// Whether these parameters read other images: images_read is not empty.
    [[nodiscard]] bool needs_images(const ParameterSet& parameters) const;

    /// For parameters that need the catalogue (needs_catalogue) or other images (needs_images):
    /// asks the catalogue of the context about the image, or reads the other images of the
    /// context, and returns parameters with which apply gives the result that applying with
    /// these would give, without the catalogue and without other images (the fitted factors of
    /// a colour calibration, the fitted functions of a linear fit). Parameters that need neither
    /// come back as they are, and so do those of a process that does not settle the images it
    /// reads (ProcessDeclaration::settles_images), which still read them, or what the catalogue
    /// says (ProcessDeclaration::settles_catalogue), which still ask it. Settled parameters may
    /// still read other images where the result needs their pixels (the weights of a continuum
    /// subtraction, which still subtracts the continuum images). A document settles a step
    /// so (Document::apply), and its history keeps the settled parameters, which it can compute
    /// again. Refuses as apply does (ParameterError, ProcessError, ProcessCancelled), and with what
    /// the catalogue answer or the other images do not allow.
    [[nodiscard]] Settlement settle(const Image& image, const ParameterSet& parameters,
                                    const ExecutionContext& context = {}) const;

    /// Applies the process to an image. The result may have another size than the input, unless
    /// the declaration says the process keeps the size.
    ///
    /// The process runs on the GPU device of the context (context.gpu.device) if there is one and
    /// the declaration says the process has a GPU implementation; otherwise it runs on the CPU.
    /// With GpuAccuracy::fast and a device, a process with a fast variant
    /// (ProcessDeclaration::fast_gpu) runs that instead. The image stays in main memory in all
    /// cases: tiles of it are copied to the device and the results copied back. The GPU result
    /// agrees with the CPU result within the tolerance of the declaration (ProcessDeclaration::gpu,
    /// or fast_gpu for the fast variant).
    ///
    /// The image is either fully processed or, if an exception is thrown (including
    /// ProcessCancelled), left exactly as it was: the result is computed into a separate image and
    /// moved into place only when it is complete. The cancellation flag is checked once more just
    /// before that, so a cancellation requested at any progress report except the last one leaves
    /// the image as it was. The last report, with fraction 1, comes after the image holds the
    /// result.
    ///
    /// Throws ParameterError if the set belongs to another process or fails the check, and
    /// ProcessError for other failures, including a process that cannot run now (with the
    /// message of unavailable_reason), an empty image and parameters that do not fit the image's
    /// size (with the message of check_for). The parameters are checked before anything else, on
    /// either path.
    ///
    /// On the GPU path, a failure of the device or the driver, or a device that cannot process the
    /// image (for example because a tile with its margins would not fit into the largest buffer
    /// the device allows), throws GpuError and leaves the image as it was. The engine does not
    /// fall back to the CPU by itself for these: whether to run the process again on the CPU, and
    /// whether to tell the user, is the caller's decision. A device with too little memory free
    /// is the exception: where it refuses memory the process asked for (GpuMemoryError, as when
    /// another program took it after the process asked what is free), apply computes the result
    /// on the CPU and says so through context.report_caution, as processes do that find too
    /// little memory free before they start.
    void apply(Image& image, const ParameterSet& parameters,
               const ExecutionContext& context = {}) const;

    /// The image that apply would make of the image, which is only read: for a caller that keeps
    /// the original, without a copy of it (but for a process that changes only the header, whose
    /// result has the same samples). Checks, reports and throws as apply does.
    [[nodiscard]] Image result_for(const Image& image, const ParameterSet& parameters,
                                   const ExecutionContext& context = {}) const;

    /// For a process that changes only the header (ProcessDeclaration::header_only): the
    /// metadata of an image of the size after the process, which apply would give the image.
    /// Checks and throws as apply does (ParameterError, ProcessError, ProcessCancelled); throws
    /// std::logic_error for any other process.
    [[nodiscard]] ImageMetadata apply_to_metadata(const ImageMetadata& metadata,
                                                  const ParameterSet& parameters,
                                                  const ImageSize& size,
                                                  const ExecutionContext& context = {}) const;

    /// A few words for what the parameters change, for the description of a history step after
    /// the label ("set FILTER, remove HISTORY"); empty where the label says enough, which is the
    /// default. Meant for a set that passed the check.
    [[nodiscard]] std::string change_summary(const ParameterSet& parameters) const;

    /// What the process takes out of the image with these parameters, as the name for a layer
    /// that holds it ("Stars"); nothing if the process takes nothing out, or if with these
    /// parameters its result is not the image without that part (a star removal that is asked
    /// for the stars alone). Where it names a part, the image before the process and its result
    /// give that part (see removed_part.h), and a program can keep it beside the result. Meant
    /// for a set that passed the check.
    [[nodiscard]] std::optional<std::string> takes_out(const ParameterSet& parameters) const;

    /// The model the process fits to the image and takes off it with these parameters (the
    /// background of Gradient Removal), with the parameters that give the model and the
    /// correction layer; nothing if the process fits no model, or if with these parameters its
    /// result is not the corrected image (a gradient removal asked for the model itself). Meant
    /// for a set that passed the check.
    [[nodiscard]] std::optional<FittedModel> fitted_model(const ParameterSet& parameters) const;

    /// Whether a run with these parameters computes the process on the GPU device it is given
    /// (ExecutionContext::gpu): false for a process without a GPU implementation
    /// (ProcessDeclaration::gpu is empty) and where its GPU implementation leaves these
    /// parameters to the CPU (Gaussian Blur beyond the kernels it smooths directly). What the
    /// device computes besides, such as the adjustment layers of a document, is not counted.
    /// Programs name the device that computed with it. Meant for a set that passed the check.
    [[nodiscard]] bool computes_on_gpu(const ParameterSet& parameters) const;

    /// apply, and in the same run the model of fitted_model: the image becomes what apply gives,
    /// bit for bit, and the returned image, with the image's metadata, is what apply with
    /// fitted_model(parameters)->model gives the image as it was. Always on the CPU. Throws
    /// std::logic_error if fitted_model(parameters) is empty, otherwise what apply throws; the
    /// image is left as it was then.
    [[nodiscard]] Image apply_keeping_model(Image& image, const ParameterSet& parameters,
                                            const ExecutionContext& context = {}) const;

    /// The image that apply_keeping_model would make of the image, which is only read, with the
    /// model in model, which is left as it was if an exception is thrown. Checks, reports and
    /// throws as apply_keeping_model does.
    [[nodiscard]] Image result_keeping_model(const Image& image, const ParameterSet& parameters,
                                             const ExecutionContext& context, Image& model) const;

    /// Whether the process can run with the measurement, one that it reported through
    /// ExecutionContext::measurements, and these parameters instead of measuring the image
    /// (ExecutionContext::measured). It is pointwise then, and on the image measured, or a copy
    /// of some of its pixels, it gives with these parameters what it gives when it measures,
    /// bit for bit on the CPU. False for a process that measures nothing or cannot run so, and
    /// for a measurement of another process or one that lacks what these parameters need (the
    /// sky of the luminance where only the channels were measured). Which parameters a
    /// measurement serves is the process's business: Statistical Stretch measures the sky, and
    /// its black point, target and colour keeping act on what it measured. Meant for a set that
    /// passed the check. Throws ParameterError if the set belongs to another process.
    [[nodiscard]] bool runs_measured(const ParameterSet& parameters,
                                     const std::any& measurement) const;

  protected:
    explicit Process(ProcessDeclaration declaration);

    /// Conditions that involve several parameters; see check. The default accepts every set.
    [[nodiscard]] virtual std::optional<std::string>
    check_combination(const ParameterSet& parameters) const;

    /// The same with the place in a text parameter where a problem lies; see check_problem. A
    /// process that can say where overrides this instead of check_combination. The default
    /// returns the message of check_combination without a place.
    [[nodiscard]] virtual std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const;

    /// Conditions that depend on the size of the image; see check_for. Called only with a set
    /// that passed the check. The default accepts every size.
    [[nodiscard]] virtual std::optional<std::string> check_size(const ParameterSet& parameters,
                                                                const ImageSize& size) const;

    /// What does not fit in one other image these parameters read, besides its width and height;
    /// see check_images, which calls it for each before it compares those. The default accepts
    /// every number of channels.
    [[nodiscard]] virtual std::optional<std::string>
    check_read_image(const ParameterSet& parameters, const NamedImageSize& image,
                     const ImageSize& size) const;

    /// Why the process cannot run now; see unavailable_reason. The default can always run.
    [[nodiscard]] virtual std::optional<std::string> check_available() const;

    /// Whether these parameters ask the star catalogue; see needs_catalogue. The default says
    /// what the declaration says (ProcessDeclaration::uses_catalogue).
    [[nodiscard]] virtual bool asks_catalogue(const ParameterSet& parameters) const;

    /// Settles parameters that ask the catalogue; see settle. Called only for a non-empty image,
    /// a set that passed the checks and asks the catalogue, and a context with a catalogue. The
    /// default throws std::logic_error: a process that asks the catalogue needs this function.
    [[nodiscard]] virtual Settlement settle_with_catalogue(const Image& image,
                                                           const ParameterSet& parameters,
                                                           const ExecutionContext& context) const;

    /// The names of the other images these parameters read; see images_read. Called only for a
    /// process that declares uses_images. The default reads none.
    [[nodiscard]] virtual std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const;

    /// Settles parameters that read other images; see settle. Called only for a non-empty
    /// image, a set that passed the checks, reads other images and asks not the catalogue, and
    /// a context that gives images. The default throws std::logic_error: a process that reads
    /// other images needs this function.
    [[nodiscard]] virtual Settlement settle_with_images(const Image& image,
                                                        const ParameterSet& parameters,
                                                        const ExecutionContext& context) const;

    /// The part the process takes out of the image; see takes_out. The default takes nothing
    /// out.
    [[nodiscard]] virtual std::optional<std::string>
    part_taken_out(const ParameterSet& parameters) const;

    /// Whether these parameters run on the device; see computes_on_gpu. The default: whether the
    /// declaration has a GPU implementation.
    [[nodiscard]] virtual bool on_gpu_with(const ParameterSet& parameters) const;

    /// The model the process fits; see fitted_model. The default fits none.
    [[nodiscard]] virtual std::optional<FittedModel>
    model_fitted(const ParameterSet& parameters) const;

    /// The result and the model of apply_keeping_model, for a non-empty input and a set that
    /// passed the check and has a fitted model. The default computes both with compute, one
    /// after the other; a process that has the model at hand while it corrects overrides it.
    [[nodiscard]] virtual Image compute_with_model(const Image& input,
                                                   const ParameterSet& parameters,
                                                   const ExecutionContext& context,
                                                   Image& model) const;

    /// For a process that changes only the header: the metadata after the process, for a set
    /// that passed the checks; see apply_to_metadata. Throws ProcessError where the parameters
    /// cannot act on this metadata. The default throws std::logic_error: a declaration that says
    /// header_only needs this function.
    [[nodiscard]] virtual ImageMetadata compute_metadata(const ImageMetadata& metadata,
                                                         const ParameterSet& parameters,
                                                         const ImageSize& size) const;

    /// The words of change_summary. The default is empty.
    [[nodiscard]] virtual std::string summarise_change(const ParameterSet& parameters) const;

    /// Whether the process runs with the measurement and these parameters; see runs_measured.
    /// The default runs with none.
    [[nodiscard]] virtual bool can_run_measured(const ParameterSet& parameters,
                                                const std::any& measurement) const;

    /// Computes the result for a non-empty input with a parameter set that passed the check. The
    /// result carries the input's metadata, changed only where the process's purpose requires it.
    /// Long loops must poll context.cancel_requested() and throw ProcessCancelled; the parallel
    /// loop helper of the engine does both.
    [[nodiscard]] virtual Image compute(const Image& input, const ParameterSet& parameters,
                                        const ExecutionContext& context) const = 0;

    /// The GPU implementation of compute, on the device context.gpu.device (never null here).
    /// Called instead of compute only for processes whose declaration has a GPU implementation;
    /// the contract is that of compute, and the result agrees with compute's within the declared
    /// tolerance. Cancellation is polled at least between tiles. Device failures are thrown as
    /// GpuError and not caught. An implementation whose error analysis does not cover some
    /// settings or images computes those with the CPU implementation, so that the tolerance
    /// holds for all of them. The default throws std::logic_error: a declaration that promises
    /// a GPU implementation needs this function.
    [[nodiscard]] virtual Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                               const ExecutionContext& context) const;

    /// The fast variant of compute on the device context.gpu.device (never null here), for
    /// previews and steps that ask for it. Called instead of compute and compute_on_gpu only
    /// with GpuAccuracy::fast and only for processes whose declaration has a fast variant; the
    /// contract is that of compute_on_gpu with the tolerance of ProcessDeclaration::fast_gpu.
    /// Settings or images that its error analysis does not cover are computed by compute_on_gpu
    /// or compute. The default throws std::logic_error: a declaration that promises a fast
    /// variant needs this function.
    [[nodiscard]] virtual Image compute_fast_on_gpu(const Image& input,
                                                    const ParameterSet& parameters,
                                                    const ExecutionContext& context) const;

    /// The reference implementation for the context: compute_on_gpu if the context names a
    /// device and the declaration has a GPU implementation, otherwise compute. For fast variants
    /// that hand settings they do not cover to the reference.
    [[nodiscard]] Image compute_reference(const Image& input, const ParameterSet& parameters,
                                          const ExecutionContext& context) const;

  private:
    /// The complete result of apply for a process that changes the samples, without the last
    /// progress report, which the caller makes once the result is in place.
    [[nodiscard]] Image finished(const Image& image, const ParameterSet& parameters,
                                 const ExecutionContext& context) const;

    /// The same for apply_keeping_model, with the model in model.
    [[nodiscard]] Image finished_with_model(const Image& image, const ParameterSet& parameters,
                                            const ExecutionContext& context, Image& model) const;

    /// The refusals of apply and settle before anything is computed.
    void check_before_compute(const Image& image, const ParameterSet& parameters,
                              const ExecutionContext& context) const;

    ProcessDeclaration declaration_;
    /// The English declaration, kept only when a translator changed the texts.
    std::shared_ptr<const ProcessDeclaration> source_declaration_;
};

/// All processes, in the order of the process list. They live as long as the program.
[[nodiscard]] std::span<const Process* const> all_processes();

/// Sets how processes give the texts of their declarations, for a program that shows them in
/// another language than English: each process made afterwards passes its declaration through
/// translated_declaration with it. Call it once at the start, before the first call of
/// all_processes or find_process, which make the processes of the list; it is not safe while
/// processes are made on other threads. Without a translator the texts are the English ones, as
/// on the command line and in Python.
void set_declaration_translator(DeclarationTranslator translate);

/// The process with the given identifier, or nullptr.
[[nodiscard]] const Process* find_process(std::string_view identifier);

} // namespace starbench
