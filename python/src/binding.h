// SPDX-License-Identifier: GPL-3.0-or-later

// Parts of the extension module starbench._engine that several of its source files use. The rules
// for ownership, lifetimes, locks and threads are written down at the top of module.cpp; the
// comments here refer to them.

#pragma once

#include <starbench/credit.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/star_catalogue.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace starbench::python {

namespace py = pybind11;

// --- Images -----------------------------------------------------------------------------------

/// The object behind starbench.Image.
class PyImage {
  public:
    /// Takes the image over without copying its samples. The image must not be empty.
    explicit PyImage(Image image);

    PyImage(const PyImage&) = delete;
    PyImage& operator=(const PyImage&) = delete;
    PyImage(PyImage&&) = delete;
    PyImage& operator=(PyImage&&) = delete;
    ~PyImage() = default;

    /// The samples and metadata: never null, never an empty image. Read and replaced only while an
    /// ImageLock of this image is held. Each numpy view holds a copy of this pointer (module.cpp,
    /// "Views"), so use_count() - 1 is the number of views (and of other holders, of which there
    /// are none while the lock is held).
    std::shared_ptr<Image> storage;

  private:
    friend class ImageLock;
    std::mutex mutex_;
    /// The thread that holds mutex_, or the default id; used to recognise a thread that asks for
    /// the lock again (a progress callback that uses the image being processed).
    std::atomic<std::thread::id> holder_{};
};

/// Holds the lock of a PyImage for one operation (module.cpp, "Locks").
///
/// Construct it with the GIL held. If another thread holds the lock, the constructor waits for it
/// with the GIL released. If the calling thread holds it already, it throws std::runtime_error
/// (RuntimeError in Python) instead of deadlocking. The destructor may run with or without the
/// GIL.
class ImageLock {
  public:
    explicit ImageLock(PyImage& image);
    ~ImageLock();
    ImageLock(const ImageLock&) = delete;
    ImageLock& operator=(const ImageLock&) = delete;
    ImageLock(ImageLock&&) = delete;
    ImageLock& operator=(ImageLock&&) = delete;

  private:
    PyImage& image_;
};

/// The PyImage behind a Python object; throws TypeError (with what was given) if it is not a
/// starbench.Image.
[[nodiscard]] PyImage& image_argument(const py::handle& object, const char* function);

/// An engine image from a Python object: a copy of a starbench.Image (samples and metadata,
/// copied under the image's lock with the GIL released), or the samples of an array-like,
/// converted and copied as Image(array) does them. Throws TypeError or ValueError for anything
/// else.
[[nodiscard]] Image image_value(const py::handle& object);

/// A read-only numpy array of float32 with shape (channels, height, width) over the samples of an
/// immutable image, without a copy; the array keeps the image alive (module.cpp, "Documents").
[[nodiscard]] py::array_t<float> read_only_samples(std::shared_ptr<const Image> image);

/// A writable numpy array of float32 with shape (channels, height, width) that owns the image.
[[nodiscard]] py::array_t<float> owned_samples(Image image);

/// Header keywords as a new list of starbench.Keyword, and back from an iterable of Keyword
/// objects or tuples (name, value) or (name, value, comment), as Image.keywords takes them.
[[nodiscard]] py::list keywords_list(const std::vector<HeaderKeyword>& keywords);
[[nodiscard]] std::vector<HeaderKeyword> keywords_argument(const py::iterable& items);

/// An ICC profile as bytes, and back from bytes, a bytes-like object or None (no profile).
[[nodiscard]] py::bytes icc_profile_bytes(const std::vector<std::byte>& profile);
[[nodiscard]] std::vector<std::byte> icc_profile_argument(const py::handle& value);

/// A display function as a starbench.DisplayFunction (a copy) or None, and back from one of
/// those; anything else is a TypeError.
[[nodiscard]] py::object display_function_object(const std::optional<DisplayFunction>& function);
[[nodiscard]] std::optional<DisplayFunction> display_function_argument(const py::handle& value);

// --- Engine calls -------------------------------------------------------------------------------

/// One call into the engine from Python, registered for the duration of the call so that the
/// interpreter's shutdown can cancel it and wait for it (module.cpp, "Interpreter shutdown").
///
/// Construct and destroy it with the GIL held. The constructor throws std::runtime_error once the
/// shutdown has begun.
class EngineCall {
  public:
    EngineCall();
    ~EngineCall();
    EngineCall(const EngineCall&) = delete;
    EngineCall& operator=(const EngineCall&) = delete;
    EngineCall(EngineCall&&) = delete;
    EngineCall& operator=(EngineCall&&) = delete;

    /// The flag for ExecutionContext::cancel.
    [[nodiscard]] const std::atomic<bool>* cancel_flag() const noexcept { return &cancel_; }

    /// Asks the engine to stop. Thread-safe.
    void cancel() noexcept { cancel_.store(true, std::memory_order_relaxed); }

  private:
    std::atomic<bool> cancel_{false};
};

/// Cancels every engine call that is running, refuses new ones and waits until the running ones
/// have returned; then closes every GPU device that is still open. Registered with atexit.
void shut_down();

/// Called by shut_down: closes the GPU devices that are still open (gpu.cpp).
void close_all_gpu_devices();

// --- Progress ---------------------------------------------------------------------------------

/// Connects an engine call to Python (module.cpp, "Progress, cancellation and signals"): it
/// forwards progress reports to the Python callback, at most every report_interval, and on the
/// main thread it lets Python's signal handlers run, so that Ctrl-C works. An exception raised
/// there cancels the engine call and is kept, to be raised once the engine has stopped.
///
/// Construct and destroy it with the GIL held, on the thread that calls the engine. The function
/// returned by engine_progress is for ExecutionContext::progress: the engine calls it without
/// the GIL, on that same thread.
class ProgressBridge {
  public:
    static constexpr std::chrono::milliseconds report_interval{100};

    /// callback is None or a callable that receives a float.
    ProgressBridge(py::object callback, EngineCall& call);

    /// Calls the callback with fraction, with the GIL held. Throws what the callback throws.
    void report(double fraction) const;

    [[nodiscard]] std::function<void(double)> engine_progress();

    /// Throws the exception kept from the callback or a signal handler, if there is one. Call it
    /// with the GIL held after the engine has returned or thrown.
    void rethrow_kept_exception() const;

  private:
    void from_engine(double fraction);

    py::object callback_;
    EngineCall& call_;
    bool main_thread_ = false;
    bool has_callback_ = false;
    std::chrono::steady_clock::time_point last_report_;
    std::exception_ptr kept_;
};

/// The options every engine call that computes takes from Python, checked: threads >= 0 and the
/// progress callback None or callable. Throws ValueError or TypeError.
struct CallOptions {
    unsigned threads = 0;
    py::object progress;
};
[[nodiscard]] CallOptions call_options(long long threads, const py::object& progress);

/// The execution context of an engine call: its cancellation flag, the thread limit and the
/// bridge's progress function. The GPU settings are left to the caller.
[[nodiscard]] ExecutionContext execution_context(const CallOptions& options, const EngineCall& call,
                                                 ProgressBridge& bridge);

/// Sets the context's findings to keep the warnings of the findings that carry them (a
/// background model of Gradient Removal, the cautions of Halo Removal, samples outside 0 to 1
/// that a bridge limited or that Pixel Math's result holds) in warnings, which must outlive the
/// call; raise_warnings gives them to Python once the GIL is held again.
void collect_warnings(ExecutionContext& context, std::vector<std::string>& warnings);

/// Each warning as a UserWarning; throws error_already_set where a warnings filter raises one.
/// Called with the GIL held.
void raise_warnings(const std::vector<std::string>& warnings);

// --- The star catalogue -------------------------------------------------------------------------

/// What a transport of Python raised while the engine ran without the GIL (catalogue.cpp): the
/// exception to raise once the engine has stopped.
struct TransportFailure {
    std::exception_ptr kept;
};

/// The star catalogue of an engine call as starbench.solve opens it (catalogue.cpp): the local
/// catalogue's folder (none for none), the cache folder (none for the standard one) and the
/// transport (a callable, as starbench.urllib_transport; None for no online queries). An
/// exception that the transport raises cancels the call and is kept in failure. Call it with the
/// GIL held; the catalogue goes with the GIL held as well.
[[nodiscard]] std::unique_ptr<StarCatalogue>
call_catalogue(const std::optional<std::filesystem::path>& local,
               const std::optional<std::filesystem::path>& cache, const py::object& transport,
               const std::shared_ptr<TransportFailure>& failure, EngineCall& call);

// --- Processes and parameters -------------------------------------------------------------------

/// The process named by a Python object: its identifier (a str) or its ProcessDeclaration.
/// Throws KeyError for an unknown identifier and TypeError for another object.
[[nodiscard]] const Process& process_argument(const py::handle& object);

/// The parameter set of a process from keyword arguments: its defaults with the given values set,
/// each of the parameter's type (execution.cpp, "Parameters"). Throws ParameterError. Conditions
/// that involve several parameters are not checked here (Process::check).
[[nodiscard]] ParameterSet parameter_set(const Process& process, const py::dict& values);

/// A parameter value as a Python object: bool, int, float, str, or a tuple of (x, y) tuples of
/// floats for a point list.
[[nodiscard]] py::object parameter_value_object(const ParameterValue& value);

// --- GPU devices --------------------------------------------------------------------------------

/// The device behind a starbench.GpuDevice argument for a process, kept alive for the call: null
/// for None. Throws TypeError for another object and ValueError for a closed device.
[[nodiscard]] std::shared_ptr<GpuDevice> device_argument(const py::handle& object);

/// A docstring with the credits of the operation (starbench/credit.h) as its last paragraphs,
/// kept for the life of the module.
[[nodiscard]] const char* with_credits(const char* text, const std::vector<Credit>& credits);

// --- Argument types ---------------------------------------------------------------------------

/// Accepts every object: for arguments that the function checks itself, so that a wrong argument
/// gets an error that says what was expected, rather than pybind11's general one.
inline int any_object(PyObject* /*object*/) noexcept { return 1; }

/// An argument that must be a starbench.Image, checked with image_argument; the type gives the
/// name that signatures show.
class ImageObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(ImageObject, py::object, any_object)
};

/// A progress argument, None or a callable, checked with call_options; the type gives the name
/// that signatures show.
class ProgressObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(ProgressObject, py::object, any_object)
};

/// A device argument, None or a starbench.GpuDevice, checked with device_argument.
class DeviceObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(DeviceObject, py::object, any_object)
};

/// A process argument, checked with process_argument.
class ProcessObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(ProcessObject, py::object, any_object)
};

/// Samples: a starbench.Image or an array-like, converted with image_value.
class SamplesObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(SamplesObject, py::object, any_object)
};

/// A layer of a document: its identifier (an int) or a starbench.Layer (document.cpp).
class LayerObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(LayerObject, py::object, any_object)
};

/// Several layers, each as LayerObject, in any iterable.
class LayersObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(LayersObject, py::object, any_object)
};

/// A layer as LayerObject, or None.
class OptionalLayerObject : public py::object {
  public:
    PYBIND11_OBJECT_DEFAULT(OptionalLayerObject, py::object, any_object)
};

// --- Registration of the parts of the module ------------------------------------------------

void register_errors(py::module_& module);
void register_image(py::module_& module);
void register_declarations(py::module_& module);
void register_execution(py::module_& module);
void register_gpu(py::module_& module);
void register_external_tools(py::module_& module);
void register_history_storage(py::module_& module);
void register_document(py::module_& module);
void register_frames(py::module_& module);
void register_integration(py::module_& module);
void register_local_normalisation(py::module_& module);
void register_registration(py::module_& module);
void register_star_field(py::module_& module);
void register_illumination(py::module_& module);
void register_line_profile(py::module_& module);
void register_channels(py::module_& module);
void register_mosaic(py::module_& module);
void register_spectra(py::module_& module);
void register_catalogue(py::module_& module);
void register_preprocessing(py::module_& module);

} // namespace starbench::python

namespace pybind11::detail {

template <> struct handle_type_name<starbench::python::ImageObject> {
    static constexpr auto name = const_name("starbench.Image");
};

template <> struct handle_type_name<starbench::python::ProgressObject> {
    static constexpr auto name = const_name("collections.abc.Callable[[float], object] | None");
};

template <> struct handle_type_name<starbench::python::DeviceObject> {
    static constexpr auto name = const_name("starbench.GpuDevice | None");
};

template <> struct handle_type_name<starbench::python::ProcessObject> {
    static constexpr auto name = const_name("str | starbench.ProcessDeclaration");
};

template <> struct handle_type_name<starbench::python::SamplesObject> {
    static constexpr auto name = const_name("starbench.Image | numpy.typing.ArrayLike");
};

template <> struct handle_type_name<starbench::python::LayerObject> {
    static constexpr auto name = const_name("int | starbench.Layer");
};

template <> struct handle_type_name<starbench::python::LayersObject> {
    static constexpr auto name = const_name("collections.abc.Iterable[int | starbench.Layer]");
};

template <> struct handle_type_name<starbench::python::OptionalLayerObject> {
    static constexpr auto name = const_name("int | starbench.Layer | None");
};

} // namespace pybind11::detail
