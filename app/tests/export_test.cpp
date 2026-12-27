// SPDX-License-Identifier: GPL-3.0-or-later

// File › Export (export_dialog.h): the dialog asks for what the format needs and keeps the
// choices; the export writes the composite with the window's display stretch "As shown" and
// leaves the image as it was: its file, name, unsaved changes, layers and history.

#include "app_test_support.h"
#include "colour_profile_support.h"
#include "export_dialog.h"
#include "export_reading.h"
#include "file_dialogs.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "status_line.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

using starbench::ExportFormat;
using starbench::ExportOptions;
using starbench::Image;
using starbench::app::ExportChoices;
using starbench::app::ExportDialog;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::test::FileRequests;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.generic_string());
}

std::uint16_t sixteen_bits(float value) {
    if (!(value > 0.0F)) {
        return 0;
    }
    if (value >= 1.0F) {
        return 65535;
    }
    return static_cast<std::uint16_t>(static_cast<double>(value) * 65535.0 + 0.5);
}

} // namespace

TEST_CASE("export: the dialog asks for what the format needs and keeps the choices",
          "[app][export]") {
    TestSettings settings(QStringLiteral("export-choices"));
    QSettings& store = settings.store;
    const ExportChoices first = starbench::app::remembered_export_choices(store);
    CHECK(first == ExportChoices{});
    CHECK(first.png_bits == 8);
    CHECK(first.jpeg_quality == starbench::default_jpeg_quality);
    CHECK_FALSE(first.as_shown);
    CHECK_FALSE(first.longest_side);
    CHECK(starbench::app::remembered_export_format(store) == ExportFormat::png);

    {
        ExportDialog dialog(ExportFormat::png, first, true, QSize(300, 200));
        REQUIRE(dialog.bits_box() != nullptr);
        CHECK(dialog.quality_box() == nullptr);
        CHECK(dialog.bits_box()->currentData().toInt() == 8);
        CHECK(dialog.as_shown_box()->isEnabled());
        CHECK_FALSE(dialog.as_shown_box()->isChecked());
        // Shown stretched, written without: one line says the file looks different.
        CHECK(dialog.notice_label()->text().contains(QStringLiteral("darker")));
        CHECK(dialog.longest_side_field()->text().isEmpty());
        CHECK(dialog.longest_side_field()->placeholderText().startsWith(QStringLiteral("300")));
        dialog.bits_box()->setCurrentIndex(1);
        dialog.as_shown_box()->setChecked(true);
        CHECK(dialog.notice_label()->text().isEmpty());
        dialog.longest_side_field()->setText(QStringLiteral("120"));
        starbench::app::remember_export_choices(store, dialog.choices());
    }
    {
        ExportDialog dialog(ExportFormat::jpeg, starbench::app::remembered_export_choices(store),
                            false, QSize(300, 200));
        REQUIRE(dialog.quality_box() != nullptr);
        CHECK(dialog.bits_box() == nullptr);
        CHECK(dialog.quality_box()->value() == starbench::default_jpeg_quality);
        // Shown as it is: As shown changes nothing, is disabled with the user's choice, and
        // nothing needs saying.
        CHECK_FALSE(dialog.as_shown_box()->isEnabled());
        CHECK(dialog.as_shown_box()->isChecked());
        CHECK(dialog.notice_label()->text().isEmpty());
        CHECK(dialog.longest_side_field()->text() == QStringLiteral("120"));
        dialog.quality_box()->setValue(75);
        dialog.longest_side_field()->clear();
        starbench::app::remember_export_choices(store, dialog.choices());
    }
    const ExportChoices kept = starbench::app::remembered_export_choices(store);
    CHECK(kept.png_bits == 16);
    CHECK(kept.jpeg_quality == 75);
    CHECK(kept.as_shown);
    CHECK_FALSE(kept.longest_side);

    // Values out of their range are not taken.
    store.setValue(QStringLiteral("export/png_bits"), 12);
    store.setValue(QStringLiteral("export/jpeg_quality"), 0);
    store.setValue(QStringLiteral("export/longest_side"), 70000);
    const ExportChoices odd = starbench::app::remembered_export_choices(store);
    CHECK(odd.png_bits == 8);
    CHECK(odd.jpeg_quality == starbench::default_jpeg_quality);
    CHECK_FALSE(odd.longest_side);

    // The file's extension decides the format; a name without one gets the kind's.
    using starbench::app::export_file_of;
    CHECK(export_file_of(QStringLiteral("/a/M31"), ExportFormat::jpeg).path ==
          QStringLiteral("/a/M31.jpg"));
    CHECK(export_file_of(QStringLiteral("/a/M31.JPEG"), ExportFormat::png).format ==
          ExportFormat::jpeg);
    CHECK(export_file_of(QStringLiteral("/a/M31.fits"), ExportFormat::png).path ==
          QStringLiteral("/a/M31.fits.png"));
}

TEST_CASE("export: cancelling replacement of the completed name keeps the file",
          "[app][export]") {
    const auto directory = starbench::test::fresh_directory("export_existing");
    const auto path = directory / "shared.png";
    starbench::test::write_file(path, "keep");
    starbench::save_image(starbench::app::test::linear_image(12, 8, 3), directory / "input.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("export_existing"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    window.open_files({file_name(directory / "input.fits")});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.active_image_window());
    FileRequests requests;
    requests.answer.paths = {file_name(directory / "shared")};
    requests.answer.selected_filter = starbench::app::export_filters().at(0);
    bool asked = false;
    QTimer answer;
    QObject::connect(&answer, &QTimer::timeout, &answer, [&] {
        auto* modal = QApplication::activeModalWidget();
        if (auto* box = qobject_cast<QMessageBox*>(modal)) {
            asked = box->text().contains(QStringLiteral("shared.png"));
            box->button(QMessageBox::Cancel)->click();
        } else if (auto* dialog = qobject_cast<ExportDialog*>(modal)) {
            dialog->reject();
        }
    });
    answer.start(10);
    auto* action = window.findChild<QAction*>(QStringLiteral("export_image"));
    REQUIRE(action);
    action->trigger();
    answer.stop();
    CHECK(asked);
    CHECK(starbench::test::read_file(path) == "keep");
}

TEST_CASE("export: File › Export writes the composite as shown and leaves the image as it was",
          "[app][export]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_export");
    const Image image = starbench::app::test::linear_image(90, 60, 3);
    starbench::save_image(image, directory / "input.fits");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("export"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    window.open_files({file_name(directory / "input.fits")});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    ImageWindow* image_window = window.active_image_window();
    REQUIRE(image_window != nullptr);
    ImageSession& session = image_window->session();

    // A second layer, so that the file holds the composite, and an unsaved change.
    QObject owner;
    const starbench::Process& midtone = starbench::app::test::process("midtone_stretch");
    starbench::ParameterSet parameters = midtone.default_parameters();
    parameters.set("midtone", 0.3);
    REQUIRE(session.add_adjustment_layer(&owner, midtone, parameters));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(starbench::app::saving_flattens(session.document()));
    REQUIRE(session.modified());
    const std::size_t history = session.document().history().size();
    const std::size_t position = session.document().history_position();
    const QString file = session.file_path();
    image_window->view().set_display_stretch(true);
    const std::vector<starbench::DisplayTransfer> transfers =
        image_window->view().document_display_stretch().transfers;
    REQUIRE_FALSE(transfers.empty());
    // The transfers the window draws the image with.
    CHECK(transfers == image_window->view().shown_display_stretch().transfers);

    // The file asked for without an extension: the kind chosen adds it. The dialog: 16 bits,
    // As shown, 45 pixels on the longer side.
    FileRequests requests;
    requests.answer.paths = {file_name(directory / "shared")};
    requests.answer.selected_filter = starbench::app::export_filters().at(0);
    bool answered = false;
    QString notice;
    QTimer answerer;
    answerer.setInterval(10);
    QObject::connect(&answerer, &QTimer::timeout, &answerer, [&] {
        auto* dialog = qobject_cast<ExportDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr || answered) {
            return;
        }
        answered = true;
        notice = dialog->notice_label()->text();
        dialog->bits_box()->setCurrentIndex(1);
        dialog->as_shown_box()->setChecked(true);
        dialog->longest_side_field()->setText(QStringLiteral("45"));
        dialog->export_button()->click();
    });
    answerer.start();
    auto* action = window.findChild<QAction*>(QStringLiteral("export_image"));
    REQUIRE(action != nullptr);
    REQUIRE(action->isEnabled());
    action->trigger();
    answerer.stop();
    REQUIRE(answered);
    CHECK_FALSE(notice.isEmpty());
    REQUIRE(wait_until([&] { return !session.busy(); }));

    REQUIRE(requests.requests.size() == 1);
    const starbench::app::file_dialogs::Request& request = requests.requests.front();
    CHECK(request.mode == starbench::app::file_dialogs::Mode::save_file);
    CHECK(request.title == QStringLiteral("Export Image"));
    CHECK(request.filter == QStringLiteral("PNG (*.png);;JPEG (*.jpg *.jpeg)"));
    CHECK(request.start == file_name(directory / "input.png"));

    // The composite with the window's display stretch, resampled, in 16 bits.
    const std::filesystem::path path = directory / "shared.png";
    REQUIRE(std::filesystem::exists(path));
    ExportOptions options;
    options.png_bits = 16;
    options.longest_side = 45;
    options.transfers = transfers;
    starbench::Document composed = session.document();
    const Image expected = starbench::export_pixels(composed.flattened_image(), options);
    const starbench::test::PngFile written = starbench::test::read_png(path);
    CHECK(written.width == 45);
    CHECK(written.height == 30);
    CHECK(written.bits == 16);
    REQUIRE(written.samples.size() == 45 * 30 * 3);
    // The render device may flatten on a GPU: within two steps of 16 bits.
    int largest = 0;
    for (std::size_t i = 0; i < 45 * 30; ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            largest = std::max(largest, std::abs(static_cast<int>(written.samples[i * 3 + c]) -
                                                 sixteen_bits(expected.plane(c)[i])));
        }
    }
    CHECK(largest <= 2);

    // The image is as it was.
    CHECK(session.modified());
    CHECK(session.file_path() == file);
    CHECK(session.name() == QStringLiteral("input"));
    CHECK(session.document().history().size() == history);
    CHECK(session.document().history_position() == position);
    CHECK(session.document().layer_count() == 2);
    const auto& entries = window.log().entries();
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.text.startsWith(QStringLiteral("Exported ")) &&
               entry.text.contains(QStringLiteral("composite"));
    }));

    // The choices, the format and the folder are kept for the next export, which proposes the
    // folder exported to.
    const ExportChoices kept = starbench::app::remembered_export_choices(settings.store);
    CHECK(kept.png_bits == 16);
    CHECK(kept.as_shown);
    CHECK(kept.longest_side == std::optional<std::size_t>(45));
    CHECK(starbench::app::remembered_export_format(settings.store) == ExportFormat::png);
    requests.answer = {};
    action->trigger();
    REQUIRE(requests.requests.size() == 2);
    CHECK(requests.requests.back().start == file_name(directory / "input.png"));
    CHECK(requests.requests.back().selected_filter == starbench::app::export_filters().at(0));
}

TEST_CASE("export: a colour profile other than sRGB gives a warning, sRGB none",
          "[app][export][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_export_profile");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("export-profile"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    // Exports an image with the profile and returns the message in the status line; the warnings
    // of the console about it are counted.
    std::ptrdiff_t warnings = 0;
    const auto exported = [&](const std::vector<std::byte>& profile, const char* name) {
        Image image = starbench::app::test::linear_image(30, 20, 3);
        image.metadata().icc_profile = profile;
        starbench::save_image(image, directory / (std::string(name) + ".xisf"));
        window.open_files({file_name(directory / (std::string(name) + ".xisf"))});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageSession& session = window.active_image_window()->session();
        const auto path = directory / (std::string(name) + ".png");
        window.export_active_image(file_name(path), ExportFormat::png, ExportChoices{});
        REQUIRE(wait_until([&] { return !session.busy(); }));
        CHECK(std::filesystem::exists(path));
        CHECK(session.document().metadata().icc_profile == profile);
        const auto& entries = window.log().entries();
        warnings = std::count_if(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.level == starbench::app::LogLevel::warning &&
                   entry.text.contains(QStringLiteral("The exported file says sRGB"));
        });
        return window.status_line().currentMessage();
    };
    using namespace starbench::test;
    CHECK_FALSE(exported({}, "none").contains(QStringLiteral("sRGB")));
    CHECK_FALSE(
        exported(profile_bytes(matrix_profile("Any", srgb_colorants, srgb_formula_curve())), "srgb")
            .contains(QStringLiteral("sRGB")));
    CHECK(warnings == 0);
    const QString convertible = exported(profile_bytes(display_p3()), "p3");
    CHECK(convertible.startsWith(QStringLiteral("Exported ")));
    CHECK(convertible.contains(QStringLiteral("“Display P3”")));
    CHECK(convertible.contains(
        QStringLiteral("Once the image is stretched, apply Convert to sRGB and export it again.")));
    CHECK(warnings == 1);
    ProfileParts tables = display_p3();
    tables.set("A2B0", identity_curve());
    const QString not_convertible = exported(profile_bytes(tables), "tables");
    CHECK(not_convertible.contains(QStringLiteral("converts with tables")));
    CHECK_FALSE(not_convertible.contains(QStringLiteral("apply Convert")));
    CHECK(warnings == 2);
}
