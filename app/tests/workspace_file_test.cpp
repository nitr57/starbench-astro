// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "panel_dock.h"
#include "parameter_form.h"
#include "process_icon_file.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/project_file.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QFile>
#include <QMdiSubWindow>
#include <QPushButton>

#include <algorithm>
#include <filesystem>
#include <string>

using starbench::app::MainWindow;
using starbench::app::test::linear_image;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

void finish_open(MainWindow& main) {
    REQUIRE(wait_until([&] { return main.files_opening() == 0; }));
}

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.generic_string());
}

} // namespace

TEST_CASE("workspace file: only the active image loads, pinned processes follow their preview",
          "[app][workspace_file]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto directory = starbench::test::fresh_directory("app_workspace_lazy");
    const auto path = file_name(directory / "saved.sbworkspace");
    const auto copy = file_name(directory / "another.sbworkspace");
    auto pixels = linear_image(310, 420, 1);
    starbench::save_image(pixels, directory / "first.fits");
    starbench::Document project(pixels);
    const auto picture = project.render();
    project.add_snapshot("Original", picture);
    project.add_snapshot("Soft", picture);
    auto archive = project.archive();
    archive.snapshots[0].variant = starbench::ProjectVariant{"a", {}, {}, {}, true};
    archive.snapshots[1].variant = starbench::ProjectVariant{"b", "a", {}, {}, false};
    archive.active_variant = "b";
    project.set_archive(std::move(archive));
    starbench::save_project(project, pixels, directory / "second.xisf");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workspace-roundtrip"));
    MainWindow main(pool, settings.settings);
    main.show();
    main.open_files({file_name(directory / "first.fits")});
    finish_open(main);
    auto* first = main.active_image_window();
    REQUIRE(first);
    first->session().set_name(QStringLiteral("First"), true);
    auto& stretch = process("midtone_stretch");
    auto parameters = stretch.default_parameters();
    parameters.set("midtone", 0.125);
    auto* tool = main.open_process_window(stretch);
    tool->form().set_parameters(parameters);
    tool->set_pinned(true);
    main.add_process_icon(stretch, parameters, QStringLiteral("Saved icon"));
    main.open_files({file_name(directory / "second.xisf")});
    finish_open(main);
    auto* second = main.active_image_window();
    REQUIRE(second != first);
    REQUIRE(second);
    main.arrangement().set_locked(true);
    starbench::app::DisplayStretchChoice choice;
    choice.kind = starbench::app::DisplayStretchKind::by_hand;
    choice.on = true;
    choice.by_hand.front().midtone = 0.123;
    second->view().set_display_stretch_choice(choice);
    second->view().set_scale_at_centre(4.0);
    second->view().center_on({200, 190});
    const auto frame = main.sub_window_of(second)->geometry();
    const auto centre = second->view().image_point_at(QRectF(second->view().rect()).center());
    REQUIRE(main.save_workspace(path).isEmpty());
    main.arrangement().set_locked(false);
    main.add_process_icon(stretch, parameters, QStringLiteral("Temporary"));
    REQUIRE(main.open_workspace(path, true).isEmpty());
    finish_open(main);
    REQUIRE(main.image_windows().size() == 1);
    REQUIRE(main.active_image_window());
    CHECK(main.arrangement().locked());
    auto* restored = main.active_image_window();
    CHECK(restored->session().name() == QStringLiteral("second"));
    CHECK(restored->session().file_contents() == starbench::app::FileContents::project);
    const auto& tree = restored->session().document().archive();
    CHECK(tree.active_variant == "b");
    REQUIRE(tree.snapshots.size() == 2);
    CHECK(tree.snapshots[0].source);
    CHECK_FALSE(tree.snapshots[0].document);
    CHECK(main.sub_window_of(restored)->geometry() == frame);
    CHECK(restored->view().scale() == 4.0);
    CHECK(restored->view().display_stretch_choice() == choice);
    CHECK(restored->view().image_point_at(QRectF(restored->view().rect()).center()) == centre);
    CHECK(main.process_icons().icons().size() == 1);
    CHECK(main.process_windows().empty());
    // Saving a second time preserves documents and settings that have not yet loaded.
    REQUIRE(main.save_workspace(copy).isEmpty());
    REQUIRE(main.open_workspace(copy, true).isEmpty());
    finish_open(main);
    REQUIRE(main.image_windows().size() == 1);
    auto* load = main.findChild<QPushButton*>(QStringLiteral("load_workspace_image"));
    REQUIRE(load);
    load->click();
    finish_open(main);
    REQUIRE(main.image_windows().size() == 2);
    REQUIRE(main.process_windows().size() == 1);
    auto* pinned = main.process_windows().front();
    REQUIRE(pinned->target());
    CHECK(pinned->target()->name() == QStringLiteral("First"));
    CHECK(pinned->pinned());
    CHECK(pinned->form().parameters() == parameters);
}

TEST_CASE("workspace file: invalid files and unsaved images prevent replacement",
          "[app][workspace_file]") {
    const auto dir = starbench::test::fresh_directory("app_workspace_protection");
    const auto saved = file_name(dir / "saved.sbworkspace");
    starbench::save_image(linear_image(30, 20, 1), dir / "input.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workspace-checks"));
    MainWindow main(pool, settings.settings);
    main.show();
    main.open_files({file_name(dir / "input.fits")});
    finish_open(main);
    auto* original = main.active_image_window();
    REQUIRE(original);
    REQUIRE(main.save_workspace(saved).isEmpty());
    QFile malformed(file_name(dir / "bad.sbworkspace"));
    REQUIRE(malformed.open(QIODevice::WriteOnly));
    malformed.write("{}");
    malformed.close();
    CHECK_FALSE(main.open_workspace(malformed.fileName(), true).isEmpty());
    CHECK(main.active_image_window() == original);
    auto* copy = main.duplicate_image(original);
    REQUIRE(copy);
    REQUIRE(copy->session().modified());
    CHECK_FALSE(main.save_workspace(saved).isEmpty());
    CHECK_FALSE(main.open_workspace(saved, true).isEmpty());
    CHECK_FALSE(main.close_workspace());
    CHECK(main.image_windows().size() == 2);
    CHECK(main.active_image_window() == copy);
}

TEST_CASE("workspace file: process icons of a newer Starbench are named and asked about",
          "[app][workspace_file][saving_losses]") {
    const auto dir = starbench::test::fresh_directory("app_workspace_newer");
    const auto path = dir / "newer.sbworkspace";
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workspace-newer"));
    MainWindow main(pool, settings.settings);
    main.show();
    auto& stretch = process("midtone_stretch");
    main.add_process_icon(stretch, stretch.default_parameters(), QStringLiteral("Kept"));
    REQUIRE(main.save_workspace(file_name(path)).isEmpty());
    std::string text = starbench::test::read_file(path);
    const std::string own = "\"format_version\":\"" +
                            std::to_string(starbench::app::process_icon_format_major) + "." +
                            std::to_string(starbench::app::process_icon_format_minor) + "\"";
    const auto at = text.find(own);
    REQUIRE(at != std::string::npos);
    text.replace(at, own.size(),
                 "\"format_version\":\"" +
                     std::to_string(starbench::app::process_icon_format_major) + ".99\"");
    starbench::test::write_file(path, text);

    REQUIRE(main.open_workspace(file_name(path), true).isEmpty());
    const auto& entries = main.log().entries();
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.level == starbench::app::LogLevel::warning &&
               entry.text.contains(QStringLiteral("1.99"));
    }));
    starbench::app::test::QuestionAnswerer questions;
    starbench::app::test::FileRequests files;
    auto* save = main.findChild<QAction*>(QStringLiteral("save_workspace"));
    REQUIRE(save != nullptr);
    save->trigger();
    REQUIRE(questions.texts().size() == 1);
    CHECK(questions.texts().front().contains(QStringLiteral("1.99")));
    CHECK(questions.defaults().front() == QStringLiteral("Cancel"));
    CHECK(starbench::test::read_file(path) == text);
    questions.set_answer(QStringLiteral("Save As..."));
    save->trigger();
    CHECK(questions.texts().size() == 2);
    CHECK(files.requests.size() == 1);
    CHECK(starbench::test::read_file(path) == text);
    questions.set_answer(QStringLiteral("Save"));
    save->trigger();
    CHECK(questions.texts().size() == 3);
    CHECK(starbench::test::read_file(path) != text);
    save->trigger();
    CHECK(questions.texts().size() == 3);
}

TEST_CASE("workspace file: data number scaling follows the image across settings changes",
          "[app][workspace_file]") {
    const auto dir = starbench::test::fresh_directory("app_workspace_counts");
    const auto saved = file_name(dir / "counts.sbworkspace");
    auto counts = linear_image(64, 48, 1);
    for (auto& sample : counts.samples())
        sample = sample * 65535.0F + 1.0F;
    starbench::save_image(counts, dir / "counts.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workspace-counts"));
    MainWindow main(pool, settings.settings);
    main.show();
    for (const bool scaled : {true, false}) {
        CAPTURE(scaled);
        settings.settings.set_scale_data_numbers(scaled);
        main.open_files({file_name(dir / "counts.fits")});
        finish_open(main);
        REQUIRE(main.active_image_window());
        const auto before = main.active_image_window()->session().image();
        settings.settings.set_scale_data_numbers(!scaled);
        REQUIRE(main.save_workspace(saved).isEmpty());
        REQUIRE(main.open_workspace(saved, true).isEmpty());
        finish_open(main);
        REQUIRE(main.active_image_window());
        CHECK(starbench::test::identical(*before, *main.active_image_window()->session().image()));
        CHECK(settings.settings.scale_data_numbers() == !scaled);
        REQUIRE(main.close_workspace());
    }
}

TEST_CASE("workspace file: a pending adjustment edit survives a request to switch",
          "[app][workspace_file]") {
    if (!starbench::format_available(starbench::FileFormat::xisf))
        SKIP("XISF is not part of this build");
    const auto dir = starbench::test::fresh_directory("app_workspace_adjustment");
    const auto saved = file_name(dir / "saved.sbworkspace");
    const auto& stretch = process("midtone_stretch");
    starbench::Document project(linear_image(32, 24, 1));
    const auto layer =
        project.add_adjustment_layer(stretch, stretch.default_parameters(), "Stretch", 1);
    const auto picture = project.render();
    project.add_snapshot("Original", picture);
    project.add_snapshot("Soft", picture);
    project.add_snapshot("Checkpoint", picture);
    auto archive = project.archive();
    archive.snapshots[0].variant = starbench::ProjectVariant{"a", {}, {}, {}, true};
    archive.snapshots[1].variant = starbench::ProjectVariant{"b", "a", {}, {}, false};
    archive.active_variant = "a";
    project.set_archive(std::move(archive));
    starbench::save_project(project, project.flattened_image(), dir / "input.xisf");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workspace-adjustment"));
    MainWindow main(pool, settings.settings);
    main.show();
    main.open_files({file_name(dir / "input.xisf")});
    finish_open(main);
    auto* original = main.active_image_window();
    REQUIRE(original);
    REQUIRE(main.save_workspace(saved).isEmpty());
    auto* editor = main.open_adjustment_window(original->session(), layer);
    REQUIRE(editor);
    editor->set_settle_delay(60000);
    auto parameters = stretch.default_parameters();
    parameters.set("midtone", 0.125);
    editor->form().set_parameters(parameters);
    REQUIRE(editor->change_pending());
    REQUIRE_FALSE(original->session().modified());
    CHECK_FALSE(main.save_workspace(saved).isEmpty());
    CHECK_FALSE(main.open_workspace(saved, true).isEmpty());
    REQUIRE(main.active_image_window() == original);
    auto& session = original->session();
    session.switch_variant("b");
    REQUIRE_FALSE(session.busy());
    session.branch_variant({}, QStringLiteral("New"), {});
    REQUIRE_FALSE(session.busy());
    session.restore_snapshot(2);
    REQUIRE_FALSE(session.busy());
    CHECK(session.document().archive().active_variant == "a");
    CHECK(session.document().archive().snapshots.size() == 3);
    CHECK(editor->change_pending());
    editor->form().set_parameters(stretch.default_parameters());
    CHECK_FALSE(editor->change_pending());
    CHECK(main.save_workspace(saved).isEmpty());

    // A user can still move a slider while a deferred branch loads on the worker.
    QObject::connect(
        &session, &starbench::app::ImageSession::step_started, editor,
        [editor, parameters] { editor->form().set_parameters(parameters); },
        Qt::SingleShotConnection);
    session.switch_variant("b");
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().archive().active_variant == "a");
    CHECK(editor->change_pending());
    editor->form().set_parameters(stretch.default_parameters());
    session.switch_variant("b");
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().archive().active_variant == "b");
}

TEST_CASE("workspace file: missing and changed files remain unloaded", "[app][workspace_file]") {
    const auto dir = starbench::test::fresh_directory("app_workspace_missing");
    const auto saved = file_name(dir / "saved.sbworkspace");
    const auto file = file_name(dir / "original.fits");
    starbench::save_image(linear_image(32, 24, 1), dir / "original.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("workspace-missing"));
    MainWindow main(pool, settings.settings);
    main.show();
    main.open_files({file});
    finish_open(main);
    REQUIRE(main.save_workspace(saved).isEmpty());
    REQUIRE(QFile::rename(file, file_name(dir / "moved.fits")));
    SECTION("changed") { starbench::save_image(linear_image(48, 36, 1), dir / "original.fits"); }
    SECTION("missing") {}
    CHECK_FALSE(main.save_workspace(saved).isEmpty());
    REQUIRE(main.open_workspace(saved, true).isEmpty());
    CHECK(main.files_opening() == 0);
    CHECK(main.image_windows().empty());
    auto* load = main.findChild<QPushButton*>(QStringLiteral("load_workspace_image"));
    REQUIRE(load);
    CHECK_FALSE(main.save_workspace(saved).isEmpty());
    starbench::app::test::FileRequests requests;
    requests.answer.paths = {file_name(dir / "moved.fits")};
    load->click();
    finish_open(main);
    REQUIRE(main.active_image_window());
    CHECK(main.active_image_window()->session().name() == QStringLiteral("original"));
    CHECK(main.active_image_window()->session().file_path() == requests.answer.paths.front());
    CHECK(main.save_workspace(saved).isEmpty());
}
