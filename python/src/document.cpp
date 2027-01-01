// SPDX-License-Identifier: GPL-3.0-or-later

// starbench.Document: the engine's document (starbench/document.h) for Python, a stack of layers
// with masks and blend modes, a selection and one history with undo and redo; and the snapshots
// it hands out: Layer, Selection, Target and HistoryStep. See module.cpp ("Documents") for the
// rules on lifetimes, locks and threads.

#include "binding.h"

#include <starbench/brush.h>
#include <starbench/document.h>
#include <starbench/gradient.h>
#include <starbench/history.h>
#include <starbench/image_io.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/mask_image.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/process_sequence.h>
#include <starbench/project_file.h>
#include <starbench/selection_shape.h>
#include <starbench/similarity.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

// --- The document object and its lock ---------------------------------------------------------

/// The object behind starbench.Document. The document is read and changed only while a
/// DocumentLock of this object is held.
class PyDocument {
  public:
    explicit PyDocument(Document made) : document(std::move(made)) {}

    PyDocument(const PyDocument&) = delete;
    PyDocument& operator=(const PyDocument&) = delete;
    PyDocument(PyDocument&&) = delete;
    PyDocument& operator=(PyDocument&&) = delete;
    ~PyDocument() = default;

    Document document;

  private:
    friend class DocumentLock;
    std::mutex mutex_;
    /// The thread that holds mutex_, or the default id (as PyImage).
    std::atomic<std::thread::id> holder_{};
};

/// Holds the lock of a PyDocument for one operation, as ImageLock does for an image: construct it
/// with the GIL held; it waits for another thread with the GIL released, and throws
/// std::runtime_error (RuntimeError in Python) if the calling thread holds the lock already.
class DocumentLock {
  public:
    explicit DocumentLock(PyDocument& document) : document_(document) {
        const auto self = std::this_thread::get_id();
        if (!document.mutex_.try_lock()) {
            if (document.holder_.load() == self) {
                throw std::runtime_error(
                    "the document is busy in this thread and cannot be used before that has "
                    "finished (a progress callback must not use the document it reports on)");
            }
            const py::gil_scoped_release release;
            document.mutex_.lock();
        }
        document.holder_.store(self);
    }
    ~DocumentLock() {
        document_.holder_.store(std::thread::id{});
        document_.mutex_.unlock();
    }
    DocumentLock(const DocumentLock&) = delete;
    DocumentLock& operator=(const DocumentLock&) = delete;
    DocumentLock(DocumentLock&&) = delete;
    DocumentLock& operator=(DocumentLock&&) = delete;

  private:
    PyDocument& document_;
};

/// Reads the document under its lock, with the GIL held (for results that are Python objects).
template <typename Read> auto read(PyDocument& document, const Read& reader) {
    const DocumentLock lock(document);
    return reader(std::as_const(document.document));
}

/// Changes the document under its lock with the GIL released: for the changes that take no
/// execution options. They are registered as engine calls, so that the interpreter's shutdown
/// waits for them.
template <typename Change> auto change(PyDocument& document, const Change& changer) {
    const EngineCall call;
    const DocumentLock lock(document);
    const py::gil_scoped_release release;
    return changer(document.document);
}

// --- Execution options --------------------------------------------------------------------------

struct Options {
    CallOptions call;
    std::size_t max_tile_pixels = 0;
};

Options options(long long threads, const py::object& progress, long long max_tile_pixels) {
    Options checked{.call = call_options(threads, progress)};
    if (max_tile_pixels < 0) {
        throw py::value_error("max_tile_pixels must be 0 (chosen from the device) or a positive "
                              "number of pixels, not " +
                              std::to_string(max_tile_pixels));
    }
    checked.max_tile_pixels = static_cast<std::size_t>(max_tile_pixels);
    return checked;
}

GpuAccuracy accuracy_argument(const std::string& gpu_accuracy) {
    if (gpu_accuracy != "reference" && gpu_accuracy != "fast") {
        throw py::value_error("gpu_accuracy must be \"reference\" or \"fast\", not \"" +
                              gpu_accuracy + "\"");
    }
    return gpu_accuracy == "fast" ? GpuAccuracy::fast : GpuAccuracy::reference;
}

/// One engine call on a document with execution options: the registered call, the device kept
/// for the call's duration, the progress bridge and the context. Construct and destroy it with
/// the GIL held. The members are destroyed in reverse order, so the device is released before
/// the call is unregistered (as in execution.cpp).
class DocumentCall {
  public:
    DocumentCall(const Options& checked, const py::handle& device_object)
        : device(device_argument(device_object)), bridge(checked.call.progress, call),
          context(execution_context(checked.call, call, bridge)) {
        context.gpu.device = device.get();
        context.gpu.max_tile_pixels = checked.max_tile_pixels;
    }

    EngineCall call;
    std::shared_ptr<GpuDevice> device;
    ProgressBridge bridge;
    ExecutionContext context;
};

/// Runs work on the document with its lock held and the GIL released; reports progress 0 before
/// and 1 after (with the document unlocked), and raises the exception kept by the bridge in
/// place of the engine's, as run_on_image does for images.
template <typename Work> void run(PyDocument& document, DocumentCall& call, const Work& work) {
    {
        const DocumentLock lock(document);
        call.bridge.report(0.0);
        try {
            const py::gil_scoped_release release;
            work(document.document, std::as_const(call.context));
        } catch (...) {
            call.bridge.rethrow_kept_exception();
            throw;
        }
        call.bridge.rethrow_kept_exception();
    }
    call.bridge.report(1.0);
}

// --- Names --------------------------------------------------------------------------------------

std::string type_name(const py::handle& object) {
    return py::str(py::type::handle_of(object).attr("__qualname__")).cast<std::string>();
}

std::string kind_name(LayerKind kind) {
    switch (kind) {
    case LayerKind::pixel:
        return "pixel";
    case LayerKind::adjustment:
        return "adjustment";
    case LayerKind::group:
        return "group";
    }
    return "pixel";
}

std::string part_name(TargetPart part) { return part == TargetPart::pixels ? "pixels" : "mask"; }

TargetPart part_argument(const std::string& name) {
    if (name == "pixels") {
        return TargetPart::pixels;
    }
    if (name == "mask") {
        return TargetPart::mask;
    }
    throw py::value_error("the part of a target is 'pixels' or 'mask', not '" + name + "'");
}

constexpr std::array combination_names{
    std::pair{SelectionCombination::replace, "replace"},
    std::pair{SelectionCombination::add, "add"},
    std::pair{SelectionCombination::subtract, "subtract"},
    std::pair{SelectionCombination::intersect, "intersect"},
};

SelectionCombination combination_argument(const std::string& name) {
    for (const auto& [combination, combination_name] : combination_names) {
        if (name == combination_name) {
            return combination;
        }
    }
    throw py::value_error("combination must be 'replace', 'add', 'subtract' or 'intersect', not '" +
                          name + "'");
}

std::string combination_name(SelectionCombination combination) {
    for (const auto& [value, name] : combination_names) {
        if (value == combination) {
            return name;
        }
    }
    return "replace";
}

constexpr std::array kept_model_names{
    std::pair{ModelKept::none, "none"},
    std::pair{ModelKept::separate_image, "separate_image"},
    std::pair{ModelKept::layer, "layer"},
};

std::string kept_model_name(ModelKept kept) {
    for (const auto& [value, name] : kept_model_names) {
        if (value == kept) {
            return name;
        }
    }
    return "none";
}

ModelKept kept_model_argument(const std::string& name) {
    for (const auto& [value, word] : kept_model_names) {
        if (name == word) {
            return value;
        }
    }
    throw py::value_error("keep_model must be 'none', 'separate_image' or 'layer', not '" + name +
                          "'");
}

constexpr std::array step_kind_names{
    std::pair{StepKind::process, "process"},
    std::pair{StepKind::whole_image_process, "whole_image_process"},
    std::pair{StepKind::add_layer, "add_layer"},
    std::pair{StepKind::remove_layer, "remove_layer"},
    std::pair{StepKind::move_layer, "move_layer"},
    std::pair{StepKind::duplicate_layer, "duplicate_layer"},
    std::pair{StepKind::rename_layer, "rename_layer"},
    std::pair{StepKind::set_opacity, "set_opacity"},
    std::pair{StepKind::set_blend_mode, "set_blend_mode"},
    std::pair{StepKind::set_mask, "set_mask"},
    std::pair{StepKind::remove_mask, "remove_mask"},
    std::pair{StepKind::set_adjustment_parameters, "set_adjustment_parameters"},
    std::pair{StepKind::set_selection, "set_selection"},
    std::pair{StepKind::clear_selection, "clear_selection"},
    std::pair{StepKind::invert_selection, "invert_selection"},
    std::pair{StepKind::set_metadata, "set_metadata"},
    std::pair{StepKind::select_by_process, "select_by_process"},
    std::pair{StepKind::process_on_selection, "process_on_selection"},
    std::pair{StepKind::switch_selection, "switch_selection"},
    std::pair{StepKind::flatten_adjustment_layer, "flatten_adjustment_layer"},
    std::pair{StepKind::merge_down, "merge_down"},
    std::pair{StepKind::flatten_image, "flatten_image"},
    std::pair{StepKind::paint, "paint"},
    std::pair{StepKind::gradient, "gradient"},
    std::pair{StepKind::fill, "fill"},
    std::pair{StepKind::transform_layer, "transform_layer"},
    std::pair{StepKind::add_group, "add_group"},
    std::pair{StepKind::group_layer, "group_layer"},
    std::pair{StepKind::ungroup, "ungroup"},
    std::pair{StepKind::merge_group, "merge_group"},
    std::pair{StepKind::clip_layer, "clip_layer"},
    std::pair{StepKind::release_layer, "release_layer"},
};

std::string step_kind_name(StepKind kind) {
    for (const auto& [value, name] : step_kind_names) {
        if (value == kind) {
            return name;
        }
    }
    throw std::logic_error("a history step of a kind without a name");
}

std::string blend_mode_list() {
    std::string list;
    for (const BlendMode mode : all_blend_modes()) {
        list += (list.empty() ? "'" : ", '") + std::string(blend_mode_identifier(mode)) + "'";
    }
    return list;
}

BlendMode blend_mode_argument(const py::handle& value) {
    if (!PyUnicode_Check(value.ptr())) {
        throw py::type_error("a blend mode is given by its identifier (a str), not " +
                             type_name(value));
    }
    const auto identifier = value.cast<std::string>();
    if (const auto mode = find_blend_mode(identifier)) {
        return *mode;
    }
    throw py::value_error("there is no blend mode '" + identifier + "'; the modes are " +
                          blend_mode_list());
}

// --- Arguments ----------------------------------------------------------------------------------

/// The identifier of a layer as a Python int.
py::int_ id_object(LayerId id) { return py::int_(static_cast<std::uint64_t>(id)); }

/// The identifier of a layer given as an int, or nothing if the object is an int that cannot be
/// an identifier (negative or beyond 64 bits). Throws TypeError for anything but an int (a bool
/// is none) and a Layer.
std::optional<LayerId> layer_id(const py::handle& object) {
    if (py::isinstance<Layer>(object)) {
        return object.cast<const Layer&>().id();
    }
    if (PyBool_Check(object.ptr()) || PyIndex_Check(object.ptr()) == 0) {
        throw py::type_error("a layer is given by its identifier (an int) or a starbench.Layer, "
                             "not " +
                             type_name(object));
    }
    const auto index = py::reinterpret_steal<py::object>(PyNumber_Index(object.ptr()));
    if (!index) {
        throw py::error_already_set();
    }
    const unsigned long long number = PyLong_AsUnsignedLongLong(index.ptr());
    if (PyErr_Occurred() != nullptr) {
        PyErr_Clear();
        return std::nullopt;
    }
    return LayerId{static_cast<std::uint64_t>(number)};
}

/// The layer named by an argument. An int that cannot be an identifier is refused as the engine
/// refuses an unknown one.
LayerId layer_argument(const py::handle& object) {
    if (const auto id = layer_id(object)) {
        return *id;
    }
    throw DocumentError("The document has no layer with identifier " +
                        py::repr(object).cast<std::string>() + ".");
}

/// The layers named by an argument: an iterable of ints and Layers.
std::vector<LayerId> layers_argument(const LayersObject& objects) {
    std::vector<LayerId> ids;
    for (const py::handle object : py::iter(objects)) {
        ids.push_back(layer_argument(object));
    }
    return ids;
}

/// A position in the stack or the history: an int from 0 on.
std::size_t position_argument(long long position, const char* what) {
    if (position < 0) {
        throw DocumentError(std::string(what) + " " + std::to_string(position) +
                            " is outside the document: positions count from 0.");
    }
    return static_cast<std::size_t>(position);
}

/// A point of a polygon or lasso: a pair of numbers (not bools or strings).
ShapePoint shape_point(const py::handle& item, std::size_t index) {
    const auto refuse = [&] {
        return py::type_error("point " + std::to_string(index + 1) + " is " +
                              py::repr(item).cast<std::string>() +
                              ", not a pair of numbers (x, y)");
    };
    if (PySequence_Check(item.ptr()) == 0 || PyUnicode_Check(item.ptr()) ||
        PyBytes_Check(item.ptr()) || py::len(item) != 2) {
        throw refuse();
    }
    const auto pair = py::reinterpret_borrow<py::sequence>(item);
    std::array<double, 2> coordinates{};
    for (std::size_t i = 0; i < 2; ++i) {
        const py::object coordinate = pair[i];
        PyObject* raw = coordinate.ptr();
        if (PyBool_Check(raw) || PyUnicode_Check(raw) || PyComplex_Check(raw) ||
            (PyFloat_Check(raw) == 0 && PyIndex_Check(raw) == 0 &&
             (Py_TYPE(raw)->tp_as_number == nullptr ||
              Py_TYPE(raw)->tp_as_number->nb_float == nullptr))) {
            throw refuse();
        }
        const double value = PyFloat_AsDouble(raw);
        if (value == -1.0 && PyErr_Occurred() != nullptr) {
            if (PyErr_ExceptionMatches(PyExc_OverflowError) == 0) {
                throw py::error_already_set();
            }
            // An int too large for a double: an infinity, which the document refuses.
            PyErr_Clear();
            const bool negative = PyObject_RichCompareBool(raw, py::int_(0).ptr(), Py_LT) == 1;
            coordinates.at(i) = negative ? -std::numeric_limits<double>::infinity()
                                         : std::numeric_limits<double>::infinity();
        } else {
            coordinates.at(i) = value;
        }
    }
    return ShapePoint{coordinates[0], coordinates[1]};
}

std::vector<ShapePoint> shape_points(const py::handle& points) {
    if (PySequence_Check(points.ptr()) == 0 || PyUnicode_Check(points.ptr()) ||
        PyBytes_Check(points.ptr())) {
        throw py::type_error("points must be a sequence of (x, y) pairs of numbers, not " +
                             type_name(points));
    }
    const auto sequence = py::reinterpret_borrow<py::sequence>(points);
    std::vector<ShapePoint> result;
    const std::size_t count = sequence.size();
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        result.push_back(shape_point(sequence[i], i));
    }
    return result;
}

// --- Snapshots ----------------------------------------------------------------------------------

py::dict parameters_dict(const ParameterSet& parameters) {
    py::dict result;
    const auto values = parameters.values();
    const auto& declarations = parameters.declaration().parameters;
    for (std::size_t i = 0; i < values.size(); ++i) {
        result[py::str(declarations[i].identifier)] = parameter_value_object(values[i]);
    }
    return result;
}

std::string layer_repr(const Layer& layer) {
    std::string text =
        "<starbench.Layer " + std::to_string(static_cast<std::uint64_t>(layer.id())) + " " +
        py::repr(py::str(layer.name())).cast<std::string>() + ": " + kind_name(layer.kind());
    if (layer.process() != nullptr) {
        text += " (" + layer.process()->declaration().identifier + ")";
    }
    if (!layer.visible()) {
        text += ", hidden";
    }
    if (layer.opacity() != 1.0) {
        text += ", opacity " + py::repr(py::float_(layer.opacity())).cast<std::string>();
    }
    if (layer.blend_mode() != BlendMode::normal) {
        text += ", " + std::string(blend_mode_identifier(layer.blend_mode()));
    }
    if (layer.clipped()) {
        text += ", clipped";
    }
    if (layer.mask()) {
        text += layer.mask_enabled() ? ", mask" : ", mask off";
    }
    return text + ">";
}

std::string target_repr(const Target& target) {
    return "Target(" + std::to_string(static_cast<std::uint64_t>(target.layer)) + ", '" +
           part_name(target.part) + "')";
}

// --- Document functions -------------------------------------------------------------------------

std::unique_ptr<PyDocument> make_document(const SamplesObject& image,
                                          const py::object& history_storage) {
    std::optional<HistoryStorage> storage;
    if (!history_storage.is_none()) {
        if (!py::isinstance<HistoryStorage>(history_storage)) {
            throw py::type_error("history_storage must be a starbench.HistoryStorage or None, "
                                 "not " +
                                 type_name(history_storage));
        }
        storage = history_storage.cast<HistoryStorage>();
    }
    Image samples = image_value(image);
    const EngineCall call;
    const py::gil_scoped_release release;
    return std::make_unique<PyDocument>(storage ? Document(std::move(samples), *storage)
                                                : Document(std::move(samples)));
}

// A Starbench project (starbench/project_file.h) as a document with its layers.
std::unique_ptr<PyDocument> read_project_file(const std::filesystem::path& path) {
    const EngineCall call;
    ProjectReading reading;
    {
        const py::gil_scoped_release release;
        reading = read_project(path, HistoryStorage::shared(), {}, SnapshotLoading::on_demand);
    }
    switch (reading.problem) {
    case ProjectProblem::none:
        break;
    case ProjectProblem::newer_format:
        throw ImageIoError(
            path, "the project was written by a newer Starbench (it " +
                      (reading.step_kind
                           ? "has a step of the unknown kind " + std::to_string(*reading.step_kind)
                           : "needs format " + reading.reader_version) +
                      "); load_image reads its picture, without the layers");
    case ProjectProblem::unknown_process:
        throw ImageIoError(path, "an adjustment layer of the project uses " +
                                     (reading.parameter.empty()
                                          ? "the process '" + reading.process + "'"
                                          : "the setting '" + reading.parameter +
                                                "' of the process '" + reading.process + "'") +
                                     ", which this Starbench does not know; load_image reads "
                                     "its picture, without the layers");
    }
    if (reading.composite_changed &&
        PyErr_WarnEx(PyExc_UserWarning,
                     "another program changed the picture of the project after Starbench saved "
                     "it; the layers are as saved and do not show that change (load_image reads "
                     "the changed picture)",
                     1) != 0) {
        throw py::error_already_set();
    }
    if (!reading.left_out.empty()) {
        std::string names;
        for (const auto& item : reading.left_out) {
            names += (names.empty() ? "'" : ", '") + item.name + "'";
        }
        const std::string text = "snapshots or variants of the project use a process or setting "
                                 "that this Starbench does not know and were left out: " +
                                 names + "; saving over the file loses them";
        if (PyErr_WarnEx(PyExc_UserWarning, text.c_str(), 1) != 0) {
            throw py::error_already_set();
        }
    }
    if (reading.written_in_newer_format &&
        PyErr_WarnEx(PyExc_UserWarning,
                     "the project was written in a newer format than this Starbench knows; what "
                     "it does not know was passed over, and saving over the file loses it",
                     1) != 0) {
        throw py::error_already_set();
    }
    return std::make_unique<PyDocument>(std::move(*reading.document));
}

void save_project_file(PyDocument& document, const std::filesystem::path& path, bool checksums) {
    const EngineCall call;
    const DocumentLock lock(document);
    const py::gil_scoped_release release;
    Document& d = document.document;
    const Image composite = d.flattened_image();
    ProjectSaveOptions options;
    options.checksums = checksums;
    save_project(d, composite, path, options);
}

std::unique_ptr<PyDocument> copy_document(PyDocument& document, bool history) {
    return read(document, [history](const Document& d) {
        return history ? std::make_unique<PyDocument>(d)
                       : std::make_unique<PyDocument>(d.copy_of_current_state());
    });
}

void set_metadata(PyDocument& document, const std::optional<std::vector<HeaderKeyword>>& keywords,
                  const std::optional<std::vector<std::byte>>& icc_profile) {
    change(document, [&](Document& d) {
        ImageMetadata metadata = d.metadata();
        if (keywords) {
            metadata.keywords = *keywords;
        }
        if (icc_profile) {
            metadata.icc_profile = *icc_profile;
        }
        d.set_metadata(std::move(metadata));
    });
}

py::int_ add_pixel_layer(PyDocument& document, const SamplesObject& pixels, std::string name,
                         std::optional<long long> position, const py::handle& blend_mode,
                         double opacity, std::optional<std::string> source, bool clipped) {
    NewPixelLayer settings{.blend_mode = blend_mode_argument(blend_mode),
                           .opacity = opacity,
                           .source = source ? std::move(*source) : std::string(),
                           .clipped = clipped};
    Image samples = image_value(pixels);
    std::optional<std::size_t> at;
    if (position) {
        at = position_argument(*position, "Position");
    }
    return id_object(change(document, [&](Document& d) {
        const std::size_t where = at ? *at : d.position_of(d.active_layer()) + 1;
        return d.add_pixel_layer(std::move(samples), std::move(name), where, settings);
    }));
}

py::int_ add_adjustment_layer(PyDocument& document, const ProcessObject& process_object,
                              const std::optional<std::string>& name,
                              std::optional<long long> position, bool clipped,
                              bool mask_from_selection, const py::kwargs& parameters) {
    const Process& process = process_argument(process_object);
    ParameterSet set = parameter_set(process, parameters);
    std::string layer_name = name ? *name : process.declaration().label;
    std::optional<std::size_t> at;
    if (position) {
        at = position_argument(*position, "Position");
    }
    return id_object(change(document, [&](Document& d) {
        const std::size_t where = at ? *at : d.position_of(d.active_layer()) + 1;
        return d.add_adjustment_layer(process, std::move(set), std::move(layer_name), where,
                                      clipped, mask_from_selection);
    }));
}

void set_adjustment_parameters(PyDocument& document, const LayerObject& layer,
                               const py::kwargs& parameters) {
    const LayerId id = layer_argument(layer);
    // A layer keeps its process for good (an identifier never names another layer), so the
    // process found here is still the layer's when the parameters are set.
    const Process* process = read(document, [&](const Document& d) {
        const Layer& found = d.layer(id);
        if (found.process() == nullptr) {
            throw DocumentError("The layer '" + found.name() +
                                "' is a pixel layer; only adjustment layers have process "
                                "parameters.");
        }
        return found.process();
    });
    ParameterSet set = parameter_set(*process, parameters);
    change(document, [&](Document& d) { d.set_adjustment_parameters(id, std::move(set)); });
}

py::object apply_process(PyDocument& document, const ProcessObject& process_object,
                         const OptionalLayerObject& layer, bool mask, bool all_layers,
                         const std::string& keep_model, const DeviceObject& device,
                         long long threads, const ProgressObject& progress,
                         long long max_tile_pixels, const std::string& gpu_accuracy,
                         const py::kwargs& parameters) {
    const Process& process = process_argument(process_object);
    const GpuAccuracy accuracy = accuracy_argument(gpu_accuracy);
    const ParameterSet set = parameter_set(process, parameters);
    const ModelKept kept = kept_model_argument(keep_model);
    if (kept != ModelKept::none && !layer.is_none()) {
        throw py::value_error("keep_model acts on what the target rule names (see "
                              "Document.target); choose the layer with set_active_layer instead "
                              "of giving it");
    }
    if (all_layers && (!layer.is_none() || mask || kept != ModelKept::none)) {
        throw py::value_error("all_layers acts on the pixels of every pixel layer: it does not go "
                              "with layer, mask or keep_model");
    }
    // The warnings of the process (the cautions of Halo Removal, the check of Gradient
    // Removal's background model, samples outside 0 to 1), each as a UserWarning once the
    // document holds the result, as starbench.apply gives them.
    std::vector<std::string> warnings;
    if (kept != ModelKept::none) {
        const Options checked = options(threads, progress, max_tile_pixels);
        DocumentCall call(checked, device);
        call.context.gpu.accuracy = accuracy;
        collect_warnings(call.context, warnings);
        std::optional<Image> model;
        run(document, call, [&](Document& d, const ExecutionContext& context) {
            model = d.apply_keeping_model(process, set, kept, context);
        });
        raise_warnings(warnings);
        if (!model) {
            return py::none();
        }
        return py::cast(std::make_unique<PyImage>(std::move(*model)));
    }
    std::optional<Target> target;
    if (!layer.is_none()) {
        target = Target{layer_argument(layer), mask ? TargetPart::mask : TargetPart::pixels};
    } else if (mask) {
        throw py::value_error("mask=True needs the layer whose mask the process acts on; without "
                              "a layer the process acts on what the target rule names (see "
                              "Document.target)");
    }
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    call.context.gpu.accuracy = accuracy;
    collect_warnings(call.context, warnings);
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        if (all_layers) {
            d.apply_to_all_layers(process, set, context);
        } else if (target) {
            d.apply(process, set, *target, context);
        } else {
            d.apply(process, set, context);
        }
    });
    raise_warnings(warnings);
    return py::none();
}

void select_by_process(PyDocument& document, const ProcessObject& process_object,
                       const std::string& combination, const DeviceObject& device,
                       long long threads, const ProgressObject& progress, long long max_tile_pixels,
                       const py::kwargs& parameters) {
    const Process& process = process_argument(process_object);
    const ParameterSet set = parameter_set(process, parameters);
    const SelectionCombination how = combination_argument(combination);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        d.select(process, set, how, context);
    });
}

void apply_to_selection(PyDocument& document, const ProcessObject& process_object,
                        const DeviceObject& device, long long threads,
                        const ProgressObject& progress, long long max_tile_pixels,
                        const py::kwargs& parameters) {
    const Process& process = process_argument(process_object);
    const ParameterSet set = parameter_set(process, parameters);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    // As apply_process gives them.
    std::vector<std::string> warnings;
    collect_warnings(call.context, warnings);
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        d.apply_to_selection(process, set, context);
    });
    raise_warnings(warnings);
}

enum class SelectionEdge { feather, grow, shrink };

void change_selection_edge(SelectionEdge edge, PyDocument& document, double radius,
                           const DeviceObject& device, long long threads,
                           const ProgressObject& progress, long long max_tile_pixels) {
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        switch (edge) {
        case SelectionEdge::feather:
            d.feather_selection(radius, context);
            break;
        case SelectionEdge::grow:
            d.grow_selection(radius, context);
            break;
        case SelectionEdge::shrink:
            d.shrink_selection(radius, context);
            break;
        }
    });
}

void select_shape(PyDocument& document, const SelectionShape& shape, double feather,
                  const std::string& combination, const DeviceObject& device, long long threads,
                  const ProgressObject& progress, long long max_tile_pixels) {
    const SelectionCombination how = combination_argument(combination);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        d.select_shape(shape, feather, how, context);
    });
}

py::array_t<float> render(PyDocument& document, const DeviceObject& device, long long threads,
                          const ProgressObject& progress, long long max_tile_pixels,
                          const std::string& gpu_accuracy) {
    const GpuAccuracy accuracy = accuracy_argument(gpu_accuracy);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    call.context.gpu.accuracy = accuracy;
    std::shared_ptr<const Image> composite;
    run(document, call,
        [&](Document& d, const ExecutionContext& context) { composite = d.render(context); });
    return read_only_samples(std::move(composite));
}

std::unique_ptr<PyImage> flattened_image(PyDocument& document, const DeviceObject& device,
                                         long long threads, const ProgressObject& progress,
                                         long long max_tile_pixels,
                                         const std::string& gpu_accuracy) {
    const GpuAccuracy accuracy = accuracy_argument(gpu_accuracy);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    call.context.gpu.accuracy = accuracy;
    Image flattened;
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        flattened = d.flattened_image(context);
    });
    return std::make_unique<PyImage>(std::move(flattened));
}

std::unique_ptr<PyImage> selection_mask_image(PyDocument& document,
                                              const ProcessObject& process_object,
                                              const std::string& name, const DeviceObject& device,
                                              long long threads, const ProgressObject& progress,
                                              long long max_tile_pixels,
                                              const py::kwargs& parameters) {
    const Process& process = process_argument(process_object);
    const ParameterSet set = parameter_set(process, parameters);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    Image mask;
    // Made on a copy of the current state: the document does not change.
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        mask = starbench::selection_mask_image(d, process, set, name, context);
    });
    return std::make_unique<PyImage>(std::move(mask));
}

enum class HistoryMove { undo, redo, to_position };

void move_in_history(HistoryMove move, PyDocument& document, std::size_t position,
                     long long threads, const ProgressObject& progress) {
    // Undo and redo recompute on the CPU only (history.h), so they take no device.
    const Options checked = options(threads, progress, 0);
    DocumentCall call(checked, py::none());
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        switch (move) {
        case HistoryMove::undo:
            d.undo(context);
            break;
        case HistoryMove::redo:
            d.redo(context);
            break;
        case HistoryMove::to_position:
            d.move_to(position, context);
            break;
        }
    });
}

std::size_t byte_limit(long long bytes) {
    if (bytes < 0) {
        throw py::value_error("render_cache_limit must be a number of bytes from 0 on, not " +
                              std::to_string(bytes));
    }
    return static_cast<std::size_t>(bytes);
}

std::string document_repr(PyDocument& document) {
    return read(document, [](const Document& d) {
        return "<starbench.Document " + std::to_string(d.width()) + "x" +
               std::to_string(d.height()) + ", " + std::to_string(d.channels()) +
               (d.channels() == 1 ? " channel, " : " channels, ") +
               std::to_string(d.layer_count()) + (d.layer_count() == 1 ? " layer, " : " layers, ") +
               std::to_string(d.history_position()) + " of " + std::to_string(d.history().size()) +
               " steps applied>";
    });
}

// --- Merging layers -----------------------------------------------------------------------------

/// One of the three operations that put layers into pixels; returns the identifier of the layer
/// that received them.
template <typename Merge>
py::int_ merge_layers(PyDocument& document, const DeviceObject& device, long long threads,
                      const ProgressObject& progress, long long max_tile_pixels,
                      const std::string& gpu_accuracy, const Merge& merge) {
    const GpuAccuracy accuracy = accuracy_argument(gpu_accuracy);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    call.context.gpu.accuracy = accuracy;
    LayerId into{};
    run(document, call,
        [&](Document& d, const ExecutionContext& context) { into = merge(d, context); });
    return id_object(into);
}

py::int_ flatten_adjustment_layer(PyDocument& document, const LayerObject& layer,
                                  const DeviceObject& device, long long threads,
                                  const ProgressObject& progress, long long max_tile_pixels,
                                  const std::string& gpu_accuracy) {
    const LayerId id = layer_argument(layer);
    return merge_layers(document, device, threads, progress, max_tile_pixels, gpu_accuracy,
                        [&](Document& d, const ExecutionContext& context) {
                            return d.flatten_adjustment_layer(id, context);
                        });
}

py::int_ merge_down(PyDocument& document, const LayerObject& layer, const DeviceObject& device,
                    long long threads, const ProgressObject& progress, long long max_tile_pixels,
                    const std::string& gpu_accuracy) {
    const LayerId id = layer_argument(layer);
    return merge_layers(
        document, device, threads, progress, max_tile_pixels, gpu_accuracy,
        [&](Document& d, const ExecutionContext& context) { return d.merge_down(id, context); });
}

py::int_ merge_several_layers(PyDocument& document, const LayersObject& layers,
                              const DeviceObject& device, long long threads,
                              const ProgressObject& progress, long long max_tile_pixels,
                              const std::string& gpu_accuracy) {
    const std::vector<LayerId> ids = layers_argument(layers);
    return merge_layers(
        document, device, threads, progress, max_tile_pixels, gpu_accuracy,
        [&](Document& d, const ExecutionContext& context) { return d.merge_layers(ids, context); });
}

py::int_ merge_group(PyDocument& document, const LayerObject& group, const DeviceObject& device,
                     long long threads, const ProgressObject& progress, long long max_tile_pixels,
                     const std::string& gpu_accuracy) {
    const LayerId id = layer_argument(group);
    return merge_layers(
        document, device, threads, progress, max_tile_pixels, gpu_accuracy,
        [&](Document& d, const ExecutionContext& context) { return d.merge_group(id, context); });
}

py::int_ flatten_image(PyDocument& document, const DeviceObject& device, long long threads,
                       const ProgressObject& progress, long long max_tile_pixels,
                       const std::string& gpu_accuracy) {
    return merge_layers(
        document, device, threads, progress, max_tile_pixels, gpu_accuracy,
        [](Document& d, const ExecutionContext& context) { return d.flatten_image(context); });
}

/// A reason as a str, or None.
py::object problem_object(const std::optional<std::string>& problem) {
    return problem ? py::object(py::str(*problem)) : py::object(py::none());
}

// --- Painting -----------------------------------------------------------------------------------

/// The paint of a brush: a number, or a sequence of numbers.
std::vector<double> paint_values(const py::handle& value) {
    const auto number = [&](const py::handle& item) {
        if (PyBool_Check(item.ptr()) || PyUnicode_Check(item.ptr()) || PyBytes_Check(item.ptr()) ||
            PyNumber_Check(item.ptr()) == 0) {
            throw py::type_error("value must be a number or a sequence of numbers, one per "
                                 "channel, not " +
                                 type_name(value));
        }
        return py::float_(py::reinterpret_borrow<py::object>(item)).cast<double>();
    };
    if (PySequence_Check(value.ptr()) == 0 || PyUnicode_Check(value.ptr()) ||
        PyBytes_Check(value.ptr())) {
        return {number(value)};
    }
    std::vector<double> values;
    for (const auto& item : py::reinterpret_borrow<py::sequence>(value)) {
        values.push_back(number(item));
    }
    return values;
}

/// A stroke of the brush (with its paint) or of the eraser (without) on a layer, its mask, or
/// what the target rule names; whether it painted anything.
bool stroke_on_document(PyDocument& document, const py::handle& points,
                        const std::optional<std::vector<double>>& paint,
                        const OptionalLayerObject& layer, bool mask, const Brush& brush,
                        long long threads, const ProgressObject& progress) {
    const BrushStroke stroke{.points = shape_points(points), .brush = brush};
    std::optional<Target> target;
    if (!layer.is_none()) {
        target = Target{layer_argument(layer), mask ? TargetPart::mask : TargetPart::pixels};
    } else if (mask) {
        throw py::value_error("mask=True needs the layer whose mask is painted on; without a "
                              "layer the stroke goes to what the target rule names (see "
                              "Document.target)");
    }
    // Strokes are computed on the CPU, so they take no device.
    const Options checked = options(threads, progress, 0);
    DocumentCall call(checked, py::none());
    bool painted = false;
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        const Target where = target ? *target : d.target();
        if (!paint) {
            painted = d.erase_stroke(stroke, where, context);
            return;
        }
        std::vector<double> values = *paint;
        if (values.size() == 1) {
            // One number paints every channel.
            values.resize(where.part == TargetPart::mask ? 1 : d.channels(), values.front());
        }
        painted = d.paint_stroke(stroke, values, where, context);
    });
    return painted;
}

/// The offset of a clone stroke: a pair of whole numbers.
PixelOffset offset_argument(const py::handle& offset) {
    const auto wrong = [&offset]() {
        return py::type_error("offset must be a pair (dx, dy) of whole numbers of pixels, not " +
                              type_name(offset));
    };
    if (PySequence_Check(offset.ptr()) == 0 || PyUnicode_Check(offset.ptr()) ||
        PyBytes_Check(offset.ptr())) {
        throw wrong();
    }
    const auto items = py::reinterpret_borrow<py::sequence>(offset);
    if (items.size() != 2) {
        throw py::value_error("offset must be a pair (dx, dy), not a sequence of " +
                              std::to_string(items.size()) + " items");
    }
    std::array<std::int64_t, 2> parts{};
    for (std::size_t i = 0; i < 2; ++i) {
        const py::object item = items[i];
        if (PyBool_Check(item.ptr()) || PyIndex_Check(item.ptr()) == 0) {
            throw wrong();
        }
        const auto index = py::reinterpret_steal<py::object>(PyNumber_Index(item.ptr()));
        if (!index) {
            throw py::error_already_set();
        }
        int overflow = 0;
        const long long value = PyLong_AsLongLongAndOverflow(index.ptr(), &overflow);
        if (overflow != 0) {
            throw py::value_error("offset must be whole numbers of pixels from -1e9 to 1e9");
        }
        parts[i] = static_cast<std::int64_t>(value);
    }
    return PixelOffset{parts[0], parts[1]};
}

/// A clone stroke on a layer's pixels, or on what the target rule names; whether it painted
/// anything.
bool clone_on_document(PyDocument& document, const py::handle& points, const py::handle& offset,
                       const std::string& source, const OptionalLayerObject& layer,
                       const Brush& brush, long long threads, const ProgressObject& progress) {
    const BrushStroke stroke{.points = shape_points(points), .brush = brush};
    const PixelOffset shift = offset_argument(offset);
    if (source != "layer" && source != "image") {
        throw py::value_error("source must be 'layer' or 'image', not '" + source + "'");
    }
    const CloneSource from = source == "image" ? CloneSource::image : CloneSource::layer;
    std::optional<Target> target;
    if (!layer.is_none()) {
        target = Target{layer_argument(layer), TargetPart::pixels};
    }
    // Strokes are computed on the CPU, so they take no device.
    const Options checked = options(threads, progress, 0);
    DocumentCall call(checked, py::none());
    bool painted = false;
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        painted = d.clone_stroke(stroke, shift, from, target ? *target : d.target(), context);
    });
    return painted;
}

/// A point named name: a pair of numbers (x, y).
ShapePoint named_point(const py::handle& item, const char* name) {
    try {
        return shape_point(item, 0);
    } catch (const py::type_error&) {
        throw py::type_error(std::string(name) + " must be a pair of numbers (x, y), not " +
                             py::repr(item).cast<std::string>());
    }
}

/// The target of a gradient or a fill: a layer's pixels or mask, or what the target rule names.
std::optional<Target> paint_target_argument(const OptionalLayerObject& layer, bool mask) {
    if (!layer.is_none()) {
        return Target{layer_argument(layer), mask ? TargetPart::mask : TargetPart::pixels};
    }
    if (mask) {
        throw py::value_error("mask=True needs the layer whose mask is painted on; without a "
                              "layer the paint goes to what the target rule names (see "
                              "Document.target)");
    }
    return std::nullopt;
}

/// values for where: a single number goes into every channel of pixels.
std::vector<double> fitted_values(std::vector<double> values, const Document& document,
                                  const Target& where) {
    if (values.size() == 1) {
        values.resize(where.part == TargetPart::mask ? 1 : document.channels(), values.front());
    }
    return values;
}

/// A gradient on a layer, its mask, or what the target rule names; whether it painted anything.
bool gradient_on_document(PyDocument& document, const Gradient& gradient,
                          const std::vector<double>& start, const std::vector<double>& end,
                          const OptionalLayerObject& layer, bool mask, long long threads,
                          const ProgressObject& progress) {
    const std::optional<Target> target = paint_target_argument(layer, mask);
    // Gradients and fills are computed on the CPU, so they take no device.
    const Options checked = options(threads, progress, 0);
    DocumentCall call(checked, py::none());
    bool painted = false;
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        const Target where = target ? *target : d.target();
        painted = d.paint_gradient(gradient, fitted_values(start, d, where),
                                   fitted_values(end, d, where), where, context);
    });
    return painted;
}

bool fill_document(PyDocument& document, const std::vector<double>& value, double opacity,
                   const OptionalLayerObject& layer, bool mask, long long threads,
                   const ProgressObject& progress) {
    const std::optional<Target> target = paint_target_argument(layer, mask);
    const Options checked = options(threads, progress, 0);
    DocumentCall call(checked, py::none());
    bool painted = false;
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        const Target where = target ? *target : d.target();
        painted = d.fill(fitted_values(value, d, where), opacity, where, context);
    });
    return painted;
}

/// A transform of a layer, or of the active layer; whether it moved anything.
bool transform_document_layer(PyDocument& document, const OptionalLayerObject& layer,
                              LayerTransform transform, const py::handle& pivot,
                              const std::string& interpolation, long long threads,
                              const ProgressObject& progress) {
    if (!pivot.is_none()) {
        transform.pivot = named_point(pivot, "pivot");
    }
    const auto how = find_interpolation(interpolation);
    if (!how) {
        throw py::value_error("interpolation must be 'nearest', 'bilinear', 'bicubic' or "
                              "'lanczos3', not '" +
                              interpolation + "'");
    }
    std::optional<LayerId> id;
    if (!layer.is_none()) {
        id = layer_argument(layer);
    }
    // Transforms are computed on the CPU, so they take no device.
    const Options checked = options(threads, progress, 0);
    DocumentCall call(checked, py::none());
    bool moved = false;
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        moved = d.transform_layer(id ? *id : d.active_layer(), transform, *how, context);
    });
    return moved;
}

void select_similar(PyDocument& document, const SimilarPixels& similar, double feather,
                    const std::string& combination, const DeviceObject& device, long long threads,
                    const ProgressObject& progress, long long max_tile_pixels) {
    const SelectionCombination how = combination_argument(combination);
    const Options checked = options(threads, progress, max_tile_pixels);
    DocumentCall call(checked, device);
    run(document, call, [&](Document& d, const ExecutionContext& context) {
        d.select_similar(similar, feather, how, context);
    });
}

SimilarityMeasure measure_argument(const std::string& name) {
    if (name == "as_shown") {
        return SimilarityMeasure::stretched;
    }
    if (name == "samples") {
        return SimilarityMeasure::samples;
    }
    throw py::value_error("measure must be 'as_shown' or 'samples', not '" + name + "'");
}

GradientShape gradient_shape_argument(const std::string& name) {
    if (name == "linear") {
        return GradientShape::linear;
    }
    if (name == "radial") {
        return GradientShape::radial;
    }
    throw py::value_error("shape must be 'linear' or 'radial', not '" + name + "'");
}

constexpr const char* paint_target_text =
    "\n\nWithout layer it paints what the target rule names (see target); with layer that "
    "layer's pixels, or its mask if mask is True. The selection limits it. threads and progress "
    "work as for processes; it is computed on the CPU. Raises DocumentError for values or a "
    "target the document refuses: pixels of an adjustment layer, a layer without a mask with "
    "mask=True, a value count that is not 1 or one per channel, a grey outside 0 to 1.";

constexpr const char* brush_text =
    "\n\npoints is the path of the brush's centre, a sequence of (x, y) points in image "
    "coordinates; one point paints a single dab. diameter is in pixels; hardness is the part of "
    "the radius that paints fully (1: a sharp, anti-aliased edge); opacity is the most the "
    "stroke covers anywhere, however often the path crosses itself; flow is what one pass "
    "covers. Without layer the stroke goes to what the target rule names (see target); with "
    "layer to that layer's pixels, or to its mask if mask is True. The selection limits the "
    "stroke. threads and progress work as for processes; strokes are computed on the CPU. "
    "Raises DocumentError for a stroke or target the document refuses.";

// --- Docstrings of the execution options ------------------------------------------------------

constexpr const char* options_text =
    "\n\nExecution options, as for processes: device (a GpuDevice, or None for the CPU), threads "
    "(0: one per processor core; the result does not depend on it), progress (None or a "
    "callable that receives the fraction done; an exception it raises stops the work and "
    "leaves the document as it was) and max_tile_pixels (for GPU devices).";

constexpr const char* undo_options_text =
    "\n\nthreads and progress work as for processes; recomputing runs on the CPU, so there is "
    "no device. An exception raised by progress, such as KeyboardInterrupt on Ctrl-C, stops "
    "the work and leaves the document as it was.";

std::string with_options(const char* text) { return std::string(text) + options_text; }

/// For the calls that render adjustment layers: what gpu_accuracy does there.
constexpr const char* layer_accuracy_text =
    "\n\ngpu_accuracy, on a GPU device: 'reference' (the default) or 'fast', with which an "
    "adjustment layer whose process has a fast variant that may be kept (masked_stretch) is "
    "computed with that variant, within its fast_gpu_tolerance of the reference; every other "
    "adjustment layer is computed with the reference, also one with a fast variant that may not "
    "be kept. The render cache keeps the composites of each separately: a render with the other "
    "accuracy computes such layers and those above them again, and takes everything below.";

std::string with_layer_options(const char* text) {
    return std::string(text) + options_text + layer_accuracy_text;
}

} // namespace

void register_document(py::module_& m) {
    m.def(
        "blend_modes",
        [] {
            py::list modes;
            for (const BlendMode mode : all_blend_modes()) {
                modes.append(py::str(std::string(blend_mode_identifier(mode))));
            }
            return py::tuple(modes);
        },
        "The identifiers of all blend modes of layers, in the order a list for the user shows "
        "them: 'normal'; the darkening modes 'darken', 'multiply', 'colour_burn', "
        "'linear_burn'; the lightening modes 'lighten', 'screen', 'colour_dodge', 'add'; the "
        "contrast modes 'overlay', 'soft_light', 'hard_light', 'vivid_light', 'linear_light', "
        "'pin_light'; 'difference', 'exclusion', 'subtract', 'divide'; and the colour modes "
        "'hue', 'saturation', 'colour', 'luminosity', which act on whole pixels of a colour "
        "document. The identifiers are stable and may be stored. The formulas, and what they do "
        "with samples outside 0 to 1, are in the documentation of the engine (layer.h).");
    m.def(
        "read_project", &read_project_file, py::arg("path"),
        "Reads a Starbench project, an XISF file with the layers (File > Save As > XISF with "
        "layers in the program), as a Document with its layers, masks, groups, adjustment layers, "
        "selection and metadata, and an empty undo history. The file's composite is "
        "what load_image reads; a UserWarning says when another program changed it after the "
        "project was saved (the layers are as saved). Raises ImageIoError for a file that is no "
        "project, or one this Starbench cannot read the layers of (written by a newer "
        "Starbench, or with a process it does not have): load_image reads its picture then.");
    m.def("save_project", &save_project_file, py::arg("document"), py::arg("path"), py::kw_only(),
          py::arg("checksums") = false,
          "Saves the document as a Starbench project. Compatible XISF readers can open the "
          "uncompressed Float32 composite (Document.flattened_image) with the document's "
          "metadata. Use read_project to restore the layers, masks, groups, adjustment layers "
          "and selection. The steps are archived separately from the live undo history. "
          "Saving the file in another program may discard the layers. checksums=True adds "
          "SHA-256 checksums to the data blocks, the layers, masks and snapshots included, so "
          "that damage to the file is noticed when it is read. The file is written "
          "under a temporary name and renamed at the end. Raises ImageIoError.");
    m.def(
        "blend_mode_name",
        [](const py::handle& identifier) {
            return std::string(blend_mode_name(blend_mode_argument(identifier)));
        },
        py::arg("identifier"),
        "The name of a blend mode for the user, such as 'Soft light' for 'soft_light'. Raises "
        "ValueError for an unknown identifier.");

    py::class_<Target>(
        m, "Target",
        "What a process acts on within a document: the pixels or the mask of one layer.\n\n"
        "Target(layer, part='pixels'): layer is the identifier of a layer (an int) or a Layer, "
        "part is 'pixels' or 'mask'. A Target is a value; it does not refer to a document.")
        .def(py::init([](const LayerObject& layer, const std::string& part) {
                 return Target{layer_argument(layer), part_argument(part)};
             }),
             py::arg("layer"), py::arg("part") = "pixels")
        .def_property_readonly(
            "layer", [](const Target& target) { return id_object(target.layer); },
            "The identifier of the layer.")
        .def_property_readonly(
            "part", [](const Target& target) { return part_name(target.part); },
            "'pixels' or 'mask'.")
        .def("__eq__",
             [](const Target& target, const py::handle& other) -> py::object {
                 if (!py::isinstance<Target>(other)) {
                     return py::reinterpret_borrow<py::object>(Py_NotImplemented);
                 }
                 return py::bool_(target == other.cast<const Target&>());
             })
        .def("__hash__",
             [](const Target& target) {
                 return py::hash(py::make_tuple(id_object(target.layer), part_name(target.part)));
             })
        .def("__repr__", &target_repr);

    py::class_<Layer>(
        m, "Layer",
        "A snapshot of one layer of a document, as it was when it was taken (Document.layers, "
        "Document.layer). It does not change when the document changes, and stays valid after "
        "the document is changed, undone or deleted; take a new one to see changes. To change a "
        "layer, call the document's functions with the layer's identifier (or the snapshot "
        "itself, which stands for its identifier).\n\n"
        "pixels and mask are read-only numpy views of the images the document holds, without a "
        "copy: the document never changes an image it holds, it replaces it, so the arrays keep "
        "their values for good.")
        .def_property_readonly(
            "id", [](const Layer& layer) { return id_object(layer.id()); },
            "The identifier: an int that names this layer in its document for good. It stays "
            "when the layer is moved, renamed or changed, undo and redo give it back, and the "
            "document never gives it to another layer.")
        .def_property_readonly(
            "name", [](const Layer& layer) { return layer.name(); },
            "The name; names need not be unique.")
        .def_property_readonly(
            "kind", [](const Layer& layer) { return kind_name(layer.kind()); },
            "'pixel' (samples of its own), 'adjustment' (a process computed live on the "
            "composite of the layers below it) or 'group' (holds layers, see "
            "Document.children).")
        .def_property_readonly(
            "parent", [](const Layer& layer) { return id_object(layer.parent()); },
            "The identifier of the group the layer is in, or 0 at the top level of the stack "
            "(0 never names a layer).")
        .def_property_readonly(
            "visible", [](const Layer& layer) { return layer.visible(); },
            "Whether the layer takes part in the composite.")
        .def_property_readonly(
            "opacity", [](const Layer& layer) { return layer.opacity(); },
            "How much the layer covers what lies below it, from 0 to 1.")
        .def_property_readonly(
            "blend_mode",
            [](const Layer& layer) {
                return std::string(blend_mode_identifier(layer.blend_mode()));
            },
            "The identifier of the blend mode, such as 'normal' or 'screen' (see blend_modes()).")
        .def_property_readonly(
            "clipped", [](const Layer& layer) { return layer.clipped(); },
            "Whether the layer is clipped to the layer below it: it then acts only on the content "
            "of its base (Document.clip_base), the nearest layer below it in its group that is "
            "not clipped, and shows only where the base shows. A group is never clipped.")
        .def_property_readonly(
            "has_mask", [](const Layer& layer) { return static_cast<bool>(layer.mask()); },
            "Whether the layer has a mask.")
        .def_property_readonly(
            "mask_enabled", [](const Layer& layer) { return layer.mask_enabled(); },
            "Whether the layer's mask is switched on (Document.set_layer_mask_enabled). A layer "
            "whose mask is off is composed as without it, and keeps it; True without a mask.")
        .def_property_readonly(
            "mask",
            [](const Layer& layer) -> py::object {
                if (!layer.mask()) {
                    return py::none();
                }
                return read_only_samples(layer.mask());
            },
            "The mask as a read-only numpy array of float32 with shape (1, height, width) and "
            "values from 0 to 1, which multiply the opacity pixel by pixel; None without a mask.")
        .def_property_readonly(
            "pixels",
            [](const Layer& layer) -> py::object {
                if (!layer.pixels()) {
                    return py::none();
                }
                return read_only_samples(layer.pixels());
            },
            "The samples of a pixel layer as a read-only numpy array of float32 with shape "
            "(channels, height, width); None for an adjustment layer or a group. "
            "starbench.Image(pixels) "
            "makes an image of them (a copy).")
        .def_property_readonly(
            "process",
            [](const Layer& layer) -> std::optional<std::string> {
                if (layer.process() == nullptr) {
                    return std::nullopt;
                }
                return layer.process()->declaration().identifier;
            },
            "The identifier of an adjustment layer's process, such as 'midtone_stretch'; None for "
            "a pixel layer or a group.")
        .def_property_readonly(
            "parameters",
            [](const Layer& layer) -> py::object {
                if (!layer.parameters()) {
                    return py::none();
                }
                return parameters_dict(*layer.parameters());
            },
            "The parameters of an adjustment layer's process as a new dict from parameter "
            "identifier to value, every parameter included; None for a pixel layer or a group. "
            "Document.set_adjustment_parameters(layer, **parameters) takes it back.")
        .def("__repr__", &layer_repr);

    py::class_<Selection>(
        m, "Selection",
        "A snapshot of the selection of a document (Document.selection): where a process acts, "
        "and how strongly. Every pixel has a weight from 0 (left as it was) to 1 (takes the "
        "process's result fully). The document stores the samples as they were set and a flag "
        "that says whether they are inverted; the weights are the samples, or 1 minus them. Like "
        "Layer, a snapshot keeps its values when the document changes.")
        .def_property_readonly(
            "weights",
            [](const Selection& selection) { return owned_samples(selection.weights()); },
            "The weights as a new numpy array of float32 with shape (1, height, width) (a copy, "
            "writable; the weights of an inverted selection are rounded to float32 here, while "
            "processes use them in double precision).")
        .def_property_readonly(
            "samples",
            [](const Selection& selection) { return read_only_samples(selection.image()); },
            "The stored samples, as they were set, as a read-only numpy array of float32 with "
            "shape (1, height, width), without a copy.")
        .def_property_readonly(
            "inverted", [](const Selection& selection) { return selection.inverted(); },
            "Whether the weights are 1 minus the samples.")
        .def_property_readonly(
            "enabled", [](const Selection& selection) { return selection.enabled(); },
            "Whether processes act through the selection; False while it is switched off "
            "(Document.set_selection_enabled), when processes act everywhere.")
        .def(
            "weight",
            [](const Selection& selection, std::size_t x, std::size_t y) {
                return selection.weight(x, y);
            },
            py::arg("x"), py::arg("y"),
            "The weight of one pixel in double precision; x counts from the left, y from the "
            "top. Raises IndexError outside the image.")
        .def("__repr__", [](const Selection& selection) {
            const Image& image = *selection.image();
            return "<starbench.Selection " + std::to_string(image.width()) + "x" +
                   std::to_string(image.height()) + (selection.inverted() ? ", inverted" : "") +
                   (selection.enabled() ? "" : ", switched off") + ">";
        });

    py::class_<HistoryStep>(m, "HistoryStep",
                            "One step of a document's history (Document.history), as a snapshot.")
        .def_property_readonly(
            "kind", [](const HistoryStep& step) { return step_kind_name(step.kind); },
            "What the step did: 'process', 'whole_image_process' (a process that changes the "
            "size acted on the whole image), 'add_layer', 'remove_layer', 'move_layer', "
            "'duplicate_layer', 'rename_layer', 'set_opacity', "
            "'set_blend_mode', 'set_mask', 'remove_mask', 'set_adjustment_parameters', "
            "'set_selection', 'clear_selection', 'invert_selection', 'set_metadata', "
            "'select_by_process', 'process_on_selection', 'switch_selection', "
            "'flatten_adjustment_layer', 'merge_down', 'flatten_image', 'paint', 'gradient', "
            "'fill', 'transform_layer', 'add_group', 'group_layer', 'ungroup', 'merge_group', "
            "'clip_layer' or 'release_layer'.")
        .def_readonly("description", &HistoryStep::description,
                      "What the step did, for the user, such as \"Histogram Stretch on 'Image'\".")
        .def_property_readonly(
            "target", [](const HistoryStep& step) { return step.target; },
            "The Target the step acted on (a layer's pixels or mask); None for steps "
            "that concern the selection, the metadata or the whole image. For a "
            "removed layer it names the layer that was removed.")
        .def_property_readonly(
            "process",
            [](const HistoryStep& step) -> std::optional<std::string> {
                if (!step.process) {
                    return std::nullopt;
                }
                return step.process->process;
            },
            "For steps that applied a process (also to make or change the selection): the "
            "identifier of the process; None for other steps.")
        .def_property_readonly(
            "parameters",
            [](const HistoryStep& step) -> py::object {
                if (!step.process) {
                    return py::none();
                }
                py::dict parameters;
                for (const ParameterAssignment& assignment : step.process->parameters) {
                    parameters[py::str(assignment.parameter)] =
                        parameter_value_object(assignment.value);
                }
                return parameters;
            },
            "For steps that applied a process: its parameters, as a new dict from identifier to "
            "value; None for other steps.")
        .def_property_readonly(
            "selection_combination",
            [](const HistoryStep& step) -> std::optional<std::string> {
                if (!step.process || !step.process->selection_combination) {
                    return std::nullopt;
                }
                return combination_name(*step.process->selection_combination);
            },
            "For a step that made the selection from a process's result (Document.select): how "
            "it was combined, 'replace', 'add', 'subtract' or 'intersect'; None otherwise.")
        .def_property_readonly(
            "kept_model",
            [](const HistoryStep& step) {
                return kept_model_name(step.process ? step.process->kept_model : ModelKept::none);
            },
            "What a step of a process that fits a model did with it (Document.apply with "
            "keep_model): 'none', 'separate_image' or 'layer'.")
        .def_property_readonly(
            "all_layers",
            [](const HistoryStep& step) { return step.process && step.process->all_layers; },
            "Whether the process acted on the pixels of every pixel layer at once "
            "(Document.apply with all_layers).")
        .def_property_readonly(
            "on_selection",
            [](const HistoryStep& step) { return step.process && step.process->on_selection; },
            "Whether the process acted on the weights of the selection (such as feathering it) "
            "rather than on the image.")
        .def_readonly("replayable", &HistoryStep::replayable,
                      "Whether the step can be replayed on another image: True for the steps "
                      "that hold a process.")
        .def("__repr__", [](const HistoryStep& step) {
            return "<starbench.HistoryStep " + step_kind_name(step.kind) + ": " +
                   py::repr(py::str(step.description)).cast<std::string>() + ">";
        });

    py::class_<RenderStatistics>(m, "RenderStatistics",
                                 "What the last render of a document did "
                                 "(Document.last_render_statistics).")
        .def_readonly("computed_layers", &RenderStatistics::computed_layers,
                      "Layers whose composite was computed.")
        .def_readonly("reused_layers", &RenderStatistics::reused_layers,
                      "Layers that were not computed, because a valid composite at or above them "
                      "was in the render cache.")
        .def_readonly("processed_layers", &RenderStatistics::processed_layers,
                      "Of the computed layers, the adjustment layers whose process ran.")
        .def_readonly("device_layers", &RenderStatistics::device_layers,
                      "Of the processed layers, those whose process ran on the GPU device given "
                      "to the render (it has a GPU implementation, and did not compute on the "
                      "processor instead for want of the device's memory or for the image).")
        .def_readonly("dropped_composites", &RenderStatistics::dropped_composites,
                      "Composites of layers that take part which the render cache gave up after "
                      "the render to stay within its limit (render_cache_limit); 0 when the "
                      "limit holds every composite of the render.")
        .def("__repr__", [](const RenderStatistics& statistics) {
            return "<starbench.RenderStatistics computed_layers=" +
                   std::to_string(statistics.computed_layers) +
                   " reused_layers=" + std::to_string(statistics.reused_layers) + ">";
        });

    py::class_<PyDocument> document(
        m, "Document",
        "An image as a stack of layers, with masks and blend modes, a selection and one history "
        "with undo and redo: what the program shows in its Layers panel and History.\n\n"
        "Document(image, history_storage=None) makes a document with one pixel layer, named "
        "'Image', that holds a copy of the image's samples; image is a starbench.Image (its "
        "metadata comes along) or an array-like as Image(array) takes it. The layer is active "
        "and the history is empty. The history keeps its older states in history_storage, "
        "HistoryStorage.shared() unless another is given.\n\n"
        "Layers are stacked from the bottom (position 0) to the top and named by identifiers, "
        "ints that never come to mean another layer; functions take an identifier or a Layer "
        "snapshot. Every change through a function of the document is one step in its history "
        "(calls that would change nothing record none), which undo() and redo() move through. "
        "Choosing the active layer is not a step, and neither is showing or hiding a layer: "
        "undo() and redo() leave the visibility of layers as it is.\n\n"
        "Images that the document hands out (layer pixels and masks, the selection's samples, "
        "the composite of render()) are read-only numpy views without a copy: the document never "
        "changes an image it holds, so they keep their values whatever happens to the document. "
        "Images given to it are copied.\n\n"
        "A function that raises an exception leaves the document exactly as it was. Errors of "
        "the document raise DocumentError, those of processes ProcessError, ParameterError and "
        "GpuError as for images. A document is used by one thread at a time: calls from "
        "several threads are serialised, and long ones (processes, render, undo) release the "
        "GIL.");

    document
        .def(py::init(&make_document), py::arg("image"), py::kw_only(),
             py::arg("history_storage") = py::none())
        .def_property_readonly(
            "width",
            [](PyDocument& d) { return read(d, [](const Document& x) { return x.width(); }); },
            "Width in pixels.")
        .def_property_readonly(
            "height",
            [](PyDocument& d) { return read(d, [](const Document& x) { return x.height(); }); },
            "Height in pixels.")
        .def_property_readonly(
            "channels",
            [](PyDocument& d) { return read(d, [](const Document& x) { return x.channels(); }); },
            "Number of channels of the pixel layers: 1 for mono, 3 for RGB.")
        .def_property_readonly(
            "shape",
            [](PyDocument& d) {
                return read(d, [](const Document& x) {
                    return py::make_tuple(x.channels(), x.height(), x.width());
                });
            },
            "(channels, height, width), the shape of a pixel layer's samples. Only a process "
            "that changes the size (applied to the whole image) changes it.")
        .def_property(
            "keywords",
            [](PyDocument& d) {
                return read(d,
                            [](const Document& x) { return keywords_list(x.metadata().keywords); });
            },
            [](PyDocument& d, const py::iterable& items) {
                set_metadata(d, keywords_argument(items), std::nullopt);
            },
            "The header keywords of the document, as Image.keywords. Assigning a list replaces "
            "them and records a step of kind 'set_metadata' (none if they are equal).")
        .def_property(
            "icc_profile",
            [](PyDocument& d) {
                return read(d, [](const Document& x) {
                    return icc_profile_bytes(x.metadata().icc_profile);
                });
            },
            [](PyDocument& d, const py::handle& value) {
                set_metadata(d, std::nullopt, icc_profile_argument(value));
            },
            "The ICC profile of the document, as Image.icc_profile. Assigning records a step of "
            "kind 'set_metadata' (none if it is equal).")
        .def_property(
            "display_function",
            [](PyDocument& d) {
                return read(d, [](const Document& x) {
                    return display_function_object(x.metadata().display_function);
                });
            },
            [](PyDocument& d, const py::handle& value) {
                std::optional<DisplayFunction> function = display_function_argument(value);
                change(d, [&](Document& x) {
                    ImageMetadata metadata = x.metadata();
                    metadata.display_function = std::move(function);
                    x.set_metadata(std::move(metadata));
                });
            },
            "The display function of the document, as Image.display_function (None for none). "
            "It is display metadata: processes do not change it, and a document made from an "
            "image keeps it however its samples change. Assigning records a step of kind "
            "'set_metadata' (none if it is equal).")
        .def("copy", &copy_document, py::arg("history") = true,
             "An independent copy of the document: layers, selection, metadata, active layer and "
             "the whole history, at the same position with undo and redo. With history=False "
             "the history stays behind: the copy starts from the current state, its only state. "
             "No image is copied: the copy shares them, and both are independent afterwards.")
        .def("__copy__", [](PyDocument& d) { return copy_document(d, true); })
        .def(
            "__deepcopy__",
            [](PyDocument& d, const py::handle& /*memo*/) { return copy_document(d, true); },
            py::arg("memo"))
        .def("__repr__", &document_repr);

    // Layers.
    document
        .def_property_readonly(
            "layer_count",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.layer_count(); });
            },
            "The number of layers.")
        .def_property_readonly(
            "layers",
            [](PyDocument& d) {
                return read(d, [](const Document& x) {
                    py::list layers;
                    for (std::size_t i = 0; i < x.layer_count(); ++i) {
                        layers.append(py::cast(x.layer_at(i), py::return_value_policy::copy));
                    }
                    return layers;
                });
            },
            "Snapshots of all layers as a new list of Layer, from the bottom (index 0) to the "
            "top (index -1). Groups are in it too: a group's layers lie directly below its "
            "entry, and Layer.parent says which group a layer is in.")
        .def_property_readonly(
            "layer_ids",
            [](PyDocument& d) {
                return read(d, [](const Document& x) {
                    py::list ids;
                    for (const LayerId id : x.layer_ids()) {
                        ids.append(id_object(id));
                    }
                    return ids;
                });
            },
            "The identifiers of all layers as a new list, from the bottom to the top, groups "
            "included.")
        .def(
            "children",
            [](PyDocument& d, const LayerObject& group) {
                const LayerId id = layer_argument(group);
                return read(d, [&](const Document& x) {
                    py::list ids;
                    for (const LayerId child : x.children(id)) {
                        ids.append(id_object(child));
                    }
                    return ids;
                });
            },
            py::arg("group") = 0,
            "The identifiers of the layers directly in a group, from the bottom, as a new list; "
            "with group 0 (the default) those at the top level of the stack. Raises "
            "DocumentError if group is not a group.")
        .def(
            "layer",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                return read(d, [&](const Document& x) { return x.layer(id); });
            },
            py::arg("layer"),
            "A snapshot of the layer with this identifier (or of the layer a Layer snapshot "
            "names, as it is now). Raises DocumentError if there is no such layer.")
        .def(
            "layer_at",
            [](PyDocument& d, long long position) {
                const std::size_t at = position_argument(position, "Position");
                return read(d, [&](const Document& x) { return x.layer_at(at); });
            },
            py::arg("position"),
            "A snapshot of the layer at a position, 0 being the bottom. Raises DocumentError "
            "outside the stack.")
        .def(
            "position_of",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                return read(d, [&](const Document& x) { return x.position_of(id); });
            },
            py::arg("layer"), "The position of a layer in the stack, 0 being the bottom.")
        .def(
            "has_layer",
            [](PyDocument& d, const LayerObject& layer) {
                const std::optional<LayerId> id = layer_id(layer);
                return id && read(d, [&](const Document& x) { return x.contains(*id); });
            },
            py::arg("layer"), "Whether the document has a layer with this identifier.")
        .def("add_pixel_layer", &add_pixel_layer, py::arg("pixels"), py::kw_only(),
             py::arg("name") = "Layer", py::arg("position") = py::none(),
             py::arg("blend_mode") = "normal", py::arg("opacity") = 1.0,
             py::arg("source") = py::none(), py::arg("clipped") = false,
             "Adds a pixel layer that holds a copy of the samples and returns its identifier. "
             "pixels is a starbench.Image (its metadata is dropped; the document holds the "
             "metadata) or an array-like, with the document's width, height and channels. The "
             "layer goes to position (0 to layer_count; the layers from there move up), or above "
             "the active layer if position is None, as the program places it. It goes into the "
             "group of the layer directly below that position, so above a group it lies beside "
             "the group, not in it (move_layer moves it in). It is visible, without mask, has "
             "the blend mode (an identifier of blend_modes()) and the opacity (0 to 1) given, "
             "and becomes the active layer. source names where the pixels came from, such as "
             "another image, in the step's description: \"Add the pixel layer 'Stars' from "
             "'M42_stars'\". With clipped=True the layer is clipped to the layer below it (see "
             "set_layer_clipped). One step of kind 'add_layer', mode, opacity and clipping "
             "included. Raises DocumentError for another size, a position outside the stack, an "
             "opacity outside 0 to 1 or a layer that cannot be clipped there, and ValueError for "
             "an unknown blend mode.\n\n"
             "Stars taken out of an image, kept as an image of their own, go back onto the "
             "starless image as a layer that adds them (linear data) or screens them "
             "(stretched data):\n\n"
             "    document = starbench.Document(starbench.load_image('M42_starless.fits'))\n"
             "    stars = starbench.load_image('M42_stars.fits')\n"
             "    document.add_pixel_layer(stars, name='Stars', blend_mode='add',\n"
             "                             source='M42_stars')  # 'screen' if stretched\n\n"
             "A grey stars image goes onto a colour one repeated in every channel, for example "
             "numpy.repeat(stars.samples, 3, axis=0).")
        .def("add_adjustment_layer", &add_adjustment_layer, py::arg("process"), py::pos_only(),
             py::kw_only(), py::arg("name") = py::none(), py::arg("position") = py::none(),
             py::arg("clipped") = false, py::arg("mask_from_selection") = false,
             "Adds an adjustment layer: a process computed live on the composite of the layers "
             "below it, and returns its identifier. process is the identifier of a process or "
             "its ProcessDeclaration; its parameters are keyword arguments as for the process's "
             "function, those not given keep their defaults. name defaults to the process's "
             "label; position as for add_pixel_layer. With clipped=True the layer is clipped to "
             "the layer below it and acts only on that layer's content (see "
             "set_layer_clipped). With mask_from_selection=True the selection, if there is one "
             "and it is switched on, becomes the mask of the layer and is cleared. The layer "
             "becomes active. A step of "
             "kind 'add_layer'.\n\n"
             "Only processes that keep the image size, are repeatable and make no selection can "
             "be adjustment layers; others raise ProcessError. Raises KeyError for an unknown "
             "process, ParameterError for parameters that are not allowed and DocumentError for "
             "a position outside the stack or a layer that cannot be clipped there.")
        .def(
            "remove_layer",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.remove_layer(id); });
            },
            py::arg("layer"),
            "Removes a layer; a group goes with every layer in it. If it was active, the layer "
            "below it becomes active (the new bottom layer if it was at the bottom). The layers "
            "clipped to a removed layer clip to the next layer below it in the group, and are "
            "released where that is a group or there is none. A step of kind 'remove_layer'. "
            "Raises DocumentError for the only pixel layer, or a group that holds every pixel "
            "layer: a document always has one.")
        .def(
            "remove_layers",
            [](PyDocument& d, const LayersObject& layers) {
                const std::vector<LayerId> ids = layers_argument(layers);
                change(d, [&](Document& x) { x.remove_layers(ids); });
            },
            py::arg("layers"),
            "Removes several layers in one step of kind 'remove_layer', each as remove_layer "
            "does. If the active layer goes, the next one below it that stays becomes active. "
            "Raises DocumentError if no pixel layer would remain.")
        .def(
            "move_layer",
            [](PyDocument& d, const LayerObject& layer, long long position,
               const OptionalLayerObject& group) {
                const LayerId id = layer_argument(layer);
                const std::size_t at = position_argument(position, "Position");
                std::optional<LayerId> into;
                if (!group.is_none()) {
                    into = layer_argument(group);
                }
                change(d, [&](Document& x) {
                    if (into) {
                        x.move_layer(id, *into, at);
                    } else {
                        x.move_layer(id, at);
                    }
                });
            },
            py::arg("layer"), py::arg("position"), py::kw_only(), py::arg("group") = py::none(),
            "Moves a layer, or a group with everything in it, among the layers of a group. "
            "Without group, the layer stays in its own group and position counts among its "
            "layers there (children(layer.parent)), from 0 at the bottom; in a document without "
            "groups that is the position in the stack. With group (a group's identifier or "
            "Layer, or 0 for the top level) the layer goes into that group at position, counted "
            "among the group's layers without it. A step of kind 'move_layer'; none if it is "
            "there already. Raises DocumentError for a position outside the group, a group that "
            "is not one, or a group moved into itself.")
        .def(
            "add_group",
            [](PyDocument& d, std::string name, std::optional<long long> position) {
                std::optional<std::size_t> at;
                if (position) {
                    at = position_argument(*position, "Position");
                }
                return id_object(change(d, [&](Document& x) {
                    const std::size_t where = at ? *at : x.position_of(x.active_layer()) + 1;
                    return x.add_group(std::move(name), where);
                }));
            },
            py::kw_only(), py::arg("name") = "Group", py::arg("position") = py::none(),
            "Adds an empty group and returns its identifier; position as for add_pixel_layer. "
            "It is visible, with opacity 1 and no mask, and becomes the active layer. The layers "
            "of a group act on what lies below the group as if they were not grouped; the group "
            "then mixes their result with what lies below it by its opacity and mask (a hidden "
            "group gives what lies below it). A group has no blend mode. A step of kind "
            "'add_group'.")
        .def(
            "group_layer",
            [](PyDocument& d, const LayerObject& layer, std::string name) {
                const LayerId id = layer_argument(layer);
                return id_object(
                    change(d, [&](Document& x) { return x.group_layer(id, std::move(name)); }));
            },
            py::arg("layer"), py::kw_only(), py::arg("name") = "Group",
            "Puts a layer (or a group) into a new group at its place and returns the group's "
            "identifier; the group becomes active and the picture stays the same. A step of "
            "kind 'group_layer'.")
        .def(
            "group_layers",
            [](PyDocument& d, const LayersObject& layers, std::string name) {
                const std::vector<LayerId> ids = layers_argument(layers);
                return id_object(
                    change(d, [&](Document& x) { return x.group_layers(ids, std::move(name)); }));
            },
            py::arg("layers"), py::kw_only(), py::arg("name") = "Group",
            "Puts several layers, in the order of the stack, into a new group at the place of "
            "the topmost of them and returns the group's identifier; the group becomes active. "
            "A layer brings the layers clipped to it; a clipped layer without the layer it is "
            "clipped to is released. The picture stays the same if the layers lie directly "
            "above each other in one group and none is released. One step of kind 'group_layer'.")
        .def(
            "ungroup",
            [](PyDocument& d, const LayerObject& group) {
                const LayerId id = layer_argument(group);
                change(d, [&](Document& x) { x.ungroup(id); });
            },
            py::arg("group"),
            "Removes a group and leaves its layers where it was, in the group it was in. The "
            "group's visibility, opacity and mask go with it, so the picture changes unless the "
            "group was visible with opacity 1 and no mask. A step of kind 'ungroup'. Raises "
            "DocumentError if it is not a group.")
        .def(
            "duplicate_layer",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                return id_object(change(d, [&](Document& x) { return x.duplicate_layer(id); }));
            },
            py::arg("layer"),
            "Adds a copy of a layer directly above it, named '<name> copy', makes it active and "
            "returns its identifier. The copy shares the samples and mask (no image is copied). "
            "A group is copied with copies of all its layers. A copy of a clipped layer is "
            "clipped to the same base; a layer with clipped layers is copied with them, and the "
            "copies go above them, clipped to the copy. A step of kind 'duplicate_layer'.")
        .def(
            "duplicate_layers",
            [](PyDocument& d, const LayersObject& layers) {
                const std::vector<LayerId> ids = layers_argument(layers);
                py::list copies;
                for (const LayerId id :
                     change(d, [&](Document& x) { return x.duplicate_layers(ids); })) {
                    copies.append(id_object(id));
                }
                return copies;
            },
            py::arg("layers"),
            "Adds copies of several layers, each as duplicate_layer makes it, together above the "
            "topmost of them and in the same order, and makes the copy of the topmost active. "
            "Returns the identifiers of the copies from the bottom: of the given layers and of the "
            "layers clipped to them. The copy of a clipped layer stays clipped if the layer it is "
            "clipped to is copied too, or if all the layers are clipped to the same one. One step "
            "of kind 'duplicate_layer'.")
        .def(
            "rename_layer",
            [](PyDocument& d, const LayerObject& layer, std::string name) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.rename_layer(id, std::move(name)); });
            },
            py::arg("layer"), py::arg("name"),
            "Renames a layer; names need not be unique. A step of kind 'rename_layer'; none if "
            "the name is the same.")
        .def(
            "set_layer_visible",
            [](PyDocument& d, const LayerObject& layer, bool visible) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.set_layer_visible(id, visible); });
            },
            py::arg("layer"), py::arg("visible"),
            "Shows or hides a layer or a group. Not a step: the history keeps its steps and its "
            "position, and undone steps stay redoable; undo() and redo() leave the visibility as "
            "it is. Nothing happens if the layer is shown or hidden already.")
        .def(
            "set_layer_mask_enabled",
            [](PyDocument& d, const LayerObject& layer, bool enabled) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.set_layer_mask_enabled(id, enabled); });
            },
            py::arg("layer"), py::arg("enabled"),
            "Switches the mask of a layer or a group off (enabled False) or on again. A layer "
            "whose mask is off is composed exactly as without it, and merging and flattening "
            "treat it as no mask; the mask is kept and can still be chosen, painted on and "
            "processed. Not a step, as set_layer_visible: undo() and redo() leave the switch as "
            "it is. A mask that a step sets or replaces is on. Nothing happens if the mask is "
            "switched so already; raises DocumentError for a layer without a mask.")
        .def(
            "set_layer_opacity",
            [](PyDocument& d, const LayerObject& layer, double opacity) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.set_layer_opacity(id, opacity); });
            },
            py::arg("layer"), py::arg("opacity"),
            "Sets the opacity of a layer, from 0 to 1. A step of kind 'set_opacity'; none if "
            "nothing changes. Raises DocumentError for a value outside 0 to 1 or NaN.")
        .def(
            "set_layer_blend_mode",
            [](PyDocument& d, const LayerObject& layer, const py::handle& mode) {
                const LayerId id = layer_argument(layer);
                const BlendMode blend_mode = blend_mode_argument(mode);
                change(d, [&](Document& x) { x.set_layer_blend_mode(id, blend_mode); });
            },
            py::arg("layer"), py::arg("mode"),
            "Sets the blend mode of a layer by its identifier, such as 'screen' (see "
            "blend_modes()). No image is copied. A step of kind 'set_blend_mode'; none if "
            "nothing changes. Raises ValueError for an unknown mode.")
        .def(
            "set_layer_clipped",
            [](PyDocument& d, const LayerObject& layer, bool clipped) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.set_layer_clipped(id, clipped); });
            },
            py::arg("layer"), py::arg("clipped"),
            "Clips a layer to the layer below it (clipped True) or releases it. A clipped layer "
            "acts only on the content of its base, the nearest layer below it in its group that "
            "is not clipped: the base's samples (for an adjustment base, its process's result "
            "on what lies below it), changed by each clipped layer from the bottom up as a layer "
            "changes what lies below it; the base then mixes that content in by its own blend "
            "mode, opacity and mask, so the clipped layers show only where the base shows. A "
            "hidden base shows nothing of its clipped layers and they are not computed. A step "
            "of kind 'clip_layer' (\"Clip the layer 'Curves' to 'Stars'\") or 'release_layer'; "
            "none if nothing changes. Raises DocumentError for a group, the bottom layer of the "
            "stack or of a group, and a layer directly above a group (see clip_problem).")
        .def(
            "clip_problem",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                return read(d, [&](const Document& x) { return x.clip_problem(id); });
            },
            py::arg("layer"),
            "Why set_layer_clipped(layer, True) would raise DocumentError, as its message, or "
            "None if the layer can be clipped (or is).")
        .def(
            "clip_base",
            [](PyDocument& d, const LayerObject& layer) -> py::object {
                const LayerId id = layer_argument(layer);
                const std::optional<LayerId> base =
                    read(d, [&](const Document& x) { return x.clip_base(id); });
                if (!base) {
                    return py::none();
                }
                return id_object(*base);
            },
            py::arg("layer"),
            "The identifier of the base a clipped layer is clipped to, or None for a layer that "
            "is not clipped.")
        .def(
            "clipped_layers",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                py::list found;
                for (const LayerId clipped :
                     read(d, [&](const Document& x) { return x.clipped_layers(id); })) {
                    found.append(id_object(clipped));
                }
                return found;
            },
            py::arg("layer"),
            "The identifiers of the layers clipped to a layer, from the bottom, as a new list "
            "(hidden ones included); empty for a layer that no layer is clipped to.")
        .def(
            "set_layer_mask",
            [](PyDocument& d, const LayerObject& layer, const SamplesObject& mask,
               const std::optional<std::string>& source) {
                const LayerId id = layer_argument(layer);
                Image samples = image_value(mask);
                change(d, [&](Document& x) {
                    x.set_layer_mask(id, std::move(samples), source.value_or(std::string()));
                });
            },
            py::arg("layer"), py::arg("mask"), py::kw_only(), py::arg("source") = py::none(),
            "Gives a layer a mask, or replaces its mask, with a copy of the samples: a "
            "starbench.Image or an array-like of shape (height, width) or (1, height, width) with "
            "values from 0 to 1, which multiply the layer's opacity pixel by pixel. source names "
            "where the mask came from, such as another image, in the step's description: \"Add "
            "a mask from 'Lum' to the layer 'Stars'\", or \"Replace the mask of the layer "
            "'Stars' with one from 'Lum'\". A step of kind 'set_mask'. Raises DocumentError for "
            "another size, more than one channel, or a value outside 0 to 1 or NaN (values are "
            "never clamped; grey_weights(image) makes weights from any image).")
        .def(
            "remove_layer_mask",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.remove_layer_mask(id); });
            },
            py::arg("layer"),
            "Removes a layer's mask; if the mask was selected, the layer's pixels are selected "
            "instead. A step of kind 'remove_mask'. Raises DocumentError if the layer has no "
            "mask.")
        .def("set_adjustment_parameters", &set_adjustment_parameters, py::arg("layer"),
             py::pos_only(),
             "Sets the parameters of an adjustment layer's process, given as keyword arguments "
             "as for the process's function: those not given take their defaults (pass "
             "**layer.parameters with changes to keep the others). A step of kind "
             "'set_adjustment_parameters'; none if they are equal. Raises DocumentError for a "
             "pixel layer and ParameterError for parameters that are not allowed.");

    // Active layer and target.
    document
        .def_property_readonly(
            "active_layer",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return id_object(x.active_layer()); });
            },
            "The identifier of the active layer: the layer that a process acts on by the target "
            "rule.")
        .def_property_readonly(
            "mask_selected",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.mask_selected(); });
            },
            "Whether the active layer's mask, rather than the layer itself, is selected.")
        .def(
            "set_active_layer",
            [](PyDocument& d, const LayerObject& layer, bool mask) {
                const LayerId id = layer_argument(layer);
                change(d, [&](Document& x) { x.set_active_layer(id, mask); });
            },
            py::arg("layer"), py::kw_only(), py::arg("mask") = false,
            "Makes a layer active, with its mask selected if mask is True. Not a history step: "
            "choosing a layer is where the user looks; undo and redo restore the active layer "
            "as it was. Raises DocumentError if mask is True and the layer has no mask.")
        .def_property_readonly(
            "target",
            [](PyDocument& d) { return read(d, [](const Document& x) { return x.target(); }); },
            "The Target that apply() acts on without a layer, by the target rule: the active "
            "layer's mask if it is selected; otherwise the active layer's pixels if it is a "
            "pixel layer; otherwise (an adjustment layer) the pixels of the next pixel layer "
            "below it. Raises DocumentError if there is none.");

    // Selection.
    document
        .def_property_readonly(
            "selection",
            [](PyDocument& d) { return read(d, [](const Document& x) { return x.selection(); }); },
            "A snapshot of the selection as a Selection, or None if there is none (then "
            "processes act everywhere).")
        .def(
            "set_selection",
            [](PyDocument& d, const SamplesObject& weights,
               const std::optional<std::string>& description) {
                Image samples = image_value(weights);
                change(d, [&](Document& x) {
                    if (description) {
                        x.set_selection(std::move(samples), *description);
                    } else {
                        x.set_selection(std::move(samples));
                    }
                });
            },
            py::arg("weights"), py::kw_only(), py::arg("description") = py::none(),
            "Sets the selection to a copy of the weights: a starbench.Image or an array-like of "
            "shape (height, width) or (1, height, width) with values from 0 to 1. description "
            "replaces the description of the history step. A step of kind 'set_selection'. "
            "Raises DocumentError for another size, more than one channel, or a value outside 0 "
            "to 1 or NaN (values are never clamped). grey_weights(image) makes weights from "
            "another image.")
        .def(
            "clear_selection",
            [](PyDocument& d) { change(d, [](Document& x) { x.clear_selection(); }); },
            "Removes the selection. A step of kind 'clear_selection'; none without a selection.")
        .def(
            "invert_selection",
            [](PyDocument& d) { change(d, [](Document& x) { x.invert_selection(); }); },
            "Inverts the selection: every weight w becomes 1 - w. Only a flag changes, so "
            "inverting twice gives back exactly the selection that was set. A step of kind "
            "'invert_selection'. Raises DocumentError without a selection.")
        .def(
            "set_selection_enabled",
            [](PyDocument& d, bool enabled) {
                change(d, [&](Document& x) { x.set_selection_enabled(enabled); });
            },
            py::arg("enabled"),
            "Switches the selection off (processes act everywhere) or on again, without "
            "changing its weights. A step of kind 'switch_selection'; none if nothing changes. "
            "Raises DocumentError without a selection.")
        .def("select", &select_by_process, py::arg("process"), py::pos_only(), py::kw_only(),
             py::arg("combination") = "replace", py::arg("device") = py::none(),
             py::arg("threads") = 0, py::arg("progress") = py::none(),
             py::arg("max_tile_pixels") = 0,
             with_options(
                 "Makes the selection from the result of a process that makes a selection (its "
                 "declaration's makes_selection), applied to the composite of the document, with "
                 "its parameters as keyword arguments. combination says how the result r is "
                 "combined with the selection w the document has: 'replace' (r), 'add' (w + (1 - "
                 "w) r), 'subtract' (w (1 - r)) or 'intersect' (w r); without a selection, "
                 "subtract gives 1 - r and the others r. The new selection is switched on. A step "
                 "of kind 'select_by_process'. Raises ProcessError for a process that makes no "
                 "selection.")
                 .c_str())
        .def("selection_mask_image", &selection_mask_image, py::arg("process"), py::pos_only(),
             py::kw_only(), py::arg("name") = "image", py::arg("device") = py::none(),
             py::arg("threads") = 0, py::arg("progress") = py::none(),
             py::arg("max_tile_pixels") = 0,
             with_options(
                 "The selection a process that makes a selection would make in the document, "
                 "with its parameters as keyword arguments, as a new single-channel "
                 "starbench.Image of the document's size: bit for bit the weights select() with "
                 "combination 'replace' gives, white where it would select. The document and its "
                 "selection do not change. The image has the document's header keywords and "
                 "HISTORY entries naming the process, its parameters and name. Raises "
                 "ProcessError for a process that makes no selection.")
                 .c_str())
        .def(
            "selection_image",
            [](PyDocument& d, const std::string& name) {
                return std::make_unique<PyImage>(read(
                    d, [&](const Document& x) { return starbench::selection_image(x, name); }));
            },
            py::kw_only(), py::arg("name") = "image",
            "The selection as a new single-channel starbench.Image of the document's size: its "
            "weights (for an inverted selection 1 minus the samples), also while it is switched "
            "off, with the document's header keywords and a HISTORY entry naming name. To be "
            "worked on and set again with set_selection(grey_weights(image)) or "
            "set_layer_mask. The document does not change. Raises DocumentError without a "
            "selection.")
        .def("apply_to_selection", &apply_to_selection, py::arg("process"), py::pos_only(),
             py::kw_only(), py::arg("device") = py::none(), py::arg("threads") = 0,
             py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
             with_options(
                 "Applies a process that keeps the size to the weights of the selection (for an "
                 "inverted selection to 1 minus the samples, so that it acts on what is "
                 "selected), with its parameters as keyword arguments; the result becomes the "
                 "selection, not inverted and switched on. A step of kind "
                 "'process_on_selection'. Raises DocumentError without a selection or if the "
                 "result is not a single channel of weights from 0 to 1.")
                 .c_str())
        .def(
            "feather_selection",
            [](PyDocument& d, double radius, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                change_selection_edge(SelectionEdge::feather, d, radius, device, threads, progress,
                                      max_tile_pixels);
            },
            py::arg("radius"), py::kw_only(), py::arg("device") = py::none(),
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            py::arg("max_tile_pixels") = 0,
            with_options("Feathers the edges of the selection with a Gaussian blur of the radius "
                         "(its standard deviation, 0.3 to 5000 pixels). A step of kind "
                         "'process_on_selection'. Raises DocumentError without a selection and "
                         "ParameterError for a radius outside its range.")
                .c_str())
        .def(
            "grow_selection",
            [](PyDocument& d, double radius, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                change_selection_edge(SelectionEdge::grow, d, radius, device, threads, progress,
                                      max_tile_pixels);
            },
            py::arg("radius"), py::kw_only(), py::arg("device") = py::none(),
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            py::arg("max_tile_pixels") = 0,
            with_options("Grows the selection by the radius (0.5 to 100 pixels): the local "
                         "maximum over a disk of that radius; soft edges move outwards and keep "
                         "their softness. A step of kind 'process_on_selection'. Raises "
                         "DocumentError without a selection and ParameterError for a radius "
                         "outside its range.")
                .c_str())
        .def(
            "shrink_selection",
            [](PyDocument& d, double radius, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                change_selection_edge(SelectionEdge::shrink, d, radius, device, threads, progress,
                                      max_tile_pixels);
            },
            py::arg("radius"), py::kw_only(), py::arg("device") = py::none(),
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            py::arg("max_tile_pixels") = 0,
            with_options("Shrinks the selection by the radius (0.5 to 100 pixels): the local "
                         "minimum over a disk of that radius. A step of kind "
                         "'process_on_selection'. Raises DocumentError and ParameterError as "
                         "grow_selection.")
                .c_str())
        .def(
            "select_rectangle",
            [](PyDocument& d, double left, double top, double right, double bottom, double feather,
               const std::string& combination, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                select_shape(d, SelectionShape::rectangle(left, top, right, bottom), feather,
                             combination, device, threads, progress, max_tile_pixels);
            },
            py::arg("left"), py::arg("top"), py::arg("right"), py::arg("bottom"), py::kw_only(),
            py::arg("feather") = 0.0, py::arg("combination") = "replace",
            py::arg("device") = py::none(), py::arg("threads") = 0,
            py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
            with_options(
                "Makes the selection from a rectangle in image coordinates: pixels are unit "
                "squares, x grows to the right and y downwards, so (0, 0, width, height) covers "
                "the whole image; two opposite corners in any order. Each pixel gets the fraction "
                "of its square inside the shape, which gives anti-aliased edges; parts outside "
                "the image do not count. feather is 0 for none or the radius of a Gaussian blur "
                "of the edges (0.3 to 5000 pixels). combination as for select(). The new "
                "selection is switched on. A step of kind 'set_selection'. Raises DocumentError "
                "for a coordinate that is not finite or larger than 1e9 in magnitude, or a "
                "feather outside its range.")
                .c_str())
        .def(
            "select_ellipse",
            [](PyDocument& d, double left, double top, double right, double bottom, double feather,
               const std::string& combination, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                select_shape(d, SelectionShape::ellipse(left, top, right, bottom), feather,
                             combination, device, threads, progress, max_tile_pixels);
            },
            py::arg("left"), py::arg("top"), py::arg("right"), py::arg("bottom"), py::kw_only(),
            py::arg("feather") = 0.0, py::arg("combination") = "replace",
            py::arg("device") = py::none(), py::arg("threads") = 0,
            py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
            with_options("Makes the selection from the ellipse in the rectangle with these "
                         "corners (axes along x and y), as select_rectangle does.")
                .c_str())
        .def(
            "select_polygon",
            [](PyDocument& d, const py::handle& points, double feather,
               const std::string& combination, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                select_shape(d, SelectionShape::polygon(shape_points(points)), feather, combination,
                             device, threads, progress, max_tile_pixels);
            },
            py::arg("points"), py::kw_only(), py::arg("feather") = 0.0,
            py::arg("combination") = "replace", py::arg("device") = py::none(),
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            py::arg("max_tile_pixels") = 0,
            with_options("Makes the selection from a polygon, a sequence of (x, y) points in "
                         "image coordinates, closed from the last point back to the first; it may "
                         "cross itself, and a point is inside if the polygon winds around it. "
                         "Fewer than three points select nothing. Otherwise as "
                         "select_rectangle.")
                .c_str())
        .def(
            "select_lasso",
            [](PyDocument& d, const py::handle& points, double feather,
               const std::string& combination, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                select_shape(d, SelectionShape::lasso(shape_points(points)), feather, combination,
                             device, threads, progress, max_tile_pixels);
            },
            py::arg("points"), py::kw_only(), py::arg("feather") = 0.0,
            py::arg("combination") = "replace", py::arg("device") = py::none(),
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            py::arg("max_tile_pixels") = 0,
            with_options("Makes the selection from the points of a freehand line, as "
                         "select_polygon does; only the description of the step differs.")
                .c_str())
        .def(
            "select_similar",
            [](PyDocument& d, double x, double y, double tolerance, double softness,
               bool contiguous, const std::string& measure, double smoothing, double feather,
               const std::string& combination, const DeviceObject& device, long long threads,
               const ProgressObject& progress, long long max_tile_pixels) {
                const SimilarPixels similar{.seed = {x, y},
                                            .tolerance = tolerance,
                                            .softness = softness,
                                            .contiguous = contiguous,
                                            .measure = measure_argument(measure),
                                            .smoothing = smoothing};
                select_similar(d, similar, feather, combination, device, threads, progress,
                               max_tile_pixels);
            },
            py::arg("x"), py::arg("y"), py::kw_only(),
            py::arg("tolerance") = SimilarPixels{}.tolerance, py::arg("softness") = 0.0,
            py::arg("contiguous") = true, py::arg("measure") = "as_shown",
            py::arg("smoothing") = SimilarPixels{}.smoothing, py::arg("feather") = 0.0,
            py::arg("combination") = "replace", py::arg("device") = py::none(),
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            py::arg("max_tile_pixels") = 0,
            with_options(
                "Makes the selection from the pixels similar to the seed, the pixel whose square "
                "contains the image coordinates (x, y), as a magic wand does. The composite of "
                "render() is measured: measure 'as_shown' through the automatic display stretch "
                "(so that faint parts of a linear image can be told apart), 'samples' as its "
                "values. The distance to the seed is the difference of the values for a grey "
                "image, the root mean square of the differences of red, green and blue for a "
                "colour one. A distance up to tolerance (0 to 1) gives weight 1; with softness "
                "the weight falls smoothly to 0 at tolerance + softness. The values compared, "
                "the seed's and every pixel's, are first smoothed with a Gaussian of standard "
                "deviation smoothing (in pixels, 0 to 25; 0 for none) as gaussian_blur smooths "
                "an image, so that the selection follows structures rather than the noise of "
                "single pixels; pixels without a finite value take no part in it. contiguous "
                "keeps only "
                "the pixels connected to the seed through pixels of weight above 0, side by "
                "side (4-connected); otherwise every similar pixel counts. Samples that are not "
                "finite are never selected. feather and combination as for select_rectangle. A "
                "step of kind 'set_selection'. Raises DocumentError for a seed outside the "
                "image or without a finite value, or a tolerance, softness, smoothing or "
                "feather outside its range.")
                .c_str());

    // Processes and flattening.
    document
        .def("flatten_adjustment_layer", &flatten_adjustment_layer, py::arg("layer"), py::kw_only(),
             py::arg("device") = py::none(), py::arg("threads") = 0,
             py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
             py::arg("gpu_accuracy") = "reference",
             with_layer_options(
                 "Flattens an adjustment layer into the pixels: the layer is removed and what it "
                 "does (its process, blend mode, opacity and mask) goes into the pixel layer "
                 "below it, so render() gives the same composite. If several layers make up "
                 "what the adjustment layer acts on, they become one layer. Returns the "
                 "identifier of the layer that received the pixels, which becomes active. A "
                 "step of kind 'flatten_adjustment_layer'. Raises DocumentError as "
                 "flatten_problem says.")
                 .c_str())
        .def(
            "flatten_problem",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                return problem_object(
                    read(d, [&](const Document& x) { return x.flatten_problem(id); }));
            },
            py::arg("layer"),
            "Why flatten_adjustment_layer(layer) would refuse, as a str, or None if it can "
            "flatten. Raises DocumentError for an unknown layer.")
        .def("merge_down", &merge_down, py::arg("layer"), py::kw_only(),
             py::arg("device") = py::none(), py::arg("threads") = 0,
             py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
             py::arg("gpu_accuracy") = "reference",
             with_layer_options(
                 "Merges a layer into the layer directly below it, which keeps its identifier "
                 "and name, receives the result and becomes active; the layer is removed and "
                 "render() gives the same composite. Combinations that could not keep the "
                 "picture are refused. Returns the lower layer's identifier. A step of kind "
                 "'merge_down'. Raises DocumentError as merge_down_problem says.")
                 .c_str())
        .def("merge_layers", &merge_several_layers, py::arg("layers"), py::kw_only(),
             py::arg("device") = py::none(), py::arg("threads") = 0,
             py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
             py::arg("gpu_accuracy") = "reference",
             with_layer_options(
                 "Merges several layers that lie directly above each other in one group into the "
                 "lowest of them, a pixel layer, which keeps its identifier and name and becomes "
                 "active; "
                 "render() gives the same composite, and what lies below the layers never goes "
                 "into the pixels. Adjustment layers, groups and blend modes can be among them "
                 "if one of the layers covers what lies below it (a normal pixel layer with "
                 "opacity 1 and no mask); without one, only normal pixel layers that no layer is "
                 "clipped to merge, or a pixel layer with layers clipped to it. Returns the lowest "
                 "layer's identifier. One step of kind "
                 "'merge_down'. Raises DocumentError "
                 "as merge_layers_problem says.")
                 .c_str())
        .def("merge_group", &merge_group, py::arg("group"), py::kw_only(),
             py::arg("device") = py::none(), py::arg("threads") = 0,
             py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
             py::arg("gpu_accuracy") = "reference",
             with_layer_options(
                 "Makes a group one pixel layer that holds what the group's layers gave over "
                 "what lies below the group. The layer keeps the group's identifier, name, "
                 "place, visibility, opacity and mask, so render() gives the same composite, "
                 "and becomes active. Where the group's layers do not cover what lies below it, "
                 "that is in the new layer's pixels as well. Returns the identifier. A step of "
                 "kind 'merge_group'. Raises DocumentError for an empty group or a layer that "
                 "is not a group.")
                 .c_str())
        .def(
            "merge_down_problem",
            [](PyDocument& d, const LayerObject& layer) {
                const LayerId id = layer_argument(layer);
                return problem_object(
                    read(d, [&](const Document& x) { return x.merge_down_problem(id); }));
            },
            py::arg("layer"),
            "Why merge_down(layer) would refuse, as a str, or None if it can merge. Raises "
            "DocumentError for an unknown layer.")
        .def(
            "merge_layers_problem",
            [](PyDocument& d, const LayersObject& layers) {
                const std::vector<LayerId> ids = layers_argument(layers);
                return problem_object(
                    read(d, [&](const Document& x) { return x.merge_layers_problem(ids); }));
            },
            py::arg("layers"),
            "Why merge_layers(layers) would refuse, as a str, or None if it can merge. Raises "
            "DocumentError for an unknown layer and for no layer at all.")
        .def("flatten_image", &flatten_image, py::kw_only(), py::arg("device") = py::none(),
             py::arg("threads") = 0, py::arg("progress") = py::none(),
             py::arg("max_tile_pixels") = 0, py::arg("gpu_accuracy") = "reference",
             with_layer_options(
                 "Replaces all layers by one pixel layer that holds the composite of render(). "
                 "Hidden layers and groups are dropped with the others. The layer keeps the "
                 "identifier and name of the lowest visible pixel layer (one in a hidden group "
                 "counts as hidden); its identifier is returned. A step of "
                 "kind 'flatten_image'; none if the document is a single plain pixel layer.")
                 .c_str())
        .def(
            "paint_stroke",
            [](PyDocument& d, const py::handle& points, const py::handle& value,
               const OptionalLayerObject& layer, bool mask, double diameter, double hardness,
               double opacity, double flow, long long threads, const ProgressObject& progress) {
                return stroke_on_document(d, points, paint_values(value), layer, mask,
                                          Brush{.diameter = diameter,
                                                .hardness = hardness,
                                                .opacity = opacity,
                                                .flow = flow},
                                          threads, progress);
            },
            py::arg("points"), py::arg("value"), py::kw_only(), py::arg("layer") = py::none(),
            py::arg("mask") = false, py::arg("diameter") = Brush{}.diameter,
            py::arg("hardness") = Brush{}.hardness, py::arg("opacity") = Brush{}.opacity,
            py::arg("flow") = Brush{}.flow, py::arg("threads") = 0,
            py::arg("progress") = py::none(),
            (std::string("Paints a stroke with a round brush: value into the pixels of a pixel "
                         "layer (a number for every channel, or one number per channel) or a "
                         "grey from 0 to 1 into a mask. Returns whether it painted a pixel; if "
                         "so, it is a step of kind 'paint'.") +
             brush_text)
                .c_str())
        .def(
            "erase_stroke",
            [](PyDocument& d, const py::handle& points, const OptionalLayerObject& layer, bool mask,
               double diameter, double hardness, double opacity, double flow, long long threads,
               const ProgressObject& progress) {
                return stroke_on_document(d, points, std::nullopt, layer, mask,
                                          Brush{.diameter = diameter,
                                                .hardness = hardness,
                                                .opacity = opacity,
                                                .flow = flow},
                                          threads, progress);
            },
            py::arg("points"), py::kw_only(), py::arg("layer") = py::none(),
            py::arg("mask") = false, py::arg("diameter") = Brush{}.diameter,
            py::arg("hardness") = Brush{}.hardness, py::arg("opacity") = Brush{}.opacity,
            py::arg("flow") = Brush{}.flow, py::arg("threads") = 0,
            py::arg("progress") = py::none(),
            (std::string("Erases with a round brush. A document has no transparency, so erasing "
                         "hides: on a mask the stroke paints 0; on a layer it paints 0 into the "
                         "layer's mask, which a layer without one gets first, so that the layers "
                         "below show. The bottom layer cannot be erased. Returns whether it "
                         "changed a pixel; if so, it is a step of kind 'paint'.") +
             brush_text)
                .c_str())
        .def(
            "clone_stroke",
            [](PyDocument& d, const py::handle& points, const py::handle& offset,
               const std::string& source, const OptionalLayerObject& layer, double diameter,
               double hardness, double opacity, double flow, long long threads,
               const ProgressObject& progress) {
                return clone_on_document(d, points, offset, source, layer,
                                         Brush{.diameter = diameter,
                                               .hardness = hardness,
                                               .opacity = opacity,
                                               .flow = flow},
                                         threads, progress);
            },
            py::arg("points"), py::arg("offset"), py::kw_only(), py::arg("source") = "layer",
            py::arg("layer") = py::none(), py::arg("diameter") = Brush{}.diameter,
            py::arg("hardness") = Brush{}.hardness, py::arg("opacity") = Brush{}.opacity,
            py::arg("flow") = Brush{}.flow, py::arg("threads") = 0,
            py::arg("progress") = py::none(),
            (std::string(
                 "Paints a stroke of the clone stamp into the pixels of a pixel layer, to retouch "
                 "a satellite trail or an artefact with the background next to it: every pixel "
                 "(x, y) the brush covers takes the samples of the pixel (x + dx, y + dy), with "
                 "offset = (dx, dy) in whole pixels, mixed in by the brush's weight. The samples "
                 "are copied without interpolation, so their noise stays as it is; a hard brush "
                 "(hardness 1) at opacity 1 copies them exactly. Where (x + dx, y + dy) lies "
                 "outside the image nothing is painted. source 'layer' takes the layer's own "
                 "pixels, 'image' the composite of the layers up to and including the layer "
                 "(layers above it are left out, since they act on its result; computed on the "
                 "CPU unless the render cache holds it). The source is read as it was before the "
                 "stroke, so the stroke never takes what it has just painted. Masks are not "
                 "cloned on. Returns whether it painted a pixel; if so, it is a step of kind "
                 "'paint', described as \"Clone stroke on 'Image' from itself, offset (12, "
                 "-40)\".\n\n"
                 "points is the path of the brush's centre, a sequence of (x, y) points in "
                 "image coordinates; one point paints a single dab. diameter, hardness, opacity "
                 "and flow are those of paint_stroke. Without layer the stroke goes to what the "
                 "target rule names (see target), which must be a layer's pixels; with layer to "
                 "that layer's pixels. The selection limits the stroke. threads and progress work "
                 "as for processes. Raises DocumentError for a stroke, offset (beyond 1e9 pixels) "
                 "or target the document refuses."))
                .c_str())
        .def(
            "paint_gradient",
            [](PyDocument& d, const py::handle& start, const py::handle& end,
               const py::handle& start_value, const py::handle& end_value, const std::string& shape,
               bool smooth, double opacity, const OptionalLayerObject& layer, bool mask,
               long long threads, const ProgressObject& progress) {
                const Gradient gradient{.shape = gradient_shape_argument(shape),
                                        .start = named_point(start, "start"),
                                        .end = named_point(end, "end"),
                                        .smooth = smooth,
                                        .opacity = opacity};
                return gradient_on_document(d, gradient, paint_values(start_value),
                                            paint_values(end_value), layer, mask, threads,
                                            progress);
            },
            py::arg("start"), py::arg("end"), py::arg("start_value"), py::arg("end_value"),
            py::kw_only(), py::arg("shape") = "linear", py::arg("smooth") = false,
            py::arg("opacity") = 1.0, py::arg("layer") = py::none(), py::arg("mask") = false,
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            (std::string(
                 "Paints a gradient from start_value at start to end_value at end, two (x, y) "
                 "points in image coordinates; each pixel is measured at its centre. shape "
                 "'linear' runs along the line from start to end and is the same across it; "
                 "'radial' runs from start out to the circle through end. Beyond the ends the "
                 "gradient keeps their values. smooth eases in and out (smoothstep) instead of "
                 "a straight ramp. opacity (0 to 1) is how much it covers what it is painted on. "
                 "The values are a number (for every channel) or one per channel for pixels, a "
                 "grey from 0 to 1 for a mask. Returns whether it painted a pixel; if so, it is "
                 "a step of kind 'gradient'. Raises DocumentError also for start equal to end "
                 "and for coordinates that are not finite or larger than 1e9.") +
             paint_target_text)
                .c_str())
        .def(
            "fill",
            [](PyDocument& d, const py::handle& value, double opacity,
               const OptionalLayerObject& layer, bool mask, long long threads,
               const ProgressObject& progress) {
                return fill_document(d, paint_values(value), opacity, layer, mask, threads,
                                     progress);
            },
            py::arg("value"), py::kw_only(), py::arg("opacity") = 1.0,
            py::arg("layer") = py::none(), py::arg("mask") = false, py::arg("threads") = 0,
            py::arg("progress") = py::none(),
            (std::string("Fills with value: a number (for every channel) or one per channel for "
                         "pixels, a grey from 0 to 1 for a mask. opacity (0 to 1) is how much it "
                         "covers what was there. Returns whether it changed a pixel's weight "
                         "(none if the selection excludes all); if so, it is a step of kind "
                         "'fill'.") +
             paint_target_text)
                .c_str())
        .def(
            "transform_layer",
            [](PyDocument& d, const OptionalLayerObject& layer, double dx, double dy,
               double scale_x, double scale_y, double rotation, const py::handle& pivot,
               const std::string& interpolation, long long threads,
               const ProgressObject& progress) {
                LayerTransform transform;
                transform.dx = dx;
                transform.dy = dy;
                transform.scale_x = scale_x;
                transform.scale_y = scale_y;
                transform.rotation = rotation;
                return transform_document_layer(d, layer, transform, pivot, interpolation, threads,
                                                progress);
            },
            py::arg("layer") = py::none(), py::kw_only(), py::arg("dx") = 0.0, py::arg("dy") = 0.0,
            py::arg("scale_x") = 1.0, py::arg("scale_y") = 1.0, py::arg("rotation") = 0.0,
            py::arg("pivot") = py::none(), py::arg("interpolation") = "lanczos3",
            py::arg("threads") = 0, py::arg("progress") = py::none(),
            "Moves, scales, rotates or flips a layer (the active layer without layer): its "
            "pixels and its mask together, within the document's size; the selection does not "
            "limit it. A point q lands at pivot + R S (q - pivot) + (dx, dy): scaled by scale_x "
            "and scale_y along x and y (a negative scale flips; magnitudes 0.01 to 100), then "
            "rotated by rotation degrees (clockwise as the image is shown, y pointing down), "
            "both about pivot, an (x, y) point (None: the centre of the image), then moved by "
            "dx and dy pixels. interpolation is 'nearest', 'bilinear', 'bicubic' or 'lanczos3' "
            "(the default); bicubic and lanczos3 are limited to the range of the samples they "
            "are made of, so that no dark ring appears around stars, and all but nearest "
            "average over the area when scaling down. Moves by whole pixels, flips and turns "
            "by multiples of 90 degrees copy the samples exactly. Where the layer no longer "
            "covers the image, a layer above the bottom one gets mask weight 0 there (a mask is "
            "added if it has none) and the bottom layer turns black; an adjustment layer needs "
            "a mask, which is what moves. Returns whether it moved anything (a transform that "
            "leaves every point in place records nothing); if so, it is a step of kind "
            "'transform_layer'. threads and progress work as for processes; it is computed on "
            "the CPU. Raises ValueError for an unknown interpolation and DocumentError for "
            "numbers or a layer the document refuses.")
        .def("apply", &apply_process, py::arg("process"), py::pos_only(), py::kw_only(),
             py::arg("layer") = py::none(), py::arg("mask") = false, py::arg("all_layers") = false,
             py::arg("keep_model") = "none", py::arg("device") = py::none(), py::arg("threads") = 0,
             py::arg("progress") = py::none(), py::arg("max_tile_pixels") = 0,
             py::arg("gpu_accuracy") = "reference",
             with_options(
                 "Applies a process to the document, with its parameters as keyword arguments as "
                 "for the process's function. process is the identifier of a process or its "
                 "ProcessDeclaration.\n\n"
                 "gpu_accuracy, on a GPU device: 'reference' (the default) or 'fast' for the "
                 "process's fast variant in 32-bit floating point, within its "
                 "fast_gpu_tolerance of the CPU's result (a process without one runs with the "
                 "reference). The document keeps the result of such a step as it came out: undo "
                 "and redo give it back bit for bit, also without the device.\n\n"
                 "Without layer, a process that keeps the size acts on what the target rule "
                 "names (see target), and a process that changes the size, such as a crop, acts "
                 "on the whole image: every pixel layer, mask and the selection, and the "
                 "document's size changes (a step of kind 'whole_image_process'). With layer, "
                 "the process acts on that layer's pixels, or on its mask if mask is True. With "
                 "a selection that is switched on, each sample of the result is mixed with the "
                 "original by the selection's weight. A step of kind 'process'.\n\n"
                 "A process that always acts on every layer (ProcessDeclaration.every_layer, "
                 "such as convert_to_srgb) follows neither rule: with or without layer or "
                 "all_layers it acts on the pixels of every pixel layer as one step, and the "
                 "selection does not limit it. It is refused with mask=True, and without layer "
                 "and all_layers while the active layer's mask is chosen.\n\n"
                 "all_layers=True applies a process that keeps the size to the pixels of every "
                 "pixel layer as one step that one undo takes back: adjustment "
                 "layers are skipped, hidden layers and those in groups included, masks stay "
                 "untouched, the selection limits every layer alike (but for a process with "
                 "every_layer, see above), and a process that measures "
                 "on its input measures on each layer for itself. Not with layer, mask or "
                 "keep_model; refused while the active layer's mask is chosen (again but for a "
                 "process with every_layer), and for a process "
                 "that makes a selection, changes only the header or changes the size (which acts "
                 "on every layer already). The step's all_layers is True.\n\n"
                 "keep_model, for a process that fits a model to the image (the background of "
                 "gradient_removal with result 'corrected'): 'none' (the default) corrects; "
                 "'separate_image' corrects as well and returns the model as a new "
                 "starbench.Image; 'layer' leaves the target's pixels as they are and lays the "
                 "correction as a new pixel layer above it, with the blend mode 'subtract' or "
                 "'divide', so that the composite is the corrected image (merge_down makes it "
                 "the target's pixels). Either way one step, whose kept_model says which; it "
                 "acts on what the target rule names. Returns None unless the model is "
                 "returned.\n\n"
                 "What the process warns about (the cautions of halo_removal, an object in the "
                 "background model of gradient_removal, samples outside 0 to 1) comes as a "
                 "UserWarning once the document holds the result, as with starbench.apply.\n\n"
                 "Raises KeyError for an unknown process, ParameterError for parameters that are "
                 "not allowed, DocumentError if there is no target (or no such layer, a layer "
                 "without pixels or mask, a mask result outside 0 to 1), ProcessError if the "
                 "process fails or changes the size and a layer is given, and GpuError if the "
                 "device fails.")
                 .c_str())
        .def("render", &render, py::kw_only(), py::arg("device") = py::none(),
             py::arg("threads") = 0, py::arg("progress") = py::none(),
             py::arg("max_tile_pixels") = 0, py::arg("gpu_accuracy") = "reference",
             with_layer_options(
                 "The composite of all visible layers as a read-only numpy array of float32 with "
                 "shape (channels, height, width), without metadata and without a copy: the "
                 "document keeps the composites in its render cache, so rendering an unchanged "
                 "document computes nothing, and after a change only the layers from the changed "
                 "one upwards are computed. Adjustment layers run their processes on the device "
                 "if one is given.")
                 .c_str())
        .def("flattened_image", &flattened_image, py::kw_only(), py::arg("device") = py::none(),
             py::arg("threads") = 0, py::arg("progress") = py::none(),
             py::arg("max_tile_pixels") = 0, py::arg("gpu_accuracy") = "reference",
             with_layer_options("The composite as a new starbench.Image with the document's "
                                "metadata: render(), then one copy. The document does not change.")
                 .c_str())
        .def_property_readonly(
            "last_render_statistics",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.last_render_statistics(); });
            },
            "What the last render did, as RenderStatistics.")
        .def_property_readonly(
            "render_cache_memory",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.render_cache_memory(); });
            },
            "Bytes of samples held by the render cache.")
        .def_property(
            "render_cache_limit",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.render_cache_limit(); });
            },
            [](PyDocument& d, long long bytes) {
                const std::size_t limit = byte_limit(bytes);
                change(d, [&](Document& x) { x.set_render_cache_limit(limit); });
            },
            "The most bytes the render cache holds (2 GiB unless set); 0 keeps nothing. Not a "
            "history step.")
        .def(
            "drop_render_cache",
            [](PyDocument& d) { change(d, [](Document& x) { x.drop_render_cache(); }); },
            "Empties the render cache. Not a history step.");

    // History.
    document
        .def_property_readonly(
            "history",
            [](PyDocument& d) {
                return read(d, [](const Document& x) {
                    py::list steps;
                    for (const HistoryStep& step : x.history()) {
                        steps.append(py::cast(step, py::return_value_policy::copy));
                    }
                    return steps;
                });
            },
            "All steps as a new list of HistoryStep, oldest first, including steps that were "
            "undone and can be redone.")
        .def_property_readonly(
            "history_position",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.history_position(); });
            },
            "The number of applied steps: the steps before this position are done, those from "
            "it on were undone.")
        .def_property_readonly(
            "can_undo",
            [](PyDocument& d) { return read(d, [](const Document& x) { return x.can_undo(); }); },
            "Whether undo() can move: there is a step to undo and the state before it can still "
            "be restored.")
        .def_property_readonly(
            "can_redo",
            [](PyDocument& d) { return read(d, [](const Document& x) { return x.can_redo(); }); },
            "Whether redo() can move.")
        .def(
            "undo",
            [](PyDocument& d, long long threads, const ProgressObject& progress) {
                move_in_history(HistoryMove::undo, d, 0, threads, progress);
            },
            py::kw_only(), py::arg("threads") = 0, py::arg("progress") = py::none(),
            (std::string("Undoes the last applied step: the document becomes exactly as it was "
                         "before it, with identical samples, layers, identifiers, names, masks, "
                         "selection, size, metadata and active layer. Raises DocumentError if "
                         "there is nothing to undo or the state can no longer be restored "
                         "exactly.") +
             undo_options_text)
                .c_str())
        .def(
            "redo",
            [](PyDocument& d, long long threads, const ProgressObject& progress) {
                move_in_history(HistoryMove::redo, d, 0, threads, progress);
            },
            py::kw_only(), py::arg("threads") = 0, py::arg("progress") = py::none(),
            (std::string("Redoes the first undone step: the document becomes exactly as it was "
                         "after it. Raises DocumentError if there is nothing to redo.") +
             undo_options_text)
                .c_str())
        .def(
            "move_to",
            [](PyDocument& d, long long position, long long threads,
               const ProgressObject& progress) {
                const std::size_t at = position_argument(position, "History position");
                move_in_history(HistoryMove::to_position, d, at, threads, progress);
            },
            py::arg("position"), py::kw_only(), py::arg("threads") = 0,
            py::arg("progress") = py::none(),
            (std::string("Goes to the state after the first position steps of the history (0 "
                         "is the state before the first step, len(history) the state after the "
                         "last) in one move, as repeated undo or redo would; the history keeps "
                         "all its steps. Nothing happens for the current position. Raises "
                         "DocumentError for a position beyond the history or a state that can no "
                         "longer be restored.") +
             undo_options_text)
                .c_str())
        .def(
            "can_move_to",
            [](PyDocument& d, long long position) {
                if (position < 0) {
                    return false;
                }
                return read(d, [&](const Document& x) {
                    return x.can_move_to(static_cast<std::size_t>(position));
                });
            },
            py::arg("position"),
            "Whether move_to(position) can go there: it is the current state or can still be "
            "restored. False for a position outside the history.")
        .def(
            "state_info",
            [](PyDocument& d, long long position) {
                const std::size_t at = position_argument(position, "History position");
                return read(d, [&](const Document& x) { return x.state_info(at); });
            },
            py::arg("position"),
            "Where the state after the first position steps is kept and what restoring it would "
            "cost, as StateInfo. Raises DocumentError for a position beyond the history.")
        .def_property_readonly(
            "history_memory",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.history_memory(); });
            },
            "Bytes of samples that the history keeps in memory, for the states other than the "
            "current one.")
        .def_property_readonly(
            "history_disk",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.history_disk(); });
            },
            "Bytes of the files that hold images of the states of the history.")
        .def_property_readonly(
            "history_storage",
            [](PyDocument& d) {
                return read(d, [](const Document& x) { return x.history_storage(); });
            },
            "The HistoryStorage that keeps the images of the history; its settings apply to "
            "every document that shares it.");
}

} // namespace starbench::python
