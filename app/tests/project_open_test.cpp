// SPDX-License-Identifier: GPL-3.0-or-later

// Opening and saving Starbench projects and XISF files of several images through the main
// window: the layers come back, a project the build cannot read opens as its picture and says
// so, a changed picture asks, and every image of a file of several opens, with a question above
// images_opened_without_asking. The files are made up here.

#include "app_test_support.h"
#include "colour_profile_support.h"
#include "compute_devices.h"
#include "file_io.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_icon_file.h"
#include "process_window.h"
#include "small_widgets.h"
#include "test_support.h"
#include "workflow_panel.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/project_file.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListView>
#include <QMessageBox>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QTreeWidget>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::app::FileContents;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.generic_string());
}

void open_and_wait(MainWindow& window, const QStringList& files) {
    window.open_files(files);
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
}

// A document of two layers: the image, and above it a layer screened at half opacity with a
// mask.
Document layered_document() {
    Document document(starbench::app::test::linear_image(40, 30, 3, 1));
    starbench::NewPixelLayer settings;
    settings.blend_mode = starbench::BlendMode::screen;
    settings.opacity = 0.5;
    const auto layer = document.add_pixel_layer(starbench::app::test::linear_image(40, 30, 3, 2),
                                                "Stars", 1, settings);
    document.set_layer_mask(layer, starbench::app::test::linear_image(40, 30, 1, 3));
    return document;
}

starbench::app::SaveFormat format_where(bool project, starbench::SampleFormat samples) {
    const auto formats = starbench::app::save_formats();
    const auto found = std::find_if(formats.begin(), formats.end(), [&](const auto& format) {
        return format.format == starbench::FileFormat::xisf && format.project == project &&
               format.samples == samples;
    });
    REQUIRE(found != formats.end());
    return *found;
}

QPushButton* button_of(QMessageBox* box, const QString& text) {
    for (QAbstractButton* button : box->buttons()) {
        if (button->text() == text) {
            return qobject_cast<QPushButton*>(button);
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("main window: a project opens with its layers and is saved as one again",
          "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_project_open");
    Document document = layered_document();
    starbench::save_project(document, document.flattened_image(), directory / "work.xisf");

    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-open"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    // Opening shows its progress in the status line, as saving does, until the image is open.
    window.open_files({file_name(directory / "work.xisf")});
    QPointer<QProgressBar> opening =
        window.findChild<QProgressBar*>(QStringLiteral("open_progress"));
    REQUIRE(opening);
    CHECK(opening->isVisible());
    CHECK(opening->text().contains(QStringLiteral("Opening")));
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    CHECK((!opening || opening->isHidden()));
    REQUIRE(window.image_windows().size() == 1);
    ImageWindow* opened = window.image_windows().front();
    CHECK(opened->session().document().layer_count() == 2);
    CHECK(opened->session().document().layer_at(1).blend_mode() == starbench::BlendMode::screen);
    CHECK(opened->session().file_contents() == FileContents::project);
    CHECK(opened->windowTitle().contains(QStringLiteral("(project)")));
    CHECK(window.log().entries().back().text.contains(QStringLiteral("Starbench project")));

    // Saved as a project, it keeps its layers; saved flat, the file is a picture.
    window.save_active_image(file_name(directory / "again.xisf"),
                             format_where(true, starbench::SampleFormat::float32));
    QPointer<QProgressBar> progress =
        window.findChild<QProgressBar*>(QStringLiteral("save_progress"));
    REQUIRE(progress);
    CHECK(progress->isVisible());
    CHECK(progress->value() == 0);
    // Drive an intermediate update without relying on the speed of the worker.
    opened->session().step_progress(&window, 0.42);
    CHECK(progress->text().contains(QStringLiteral("42 %")));
    REQUIRE(wait_until([&] { return !opened->session().busy(); }));
    CHECK((!progress || progress->isHidden()));
    starbench::ProjectReading again = starbench::read_project(directory / "again.xisf");
    REQUIRE(again.document.has_value());
    CHECK(again.document->layer_count() == 2);
    CHECK(opened->session().file_contents() == FileContents::project);

    QSignalSpy reports(&opened->session(), &starbench::app::ImageSession::step_progress);
    window.save_active_image(file_name(directory / "flat.xisf"),
                             format_where(false, starbench::SampleFormat::float32));
    REQUIRE(wait_until([&] { return !opened->session().busy(); }));
    REQUIRE(!reports.isEmpty());
    CHECK(reports.last().at(1).toDouble() == 1.0);
    CHECK_FALSE(starbench::is_project_file(directory / "flat.xisf"));
    CHECK(opened->session().modified());
    CHECK(opened->session().file_contents() == FileContents::picture);
    CHECK_FALSE(opened->windowTitle().contains(QStringLiteral("(project)")));

    // A failed save must clear its progress indicator too.
    reports.clear();
    window.save_active_image(file_name(directory / "missing" / "bad.xisf"),
                             format_where(false, starbench::SampleFormat::float32));
    REQUIRE(opened->session().busy());
    REQUIRE(wait_until([&] { return !opened->session().busy(); }));
    CHECK(opened->session().file_path() == file_name(directory / "flat.xisf"));
    for (const auto& report : reports) {
        CHECK(report.at(1).toDouble() < 1.0);
    }
    for (auto* bar : window.findChildren<QProgressBar*>(QStringLiteral("save_progress"))) {
        CHECK(bar->isHidden());
    }
}

TEST_CASE("main window: a project of a newer Starbench opens as its picture and says so",
          "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_project_newer");
    const auto path = directory / "work.xisf";
    Document document = layered_document();
    starbench::save_project(document, document.flattened_image(), path);
    std::string bytes = starbench::test::read_file(path);
    const auto at = bytes.find(R"(reader="1.1")");
    REQUIRE(at != std::string::npos);
    bytes.replace(at, 12, R"(reader="9.0")");
    starbench::test::write_file(path, bytes);

    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-newer"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.image_windows().size() == 1);
    const ImageWindow* opened = window.image_windows().front();
    CHECK(opened->session().document().layer_count() == 1);
    CHECK(opened->session().file_contents() == FileContents::unread_project);
    CHECK(window.findChild<QMessageBox*>(QStringLiteral("project_layers_not_read")) != nullptr);
    const auto& entries = window.log().entries();
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.text.contains(QStringLiteral("newer Starbench"));
    }));
}

TEST_CASE("main window: a project whose picture another program changed asks what to open",
          "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_project_changed");
    const auto path = directory / "work.xisf";
    Document document = layered_document();
    starbench::save_project(document, document.flattened_image(), path);
    std::string bytes = starbench::test::read_file(path);
    const auto location = bytes.find(R"(location="attachment:)");
    REQUIRE(location != std::string::npos);
    const std::size_t position = std::stoull(bytes.substr(location + 21));
    const float changed = 0.75F;
    std::memcpy(bytes.data() + position, &changed, sizeof(changed));
    starbench::test::write_file(path, bytes);

    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-changed"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    for (const bool layers : {true, false}) {
        CAPTURE(layers);
        const std::size_t before = window.image_windows().size();
        open_and_wait(window, {file_name(path)});
        QMessageBox* box = nullptr;
        REQUIRE(wait_until([&] {
            box = window.findChild<QMessageBox*>(QStringLiteral("project_picture_changed"));
            return box != nullptr && box->isVisible();
        }));
        QPushButton* button = button_of(box, layers ? QStringLiteral("Open the Layers")
                                                    : QStringLiteral("Open the Changed Picture"));
        REQUIRE(button != nullptr);
        button->click();
        REQUIRE(wait_until([&] {
            return window.files_opening() == 0 && window.image_windows().size() == before + 1;
        }));
        const ImageWindow* opened = window.image_windows().back();
        if (layers) {
            CHECK(opened->session().document().layer_count() == 2);
            CHECK(opened->session().file_contents() == FileContents::project);
        } else {
            CHECK(opened->session().document().layer_count() == 1);
            CHECK(opened->session().file_contents() == FileContents::unread_project);
            CHECK(opened->session().image()->samples()[0] == changed);
        }
        // An unchanged file reopens with the same explicit choice in a workspace.
        const auto workspace = file_name(directory / "choice.sbworkspace");
        REQUIRE(window.save_workspace(workspace).isEmpty());
        REQUIRE(window.open_workspace(workspace, true).isEmpty());
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window());
        const auto& restored = window.active_image_window()->session();
        CHECK(restored.file_contents() ==
              (layers ? FileContents::project : FileContents::unread_project));
        CHECK(restored.document().layer_count() == (layers ? 2 : 1));
        if (!layers)
            CHECK(restored.image()->samples()[0] == changed);
        REQUIRE(window.close_workspace());
    }
}

TEST_CASE("main window: every image of an XISF file of several opens in a window of its own",
          "[app][images]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_several_images");
    const auto path = directory / "unit.xisf";
    starbench::test::write_file(path, starbench::app::test::xisf_unit_of({"stars", "complex", ""}));

    QThreadPool pool;
    TestSettings settings(QStringLiteral("several-images"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.image_windows().size() == 2);
    QStringList names;
    for (const ImageWindow* opened : window.image_windows()) {
        names << opened->session().name();
        CHECK(opened->session().file_image_count() == 3);
    }
    names.sort();
    CHECK(names == QStringList{QStringLiteral("unit (image 3)"), QStringLiteral("unit (stars)")});
    // The one that cannot be read is named.
    const auto* failed = window.findChild<QMessageBox*>(QStringLiteral("open_images_failed"));
    REQUIRE(failed != nullptr);
    CHECK(failed->informativeText().contains(QStringLiteral("unit (complex)")));
}

TEST_CASE("main window: a FITS file of two images opens the first and knows of the other",
          "[app][images]") {
    const auto directory = starbench::test::fresh_directory("app_two_fits_images");
    const auto path = directory / "two.fits";
    starbench::test::FitsBuilder fits;
    for (const std::string_view first :
         {"SIMPLE  =                    T", "XTENSION= 'IMAGE   '"}) {
        fits.record(first)
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    2")
            .record("NAXIS1  =                    2")
            .record("NAXIS2  =                    1")
            .end_header();
        fits.u8(0).u8(255).end_data();
    }
    fits.write(path);

    QThreadPool pool;
    TestSettings settings(QStringLiteral("two-fits-images"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.image_windows().size() == 1);
    // Saving over the file asks with this number (confirm_replacing).
    CHECK(window.image_windows().front()->session().file_image_count() == 2);
}

TEST_CASE("main window: a file of many images asks whether to open all of them", "[app][images]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_many_images");
    const auto path = directory / "frames.xisf";
    std::vector<std::string> ids;
    for (std::size_t i = 0; i <= starbench::app::images_opened_without_asking; ++i) {
        ids.push_back("frame" + std::to_string(i));
    }
    starbench::test::write_file(path, starbench::app::test::xisf_unit_of(ids));

    QThreadPool pool;
    TestSettings settings(QStringLiteral("many-images"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    for (const QString& answer : {QStringLiteral("Only the First"), QStringLiteral("Open All")}) {
        CAPTURE(answer);
        const std::size_t before = window.image_windows().size();
        open_and_wait(window, {file_name(path)});
        QMessageBox* box = nullptr;
        REQUIRE(wait_until([&] {
            box = window.findChild<QMessageBox*>(QStringLiteral("open_several_images"));
            return box != nullptr && box->isVisible();
        }));
        QPushButton* button = button_of(box, answer);
        REQUIRE(button != nullptr);
        button->click();
        const std::size_t expected = answer == QStringLiteral("Open All") ? ids.size() : 1;
        REQUIRE(wait_until([&] {
            return window.files_opening() == 0 &&
                   window.image_windows().size() == before + expected;
        }));
        CHECK(window.image_windows().back()->session().file_image_count() == ids.size());
    }
}

TEST_CASE("workflow panel: project history, named snapshot and process progress across sessions",
          "[app][project][workflow]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("workflow_panel");
    const auto path = directory / "work.xisf";
    auto document = layered_document();
    starbench::save_project(document, document.flattened_image(), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workflow-panel"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    auto& panel = window.history_panel();
    const int boundary = static_cast<int>(document.history_position());
    REQUIRE(panel.model().current_row() == boundary);
    CHECK_FALSE(panel.model().index(0).data(starbench::app::HistoryModel::reachable_role).toBool());
    panel.choose_row(0);
    CHECK_FALSE(session.busy());
    session.set_step_comment(0, QStringLiteral("First note"));
    using starbench::app::HistoryModel;
    auto* take = panel.header()->findChild<QAbstractButton*>(QStringLiteral("history_snapshots"));
    REQUIRE(take);
    take->click();
    REQUIRE(panel.model().rowCount() == boundary + 2);
    const auto marker = panel.model().index(boundary + 1);
    CHECK(marker.data(HistoryModel::snapshot_role) == QVariant(0));
    CHECK_FALSE(marker.data(HistoryModel::number_role).isValid());
    CHECK_FALSE(marker.data(HistoryModel::time_role).toString().isEmpty());
    CHECK_FALSE(marker.data(Qt::DisplayRole).toString().isEmpty());
    panel.choose_row(boundary + 1);
    CHECK_FALSE(session.busy());
    session.rename_snapshot(0, QStringLiteral("Original"));
    CHECK(marker.data(Qt::DisplayRole).toString() == QStringLiteral("Original"));
    CHECK(session.modified());
    REQUIRE(session.document().archive().snapshots.size() == 1);
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    auto* list = guide->findChild<QTreeWidget*>(QStringLiteral("workflow_steps"));
    REQUIRE(list);
    const auto& process = starbench::app::test::process("midtone_stretch");
    guide->append_icon(starbench::app::ProcessIcon::with_defaults(process));
    REQUIRE(list->topLevelItemCount() == 1);
    guide->run(0);
    REQUIRE(window.process_windows().size() == 1);
    auto* form = window.process_windows().front();
    auto values = process.default_parameters();
    values.set("midtone", 0.31);
    form->form().set_parameters(values);
    CHECK(session.document().archive().workflow.find("draft") != std::string::npos);
    CHECK(session.document().history_position() == 0);
    // Save in the middle of the step. It must keep the draft and the original snapshot
    // without treating the preview as an edit or asking for another name.
    starbench::app::test::FileRequests requests;
    auto* save = window.findChild<QAction*>(QStringLiteral("save_image"));
    REQUIRE(save);
    save->trigger();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(requests.requests.empty());
    const auto draft = starbench::read_project(path);
    REQUIRE(draft.document);
    CHECK(draft.document->archive().workflow.find("draft") != std::string::npos);
    CHECK(draft.document->archive().steps.size() == static_cast<std::size_t>(boundary));
    CHECK(draft.document->archive().snapshots.size() == 1);
    CHECK_FALSE(session.modified());
    form->apply_button()->click();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history_position() == 1);
    CHECK_FALSE(session.document().history().front().workflow_step.empty());
    CHECK(panel.model().current_row() == boundary + 2);
    panel.model().refresh_locations();
    CHECK(panel.model().index(boundary + 2).data(HistoryModel::number_role).toInt() ==
          boundary + 2);
    auto* progress = guide->findChild<QProgressBar*>();
    REQUIRE(progress);
    CHECK(progress->value() == 1);
    QTest::keyClick(panel.list(), Qt::Key_Up);
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history_position() == 0; }));
    CHECK(progress->value() == 0);
    QTest::keyClick(panel.list(), Qt::Key_Down);
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history_position() == 1; }));
    CHECK(progress->value() == 1);
    window.save_active_image(file_name(directory / "again.xisf"),
                             format_where(true, starbench::SampleFormat::float32));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK_FALSE(session.modified());
    open_and_wait(window, {file_name(directory / "again.xisf")});
    REQUIRE(window.active_image_window());
    auto& next = window.active_image_window()->session();
    REQUIRE(&next != &session);
    CHECK(progress->value() == 1);
    REQUIRE(next.document().archive().steps.size() == static_cast<std::size_t>(boundary + 1));
    CHECK(next.document().archive().steps[0].comment == "First note");
    CHECK(panel.model().current_row() == boundary + 2);
    CHECK(panel.model().index(boundary).data(HistoryModel::snapshot_role) == QVariant(0));
    REQUIRE(panel.model().index(boundary + 1).data(HistoryModel::process_role).toBool());
    panel.keep_step(boundary + 1);
    panel.snapshot_requested(0);
    REQUIRE(wait_until([&] {
        return window.active_image_window() && &window.active_image_window()->session() != &next;
    }));
    auto& snapshot = window.active_image_window()->session();
    CHECK(snapshot.name() == QStringLiteral("Original"));
    CHECK(snapshot.modified());
    CHECK(snapshot.document().archive().workflow.empty());
    CHECK(snapshot.document().archive().steps.size() == static_cast<std::size_t>(boundary));
    CHECK(snapshot.document().layer_count() == 2);
    CHECK_FALSE(next.modified());
    window.close();
}

TEST_CASE("history panel: recompute from the nearest snapshot or stop at a missing step",
          "[app][project][history]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("recompute") / "steps.xisf";
    auto document = layered_document();
    const auto layer = document.active_layer();
    document.add_snapshot("Before rename", document.render());
    document.rename_layer(layer, "New name");
    document.add_snapshot("After rename", document.render());
    const auto& invert = starbench::app::test::process("invert");
    document.apply(invert, invert.default_parameters(), {layer, starbench::TargetPart::mask});
    const auto& stretch = starbench::app::test::process("midtone_stretch");
    auto settings = stretch.default_parameters();
    settings.set("midtone", 0.33);
    document.apply(stretch, settings, {document.layer_at(0).id(), starbench::TargetPart::pixels});
    document.comment_step(4, "Note");
    document.link_step(4, "stretch");
    const auto expected = document.render();
    starbench::save_project(document, document.flattened_image(), path);

    QThreadPool pool;
    TestSettings preferences(QStringLiteral("recompute"));
    MainWindow window(pool, preferences.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& original = window.active_image_window()->session();
    auto& panel = window.history_panel();
    REQUIRE(panel.model().rowCount() == 8);
    panel.recompute_to(panel.model().visual_row(2));
    CHECK_FALSE(panel.message_label()->text().isEmpty());
    CHECK(window.image_windows().size() == 1);

    panel.recompute_to(panel.model().visual_row(4));
    REQUIRE(wait_until([&] { return window.image_windows().size() == 2; }));
    auto& result = window.active_image_window()->session();
    REQUIRE(&result != &original);
    REQUIRE(wait_until([&] { return !result.busy(); }));
    REQUIRE(result.document().history_position() == 2);
    CHECK(result.document().archive().steps.size() == 3);
    CHECK(result.document().history()[0].target == document.history()[3].target);
    CHECK(result.document().history()[1].comment == "Note");
    CHECK(result.document().history()[1].workflow_step == "stretch");
    CHECK(std::ranges::equal(result.image()->samples(), expected->samples()));
    CHECK(result.modified());
    CHECK_FALSE(original.modified());
    CHECK(original.document().history_position() == 0);

    original.restore_snapshot(0);
    REQUIRE(wait_until([&] { return !original.busy(); }));
    CHECK(original.modified());
    CHECK(original.document().archive().steps.size() == 2);
    REQUIRE(original.document().archive().snapshots.size() == 3);
    const auto& saved = original.document().archive().snapshots;
    REQUIRE(saved[0].source);
    CHECK_FALSE(saved[1].composite);
    CHECK(original.image() == saved[0].loaded().composite);
    CHECK(std::ranges::equal(original.image()->samples(),
                             document.archive().snapshots.front().composite->samples()));
    CHECK_FALSE(starbench::snapshot_position(original.document(), saved[1]));
    CHECK(std::ranges::equal(saved[2].composite->samples(), expected->samples()));
    original.remove_snapshot(1);
    CHECK(original.document().archive().snapshots.size() == 2);
    window.close();
}

TEST_CASE("main window: saving a single layer flat leaves its selection unsaved",
          "[app][project][selection]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto directory = starbench::test::fresh_directory("flat_selection");
    Document original(starbench::app::test::linear_image(40, 30, 3));
    original.set_selection(starbench::app::test::linear_image(40, 30, 1));
    SECTION("enabled") {}
    SECTION("disabled") { original.set_selection_enabled(false); }
    // A project may have a selection without an archive or any live steps.
    auto selected = original.copy_of_current_state();
    starbench::save_project(selected, selected.flattened_image(), directory / "input.xisf");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("flat_selection"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(directory / "input.xisf")});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    REQUIRE(session.document().selection());
    CHECK(session.has_project_data());
    CHECK_FALSE(session.modified());
    window.save_active_image(file_name(directory / "flat.xisf"),
                             format_where(false, starbench::SampleFormat::float32));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.file_contents() == FileContents::picture);
    CHECK(session.modified());
    window.save_active_image(file_name(directory / "again.xisf"),
                             format_where(true, starbench::SampleFormat::float32));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK_FALSE(session.modified());
    const auto read = starbench::read_project(directory / "again.xisf");
    REQUIRE(read.document);
    REQUIRE(read.document->selection());
    CHECK(read.document->selection()->enabled() == selected.selection()->enabled());
}

TEST_CASE("workflow panel: two open windows complete their own steps", "[app][project][workflow]") {
    const auto directory = starbench::test::fresh_directory("workflow_windows");
    const auto path = directory / "input.fits";
    starbench::save_image(starbench::app::test::linear_image(40, 30, 3), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workflow-windows"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    const auto& process = starbench::app::test::process("midtone_stretch");
    for (int i = 0; i < 2; ++i)
        guide->append_icon(starbench::app::ProcessIcon::with_defaults(process));
    const auto saved = QByteArray::fromStdString(session.document().archive().workflow);
    const auto steps =
        QJsonDocument::fromJson(saved).object().value(QStringLiteral("steps")).toArray();
    REQUIRE(steps.size() == 2);
    guide->run(0);
    REQUIRE(window.process_windows().size() == 1);
    auto* first = window.process_windows().front();
    guide->run(1);
    const auto forms = window.process_windows();
    REQUIRE(forms.size() == 2);
    auto* second = forms.front() == first ? forms.back() : forms.front();
    auto values = process.default_parameters();
    values.set("midtone", 0.41);
    second->form().set_parameters(values);
    int index = 0;
    for (auto* form : {first, second}) {
        form->apply_button()->click();
        REQUIRE(wait_until([&] { return !session.busy(); }));
        REQUIRE(session.document().history_position() == static_cast<std::size_t>(index + 1));
        const auto id = steps.at(index).toObject().value(QStringLiteral("id")).toString();
        CHECK(session.document().history().back().workflow_step == id.toStdString());
        ++index;
    }
}

TEST_CASE("workflow panel: a mask edit from history never becomes a pixel edit",
          "[app][project][workflow]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("workflow_mask") / "input.xisf";
    Document document(starbench::app::test::linear_image(40, 30, 3));
    const auto layer = document.active_layer();
    document.set_layer_mask(layer, starbench::app::test::linear_image(40, 30, 1));
    const auto& process = starbench::app::test::process("midtone_stretch");
    document.apply(process, process.default_parameters(), {layer, starbench::TargetPart::mask});
    SECTION("the only layer still has its mask") {}
    SECTION("the layer has no name") { document.rename_layer(layer, ""); }
    SECTION("the mask is gone") { document.remove_layer_mask(layer); }
    document.set_active_layer(layer, false);
    starbench::save_project(document, document.flattened_image(), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workflow-mask"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    QTimer::singleShot(0, guide, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->accept();
    });
    guide->from_history();
    const auto saved = QByteArray::fromStdString(session.document().archive().workflow);
    const auto steps =
        QJsonDocument::fromJson(saved).object().value(QStringLiteral("steps")).toArray();
    REQUIRE(steps.size() >= 2);
    const auto edit = steps.at(1).toObject();
    if (document.layer(layer).mask()) {
        REQUIRE(edit.value(QStringLiteral("mask")).toBool());
        guide->run(1);
        CHECK(session.document().mask_selected());
        CHECK(window.process_windows().size() == 1);
    } else {
        CHECK_FALSE(edit.contains(QStringLiteral("icon")));
        guide->run(1);
        CHECK(window.process_windows().empty());
    }
}

TEST_CASE("workflow panel: explicit targets remain bound when switching between mask and pixels",
          "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("project") / "input.xisf";
    Document document(starbench::app::test::linear_image(40, 30, 3));
    const auto layer = document.active_layer();
    document.set_layer_mask(layer, starbench::app::test::linear_image(40, 30, 1));
    const auto& process = starbench::app::test::process("midtone_stretch");
    document.apply(process, process.default_parameters(), {layer, starbench::TargetPart::mask});
    document.apply(process, process.default_parameters(), {layer, starbench::TargetPart::pixels});
    document.set_active_layer(layer, false);
    starbench::save_project(document, document.flattened_image(), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-workflow"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    QTimer::singleShot(0, guide, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->accept();
    });
    guide->from_history();
    guide->run(1);
    REQUIRE(session.document().mask_selected());
    REQUIRE(window.process_windows().size() == 1);
    auto* first = window.process_windows().front();
    auto* form = first;
    bool expect_mask = true;
    SECTION("pin mask then change target") {
        REQUIRE(session.set_active_layer(guide, layer, false));
        CHECK_FALSE(first->apply_button()->isEnabled());
        first->apply_button()->click();
        REQUIRE_FALSE(session.busy());
        CHECK(session.document().history_position() == 0);
        REQUIRE(session.set_active_layer(guide, layer, true));
        REQUIRE(first->apply_button()->isEnabled());
    }
    SECTION("pixel after mask on single layer") {
        guide->run(2);
        const auto forms = window.process_windows();
        REQUIRE(forms.size() == 2);
        form = forms.front() == first ? forms.back() : forms.front();
        CHECK_FALSE(session.document().mask_selected());
        CHECK_FALSE(first->apply_button()->isEnabled());
        expect_mask = false;
    }
    form->apply_button()->click();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history_position() == 1);
    const auto& step = session.document().history().back();
    REQUIRE(step.target);
    const bool actual_mask = step.target->part == starbench::TargetPart::mask;

    CHECK(actual_mask == expect_mask);
    CHECK_FALSE(step.workflow_step.empty());
}

TEST_CASE("main window: Save As confirms replacement at the final path", "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");

    const auto dir = starbench::test::fresh_directory("projectsave");
    auto image = starbench::app::test::linear_image(40, 30, 3);
    starbench::save_image(image, dir / "input.fits");
    Document other(image);
    other.add_snapshot("treasure", other.render());
    starbench::save_project(other, other.flattened_image(), dir / "target.xisf");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-save"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(dir / "input.fits")});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    const auto project = format_where(true, starbench::SampleFormat::float32).filter;
    const auto answer = file_name(dir / "target");
    starbench::app::test::FileRequests requests;
    requests.answer = {{answer}, project};
    QString question;
    QTimer::singleShot(0, &window, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            question = box->text();
            box->reject();
        }
    });
    auto* save = window.findChild<QAction*>(QStringLiteral("save_image"));
    REQUIRE(save);
    save->trigger();
    CHECK(question.contains(QStringLiteral("target.xisf")));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    auto loaded = starbench::read_project(dir / "target.xisf");
    REQUIRE(loaded.document);
    CHECK(loaded.document->archive().snapshots.size() == 1);
}

TEST_CASE("main window: Save keeps XISF compression and checksums for pictures and reopened "
          "projects",
          "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto dir = starbench::test::fresh_directory("save_compression");
    const auto path = dir / "work.xisf";
    starbench::save_image(starbench::app::test::linear_image(40, 30, 3), dir / "input.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("save-compression"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(dir / "input.fits")});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    starbench::app::test::FileRequests files;
    auto* save = window.findChild<QAction*>(QStringLiteral("save_image"));
    REQUIRE(save);
    bool project = false;
    SECTION("16-bit picture") {}
    SECTION("project") { project = true; }
    const auto samples =
        project ? starbench::SampleFormat::float32 : starbench::SampleFormat::uint16;
    files.answer = {{file_name(path)}, format_where(project, samples).filter, true, true};
    save->trigger();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(files.requests.size() == 1);
    CHECK(files.requests.back().checksum_xisf == std::optional(false));
    REQUIRE(starbench::inspect_image_header(path).xisf_compressed);
    REQUIRE(starbench::inspect_image_header(path).xisf_checksums);
    CHECK(starbench::is_project_file(path) == project);
    files.answer = {};
    if (project) {
        open_and_wait(window, {file_name(path)});
        REQUIRE(window.active_image_window());
        auto& next = window.active_image_window()->session();
        REQUIRE(&next != &session);
        CHECK(next.compress_xisf());
        CHECK(next.checksum_xisf());
        next.save_snapshot(QStringLiteral("New snapshot"));
    }
    save->trigger();
    auto& current = window.active_image_window()->session();
    REQUIRE(wait_until([&] { return !current.busy(); }));
    CHECK(files.requests.size() == 1);
    REQUIRE(current.last_save());
    CHECK(current.last_save()->compress_xisf);
    CHECK(current.last_save()->checksum_xisf);
    CHECK(starbench::inspect_image_header(path).xisf_compressed);
    CHECK(starbench::inspect_image_header(path).xisf_checksums);
    CHECK(starbench::inspect_image_header(path).sample_format == samples);
    if (project) {
        const auto read = starbench::read_project(path);
        REQUIRE(read.document);
        CHECK(read.document->archive().snapshots.size() == 1);
    }
}

TEST_CASE("main window: Save protects a newer version on disk", "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("projectdup") / "input.xisf";
    Document document(starbench::app::test::linear_image(40, 30, 3));
    starbench::save_project(document, document.flattened_image(), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-stale"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    session.save_snapshot(QStringLiteral("Local edit"));
    auto other = starbench::read_project(path);
    REQUIRE(other.document);
    other.document->add_snapshot("New on disk", other.document->render());
    starbench::save_project(*other.document, other.document->flattened_image(), path);
    auto* save = window.findChild<QAction*>(QStringLiteral("save_image"));
    REQUIRE(save);
    bool prompted = false;
    bool changed_again = false;
    SECTION("cancel") {}
    SECTION("the destination changes again before publication") { changed_again = true; }
    QTimer::singleShot(0, &window, [&] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            prompted = true;
            if (changed_again) {
                other.document->add_snapshot("Changed again", other.document->render());
                starbench::save_project(*other.document, other.document->flattened_image(), path);
                box->button(QMessageBox::Save)->click();
            } else {
                box->reject();
            }
        }
    });
    save->trigger();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    auto loaded = starbench::read_project(path);
    REQUIRE(loaded.document);
    REQUIRE(loaded.document->archive().snapshots.size() == (changed_again ? 2 : 1));
    CHECK(prompted);
    CHECK(session.modified());
    CHECK(loaded.document->archive().snapshots[0].name == "New on disk");
}

TEST_CASE("history panel: recompute uses the switches at selection time", "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("projecttoggle") / "input.xisf";
    auto dark = starbench::app::test::linear_image(40, 30, 1);
    auto light = dark;
    std::ranges::fill(dark.samples(), 0.1F);
    std::ranges::fill(light.samples(), 0.9F);
    Document document(std::move(dark));
    auto upper = document.add_pixel_layer(std::move(light), "Stars", 1);
    bool mask = false;
    bool legacy = false;
    SECTION("layer visibility") {}
    SECTION("an older project lacks the switches") { legacy = true; }
    SECTION("mask enabled") {
        mask = true;
        Image weights(40, 30, 1);
        std::ranges::fill(weights.samples(), 0.0F);
        document.set_layer_mask(upper, std::move(weights));
        document.set_layer_mask_enabled(upper, false);
    }
    const auto toggle = [&](bool show) {
        if (mask)
            document.set_layer_mask_enabled(upper, !show);
        else
            document.set_layer_visible(upper, show);
    };
    document.add_snapshot("Before hiding", document.render());
    toggle(false);
    const auto& process = starbench::app::test::process("brightness_selection");
    auto parameters = process.default_parameters();
    parameters.set("lower", 0.5);
    parameters.set("upper", 1.0);
    parameters.set("softness", 0.0);
    parameters.set("brightness", std::string("samples"));
    document.select(process, parameters, starbench::SelectionCombination::replace);
    toggle(true);
    auto expected = document.selection()->weights();
    REQUIRE(expected.at(0, 0) == 0.0F);
    starbench::save_project(document, document.flattened_image(), path);
    if (legacy) {
        auto opened = starbench::read_project(path);
        REQUIRE(opened.document);
        auto archive = opened.document->archive();
        archive.steps.back().visibility.reset();
        opened.document->set_archive(std::move(archive));
        starbench::save_project(*opened.document, opened.document->flattened_image(), path);
    }
    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-selection"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& panel = window.history_panel();
    panel.recompute_to(panel.model().visual_row(mask ? 2 : 1));
    if (legacy) {
        CHECK_FALSE(panel.message_label()->text().isEmpty());
        CHECK(window.image_windows().size() == 1);
        return;
    }
    REQUIRE(wait_until([&] { return window.image_windows().size() == 2; }));
    auto& result = window.active_image_window()->session();
    REQUIRE(wait_until([&] { return !result.busy(); }));
    REQUIRE(result.document().history_position() == 1);
    REQUIRE(result.document().selection());
    CHECK(result.document().selection()->weights().at(0, 0) == expected.at(0, 0));
}

TEST_CASE("workflow panel: accepting an edit keeps a missing mask target until explicitly changed",
          "[app][project][workflow]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("workflow_missing") / "input.xisf";
    auto document = layered_document();
    const auto layer = document.layer_at(1).id();
    const auto& process = starbench::app::test::process("midtone_stretch");
    document.apply(process, process.default_parameters(), {layer, starbench::TargetPart::mask});
    const int index = static_cast<int>(document.history_position()) - 1;
    starbench::save_project(document, document.flattened_image(), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workflow-missing"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    const auto accept = [](bool choose_active) {
        return [choose_active] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                if (choose_active) {
                    for (auto* box : dialog->findChildren<QComboBox*>()) {
                        if (!box->isEditable())
                            box->setCurrentIndex(0);
                    }
                }
                dialog->accept();
            }
        };
    };
    QTimer::singleShot(0, guide, accept(false));
    guide->from_history();
    const auto step = [&] {
        const auto saved = QByteArray::fromStdString(session.document().archive().workflow);
        const auto rows = QJsonDocument::fromJson(saved).object().value(QStringLiteral("steps"));
        return rows.toArray().at(index).toObject();
    };
    const auto original = step().value(QStringLiteral("layer"));
    REQUIRE(original.isString());
    REQUIRE(session.remove_layer(guide, layer));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE_FALSE(session.document().contains(layer));
    QTimer::singleShot(0, guide, accept(false));
    guide->run(index);
    CHECK(window.process_windows().empty());
    REQUIRE(step().value(QStringLiteral("layer")) == original);
    CHECK(step().value(QStringLiteral("mask")).toBool());
    QTimer::singleShot(0, guide, accept(true));
    guide->run(index);
    CHECK(window.process_windows().empty());
    REQUIRE_FALSE(step().contains(QStringLiteral("layer")));
    CHECK_FALSE(step().contains(QStringLiteral("mask")));
    guide->run(index);
    CHECK(window.process_windows().size() == 1);
}

TEST_CASE("workflow panel: a process that acts on every layer has settings and no target",
          "[app][project][workflow][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("workflow_every_layer") / "input.xisf";
    Image image = starbench::app::test::linear_image(40, 30, 3);
    image.metadata().icc_profile = starbench::test::profile_bytes(starbench::test::display_p3());
    starbench::save_image(image, path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workflow-every-layer"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    QObject owner;
    const auto wait = [&] { REQUIRE(wait_until([&] { return !session.busy(); })); };
    REQUIRE(session.add_pixel_layer(&owner, true));
    wait();
    const auto& convert = starbench::app::test::process("convert_to_srgb");
    auto parameters = convert.default_parameters();
    parameters.set("outside_colours", "keep");
    REQUIRE(session.apply(&owner, convert, parameters, starbench::app::ComputeDevices::cpu()));
    wait();
    REQUIRE(session.document().history_position() == 2);
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    QTimer::singleShot(0, guide, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->accept();
    });
    guide->from_history();
    const auto workflow = [&] {
        return QJsonDocument::fromJson(
                   QByteArray::fromStdString(session.document().archive().workflow))
            .object();
    };
    const auto step = [&] {
        return workflow().value(QStringLiteral("steps")).toArray().at(1).toObject();
    };
    REQUIRE(step().contains(QStringLiteral("icon")));
    CHECK_FALSE(step().contains(QStringLiteral("target")));

    // A target that a step got all the same, as from a version before: not offered, ignored.
    REQUIRE(session.undo(&owner));
    wait();
    auto changed = workflow();
    auto steps = changed.value(QStringLiteral("steps")).toArray();
    auto bound = steps.at(1).toObject();
    const auto& bottom = session.document().layer_at(0);
    bound.insert(QStringLiteral("target"), QString::fromStdString(bottom.name()));
    bound.insert(QStringLiteral("layer"), QString::number(static_cast<qulonglong>(bottom.id())));
    bound.insert(QStringLiteral("mask"), false);
    steps.replace(1, bound);
    changed.insert(QStringLiteral("steps"), steps);
    session.set_workflow(QJsonDocument(changed).toJson(QJsonDocument::Compact).toStdString());
    const auto active = session.document().active_layer();
    REQUIRE(active != bottom.id());
    guide->run(1);
    CHECK(session.document().active_layer() == active);
    REQUIRE(window.process_windows().size() == 1);
    auto* form = window.process_windows().front();
    CHECK(form->form().parameters().choice("outside_colours") == "keep");
    REQUIRE(form->apply_button()->isEnabled());

    QAction* edit = nullptr;
    for (auto* entry : guide->findChildren<QAction*>()) {
        if (entry->text() == QStringLiteral("Edit Step…"))
            edit = entry;
    }
    REQUIRE(edit);
    auto* list = guide->findChild<QTreeWidget*>(QStringLiteral("workflow_steps"));
    REQUIRE(list);
    REQUIRE(list->topLevelItemCount() == 1);
    list->setCurrentItem(list->topLevelItem(0)->child(1));
    bool seen = false;
    QTimer::singleShot(0, guide, [&seen] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr)
            return;
        for (auto* box : dialog->findChildren<QComboBox*>()) {
            if (!box->isEditable()) {
                seen = !box->isEnabled() &&
                       box->currentText() == QStringLiteral("All layers (2)") &&
                       box->toolTip().contains(QStringLiteral("always acts on every layer"));
            }
        }
        dialog->accept();
    });
    edit->trigger();
    CHECK(seen);
    CHECK_FALSE(step().contains(QStringLiteral("target")));
    CHECK_FALSE(step().contains(QStringLiteral("layer")));

    // Applied, the step is done.
    form->apply_button()->click();
    wait();
    REQUIRE(session.document().history_position() == 2);
    CHECK(session.document().history().back().workflow_step ==
          step().value(QStringLiteral("id")).toString().toStdString());
}

TEST_CASE("workflow panel: a removed target stays unavailable after reopening", "[app][project]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto path = starbench::test::fresh_directory("projectold") / "input.xisf";
    Document document(starbench::app::test::linear_image(40, 30, 3));
    auto layer =
        document.add_pixel_layer(starbench::app::test::linear_image(40, 30, 3), "Stars", 1);
    const auto& process = starbench::app::test::process("midtone_stretch");
    document.apply(process, process.default_parameters(), {layer, starbench::TargetPart::pixels});
    document.remove_layer(layer);
    starbench::save_project(document, document.flattened_image(), path);
    auto loaded = starbench::read_project(path);
    REQUIRE(loaded.document);
    loaded.document->add_pixel_layer(starbench::app::test::linear_image(40, 30, 3), "Dust", 1);
    starbench::save_project(*loaded.document, loaded.document->flattened_image(), path);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("project-removal"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.show();
    open_and_wait(window, {file_name(path)});
    REQUIRE(window.active_image_window());
    auto& session = window.active_image_window()->session();
    auto* action = window.findChild<QAction*>(QStringLiteral("show_workflows"));
    REQUIRE(action);
    action->trigger();
    auto* guide = window.findChild<starbench::app::WorkflowPanel*>();
    REQUIRE(guide);
    QTimer::singleShot(0, guide, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->accept();
    });
    guide->from_history();
    const auto saved = QByteArray::fromStdString(session.document().archive().workflow);
    const auto steps =
        QJsonDocument::fromJson(saved).object().value(QStringLiteral("steps")).toArray();
    REQUIRE(steps.size() == 4);
    auto step = steps.at(1).toObject();

    CHECK_FALSE(step.contains(QStringLiteral("icon")));
}
