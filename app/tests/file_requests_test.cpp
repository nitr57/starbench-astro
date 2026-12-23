// SPDX-License-Identifier: GPL-3.0-or-later

// The places that ask for files, a folder or a program (file_dialogs.h): what each asks (mode,
// title, kinds, where it starts), what it does with an answer and that a cancel leaves it as it
// was. The test answers in place of the File Browser (FileRequests). Open, Save As, Integration's
// frames and Calibration's masters are in file_choosing_test.cpp, the CSV files of Statistics and
// Star Measurement in their own tests, the process icons in process_icon_workspace_test.cpp.

#include "app_test_support.h"
#include "calibration_window.h"
#include "catalogue_settings_panel.h"
#include "channel_dialog.h"
#include "colour_calibration_panel.h"
#include "compute_devices.h"
#include "cosmetic_correction_window.h"
#include "debayer_window.h"
#include "drizzle_window.h"
#include "dual_band_panel.h"
#include "external_tools_panel.h"
#include "file_dialogs.h"
#include "file_io.h"
#include "integration_window.h"
#include "local_normalisation_window.h"
#include "log.h"
#include "main_window.h"
#include "master_dialog.h"
#include "parameter_form.h"
#include "pipeline_window.h"
#include "preprocessing_test_frames.h"
#include "process_window.h"
#include "program_log_window.h"
#include "settings_dialog.h"
#include "star_alignment_window.h"
#include "steady_text.h"
#include "test_support.h"

#include <starbench/external_tools.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QThreadPool>

#include <filesystem>
#include <string>

using starbench::app::Log;
using starbench::app::test::FileRequests;
using starbench::app::test::SyntheticFrame;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::app::test::write_synthetic_frame;
namespace file_dialogs = starbench::app::file_dialogs;
using file_dialogs::Mode;

namespace {

QString text_of(const std::filesystem::path& path) {
    return QDir::cleanPath(QString::fromStdString(path.string()));
}

/// Three lights and a folder "flats" with two flats.
void write_night(const std::filesystem::path& folder) {
    for (unsigned i = 0; i < 3; ++i) {
        SyntheticFrame light;
        light.filter = "Ha";
        light.seed = i + 1;
        write_synthetic_frame(folder / ("light_" + std::to_string(i + 1) + ".fits"), light);
    }
    for (unsigned i = 0; i < 2; ++i) {
        SyntheticFrame flat;
        flat.image_type = "Flat";
        flat.seed = i + 10;
        write_synthetic_frame(folder / "flats" / ("flat_" + std::to_string(i + 1) + ".fits"), flat);
    }
}

/// Clicks the button of that name in the window.
void click(const QWidget& window, const QString& name) {
    auto* button = window.findChild<QAbstractButton*>(name);
    INFO(name.toStdString());
    REQUIRE(button != nullptr);
    REQUIRE(button->isEnabled());
    button->click();
}

/// The text of the line edit of that name, with '/' as separator.
QString field_text(const QWidget& window, const QString& name) {
    const auto* field = window.findChild<QLineEdit*>(name);
    INFO(name.toStdString());
    REQUIRE(field != nullptr);
    return QDir::fromNativeSeparators(field->text().trimmed());
}

/// The last request: its mode, title and kinds, and that the window asked.
void check_last(const FileRequests& files, Mode mode, const QString& title, const QString& filter,
                const QWidget* parent) {
    REQUIRE_FALSE(files.requests.empty());
    const file_dialogs::Request& asked = files.requests.back();
    CHECK(asked.mode == mode);
    CHECK(asked.title == title);
    CHECK(asked.filter == filter);
    CHECK(asked.parent == parent);
}

} // namespace

TEST_CASE("file requests: the windows of frames ask for frames, folders and output folders",
          "[app][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_requests_frames"));
    const auto night = settings.directory / "night";
    write_night(night);
    const auto out = settings.directory / "out";
    std::filesystem::create_directories(out);
    const QString light_1 = text_of(night / "light_1.fits");
    const QString light_2 = text_of(night / "light_2.fits");
    QThreadPool pool;
    Log log;
    FileRequests files;

    // Frames, then a folder that starts where they came from, then the output folder; a cancel
    // changes nothing.
    const auto frames_folder_output =
        [&](QWidget& window, const QString& add_title, const QString& folder_button,
            const QString& output_button, const std::function<int()>& count,
            const std::function<QString()>& output) {
            files.answer = {{light_1, light_2}, {}};
            click(window, QStringLiteral("add_files"));
            check_last(files, Mode::open_files, add_title, starbench::app::image_files_filter(),
                       &window);
            REQUIRE(wait_until([&] { return count() == 2; }));
            files.answer = {{text_of(night / "flats")}, {}};
            click(window, folder_button);
            check_last(files, Mode::choose_folder, QStringLiteral("Add Folder"), {}, &window);
            CHECK(files.requests.back().start == text_of(night));
            REQUIRE(wait_until([&] { return count() == 4; }));
            files.answer = {};
            click(window, QStringLiteral("add_files"));
            CHECK(count() == 4);
            files.answer = {{text_of(out)}, {}};
            click(window, output_button);
            check_last(files, Mode::choose_folder, QStringLiteral("Output Folder"), {}, &window);
            CHECK(output() == text_of(out));
            files.answer = {};
            click(window, output_button);
            CHECK(output() == text_of(out));
        };

    SECTION("Star Alignment") {
        starbench::app::StarAlignmentWindow window(pool, log, &settings.store);
        frames_folder_output(
            window, QStringLiteral("Add Frames"), QStringLiteral("add_folder"),
            QStringLiteral("choose_folder"),
            [&] { return static_cast<int>(window.frames().size()); },
            [&] { return QDir::fromNativeSeparators(window.output_folder()); });
    }

    SECTION("Local Normalisation, with its reference") {
        starbench::app::LocalNormalisationWindow window(pool, log, &settings.store);
        frames_folder_output(
            window, QStringLiteral("Add Frames"), QStringLiteral("add_folder"),
            QStringLiteral("choose_folder"),
            [&] { return static_cast<int>(window.frames().size()); },
            [&] { return QDir::fromNativeSeparators(window.output_folder()); });
        // The reference from a file.
        starbench::ParameterSet parameters = window.form().parameters();
        parameters.set("reference", std::string("file"));
        window.form().set_parameters(parameters);
        files.answer = {{light_2}, {}};
        click(window, QStringLiteral("choose_reference"));
        check_last(files, Mode::open_file, QStringLiteral("Reference"),
                   starbench::app::image_files_filter(), &window);
        CHECK(field_text(window, QStringLiteral("reference_file")) == light_2);
        files.answer = {};
        click(window, QStringLiteral("choose_reference"));
        CHECK(files.requests.back().start == QDir::toNativeSeparators(light_2));
        CHECK(field_text(window, QStringLiteral("reference_file")) == light_2);
    }

    SECTION("Debayer, as every window of frame batches") {
        starbench::app::DebayerWindow window(pool, log, &settings.store);
        frames_folder_output(
            window, QStringLiteral("Add Frames"), QStringLiteral("add_folder"),
            QStringLiteral("choose_output_folder"),
            [&] { return static_cast<int>(window.frames().size()); },
            [&] { return QDir::fromNativeSeparators(window.output_folder()); });
    }

    SECTION("Cosmetic Correction's list of defects, an image or a text") {
        starbench::app::CosmeticCorrectionWindow window(pool, log, &settings.store);
        const auto list = settings.directory / "defects.txt";
        starbench::test::write_file(list, "column 4 0 5\n");
        files.answer = {{text_of(list)}, {}};
        click(window, QStringLiteral("defect_list_choose"));
        REQUIRE_FALSE(files.requests.empty());
        CHECK(files.requests.back().mode == Mode::open_file);
        CHECK(files.requests.back().filter == starbench::app::image_and_text_files_filter());
        CHECK(QDir::fromNativeSeparators(window.field(QStringLiteral("defect_list"))) ==
              text_of(list));
        files.answer = {};
        click(window, QStringLiteral("defect_list_choose"));
        CHECK(QDir::fromNativeSeparators(window.field(QStringLiteral("defect_list"))) ==
              text_of(list));
    }

    SECTION("Calibration's lights and output folder") {
        starbench::app::CalibrationWindow window(pool, log, &settings.store);
        frames_folder_output(
            window, QStringLiteral("Add Lights"), QStringLiteral("add_folder"),
            QStringLiteral("choose_folder"),
            [&] { return static_cast<int>(window.lights().size()); },
            [&] { return QDir::fromNativeSeparators(window.output_folder()); });
    }

    SECTION("Preprocessing's frames of a kind and output folder") {
        starbench::app::PipelineWindow window(pool, log, &settings.store);
        files.answer = {{light_1, light_2}, {}};
        click(window, QStringLiteral("add_files"));
        check_last(files, Mode::open_files, QStringLiteral("Add Frames"),
                   starbench::app::image_files_filter(), &window);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.arrangement().frames.size() == 2);
        files.answer = {};
        click(window, QStringLiteral("add_folder"));
        CHECK(files.requests.back().title == QStringLiteral("Add Folder"));
        CHECK(files.requests.back().start == text_of(night));
        CHECK(window.arrangement().frames.size() == 2);
        files.answer = {{text_of(out)}, {}};
        click(window, QStringLiteral("choose_folder"));
        check_last(files, Mode::choose_folder, QStringLiteral("Output Folder"), {}, &window);
        CHECK(QDir::fromNativeSeparators(window.output_folder()) == text_of(out));
    }

    SECTION("Integration's folder of local normalisation data") {
        starbench::app::IntegrationWindow window(pool, log, &settings.store);
        starbench::ParameterSet parameters = window.form().parameters();
        parameters.set("local_normalisation", std::string("folder"));
        window.form().set_parameters(parameters);
        files.answer = {{text_of(out)}, {}};
        click(window, QStringLiteral("choose_local_normalisation_folder"));
        check_last(files, Mode::choose_folder, QStringLiteral("Local Normalisation Data"), {},
                   &window);
        CHECK(field_text(window, QStringLiteral("local_normalisation_folder")) == text_of(out));
        files.answer = {};
        click(window, QStringLiteral("choose_local_normalisation_folder"));
        CHECK(files.requests.back().start == text_of(out));
        CHECK(field_text(window, QStringLiteral("local_normalisation_folder")) == text_of(out));
    }

    SECTION("the master dialog: frames, a folder, and the master to save") {
        starbench::app::MakeMasterDialog dialog(starbench::app::calibration::Master::flat, pool,
                                                log, {}, text_of(out));
        files.answer = {{light_1}, {}};
        click(dialog, QStringLiteral("add_files"));
        check_last(files, Mode::open_files, QStringLiteral("Add Frames"),
                   starbench::app::image_files_filter(), &dialog);
        REQUIRE(wait_until([&] { return !dialog.reading(); }));
        CHECK(dialog.frames().size() == 1);
        files.answer = {{text_of(night / "flats")}, {}};
        click(dialog, QStringLiteral("add_folder"));
        check_last(files, Mode::choose_folder, QStringLiteral("Add Folder"), {}, &dialog);
        REQUIRE(wait_until([&] { return !dialog.reading(); }));
        CHECK(dialog.frames().size() == 3);
        const QString proposed = dialog.output_file();
        files.answer = {{text_of(out / "flat_master")}, {}};
        click(dialog, QStringLiteral("choose_output"));
        check_last(files, Mode::save_file, QStringLiteral("Master File"),
                   QStringLiteral("FITS (*.fits *.fit *.fts);;XISF (*.xisf)"), &dialog);
        CHECK(files.requests.back().start == proposed);
        // Make asks whether to replace a file that exists, as it starts; the file dialogue does
        // not.
        CHECK_FALSE(files.requests.back().confirm_replace);
        // A name without an extension is a FITS file.
        CHECK(dialog.output_file() == text_of(out / "flat_master.fits"));
        files.answer = {};
        click(dialog, QStringLiteral("choose_output"));
        CHECK(dialog.output_file() == text_of(out / "flat_master.fits"));
    }
}

TEST_CASE("file requests: arrangements, records, the log, curves and images to combine",
          "[app][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_requests_other_files"));
    const auto night = settings.directory / "night";
    write_night(night);
    const auto out = settings.directory / "out";
    std::filesystem::create_directories(out);
    QThreadPool pool;
    Log log;
    FileRequests files;

    SECTION("Preprocessing saves and loads its arrangement") {
        starbench::app::PipelineWindow window(pool, log, &settings.store);
        window.add_files({text_of(night / "light_1.fits")});
        REQUIRE(wait_until([&] { return !window.reading(); }));
        window.set_output_folder(text_of(out));
        files.answer = {{text_of(settings.directory / "plan")}, {}};
        click(window, QStringLiteral("save"));
        check_last(files, Mode::save_file, QStringLiteral("Save Arrangement"),
                   QStringLiteral("Arrangements (*.json)"), &window);
        // The extension of the kind where the name had none.
        REQUIRE(QFileInfo::exists(text_of(settings.directory / "plan.json")));
        window.set_output_folder(text_of(night));
        files.answer = {{text_of(settings.directory / "plan.json")}, {}};
        {
            // The folder is not in the file, so it asks before it replaces it.
            const starbench::app::test::QuestionAnswerer answers(QStringLiteral("Discard"));
            click(window, QStringLiteral("load"));
            CHECK(answers.texts().size() == 1);
        }
        check_last(files, Mode::open_file, QStringLiteral("Load Arrangement"),
                   QStringLiteral("Arrangements (*.json);;All files (*)"), &window);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(QDir::fromNativeSeparators(window.output_folder()) == text_of(out));
        files.answer = {};
        window.set_output_folder(text_of(night));
        click(window, QStringLiteral("load"));
        CHECK(QDir::fromNativeSeparators(window.output_folder()) == text_of(night));
    }

    SECTION("Drizzle takes a record and writes over its output without asking") {
        starbench::app::DrizzleWindow window(pool, log, &settings.store);
        const auto record = settings.directory / "record.json";
        starbench::test::write_file(record, "{}");
        files.answer = {{text_of(record)}, {}};
        click(window, QStringLiteral("choose_record"));
        check_last(files, Mode::open_file, QStringLiteral("Registration Record"),
                   QStringLiteral("Registration records (*.json);;All files (*)"), &window);
        CHECK(window.record_path() == text_of(record));
        files.answer = {{text_of(out / "drizzled.xisf")}, {}};
        click(window, QStringLiteral("choose_output"));
        check_last(files, Mode::save_file, QStringLiteral("Output File"),
                   QStringLiteral("FITS (*.fits *.fit *.fts);;XISF (*.xisf)"), &window);
        CHECK_FALSE(files.requests.back().confirm_replace);
        CHECK(QDir::fromNativeSeparators(window.output_file()) == text_of(out / "drizzled.xisf"));
        files.answer = {};
        click(window, QStringLiteral("choose_output"));
        CHECK(QDir::fromNativeSeparators(window.output_file()) == text_of(out / "drizzled.xisf"));
    }

    SECTION("the program log is saved as text") {
        log.info(QStringLiteral("A line to keep."));
        starbench::app::ProgramLogWindow window(log, text_of(out));
        files.answer = {{text_of(out / "log.txt")}, {}};
        click(window, QStringLiteral("program_log_save"));
        check_last(files, Mode::save_file, QStringLiteral("Save Program Log"),
                   QStringLiteral("Text files (*.txt);;All files (*)"), &window);
        CHECK(files.requests.back().start.startsWith(
            QDir::home().filePath(QStringLiteral("starbench-log-"))));
        CHECK(QFileInfo::exists(text_of(out / "log.txt")));
    }

    SECTION("Combine Channels takes images from files") {
        starbench::app::ChannelCombineWindow window(pool, [](starbench::app::ChannelResult) {});
        auto* combo = window.findChild<QComboBox*>(QStringLiteral("lightness_image"));
        REQUIRE(combo != nullptr);
        const int file_entry = combo->findData(QStringLiteral("<file>"));
        REQUIRE(file_entry >= 0);
        files.answer = {};
        combo->setCurrentIndex(file_entry);
        check_last(files, Mode::open_files, QStringLiteral("Choose Images"),
                   starbench::app::image_files_filter(), &window);
        CHECK(combo->currentIndex() == 0);
        const QString light = QFileInfo(text_of(night / "light_1.fits")).absoluteFilePath();
        files.answer = {{light}, {}};
        combo->setCurrentIndex(combo->findData(QStringLiteral("<file>")));
        CHECK(combo->currentData().toString() == QStringLiteral("file:") + light);
        pool.waitForDone();
    }

    SECTION("the colour calibration and Dual-Band Separation import curves") {
        starbench::app::ComputeDevices devices;
        const QString curves = QStringLiteral("Curves (*.csv *.txt *.dat *.tsv);;All Files (*)");
        const auto not_a_curve = settings.directory / "not_a_curve.csv";
        starbench::test::write_file(not_a_curve, "nothing here\n");
        // The colour calibration by spectra and Dual-Band Separation.
        for (const char* identifier :
             {"spectrophotometric_colour_calibration", "dual_band_separation"}) {
            INFO(identifier);
            starbench::app::ProcessWindow window(starbench::app::test::process(identifier),
                                                 devices);
            QWidget* panel = window.colour_panel() != nullptr
                                 ? static_cast<QWidget*>(window.colour_panel())
                                 : static_cast<QWidget*>(window.dual_band_panel());
            REQUIRE(panel != nullptr);
            auto* menu = panel->findChild<QMenu*>(QStringLiteral("import_curve_menu"));
            REQUIRE(menu != nullptr);
            REQUIRE_FALSE(menu->actions().isEmpty());
            auto* note = panel->findChild<starbench::app::SteadyText*>();
            REQUIRE(note != nullptr);
            const QString before = note->text();
            files.answer = {};
            menu->actions().front()->trigger();
            check_last(files, Mode::open_file, QStringLiteral("Import Curve"), curves, panel);
            CHECK(note->text() == before);
            files.answer = {{text_of(not_a_curve)}, {}};
            menu->actions().front()->trigger();
            CHECK(note->text().contains(QStringLiteral("not imported")));
        }
    }
}

TEST_CASE("file requests: the settings ask for folders, External Tools for a program",
          "[app][file_dialogs][settings]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("file_requests_settings"));
    const auto folder = settings.directory / "kept";
    std::filesystem::create_directories(folder);
    starbench::app::MainWindow window(pool, settings.settings);
    window.show();
    QPointer<starbench::app::SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    FileRequests files;

    // The history folder.
    auto* use = dialog->findChild<QCheckBox*>(QStringLiteral("use_history_folder"));
    REQUIRE(use != nullptr);
    use->setChecked(true);
    files.answer = {{text_of(folder)}, {}};
    click(*dialog, QStringLiteral("choose_history_folder"));
    check_last(files, Mode::choose_folder, QStringLiteral("History Folder"), {}, dialog);
    CHECK(field_text(*dialog, QStringLiteral("history_folder")) == text_of(folder));

    // The folder of the local catalogue.
    auto* catalogue = dialog->findChild<starbench::app::CatalogueSettingsPanel*>();
    REQUIRE(catalogue != nullptr);
    files.answer = {{text_of(folder)}, {}};
    click(*catalogue, QStringLiteral("choose_catalogue_folder"));
    check_last(files, Mode::choose_folder, QStringLiteral("Local Catalogue"), {}, catalogue);
    CHECK(field_text(*catalogue, QStringLiteral("catalogue_local_folder")) == text_of(folder));
    files.answer = {};
    click(*catalogue, QStringLiteral("choose_catalogue_folder"));
    CHECK(field_text(*catalogue, QStringLiteral("catalogue_local_folder")) == text_of(folder));

    // A program, without kinds: the browser tells programs apart.
    auto* tools = dialog->findChild<starbench::app::ExternalToolsPanel*>();
    REQUIRE(tools != nullptr);
    const auto program = settings.directory / "graxpert";
    starbench::test::write_file(program, "#!/bin/sh\n");
    files.answer = {{text_of(program)}, {}};
    click(*tools, QStringLiteral("external_tool_choose_graxpert"));
    check_last(files, Mode::open_program, QStringLiteral("Program of GraXpert"), {}, tools);
    CHECK(field_text(*tools, QStringLiteral("external_tool_path_graxpert")) == text_of(program));
    files.answer = {};
    click(*tools, QStringLiteral("external_tool_choose_graxpert"));
    CHECK(files.requests.back().start == text_of(settings.directory));
    CHECK(field_text(*tools, QStringLiteral("external_tool_path_graxpert")) == text_of(program));
    dialog->reject();
    starbench::set_external_tool_path("graxpert", {});
}
