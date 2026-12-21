// SPDX-License-Identifier: GPL-3.0-or-later

// The history panel: its model of the states of the active image's history, clicking rows to
// move several steps, states in memory, recomputed, on disk and no longer available, the panel
// following the active image, opening a process step again with its parameters, folding the
// panel, and a history of hundreds of steps.

#include "app_test_support.h"
#include "history_panel.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "panel_dock.h"
#include "parameter_form.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "status_line.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QDateTime>
#include <QImage>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::StateLocation;
using starbench::app::HistoryModel;
using starbench::app::HistoryPanel;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::StepResult;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

ParameterSet midtone(double value) {
    ParameterSet parameters = starbench::app::test::process("midtone_stretch").default_parameters();
    parameters.set("midtone", value);
    return parameters;
}

/// Applies the parameters of midtone_stretch and waits until the step has ended.
void apply(ImageSession& session, const ParameterSet& parameters) {
    QObject owner;
    REQUIRE(
        session.apply(&owner, starbench::app::test::process("midtone_stretch"), parameters, cpu()));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    REQUIRE(session.document().history_position() > 0);
}

/// A panel shown offscreen at the size it has in a main window of 1366 × 768.
std::unique_ptr<HistoryPanel> shown_panel(ImageSession* session) {
    auto panel = std::make_unique<HistoryPanel>();
    panel->resize(270, 600);
    panel->show();
    REQUIRE(QTest::qWaitForWindowExposed(panel.get()));
    panel->set_session(session);
    return panel;
}

QModelIndex row(const HistoryPanel& panel, int number) { return panel.model().index(number); }

/// Clicks the row in the list, as the user does.
void click(HistoryPanel& panel, int number) {
    QListView* list = panel.list();
    list->scrollTo(row(panel, number));
    const QRect rect = list->visualRect(row(panel, number));
    REQUIRE(rect.isValid());
    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
}

std::filesystem::path save_test_image(const char* directory, const char* name,
                                      std::size_t channels) {
    const std::filesystem::path folder = starbench::test::fresh_directory(directory);
    starbench::save_image(starbench::app::test::linear_image(64, 48, channels), folder / name);
    return folder / name;
}

} // namespace

TEST_CASE("history panel: the model lists every state, the current one and the undone ones",
          "[app][history_panel]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(80, 60, 3));
    HistoryModel model;
    model.set_session(session.get());
    CHECK(model.rowCount() == 1);
    CHECK(model.data(model.index(0), Qt::DisplayRole).toString() == QStringLiteral("Opened"));
    CHECK(model.data(model.index(0), HistoryModel::current_role).toBool());

    for (const double value : {0.4, 0.3, 0.2}) {
        apply(*session, midtone(value));
    }
    // The model follows history_changed.
    REQUIRE(model.rowCount() == 4);
    QObject owner;
    REQUIRE(session->undo(&owner));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(model.current_row() == 2);
    for (int r = 0; r < 4; ++r) {
        INFO("row " << r);
        const QModelIndex index = model.index(r);
        // The layer is left out: the image has a single layer.
        CHECK(index.data(Qt::DisplayRole).toString() ==
              (r == 0 ? QStringLiteral("Opened") : QStringLiteral("Histogram Stretch")));
        CHECK(index.data(HistoryModel::current_role).toBool() == (r == 2));
        CHECK(index.data(HistoryModel::undone_role).toBool() == (r == 3));
        CHECK(index.data(HistoryModel::reachable_role).toBool());
        CHECK(index.data(HistoryModel::process_role).toBool() == (r > 0));
        CHECK(static_cast<StateLocation>(index.data(HistoryModel::location_role).toInt()) ==
              StateLocation::memory);
        CHECK(index.data(HistoryModel::location_word_role).toString().isEmpty());
        CHECK(model.flags(index) == Qt::ItemIsEnabled);
    }
    const QString current = model.index(2).data(Qt::ToolTipRole).toString();
    // Numbered as the row: the opened state is 1.
    CHECK(current.startsWith(QStringLiteral("3. Histogram Stretch.")));
    CHECK(current.contains(QStringLiteral("The image is in this state now.")));
    CHECK(current.contains(
        QStringLiteral("Double-click to open Histogram Stretch with the settings of this step.")));
    const QString undone = model.index(3).data(Qt::ToolTipRole).toString();
    CHECK(undone.contains(QStringLiteral("Undone: clicking it redoes the steps up to here.")));
    CHECK(undone.contains(QStringLiteral("In memory: choosing it is immediate.")));
    const QString opened = model.index(0).data(Qt::ToolTipRole).toString();
    CHECK(opened.startsWith(QStringLiteral("The image as it was opened.")));
    CHECK(opened.contains(QStringLiteral("Clicking it undoes the steps after it.")));
    CHECK_FALSE(opened.contains(QStringLiteral("Double-click")));

    // A new step after the undo drops the undone one.
    apply(*session, midtone(0.05));
    CHECK(model.rowCount() == 4);
    CHECK(model.current_row() == 3);
    CHECK_FALSE(model.index(3).data(HistoryModel::undone_role).toBool());

    model.set_session(nullptr);
    CHECK(model.rowCount() == 0);
}

TEST_CASE("history panel: each row's number, and the time of day of its step",
          "[app][history_panel]") {
    // The document's clock gives the times; the moments are local times of a fixed day.
    const auto at = [](int hour, int minute, int second) {
        const QDateTime local(QDate(2026, 12, 9), QTime(hour, minute, second));
        return starbench::StepTime{} + std::chrono::milliseconds(local.toMSecsSinceEpoch());
    };
    auto now = std::make_shared<std::atomic<starbench::StepTime::rep>>(
        at(21, 4, 7).time_since_epoch().count());
    SessionEnvironment environment;
    starbench::app::RenderedDocument opened =
        starbench::app::make_rendered_document(starbench::app::test::linear_image(80, 60, 3));
    opened.document->set_step_clock(
        [now] { return starbench::StepTime{starbench::StepTime::duration{now->load()}}; });
    ImageSession session(QStringLiteral("clock.fits"), std::move(opened), environment.devices,
                         environment.pool, environment.log);
    auto panel = shown_panel(&session);
    const HistoryModel& model = panel->model();
    apply(session, midtone(0.4));
    now->store(at(21, 5, 30).time_since_epoch().count());
    apply(session, midtone(0.3));
    REQUIRE(model.rowCount() == 3);

    // Numbered from 1, the opened state; the opened state is no step and has no time.
    for (int r = 0; r < 3; ++r) {
        CHECK(model.index(r).data(HistoryModel::number_role).toInt() == r + 1);
    }
    CHECK(model.index(0).data(HistoryModel::time_role).toString().isEmpty());
    CHECK(model.index(1).data(HistoryModel::time_role).toString() == QStringLiteral("21:04:07"));
    CHECK(model.index(2).data(HistoryModel::time_role).toString() == QStringLiteral("21:05:30"));
    CHECK(starbench::app::time_of_day_text(at(9, 0, 1)) == QStringLiteral("09:00:01"));
    // The tooltip and the explanation say the number and the time.
    CHECK(model.index(1)
              .data(Qt::ToolTipRole)
              .toString()
              .startsWith(QStringLiteral("2. Histogram Stretch. Made at 21:04:07.")));
    CHECK_FALSE(model.index(0).data(Qt::ToolTipRole).toString().contains(QStringLiteral("Made")));

    // Undo keeps the times; a new step after it has its own.
    QObject owner;
    REQUIRE(session.undo(&owner));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(model.index(2).data(HistoryModel::time_role).toString() == QStringLiteral("21:05:30"));
    now->store(at(22, 0, 0).time_since_epoch().count());
    apply(session, midtone(0.2));
    CHECK(model.index(2).data(HistoryModel::time_role).toString() == QStringLiteral("22:00:00"));

    // The header names the image at its right.
    CHECK(panel->title_label()->text() == QStringLiteral("clock"));
    CHECK(panel->title_label()->alignment().testFlag(Qt::AlignRight));

    // Drawn: the row of a step with its time differs at the right end from the opened state's.
    QListView* list = panel->list();
    const QImage picture = list->viewport()->grab().toImage();
    const QRect opened_row = list->visualRect(model.index(0));
    const QRect step_row = list->visualRect(model.index(1));
    const auto right_end = [&](const QRect& row) {
        return picture.copy(QRect(row.right() - 40, row.top() + 2, 30, row.height() - 4));
    };
    CHECK(right_end(opened_row) != right_end(step_row));
    panel->set_session(nullptr);
}

TEST_CASE("history panel: clicking a row moves the image there in one step",
          "[app][history_panel]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(120, 80, 3, 31);
    auto session = environment.session(image);
    std::vector<std::shared_ptr<const Image>> states{session->image()};
    for (const double value : {0.4, 0.3, 0.2, 0.1, 0.05}) {
        apply(*session, midtone(value));
        states.push_back(session->image());
    }
    auto panel = shown_panel(session.get());
    CHECK(panel->model().current_row() == 5);
    QSignalSpy history(session.get(), &ImageSession::history_changed);
    std::vector<StepResult> results;
    QObject context;
    QObject::connect(session.get(), &ImageSession::step_finished, &context,
                     [&](QObject* owner, const StepResult& result) {
                         CHECK(owner == panel.get());
                         results.push_back(result);
                     });

    // Back four steps by one click: one step of the session, with progress and Cancel.
    click(*panel, 1);
    CHECK(session->busy());
    CHECK(panel->progress_bar()->isVisible());
    CHECK(panel->cancel_button()->isVisible());
    REQUIRE(wait_until([&] { return !session->busy(); }));
    REQUIRE(results.size() == 1);
    CHECK(results.back().kind == StepResult::Kind::moved);
    CHECK(history.count() == 1);
    CHECK(session->document().history_position() == 1);
    CHECK(session->image() == states[1]);
    CHECK_FALSE(panel->progress_bar()->isVisible());
    CHECK(panel->model().current_row() == 1);
    CHECK(panel->model().index(5).data(HistoryModel::undone_role).toBool());

    // Forward to the last state, then to the opened state.
    click(*panel, 5);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->image() == states[5]);
    click(*panel, 0);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->image() == states[0]);
    CHECK(identical(*session->image(), image));
    // The current row does nothing.
    click(*panel, 0);
    CHECK_FALSE(session->busy());
    CHECK(results.size() == 3);

    // While another step runs, a click is refused and the panel says why.
    QObject owner;
    const auto& arcsinh = starbench::app::test::process("arcsinh_stretch");
    auto large = environment.session(starbench::app::test::linear_image(3000, 2000, 3, 32));
    apply(*large, midtone(0.3));
    apply(*large, midtone(0.2));
    panel->set_session(large.get());
    REQUIRE(large->apply(&owner, arcsinh, arcsinh.default_parameters(), cpu()));
    click(*panel, 0);
    CHECK(panel->message_label()->isVisible());
    CHECK(panel->message_label()->text().contains(QStringLiteral("is busy")));
    large->cancel_step();
    REQUIRE(wait_until([&] { return !large->busy(); }));
    CHECK(large->document().history_position() == 2);

    // Cancel in the panel stops its move; the image stays as it was.
    const auto before = large->image();
    TestSettings test(QStringLiteral("panel-cancel"));
    starbench::app::HistoryChoice choice = test.settings.history();
    choice.memory_budget = 1;
    test.settings.set_history(choice);
    test.settings.storage().wait_until_idle();
    click(*panel, 0);
    REQUIRE(large->busy());
    QTest::mouseClick(panel->cancel_button(), Qt::LeftButton);
    REQUIRE(wait_until([&] { return !large->busy(); }));
    CHECK(large->document().history_position() == 2);
    CHECK(large->image() == before);
    CHECK(panel->message_label()->text().contains(QStringLiteral("was cancelled")));
    CHECK(panel->model().current_row() == 2);
}

TEST_CASE("history panel: the arrow keys step back and forward through the states",
          "[app][history_panel]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(120, 80, 3, 31));
    std::vector<std::shared_ptr<const Image>> states{session->image()};
    for (const double value : {0.4, 0.3, 0.2, 0.1}) {
        apply(*session, midtone(value));
        states.push_back(session->image());
    }
    auto panel = shown_panel(session.get());
    QListView* list = panel->list();
    CHECK(list->focusPolicy() == Qt::ClickFocus);
    const auto settled = [&] {
        return wait_until([&] {
            QCoreApplication::processEvents();
            return !session->busy();
        });
    };
    const auto at = [&](std::size_t position) {
        // The move a key asked for while another ran starts from the event loop.
        return wait_until(
            [&] { return !session->busy() && session->document().history_position() == position; });
    };

    // Up is one state back, Down one forward; at either end a key does nothing.
    QTest::keyClick(list, Qt::Key_Up);
    REQUIRE(at(3));
    CHECK(session->image() == states[3]);
    CHECK(panel->model().current_row() == 3);
    QTest::keyClick(list, Qt::Key_Down);
    REQUIRE(at(4));
    QTest::keyClick(list, Qt::Key_Down);
    REQUIRE(settled());
    CHECK(session->document().history_position() == 4);
    QTest::keyClick(list, Qt::Key_Home);
    REQUIRE(at(0));
    CHECK(session->image() == states[0]);
    QTest::keyClick(list, Qt::Key_Up);
    REQUIRE(settled());
    CHECK(session->document().history_position() == 0);
    QTest::keyClick(list, Qt::Key_End);
    REQUIRE(at(4));

    // Keys pressed faster than the image moves add up: three times Up ends three states back,
    // whether or not the first move had ended.
    QTest::keyClick(list, Qt::Key_Up);
    QTest::keyClick(list, Qt::Key_Up);
    QTest::keyClick(list, Qt::Key_Up);
    REQUIRE(at(1));
    CHECK(session->image() == states[1]);
    CHECK(panel->model().current_row() == 1);

    // Other keys and keys with a modifier are not the panel's.
    QTest::keyClick(list, Qt::Key_Up, Qt::ControlModifier);
    QTest::keyClick(list, Qt::Key_A);
    REQUIRE(settled());
    CHECK(session->document().history_position() == 1);
    CHECK(HistoryPanel::hint_text().contains(QStringLiteral("arrow keys")));
}

TEST_CASE("history panel: where the states are kept, and states that cannot be chosen",
          "[app][history_panel]") {
    SECTION("on disk and recomputed") {
        // Room for no image in memory and a folder of the test.
        TestSettings test(QStringLiteral("panel-tiers"));
        starbench::app::HistoryChoice choice = test.settings.history();
        choice.memory_budget = 1;
        test.settings.set_history(choice);
        SessionEnvironment environment;
        auto session = environment.session(starbench::app::test::linear_image(64, 48, 3, 33));
        for (const double value : {0.4, 0.3, 0.2}) {
            apply(*session, midtone(value));
        }
        auto panel = shown_panel(session.get());
        test.settings.storage().wait_until_idle();
        // The storage moved the states after the panel read them; the panel looks again.
        panel->model().refresh_locations();
        const HistoryModel& model = panel->model();
        const auto location = [&](int r) {
            return static_cast<StateLocation>(
                model.index(r).data(HistoryModel::location_role).toInt());
        };
        REQUIRE(location(0) == StateLocation::disk);
        REQUIRE(location(1) == StateLocation::recomputed);
        CHECK(location(3) == StateLocation::memory);
        CHECK(model.index(0).data(HistoryModel::location_word_role).toString() ==
              QStringLiteral("disk"));
        CHECK(model.index(1).data(HistoryModel::location_word_role).toString() ==
              QStringLiteral("recomputed"));
        // The current state shows no word.
        CHECK(model.index(3).data(HistoryModel::location_word_role).toString().isEmpty());
        CHECK(model.index(0)
                  .data(Qt::ToolTipRole)
                  .toString()
                  .contains(QStringLiteral("On disk: choosing it reads 0 MB back.")));
        CHECK(model.index(1)
                  .data(Qt::ToolTipRole)
                  .toString()
                  .contains(QStringLiteral("Recomputed when chosen")));
        CHECK(model.index(0).data(HistoryModel::reachable_role).toBool());

        // The tooltip of the row under the pointer says it.
        const QRect rect = panel->list()->visualRect(model.index(0));
        CHECK(starbench::app::test::tooltip_of(*panel->list()->viewport(), rect.center())
                  .contains(QStringLiteral("On disk")));

        // Choosing the state on disk reads it back.
        click(*panel, 0);
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK(session->document().history_position() == 0);
        // The tooltip of the row follows the move.
        const QString now =
            starbench::app::test::tooltip_of(*panel->list()->viewport(), rect.center());
        CHECK(now.contains(QStringLiteral("The image is in this state now.")));
        CHECK_FALSE(now.contains(QStringLiteral("On disk")));
    }
    SECTION("no longer available") {
        // Without a folder and without room in memory, the opened image is dropped for good.
        TestSettings test(QStringLiteral("panel-gone"), std::optional<QString>());
        starbench::app::HistoryChoice choice = test.settings.history();
        choice.memory_budget = 1;
        test.settings.set_history(choice);
        SessionEnvironment environment;
        auto session = environment.session(starbench::app::test::linear_image(64, 48, 3, 34));
        for (const double value : {0.4, 0.3, 0.2}) {
            apply(*session, midtone(value));
        }
        test.settings.storage().wait_until_idle();
        auto panel = shown_panel(session.get());
        const HistoryModel& model = panel->model();
        REQUIRE(
            static_cast<StateLocation>(model.index(0).data(HistoryModel::location_role).toInt()) ==
            StateLocation::unavailable);
        CHECK_FALSE(model.index(0).data(HistoryModel::reachable_role).toBool());
        CHECK(model.index(0).data(HistoryModel::location_word_role).toString() ==
              QStringLiteral("gone"));
        const QString tip = model.index(0).data(Qt::ToolTipRole).toString();
        CHECK(tip.contains(QStringLiteral("No longer available")));
        CHECK(tip.contains(QStringLiteral("It cannot be chosen.")));

        // A click is refused with the reason, and nothing moves.
        const auto before = session->image();
        click(*panel, 0);
        CHECK_FALSE(session->busy());
        CHECK(session->image() == before);
        CHECK(panel->message_label()->isVisible());
        CHECK(
            panel->message_label()->text().contains(QStringLiteral("cannot be restored any more")));
    }
}

TEST_CASE("history panel: in the main window it follows the active image", "[app][history_panel]") {
    const auto one = save_test_image("app_panel_follow", "one.fits", 3);
    const auto two = one.parent_path() / "two.fits";
    starbench::save_image(starbench::app::test::linear_image(64, 48, 1), two);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panel-follow"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    HistoryPanel& panel = window.history_panel();
    CHECK(panel.isVisible());
    CHECK(panel.expanded());
    // At 1366 × 768 the panel takes a narrow column at the right.
    CHECK(panel.width() >= 200);
    CHECK(panel.width() <= 320);
    // It shares the column with the layers panel above it.
    CHECK(panel.mapTo(&window, QPoint(panel.width(), 0)).x() >= window.width() - 8);

    // Without an image: a plain sentence.
    CHECK(panel.session() == nullptr);
    CHECK(panel.empty_label()->isVisible());
    CHECK(panel.empty_label()->text() == QStringLiteral("The steps of the active image"));
    CHECK_FALSE(panel.list()->isVisible());

    window.open_files({QString::fromStdString(one.string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    ImageWindow* first = window.active_image_window();
    REQUIRE(first != nullptr);
    CHECK(panel.session() == &first->session());
    CHECK(panel.list()->isVisible());
    CHECK(panel.title_label()->text() == QStringLiteral("one"));
    apply(first->session(), midtone(0.3));
    CHECK(panel.model().rowCount() == 2);

    window.open_files({QString::fromStdString(two.string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    ImageWindow* second = window.active_image_window();
    REQUIRE(second != first);
    CHECK(panel.session() == &second->session());
    CHECK(panel.model().rowCount() == 1);
    window.activate(first);
    CHECK(panel.session() == &first->session());
    CHECK(panel.model().rowCount() == 2);

    // The View menu hides the panel and shows it again, also by its shortcut.
    auto* action = window.findChild<QAction*>(QStringLiteral("show_history"));
    REQUIRE(action != nullptr);
    starbench::app::PanelDock& dock = *window.arrangement().dock(QStringLiteral("history_dock"));
    CHECK(action->text() == QStringLiteral("&History"));
    CHECK(action->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H));
    CHECK(action->isChecked());
    action->trigger();
    CHECK(dock.isHidden());
    CHECK_FALSE(panel.isVisible());
    action->trigger();
    CHECK_FALSE(dock.isHidden());
    CHECK(panel.expanded());
    QApplication::processEvents();
    CHECK(panel.width() >= 200);
    // The panel's own header folds it to a strip at the right, and the menu follows.
    panel.set_expanded(false);
    CHECK_FALSE(action->isChecked());
    QApplication::processEvents();
    CHECK(dock.width() == dock.strip_width());
    CHECK_FALSE(panel.list()->isVisible());
    panel.set_expanded(true);
    CHECK(action->isChecked());
    QApplication::processEvents();
    CHECK(panel.width() >= 200);

    // Closing the images: the panel follows, and finally says that none is open.
    const QPointer<ImageWindow> first_open(first);
    window.close_image_window(first);
    REQUIRE(wait_until([&] { return first_open.isNull(); }));
    REQUIRE(wait_until([&] { return panel.session() == &second->session(); }));
    const QPointer<ImageWindow> second_open(second);
    window.close_image_window(second);
    REQUIRE(wait_until([&] { return second_open.isNull(); }));
    REQUIRE(wait_until([&] { return panel.session() == nullptr; }));
    CHECK(panel.empty_label()->isVisible());
}

TEST_CASE("history panel: a process step opens again with its parameters", "[app][history_panel]") {
    const auto file = save_test_image("app_panel_reopen", "one.fits", 3);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panel-reopen"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.open_files({QString::fromStdString(file.string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    ImageSession& session = window.active_image_window()->session();
    ParameterSet first = midtone(0.123);
    first.set("black_point", 0.0015);
    apply(session, first);
    ParameterSet second = midtone(0.4);
    second.set("white_point", 0.9);
    apply(session, second);
    HistoryPanel& panel = window.history_panel();
    REQUIRE(panel.model().rowCount() == 3);

    // A double click on the first step: a process window with its settings. The click before it
    // moves the image to that state.
    const auto windows_before = window.process_windows().size();
    QListView* list = panel.list();
    const QRect rect = list->visualRect(panel.model().index(1));
    // As a mouse sends it: a click, then the second press as a double click, and its release.
    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
    QTest::mouseDClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
    QTest::mouseRelease(list->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
    // The second release is no click: the first click's move is the only one.
    CHECK(session.busy());
    REQUIRE(window.process_windows().size() == windows_before + 1);
    ProcessWindow* reopened = window.process_windows().back();
    CHECK(&reopened->process() == &starbench::app::test::process("midtone_stretch"));
    CHECK(reopened->form().parameters().values().size() == first.values().size());
    for (const auto& parameter : first.declaration().parameters) {
        INFO("parameter " << parameter.identifier);
        CHECK(reopened->form().parameters().value(parameter.identifier) ==
              first.value(parameter.identifier));
    }
    // Its settings are all at hand: Fine tuning stays folded, since the folded ones are at their
    // defaults.
    CHECK(reopened->form().section_folded(QStringLiteral("Fine tuning")));
    CHECK(reopened->target() == &session);
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().history_position() == 1);

    // The second step changed a folded setting: Fine tuning opens with it.
    panel.open_step(2);
    ProcessWindow* other = window.process_windows().back();
    REQUIRE(other != reopened);
    CHECK(other->form().parameters().real("white_point") == 0.9);
    CHECK_FALSE(other->form().section_folded(QStringLiteral("Fine tuning")));
    // Applying it again makes a new step with those settings.
    other->apply();
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(session.document().history_position() == 2);
    CHECK(session.document().history()[1].process->parameter_set(
              starbench::app::test::process("midtone_stretch")) == second);

    // The opened state has no process: nothing opens.
    const auto count = window.process_windows().size();
    panel.open_step(0);
    CHECK(window.process_windows().size() == count);
}

TEST_CASE("history panel: hundreds of steps stay fast", "[app][history_panel]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(24, 16, 1, 35);
    auto session = environment.session(image);
    constexpr int steps = 400;
    for (int step = 0; step < steps; ++step) {
        apply(*session, midtone(step % 2 == 0 ? 0.45 : 0.55));
    }
    auto panel = shown_panel(session.get());
    REQUIRE(panel->model().rowCount() == steps + 1);
    // The current state, at the bottom, is in view.
    CHECK(panel->list()->viewport()->rect().intersects(
        panel->list()->visualRect(panel->model().index(steps))));

    using Clock = std::chrono::steady_clock;
    auto start = Clock::now();
    panel->model().refresh();
    panel->list()->viewport()->repaint();
    const double refresh_ms =
        std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    start = Clock::now();
    panel->model().refresh_locations();
    const double locations_ms =
        std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    INFO("refresh " << refresh_ms << " ms, locations " << locations_ms << " ms");
    CHECK(refresh_ms < 100.0);
    CHECK(locations_ms < 50.0);

    // A jump over all steps at once.
    click(*panel, 0);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().history_position() == 0);
    CHECK(identical(*session->image(), image));
    click(*panel, steps);
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().history_position() == steps);
}

TEST_CASE("history panel: steps reopen exactly, are kept as icons and show their texts",
          "[app][history_panel]") {
    const auto file = save_test_image("app_panel_exact", "one.fits", 3);
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panel-exact"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.open_files({QString::fromStdString(file.string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    ImageSession& session = window.active_image_window()->session();

    // Values with more digits than the fields show, points between the steps of the fields, and
    // a long expression over several lines with carriage returns and a "<".
    const starbench::Process& stretch = starbench::app::test::process("midtone_stretch");
    const starbench::Process& curves = starbench::app::test::process("curves");
    const starbench::Process& pixel_math = starbench::app::test::process("pixel_math");
    ParameterSet first = midtone(0.123456789);
    first.set("black_point", 0.00123456789);
    ParameterSet second = curves.default_parameters();
    second.set("points",
               starbench::PointList{
                   {0.0, 0.0}, {0.123456789, 0.2345678912}, {0.87654321, 0.9}, {1.0, 1.0}});
    ParameterSet third = pixel_math.default_parameters();
    const std::string expression = "if(v < 0.5,\r\n   mix(v, sqrt(v), 0.25),\r\n   v)"
                                   " * 1.0123456789 - 0.000123456789 + 0 * mean(v)";
    third.set("expression", expression);
    const std::vector<std::pair<const starbench::Process*, ParameterSet>> steps{
        {&stretch, first}, {&curves, second}, {&pixel_math, third}};
    std::vector<std::shared_ptr<const Image>> images{session.image()};
    QObject owner;
    for (const auto& [process, parameters] : steps) {
        REQUIRE(session.apply(&owner, *process, parameters, cpu()));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        images.push_back(session.image());
    }
    HistoryPanel& panel = window.history_panel();
    REQUIRE(panel.model().rowCount() == 4);

    // The expression follows the description on one line; the row shortens it to its width,
    // the tooltip gives it whole, as plain text.
    const QModelIndex last = panel.model().index(3);
    const QString row_text = last.data(Qt::DisplayRole).toString();
    CHECK(row_text ==
          QStringLiteral("Pixel Math: ") + QString::fromStdString(expression).simplified());
    CHECK(panel.list()->textElideMode() == Qt::ElideRight);
    CHECK(panel.list()->fontMetrics().horizontalAdvance(row_text) >
          panel.list()->viewport()->width());
    CHECK(last.data(Qt::ToolTipRole).toString().contains(row_text));
    CHECK(starbench::app::test::tooltip_of(*panel.list()->viewport(),
                                           panel.list()->visualRect(last).center())
              .contains(row_text));
    // Steps without texts keep their short description.
    CHECK(panel.model().index(1).data(Qt::DisplayRole).toString() ==
          QStringLiteral("Histogram Stretch"));

    // "Keep as Icon" in the context menu of a step keeps its process with its exact parameters.
    const std::size_t icons_before = window.process_icons().icons().size();
    bool kept = false;
    QTimer::singleShot(0, &window, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        REQUIRE(menu != nullptr);
        auto* keep = menu->findChild<QAction*>(QStringLiteral("history_keep_as_icon"));
        REQUIRE(keep != nullptr);
        CHECK(keep->text() == QStringLiteral("Keep as Icon"));
        CHECK(keep->isEnabled());
        keep->trigger();
        kept = true;
        menu->close();
    });
    emit panel.list()->customContextMenuRequested(panel.list()->visualRect(last).center());
    REQUIRE(kept);
    REQUIRE(window.process_icons().icons().size() == icons_before + 1);
    const auto& entry = window.process_icons().icons().entries().back();
    CHECK(entry.icon.process == &pixel_math);
    CHECK(entry.icon.parameters == third);
    CHECK(entry.icon.parameters.text("expression") == expression);
    panel.keep_step(2);
    REQUIRE(window.process_icons().icons().size() == icons_before + 2);
    CHECK(window.process_icons().icons().entries().back().icon.parameters == second);
    // The opened state has no process: nothing is kept.
    panel.keep_step(0);
    CHECK(window.process_icons().icons().size() == icons_before + 2);

    // Each step, opened again from the state before it and applied, repeats itself bit for bit:
    // the same parameters and the same image. From the last step back, since applying drops the
    // steps after it.
    for (int row = 3; row >= 1; --row) {
        INFO("step " << row);
        const auto& [process, parameters] = steps[static_cast<std::size_t>(row) - 1];
        click(panel, row - 1);
        REQUIRE(wait_until([&] { return !session.busy(); }));
        REQUIRE(session.document().history_position() == static_cast<std::size_t>(row) - 1);
        panel.open_step(row);
        ProcessWindow* reopened = window.process_windows().back();
        REQUIRE(&reopened->process() == process);
        CHECK(reopened->form().parameters() == parameters);
        REQUIRE(reopened->apply_button()->isEnabled());
        reopened->apply();
        REQUIRE(wait_until([&] { return !session.busy(); }));
        REQUIRE(session.document().history_position() == static_cast<std::size_t>(row));
        const auto& step = session.document().history()[static_cast<std::size_t>(row) - 1];
        REQUIRE(step.process);
        CHECK(step.process->parameter_set(*process) == parameters);
        CHECK(identical(*session.image(), *images[static_cast<std::size_t>(row)]));
    }
}
