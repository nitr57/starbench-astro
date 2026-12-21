// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "compute_devices.h"
#include "log.h"
#include "main_window.h"

#include <starbench/gpu.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QMenu>
#include <QSettings>
#include <QString>
#include <QThreadPool>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using starbench::GpuDeviceInfo;
using starbench::GpuDeviceKind;
using starbench::GpuDeviceList;
using starbench::app::ComputeDevices;
using starbench::app::default_device;
using starbench::app::device_from_setting;
using starbench::app::device_setting;
using starbench::app::DeviceAtStart;
using starbench::app::MainWindow;
using starbench::app::offered_device;
using starbench::app::test::TestSettings;

namespace {

/// A list of devices of the given kinds, named "device 0", "device 1" and so on.
GpuDeviceList list_of(const std::vector<GpuDeviceKind>& kinds,
                      std::optional<std::size_t> automatic) {
    GpuDeviceList list;
    for (std::size_t index = 0; index < kinds.size(); ++index) {
        GpuDeviceInfo device;
        device.index = index;
        device.name = "device " + std::to_string(index);
        device.kind = kinds[index];
        list.devices.push_back(std::move(device));
    }
    list.automatic_choice = automatic;
    return list;
}

const std::optional<std::size_t> cpu;

/// The checked entry of the Device menu.
QString checked_device(const MainWindow& window) {
    for (const QAction* action : window.device_menu()->actions()) {
        if (action->isChecked()) {
            return action->objectName();
        }
    }
    return {};
}

QString entry_of(std::optional<std::size_t> gpu_index) {
    return gpu_index ? QStringLiteral("device_gpu_%1").arg(*gpu_index)
                     : QStringLiteral("device_cpu");
}

} // namespace

TEST_CASE("devices: the default is a real GPU device, else the CPU", "[app][devices]") {
    using enum GpuDeviceKind;
    CHECK(default_device(list_of({discrete}, 0)) == std::size_t{0});
    CHECK(default_device(list_of({integrated}, 0)) == std::size_t{0});
    CHECK(default_device(list_of({integrated, discrete}, 1)) == std::size_t{1});
    // A GPU emulated on the processor, or of unknown kind, is not taken.
    CHECK(default_device(list_of({software}, 0)) == cpu);
    CHECK(default_device(list_of({virtual_gpu}, 0)) == cpu);
    CHECK(default_device(list_of({other}, 0)) == cpu);
    // No device, no automatic choice, or one that is not in the list.
    CHECK(default_device(list_of({}, std::nullopt)) == cpu);
    CHECK(default_device(list_of({discrete}, std::nullopt)) == cpu);
    CHECK(default_device(list_of({discrete}, 5)) == cpu);
}

TEST_CASE("devices: a choice is stored by name and found again", "[app][devices]") {
    using enum GpuDeviceKind;
    const GpuDeviceList list = list_of({integrated, discrete, software}, 1);
    CHECK(device_setting(list, cpu) == QStringLiteral("cpu"));
    CHECK(device_setting(list, 0) == QStringLiteral("gpu:device 0"));
    // An index that is not in the list cannot be named.
    CHECK(device_setting(list, 9) == QStringLiteral("cpu"));
    for (const std::optional<std::size_t> choice :
         {cpu, std::optional<std::size_t>(0), std::optional<std::size_t>(1)}) {
        CHECK(device_from_setting(list, device_setting(list, choice)) == choice);
    }
    // A software driver is not offered: a stored choice of it gives way to the default.
    CHECK(device_setting(list, 2) == QStringLiteral("gpu:device 2"));
    CHECK(device_from_setting(list, QStringLiteral("gpu:device 2")) == std::size_t{1});
    CHECK(device_from_setting(list_of({software}, 0), QStringLiteral("gpu:device 0")) == cpu);
    // Nothing stored, something else, or a device that is gone: the default of the machine.
    CHECK(device_from_setting(list, QString()) == std::size_t{1});
    CHECK(device_from_setting(list, QStringLiteral("automatic")) == std::size_t{1});
    CHECK(device_from_setting(list, QStringLiteral("gpu:another card")) == std::size_t{1});
    CHECK(device_from_setting(list_of({software}, 0), QStringLiteral("gpu:another card")) == cpu);
    // The order of the devices may change between runs: the name decides.
    const GpuDeviceList swapped = list_of({discrete, integrated}, 0);
    CHECK(device_from_setting(swapped, QStringLiteral("gpu:device 1")) == std::size_t{1});
}

TEST_CASE("devices: the choice of this machine goes through the settings", "[app][devices]") {
    const TestSettings settings(QStringLiteral("device_choice"));
    QSettings& store = settings.settings.store();
    ComputeDevices devices;
    const auto standard = default_device(devices.devices());
    CHECK_FALSE(devices.current().gpu_index.has_value());
    // Nothing stored: the default of the machine.
    devices.choose_stored(store);
    CHECK(devices.current().gpu_index == standard);
    CHECK(devices.preview_device() == standard);
    // The CPU, chosen and stored, comes back as the CPU.
    devices.choose(std::nullopt);
    devices.store_choice(store);
    ComputeDevices again;
    again.choose_stored(store);
    CHECK_FALSE(again.current().gpu_index.has_value());
    // Each device of the machine comes back as itself or, for equal names, as the first of them.
    // A software driver, which the menu does not offer, gives way to the default with a note.
    for (const GpuDeviceInfo& device : devices.devices().devices) {
        INFO("device " << device.name);
        devices.choose(device.index);
        devices.store_choice(store);
        ComputeDevices next;
        const QString note = next.choose_stored(store);
        if (!offered_device(device)) {
            CHECK(next.current().gpu_index == standard);
            CHECK(note.contains(QString::fromStdString(device.name)));
            CHECK(note.contains(QStringLiteral("software driver")));
            continue;
        }
        CHECK(note.isEmpty());
        REQUIRE(next.current().gpu_index.has_value());
        CHECK(next.devices().devices[*next.current().gpu_index].name == device.name);
    }
}

TEST_CASE("devices: the windows offer every device but a software driver", "[app][devices]") {
    using enum GpuDeviceKind;
    for (const GpuDeviceKind kind : {discrete, integrated, virtual_gpu, other}) {
        CHECK(offered_device(list_of({kind}, 0).devices.front()));
    }
    CHECK_FALSE(offered_device(list_of({software}, 0).devices.front()));

    // The Device menu of this machine lists exactly the offered devices; no entry names a
    // software device, which stays usable for the tests (ComputeDevices::choose).
    QThreadPool pool;
    TestSettings settings(QStringLiteral("device_offered"));
    const MainWindow window(pool, settings.settings);
    const QList<QAction*> actions = window.device_menu()->actions();
    bool offered = false;
    for (const GpuDeviceInfo& device : window.devices().devices().devices) {
        INFO("device " << device.name);
        const auto* entry = window.device_menu()->findChild<QAction*>(
            QStringLiteral("device_gpu_%1").arg(device.index));
        CHECK((entry != nullptr) == offered_device(device));
        offered = offered || offered_device(device);
        if (!offered_device(device)) {
            for (const QAction* action : actions) {
                CHECK_FALSE(action->text().contains(QString::fromStdString(device.name)));
            }
        }
    }
    // Without an offered device the menu says so, as on a machine without a GPU device.
    const auto* none = window.device_menu()->findChild<QAction*>(QStringLiteral("device_none"));
    CHECK((none != nullptr) == !offered);
}

TEST_CASE("main window: a stored software device gives way with a line in the log",
          "[app][devices][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("device_software_stored"));
    std::optional<std::size_t> software;
    {
        const MainWindow window(pool, settings.settings);
        for (const GpuDeviceInfo& device : window.devices().devices().devices) {
            if (!offered_device(device)) {
                software = device.index;
                break;
            }
        }
        if (!software) {
            SKIP("this machine has no software Vulkan driver");
        }
        settings.settings.store().setValue(
            QStringLiteral("devices/choice"),
            starbench::app::device_setting(window.devices().devices(), software));
    }
    const MainWindow window(pool, settings.settings, {}, DeviceAtStart::stored);
    CHECK(window.devices().current().gpu_index == default_device(window.devices().devices()));
    bool said = false;
    for (const auto& entry : window.log().entries()) {
        said = said || entry.text.contains(QStringLiteral("software driver"));
    }
    CHECK(said);
}

TEST_CASE("main window: starts on the CPU unless asked for the stored device",
          "[app][devices][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("device_at_start"));
    const std::optional<std::size_t> standard = [&] {
        const MainWindow window(pool, settings.settings);
        // A window made without saying so runs on the CPU, also where there is a GPU.
        CHECK_FALSE(window.devices().current().gpu_index.has_value());
        CHECK(checked_device(window) == QStringLiteral("device_cpu"));
        return default_device(window.devices().devices());
    }();
    {
        // As the program starts: on the default of the machine, with the menu and the console
        // saying so.
        const MainWindow window(pool, settings.settings, {}, DeviceAtStart::stored);
        CHECK(window.devices().current().gpu_index == standard);
        CHECK(checked_device(window) == entry_of(standard));
        REQUIRE_FALSE(window.log().entries().empty());
        const QString first = window.log().entries().front().text;
        INFO(first.toStdString());
        if (standard) {
            CHECK(first.contains(window.devices().name(*standard)));
            CHECK(first.contains(QStringLiteral("the Device menu chooses the CPU")));
        } else {
            CHECK(first.contains(QStringLiteral("run on the CPU")));
        }
        // Choosing the CPU in the menu is remembered.
        auto* entry = window.device_menu()->findChild<QAction*>(QStringLiteral("device_cpu"));
        REQUIRE(entry != nullptr);
        entry->trigger();
        CHECK_FALSE(window.devices().current().gpu_index.has_value());
    }
    {
        const MainWindow window(pool, settings.settings, {}, DeviceAtStart::stored);
        CHECK_FALSE(window.devices().current().gpu_index.has_value());
        CHECK(checked_device(window) == QStringLiteral("device_cpu"));
        // And so is a GPU device the menu offers, where there is one.
        const auto& listed = window.devices().devices().devices;
        if (!listed.empty() && offered_device(listed.front())) {
            auto* entry = window.device_menu()->findChild<QAction*>(QStringLiteral("device_gpu_0"));
            REQUIRE(entry != nullptr);
            entry->trigger();
            CHECK(window.devices().current().gpu_index == std::size_t{0});
            const MainWindow next(pool, settings.settings, {}, DeviceAtStart::stored);
            REQUIRE(next.devices().current().gpu_index.has_value());
            CHECK(next.devices().name(*next.devices().current().gpu_index) ==
                  window.devices().name(0));
            CHECK(checked_device(next).startsWith(QStringLiteral("device_gpu_")));
        }
    }
}
