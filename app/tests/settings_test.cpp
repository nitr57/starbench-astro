// SPDX-License-Identifier: GPL-3.0-or-later

// The program's settings: the history choice, stored in a settings file of the test and applied
// to a history storage; the folder of this run from the command line; the settings dialog; and
// the console messages of the history storage.

#include "app_test_support.h"
#include "compute_devices.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "settings.h"
#include "settings_dialog.h"
#include "small_widgets.h"
#include "status_line.h"
#include "test_support.h"

#include <starbench/data_numbers.h>
#include <starbench/history.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>

using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::app::HistoryChoice;
using starbench::app::MainWindow;
using starbench::app::Settings;
using starbench::app::SettingsDialog;
using starbench::app::to_path;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t gib = std::size_t{1} << 30U;

/// How many log entries contain the text.
std::size_t count_in_log(const starbench::app::Log& log, const QString& text) {
    return static_cast<std::size_t>(std::count_if(
        log.entries().begin(), log.entries().end(),
        [&](const starbench::app::LogEntry& entry) { return entry.text.contains(text); }));
}

} // namespace

TEST_CASE("settings: the history choice is stored and applied to the storage", "[app][settings]") {
    const HistoryStorage storage{HistorySettings{}};
    HistoryChoice changed;
    {
        TestSettings test(QStringLiteral("history-choice"), std::nullopt, storage);
        Settings& settings = test.settings;
        const HistoryChoice defaults = settings.default_history();
        CHECK(defaults.use_folder);
        CHECK(defaults.folder == test.history_folder);
        CHECK(defaults.memory_budget == starbench::default_history_memory_budget());
        CHECK(defaults.disk_budget == starbench::default_history_disk_budget);
        // Nothing stored: the defaults apply.
        CHECK(settings.history() == defaults);
        CHECK(settings.effective_history() == defaults);
        CHECK(storage.settings().directory == to_path(test.history_folder));
        CHECK(storage.settings().memory_budget == defaults.memory_budget);
        CHECK(storage.settings().disk_budget == defaults.disk_budget);
        CHECK(storage.settings().recompute_limit == starbench::default_recompute_limit);

        changed.use_folder = false;
        changed.folder = QDir(test.history_folder).filePath(QStringLiteral("elsewhere"));
        changed.memory_budget = gib;
        changed.disk_budget = 3 * gib;
        settings.set_history(changed);
        CHECK(settings.history() == changed);
        CHECK(storage.settings().directory.empty());
        CHECK(storage.settings().memory_budget == gib);
        CHECK(storage.settings().disk_budget == 3 * gib);

        changed.use_folder = true;
        settings.set_history(changed);
        CHECK(storage.settings().directory == to_path(changed.folder));
    }
    // The choice is in the settings file.
    QSettings store(QString::fromStdString((std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) /
                                            "settings-history-choice" / "settings.ini")
                                               .string()),
                    QSettings::IniFormat);
    const Settings again(store, QStringLiteral("unused"), std::nullopt, storage);
    CHECK(again.history() == changed);

    // The folder of the user's cache location ends in "history"; it is not created here.
    CHECK(QDir::fromNativeSeparators(Settings::standard_history_folder())
              .endsWith(QStringLiteral("/history")));
}

TEST_CASE("settings: the folder of this run applies but is not stored", "[app][settings]") {
    const HistoryStorage storage{HistorySettings{}};
    {
        // --no-history-directory.
        TestSettings test(QStringLiteral("no-folder"),
                          std::optional<std::optional<QString>>(std::in_place, std::nullopt),
                          storage);
        CHECK(test.settings.history().use_folder);
        CHECK_FALSE(test.settings.effective_history().use_folder);
        CHECK(storage.settings().directory.empty());
        HistoryChoice choice = test.settings.history();
        choice.memory_budget = 2 * gib;
        test.settings.set_history(choice);
        CHECK(test.settings.history().memory_budget == 2 * gib);
        CHECK(storage.settings().memory_budget == 2 * gib);
        CHECK(storage.settings().directory.empty());
    }
    {
        // --history-directory <folder>.
        const QString run = QStringLiteral("/somewhere/else");
        TestSettings test(QStringLiteral("run-folder"),
                          std::optional<std::optional<QString>>(std::in_place, run), storage);
        CHECK(test.settings.history().folder == test.history_folder);
        CHECK(test.settings.effective_history().folder == run);
        CHECK(storage.settings().directory == to_path(QDir::cleanPath(run)));
        // The same as --no-history-directory.
        test.settings.set_folder_of_this_run(std::nullopt);
        CHECK(storage.settings().directory.empty());
        CHECK(test.settings.history().folder == test.history_folder);
    }
}

TEST_CASE("settings: the dialog shows, restores the defaults and stores the history choice",
          "[app][settings]") {
    const HistoryStorage storage{HistorySettings{}};
    TestSettings test(QStringLiteral("dialog"), std::nullopt, storage);
    SettingsDialog dialog(test.settings);
    auto* use_folder = dialog.findChild<QCheckBox*>(QStringLiteral("use_history_folder"));
    auto* folder = dialog.findChild<QLineEdit*>(QStringLiteral("history_folder"));
    auto* choose = dialog.findChild<QPushButton*>(QStringLiteral("choose_history_folder"));
    auto* memory = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("history_memory_budget"));
    auto* disk = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("history_disk_budget"));
    auto* this_run = dialog.findChild<QLabel*>(QStringLiteral("history_folder_of_this_run"));
    auto* buttons = dialog.findChild<QDialogButtonBox*>();
    REQUIRE(use_folder != nullptr);
    REQUIRE(folder != nullptr);
    REQUIRE(choose != nullptr);
    REQUIRE(memory != nullptr);
    REQUIRE(disk != nullptr);
    REQUIRE(this_run != nullptr);
    REQUIRE(buttons != nullptr);
    CHECK(this_run->isHidden());

    // The stored choice, which is the defaults here.
    CHECK(use_folder->isChecked());
    CHECK(QDir::fromNativeSeparators(folder->text()) == test.history_folder);
    // The field shows the default, a share of the memory of this computer, to a tenth of a GiB.
    const auto in_gib = [](std::size_t bytes) {
        return static_cast<double>(bytes) / static_cast<double>(gib);
    };
    CHECK(std::abs(in_gib(dialog.choice().memory_budget) -
                   in_gib(starbench::default_history_memory_budget())) < 0.051);
    CHECK(disk->value() == 16.0);

    // OK without a change changes nothing.
    buttons->button(QDialogButtonBox::Ok)->click();
    CHECK(test.settings.history() == test.settings.default_history());

    // Changes, stored with OK.
    use_folder->setChecked(false);
    CHECK_FALSE(folder->isEnabled());
    CHECK_FALSE(choose->isEnabled());
    folder->setText(QDir::toNativeSeparators(QStringLiteral("/data/history")));
    memory->setValue(1.5);
    disk->setValue(40.0);
    buttons->button(QDialogButtonBox::Ok)->click();
    HistoryChoice expected;
    expected.use_folder = false;
    expected.folder = QStringLiteral("/data/history");
    expected.memory_budget = 3 * gib / 2;
    expected.disk_budget = 40 * gib;
    CHECK(test.settings.history() == expected);
    CHECK(storage.settings().memory_budget == 3 * gib / 2);
    CHECK(storage.settings().disk_budget == 40 * gib);
    CHECK(storage.settings().directory.empty());

    // A new dialog shows what is stored; Restore Defaults shows the defaults, Cancel keeps the
    // stored choice.
    SettingsDialog second(test.settings);
    CHECK(second.choice() == expected);
    auto* second_buttons = second.findChild<QDialogButtonBox*>();
    // The button stands below all tabs and puts back a part of them: resting on it says which.
    const QString restores = second_buttons->button(QDialogButtonBox::RestoreDefaults)->toolTip();
    for (const char* part : {"history", "layer composites", "data numbers", "updates"}) {
        INFO(part);
        CHECK(restores.contains(QLatin1String(part)));
    }
    second_buttons->button(QDialogButtonBox::RestoreDefaults)->click();
    CHECK(second.findChild<QCheckBox*>(QStringLiteral("use_history_folder"))->isChecked());
    CHECK(second.choice().folder == test.history_folder);
    CHECK(second.choice().disk_budget == 16 * gib);
    second_buttons->button(QDialogButtonBox::Cancel)->click();
    CHECK(test.settings.history() == expected);

    // The folder of this run is named.
    TestSettings with_run(QStringLiteral("dialog-run"),
                          std::optional<std::optional<QString>>(std::in_place, std::nullopt),
                          storage);
    SettingsDialog third(with_run.settings);
    auto* note = third.findChild<QLabel*>(QStringLiteral("history_folder_of_this_run"));
    CHECK_FALSE(note->isHidden());
    CHECK(note->text().contains(QStringLiteral("turns the folder off")));
}

TEST_CASE("main window: Edit › Settings opens the settings dialog", "[app][settings]") {
    QThreadPool pool;
    TestSettings test(QStringLiteral("menu"));
    MainWindow window(pool, test.settings);
    window.show();
    QAction* action = window.settings_action();
    REQUIRE(action != nullptr);
    CHECK(action->text() == QStringLiteral("Se&ttings..."));
    action->trigger();
    auto* dialog = window.findChild<SettingsDialog*>();
    REQUIRE(dialog != nullptr);
    CHECK(dialog->isVisible());
    CHECK(window.open_settings() == dialog);
    dialog->reject();
    REQUIRE(wait_until([&] { return window.findChild<SettingsDialog*>() == nullptr; }));
}

TEST_CASE("main window: the console says once when the history uses its folder and when it "
          "cannot",
          "[app][settings]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_history_log");
    starbench::save_image(starbench::app::test::linear_image(64, 48, 3), directory / "one.fits");

    QThreadPool pool;
    TestSettings test(QStringLiteral("console"));
    // Room for no image in memory: the image as opened goes to the folder at once.
    HistoryChoice choice = test.settings.history();
    choice.memory_budget = 1;
    test.settings.set_history(choice);
    MainWindow window(pool, test.settings);
    window.set_confirm_discard(false);
    window.open_files({QString::fromStdString((directory / "one.fits").string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    starbench::app::ImageSession& session = window.active_image_window()->session();
    const auto& process = starbench::app::test::process("midtone_stretch");
    QObject owner;
    const auto step = [&] {
        REQUIRE(session.apply(&owner, process, process.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        test.settings.storage().wait_until_idle();
        window.log_history_events();
    };
    const QString in_use = QStringLiteral("The history writes older states");
    step();
    step();
    CHECK(count_in_log(window.log(), in_use) == 1);
    CHECK(window.log().entries().back().level == starbench::app::LogLevel::info);
    const QString folder = test.history_folder;
    CHECK(window.console().text().contains(QDir::toNativeSeparators(folder)));

    // A folder that cannot be created: said once, as a warning, when the next image as opened
    // leaves memory.
    starbench::test::write_file(directory / "file", "not a folder");
    choice.folder = QString::fromStdString((directory / "file" / "history").string());
    test.settings.set_history(choice);
    starbench::save_image(starbench::app::test::linear_image(64, 48, 1), directory / "two.fits");
    window.open_files({QString::fromStdString((directory / "two.fits").string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(&window.active_image_window()->session() != &session);
    starbench::app::ImageSession& second = window.active_image_window()->session();
    for (int i = 0; i < 2; ++i) {
        REQUIRE(second.apply(&owner, process, process.default_parameters(),
                             starbench::app::ComputeDevices::cpu()));
        REQUIRE(wait_until([&] { return !second.busy(); }));
        test.settings.storage().wait_until_idle();
        window.log_history_events();
    }
    const QString unusable = QStringLiteral("cannot be created");
    CHECK(count_in_log(window.log(), unusable) == 1);
    CHECK(count_in_log(window.log(), in_use) == 1);
    const auto warning = std::find_if(
        window.log().entries().begin(), window.log().entries().end(),
        [&](const starbench::app::LogEntry& entry) { return entry.text.contains(unusable); });
    REQUIRE(warning != window.log().entries().end());
    CHECK(warning->level == starbench::app::LogLevel::warning);
}

TEST_CASE("main window: a file in data numbers opens as 0 to 1 unless the setting keeps it",
          "[app][settings]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_data_numbers");
    starbench::Image counts = starbench::app::test::linear_image(64, 48, 3);
    for (float& sample : counts.samples()) {
        sample = sample * 65535.0F + 1.0F;
    }
    starbench::save_image(counts, directory / "counts.fits");
    const QString path = QString::fromStdString((directory / "counts.fits").string());

    QThreadPool pool;
    TestSettings test(QStringLiteral("data-numbers"));
    CHECK(test.settings.scale_data_numbers());
    MainWindow window(pool, test.settings);
    window.set_confirm_discard(false);
    window.open_files({path});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    const QString notice = QStringLiteral("counts.fits stored its samples as data numbers");
    CHECK(count_in_log(window.log(), notice) == 1);
    CHECK(window.status_line().text().contains(notice));
    const starbench::Image& scaled = *window.active_image_window()->session().image();
    CHECK_FALSE(starbench::in_data_numbers(scaled.samples()));
    CHECK(scaled.samples()[5] ==
          static_cast<float>(static_cast<double>(counts.samples()[5]) / 65535.0));

    // Kept as stored: no notice, the samples as the file has them.
    test.settings.set_scale_data_numbers(false);
    window.open_files({path});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    CHECK(count_in_log(window.log(), notice) == 1);
    const starbench::Image& stored = *window.active_image_window()->session().image();
    CHECK(std::equal(stored.samples().begin(), stored.samples().end(), counts.samples().begin(),
                     counts.samples().end()));

    // The dialog shows and stores the choice.
    QPointer<SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    // The process icons are not kept between runs unless the user asks for it.
    CHECK_FALSE(test.settings.keep_process_icons());
    auto* keep = dialog->findChild<QCheckBox*>(QStringLiteral("keep_process_icons"));
    REQUIRE(keep != nullptr);
    CHECK_FALSE(keep->isChecked());
    auto* box = dialog->findChild<QCheckBox*>(QStringLiteral("scale_data_numbers"));
    REQUIRE(box != nullptr);
    CHECK_FALSE(box->isChecked());
    box->setChecked(true);
    keep->setChecked(true);
    QSignalSpy kept(&test.settings, &Settings::keep_process_icons_changed);
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    CHECK(test.settings.scale_data_numbers());
    CHECK(test.settings.keep_process_icons());
    REQUIRE(kept.count() == 1);
    CHECK(kept.at(0).at(0).toBool());
}
