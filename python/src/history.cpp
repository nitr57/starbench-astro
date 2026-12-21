// SPDX-License-Identifier: GPL-3.0-or-later

// The storage of document histories for Python: starbench.HistoryStorage, its settings, usage and
// events (starbench/history.h). A HistoryStorage is a handle; copies refer to the same storage,
// and every function of the engine's storage may be called from any thread at any time, so the
// Python object needs no lock of its own. See module.cpp ("Documents") for the rules.

#include "binding.h"

#include <starbench/history.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

std::string type_name(const py::handle& object) {
    return py::str(py::type::handle_of(object).attr("__qualname__")).cast<std::string>();
}

/// A number of bytes from Python: an int (not a bool) from 0 to the largest size_t.
std::size_t byte_count(const py::handle& value, const char* name) {
    if (PyBool_Check(value.ptr()) || PyIndex_Check(value.ptr()) == 0) {
        throw py::type_error(std::string(name) + " must be an int (a number of bytes), not " +
                             type_name(value));
    }
    const auto index = py::reinterpret_steal<py::object>(PyNumber_Index(value.ptr()));
    if (!index) {
        throw py::error_already_set();
    }
    const std::size_t number = PyLong_AsSize_t(index.ptr());
    if (number == static_cast<std::size_t>(-1) && PyErr_Occurred() != nullptr) {
        PyErr_Clear();
        throw py::value_error(std::string(name) + " must be a number of bytes from 0 to " +
                              std::to_string(std::numeric_limits<std::size_t>::max()) + ", not " +
                              py::repr(value).cast<std::string>());
    }
    return number;
}

double recompute_limit_value(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) {
        throw py::value_error("recompute_limit must be a finite number of seconds from 0 on, not " +
                              py::repr(py::float_(seconds)).cast<std::string>());
    }
    return seconds;
}

/// The directory from Python: None (no directory) or a str or os.PathLike.
std::filesystem::path directory_value(const py::handle& value) {
    if (value.is_none()) {
        return {};
    }
    return value.cast<std::filesystem::path>();
}

py::object directory_object(const std::filesystem::path& directory) {
    if (directory.empty()) {
        return py::none();
    }
    return py::cast(directory);
}

/// Changes one setting of a storage, with the GIL released (the storage takes its own lock).
template <typename Change> void change_settings(HistoryStorage& storage, const Change& change) {
    HistorySettings settings = storage.settings();
    change(settings);
    const py::gil_scoped_release release;
    storage.set_settings(std::move(settings));
}

std::string location_name(StateLocation location) {
    switch (location) {
    case StateLocation::memory:
        return "memory";
    case StateLocation::disk:
        return "disk";
    case StateLocation::recomputed:
        return "recomputed";
    case StateLocation::unavailable:
        break;
    }
    return "unavailable";
}

std::string kind_name(HistoryEvent::Kind kind) {
    switch (kind) {
    case HistoryEvent::Kind::disk_in_use:
        return "disk_in_use";
    case HistoryEvent::Kind::disk_unusable:
        return "disk_unusable";
    case HistoryEvent::Kind::disk_problem:
        break;
    }
    return "disk_problem";
}

} // namespace

void register_history_storage(py::module_& m) {
    py::class_<StateInfo>(m, "StateInfo",
                          "Where a state of a document's history is kept, and what restoring it "
                          "costs (Document.state_info). A snapshot: it does not change later.")
        .def_property_readonly(
            "location", [](const StateInfo& info) { return location_name(info.location); },
            "'memory' (restoring is immediate), 'disk' (restoring reads files), 'recomputed' "
            "(restoring runs recorded steps again) or 'unavailable' (undo and redo cannot reach "
            "the state).")
        .def_readonly("recompute_seconds", &StateInfo::recompute_seconds,
                      "For a recomputed state, the run time in seconds that the steps to run "
                      "again took when they were recorded; 0 otherwise.")
        .def_readonly("disk_bytes", &StateInfo::disk_bytes,
                      "Bytes to read from disk; 0 for a state in memory.")
        .def("__repr__", [](const StateInfo& info) {
            return "<starbench.StateInfo " + location_name(info.location) + ", recompute_seconds=" +
                   py::repr(py::float_(info.recompute_seconds)).cast<std::string>() +
                   ", disk_bytes=" + std::to_string(info.disk_bytes) + ">";
        });

    py::class_<HistoryUsage>(m, "HistoryUsage",
                             "What a HistoryStorage holds (HistoryStorage.usage). A snapshot.")
        .def_readonly("memory", &HistoryUsage::memory,
                      "Bytes of images in memory that only histories hold: the figure that the "
                      "memory budget limits.")
        .def_readonly("disk", &HistoryUsage::disk, "Bytes of the files on disk.")
        .def_readonly("disk_usable", &HistoryUsage::disk_usable,
                      "Whether images are written to disk: a directory is set and it could be "
                      "used so far.")
        .def_property_readonly(
            "process_directory",
            [](const HistoryUsage& usage) { return directory_object(usage.process_directory); },
            "The directory of this process inside the history directory, as a pathlib.Path, "
            "once it was created; None before.")
        .def("__repr__", [](const HistoryUsage& usage) {
            return "<starbench.HistoryUsage memory=" + std::to_string(usage.memory) +
                   " disk=" + std::to_string(usage.disk) +
                   (usage.disk_usable ? " disk_usable=True>" : " disk_usable=False>");
        });

    py::class_<HistoryEvent>(m, "HistoryEvent",
                             "Something about a HistoryStorage that the user should know, said "
                             "once (HistoryStorage.take_events).")
        .def_property_readonly(
            "kind", [](const HistoryEvent& event) { return kind_name(event.kind); },
            "'disk_in_use' (the storage created its directory and writes images there from now "
            "on), 'disk_unusable' (the directory cannot be used; the storage works as without "
            "one until its settings are set again) or 'disk_problem' (the storage goes on using "
            "the directory, but an image found no room there or a file could not be deleted).")
        .def_readonly("message", &HistoryEvent::message,
                      "For the user, in plain words, with the directory.")
        .def("__repr__", [](const HistoryEvent& event) {
            return "<starbench.HistoryEvent " + kind_name(event.kind) + ": " + event.message + ">";
        });

    py::class_<HistoryStorage>(
        m, "HistoryStorage",
        "Where the histories of documents keep the images of their older states: in memory, "
        "recomputed from the recorded steps when undo needs them, or on disk.\n\n"
        "A HistoryStorage is a handle: copies refer to the same storage, whose settings and "
        "usage all documents that use it share. Documents use HistoryStorage.shared(), the "
        "storage of the whole process, unless they are given another one when they are made. "
        "The shared storage starts with the default settings and no directory, so images that "
        "cannot be recomputed stay in memory up to the budget and are then dropped for good "
        "(undo stops there). Setting a directory lets them go to disk instead. Undo and redo "
        "restore states exactly, wherever their images were kept.\n\n"
        "HistoryStorage(memory_budget=None, directory=None, disk_budget=None, "
        "recompute_limit=None) makes a storage of its own; a setting left None takes its "
        "default. Changing a setting applies to every document that uses the storage. Moving "
        "images out of memory and writing files happens on a thread of the storage, shortly "
        "after a step; wait_until_idle() waits for it.")
        .def(py::init([](const py::object& memory_budget, const py::object& directory,
                         const py::object& disk_budget, const py::object& recompute_limit) {
                 HistorySettings settings;
                 if (!memory_budget.is_none()) {
                     settings.memory_budget = byte_count(memory_budget, "memory_budget");
                 }
                 settings.directory = directory_value(directory);
                 if (!disk_budget.is_none()) {
                     settings.disk_budget = byte_count(disk_budget, "disk_budget");
                 }
                 if (!recompute_limit.is_none()) {
                     settings.recompute_limit =
                         recompute_limit_value(recompute_limit.cast<double>());
                 }
                 const py::gil_scoped_release release;
                 return HistoryStorage(std::move(settings));
             }),
             py::kw_only(), py::arg("memory_budget") = py::none(),
             py::arg("directory") = py::none(), py::arg("disk_budget") = py::none(),
             py::arg("recompute_limit") = py::none())
        .def_static("shared", &HistoryStorage::shared,
                    "The storage that documents use unless they are given another: one for the "
                    "whole process.")
        .def_property(
            "memory_budget",
            [](const HistoryStorage& storage) { return storage.settings().memory_budget; },
            [](HistoryStorage& storage, const py::handle& value) {
                const std::size_t bytes = byte_count(value, "memory_budget");
                change_settings(storage,
                                [&](HistorySettings& settings) { settings.memory_budget = bytes; });
            },
            "Bytes of the images that only histories hold that may stay in memory; images that "
            "the current state of a document also holds are not counted. The default is a "
            "quarter of the physical memory. A smaller budget is reached in the background.")
        .def_property(
            "directory",
            [](const HistoryStorage& storage) {
                return directory_object(storage.settings().directory);
            },
            [](HistoryStorage& storage, const py::handle& value) {
                std::filesystem::path directory = directory_value(value);
                change_settings(storage, [&](HistorySettings& settings) {
                    settings.directory = std::move(directory);
                });
            },
            "The directory into which images that cannot be recomputed are written, as a "
            "pathlib.Path, or None (the default) for none. Assign a str or os.PathLike, or None. "
            "The storage writes into a directory of its own inside it, named "
            "'starbench-history-...', and deletes each file as soon as no state refers to it. "
            "Setting it again lets a storage that stopped using its directory after a failure "
            "try it again.")
        .def_property(
            "disk_budget",
            [](const HistoryStorage& storage) { return storage.settings().disk_budget; },
            [](HistoryStorage& storage, const py::handle& value) {
                const std::size_t bytes = byte_count(value, "disk_budget");
                change_settings(storage,
                                [&](HistorySettings& settings) { settings.disk_budget = bytes; });
            },
            "Bytes that the files may take in the directory; the default is 16 GiB. The files "
            "never leave less than 1 GiB free on the disk.")
        .def_property(
            "recompute_limit",
            [](const HistoryStorage& storage) { return storage.settings().recompute_limit; },
            [](HistoryStorage& storage, double seconds) {
                const double limit = recompute_limit_value(seconds);
                change_settings(
                    storage, [&](HistorySettings& settings) { settings.recompute_limit = limit; });
            },
            "The longest recomputation of a dropped image, in seconds of the run time its steps "
            "took when they were recorded; images that would take longer go to disk instead. "
            "The default is 0.5.")
        .def_property_readonly(
            "usage", &HistoryStorage::usage,
            "What the storage holds now, as a HistoryUsage. Cheap; never touches the disk.")
        .def("take_events", &HistoryStorage::take_events,
             "The events since the last call, oldest first, as a list of HistoryEvent.")
        .def("wait_until_idle", &HistoryStorage::wait_until_idle,
             py::call_guard<py::gil_scoped_release>(),
             "Waits until the background work requested so far has been done: images moved out "
             "of memory, files written and deleted.")
        .def("__eq__",
             [](const HistoryStorage& storage, const py::handle& other) -> py::object {
                 if (!py::isinstance<HistoryStorage>(other)) {
                     return py::reinterpret_borrow<py::object>(Py_NotImplemented);
                 }
                 return py::bool_(storage == other.cast<const HistoryStorage&>());
             })
        .def("__repr__", [](const HistoryStorage& storage) {
            const HistorySettings settings = storage.settings();
            return "<starbench.HistoryStorage memory_budget=" +
                   std::to_string(settings.memory_budget) + " directory=" +
                   py::repr(directory_object(settings.directory)).cast<std::string>() +
                   " disk_budget=" + std::to_string(settings.disk_budget) + " recompute_limit=" +
                   py::repr(py::float_(settings.recompute_limit)).cast<std::string>() + ">";
        });
}

} // namespace starbench::python
