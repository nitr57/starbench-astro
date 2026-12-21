// SPDX-License-Identifier: GPL-3.0-or-later

#include "compute_devices.h"

#include <QCoreApplication>
#include <QSettings>

#include <algorithm>
#include <string>
#include <utility>

namespace starbench::app {

namespace {

const QString choice_key = QStringLiteral("devices/choice");
const QString cpu_setting = QStringLiteral("cpu");
const QString gpu_prefix = QStringLiteral("gpu:");

} // namespace

std::optional<std::size_t> default_device(const GpuDeviceList& list) {
    const auto automatic = list.automatic_choice;
    if (!automatic || *automatic >= list.devices.size()) {
        return std::nullopt;
    }
    const GpuDeviceKind kind = list.devices[*automatic].kind;
    if (kind == GpuDeviceKind::discrete || kind == GpuDeviceKind::integrated) {
        return automatic;
    }
    return std::nullopt;
}

bool offered_device(const GpuDeviceInfo& device) { return device.kind != GpuDeviceKind::software; }

QString device_setting(const GpuDeviceList& list, std::optional<std::size_t> gpu_index) {
    if (!gpu_index || *gpu_index >= list.devices.size()) {
        return cpu_setting;
    }
    return gpu_prefix + QString::fromStdString(list.devices[*gpu_index].name);
}

std::optional<std::size_t> device_from_setting(const GpuDeviceList& list, const QString& stored) {
    if (stored == cpu_setting) {
        return std::nullopt;
    }
    if (stored.startsWith(gpu_prefix)) {
        const std::string name = stored.mid(gpu_prefix.size()).toStdString();
        for (const GpuDeviceInfo& device : list.devices) {
            if (device.name == name) {
                return offered_device(device) ? std::optional(device.index) : default_device(list);
            }
        }
    }
    return default_device(list);
}

std::shared_ptr<GpuDevice> GpuDevicePool::device(std::size_t index) {
    const std::lock_guard lock(mutex_);
    auto found = devices_.find(index);
    if (found == devices_.end()) {
        found =
            devices_.emplace(index, std::make_shared<GpuDevice>(open_gpu_device(index, options_)))
                .first;
    }
    return found->second;
}

ComputeDevices::ComputeDevices(GpuDeviceOptions options, QObject* parent)
    : QObject(parent), list_(list_gpu_devices()),
      pool_(std::make_shared<GpuDevicePool>(std::move(options))) {
    // A software driver computes on the processor and would only add copies; a virtual GPU may
    // be one as well.
    preview_device_ = default_device(list_);
}

ComputeChoice ComputeDevices::cpu() {
    return ComputeChoice{std::nullopt,
                         QCoreApplication::translate("starbench::app::Devices", "CPU")};
}

QString ComputeDevices::name(std::size_t gpu_index) const {
    if (gpu_index < list_.devices.size()) {
        return QString::fromStdString(list_.devices[gpu_index].name);
    }
    return QCoreApplication::translate("starbench::app::Devices", "GPU device %1").arg(gpu_index);
}

ComputeChoice ComputeDevices::current() const {
    if (!chosen_) {
        return cpu();
    }
    return ComputeChoice{chosen_, name(*chosen_), GpuAccuracy::fast};
}

GpuAccuracy step_accuracy(const Process& process, const ComputeChoice& choice) {
    const std::optional<FastGpuImplementation>& fast = process.declaration().fast_gpu;
    return choice.gpu_index && choice.accuracy == GpuAccuracy::fast && fast && fast->may_be_kept
               ? GpuAccuracy::fast
               : GpuAccuracy::reference;
}

PreviewChoice ComputeDevices::preview(const Process& process) const {
    PreviewChoice choice = current();
    const std::optional<FastGpuImplementation>& fast = process.declaration().fast_gpu;
    if (!fast) {
        return choice;
    }
    if (chosen_) {
        choice.fast_gpu_index = chosen_;
    } else if (fast->outweighs_copying && !fast->may_be_kept) {
        choice.fast_gpu_index = preview_device_;
    }
    return choice;
}

void ComputeDevices::choose(std::optional<std::size_t> gpu_index) {
    if (gpu_index == chosen_) {
        return;
    }
    chosen_ = gpu_index;
    emit choice_changed();
}

QString ComputeDevices::choose_stored(const QSettings& store) {
    const QString stored = store.value(choice_key).toString();
    choose(device_from_setting(list_, stored));
    if (!stored.startsWith(gpu_prefix)) {
        return {};
    }
    const std::string name = stored.mid(gpu_prefix.size()).toStdString();
    const auto named =
        std::find_if(list_.devices.begin(), list_.devices.end(),
                     [&](const GpuDeviceInfo& device) { return device.name == name; });
    if (named == list_.devices.end() || offered_device(*named)) {
        return {};
    }
    return QCoreApplication::translate(
               "starbench::app::Devices",
               "The device chosen last, %1, is a software driver that computes on the processor, "
               "more slowly than the CPU itself; the Device menu no longer offers it, and the "
               "program runs on %2.")
        .arg(QString::fromStdString(name), current().name);
}

void ComputeDevices::store_choice(QSettings& store) const {
    store.setValue(choice_key, device_setting(list_, chosen_));
}

} // namespace starbench::app
