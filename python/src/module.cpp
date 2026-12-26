// SPDX-License-Identifier: GPL-3.0-or-later

// The extension module starbench._engine: images, process declarations, processes, statistics,
// image files, GPU devices, external tools and documents of the engine, for Python. The package
// starbench (python/starbench) builds the public interface on it; the function of each process is
// generated there from the process declarations. Nothing in this module knows about a particular
// process.
//
// Ownership, lifetimes, locks and threads
// =======================================
//
// Images. A starbench.Image is a PyImage, owned by its Python object. Its samples and metadata are
// a starbench::Image held through a std::shared_ptr, the storage. The storage is never empty, and
// apart from the PyImage only numpy views hold it.
//
// Views. Image.samples is a numpy array of float32 with shape (channels, height, width) whose
// memory is the sample buffer of the storage itself, laid out as the engine lays it out: channel
// after channel, each row by row from the top. No sample is copied. The array's base is a capsule
// that holds a copy of the shared_ptr to the storage, so the buffer lives as long as any array
// that refers to it, arrays derived from the view (slices, reshapes) included, and also after the
// Image itself is gone. A view is writable; writing to it changes the image.
//
// Processes replace the image's buffer. Process::apply computes the result into a new buffer,
// moves it into the image and frees the old one. A buffer that a view refers to must never be
// freed, so apply first looks, under the image's lock, at the storage's use count, which tells
// whether there are views (none can be created while the lock is held):
// - No views: the engine works on the storage itself. Nothing is copied. Arrays obtained later
//   refer to the new buffer.
// - Views: the engine works on a copy of the image. If the result has the size of the image, its
//   samples are copied into the storage's buffer and its metadata into the storage, so the views
//   stay the image's views and show the result, as after an in-place numpy operation. A result of
//   another size becomes a new storage; the old one keeps the samples from before the process,
//   lives as long as its views and is no longer the image's (crop is such a process). This costs
//   a copy of the image before and one after the process, and memory for three images instead
//   of two.
// Either way the engine's guarantee holds: a process that fails or is cancelled leaves the image,
// and with it every view, exactly as it was.
//
// Image.copy() and creating an image from an array copy the samples once; loading a file moves
// the loaded image into a new storage without a copy.
//
// Locks. Every operation on a PyImage holds the image's lock (ImageLock) while it reads or
// replaces the storage, quick ones such as reading the size included. Engine operations
// (processes, statistics, saving, copying) hold it for their whole duration, so they are
// serialised per image. A thread that wants a lock another thread holds waits for it with the GIL
// released. No thread waits for an image lock while it holds the GIL, and the engine takes no
// lock but the GIL while an image lock is held, so the two cannot deadlock. A thread that asks for
// a lock it holds already, which happens when a progress callback uses the image being processed,
// gets a RuntimeError. A progress callback may use other images, which takes their locks while its
// own image is locked: two threads whose callbacks each use the image the other thread is
// processing wait for each other forever, and nothing detects that. The same holds for an external
// tool that uses the graphics card (one such run at a time, engine/src/external/graphics_turn.h):
// a run waits for its turn with its image locked, so a callback of the run that holds the turn
// that uses the image of a run waiting behind it (or waits for a thread that starts such a run)
// waits forever. A run started on the callback's own thread fails at once instead. Views are not
// covered by the lock: writing to a view in one thread while an engine operation in another thread
// reads or replaces its buffer is a data race, as between any two threads that use one numpy array
// without synchronisation; the memory stays valid regardless.
//
// The GIL. Engine work (loading, saving, statistics, processes, copying images, listing and
// opening GPU devices) runs with the GIL released, so other Python threads run meanwhile and
// several threads can use the engine at once on different images. No Python object is touched
// without the GIL: arguments are converted and checked before the GIL is released, progress
// reports take the GIL before they call Python, and every py::object that lives across a released
// region is destroyed only after the GIL has been taken again.
//
// Progress, cancellation and signals. Each engine call that computes has a cancellation flag
// (EngineCall) and a ProgressBridge. The Python progress callback is called with 0 before the
// engine starts, then with the engine's reports below 1 at most every 100 ms, and with 1 once the
// result is in place; always on the calling thread with the GIL held. During the reports below 1
// the image is locked. On the main thread the bridge also runs Python's signal handlers at those
// reports (with or without a callback), so that Ctrl-C raises KeyboardInterrupt there. An
// exception from the callback or a signal handler sets the cancellation flag and is kept; the
// engine stops at its next check and throws ProcessCancelled, leaving the image as it was, and the
// kept exception is raised to the caller in its place. The report of 1 comes after the process has
// completed: an exception raised there reaches the caller, but the image holds the result.
//
// Documents. A starbench.Document (PyDocument, document.cpp) owns an engine Document. The engine
// allows one thread at a time per document, so every operation holds the document's lock
// (DocumentLock), which works as an image's lock: it is waited for with the GIL released, and a
// thread that asks for it again (a progress callback that uses the document it reports on) gets a
// RuntimeError. Processes, rendering, undo, redo and changes that touch samples run with the GIL
// released and are registered as engine calls; arguments, images given included, are converted
// and copied before the lock is taken, so no image lock is taken while a document lock is held
// (except by a progress callback, as for images).
//
// Nothing that the document hands out refers into it. The engine never changes an image once a
// document holds it; it replaces it and shares the old one (std::shared_ptr<const Image>) with its
// history, its render cache and anyone else. So:
// - Layer, Selection, HistoryStep and Target are copies of the engine's values (snapshots): they
//   keep the values they had when they were taken, whatever the document does afterwards, and
//   stay valid after it is deleted. A Layer copies the shared pointers of its pixels and mask; an
//   adjustment layer's process is one of the process list, which lives as long as the program.
// - Layer pixels and masks, the selection's samples and the composite of render() are numpy
//   arrays over the engine's buffers without a copy, marked read-only; their base is a capsule
//   that holds a std::shared_ptr<const Image>, so the buffer lives as long as an array refers to
//   it. numpy cannot make them writable again, since the capsule exposes no buffer.
// - Layers are named by their identifiers. A function given an identifier (or a Layer, which
//   stands for its identifier) looks the layer up when it runs; an identifier never names another
//   layer, so one held across changes, undo and redo either finds its layer or raises
//   DocumentError.
// Images given to a document (Document(image), add_pixel_layer, set_layer_mask, set_selection)
// are copied, so later changes to the Image or array do not reach the document.
//
// GPU devices. A starbench.GpuDevice (PyGpuDevice) holds a std::shared_ptr<GpuDevice>. A process
// that runs on it copies that pointer for its duration, so the device stays open until the
// process has finished, even if the Python object is closed or deleted meanwhile in another
// thread. close() drops the object's own pointer; the Vulkan objects are destroyed when the last
// pointer goes, in whichever thread that is. The engine serialises the use of one device by
// several threads. Validation messages are collected by a handler that holds its own pointer to
// the collection, so the messages reported while the device is destroyed can still be read after
// close().
//
// Interpreter shutdown. When the module is imported, shut_down is registered with atexit. Python
// runs atexit handlers after it has waited for its non-daemon threads, but daemon threads may still
// be in the engine; and once Python has finished, the process exits and destroys the static
// objects of the engine and its libraries (glslang, the Vulkan driver, the validation layer) under
// any thread that still uses them. So shut_down refuses new engine calls (they raise
// RuntimeError), cancels the running ones and waits, with the GIL released, until they have
// returned; loading and saving cannot be cancelled, and the wait includes them. Then it closes
// every GPU device that is still open, so that Vulkan is torn down while the process is fully
// intact, rather than during the garbage collection at the end of the interpreter, or never.

#include "binding.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/image_io.h>
#include <starbench/memory_allocator.h>
#include <starbench/process.h>
#include <starbench/version.h>

#include <pybind11/pybind11.h>

#include <exception>
#include <string>

namespace starbench::python {

namespace {

// The exception types, created when the module is initialised. Each keeps the reference it was
// created with for the rest of the process (the module holds another), so it outlives every call
// of the translator.
PyObject* parameter_error_type = nullptr;
PyObject* process_error_type = nullptr;
PyObject* image_io_error_type = nullptr;
PyObject* gpu_error_type = nullptr;
PyObject* document_error_type = nullptr;

PyObject* new_exception_type(py::module_& m, const char* name, PyObject* base, const char* doc) {
    const std::string qualified_name = std::string("starbench.") + name;
    PyObject* type = PyErr_NewExceptionWithDoc(qualified_name.c_str(), doc, base, nullptr);
    if (type == nullptr) {
        throw py::error_already_set();
    }
    m.add_object(name, py::handle(type));
    return type;
}

/// A message of the engine as a Python string. Messages are UTF-8; bytes that are not (such as a
/// file name in another encoding) are shown as escapes rather than making the error fail.
py::object message_text(const char* message) {
    const std::string text(message);
    PyObject* result =
        PyUnicode_DecodeUTF8(text.data(), static_cast<Py_ssize_t>(text.size()), "backslashreplace");
    if (result == nullptr) {
        throw py::error_already_set();
    }
    return py::reinterpret_steal<py::object>(result);
}

void set_error(PyObject* type, const char* message) {
    PyErr_SetObject(type, message_text(message).ptr());
}

void set_parameter_error(const ParameterError& error) {
    const py::object instance =
        py::reinterpret_borrow<py::object>(parameter_error_type)(message_text(error.what()));
    instance.attr("parameter") = error.parameter().empty()
                                     ? py::object(py::none())
                                     : message_text(error.parameter().c_str());
    instance.attr("problem") = message_text(error.problem().c_str());
    PyErr_SetObject(parameter_error_type, instance.ptr());
}

void translate_exception(std::exception_ptr exception) {
    try {
        if (exception) {
            std::rethrow_exception(exception);
        }
    } catch (const ParameterError& error) {
        set_parameter_error(error);
    } catch (const ProcessError& error) {
        // Includes ProcessCancelled, which reaches Python only when the interpreter's shutdown
        // cancelled the call: a cancellation from Python raises the callback's exception instead.
        set_error(process_error_type, error.what());
    } catch (const ImageIoError& error) {
        set_error(image_io_error_type, error.what());
    } catch (const GpuError& error) {
        set_error(gpu_error_type, error.what());
    } catch (const DocumentError& error) {
        set_error(document_error_type, error.what());
    }
}

} // namespace

void register_errors(py::module_& m) {
    parameter_error_type = new_exception_type(
        m, "ParameterError", PyExc_ValueError,
        "A parameter value or a combination of values is not allowed, or a process has no such "
        "parameter.\n\n"
        "Values of the wrong type and values outside the declared range are rejected, never "
        "converted or clamped. Attributes: parameter, the identifier of the parameter concerned "
        "(None when the problem involves several parameters), and problem, the message without "
        "the identifier.");
    process_error_type =
        new_exception_type(m, "ProcessError", PyExc_RuntimeError,
                           "A process failed; the message says what went wrong. The image is "
                           "left exactly as it was.");
    image_io_error_type = new_exception_type(
        m, "ImageIoError", PyExc_OSError,
        "An image file could not be read or written; the message names the file and the "
        "problem. A failed save leaves an existing file untouched.");
    gpu_error_type = new_exception_type(
        m, "GpuError", PyExc_RuntimeError,
        "A GPU device could not do what was asked; the message names the device and the "
        "problem. A process that fails on a device leaves the image as it was and is not run on "
        "the CPU instead: that is the caller's decision.");
    document_error_type = new_exception_type(
        m, "DocumentError", PyExc_RuntimeError,
        "A document refused an operation, such as a layer of the wrong size, an unknown layer, "
        "removing the last pixel layer or an undo with nothing to undo; the message says what is "
        "wrong. The document is left exactly as it was.");
    py::register_exception_translator(&translate_exception);
}

} // namespace starbench::python

PYBIND11_MODULE(_engine, m) {
    namespace python = starbench::python;
    m.doc() = "The compiled part of the package starbench: the engine and its bindings. Use the "
              "package starbench rather than this module.";
    // Freed working memory goes back to the system rather than staying with the arenas of the
    // engine's worker threads over a long script (docs/developer/compute-layer.md).
    starbench::configure_memory_allocator();
    python::register_errors(m);
    // Classes and functions take the module's name as theirs, and the signatures in docstrings
    // name the classes with it. Users find them in the package starbench, so they are created
    // under that name.
    m.attr("__name__") = "starbench";
    python::register_image(m);
    python::register_declarations(m);
    python::register_execution(m);
    python::register_gpu(m);
    python::register_external_tools(m);
    python::register_history_storage(m);
    python::register_document(m);
    python::register_frames(m);
    python::register_integration(m);
    python::register_local_normalisation(m);
    python::register_registration(m);
    python::register_star_field(m);
    python::register_illumination(m);
    python::register_line_profile(m);
    python::register_channels(m);
    python::register_mosaic(m);
    python::register_spectra(m);
    python::register_catalogue(m);
    python::register_preprocessing(m);
    m.def(
        "version", [] { return std::string(starbench::version()); },
        "The version of the engine, such as '0.1.0'.");
    m.def("_shut_down", &python::shut_down,
          "Cancels and waits for running engine calls, refuses new ones and closes the open GPU "
          "devices. Registered with atexit; not to be called otherwise.");
    m.attr("__name__") = "starbench._engine";
    pybind11::module_::import("atexit").attr("register")(m.attr("_shut_down"));
}
