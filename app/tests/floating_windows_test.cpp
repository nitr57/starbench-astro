// SPDX-License-Identifier: GPL-3.0-or-later

// The frames of process windows and the other tool windows (floating_process_window.h): over the
// workspace the workspace holds a tool window, and it stacks with the image windows by
// activation (an image clicked comes in front of it, the tool window clicked or called again
// comes back); beside the main window it floats as a tool window of the main window, with the
// main window as its transient parent. Moved by its bar out of the workspace it floats, let go
// within the workspace it is held, keeping its place, size and contents. Its button, a double
// click on its bar, its menu and the key minimise it onto the workspace, where a minimised window
// holds it, and every way of restoring that window brings it back at the frame it had, in the
// state that frame means, keeping its parameters, target, preview and sections. A tool window
// applies to the active image and follows it without changing it, also while it is the active
// window of the workspace; the main window's shortcuts work while it is active, it closes with
// the main window and with File › Close, floating hides while the main window is minimised,
// follows its contents in height within its room (the workspace or the screen), lies where the
// pointer puts it without snapping to anything, takes dropped process icons, and opens again
// where it was after a restart, in the state that place
// means, brought onto a screen when that place is on none any more. A maximised image stays
// maximised, minimised windows stay in front, and next and previous image pass tool windows
// over. The offscreen platform has no system that stacks windows: that floating windows stay
// above the main window is the system's part and is tried by hand.

#include "app_test_support.h"
#include "calibration_window.h"
#include "curve_editor.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "match_panel.h"
#include "mcp_workspace.h"
#include "minimised_windows.h"
#include "parameter_form.h"
#include "pipeline_window.h"
#include "process_icon_handle.h"
#include "process_window.h"
#include "process_window_places.h"
#include "steady_text.h"
#include "stretch_editor.h"
#include "test_support.h"
#include "window_snap.h"

#include <starbench/field_matching.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAction>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTableWidget>
#include <QTest>
#include <QThreadPool>
#include <QTranslator>
#include <QWindow>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>

using starbench::app::FloatingProcessWindow;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::MainWindowWorkspace;
using starbench::app::ProcessWindow;
using starbench::app::ProcessWindowPlaces;
using starbench::app::WindowSnap;
using starbench::app::test::fitted_height;
using starbench::app::test::process;
using starbench::app::test::ScreenRoom;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()),
                             static_cast<qsizetype>(text.size()));
}

/// Lets the workspace and the queued work of the windows happen.
void settle() {
    for (int i = 0; i < 4; ++i) {
        QApplication::processEvents();
    }
}

/// The room of a screen of 1920 by 1080 pixels, on which the main window of 1366 by 768 lies.
const QRect screen_room(0, 0, 1920, 1080);

/// A main window of 1366 by 768 on a screen of 1920 by 1080 (ScreenRoom) with settings of its
/// own, and a directory for its images.
struct Fixture {
    explicit Fixture(const char* name, QRect room = screen_room)
        : directory(starbench::test::fresh_directory(std::string("app_floating_") + name)),
          settings(QStringLiteral("floating-") + QString::fromLatin1(name)), screen(room) {
        start();
    }

    void start() {
        window = std::make_unique<MainWindow>(pool, settings.settings);
        window->set_confirm_discard(false);
        window->resize(1366, 768);
        window->move(0, 0);
        window->show();
        REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    }

    /// Closes the main window as the user does when ending the program, and starts it again.
    void restart() {
        window->close();
        settle();
        window.reset();
        settle();
        start();
    }

    ImageWindow& open(const std::string& file, unsigned seed = 1) {
        const auto path = directory / file;
        starbench::save_image(starbench::app::test::linear_image(120, 80, 3, seed), path);
        window->open_files({text_of(path)});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        ImageWindow* opened = window->active_image_window();
        REQUIRE(opened != nullptr);
        settle();
        return *opened;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    ScreenRoom screen;
    std::unique_ptr<MainWindow> window;
};

void send_mouse(QWidget& widget, QEvent::Type type, QPoint at, Qt::MouseButton button,
                Qt::MouseButtons held, std::optional<QPoint> global = std::nullopt,
                Qt::KeyboardModifiers keys = Qt::NoModifier) {
    QMouseEvent event(type, QPointF(at), QPointF(global.value_or(widget.mapToGlobal(at))), button,
                      held, keys);
    QApplication::sendEvent(&widget, &event);
}

void click(QWidget& widget, QPoint at) {
    send_mouse(widget, QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
    send_mouse(widget, QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
}

/// The frame of a tool window, held or floating; fails the test while it is minimised.
FloatingProcessWindow& floating_of(MainWindow& window, const QWidget* contents) {
    FloatingProcessWindow* floating = window.floating_window_of(contents);
    REQUIRE(floating != nullptr);
    return *floating;
}

/// The visible workspace on the desktop.
QRect workspace_on_desktop(const MainWindow& window) {
    const QWidget* viewport = window.workspace().viewport();
    return {viewport->mapToGlobal(QPoint(0, 0)), viewport->size()};
}

/// A corner beside the main window of the fixture, on the screen of the tests.
const QPoint beside(1400, 100);

/// Lets the frame float with its corner at the point of the desktop.
void float_at(FloatingProcessWindow& frame, QPoint corner) {
    frame.float_free();
    frame.move_frame(corner);
    settle();
    REQUIRE_FALSE(frame.held());
}

/// The minimised window of the workspace that holds a process window; fails the test while it
/// floats.
QMdiSubWindow& minimised_of(MainWindow& window, const QWidget* contents) {
    QMdiSubWindow* sub = window.sub_window_of(contents);
    REQUIRE(sub != nullptr);
    return *sub;
}

/// Drags a floating window by its bar so that its corner would come to the point of the desktop,
/// with the keys held.
void drag_bar(FloatingProcessWindow& floating, QPoint corner,
              Qt::KeyboardModifiers keys = Qt::NoModifier) {
    QWidget& bar = floating.bar();
    const QPoint handle = floating.bar_part(QStyle::SC_TitleBarLabel).center();
    const QPoint taken = bar.mapToGlobal(handle);
    const QPoint offset = taken - floating.frame().topLeft();
    send_mouse(bar, QEvent::MouseButtonPress, handle, Qt::LeftButton, Qt::LeftButton, taken, keys);
    const QPoint to = corner + offset;
    send_mouse(bar, QEvent::MouseMove, bar.mapFromGlobal(to), Qt::NoButton, Qt::LeftButton, to,
               keys);
    send_mouse(bar, QEvent::MouseButtonRelease, bar.mapFromGlobal(to), Qt::LeftButton, Qt::NoButton,
               to, keys);
}

bool on_a_screen(const QRect& frame) {
    for (const QScreen* screen : QGuiApplication::screens()) {
        if (FloatingProcessWindow::available_room(frame, screen).contains(frame)) {
            return true;
        }
    }
    return false;
}

/// The index of the window in the workspace's stacking order, from the back.
qsizetype stacked_at(const QMdiArea& workspace, const QMdiSubWindow* sub) {
    return workspace.subWindowList(QMdiArea::StackingOrder).indexOf(sub);
}

} // namespace

TEST_CASE("floating windows: a tool window opens held by the workspace over it, and floats as a "
          "tool window beside the main window",
          "[app][floating][held]") {
    Fixture fixture("opens");
    MainWindow& window = *fixture.window;
    QMdiArea& workspace = window.workspace();
    ImageWindow& image = fixture.open("image.fits");
    QMdiSubWindow* image_sub = window.sub_window_of(&image);
    REQUIRE(image_sub != nullptr);
    ProcessWindow* stretch = window.open_process_window(process("generalised_hyperbolic_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);

    // At the top right of the workspace, within it: a window of the workspace without a frame
    // of its own, drawing its own bar, never maximised.
    const QRect area = workspace_on_desktop(window);
    CHECK(floating.held());
    CHECK(floating.isVisible());
    CHECK_FALSE(floating.isWindow());
    QMdiSubWindow* holder = floating.holder();
    REQUIRE(holder != nullptr);
    CHECK(holder->widget() == &floating);
    CHECK(workspace.subWindowList().contains(holder));
    CHECK(holder->windowFlags().testFlag(Qt::FramelessWindowHint));
    CHECK_FALSE(holder->isMaximized());
    CHECK(floating.frame().right() == area.right() - 8);
    CHECK(floating.frame().top() == area.top() + 8);
    CHECK(area.contains(floating.frame()));
    CHECK(floating.room() == area);
    // No minimised window, and not an image.
    CHECK(window.sub_window_of(stretch) == nullptr);
    CHECK(window.image_windows() == std::vector<ImageWindow*>{&image});
    CHECK(floating.windowTitle() == stretch->windowTitle());
    CHECK(window.process_windows() == std::vector<ProcessWindow*>{stretch});
    // The active window of the workspace, in front of the image; the active image stays the
    // active image.
    CHECK(wait_until([&] { return floating.active(); }));
    CHECK(workspace.activeSubWindow() == holder);
    CHECK(stacked_at(workspace, holder) > stacked_at(workspace, image_sub));
    CHECK(window.active_image_window() == &image);
    CHECK(stretch->target() == &image.session());
    CHECK(window.current_process_window() == stretch);
    // Its bar: the title, a minimise button and a close button, no maximise button.
    CHECK(floating.bar_part(QStyle::SC_TitleBarMinButton).isValid());
    CHECK(floating.bar_part(QStyle::SC_TitleBarCloseButton).isValid());
    CHECK(floating.bar_part(QStyle::SC_TitleBarMaxButton).isNull());

    // A second window of the same kind lies beside the first, not on it.
    ProcessWindow* second = window.open_process_window(process("generalised_hyperbolic_stretch"));
    settle();
    CHECK(floating_of(window, second).frame().topLeft() != floating.frame().topLeft());

    // Beside the main window it floats: a window of its own whose transient parent is the main
    // window: the system keeps it above the main window, gives it no entry in the task bar and
    // closes it with the program. The workspace's window that held it is gone.
    const QPointer<QMdiSubWindow> gone(holder);
    float_at(floating, beside);
    CHECK(wait_until([&] { return gone.isNull(); }));
    CHECK(floating.holder() == nullptr);
    CHECK(floating.isWindow());
    CHECK(floating.isVisible());
    CHECK(floating.parentWidget() == &window);
    CHECK(floating.windowType() == Qt::Tool);
    CHECK(floating.windowFlags().testFlag(Qt::FramelessWindowHint));
    CHECK_FALSE(floating.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
    REQUIRE(floating.windowHandle() != nullptr);
    CHECK(floating.windowHandle()->transientParent() == window.windowHandle());
    for (const QMdiSubWindow* sub : workspace.subWindowList()) {
        CHECK(sub->widget() != &floating);
        CHECK(sub->widget() != stretch);
    }
    CHECK(floating.frame().topLeft() == beside);
    CHECK(floating.room() == FloatingProcessWindow::available_room(floating.frame(), nullptr));
    CHECK(on_a_screen(floating.frame()));
    CHECK(window.floating_window_of(stretch) == &floating);
    CHECK(window.active_image_window() == &image);
}

TEST_CASE("floating windows: minimised onto the workspace and back where it was, in its state",
          "[app][floating][minimised][held]") {
    Fixture fixture("minimise");
    MainWindow& window = *fixture.window;
    QMdiArea& workspace = window.workspace();
    ImageWindow& image = fixture.open("image.fits");
    ImageSession& session = image.session();
    QMdiSubWindow* image_sub = window.sub_window_of(&image);
    REQUIRE(image_sub != nullptr);
    ProcessWindow* stretch = window.open_process_window(process("generalised_hyperbolic_stretch"));
    settle();
    REQUIRE(stretch->target() == &session);
    const QStringList sections = stretch->form().sections();
    REQUIRE_FALSE(sections.isEmpty());
    const QString section = sections.front();
    const bool folded = !stretch->form().section_folded(section);
    stretch->form().fold_section(section, folded);
    starbench::ParameterSet parameters = stretch->form().parameters();
    stretch->set_preview(true);
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    const auto kept = [&] {
        CHECK(stretch->form().parameters() == parameters);
        CHECK(stretch->target() == &session);
        CHECK(stretch->preview_on());
        CHECK(session.preview_owner() == stretch);
        CHECK(stretch->form().section_folded(section) == folded);
        CHECK(window.process_windows() == std::vector<ProcessWindow*>{stretch});
        CHECK(window.active_image_window() == &image);
    };
    // Minimised: off the screen, its bar on the workspace in front of the image, which stays the
    // active image and the active window of the workspace.
    const auto minimised = [&] {
        settle();
        CHECK(window.floating_window_of(stretch) == nullptr);
        QMdiSubWindow& sub = minimised_of(window, stretch);
        CHECK(sub.isMinimized());
        CHECK(sub.isVisible());
        CHECK_FALSE(stretch->isVisible());
        CHECK(stacked_at(workspace, &sub) > stacked_at(workspace, image_sub));
        CHECK(workspace.activeSubWindow() == image_sub);
        CHECK_FALSE(sub.windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
        kept();
        return &sub;
    };
    // Back at the frame it had, held by the workspace or floating as it was, as the active
    // window, and no minimised window left in the workspace.
    bool held = true;
    const auto floating_again = [&](const QRect& frame) {
        REQUIRE(wait_until([&] { return window.floating_window_of(stretch) != nullptr; }));
        settle();
        FloatingProcessWindow& floating = floating_of(window, stretch);
        CHECK(floating.frame() == frame);
        CHECK(floating.held() == held);
        CHECK(floating.isVisible());
        CHECK(stretch->isVisible());
        CHECK(window.sub_window_of(stretch) == nullptr);
        CHECK(wait_until([&] { return floating.active(); }));
        if (held) {
            CHECK(workspace.activeSubWindow() == floating.holder());
        }
        kept();
        return &floating;
    };

    // The button of its bar, held by the workspace.
    FloatingProcessWindow* floating = &floating_of(window, stretch);
    REQUIRE(floating->held());
    floating->move_frame(floating->frame().topLeft() + QPoint(-120, 40));
    settle();
    QRect frame = floating->frame();
    QPointer<QMdiSubWindow> holder(floating->holder());
    QPointer<FloatingProcessWindow> gone(floating);
    click(floating->bar(), floating->bar_part(QStyle::SC_TitleBarMinButton).center());
    QMdiSubWindow* sub = minimised();
    CHECK(gone.isNull());
    CHECK(holder.isNull());
    // A double click on the minimised window restores it.
    const int bar = sub->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, sub);
    QTest::mouseDClick(sub, Qt::LeftButton, Qt::NoModifier, QPoint(sub->width() / 3, bar / 2));
    floating = floating_again(frame);

    // A double click on the bar of the floating window.
    QTest::mouseDClick(&floating->bar(), Qt::LeftButton, Qt::NoModifier,
                       floating->bar_part(QStyle::SC_TitleBarLabel).center());
    sub = minimised();
    // The restore button, and the entry of the window's menu, show it normal again.
    sub->showNormal();
    floating = floating_again(frame);

    // The entry of the bar's menu.
    emit floating->minimise_requested();
    sub = minimised();
    QAction* restore = nullptr;
    for (QAction* action : sub->systemMenu()->actions()) {
        if (action->text().remove(QLatin1Char('&')).startsWith(QStringLiteral("Restore"))) {
            restore = action;
        }
    }
    REQUIRE(restore != nullptr);
    restore->trigger();
    floating = floating_again(frame);

    // The key, while the window is active, and again while its minimised window is the active
    // window of the workspace.
    QAction* key = window.minimise_action();
    CHECK(key->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_M));
    REQUIRE(wait_until([&] { return floating->active(); }));
    CHECK(window.current_process_window() == stretch);
    CHECK(key->isEnabled());
    CHECK(key->text() == QStringLiteral("Mi&nimise Process Window"));
    QTest::keyClick(stretch->apply_button(), Qt::Key_M, Qt::ControlModifier);
    sub = minimised();
    workspace.setActiveSubWindow(sub);
    settle();
    CHECK(window.current_process_window() == stretch);
    CHECK(key->text() == QStringLiteral("Restore &Process Window"));
    key->trigger();
    floating = floating_again(frame);

    // A window whose bar floats over the workspace is minimised where its bar was, also after
    // the user moved its minimised window elsewhere.
    emit floating->minimise_requested();
    sub = minimised();
    settle();
    const QPoint at_bar = sub->pos();
    const QPoint place = at_bar + QPoint(40, 30);
    window.minimised_windows().move_to(*sub, place);
    CHECK(sub->pos() == place);
    sub->showNormal();
    floating = floating_again(frame);
    emit floating->minimise_requested();
    sub = minimised();
    CHECK(wait_until([&] { return sub->pos() == at_bar; }));

    // Floating beside the main window, it is minimised at the bottom of the workspace and floats
    // again where it was, in every way of restoring it.
    sub->showNormal();
    floating = floating_again(frame);
    float_at(*floating, beside);
    held = false;
    frame = floating->frame();
    click(floating->bar(), floating->bar_part(QStyle::SC_TitleBarMinButton).center());
    sub = minimised();
    QTest::mouseDClick(sub, Qt::LeftButton, Qt::NoModifier, QPoint(sub->width() / 3, bar / 2));
    floating = floating_again(frame);
    REQUIRE(wait_until([&] { return floating->active(); }));
    QTest::keyClick(stretch->apply_button(), Qt::Key_M, Qt::ControlModifier);
    sub = minimised();
    workspace.setActiveSubWindow(sub);
    settle();
    key->trigger();
    floating_again(frame);
}

TEST_CASE("floating windows: apply to the active image and follow it without changing it",
          "[app][floating][held]") {
    // Held by the workspace, where it is the workspace's active window, and floating.
    const bool held = GENERATE(true, false);
    CAPTURE(held);
    Fixture fixture("target");
    MainWindow& window = *fixture.window;
    QMdiArea& workspace = window.workspace();
    ImageWindow& first = fixture.open("first.fits", 1);
    ImageWindow& second = fixture.open("second.fits", 2);
    REQUIRE(window.active_image_window() == &second);
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);
    REQUIRE(floating.held());
    if (!held) {
        float_at(floating, beside);
    }
    CHECK(stretch->target() == &second.session());

    // Active, it leaves the active image as it is: what the status bar, the menus, undo and
    // redo and the other tool windows speak of.
    floating.activate();
    REQUIRE(wait_until([&] { return floating.active(); }));
    settle();
    if (held) {
        CHECK(workspace.activeSubWindow() == floating.holder());
    }
    CHECK(window.active_image_window() == &second);
    CHECK(stretch->target() == &second.session());
    CHECK(window.duplicate_action()->isEnabled());
    CHECK(window.current_process_window() == stretch);
    MainWindowWorkspace mcp(window, fixture.pool);
    const auto images = mcp.images();
    REQUIRE(images.size() == 2);
    for (const auto& listed : images) {
        CHECK(listed.active == (listed.session == &second.session()));
    }

    // Applied to the active image; undo and redo work from the keyboard while the floating
    // window is active, and the menus act on the active image.
    stretch->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.1);
    const auto steps = second.session().document().history_position();
    stretch->apply_button()->click();
    REQUIRE(wait_until([&] { return !second.session().busy(); }));
    CHECK(second.session().document().history_position() == steps + 1);
    CHECK(first.session().document().history_position() == 0);
    REQUIRE(floating.active());
    CHECK(window.undo_action()->isEnabled());
    QTest::keyClick(stretch->apply_button(), Qt::Key_Z, Qt::ControlModifier);
    REQUIRE(wait_until([&] { return !second.session().busy(); }));
    CHECK(second.session().document().history_position() == steps);
    QTest::keyClick(stretch->apply_button(), Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    REQUIRE(wait_until([&] { return !second.session().busy(); }));
    CHECK(second.session().document().history_position() == steps + 1);
    // Another shortcut of the main window's menus: the history panel hides and shows again.
    QAction* history = window.findChild<QAction*>(QStringLiteral("show_history"));
    REQUIRE(history != nullptr);
    const bool shown = history->isChecked();
    QTest::keyClick(stretch->apply_button(), Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(history->isChecked() != shown);
    QTest::keyClick(stretch->apply_button(), Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(history->isChecked() == shown);

    // Another image activated: the tool window follows it, and applies to it. Clicking back
    // into the tool window keeps that image the active one.
    window.activate(&first);
    settle();
    CHECK(stretch->target() == &first.session());
    if (held) {
        CHECK_FALSE(floating.active());
    }
    floating.activate();
    REQUIRE(wait_until([&] { return floating.active(); }));
    settle();
    CHECK(window.active_image_window() == &first);
    stretch->apply_button()->click();
    REQUIRE(wait_until([&] { return !first.session().busy(); }));
    CHECK(first.session().document().history_position() == 1);
    CHECK(second.session().document().history_position() == steps + 1);
}

TEST_CASE("floating windows: File › Close All Process Windows closes floating, held and "
          "minimised ones and leaves the images",
          "[app][floating]") {
    Fixture fixture("close_all");
    MainWindow& window = *fixture.window;
    fixture.open("image.fits");
    ProcessWindow* blur = window.open_process_window(process("gaussian_blur"));
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    ProcessWindow* curves = window.open_process_window(process("curves"));
    settle();
    const QPointer<FloatingProcessWindow> first = window.floating_window_of(blur);
    const QPointer<FloatingProcessWindow> second = window.floating_window_of(stretch);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    float_at(*first, beside);
    REQUIRE(second->held());
    window.minimise_process_window(curves);
    settle();
    REQUIRE(window.process_windows().size() == 3);

    auto* close_processes = window.findChild<QAction*>(QStringLiteral("close_all_process_windows"));
    REQUIRE(close_processes != nullptr);
    close_processes->trigger();
    REQUIRE(wait_until([&] { return window.process_windows().empty(); }));
    CHECK(first.isNull());
    CHECK(second.isNull());
    CHECK(window.image_windows().size() == 1);

    // Close All Images: every image, the question asked once (confirmation is off here).
    fixture.open("second.fits");
    REQUIRE(window.image_windows().size() == 2);
    window.open_process_window(process("curves"));
    settle();
    auto* close_images = window.findChild<QAction*>(QStringLiteral("close_all_images"));
    REQUIRE(close_images != nullptr);
    close_images->trigger();
    REQUIRE(wait_until([&] { return window.image_windows().empty(); }));
    CHECK(window.process_windows().size() == 1);
}

TEST_CASE("floating windows: closed with the main window, by File › Close, and hidden while it "
          "is minimised",
          "[app][floating]") {
    Fixture fixture("close");
    MainWindow& window = *fixture.window;
    fixture.open("image.fits");
    ProcessWindow* blur = window.open_process_window(process("gaussian_blur"));
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    ProcessWindow* curves = window.open_process_window(process("curves"));
    settle();
    // The first floats beside the main window, the second is held by the workspace.
    QPointer<FloatingProcessWindow> first = window.floating_window_of(blur);
    QPointer<FloatingProcessWindow> second = window.floating_window_of(stretch);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    float_at(*first, beside);
    REQUIRE(second->held());
    const QPointer<QMdiSubWindow> holder(second->holder());
    // Listed in the order they were opened, also minimised.
    window.minimise_process_window(curves);
    settle();
    CHECK(window.process_windows() == std::vector<ProcessWindow*>{blur, stretch, curves});

    // Minimised: they go with the main window, and come back with it; the held one is part of
    // the main window.
    window.showMinimized();
    settle();
    CHECK_FALSE(first->isVisible());
    CHECK(second->held());
    window.showNormal();
    settle();
    CHECK(first->isVisible());
    CHECK(second->isVisible());
    CHECK(second->held());

    // File › Close closes the active tool window, held or floating, and the workspace's window
    // that held it.
    auto* close = window.findChild<QAction*>(QStringLiteral("close_window"));
    REQUIRE(close != nullptr);
    second->activate();
    REQUIRE(wait_until([&] { return second->active(); }));
    CHECK(close->isEnabled());
    close->trigger();
    REQUIRE(wait_until([&] { return second.isNull() && holder.isNull(); }));
    CHECK(window.process_windows() == std::vector<ProcessWindow*>{blur, curves});
    first->activate();
    REQUIRE(wait_until([&] { return first->active(); }));
    close->trigger();
    REQUIRE(wait_until([&] { return first.isNull(); }));
    CHECK(window.process_windows() == std::vector<ProcessWindow*>{curves});
    ProcessWindow* again = window.open_process_window(process("gaussian_blur"));
    settle();
    first = window.floating_window_of(again);
    REQUIRE(first != nullptr);

    // Closing the main window closes the floating ones and the minimised ones.
    const QPointer<ProcessWindow> minimised(curves);
    window.close();
    REQUIRE(wait_until([&] { return first.isNull() && minimised.isNull(); }));
}

TEST_CASE("floating windows: size rules", "[app][floating]") {
    Fixture fixture("size");
    MainWindow& window = *fixture.window;
    fixture.open("image.fits");

    // Of the size of its contents: a fixed size, no maximise button, and a height that follows
    // the sections folded and unfolded. The window chosen has room to grow on the workspace.
    const starbench::Process* sized = nullptr;
    QString group;
    for (const starbench::Process* candidate : starbench::all_processes()) {
        ProcessWindow* opened = window.open_process_window(*candidate);
        settle();
        const QStringList sections = opened->form().sections();
        const FloatingProcessWindow& shown = floating_of(window, opened);
        const bool fits = !opened->resizable() && !sections.isEmpty() &&
                          shown.height() < shown.room().height() * 3 / 4;
        if (fits) {
            sized = candidate;
            group = sections.back();
        }
        floating_of(window, opened).close();
        settle();
        if (fits) {
            break;
        }
    }
    REQUIRE(sized != nullptr);
    INFO("process " << sized->declaration().identifier);
    ProcessWindow* fixed = window.open_process_window(*sized);
    settle();
    FloatingProcessWindow& floating = floating_of(window, fixed);
    settle();
    CHECK(floating.minimumSize() == floating.maximumSize());
    CHECK(floating.size() == floating.minimumSize());
    CHECK_FALSE(floating.windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
    CHECK(floating.bar_part(QStyle::SC_TitleBarMaxButton).isNull());
    CHECK(floating.bar_part(QStyle::SC_TitleBarMinButton).isValid());
    CHECK(floating.bar_part(QStyle::SC_TitleBarCloseButton).isValid());
    // Held by the workspace, it has no band of the workspace to be resized from either.
    REQUIRE(floating.held());
    CHECK(floating.holder()->minimumSize() == floating.holder()->maximumSize());
    CHECK(wait_until([&] {
        settle();
        return floating.height() == fitted_height(floating);
    }));
    const QRect room = floating.room();
    CHECK(floating.height() <= room.height());
    const bool was_folded = fixed->form().section_folded(group);
    const int height = floating.height();
    fixed->form().fold_section(group, !was_folded);
    CHECK(wait_until([&] {
        settle();
        return floating.height() != height && floating.height() == fitted_height(floating);
    }));
    CHECK(floating.minimumSize() == floating.maximumSize());
    fixed->form().fold_section(group, was_folded);
    CHECK(wait_until([&] {
        settle();
        return floating.height() == height;
    }));

    // A window that gains from room is resizable, also from the workspace's band, and no taller
    // than its room either.
    ProcessWindow* curves = window.open_process_window(process("curves"));
    settle();
    FloatingProcessWindow& plot = floating_of(window, curves);
    settle();
    CHECK(plot.minimumSize() != plot.maximumSize());
    REQUIRE(plot.held());
    CHECK(plot.holder()->minimumSize() != plot.holder()->maximumSize());
    CHECK(plot.height() <= plot.room().height());
    float_at(plot, beside);
    CHECK(plot.height() <= plot.room().height());
}

TEST_CASE("floating windows: within its room, settings that do not fit scroll below the plot",
          "[app][floating][held]") {
    // Its room: the workspace while the workspace holds it, the screen while it floats.
    const bool held = GENERATE(true, false);
    CAPTURE(held);
    Fixture fixture("scroll");
    MainWindow& window = *fixture.window;
    ProcessWindow* stretch = window.open_process_window(process("generalised_hyperbolic_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);
    settle();
    REQUIRE(floating.held());
    if (!held) {
        float_at(floating, QPoint(1400, 40));
    }
    starbench::app::ParameterForm& form = stretch->form();
    QWidget* plot = form.stretch_editor();
    REQUIRE(plot != nullptr);
    const QRect room = floating.room();
    CHECK(room == (held ? workspace_on_desktop(window)
                        : FloatingProcessWindow::available_room(floating.frame(), nullptr)));
    const auto apply_in_sight = [&] {
        QWidget* apply = stretch->apply_button();
        return floating.rect().contains(
            QRect(apply->mapTo(&floating, QPoint(0, 0)), apply->size()));
    };
    // Every section open: as high as the contents need, no higher than its room, in it.
    form.fold_all_sections(false);
    CHECK(wait_until([&] {
        settle();
        return floating.height() == fitted_height(floating);
    }));
    CHECK(floating.height() <= room.height());
    CHECK(room.contains(floating.frame()));
    CHECK(floating.held() == held);
    CHECK(apply_in_sight());
    // It may get lower than its settings need, with the plot at its least height, which is what
    // a screen too low for it gives it.
    const int plot_slack = plot->height() - plot->minimumSizeHint().height();
    const int least = floating.minimumSizeHint().height();
    CHECK(least < floating.heightForWidth(floating.width()) - plot_slack);
    floating.set_frame(QRect(floating.frame().topLeft(), QSize(floating.width(), least + 60)));
    CHECK(wait_until([&] {
        settle();
        return form.rows_scroll();
    }));
    CHECK(plot->height() == plot->minimumSizeHint().height());
    CHECK(apply_in_sight());
    // Folded again it follows its contents: no scroll bar, the height they need.
    form.fold_all_sections(true);
    CHECK(wait_until([&] {
        settle();
        return !form.rows_scroll() && floating.height() == fitted_height(floating) &&
               floating.height() < room.height();
    }));
}

TEST_CASE("floating windows: a window that grows low in its room stays there and scrolls",
          "[app][floating][held]") {
    // Against the lower edge of the workspace while the workspace holds it, of the screen while
    // it floats.
    const bool held = GENERATE(true, false);
    CAPTURE(held);
    Fixture fixture("stays");
    MainWindow& window = *fixture.window;
    // A workspace with room below a window whose sections are folded.
    window.resize(1366, 1040);
    settle();
    ProcessWindow* stretch = window.open_process_window(process("generalised_hyperbolic_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);
    REQUIRE(floating.held());
    if (!held) {
        float_at(floating, QPoint(1400, 40));
    }
    starbench::app::ParameterForm& form = stretch->form();
    form.fold_all_sections(true);
    CHECK(wait_until([&] {
        settle();
        return floating.height() == fitted_height(floating);
    }));
    const QRect room = floating.room();
    // Low in its room, with a little room below it: enough for a few rows, not for all.
    const int top = room.bottom() + 1 - floating.height() - 60;
    REQUIRE(top > room.top());
    floating.move_frame(QPoint(floating.frame().left(), top));
    settle();
    CHECK(floating.held() == held);
    form.fold_all_sections(false);
    CHECK(wait_until([&] {
        settle();
        return form.rows_scroll();
    }));
    // It did not move up to show every row: it is as high as the room below its top, and moved
    // only where its least height needs more than that.
    const int wanted = floating.heightForWidth(floating.width());
    const int least = floating.minimumSizeHint().height();
    REQUIRE(wanted > room.bottom() + 1 - top);
    const int expected_top = std::min(top, room.bottom() + 1 - least);
    CHECK(floating.frame().top() == expected_top);
    CHECK(floating.frame().bottom() == room.bottom());
    CHECK(floating.held() == held);
    CHECK(floating.height() < wanted);
    QWidget* apply = stretch->apply_button();
    CHECK(floating.rect().contains(QRect(apply->mapTo(&floating, QPoint(0, 0)), apply->size())));
    // Folded again it has the height its contents need, where it is.
    form.fold_all_sections(true);
    CHECK(wait_until([&] {
        settle();
        return !form.rows_scroll() && floating.height() == fitted_height(floating);
    }));
    CHECK(floating.frame().top() == expected_top);
}

TEST_CASE("floating windows: the findings of Match Fields scroll where they do not fit",
          "[app][floating][held]") {
    // Many fields with long texts below their table, in a low workspace and on a low screen.
    const bool held = GENERATE(true, false);
    const std::size_t fields = GENERATE(2U, 12U, 20U);
    CAPTURE(held, fields);
    Fixture fixture("match-fields", QRect(0, 0, 1366, 768));
    MainWindow& window = *fixture.window;
    ProcessWindow* matching = window.open_process_window(process("field_match"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, matching);
    REQUIRE(floating.held());
    if (!held) {
        float_at(floating, QPoint(700, 20));
    }
    const int resting = floating.height();
    const int top = floating.frame().top();
    const auto inside = [&](const QWidget& part) {
        return part.isVisible() &&
               floating.rect().contains(QRect(part.mapTo(&floating, QPoint(0, 0)), part.size()));
    };

    const auto report = std::make_shared<starbench::MatchReport>();
    for (std::size_t i = 0; i < fields; ++i) {
        starbench::MatchedField field;
        field.name = "Tile_" + std::to_string(i + 1);
        field.gain = {1.0};
        field.gain_error = {0.01};
        field.stars = {100};
        field.gain_held = {false};
        field.background = {{}};
        field.corrected_noise = {0.002};
        report->fields.push_back(field);
        report->cautions.push_back(field.name + " fits none of its neighbours: check its "
                                                "calibration, and leave it out if it stays so.");
        if (i > 0) {
            starbench::MatchedOverlap overlap;
            overlap.first = i - 1;
            overlap.second = i;
            overlap.step_before = {3.0};
            overlap.step_after = {0.1};
            overlap.disagrees = true;
            report->overlaps.push_back(overlap);
        }
    }
    matching->match_panel()->show_findings(std::shared_ptr<const starbench::MatchReport>(report));
    settle();
    const auto fits = [&] {
        return floating.room().contains(floating.frame()) && inside(*matching->apply_button()) &&
               inside(*matching->message_place());
    };
    CHECK(wait_until([&] {
        settle();
        return fits();
    }));
    CAPTURE(floating.room(), floating.frame());
    // It grew downwards only, as far as its room goes.
    CHECK(floating.held() == held);
    CHECK(floating.frame().top() == top);
    CHECK(floating.height() > resting);

    // Where settings and findings do not fit they scroll together. The findings come into view
    // from their top, and their end and the settings can be reached.
    starbench::app::ParameterForm& form = matching->form();
    starbench::app::MatchPanel& panel = *matching->match_panel();
    auto* area = form.findChild<QScrollArea*>(QStringLiteral("rows_area"));
    REQUIRE(area != nullptr);
    const auto in_view = [&](const QWidget& part, int y) {
        return part.mapTo(area->viewport(), QPoint(0, y)).y();
    };
    CHECK(form.rows_scroll() == (held || fields > 2));
    CHECK((panel.table()->verticalScrollBar()->maximum() > 0) == (fields > 12));
    CHECK(in_view(panel, 0) >= 0);
    if (fields > 2) {
        // Higher than the area: from their top on.
        CHECK(in_view(panel, 0) == 0);
    }
    CHECK(in_view(*panel.table(), panel.table()->horizontalHeader()->height()) <
          area->viewport()->height());
    QScrollBar& bar = *area->verticalScrollBar();
    bar.setValue(bar.maximum());
    CHECK(in_view(*panel.cautions(), panel.cautions()->height()) <= area->viewport()->height());
    bar.setValue(0);
    CHECK(in_view(*area->widget(), 0) == 0);

    // A main window that gets lower and higher again keeps the window within the workspace.
    if (held) {
        for (const int height : {738, 690, 768}) {
            CAPTURE(height);
            window.resize(1366, height);
            CHECK(wait_until([&] {
                settle();
                return fits();
            }));
        }
    }

    // The next run clears them without moving the buttons under the pointer, also where it clears
    // them for each of several images.
    const QRect before = floating.frame();
    panel.clear_findings();
    settle();
    panel.clear_findings();
    settle();
    CHECK(floating.frame() == before);
    // Tab leaves the table for what follows it.
    CHECK_FALSE(panel.table()->tabKeyNavigation());
}

TEST_CASE("floating windows: moved by the bar, they lie where the pointer puts them and snap to "
          "nothing",
          "[app][floating][window_snap][held]") {
    Fixture fixture("snap");
    MainWindow& window = *fixture.window;
    // A workspace higher than the windows.
    window.resize(1366, 1040);
    settle();
    ImageWindow& image = fixture.open("image.fits");
    ProcessWindow* blur = window.open_process_window(process("gaussian_blur"));
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow& still = floating_of(window, blur);
    FloatingProcessWindow& moved = floating_of(window, stretch);
    // Leave room for both windows and the gaps, whatever the width of their button labels.
    const int needed = 10 + still.frame().width() + 30 + moved.width() + 10;
    const int extra = needed - workspace_on_desktop(window).width();
    if (extra > 0) {
        window.resize(window.width() + extra, window.height());
        settle();
    }
    const QRect area = workspace_on_desktop(window);
    // The other window inside the workspace, away from its edges, both held by the workspace.
    still.move_frame(area.topLeft() + QPoint(10, 120));
    settle();
    const QRect other = still.frame();
    REQUIRE(still.held());
    REQUIRE(moved.held());
    REQUIRE(other.right() + 1 + 30 + moved.width() < area.right());

    // An edge within the distance at which image windows snap stays where the pointer puts it:
    // beside another tool window,
    const QPoint near(other.right() + 1 + 5, other.top() + 40);
    drag_bar(moved, near);
    CHECK(moved.frame().topLeft() == near);
    CHECK(moved.held());
    // beside an image window,
    const QMdiSubWindow* image_sub = window.sub_window_of(&image);
    REQUIRE(image_sub != nullptr);
    const QRect image_frame(window.workspace().viewport()->mapToGlobal(image_sub->pos()),
                            image_sub->size());
    const QPoint by_image(image_frame.right() + 1 + 5, image_frame.top() + 20);
    drag_bar(moved, by_image);
    CHECK(moved.frame().topLeft() == by_image);
    // and near the edges of the workspace.
    const QPoint by_edge(area.left() + 4, area.top() + 3);
    drag_bar(moved, by_edge);
    CHECK(moved.frame().topLeft() == by_edge);
    CHECK(moved.held());
    // The image windows do not snap to a tool window either: it is none of the windows they
    // snap to, and it has none of its own.
    REQUIRE(still.holder() != nullptr);
    CHECK_FALSE(WindowSnap::snaps(*still.holder()));
    CHECK(WindowSnap::snaps(*image_sub));
    CHECK(WindowSnap::others_of(*image_sub).empty());
    CHECK(WindowSnap::others_of(*still.holder()).empty());

    // Beside the main window, outside it, and near its edge inside it, where it lies beside the
    // workspace: floating, and where the pointer puts it.
    const QRect main = window.frameGeometry();
    const QPoint outside(main.right() + 1 + 4, main.top() + 200);
    drag_bar(moved, outside);
    CHECK(moved.frame().topLeft() == outside);
    CHECK_FALSE(moved.held());
    const QPoint inside(main.right() - moved.width() + 1 - 4, main.top() + 200);
    drag_bar(moved, inside);
    CHECK(moved.frame().topLeft() == inside);
    CHECK_FALSE(moved.held());
    // Where it was let go is kept for the next window of its process.
    CHECK(window.process_window_places().place(QStringLiteral("midtone_stretch")).position ==
          moved.frame().topLeft());

    // Let go with its bar in the workspace and its lower part below it, it is held as it is
    // where it opens there: its height gives way, and it stacks with the images.
    const int least = moved.layout()->minimumSize().height();
    const QPoint low(area.left() + 200, area.bottom() - least - 20);
    REQUIRE(low.y() + moved.height() - 1 > area.bottom());
    drag_bar(moved, low);
    settle();
    CHECK(moved.held());
    CHECK(moved.frame().topLeft() == low);
    CHECK(moved.frame().bottom() <= area.bottom());
}

TEST_CASE("floating windows: where they are is kept for the next start, held or floating",
          "[app][floating][held]") {
    Fixture fixture("restart");
    ProcessWindow* blur = fixture.window->open_process_window(process("gaussian_blur"));
    settle();
    const QPoint place = screen_room.topLeft() + QPoint(30, 40);
    FloatingProcessWindow* floating = fixture.window->floating_window_of(blur);
    REQUIRE(floating != nullptr);
    // Over the menus, beside the workspace: floating.
    float_at(*floating, place);
    const QSize size = floating->size();
    const QString identifier = QStringLiteral("gaussian_blur");
    // Held by the workspace, at a place of it.
    ProcessWindow* stretch = fixture.window->open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow* held = fixture.window->floating_window_of(stretch);
    REQUIRE(held != nullptr);
    const QPoint held_place = workspace_on_desktop(*fixture.window).topLeft() + QPoint(40, 0);
    held->move_frame(held_place);
    settle();
    REQUIRE(held->held());
    REQUIRE(held->frame().topLeft() == held_place);
    const QSize held_size = held->size();
    // Curves and the other resizable tool window keep both dimensions when resized by hand.
    ProcessWindow* curves = fixture.window->open_process_window(process("curves"));
    settle();
    FloatingProcessWindow* plot = fixture.window->floating_window_of(curves);
    REQUIRE(plot != nullptr);
    // Beside the main window, on the screen.
    const QSize plot_size = plot->size() + QSize(20, 40);
    const QRect plot_frame(QPoint(screen_room.right() - plot_size.width() - 10, 120), plot_size);
    REQUIRE(plot_frame.left() > fixture.window->frameGeometry().right());
    float_at(*plot, plot_frame.topLeft());
    curves->use_chosen_size();
    plot->set_frame(plot_frame);
    emit plot->place_changed();
    auto* preprocessing = fixture.window->open_preprocessing_window();
    settle();
    FloatingProcessWindow* lists = fixture.window->floating_window_of(preprocessing);
    REQUIRE(lists != nullptr);
    CHECK(lists->minimumSize() != lists->maximumSize());
    const QRect lists_frame(QPoint(200, 150), lists->minimumSizeHint() + QSize(100, 50));
    REQUIRE_FALSE(lists->lies_within_workspace(lists_frame, true));
    float_at(*lists, lists_frame.topLeft());
    lists->set_frame(lists_frame);
    emit lists->place_changed();

    // Closing the main window keeps where they are; the size only of the one resized by hand.
    fixture.restart();
    QSettings& store = fixture.settings.store;
    CHECK(store.value(ProcessWindowPlaces::position_key(identifier)).toPoint() == place);
    CHECK_FALSE(store.contains(ProcessWindowPlaces::size_key(identifier)));
    CHECK(store.value(ProcessWindowPlaces::position_key(QStringLiteral("curves"))).toPoint() ==
          plot_frame.topLeft());
    CHECK(store.value(ProcessWindowPlaces::size_key(QStringLiteral("curves"))).toSize() ==
          plot_frame.size());

    // Opened again: floating at its place, at the size of its contents and no other.
    ProcessWindow* again = fixture.window->open_process_window(process("gaussian_blur"));
    settle();
    FloatingProcessWindow* reopened = fixture.window->floating_window_of(again);
    REQUIRE(reopened != nullptr);
    CHECK_FALSE(reopened->held());
    CHECK(reopened->frame().topLeft() == place);
    CHECK(reopened->size() == size);
    CHECK(reopened->minimumSize() == reopened->maximumSize());
    CHECK(fixture.window->process_windows() == std::vector<ProcessWindow*>{again});
    // The one that was held by the workspace is held again where it was.
    ProcessWindow* stretch_again = fixture.window->open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow* held_again = fixture.window->floating_window_of(stretch_again);
    REQUIRE(held_again != nullptr);
    CHECK(held_again->held());
    CHECK(held_again->frame().topLeft() == held_place);
    CHECK(held_again->width() == held_size.width());
    CHECK(wait_until([&] {
        settle();
        return held_again->height() == fitted_height(*held_again);
    }));
    held_again->close();
    settle();
    // Both resizable windows at their places and sizes, also after minimising the other one.
    ProcessWindow* curves_again = fixture.window->open_process_window(process("curves"));
    settle();
    FloatingProcessWindow* plot_again = fixture.window->floating_window_of(curves_again);
    REQUIRE(plot_again != nullptr);
    CHECK_FALSE(plot_again->held());
    CHECK(plot_again->frame() == plot_frame);
    auto* preprocessing_again = fixture.window->open_preprocessing_window();
    settle();
    FloatingProcessWindow* lists_again = fixture.window->floating_window_of(preprocessing_again);
    REQUIRE(lists_again != nullptr);
    CHECK_FALSE(lists_again->held());
    CHECK(lists_again->frame() == lists_frame);
    fixture.window->minimise_process_window(preprocessing_again);
    settle();
    CHECK(fixture.window->open_preprocessing_window() == preprocessing_again);
    REQUIRE(wait_until(
        [&] { return fixture.window->floating_window_of(preprocessing_again) != nullptr; }));
    settle();
    CHECK(fixture.window->floating_window_of(preprocessing_again)->frame() == lists_frame);

    // A place on a screen that is no longer there: on a screen, at the size of its contents.
    reopened->close();
    settle();
    store.setValue(ProcessWindowPlaces::position_key(identifier), QPoint(-30000, 20000));
    fixture.restart();
    ProcessWindow* lost = fixture.window->open_process_window(process("gaussian_blur"));
    settle();
    FloatingProcessWindow* found = fixture.window->floating_window_of(lost);
    REQUIRE(found != nullptr);
    CHECK(on_a_screen(found->frame()));
    CHECK(found->size() == size);
    // A frame kept for a minimised window whose screen went away while it was minimised is
    // brought onto a screen when it floats again.
    fixture.window->minimise_process_window(lost);
    settle();
    lost->setProperty("starbench_floating_frame", QRect(QPoint(-30000, 20000), size));
    fixture.window->restore_process_window(lost);
    settle();
    FloatingProcessWindow* back = fixture.window->floating_window_of(lost);
    REQUIRE(back != nullptr);
    CHECK(on_a_screen(back->frame()));
}

TEST_CASE("floating windows: process icons, adjustment layers, a closed image and a running "
          "preview",
          "[app][floating]") {
    Fixture fixture("cases");
    MainWindow& window = *fixture.window;
    ImageWindow& image = fixture.open("image.fits");
    ImageSession& session = image.session();
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    ProcessWindow* source = window.open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow* floating = &floating_of(window, stretch);

    // A process icon of the same process dropped on it loads its parameters.
    source->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.3);
    const std::unique_ptr<QMimeData> data(source->keep_button()->mime_data());
    const QPoint point(20, 20);
    QDragEnterEvent enter(point, Qt::CopyAction, data.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(floating, &enter);
    CHECK(enter.isAccepted());
    QDropEvent drop(QPointF(point), Qt::CopyAction, data.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(floating, &drop);
    CHECK(drop.isAccepted());
    CHECK(stretch->form().parameters() == source->form().parameters());
    floating_of(window, source).close();
    settle();

    // Minimised while its preview runs, and floating again.
    stretch->set_preview(true);
    window.minimise_process_window(stretch);
    settle();
    REQUIRE(wait_until([&] { return !session.preview_busy() && session.shown().preview_result; }));
    CHECK(session.preview_owner() == stretch);
    CHECK(stretch->preview_on());
    window.restore_process_window(stretch);
    settle();
    floating = &floating_of(window, stretch);

    // Its image closed: it acts on no image, and minimises without one.
    window.close_image_window(&image);
    REQUIRE(wait_until([&] { return window.image_windows().empty(); }));
    settle();
    CHECK(wait_until([&] { return stretch->target() == nullptr; }));
    CHECK(window.floating_window_of(stretch) == floating);
    window.minimise_process_window(stretch);
    settle();
    CHECK(window.sub_window_of(stretch) != nullptr);
    minimised_of(window, stretch).close();
    settle();
    CHECK(window.process_windows().empty());

    // The window of an adjustment layer, minimised: asked for again, it floats again and is the
    // one that comes to the front, and its window closes when the layer is flattened.
    ImageWindow& other = fixture.open("other.fits", 3);
    ImageSession& layered = other.session();
    QObject owner;
    bool done = false;
    QObject::connect(&layered, &ImageSession::step_finished, &owner,
                     [&](QObject* from, const auto&) { done = done || from == &owner; });
    REQUIRE(layered.add_adjustment_layer(&owner, process("midtone_stretch"),
                                         process("midtone_stretch").default_parameters()));
    REQUIRE(wait_until([&] { return done && !layered.busy(); }));
    const auto layer = layered.document().active_layer();
    ProcessWindow* adjustment = window.open_adjustment_window(layered, layer);
    REQUIRE(adjustment != nullptr);
    settle();
    window.minimise_process_window(adjustment);
    settle();
    CHECK(window.open_adjustment_window(layered, layer) == adjustment);
    settle();
    QPointer<FloatingProcessWindow> bound = window.floating_window_of(adjustment);
    REQUIRE(bound != nullptr);
    adjustment->flatten_button()->click();
    REQUIRE(wait_until([&] { return bound.isNull() && !layered.busy(); }));
    CHECK(window.process_windows().empty());
}

TEST_CASE("floating windows: over the workspace a tool window stacks with the image windows",
          "[app][floating][held]") {
    Fixture fixture("stack");
    MainWindow& window = *fixture.window;
    QMdiArea& workspace = window.workspace();
    ImageWindow& image = fixture.open("image.fits");
    QMdiSubWindow* image_sub = window.sub_window_of(&image);
    REQUIRE(image_sub != nullptr);
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);
    REQUIRE(floating.held());
    QMdiSubWindow* holder = floating.holder();
    // Over the image, so that each covers the other where it is in front.
    floating.move_frame(workspace.viewport()->mapToGlobal(image_sub->pos() + QPoint(30, 20)));
    settle();
    REQUIRE(floating.held());
    REQUIRE(floating.holder() == holder);
    const auto in_front = [&](const QMdiSubWindow* sub) {
        const QList<QMdiSubWindow*> order = workspace.subWindowList(QMdiArea::StackingOrder);
        return !order.isEmpty() && order.back() == sub;
    };
    // Opened, it is in front and active.
    CHECK(wait_until([&] { return floating.active(); }));
    CHECK(in_front(holder));

    // A click on the image brings the image in front of it; the image is the active window of
    // the workspace, and the tool window shows that it is not active.
    QTest::mouseClick(&image.view(), Qt::LeftButton, Qt::NoModifier, image.view().rect().center());
    settle();
    CHECK(workspace.activeSubWindow() == image_sub);
    CHECK(in_front(image_sub));
    CHECK_FALSE(floating.active());
    CHECK(window.active_image_window() == &image);
    CHECK(floating.held());

    // A click on its bar brings it back, as the active window.
    click(floating.bar(), floating.bar_part(QStyle::SC_TitleBarLabel).center());
    settle();
    CHECK(in_front(holder));
    CHECK(floating.active());
    CHECK(workspace.activeSubWindow() == holder);
    CHECK(window.active_image_window() == &image);

    // A click into one of its fields does so too.
    QTest::mouseClick(&image.view(), Qt::LeftButton, Qt::NoModifier, image.view().rect().center());
    settle();
    REQUIRE(in_front(image_sub));
    auto* midtone = stretch->findChild<QDoubleSpinBox*>(QStringLiteral("midtone"));
    REQUIRE(midtone != nullptr);
    QTest::mouseClick(midtone, Qt::LeftButton, Qt::NoModifier, midtone->rect().center());
    settle();
    CHECK(in_front(holder));
    CHECK(workspace.activeSubWindow() == holder);
    CHECK(window.active_image_window() == &image);

    // Called again (the layers panel, a process icon, the menu of a window opened once): it
    // comes in front.
    window.activate(&image);
    settle();
    REQUIRE(in_front(image_sub));
    window.show_tool_window(stretch);
    settle();
    CHECK(in_front(holder));
    CHECK(floating.active());
    // The menu entry of a tool window that opens once brings the open one in front.
    QWidget* command = nullptr;
    for (const char* identifier : {"plate_solve", "local_normalisation", "star_alignment"}) {
        command = window.open_command_window(identifier);
        settle();
        REQUIRE(command != nullptr);
        if (floating_of(window, command).held()) {
            INFO("command " << identifier);
            FloatingProcessWindow& command_frame = floating_of(window, command);
            window.activate(&image);
            settle();
            REQUIRE(in_front(image_sub));
            CHECK(window.open_command_window(identifier) == command);
            settle();
            CHECK(in_front(command_frame.holder()));
            CHECK(command_frame.active());
            CHECK(window.active_image_window() == &image);
            break;
        }
        floating_of(window, command).close();
        settle();
        command = nullptr;
    }
    CHECK(command != nullptr);

    // Next and previous image pass the tool windows over, and the images keep their order.
    ImageWindow& second = fixture.open("second.fits", 2);
    window.show_tool_window(stretch);
    settle();
    REQUIRE(floating.active());
    QAction* next = window.findChild<QAction*>(QStringLiteral("next_image"));
    REQUIRE(next != nullptr);
    next->trigger();
    settle();
    CHECK(window.active_image_window() == &image);
    CHECK(workspace.activeSubWindow() == image_sub);
    next->trigger();
    settle();
    CHECK(window.active_image_window() == &second);
    CHECK(window.image_windows() == std::vector<ImageWindow*>{&image, &second});
}

TEST_CASE("floating windows: a maximised image stays maximised, a tool window in front of it or "
          "behind",
          "[app][floating][held]") {
    Fixture fixture("maximised");
    MainWindow& window = *fixture.window;
    QMdiArea& workspace = window.workspace();
    ImageWindow& image = fixture.open("image.fits");
    QMdiSubWindow* image_sub = window.sub_window_of(&image);
    REQUIRE(image_sub != nullptr);
    image_sub->showMaximized();
    settle();
    REQUIRE(image_sub->isMaximized());
    const auto stacked_over = [&](const QMdiSubWindow* above, const QMdiSubWindow* below) {
        return stacked_at(workspace, above) > stacked_at(workspace, below);
    };

    // Opened in front of it without changing it, and not maximised itself.
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);
    REQUIRE(floating.held());
    QMdiSubWindow* holder = floating.holder();
    CHECK(image_sub->isMaximized());
    CHECK_FALSE(holder->isMaximized());
    CHECK(stacked_over(holder, image_sub));
    CHECK(floating.active());

    // A click on the maximised image brings the image in front: the tool window lies behind it
    // until it is called again.
    QTest::mouseClick(&image.view(), Qt::LeftButton, Qt::NoModifier, image.view().rect().center());
    settle();
    CHECK(workspace.activeSubWindow() == image_sub);
    CHECK(image_sub->isMaximized());
    CHECK(stacked_over(image_sub, holder));
    CHECK_FALSE(holder->isMaximized());
    CHECK(floating.held());
    window.show_tool_window(stretch);
    settle();
    CHECK(stacked_over(holder, image_sub));
    CHECK(workspace.activeSubWindow() == holder);
    // The workspace does not maximise it, and the image stays maximised and the active image.
    CHECK_FALSE(holder->isMaximized());
    CHECK(image_sub->isMaximized());
    CHECK(window.active_image_window() == &image);
}

TEST_CASE("floating windows: minimised windows stay in front of the tool windows the workspace "
          "holds",
          "[app][floating][held][minimised]") {
    Fixture fixture("minimised_front");
    MainWindow& window = *fixture.window;
    QMdiArea& workspace = window.workspace();
    ImageWindow& image = fixture.open("image.fits");
    ImageWindow& other = fixture.open("other.fits", 2);
    QMdiSubWindow* other_sub = window.sub_window_of(&other);
    REQUIRE(other_sub != nullptr);
    other_sub->showMinimized();
    ProcessWindow* blur = window.open_process_window(process("gaussian_blur"));
    settle();
    window.minimise_process_window(blur);
    settle();
    QMdiSubWindow* minimised_tool = window.sub_window_of(blur);
    REQUIRE(minimised_tool != nullptr);
    ProcessWindow* stretch = window.open_process_window(process("midtone_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);
    REQUIRE(floating.held());
    const auto minimised_in_front = [&] {
        for (const QMdiSubWindow* minimised : {other_sub, minimised_tool}) {
            if (stacked_at(workspace, minimised) <= stacked_at(workspace, floating.holder())) {
                return false;
            }
        }
        return true;
    };
    // Opened, activated, clicked: the minimised windows stay in front of it.
    CHECK(wait_until(minimised_in_front));
    window.activate(&image);
    settle();
    floating.activate();
    settle();
    CHECK(minimised_in_front());
    click(floating.bar(), floating.bar_part(QStyle::SC_TitleBarLabel).center());
    settle();
    CHECK(minimised_in_front());
    CHECK(floating.active());
    // Among themselves they keep their order, the one made active in front.
    workspace.setActiveSubWindow(other_sub);
    settle();
    CHECK(stacked_at(workspace, other_sub) > stacked_at(workspace, minimised_tool));
    floating.activate();
    settle();
    CHECK(minimised_in_front());
    CHECK(stacked_at(workspace, other_sub) > stacked_at(workspace, minimised_tool));
}

TEST_CASE("floating windows: moved out of the workspace a tool window floats, let go within it "
          "it is held, keeping its place, size and contents",
          "[app][floating][held]") {
    Fixture fixture("change");
    MainWindow& window = *fixture.window;
    // A workspace higher than the window with its sections folded.
    window.resize(1366, 1040);
    settle();
    ImageWindow& image = fixture.open("image.fits");
    ImageSession& session = image.session();
    ProcessWindow* stretch = window.open_process_window(process("generalised_hyperbolic_stretch"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, stretch);
    REQUIRE(floating.held());
    const QRect area = workspace_on_desktop(window);
    // Settings, a folded section, a preview and the keyboard focus in a field.
    const QStringList sections = stretch->form().sections();
    REQUIRE_FALSE(sections.isEmpty());
    stretch->form().fold_all_sections(true);
    stretch->form().fold_section(sections.front(), false);
    const bool folded = stretch->form().section_folded(sections.front());
    REQUIRE(wait_until([&] {
        settle();
        return floating.height() == fitted_height(floating) &&
               floating.height() < area.height() - 60;
    }));
    starbench::ParameterSet parameters = stretch->form().parameters();
    stretch->set_preview(true);
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    settle();
    QDoubleSpinBox* field = nullptr;
    for (QDoubleSpinBox* candidate : stretch->findChildren<QDoubleSpinBox*>()) {
        if (candidate->isVisible()) {
            field = candidate;
            break;
        }
    }
    REQUIRE(field != nullptr);
    field->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_until([&] { return field->hasFocus(); }));
    const QSize size = floating.size();
    const auto kept = [&] {
        CHECK(window.floating_window_of(stretch) == &floating);
        CHECK(stretch->parentWidget() == &floating);
        CHECK(stretch->form().parameters() == parameters);
        CHECK(stretch->form().section_folded(sections.front()) == folded);
        CHECK(stretch->target() == &session);
        CHECK(stretch->preview_on());
        CHECK(session.preview_owner() == stretch);
        CHECK(floating.size() == size);
        CHECK(window.active_image_window() == &image);
        CHECK(wait_until([&] { return field->hasFocus(); }));
    };

    // Moved within the workspace it stays held, in the same window of the workspace.
    const QPointer<QMdiSubWindow> holder(floating.holder());
    const QPoint inside = area.topLeft() + QPoint(60, 40);
    drag_bar(floating, inside, Qt::ShiftModifier);
    CHECK(floating.held());
    CHECK(floating.holder() == holder.data());
    CHECK(floating.frame().topLeft() == inside);
    field->setFocus(Qt::OtherFocusReason);
    kept();

    // Taken beyond the workspace it floats as soon as it leaves it, under the pointer, and let
    // go there it floats where it was let go, with everything it had.
    QWidget& bar = floating.bar();
    const QPoint handle = floating.bar_part(QStyle::SC_TitleBarLabel).center();
    const QPoint taken = bar.mapToGlobal(handle);
    const QPoint offset = taken - floating.frame().topLeft();
    send_mouse(bar, QEvent::MouseButtonPress, handle, Qt::LeftButton, Qt::LeftButton, taken,
               Qt::ShiftModifier);
    const QPoint out(area.right() + 60, area.top() + 50);
    send_mouse(bar, QEvent::MouseMove, bar.mapFromGlobal(out + offset), Qt::NoButton,
               Qt::LeftButton, out + offset, Qt::ShiftModifier);
    CHECK_FALSE(floating.held());
    CHECK(floating.holder() == nullptr);
    CHECK(floating.frame().topLeft() == out);
    send_mouse(bar, QEvent::MouseButtonRelease, bar.mapFromGlobal(out + offset), Qt::LeftButton,
               Qt::NoButton, out + offset, Qt::ShiftModifier);
    settle();
    CHECK_FALSE(floating.held());
    CHECK(floating.isWindow());
    CHECK(floating.frame().topLeft() == out);
    CHECK(window.process_window_places()
              .place(QStringLiteral("generalised_hyperbolic_stretch"))
              .position == out);
    kept();

    // Let go partly over the workspace it floats; let go wholly within it, it is held there.
    const QPoint across(area.right() - size.width() / 2, area.top() + 50);
    drag_bar(floating, across, Qt::ShiftModifier);
    CHECK_FALSE(floating.held());
    CHECK(floating.frame().topLeft() == across);
    const QPoint back = area.topLeft() + QPoint(80, 30);
    drag_bar(floating, back, Qt::ShiftModifier);
    settle();
    CHECK(floating.held());
    CHECK(floating.frame().topLeft() == back);
    CHECK(window.workspace().activeSubWindow() == floating.holder());
    CHECK(window.process_window_places()
              .place(QStringLiteral("generalised_hyperbolic_stretch"))
              .position == back);
    kept();
}

TEST_CASE("floating windows: a held tool window stays where it is in the visible workspace",
          "[app][floating][held]") {
    Fixture fixture("workspace_size");
    MainWindow& window = *fixture.window;
    QMdiArea& workspace = window.workspace();
    ImageWindow& image = fixture.open("image.fits");
    ProcessWindow* blur = window.open_process_window(process("gaussian_blur"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, blur);
    REQUIRE(floating.held());
    // Near the right edge of the workspace.
    const QRect area = workspace_on_desktop(window);
    const QPoint corner(area.right() + 1 - floating.width() - 10, area.top() + 60);
    floating.move_frame(corner);
    settle();
    REQUIRE(floating.frame().topLeft() == corner);

    // Scrolled, the workspace moves the images, not it.
    QMdiSubWindow* image_sub = window.sub_window_of(&image);
    REQUIRE(image_sub != nullptr);
    image_sub->move(workspace.viewport()->width() + 300, 20);
    settle();
    QScrollBar* across = workspace.horizontalScrollBar();
    REQUIRE(across->maximum() > 0);
    const QPoint image_at = image_sub->pos();
    across->setValue(across->value() + 100);
    settle();
    CHECK(image_sub->pos() != image_at);
    CHECK(floating.frame().topLeft() == corner);
    across->setValue(across->minimum());
    image_sub->move(20, 20);
    settle();

    // A smaller workspace moves it in as far as needed; grown again, it goes back.
    window.resize(window.width() - 120, window.height());
    settle();
    const QRect smaller = workspace_on_desktop(window);
    REQUIRE(smaller.width() < area.width());
    CHECK(floating.held());
    CHECK(smaller.contains(floating.frame()));
    CHECK(floating.frame().right() == smaller.right());
    window.resize(window.width() + 120, window.height());
    settle();
    CHECK(floating.frame().topLeft() == corner);
    CHECK(floating.held());
}

TEST_CASE("floating windows: the system is told of no height for the width of a frame",
          "[app][floating]") {
    // On Windows, Qt holds the window of the system at the least height the layout gives for its
    // width, if the frame has one. The pages of Preprocessing give the height of the longest page
    // unscrolled, as soon as the page shown has a height for its width itself; the page of the
    // frames, shown first, has none.
    Fixture fixture("height_for_width");
    auto* preprocessing = fixture.window->open_preprocessing_window();
    preprocessing->show_page(starbench::app::PipelineWindow::Page::integration);
    settle();
    FloatingProcessWindow* floating = fixture.window->floating_window_of(preprocessing);
    REQUIRE(floating != nullptr);
    const int least = floating->layout()->minimumSize().height();
    // The layout does ask for far more than the window needs.
    REQUIRE(floating->layout()->hasHeightForWidth());
    REQUIRE(floating->layout()->minimumHeightForWidth(floating->width()) > least);
    CHECK_FALSE(floating->hasHeightForWidth());
    // The height the contents take at a width is still known.
    CHECK(floating->heightForWidth(floating->width()) > least);
}

TEST_CASE("floating windows: a resizable tool window the workspace holds is resized from the "
          "workspace's band, and keeps that size",
          "[app][floating][held]") {
    Fixture fixture("band");
    MainWindow& window = *fixture.window;
    window.resize(1366, 1040);
    settle();
    ProcessWindow* curves = window.open_process_window(process("curves"));
    settle();
    FloatingProcessWindow& floating = floating_of(window, curves);
    REQUIRE(floating.resizable());
    REQUIRE(floating.held());
    REQUIRE_FALSE(floating.keeps_size());
    const QRect area = workspace_on_desktop(window);
    floating.move_frame(area.topLeft() + QPoint(20, 0));
    settle();
    const QRect frame = floating.frame();
    REQUIRE(frame.right() + 60 < area.right());
    // A press on the band along its right edge, a drag and the release.
    const QPoint start(floating.width() - 2, floating.height() / 2);
    send_mouse(floating, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    send_mouse(floating, QEvent::MouseMove, start + QPoint(40, 0), Qt::NoButton, Qt::LeftButton);
    send_mouse(floating, QEvent::MouseButtonRelease, start + QPoint(40, 0), Qt::LeftButton,
               Qt::NoButton);
    settle();
    CHECK(floating.held());
    CHECK(floating.frame().topLeft() == frame.topLeft());
    CHECK(floating.frame().width() == frame.width() + 40);
    CHECK(floating.holder()->size() == floating.size());
    // Changing the curve must not undo the height chosen by hand.
    const int height = floating.minimumSizeHint().height() + 20;
    REQUIRE(height < floating.height());
    floating.holder()->resize(floating.width(), height);
    settle();
    const QRect resized = floating.frame();
    REQUIRE(floating.keeps_size());
    REQUIRE(resized.height() == height);
    auto* editor = curves->form().target_editor();
    REQUIRE(editor != nullptr);
    auto* plot = editor->plot();
    QTest::mouseClick(plot, Qt::LeftButton, {}, plot->to_widget({0.3, 0.5}).toPoint());
    settle();
    REQUIRE(editor->editing().points().size() == 3U);
    CHECK(floating.size() == resized.size());
    // Kept for the next time it opens, held there again.
    floating.close();
    settle();
    ProcessWindow* again = window.open_process_window(process("curves"));
    settle();
    FloatingProcessWindow& reopened = floating_of(window, again);
    CHECK(reopened.held());
    CHECK(reopened.frame().topLeft() == resized.topLeft());
    CHECK(reopened.size() == resized.size());
}

TEST_CASE("floating windows: a stretch keeps the height chosen by hand across folds and reopening",
          "[app][floating][held]") {
    Fixture fixture("stretch_size");
    MainWindow& window = *fixture.window;
    const auto& process = starbench::app::test::process("generalised_hyperbolic_stretch");
    ProcessWindow* stretch = window.open_process_window(process);
    settle();
    FloatingProcessWindow& frame = floating_of(window, stretch);
    REQUIRE(frame.held());
    REQUIRE_FALSE(frame.keeps_size());
    const int height = frame.minimumSizeHint().height() + 20;
    REQUIRE(height < frame.height());
    frame.holder()->resize(frame.width(), height);
    settle();
    REQUIRE(frame.keeps_size());
    const QSize chosen = frame.size();
    CHECK(chosen.height() == height);
    stretch->form().fold_all_sections(true);
    settle();
    CHECK(frame.size() == chosen);
    frame.close();
    settle();
    ProcessWindow* reopened = window.open_process_window(process);
    settle();
    FloatingProcessWindow& again = floating_of(window, reopened);
    CHECK(again.keeps_size());
    CHECK(again.size() == chosen);
}

TEST_CASE("floating windows: the stretch windows with targets are no wider and no higher than "
          "their rows of all channels and the row of targets make them, in English and German",
          "[app][floating][language]") {
    // The rows of a single channel's stretch show only while that channel is edited; they are
    // labelled and explained as the rows of all channels, so that their longer names do not
    // widen the labels' column, and both windows fit beside the main window at the corner the
    // tests use. The row of targets adds its own height to the
    // window's least height once.
    for (const bool german : {false, true}) {
        CAPTURE(german);
        QTranslator translator;
        if (german) {
            REQUIRE(translator.load(QStringLiteral(":/translations/starbench_de")));
            QCoreApplication::installTranslator(&translator);
        }
        {
            Fixture fixture(german ? "widths_de" : "widths_en");
            MainWindow& window = *fixture.window;
            fixture.open("image.fits");
            for (const char* id : {"midtone_stretch", "generalised_hyperbolic_stretch"}) {
                CAPTURE(id);
                ProcessWindow* stretch = window.open_process_window(process(id));
                settle();
                // The widest label of the rows that are not a single channel's, shown or not.
                int widest_shown = 0;
                for (const QLabel* label : stretch->findChildren<QLabel*>()) {
                    const QString name = label->objectName();
                    if (name.endsWith(QStringLiteral("_label")) &&
                        !name.endsWith(QStringLiteral("_red_label")) &&
                        !name.endsWith(QStringLiteral("_green_label")) &&
                        !name.endsWith(QStringLiteral("_blue_label"))) {
                        widest_shown = std::max(widest_shown, label->sizeHint().width());
                    }
                }
                std::size_t channel_labels = 0;
                for (const QLabel* label : stretch->findChildren<QLabel*>()) {
                    const QString name = label->objectName();
                    for (const QString& suffix :
                         {QStringLiteral("_red_label"), QStringLiteral("_green_label"),
                          QStringLiteral("_blue_label")}) {
                        if (!name.endsWith(suffix)) {
                            continue;
                        }
                        const QString all_name =
                            name.left(name.size() - suffix.size()) + QStringLiteral("_label");
                        const auto* all = stretch->findChild<QLabel*>(all_name);
                        REQUIRE(all != nullptr);
                        CAPTURE(name);
                        CHECK(label->text() == all->text());
                        CHECK(label->accessibleName() != all->text());
                        CHECK(label->sizeHint().width() <= widest_shown);
                        // The channel's own help is the accessible description.
                        CHECK(label->accessibleDescription().startsWith(label->accessibleName() +
                                                                        QStringLiteral(": ")));
                        ++channel_labels;
                    }
                }
                CHECK(channel_labels >= 9);
                // In English both fit beside the main window at the corner the tests use; the
                // German texts of the command rows made both windows wider than that before the
                // targets came, and the targets add nothing to it.
                FloatingProcessWindow& floating = floating_of(window, stretch);
                if (!german) {
                    CHECK(floating.frame().width() <= screen_room.right() + 1 - beside.x());
                }
                // The targets lead the row of the view's buttons: without them the window would
                // be no lower.
                starbench::app::StretchEditor* editor = stretch->form().stretch_editor();
                REQUIRE(editor != nullptr);
                auto* targets = editor->findChild<QWidget*>(QStringLiteral("targets"));
                REQUIRE(targets != nullptr);
                const int least = floating.minimumSizeHint().height();
                targets->hide();
                settle();
                const int without = floating.minimumSizeHint().height();
                targets->show();
                settle();
                CHECK(least == without);
                stretch->close();
                settle();
            }
        }
        if (german) {
            QCoreApplication::removeTranslator(&translator);
        }
    }
}
