// SPDX-License-Identifier: GPL-3.0-or-later

// Where steps and previews run: on the CPU or on one of the GPU devices of the machine. The
// program starts on a GPU device if the machine has a real one (default_device), and remembers
// what the user chooses in the Device menu (device_setting).

#pragma once

#include <starbench/gpu.h>
#include <starbench/process.h>

#include <QObject>
#include <QString>

#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

class QSettings;

namespace starbench::app {

/// What the program runs on while the user has chosen nothing: the GPU device of the automatic
/// choice if it is a discrete or an integrated one, else the CPU (empty). A software or virtual
/// device is not taken: the CPU's own code is faster than a GPU emulated on it.
[[nodiscard]] std::optional<std::size_t> default_device(const GpuDeviceList& list);

/// Whether the windows of the program offer the device for choosing (the Device menu): every
/// device but a software driver (GpuDeviceKind::software, such as lavapipe), which computes on
/// the same processor cores as the CPU's own code, only slower. Such a device stays usable
/// through ComputeDevices::choose, for the tests, and in the command line, Python and MCP.
[[nodiscard]] bool offered_device(const GpuDeviceInfo& device);

/// The text that stores a choice in the settings: "cpu", or "gpu:" and the name of the device.
[[nodiscard]] QString device_setting(const GpuDeviceList& list,
                                     std::optional<std::size_t> gpu_index);

/// The choice a stored text stands for on this machine: the CPU for "cpu", the first device of
/// that name for "gpu:<name>", and default_device for anything else (nothing stored, a device
/// that is no longer there, or one that is not offered, offered_device).
[[nodiscard]] std::optional<std::size_t> device_from_setting(const GpuDeviceList& list,
                                                             const QString& stored);

/// Which device a main window starts with.
enum class DeviceAtStart {
    /// The CPU, whatever the machine has and the settings say.
    cpu,
    /// The stored choice of the user, or default_device if there is none.
    stored,
};

/// The GPU devices opened so far, shared by the work running on other threads. A device is
/// opened when it is first used and kept open until the pool is destroyed. Thread-safe.
class GpuDevicePool {
  public:
    explicit GpuDevicePool(GpuDeviceOptions options = {}) : options_(std::move(options)) {}

    /// The device with the given index of list_gpu_devices, opened if necessary. Throws
    /// GpuError if it cannot be opened.
    [[nodiscard]] std::shared_ptr<GpuDevice> device(std::size_t index);

  private:
    GpuDeviceOptions options_;
    std::mutex mutex_;
    std::map<std::size_t, std::shared_ptr<GpuDevice>> devices_;
};

/// Where a step runs, as chosen at the time it was started.
struct ComputeChoice {
    /// The index of the GPU device; empty for the CPU.
    std::optional<std::size_t> gpu_index;
    /// For messages: "CPU" or the name of the device.
    QString name;
    /// With GpuAccuracy::fast, a step of a process whose fast variant may be kept
    /// (FastGpuImplementation::may_be_kept) runs that variant on the device; every other step
    /// runs with the reference. current() gives fast: the windows of the program apply steps so.
    GpuAccuracy accuracy = GpuAccuracy::reference;
};

/// The accuracy with which a step of the process runs on the device of the choice
/// (ComputeChoice::accuracy).
[[nodiscard]] GpuAccuracy step_accuracy(const Process& process, const ComputeChoice& choice);

/// Where a preview runs. Made from a ComputeChoice, it computes the preview as the step.
struct PreviewChoice {
    // Implicit, so that a ComputeChoice says: compute the preview as the step.
    PreviewChoice(ComputeChoice choice, std::optional<std::size_t> fast = std::nullopt)
        : device(std::move(choice)), fast_gpu_index(fast) {}

    /// Where the step would run; the preview runs there unless the fast variant computes it.
    ComputeChoice device;
    /// The GPU device that computes the fast variant of the process (GpuAccuracy::fast) first;
    /// if that fails with a GpuError, the preview is computed as the step on device. Empty: the
    /// preview is computed as the step.
    std::optional<std::size_t> fast_gpu_index;
};

/// The device choice of the program (the Device menu). Used on the GUI thread.
class ComputeDevices : public QObject {
    Q_OBJECT

  public:
    /// Lists the GPU devices. The pool opens them, with the given options, when they are used.
    explicit ComputeDevices(GpuDeviceOptions options = {}, QObject* parent = nullptr);

    [[nodiscard]] const GpuDeviceList& devices() const noexcept { return list_; }
    [[nodiscard]] const std::shared_ptr<GpuDevicePool>& pool() const noexcept { return pool_; }

    /// The current choice; the CPU until choose or choose_stored says otherwise.
    [[nodiscard]] ComputeChoice current() const;

    /// The choice for the CPU, whatever is chosen.
    [[nodiscard]] static ComputeChoice cpu();

    /// The choice for a preview of the process: current(), with the fast variant of the process
    /// (ProcessDeclaration::fast_gpu) on the chosen GPU device, or, while the CPU is chosen, on
    /// the GPU device of the automatic choice if it is a discrete or integrated one and the
    /// variant outweighs copying the image to it (FastGpuImplementation::outweighs_copying). A
    /// variant that may be kept runs only where the step runs, so that the preview is the
    /// step's result.
    [[nodiscard]] PreviewChoice preview(const Process& process) const;

    /// The GPU device that preview uses while the CPU is chosen; empty if there is none.
    [[nodiscard]] std::optional<std::size_t> preview_device() const noexcept {
        return preview_device_;
    }

    /// For messages: the name of the GPU device with the given index.
    [[nodiscard]] QString name(std::size_t gpu_index) const;

    /// Chooses the CPU (empty) or the GPU device with the given index. An index that is not in
    /// the list is taken as it is; using it fails with a GpuError that says so.
    void choose(std::optional<std::size_t> gpu_index);

    /// Chooses what the settings store (device_from_setting): the user's last choice, or the
    /// default of this machine. Returns a sentence for the log where the stored choice names a
    /// device of this machine that is not offered (offered_device) and the default was taken
    /// instead; empty otherwise.
    QString choose_stored(const QSettings& store);
    /// Stores the current choice in the settings (device_setting).
    void store_choice(QSettings& store) const;

  signals:
    void choice_changed();

  private:
    GpuDeviceList list_;
    std::shared_ptr<GpuDevicePool> pool_;
    std::optional<std::size_t> chosen_;
    /// The device for previews while the CPU is chosen (see preview); empty if there is none.
    std::optional<std::size_t> preview_device_;
};

} // namespace starbench::app
