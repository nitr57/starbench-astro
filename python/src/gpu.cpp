// SPDX-License-Identifier: GPL-3.0-or-later

// GPU devices for Python: the device list, opening a device, its validation messages and closing
// it. See module.cpp ("GPU devices", "Interpreter shutdown") for the rules.

#include "binding.h"

#include <starbench/gpu.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

/// The validation messages of a device. The device's message handler holds a pointer to it, so
/// it outlives the device, whose last messages come while it is destroyed.
struct MessageCollection {
    std::mutex mutex;
    std::vector<std::string> messages;
};

/// The object behind starbench.GpuDevice. Used with the GIL held only.
class PyGpuDevice {
  public:
    PyGpuDevice(GpuDevice opened, std::shared_ptr<MessageCollection> collection);
    ~PyGpuDevice();
    PyGpuDevice(const PyGpuDevice&) = delete;
    PyGpuDevice& operator=(const PyGpuDevice&) = delete;
    PyGpuDevice(PyGpuDevice&&) = delete;
    PyGpuDevice& operator=(PyGpuDevice&&) = delete;

    /// Drops this object's pointer to the device; the device is destroyed now unless a running
    /// process still uses it. Waits for the destruction with the GIL released.
    void close();

    /// Null once closed.
    std::shared_ptr<GpuDevice> device;
    GpuDeviceInfo info;
    bool validation = false;
    std::shared_ptr<MessageCollection> messages;
};

/// The devices that are open, for the interpreter's shutdown. Guarded by the GIL.
std::vector<PyGpuDevice*>& open_devices() {
    // Never destroyed: it is used by the shutdown and by devices destroyed at the very end.
    static auto* const devices = new std::vector<PyGpuDevice*>();
    return *devices;
}

PyGpuDevice::PyGpuDevice(GpuDevice opened, std::shared_ptr<MessageCollection> collection)
    : device(std::make_shared<GpuDevice>(std::move(opened))), info(device->info()),
      validation(device->validation_enabled()), messages(std::move(collection)) {
    open_devices().push_back(this);
}

PyGpuDevice::~PyGpuDevice() { std::erase(open_devices(), this); }

void PyGpuDevice::close() {
    std::shared_ptr<GpuDevice> closing = std::move(device);
    device = nullptr;
    std::erase(open_devices(), this);
    const py::gil_scoped_release release;
    closing.reset();
}

GpuValidation validation_argument(const std::string& name) {
    if (name == "off") {
        return GpuValidation::off;
    }
    if (name == "if_available") {
        return GpuValidation::if_available;
    }
    if (name == "required") {
        return GpuValidation::required;
    }
    throw py::value_error("unknown validation '" + name +
                          "'; use 'off', 'if_available' or 'required'");
}

std::unique_ptr<PyGpuDevice> open_device(const std::optional<long long>& index,
                                         const std::string& validation) {
    GpuDeviceOptions options;
    options.validation = validation_argument(validation);
    if (index && *index < 0) {
        throw py::value_error("a GPU device index is 0 or more, not " + std::to_string(*index));
    }
    auto collection = std::make_shared<MessageCollection>();
    options.validation_message_handler = [collection](const std::string& message) {
        const std::lock_guard lock(collection->mutex);
        collection->messages.push_back(message);
    };
    const EngineCall call;
    std::optional<GpuDevice> opened;
    {
        const py::gil_scoped_release release;
        opened.emplace(index ? open_gpu_device(static_cast<std::size_t>(*index), options)
                             : open_gpu_device(options));
    }
    return std::make_unique<PyGpuDevice>(std::move(*opened), std::move(collection));
}

GpuDeviceList devices() {
    const EngineCall call;
    const py::gil_scoped_release release;
    return list_gpu_devices();
}

std::string memory_text(std::uint64_t bytes) {
    return std::to_string(bytes / (1024 * 1024)) + " MiB";
}

std::string info_repr(const GpuDeviceInfo& info) {
    return "<starbench.GpuDeviceInfo " + std::to_string(info.index) + ": " + info.name + ", " +
           std::string(gpu_device_kind_name(info.kind)) + ", " + info.driver_name + " " +
           info.driver_version + ", Vulkan " + info.api_version + ", " +
           memory_text(info.device_local_memory) + ">";
}

py::tuple device_infos(const GpuDeviceList& list) {
    py::list infos;
    for (const GpuDeviceInfo& info : list.devices) {
        infos.append(py::cast(info, py::return_value_policy::copy));
    }
    return py::tuple(infos);
}

} // namespace

std::shared_ptr<GpuDevice> device_argument(const py::handle& object) {
    if (object.is_none()) {
        return nullptr;
    }
    if (!py::isinstance<PyGpuDevice>(object)) {
        throw py::type_error("device must be None or a starbench.GpuDevice, not " +
                             py::repr(object).cast<std::string>());
    }
    const auto& device = object.cast<const PyGpuDevice&>();
    if (!device.device) {
        throw py::value_error("the GPU device " + device.info.name + " has been closed");
    }
    return device.device;
}

void close_all_gpu_devices() {
    // close() removes the device from the list.
    while (!open_devices().empty()) {
        open_devices().back()->close();
    }
}

void register_gpu(py::module_& m) {
    py::class_<GpuDeviceInfo>(m, "GpuDeviceInfo", "Description of a usable GPU device.")
        .def_readonly("index", &GpuDeviceInfo::index,
                      "Position in the device list; the number to open the device with.")
        .def_readonly("name", &GpuDeviceInfo::name, "Name of the device as the driver gives it.")
        .def_property_readonly(
            "kind",
            [](const GpuDeviceInfo& info) { return std::string(gpu_device_kind_name(info.kind)); },
            "'discrete', 'integrated', 'virtual', 'software' (a driver that computes on the "
            "processor) or 'other'.")
        .def_readonly("driver_name", &GpuDeviceInfo::driver_name)
        .def_readonly("driver_version", &GpuDeviceInfo::driver_version)
        .def_readonly("api_version", &GpuDeviceInfo::api_version,
                      "Highest Vulkan version the driver supports for the device.")
        .def_readonly("device_local_memory", &GpuDeviceInfo::device_local_memory,
                      "Bytes of memory that belong to the device itself (for a software driver: "
                      "main memory).")
        .def_readonly("max_buffer_size", &GpuDeviceInfo::max_buffer_size,
                      "Bytes of the largest buffer the device allows.")
        .def_property_readonly(
            "max_work_groups",
            [](const GpuDeviceInfo& info) {
                return py::make_tuple(info.max_work_groups[0], info.max_work_groups[1],
                                      info.max_work_groups[2]);
            },
            "Largest number of work groups per dimension in one run of a kernel.")
        .def_readonly("float64", &GpuDeviceInfo::float64,
                      "Whether kernels may compute in 64-bit floating point rounded to nearest; "
                      "processes that need it run on the processor on a device without it.")
        .def("__repr__", &info_repr);

    py::class_<GpuDeviceList>(
        m, "GpuDeviceList",
        "The result of looking for GPU devices: a sequence of GpuDeviceInfo for the usable "
        "devices, and why devices are missing or unusable.")
        .def_property_readonly("devices", &device_infos,
                               "The usable devices as a tuple of GpuDeviceInfo, in the order of "
                               "the driver.")
        .def_property_readonly(
            "unusable",
            [](const GpuDeviceList& list) {
                py::list items;
                for (const std::string& item : list.unusable) {
                    items.append(item);
                }
                return py::tuple(items);
            },
            "Devices that exist but do not meet the requirements, each as '<name>: <reason>'.")
        .def_readonly("problem", &GpuDeviceList::problem,
                      "Why there is no usable device, as a sentence; '' if there is one.")
        .def_readonly("automatic_choice", &GpuDeviceList::automatic_choice,
                      "Index of the device open_gpu_device() opens without an index: the first "
                      "discrete device, else the first integrated, virtual, software and other "
                      "device; None if there is none.")
        .def("__len__", [](const GpuDeviceList& list) { return list.devices.size(); })
        .def("__getitem__",
             [](const GpuDeviceList& list, long long index) {
                 const auto size = static_cast<long long>(list.devices.size());
                 const long long position = index < 0 ? index + size : index;
                 if (position < 0 || position >= size) {
                     throw py::index_error("GPU device index out of range");
                 }
                 return list.devices[static_cast<std::size_t>(position)];
             })
        .def("__iter__",
             [](const GpuDeviceList& list) { return device_infos(list).attr("__iter__")(); })
        .def("__repr__", [](const GpuDeviceList& list) {
            if (list.devices.empty()) {
                return "<starbench.GpuDeviceList no usable device: " + list.problem + ">";
            }
            std::string names;
            for (const GpuDeviceInfo& info : list.devices) {
                names +=
                    (names.empty() ? "" : ", ") + std::to_string(info.index) + ": " + info.name;
            }
            return "<starbench.GpuDeviceList " + names + ">";
        });

    py::class_<PyGpuDevice>(
        m, "GpuDevice",
        "An open GPU device, for the device option of processes. Opened with "
        "starbench.open_gpu_device().\n\n"
        "A device may be used by several threads at once; the engine runs one operation on it at "
        "a time. close() releases it (a process running on it keeps it until it has finished); "
        "the device is also released when the object is deleted, and at the end of the "
        "interpreter. A GpuDevice is also a context manager that closes it.")
        .def_property_readonly(
            "info", [](const PyGpuDevice& device) { return device.info; },
            "The GpuDeviceInfo of the device.")
        .def_property_readonly(
            "index", [](const PyGpuDevice& device) { return device.info.index; },
            "The index of the device in the device list.")
        .def_property_readonly(
            "name", [](const PyGpuDevice& device) { return device.info.name; },
            "The name of the device.")
        .def_property_readonly(
            "validation_enabled", [](const PyGpuDevice& device) { return device.validation; },
            "Whether the device was opened with the Vulkan validation layer.")
        .def_property_readonly(
            "validation_messages",
            [](const PyGpuDevice& device) {
                const std::lock_guard lock(device.messages->mutex);
                return device.messages->messages;
            },
            "The warnings and errors the validation layer has reported so far, as a new list of "
            "str; also those reported while the device was closed. Empty without validation.")
        .def_property_readonly(
            "closed", [](const PyGpuDevice& device) { return !device.device; },
            "Whether close() has been called.")
        .def("close", &PyGpuDevice::close,
             "Releases the device. Processes can no longer use this object; a process running on "
             "it keeps the device until it has finished. Closing a closed device does nothing.")
        .def("__enter__", [](const py::object& self) { return self; })
        .def(
            "__exit__",
            [](PyGpuDevice& device, const py::handle& /*type*/, const py::handle& /*value*/,
               const py::handle& /*traceback*/) { device.close(); },
            py::arg("type"), py::arg("value"), py::arg("traceback"))
        .def("__repr__", [](const PyGpuDevice& device) {
            return "<starbench.GpuDevice " + std::to_string(device.info.index) + ": " +
                   device.info.name + (device.validation ? ", validation" : "") +
                   (device.device ? "" : ", closed") + ">";
        });

    m.def("gpu_devices", &devices,
          "Looks for GPU devices and returns a GpuDeviceList. Never raises because Vulkan is "
          "missing or fails: the list is then empty and its problem says why.");
    m.def("open_gpu_device", &open_device, py::arg("index") = py::none(),
          py::arg("validation") = "off",
          "Opens a GPU device: the one with the given index in gpu_devices(), or with None the "
          "automatic choice (the first discrete device, else the first integrated, virtual, "
          "software and other one). validation is 'off', 'if_available' (use the Vulkan "
          "validation layer if it is installed) or 'required' (fail without it); with validation "
          "the device collects the layer's messages in validation_messages. It is meant for "
          "tests and slows the device down considerably. Raises GpuError if there is no such "
          "device, the build has no GPU support or the device cannot be opened.");
}

} // namespace starbench::python
