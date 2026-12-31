// SPDX-License-Identifier: GPL-3.0-or-later

// Running the engine from Python: the registry of engine calls and the interpreter's shutdown,
// progress reports, cancellation and signals, applying processes, image statistics and the
// weights of a selection made from an image. See module.cpp for the rules.

#include "binding.h"

#include <starbench/background_model_check.h>
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/convolution_kernel.h>
#include <starbench/display.h>
#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/halo_findings.h>
#include <starbench/halo_stars.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/reference_fit.h>
#include <starbench/reference_gradient.h>
#include <starbench/sample_range.h>
#include <starbench/statistics.h>
#include <starbench/stretch_curve.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <algorithm>
#include <any>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::python {

// --- Engine calls and shutdown ----------------------------------------------------------------

namespace {

struct CallRegistry {
    std::mutex mutex;
    std::condition_variable idle;
    std::vector<EngineCall*> calls;
    bool shutting_down = false;
};

/// The registry is used until the very end of the process, after static objects may have been
/// destroyed, so it is never destroyed itself.
CallRegistry& registry() {
    static auto* const instance = new CallRegistry();
    return *instance;
}

} // namespace

EngineCall::EngineCall() {
    CallRegistry& calls = registry();
    const std::lock_guard lock(calls.mutex);
    if (calls.shutting_down) {
        throw std::runtime_error("the Python interpreter is shutting down; Starbench starts no "
                                 "new work");
    }
    calls.calls.push_back(this);
}

EngineCall::~EngineCall() {
    CallRegistry& calls = registry();
    const std::lock_guard lock(calls.mutex);
    std::erase(calls.calls, this);
    if (calls.calls.empty()) {
        calls.idle.notify_all();
    }
}

void shut_down() {
    CallRegistry& calls = registry();
    {
        const py::gil_scoped_release release;
        std::unique_lock lock(calls.mutex);
        calls.shutting_down = true;
        for (EngineCall* call : calls.calls) {
            call->cancel();
        }
        calls.idle.wait(lock, [&] { return calls.calls.empty(); });
    }
    close_all_gpu_devices();
}

// --- Progress ---------------------------------------------------------------------------------

ProgressBridge::ProgressBridge(py::object callback, EngineCall& call)
    : callback_(std::move(callback)), call_(call), last_report_(std::chrono::steady_clock::now()) {
    const py::module_ threading = py::module_::import("threading");
    main_thread_ = threading.attr("current_thread")().is(threading.attr("main_thread")());
    has_callback_ = !callback_.is_none();
}

void ProgressBridge::report(double fraction) const {
    if (has_callback_) {
        callback_(fraction);
    }
}

std::function<void(double)> ProgressBridge::engine_progress() {
    return [this](double fraction) { from_engine(fraction); };
}

void ProgressBridge::from_engine(double fraction) {
    // Called by the engine without the GIL. Reports of 1 are left to the caller, which makes the
    // report of 1 once the result is in place.
    if (fraction >= 1.0 || kept_ || (!has_callback_ && !main_thread_)) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - last_report_ < report_interval) {
        return;
    }
    last_report_ = now;
    const py::gil_scoped_acquire gil;
    try {
        if (main_thread_ && PyErr_CheckSignals() != 0) {
            throw py::error_already_set();
        }
        report(fraction);
    } catch (...) {
        kept_ = std::current_exception();
        call_.cancel();
    }
}

void ProgressBridge::rethrow_kept_exception() const {
    if (kept_) {
        std::rethrow_exception(kept_);
    }
}

CallOptions call_options(long long threads, const py::object& progress) {
    if (threads < 0 ||
        static_cast<unsigned long long>(threads) > std::numeric_limits<unsigned>::max()) {
        throw py::value_error("threads must be 0 (one thread per processor core) or a positive "
                              "number of threads, not " +
                              std::to_string(threads));
    }
    if (!progress.is_none() && PyCallable_Check(progress.ptr()) == 0) {
        throw py::type_error("progress must be None or a callable that takes the fraction done, "
                             "not " +
                             py::repr(progress).cast<std::string>());
    }
    return CallOptions{.threads = static_cast<unsigned>(threads), .progress = progress};
}

ExecutionContext execution_context(const CallOptions& options, const EngineCall& call,
                                   ProgressBridge& bridge) {
    ExecutionContext context;
    context.cancel = call.cancel_flag();
    context.thread_limit = options.threads;
    context.progress = bridge.engine_progress();
    return context;
}

void collect_warnings(ExecutionContext& context, std::vector<std::string>& warnings) {
    context.findings = [&warnings](const std::any& found) {
        if (const auto* duo = std::any_cast<DuoNarrowbandFactors>(&found); duo && duo->warning) {
            warnings.push_back(*duo->warning);
        }
        if (const auto* model =
                std::any_cast<std::shared_ptr<const GradientRemovalFindings>>(&found);
            model != nullptr && *model != nullptr) {
            warnings.insert(warnings.end(), (*model)->warnings.begin(), (*model)->warnings.end());
        }
        if (const auto* range = std::any_cast<std::shared_ptr<const SampleRangeFindings>>(&found);
            range != nullptr && *range != nullptr) {
            warnings.insert(warnings.end(), (*range)->warnings.begin(), (*range)->warnings.end());
        }
        if (const auto* halo = std::any_cast<std::shared_ptr<const HaloRemovalFindings>>(&found);
            halo != nullptr && *halo != nullptr) {
            warnings.insert(warnings.end(), (*halo)->warnings.begin(), (*halo)->warnings.end());
        }
    };
}

void raise_warnings(const std::vector<std::string>& warnings) {
    for (const std::string& warning : warnings) {
        if (PyErr_WarnEx(PyExc_UserWarning, warning.c_str(), 1) != 0) {
            throw py::error_already_set();
        }
    }
}

namespace {

/// Runs work, which uses the engine on the image, with the image locked and the GIL released;
/// reports progress 0 before and 1 after (with the image unlocked), and raises the exception kept
/// by the bridge in place of the engine's (module.cpp, "Progress, cancellation and signals").
template <typename Work>
void run_on_image(PyImage& image, ProgressBridge& bridge, const Work& work) {
    {
        const ImageLock lock(image);
        bridge.report(0.0);
        try {
            const py::gil_scoped_release release;
            work();
        } catch (...) {
            bridge.rethrow_kept_exception();
            throw;
        }
        // The engine checks the cancellation flag before it puts a result in place, so an
        // exception kept from a report has made it throw. This covers an engine call that
        // completed nevertheless.
        bridge.rethrow_kept_exception();
    }
    bridge.report(1.0);
}

// --- Parameters -------------------------------------------------------------------------------

bool is_boolean(const py::handle& value) {
    if (PyBool_Check(value.ptr())) {
        return true;
    }
    const py::handle type = py::type::handle_of(value);
    const std::string module = py::str(type.attr("__module__"));
    const std::string name = py::str(type.attr("__name__"));
    return module == "numpy" && (name == "bool" || name == "bool_");
}

/// What a parameter accepts, for messages.
std::string expected_values(const ParameterDeclaration& parameter) {
    switch (parameter.type()) {
    case ParameterType::boolean:
        return "True or False";
    case ParameterType::integer:
        return "a whole number (int)";
    case ParameterType::real:
        return "a number (float or int)";
    case ParameterType::point_list:
        return "a sequence of (x, y) pairs of numbers, such as [(0, 0), (0.5, 0.6), (1, 1)]";
    case ParameterType::text:
        return "a str";
    case ParameterType::choice:
        break;
    }
    std::string options;
    for (const ChoiceOption& option : choice_options(std::get<ChoiceParameter>(parameter.kind))) {
        if (option_offered(option)) {
            options += (options.empty() ? "'" : ", '") + option.identifier + "'";
        }
    }
    return "one of the strings " + options;
}

/// The allowed range of a numeric parameter, including a separate off setting.
std::string allowed_range(const ParameterDeclaration& parameter) {
    return std::visit(
        [&](const auto& kind) -> std::string {
            using Kind = std::decay_t<decltype(kind)>;
            if constexpr (std::is_same_v<Kind, IntegerParameter> ||
                          std::is_same_v<Kind, RealParameter>) {
                if constexpr (std::is_same_v<Kind, RealParameter>) {
                    if (kind.minimum_positive > 0.0) {
                        return " is not allowed (use 0 or a real number from " +
                               parameter_value_text(parameter, kind.minimum_positive) + " to " +
                               parameter_value_text(parameter, kind.maximum) + ")";
                    }
                }
                return " is outside the allowed range " +
                       parameter_value_text(parameter, ParameterValue(kind.minimum)) + " to " +
                       parameter_value_text(parameter, ParameterValue(kind.maximum));
            } else {
                return "";
            }
        },
        parameter.kind);
}

/// Whether a Python object is a real number for a parameter: a float, an int or a numpy scalar of
/// either kind, but no bool, str or complex number.
bool is_real_number(const py::handle& value) {
    PyObject* object = value.ptr();
    return !is_boolean(value) && !PyUnicode_Check(object) && !PyComplex_Check(object) &&
           (PyFloat_Check(object) || PyIndex_Check(object) ||
            (Py_TYPE(object)->tp_as_number != nullptr &&
             Py_TYPE(object)->tp_as_number->nb_float != nullptr));
}

/// A sequence that is not a str, bytes or similar: a list, a tuple or a numpy array.
bool is_item_sequence(const py::handle& value) {
    PyObject* object = value.ptr();
    return PySequence_Check(object) != 0 && !PyUnicode_Check(object) && !PyBytes_Check(object) &&
           !PyByteArray_Check(object);
}

/// A coordinate of a point as a double. An int too large for a double becomes an infinity of
/// its sign, which the engine refuses as not finite.
double point_coordinate(const py::handle& value) {
    const double number = PyFloat_AsDouble(value.ptr());
    if (number == -1.0 && PyErr_Occurred() != nullptr) {
        if (PyErr_ExceptionMatches(PyExc_OverflowError) == 0) {
            throw py::error_already_set();
        }
        PyErr_Clear();
        const bool negative = PyObject_RichCompareBool(value.ptr(), py::int_(0).ptr(), Py_LT) == 1;
        return negative ? -std::numeric_limits<double>::infinity()
                        : std::numeric_limits<double>::infinity();
    }
    return number;
}

/// The points of a point list parameter from a sequence of (x, y) pairs, or nothing if the value
/// is not a sequence. A sequence whose items are not pairs of numbers is a ParameterError. The
/// number of points, the ranges and the order are checked by ParameterSet::set.
std::optional<std::vector<Point>> points_value(const ParameterDeclaration& parameter,
                                               const py::handle& value) {
    if (!is_item_sequence(value)) {
        return std::nullopt;
    }
    const auto sequence = py::reinterpret_borrow<py::sequence>(value);
    std::vector<Point> points;
    const std::size_t count = sequence.size();
    for (std::size_t i = 0; i < count; ++i) {
        const py::object item = sequence[i];
        const bool pair = is_item_sequence(item) && py::len(item) == 2 &&
                          is_real_number(py::reinterpret_borrow<py::sequence>(item)[0]) &&
                          is_real_number(py::reinterpret_borrow<py::sequence>(item)[1]);
        if (!pair) {
            throw ParameterError(parameter.identifier, "point " + std::to_string(i + 1) + " is " +
                                                           py::repr(item).cast<std::string>() +
                                                           ", not a pair of numbers (x, y)");
        }
        const auto coordinates = py::reinterpret_borrow<py::sequence>(item);
        points.push_back(Point{point_coordinate(coordinates[0]), point_coordinate(coordinates[1])});
    }
    return points;
}

/// The value of a parameter from Python, of the parameter's type: a bool for boolean, an int for
/// integer, a float or an int for real, a str for choice and text parameters, and a sequence of
/// (x, y) pairs of floats or ints for point list parameters (numpy scalars and arrays of these
/// kinds as well). Anything else, bool for a number included, is a ParameterError: values are
/// never converted between kinds. The range is checked by ParameterSet::set.
ParameterValue parameter_value(const ParameterDeclaration& parameter, const py::handle& value) {
    PyObject* object = value.ptr();
    const bool boolean = is_boolean(value);
    switch (parameter.type()) {
    case ParameterType::boolean:
        if (boolean) {
            return PyObject_IsTrue(object) == 1;
        }
        break;
    case ParameterType::integer:
        if (!boolean && PyIndex_Check(object)) {
            const auto index = py::reinterpret_steal<py::object>(PyNumber_Index(object));
            if (!index) {
                throw py::error_already_set();
            }
            int overflow = 0;
            const long long number = PyLong_AsLongLongAndOverflow(index.ptr(), &overflow);
            if (overflow != 0) {
                throw ParameterError(parameter.identifier, py::repr(value).cast<std::string>() +
                                                               allowed_range(parameter));
            }
            if (number == -1 && PyErr_Occurred() != nullptr) {
                throw py::error_already_set();
            }
            return std::int64_t{number};
        }
        break;
    case ParameterType::real:
        if (is_real_number(value)) {
            const double number = PyFloat_AsDouble(object);
            if (number == -1.0 && PyErr_Occurred() != nullptr) {
                if (PyErr_ExceptionMatches(PyExc_OverflowError) == 0) {
                    throw py::error_already_set();
                }
                // An int too large for a double.
                PyErr_Clear();
                throw ParameterError(parameter.identifier, py::repr(value).cast<std::string>() +
                                                               allowed_range(parameter));
            }
            return number;
        }
        break;
    case ParameterType::choice:
    case ParameterType::text:
        if (PyUnicode_Check(object)) {
            return value.cast<std::string>();
        }
        break;
    case ParameterType::point_list:
        if (auto points = points_value(parameter, value)) {
            return std::move(*points);
        }
        break;
    }
    const std::string type = py::str(py::type::handle_of(value).attr("__qualname__"));
    throw ParameterError(parameter.identifier, "expects " + expected_values(parameter) + ", got " +
                                                   py::repr(value).cast<std::string>() +
                                                   " of type " + type);
}

} // namespace

ParameterSet parameter_set(const Process& process, const py::dict& values) {
    const ProcessDeclaration& declaration = process.declaration();
    ParameterSet set = process.default_parameters();
    for (const auto& [key, value] : values) {
        const auto identifier = key.cast<std::string>();
        const ParameterDeclaration* parameter = declaration.find_parameter(identifier);
        if (parameter == nullptr) {
            std::string known;
            for (const ParameterDeclaration& candidate : declaration.parameters) {
                known += (known.empty() ? "" : ", ") + candidate.identifier;
            }
            throw ParameterError(identifier, "no such parameter in " + declaration.identifier +
                                                 (known.empty() ? " (it has no parameters)"
                                                                : " (parameters: " + known + ")"));
        }
        set.set(identifier, parameter_value(*parameter, value));
    }
    return set;
}

const Process& process_argument(const py::handle& object) {
    std::string identifier;
    if (py::isinstance<ProcessDeclaration>(object)) {
        identifier = object.cast<const ProcessDeclaration&>().identifier;
    } else if (PyUnicode_Check(object.ptr())) {
        identifier = object.cast<std::string>();
    } else {
        const std::string type = py::str(py::type::handle_of(object).attr("__qualname__"));
        throw py::type_error("process must be the identifier of a process (a str) or a "
                             "ProcessDeclaration, not " +
                             type);
    }
    const Process* process = find_process(identifier);
    if (process == nullptr) {
        throw py::key_error("no process '" + identifier + "'; starbench.processes() lists them");
    }
    return *process;
}

namespace {

// --- Processes and statistics -----------------------------------------------------------------

/// Puts the result of a process that ran on a copy of the image into the image, which has views
/// (module.cpp, "Views"). Called with the image locked; may be called without the GIL.
void put_result(PyImage& image, Image&& result) {
    Image& stored = *image.storage;
    if (result.width() == stored.width() && result.height() == stored.height() &&
        result.channels() == stored.channels()) {
        const auto samples = result.samples();
        std::copy(samples.begin(), samples.end(), stored.samples().begin());
        stored.metadata() = std::move(result.metadata());
    } else {
        image.storage = std::make_shared<Image>(std::move(result));
    }
}

/// Runs a process on the image in place; other is the image that its settings name, if they
/// name one.
void run_process(PyImage& image, const Process& process, const py::dict& parameters,
                 const std::shared_ptr<const Image>& other, const py::handle& device_object,
                 long long threads, const py::object& progress, long long max_tile_pixels,
                 const std::string& gpu_accuracy) {
    const ParameterSet set = parameter_set(process, parameters);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    const CallOptions options = call_options(threads, progress);
    if (max_tile_pixels < 0) {
        throw py::value_error("max_tile_pixels must be 0 (chosen from the device) or a positive "
                              "number of pixels, not " +
                              std::to_string(max_tile_pixels));
    }
    if (gpu_accuracy != "reference" && gpu_accuracy != "fast") {
        throw py::value_error("gpu_accuracy must be \"reference\" or \"fast\", not \"" +
                              gpu_accuracy + "\"");
    }
    EngineCall call;
    // Kept for the whole call, also if the device object is closed meanwhile, and released before
    // the call is unregistered, so that the interpreter's shutdown finds no device in use.
    const std::shared_ptr<GpuDevice> device = device_argument(device_object);
    ProgressBridge bridge(options.progress, call);
    ExecutionContext context = execution_context(options, call, bridge);
    context.gpu.device = device.get();
    context.gpu.max_tile_pixels = static_cast<std::size_t>(max_tile_pixels);
    context.gpu.accuracy = gpu_accuracy == "fast" ? GpuAccuracy::fast : GpuAccuracy::reference;
    if (other) {
        context.images = [other](std::string_view /*name*/) { return other; };
    }
    // The warnings of a check of a background model (Gradient Removal), the cautions of Halo
    // Removal, those about samples outside 0 to 1 and that of a flux calibration removed or
    // edited, kept until the GIL is held again.
    std::vector<std::string> warnings;
    collect_warnings(context, warnings);
    // Decided under the lock: no view can be made while it is held.
    run_on_image(image, bridge, [&] {
        const bool flux_calibrated = holds_flux_scale(image.storage->metadata());
        const std::string& label = process.declaration().label;
        const bool edits_header = process.declaration().header_only;
        const ImageMetadata before = edits_header ? image.storage->metadata() : ImageMetadata{};
        if (image.storage.use_count() == 1) {
            process.apply(*image.storage, set, context);
        } else {
            Image work = *image.storage;
            process.apply(work, set, context);
            put_result(image, std::move(work));
        }
        if (edits_header) {
            if (std::string text =
                    flux_scale_edited_message(before, image.storage->metadata(), label);
                !text.empty()) {
                warnings.push_back(std::move(text));
            }
        } else if (flux_calibrated && !holds_flux_scale(image.storage->metadata())) {
            warnings.push_back(flux_scale_removed_message(label));
        }
    });
    // Each as a UserWarning, once the image holds the result.
    raise_warnings(warnings);
}

void apply(const py::handle& image_object, const std::string& identifier,
           const py::dict& parameters, const py::handle& device_object, long long threads,
           const py::object& progress, long long max_tile_pixels, const std::string& gpu_accuracy) {
    PyImage& image = image_argument(image_object, "apply");
    const Process* process = find_process(identifier);
    if (process == nullptr) {
        throw py::key_error("no process '" + identifier + "'; starbench.processes() lists them");
    }
    run_process(image, *process, parameters, nullptr, device_object, threads, progress,
                max_tile_pixels, gpu_accuracy);
}

/// The process convolution with the kernel given as an image; see the docstring of
/// convolve_with_image.
void convolve_with_image(const py::handle& image_object, const py::handle& kernel_object,
                         const std::string& kernel_centre, bool remove_background,
                         bool keep_brightness, const std::string& result,
                         const py::handle& device_object, long long threads,
                         const py::object& progress, long long max_tile_pixels,
                         const std::string& gpu_accuracy) {
    PyImage& image = image_argument(image_object, "convolve_with_image");
    py::dict values;
    values["kernel"] = "image";
    // The name the messages give the kernel.
    values["kernel_image"] = "kernel";
    values["kernel_centre"] = kernel_centre;
    values["remove_background"] = remove_background;
    values["keep_brightness"] = keep_brightness;
    values["result"] = result;
    const auto kernel = std::make_shared<const Image>(image_value(kernel_object));
    run_process(image, *find_process(convolution_process_identifier), values, kernel, device_object,
                threads, progress, max_tile_pixels, gpu_accuracy);
}

/// The options of image_statistics and luminance_statistics; the mask's samples live in mask.
struct StatisticsArguments {
    StatisticsOptions options;
    Image mask;
};

StatisticsArguments statistics_arguments(const char* function, bool median, bool mad,
                                         bool average_deviation, bool biweight_midvariance,
                                         bool extreme_positions, bool noise,
                                         const py::object& region, const py::object& range,
                                         const py::object& mask, bool mask_inverted) {
    StatisticsArguments arguments;
    StatisticsOptions& options = arguments.options;
    options.compute = StatisticsSet{
        median, mad, average_deviation, biweight_midvariance, extreme_positions, noise};
    const std::string name(function);
    if (!region.is_none()) {
        const auto values = py::cast<std::vector<long long>>(region);
        if (values.size() != 4 ||
            std::any_of(values.begin(), values.end(), [](long long v) { return v < 0; })) {
            throw py::value_error(name + ": region takes (x, y, width, height) in pixels, " +
                                  "each 0 or more");
        }
        options.region = PixelRectangle{
            static_cast<std::size_t>(values[0]), static_cast<std::size_t>(values[1]),
            static_cast<std::size_t>(values[2]), static_cast<std::size_t>(values[3])};
    }
    if (!range.is_none()) {
        const auto values = py::cast<std::vector<double>>(range);
        if (values.size() != 2) {
            throw py::value_error(name + ": range takes (low, high)");
        }
        options.range = StatisticsRange{values[0], values[1]};
    }
    if (!mask.is_none()) {
        arguments.mask = image_value(mask);
        if (arguments.mask.channels() != 1) {
            throw py::value_error(name + ": mask must have one channel, the weight of each pixel");
        }
        options.mask = arguments.mask.plane(0);
        options.mask_inverted = mask_inverted;
    }
    return arguments;
}

std::vector<ChannelStatistics> statistics(const ImageObject& image_object, long long threads,
                                          const ProgressObject& progress, bool median, bool mad,
                                          bool average_deviation, bool biweight_midvariance,
                                          bool extreme_positions, bool noise,
                                          const py::object& region, const py::object& range,
                                          const py::object& mask, bool mask_inverted) {
    PyImage& image = image_argument(image_object, "image_statistics");
    const StatisticsArguments arguments = statistics_arguments(
        "image_statistics", median, mad, average_deviation, biweight_midvariance, extreme_positions,
        noise, region, range, mask, mask_inverted);
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    const ExecutionContext context = execution_context(options, call, bridge);
    std::vector<ChannelStatistics> result;
    run_on_image(image, bridge,
                 [&] { result = image_statistics(*image.storage, arguments.options, context); });
    return result;
}

ChannelStatistics statistics_of_luminance(const ImageObject& image_object, long long threads,
                                          const ProgressObject& progress, bool median, bool mad,
                                          bool average_deviation, bool biweight_midvariance,
                                          bool extreme_positions, bool noise,
                                          const py::object& region, const py::object& range,
                                          const py::object& mask, bool mask_inverted) {
    PyImage& image = image_argument(image_object, "luminance_statistics");
    const StatisticsArguments arguments = statistics_arguments(
        "luminance_statistics", median, mad, average_deviation, biweight_midvariance,
        extreme_positions, noise, region, range, mask, mask_inverted);
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    const ExecutionContext context = execution_context(options, call, bridge);
    ChannelStatistics result;
    run_on_image(image, bridge, [&] {
        result = luminance_statistics(*image.storage, arguments.options, context);
    });
    return result;
}

/// A position as (x, y), or None.
py::object position_object(const std::optional<PixelIndex>& position) {
    if (!position) {
        return py::none();
    }
    return py::make_tuple(position->x, position->y);
}

std::unique_ptr<PyImage> weights_of(const ImageObject& image_object, long long threads,
                                    const ProgressObject& progress) {
    PyImage& image = image_argument(image_object, "grey_weights");
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    const ExecutionContext context = execution_context(options, call, bridge);
    Image weights;
    run_on_image(image, bridge, [&] { weights = grey_weights(*image.storage, context); });
    return std::make_unique<PyImage>(std::move(weights));
}

std::string statistic_text(double value) { return py::repr(py::float_(value)).cast<std::string>(); }

/// The process linear_fit with the reference given as an image, or as a channel of the image
/// itself; see the docstring of fit_to_reference.
py::dict fit_to_reference(const py::handle& image_object, const py::handle& reference_object,
                          double low_limit, double high_limit, bool clip, bool apply,
                          long long threads, const py::object& progress) {
    PyImage& image = image_argument(image_object, "fit_to_reference");
    const Process& process = *find_process(linear_fit_identifier);
    py::dict values;
    std::shared_ptr<const Image> reference;
    if (py::isinstance<py::str>(reference_object)) {
        const auto channel = reference_object.cast<std::string>();
        if (channel != "red" && channel != "green" && channel != "blue") {
            throw py::value_error("reference must be an image, or \"red\", \"green\" or "
                                  "\"blue\" for a channel of the image itself, not \"" +
                                  channel + "\"");
        }
        values["fit_to"] = channel;
    } else {
        reference = std::make_shared<const Image>(image_value(reference_object));
        values["reference"] = "reference";
    }
    values["low_limit"] = low_limit;
    values["high_limit"] = high_limit;
    values["clip"] = clip;
    const ParameterSet set = parameter_set(process, values);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    ExecutionContext context = execution_context(options, call, bridge);
    if (reference) {
        context.images = [reference](std::string_view /*name*/) { return reference; };
    }
    std::vector<std::string> messages;
    context.messages = [&messages](std::string_view message) { messages.emplace_back(message); };
    std::shared_ptr<const LinearFitResult> fit;
    context.findings = [&fit](const std::any& found) {
        if (const auto* result = std::any_cast<std::shared_ptr<const LinearFitResult>>(&found)) {
            fit = *result;
        }
    };
    const auto require_fit = [&fit] {
        if (!fit) {
            throw std::runtime_error("Linear Fit did not report its fitted functions");
        }
    };
    std::optional<ParameterSet> settled;
    run_on_image(image, bridge, [&] {
        if (process.needs_images(set)) {
            // Settled on the image as it is: the lines given, as a document's history records
            // them, and applied without the reference.
            settled = process.settle(*image.storage, set, context).parameters;
            require_fit();
            if (apply) {
                ExecutionContext quiet = context;
                quiet.messages = {};
                quiet.findings = {};
                if (image.storage.use_count() == 1) {
                    process.apply(*image.storage, *settled, quiet);
                } else {
                    Image work = *image.storage;
                    process.apply(work, *settled, quiet);
                    put_result(image, std::move(work));
                }
            }
        } else {
            // A fit to a channel of the image itself fits and applies at once.
            Image work = *image.storage;
            process.apply(work, set, context);
            require_fit();
            settled = set;
            settled->set("functions", std::string("given"));
            settled->set("given_functions", linear_functions_text(fit->channels));
            if (apply) {
                put_result(image, std::move(work));
            }
        }
    });

    py::dict answer;
    py::list channels;
    for (const ChannelLinearFit& line : fit->channels) {
        py::dict channel;
        channel["offset"] = line.offset;
        channel["scale"] = line.scale;
        channel["deviation"] = line.deviation;
        channel["pairs"] = line.pairs;
        channel["pixels"] = line.pixels;
        channel["least_squares_offset"] = line.least_squares_offset;
        channel["least_squares_scale"] = line.least_squares_scale;
        channel["unchanged"] = line.unchanged;
        channels.append(channel);
    }
    answer["channels"] = channels;
    answer["reference_luminance"] = fit->reference_luminance;
    py::dict parameters;
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        parameters[py::str(parameter.identifier)] =
            parameter_value_object(settled->value(parameter.identifier));
    }
    answer["parameters"] = parameters;
    py::list texts;
    for (const std::string& message : messages) {
        texts.append(message);
    }
    answer["messages"] = texts;
    return answer;
}

/// The process reference_gradient_removal with the reference given as an image; see the
/// docstring of remove_gradient_by_reference.
py::dict remove_gradient_by_reference(const py::handle& image_object,
                                      const py::handle& reference_object, bool apply,
                                      long long threads, const py::object& progress,
                                      const py::kwargs& keywords) {
    PyImage& image = image_argument(image_object, "remove_gradient_by_reference");
    const Process& process = *find_process(reference_gradient_identifier);
    py::dict values;
    for (const auto& [key, value] : keywords) {
        values[key] = value;
    }
    if (values.contains("reference") || values.contains("model") ||
        values.contains("reference_source")) {
        throw ParameterError("the reference is the second argument (an image, or the name of a "
                             "survey such as \"halpha_survey\"), and the model is fitted against "
                             "it; apply a given model with starbench.reference_gradient_removal "
                             "instead");
    }
    // The name the messages give the reference ("the reference image covers ...").
    values["reference"] = "image";
    const ParameterSet set = parameter_set(process, values);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    auto reference = std::make_shared<const Image>(image_value(reference_object));
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    ExecutionContext context = execution_context(options, call, bridge);
    context.images = [reference](std::string_view /*name*/) { return reference; };
    std::vector<std::string> messages;
    std::vector<std::string> cautions;
    context.messages = [&messages](std::string_view message) { messages.emplace_back(message); };
    context.cautions = [&cautions](std::string_view caution) { cautions.emplace_back(caution); };
    std::optional<ParameterSet> settled;
    run_on_image(image, bridge, [&] {
        // Settled on the image as it is: the model given, as a document's history records it,
        // and applied without the reference.
        settled = process.settle(*image.storage, set, context).parameters;
        if (apply) {
            ExecutionContext quiet = context;
            quiet.messages = {};
            quiet.cautions = {};
            quiet.images = {};
            if (image.storage.use_count() == 1) {
                process.apply(*image.storage, *settled, quiet);
            } else {
                Image work = *image.storage;
                process.apply(work, *settled, quiet);
                put_result(image, std::move(work));
            }
        }
    });
    py::dict answer;
    py::dict parameters;
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        parameters[py::str(parameter.identifier)] =
            parameter_value_object(settled->value(parameter.identifier));
    }
    answer["parameters"] = parameters;
    py::list message_list;
    for (const std::string& message : messages) {
        message_list.append(message);
    }
    answer["messages"] = message_list;
    py::list caution_list;
    for (const std::string& caution : cautions) {
        caution_list.append(caution);
    }
    answer["cautions"] = caution_list;
    return answer;
}

/// What the black points of statistical_stretch clip on the image; see the docstring of
/// statistical_stretch_clipping.
py::list stretch_clipping(const py::handle& image_object, long long threads,
                          const py::object& progress, const py::kwargs& parameters) {
    PyImage& image = image_argument(image_object, "statistical_stretch_clipping");
    const Process& process = *find_process(statistical_stretch_identifier);
    const ParameterSet set = parameter_set(process, parameters);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    const ExecutionContext context = execution_context(options, call, bridge);
    BlackPointClipping clipping;
    run_on_image(image, bridge,
                 [&] { clipping = statistical_stretch_clipping(*image.storage, set, context); });
    py::list points;
    for (const BlackPointClip& clip : clipping.black_points) {
        py::dict point;
        point["subject"] = clip.subject;
        point["black_point"] = clip.black_point;
        point["clipped"] = clip.clipped;
        point["counted"] = clip.counted;
        point["share"] = clip.share();
        points.append(point);
    }
    return points;
}

/// What detail_preserving_stretch measures on the image; see the docstring of
/// detail_preserving_stretch_settings.
py::dict adaptive_stretch_settings(const py::handle& image_object, long long threads,
                                   const py::object& progress, const py::kwargs& parameters) {
    PyImage& image = image_argument(image_object, "detail_preserving_stretch_settings");
    const Process& process = *find_process(detail_preserving_stretch_identifier);
    const ParameterSet set = parameter_set(process, parameters);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    const ExecutionContext context = execution_context(options, call, bridge);
    DetailPreservingSettings settings;
    run_on_image(image, bridge, [&] {
        settings = detail_preserving_stretch_settings(*image.storage, set, context);
    });
    py::dict result;
    result["offsets"] = settings.offsets;
    result["sky"] = settings.sky;
    result["noise"] = settings.noise;
    result["black_point"] = settings.black_point;
    result["background"] = settings.background;
    result["midtone"] = settings.midtone;
    result["knee"] = settings.knee;
    result["unchanged"] = settings.unchanged;
    result["notes"] = settings.notes;
    return result;
}

/// A number of the halo's findings: None where it is NaN (not measured).
py::object halo_number(double value) {
    return std::isnan(value) ? py::object(py::none()) : py::object(py::float_(value));
}

py::list halo_numbers(const std::vector<double>& values) {
    py::list list;
    for (const double value : values) {
        list.append(halo_number(value));
    }
    return list;
}

/// What Halo Removal found about one star, for remove_halo.
py::dict halo_star(const HaloRemovalFindings& found) {
    py::dict star;
    star["index"] = found.index;
    star["order"] = found.order;
    star["given_x"] = found.given_x;
    star["given_y"] = found.given_y;
    star["same_as"] = found.same_as ? py::object(py::int_(*found.same_as)) : py::object(py::none());
    star["measured"] = found.measured;
    star["star_found"] = found.star_found;
    star["saturated"] = found.saturated;
    star["x"] = found.star_x;
    star["y"] = found.star_y;
    star["halo_x"] = found.halo_x;
    star["halo_y"] = found.halo_y;
    star["core_radius"] = found.core_radius;
    star["reach"] = found.reach;
    star["reach_automatic"] = found.reach_automatic;
    star["blend_radius"] = found.blend_radius;
    star["fitted"] = found.fitted;
    star["alpha"] = halo_number(found.alpha);
    star["r0"] = halo_number(found.r0);
    star["shared_channels"] = found.shared;
    star["shape_shared"] = found.shape_shared;
    star["amplitude_rings"] = found.amplitude_rings;
    star["shape_misfit"] = halo_number(found.shape_misfit);
    py::list channels;
    for (std::size_t c = 0; c < found.channels.size(); ++c) {
        const auto at = [c](const std::vector<double>& values) {
            return halo_number(c < values.size() ? values[c] : std::nan(""));
        };
        py::dict channel;
        channel["channel"] = found.channels[c];
        const bool has_fit = c < found.fits.size();
        channel["fitted"] = has_fit && found.fits[c].fitted;
        channel["alpha"] = halo_number(has_fit ? found.fits[c].alpha : std::nan(""));
        channel["r0"] = halo_number(has_fit ? found.fits[c].r0 : std::nan(""));
        channel["amplitude"] = at(found.amplitudes);
        channel["background"] = at(found.background);
        channel["noise"] = at(found.background_noise);
        channel["rings_capped"] = at(found.rings_capped);
        channel["pixels_clamped"] = at(found.pixels_clamped);
        channel["below_background"] = at(found.below_background);
        channel["below_background_beyond"] = at(found.below_background_beyond);
        channels.append(channel);
    }
    star["channels"] = channels;
    py::list rings;
    for (const HaloRing& ring : found.rings) {
        py::dict entry;
        entry["radius"] = ring.radius;
        entry["inner"] = ring.inner;
        entry["outer"] = ring.outer;
        entry["pixels"] = ring.pixels;
        entry["median"] = halo_numbers(ring.median);
        entry["mode"] = halo_numbers(ring.mode);
        entry["fit"] = halo_numbers(ring.fit);
        entry["noise"] = halo_numbers(ring.noise);
        entry["model"] = halo_numbers(ring.model);
        rings.append(entry);
    }
    star["rings"] = rings;
    star["warnings"] = found.warnings;
    return star;
}

/// The process halo_removal with what it found returned; see the docstring of remove_halo.
py::dict remove_halo(const py::handle& image_object, bool apply, long long threads,
                     const py::object& progress, const py::kwargs& parameters) {
    PyImage& image = image_argument(image_object, "remove_halo");
    const Process& process = *find_process(halo_removal_identifier);
    const ParameterSet set = parameter_set(process, parameters);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    ExecutionContext context = execution_context(options, call, bridge);
    std::vector<std::string> messages;
    context.messages = [&messages](std::string_view message) { messages.emplace_back(message); };
    std::shared_ptr<const HaloRemovalFindings> found;
    context.findings = [&found](const std::any& value) {
        if (const auto* halo = std::any_cast<std::shared_ptr<const HaloRemovalFindings>>(&value)) {
            found = *halo;
        }
    };
    run_on_image(image, bridge, [&] {
        Image work = *image.storage;
        process.apply(work, set, context);
        if (apply) {
            put_result(image, std::move(work));
        }
    });
    py::dict answer;
    py::list stars;
    if (found) {
        for (const HaloRemovalFindings& star : found->stars) {
            stars.append(halo_star(star));
        }
    }
    answer["stars"] = stars;
    answer["passes"] = found ? found->passes : std::size_t{0};
    answer["settled"] = found ? found->settled : false;
    answer["change"] = found ? found->change : 0.0;
    py::object shape = py::none();
    if (found && found->shape.sought) {
        py::dict entry;
        entry["used"] = found->shape.used;
        entry["stars"] = found->shape.stars;
        entry["alpha"] = halo_numbers(found->shape.alpha);
        entry["r0"] = halo_numbers(found->shape.r0);
        shape = entry;
    }
    answer["shape"] = shape;
    answer["warnings"] = found ? found->warnings : std::vector<std::string>{};
    answer["messages"] = messages;
    return answer;
}

/// The stars proposed for Halo Removal; see the docstring of propose_halo_stars.
py::list proposed_halo_stars(const py::handle& image_object, long long most, long long threads,
                             const py::object& progress) {
    PyImage& image = image_argument(image_object, "propose_halo_stars");
    if (most < 1 || most > static_cast<long long>(halo_most_stars)) {
        throw py::value_error("most must be from 1 to " + std::to_string(halo_most_stars) +
                              ", not " + std::to_string(most));
    }
    const CallOptions options = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(options.progress, call);
    const ExecutionContext context = execution_context(options, call, bridge);
    std::vector<HaloStarProposal> proposal;
    run_on_image(image, bridge, [&] {
        proposal = propose_halo_stars(*image.storage, static_cast<std::size_t>(most), context);
    });
    py::list stars;
    for (const HaloStarProposal& star : proposal) {
        py::dict entry;
        entry["x"] = star.x;
        entry["y"] = star.y;
        entry["saturated"] = star.saturated;
        entry["core_radius"] = star.core;
        entry["reach"] = star.reach;
        entry["level"] = star.level;
        stars.append(entry);
    }
    return stars;
}

} // namespace

void register_execution(py::module_& m) {
    py::class_<ChannelStatistics>(
        m, "ChannelStatistics",
        "Statistics of the samples of one channel. NaN and infinite samples are counted in "
        "non_finite_count and ignored by every other value; for a channel without finite "
        "samples, minimum, maximum, mean, standard_deviation, median and mad are NaN.")
        .def_readonly("finite_count", &ChannelStatistics::finite_count, "Number of finite samples.")
        .def_readonly("non_finite_count", &ChannelStatistics::non_finite_count,
                      "Number of NaN and infinite samples.")
        .def_readonly("minimum", &ChannelStatistics::minimum)
        .def_readonly("maximum", &ChannelStatistics::maximum)
        .def_readonly("mean", &ChannelStatistics::mean)
        .def_readonly("standard_deviation", &ChannelStatistics::standard_deviation,
                      "Population standard deviation (divided by the number of samples).")
        .def_readonly("median", &ChannelStatistics::median,
                      "Exact median; for an even number of samples the mean of the two middle "
                      "ones.")
        .def_readonly("mad", &ChannelStatistics::mad,
                      "Median absolute deviation from the median, unscaled; multiplied by "
                      "1.4826 it estimates the standard deviation of the noise.")
        .def_property_readonly(
            "count", [](const ChannelStatistics& channel) { return channel.count; },
            "Number of samples the values are of: finite_count less "
            "out_of_range_count.")
        .def_property_readonly(
            "out_of_range_count",
            [](const ChannelStatistics& channel) { return channel.out_of_range_count; },
            "Number of finite samples left out by the range; 0 without one.")
        .def_property_readonly(
            "variance", [](const ChannelStatistics& channel) { return channel.variance; },
            "Population variance, the square of standard_deviation.")
        .def_property_readonly(
            "average_deviation",
            [](const ChannelStatistics& channel) { return channel.average_deviation; },
            "Mean absolute deviation from the median, unscaled; multiplied by "
            "1.2533 (sqrt(pi / 2)) it estimates the standard deviation. NaN unless "
            "asked for.")
        .def_property_readonly(
            "biweight_midvariance",
            [](const ChannelStatistics& channel) { return channel.biweight_midvariance; },
            "Biweight midvariance with the tuning constant 9 (Beers, Flynn and "
            "Gebhardt 1990, equation 9), a variance: its square root divided by "
            "1.009179 estimates the standard deviation. NaN unless asked for.")
        .def_property_readonly(
            "noise", [](const ChannelStatistics& channel) { return channel.noise; },
            "Noise estimate from the multiresolution support: the standard deviation of "
            "the first starlet layer where no layer holds significant structure. NaN unless "
            "asked for.")
        .def_property_readonly(
            "minimum_position",
            [](const ChannelStatistics& channel) {
                return position_object(channel.minimum_position);
            },
            "The first pixel (x, y), row by row from the top left, whose sample is the minimum; "
            "None unless asked for.")
        .def_property_readonly(
            "maximum_position",
            [](const ChannelStatistics& channel) {
                return position_object(channel.maximum_position);
            },
            "The first pixel (x, y) whose sample is the maximum; None unless asked for.")
        .def_property_readonly(
            "minimum_count", [](const ChannelStatistics& channel) { return channel.minimum_count; },
            "Number of the samples measured (count) that equal the minimum; 0 without samples.")
        .def_property_readonly(
            "maximum_count", [](const ChannelStatistics& channel) { return channel.maximum_count; },
            "Number of the samples measured that equal the maximum: one is a hot pixel or a "
            "star's core, thousands a clipped image; 0 without samples.")
        .def("__repr__", [](const ChannelStatistics& channel) {
            return "<starbench.ChannelStatistics finite_count=" +
                   std::to_string(channel.finite_count) +
                   " non_finite_count=" + std::to_string(channel.non_finite_count) +
                   " minimum=" + statistic_text(channel.minimum) +
                   " maximum=" + statistic_text(channel.maximum) +
                   " mean=" + statistic_text(channel.mean) +
                   " standard_deviation=" + statistic_text(channel.standard_deviation) +
                   " median=" + statistic_text(channel.median) +
                   " mad=" + statistic_text(channel.mad) + ">";
        });

    m.def("image_statistics", &statistics, py::arg("image"), py::kw_only(), py::arg("threads") = 0,
          py::arg("progress") = py::none(), py::arg("median") = true, py::arg("mad") = true,
          py::arg("average_deviation") = false, py::arg("biweight_midvariance") = false,
          py::arg("extreme_positions") = false, py::arg("noise") = false,
          py::arg("region") = py::none(), py::arg("range") = py::none(),
          py::arg("mask") = py::none(), py::arg("mask_inverted") = false,
          "Statistics of every channel of an image, as a list of ChannelStatistics in channel "
          "order. The result does not depend on the number of threads. threads and progress work "
          "as for processes. The counts, minimum, maximum (with minimum_count and maximum_count), "
          "mean, standard deviation and variance are always computed; median, mad, "
          "average_deviation, biweight_midvariance, "
          "extreme_positions (minimum_position and maximum_position) and noise choose the "
          "others, each computed only when asked for or needed by another. region (x, y, width, "
          "height) measures a rectangle of pixels; range (low, high) leaves out the samples at "
          "or below low and at or above high (counted in out_of_range_count); mask, an image of "
          "one channel and the image's size such as the weights of a selection, measures the "
          "pixels whose weight is above 0, or below 1 with mask_inverted.");
    m.def("luminance_statistics", &statistics_of_luminance, py::arg("image"), py::kw_only(),
          py::arg("threads") = 0, py::arg("progress") = py::none(), py::arg("median") = true,
          py::arg("mad") = true, py::arg("average_deviation") = false,
          py::arg("biweight_midvariance") = false, py::arg("extreme_positions") = false,
          py::arg("noise") = false, py::arg("region") = py::none(), py::arg("range") = py::none(),
          py::arg("mask") = py::none(), py::arg("mask_inverted") = false,
          "The ChannelStatistics of the luminance 0.2126 R + 0.7152 G + 0.0722 B (ITU-R BT.709) "
          "of a colour image of three channels, as extract_luminance with kind 'luminance' gives "
          "it, with the arguments of image_statistics.");
    m.def("grey_weights", &weights_of, py::arg("image"), py::kw_only(), py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "The weights of a selection made from an image, such as another image of the same "
          "object, as a new single-channel Image of the same width and height for "
          "Document.set_selection. A single-channel image gives its samples, an image with three "
          "or more channels the luminance of its first three (0.2126 R + 0.7152 G + 0.0722 B, "
          "ITU-R BT.709), an image with two channels its first. Values are limited to 0 to 1 on "
          "purpose, since a selection holds weights; NaN gives 0. threads and progress work as "
          "for processes.");
    m.def("fit_to_reference", &fit_to_reference, py::arg("image"), py::arg("reference"),
          py::kw_only(), py::arg("low_limit") = 0.0, py::arg("high_limit") = 0.92,
          py::arg("clip") = false, py::arg("apply") = true, py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "Fits a gain and offset between two registered images, "
          "channel by channel, with the process linear_fit: the straight line y = a + b x with "
          "the least mean absolute deviation from the pairs of samples (x of the image, y of the "
          "reference) whose two samples both lie above low_limit and below high_limit, applied "
          "to the image in place (apply=False only fits). reference is a starbench.Image (or an "
          "array-like) of the image's size with as many channels, or with three for a grey "
          "image, which is fitted to their luminance; or \"red\", \"green\" or \"blue\" to fit "
          "the other channels of a colour image to that channel of its own. clip=True clips the "
          "result to 0..1. Returns a dict: channels (a dict per channel with offset, scale, "
          "deviation, pairs, pixels, least_squares_offset, least_squares_scale and unchanged), "
          "reference_luminance, parameters (those of linear_fit with functions=\"given\" and "
          "the lines: starbench.linear_fit(image, **parameters) repeats the result bit for bit "
          "without the reference) and messages (what the process reports). Raises ProcessError "
          "for images of other sizes or channels, fewer than three pairs within the limits, and "
          "the like; ParameterError for limits that are not allowed. threads and progress work "
          "as for processes.");
    m.def("convolve_with_image", &convolve_with_image, py::arg("image"), py::arg("kernel"),
          py::kw_only(), py::arg("kernel_centre") = "centroid", py::arg("remove_background") = true,
          py::arg("keep_brightness") = true, py::arg("result") = "as_computed",
          py::arg("device") = py::none(), py::arg("threads") = 0, py::arg("progress") = py::none(),
          py::arg("max_tile_pixels") = 0, py::arg("gpu_accuracy") = "reference",
          "Convolves the image in place with a kernel that is an image, such as a star cut out of "
          "an exposure: the process convolution with kernel='image'. kernel is a starbench.Image "
          "(or an array-like) with one channel, or with as many as the image, of at most 2049 x "
          "2049 pixels; it is read before the image changes. kernel_centre ('centroid' or "
          "'image_centre'), remove_background, keep_brightness and result ('as_computed', "
          "'absolute' or 'rescaled') are the parameters of convolution, with its defaults "
          "(process('convolution') describes them); device, threads, progress, max_tile_pixels "
          "and gpu_accuracy work as for processes. Raises ProcessError for a kernel that does not "
          "fit and ParameterError for parameters that are not allowed.");
    m.def("remove_halo", &remove_halo, py::arg("image"), py::kw_only(), py::arg("apply") = true,
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Removes the halos of one or more bright stars with the process halo_removal, as "
          "starbench.halo_removal does, and returns what it found. The parameters of "
          "halo_removal are given as keyword arguments (x, y, more_stars, star_shape, reach and "
          "so on); those not given keep their defaults. apply=False measures without changing "
          "the image. Returns a dict: stars (a dict per star in the order of the list, Star x "
          "and Star y first: index, order (its place in the order of measurement, the brightest "
          "first), given_x, given_y, same_as (the index of an earlier position that found the "
          "same star, else None), measured, star_found, saturated, x, y (the star's centre), "
          "halo_x, halo_y, core_radius, reach, reach_automatic, blend_radius, fitted, alpha, r0, "
          "shared_channels, shape_shared, amplitude_rings, shape_misfit, channels (a dict per "
          "channel with fitted, alpha, r0, amplitude, background, noise, rings_capped, "
          "pixels_clamped, below_background and below_background_beyond), rings (a dict per "
          "ring with radius, inner, outer, pixels and per channel median, mode, fit, noise and "
          "model) and warnings), passes, settled and change (how the stars were separated), "
          "shape (None without star_shape='shared'; else a dict with used, stars (the indices "
          "sharing it), alpha and r0 per channel), warnings (every caution of the run) and "
          "messages (what the process reports). Numbers that were not measured are None. The "
          "warnings are returned, not raised. Raises ProcessError where the process refuses "
          "the image and ParameterError for parameters that are not allowed. threads and "
          "progress work as for processes.");
    // The docstring lives as long as the module.
    static const std::string proposal_help =
        std::string("The bright stars of a linear image whose halo is worth removing, as Halo "
                    "Removal's window proposes them: at most most stars (1 to ") +
        std::to_string(halo_most_stars) +
        "), the strongest halo first. Each is a dict with x, y (the star's centre), "
        "saturated, core_radius, reach (as the process would find it) and level (the "
        "halo's height at twice the radius where its rings begin, in noise widths there; "
        "at least " +
        std::to_string(static_cast<int>(halo_worth_level)) +
        "). The image is not changed. starbench.halo_removal(image, x=s[0]['x'], "
        "y=s[0]['y'], more_stars='; '.join(f\"{t['x']}, {t['y']}\" for t in s[1:])) "
        "removes them. threads and progress work as for processes.";
    m.def("propose_halo_stars", &proposed_halo_stars, py::arg("image"), py::kw_only(),
          py::arg("most") = halo_proposed_stars, py::arg("threads") = 0,
          py::arg("progress") = py::none(), proposal_help.c_str());
    m.def("_remove_gradient_by_reference", &remove_gradient_by_reference, py::arg("image"),
          py::arg("reference"), py::kw_only(), py::arg("apply") = true, py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "starbench.remove_gradient_by_reference with a reference image.");
    m.def("statistical_stretch_clipping", &stretch_clipping, py::arg("image"), py::kw_only(),
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "What the black points of statistical_stretch would clip on the image, measured "
          "exactly as the process measures them, without changing the image. The parameters of "
          "statistical_stretch are given as keyword arguments (background_target, "
          "shadow_clipping, channels, colour_keeping); those not given keep their defaults. "
          "Returns a list with a dict per black point, in the order of the process's messages: "
          "subject ('image' for one channel; 'red', 'green', 'blue' or 'channel N' with the "
          "channels each on their own; 'linked'; 'luminance'), black_point, clipped (the finite "
          "samples above 0 at or below the black point, which the stretch makes black; pixels "
          "for the luminance), counted (the finite samples above 0 the sky is measured on) and "
          "share (clipped / counted). Raises ProcessError where the process refuses the image "
          "and ParameterError for parameters that are not allowed. threads and progress work as "
          "for processes.");
    m.def(
        "display_stretch_settings",
        [](bool strong) {
            const DisplayStretchSettings settings =
                strong ? strong_display_stretch : DisplayStretchSettings{};
            py::dict values;
            values["background_target"] = settings.background_target;
            values["shadow_clipping"] = settings.shadow_clipping;
            values["link_channels"] = settings.link_channels;
            return values;
        },
        py::kw_only(), py::arg("strong") = false,
        "The settings of the automatic display stretch of the app's image windows as parameters "
        "of auto_stretch, which gives the picture a window shows with them: the defaults, or "
        "with strong=True the stronger settings (Stronger in the window Display Stretch), for "
        "looking for faint structure and gradients. link_channels is True; set it to False for "
        "a window whose channels are stretched each by itself. "
        "starbench.apply(image, 'auto_stretch', **starbench.display_stretch_settings(strong=True)) "
        "stretches the image as such a window shows it.");
    m.def("detail_preserving_stretch_settings", &adaptive_stretch_settings, py::arg("image"),
          py::kw_only(), py::arg("threads") = 0, py::arg("progress") = py::none(),
          "What detail_preserving_stretch measures on the image and derives from it, exactly as "
          "the process does, without changing the image. The parameters of "
          "detail_preserving_stretch are given as keyword arguments; those not given keep their "
          "defaults. Returns a dict: offsets (what each channel is lowered by for a neutral sky), "
          "sky and noise (the median of the brightness's samples above 0 and its noise width), "
          "black_point, background (the sky after the black point), midtone (of the curve that "
          "brings that sky to background_target), knee (the brightness after the black point "
          "at which bright surroundings adapt the curve by half of the full amount; 0 without "
          "highlight_protection), unchanged (True where the image looks stretched already and the "
          "process leaves it) and notes (the sentences the process reports). Raises ProcessError "
          "where the process refuses the image and ParameterError for parameters that are not "
          "allowed. threads and progress work as for processes.");
    m.def("apply", &apply, py::arg("image"), py::arg("process"), py::arg("parameters"),
          py::arg("device"), py::arg("threads"), py::arg("progress"), py::arg("max_tile_pixels"),
          py::arg("gpu_accuracy"),
          "Applies a process; use starbench.apply or the process's function instead.");
}

} // namespace starbench::python
