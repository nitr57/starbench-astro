// SPDX-License-Identifier: GPL-3.0-or-later

// The band along the frames of the floating windows from which they are resized
// (window_edge_grip.h): which edges a point of it moves, the shape the pointer takes there,
// dragging an edge and a corner, the least size of a window, a fixed width, windows lying over
// one another, a maximised window and Escape. Pointer events are sent to the viewport of a
// workspace directly, so that nothing depends on where the platform puts the cursor; the press
// on the band of a window lying over another, and on the bar of a window below, go the way the
// window system delivers them, through the workspace's QWindow, where Qt gives the focus first.

#include "window_edge_grip.h"

#include "app_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QTest>
#include <QWidget>
#include <QWindow>

using starbench::app::WindowEdgeGrip;

namespace {

/// A workspace of 800 x 600 on the offscreen platform, with the band around its windows.
struct Workspace {
    Workspace() {
        area.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area.resize(800, 600);
        area.show();
        QApplication::processEvents();
    }

    /// A window with contents of at least 120 x 80, at the given place; contents that take the
    /// keyboard focus with a click, as an image view does, if asked.
    QMdiSubWindow* window(const QRect& frame, Qt::FocusPolicy focus = Qt::NoFocus) {
        auto* contents = new QWidget;
        contents->setMinimumSize(120, 80);
        contents->setFocusPolicy(focus);
        QMdiSubWindow* sub = area.addSubWindow(contents);
        sub->show();
        sub->setGeometry(frame);
        sub->raise();
        QApplication::processEvents();
        return sub;
    }

    /// Sends a pointer event to the viewport; true if it was taken before it got there.
    bool mouse(QEvent::Type type, QPoint point, Qt::MouseButton button, Qt::MouseButtons buttons,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QWidget* viewport = area.viewport();
        QMouseEvent event(type, QPointF(point), viewport->mapToGlobal(QPointF(point)), button,
                          buttons, modifiers);
        return QApplication::sendEvent(viewport, &event);
    }

    /// The point of the viewport in coordinates of the workspace's window.
    QPoint in_window(QPoint point) const {
        return area.window()->mapFromGlobal(area.viewport()->mapToGlobal(point));
    }

    /// Makes the workspace's window the active one, as for a user working in it: a click then
    /// gives the keyboard focus, and with it activates the floating window it lands in.
    void activate() {
        area.activateWindow();
        REQUIRE(QTest::qWaitForWindowActive(&area));
        // Nothing left from other tests holds a button or the pointer.
        REQUIRE(QTestPrivate::qtestMouseButtons == Qt::NoButton);
        REQUIRE(QGuiApplication::mouseButtons() == Qt::NoButton);
        REQUIRE(QWidget::mouseGrabber() == nullptr);
    }

    /// Pointer events as the window system delivers them: to the workspace's window, which finds
    /// the widget under the pointer, gives it the focus on a press and then the event.
    void system_move(QPoint point) { QTest::mouseMove(area.windowHandle(), in_window(point)); }
    void system_press(QPoint point) {
        QTest::mousePress(area.windowHandle(), Qt::LeftButton, Qt::NoModifier, in_window(point));
    }
    void system_release(QPoint point) {
        QTest::mouseRelease(area.windowHandle(), Qt::LeftButton, Qt::NoModifier, in_window(point));
    }

    void hover(QPoint point) { mouse(QEvent::MouseMove, point, Qt::NoButton, Qt::NoButton); }
    bool press(QPoint point) {
        return mouse(QEvent::MouseButtonPress, point, Qt::LeftButton, Qt::LeftButton);
    }
    void drag(QPoint point, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        mouse(QEvent::MouseMove, point, Qt::NoButton, Qt::LeftButton, modifiers);
    }
    bool release(QPoint point, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        return mouse(QEvent::MouseButtonRelease, point, Qt::LeftButton, Qt::NoButton, modifiers);
    }

    QMdiArea area;
    WindowEdgeGrip grip{area};
};

QSize least_size(const QMdiSubWindow& window) {
    return window.minimumSize().expandedTo(window.minimumSizeHint());
}

/// The shape this program has given the pointer, if any.
bool pointer_has(Qt::CursorShape shape) {
    const QCursor* cursor = QGuiApplication::overrideCursor();
    return cursor != nullptr && cursor->shape() == shape;
}

} // namespace

TEST_CASE("window edge grip: a point of the band names the edges it moves", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    const QRect f = window->geometry();
    REQUIRE(f == QRect(200, 150, 300, 200));
    const WindowEdgeGrip& grip = workspace.grip;
    const int reach = WindowEdgeGrip::corner_reach;
    const int band = WindowEdgeGrip::band;

    // Along the middle of each edge: that edge alone.
    CHECK(grip.grip_at({f.right() + 3, f.center().y()}).edges == Qt::Edges(Qt::RightEdge));
    CHECK(grip.grip_at({f.left() - 3, f.center().y()}).edges == Qt::Edges(Qt::LeftEdge));
    CHECK(grip.grip_at({f.center().x(), f.top() - 3}).edges == Qt::Edges(Qt::TopEdge));
    CHECK(grip.grip_at({f.center().x(), f.bottom() + 3}).edges == Qt::Edges(Qt::BottomEdge));
    CHECK(grip.grip_at({f.right() + 3, f.center().y()}).window == window);

    // The whole width of the band, and no further.
    CHECK(grip.grip_at({f.right() + 1, f.center().y()}).window == window);
    CHECK(grip.grip_at({f.right() + band, f.center().y()}).window == window);
    CHECK(grip.grip_at({f.right() + band + 1, f.center().y()}).window == nullptr);
    CHECK(grip.grip_at({f.left() - band, f.center().y()}).window == window);
    CHECK(grip.grip_at({f.left() - band - 1, f.center().y()}).window == nullptr);

    // Beyond a corner, and along an edge close to a corner: both edges of the corner.
    const Qt::Edges bottom_right = Qt::RightEdge | Qt::BottomEdge;
    const Qt::Edges top_left = Qt::LeftEdge | Qt::TopEdge;
    CHECK(grip.grip_at({f.right() + 3, f.bottom() + 3}).edges == bottom_right);
    CHECK(grip.grip_at({f.right() + 3, f.bottom() - reach + 1}).edges == bottom_right);
    CHECK(grip.grip_at({f.right() + 3, f.bottom() - reach}).edges == Qt::Edges(Qt::RightEdge));
    CHECK(grip.grip_at({f.right() - reach + 1, f.bottom() + 3}).edges == bottom_right);
    CHECK(grip.grip_at({f.left() - 3, f.top() - 3}).edges == top_left);
    CHECK(grip.grip_at({f.left() + reach - 1, f.top() - 3}).edges == top_left);
    CHECK(grip.grip_at({f.left() + reach, f.top() - 3}).edges == Qt::Edges(Qt::TopEdge));
    CHECK(grip.grip_at({f.left() - 3, f.bottom() + 3}).edges == (Qt::LeftEdge | Qt::BottomEdge));
    CHECK(grip.grip_at({f.right() + 3, f.top() - 3}).edges == (Qt::RightEdge | Qt::TopEdge));

    // Within the frame the band is the frame's line and the pixels just inside it, 11 pixels in
    // all with the part outside; the rest of the window is not the band, and neither is the
    // empty workspace.
    const int inside = WindowEdgeGrip::inside;
    CHECK(band + inside == 11);
    CHECK(grip.grip_at({f.left(), f.center().y()}).edges == Qt::Edges(Qt::LeftEdge));
    CHECK(grip.grip_at({f.left() + inside - 1, f.center().y()}).edges == Qt::Edges(Qt::LeftEdge));
    CHECK(grip.grip_at({f.left() + inside, f.center().y()}).window == nullptr);
    CHECK(grip.grip_at({f.right() - inside + 1, f.center().y()}).edges == Qt::Edges(Qt::RightEdge));
    CHECK(grip.grip_at({f.center().x(), f.bottom()}).edges == Qt::Edges(Qt::BottomEdge));
    CHECK(grip.grip_at({f.center().x(), f.top() + inside - 1}).edges == Qt::Edges(Qt::TopEdge));
    CHECK(grip.grip_at({f.center().x(), f.top() + inside}).window == nullptr);
    CHECK(grip.grip_at(f.topLeft()).edges == top_left);
    CHECK(grip.grip_at({f.right() - 1, f.bottom() - reach + 1}).edges == bottom_right);
    CHECK(grip.grip_at(f.center()).window == nullptr);
    CHECK(grip.grip_at({20, 20}).window == nullptr);
    // Nor a point outside the workspace.
    CHECK(grip.grip_at({-2, 300}).window == nullptr);
}

TEST_CASE("window edge grip: the pointer shows which edges it would move", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    const QRect f = window->geometry();
    REQUIRE(QGuiApplication::overrideCursor() == nullptr);

    workspace.hover({f.right() + 3, f.center().y()});
    CHECK(pointer_has(Qt::SizeHorCursor));
    workspace.hover({f.center().x(), f.bottom() + 3});
    CHECK(pointer_has(Qt::SizeVerCursor));
    workspace.hover({f.right() + 3, f.bottom() + 3});
    CHECK(pointer_has(Qt::SizeFDiagCursor));
    workspace.hover({f.left() - 3, f.top() - 3});
    CHECK(pointer_has(Qt::SizeFDiagCursor));
    workspace.hover({f.right() + 3, f.top() - 3});
    CHECK(pointer_has(Qt::SizeBDiagCursor));
    workspace.hover({f.left() - 3, f.bottom() + 3});
    CHECK(pointer_has(Qt::SizeBDiagCursor));

    // Away from the band the pointer is what it was.
    workspace.hover({f.right() + 40, f.center().y()});
    CHECK(QGuiApplication::overrideCursor() == nullptr);

    // Something dragged across the band with a button down leaves the pointer alone.
    workspace.mouse(QEvent::MouseMove, {f.right() + 3, f.center().y()}, Qt::NoButton,
                    Qt::RightButton);
    CHECK(QGuiApplication::overrideCursor() == nullptr);
}

TEST_CASE("window edge grip: the pointer is given back when the band goes", "[app][window_edges]") {
    {
        Workspace workspace;
        QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
        const QRect f = window->geometry();
        workspace.hover({f.right() + 3, f.center().y()});
        REQUIRE(pointer_has(Qt::SizeHorCursor));
    }
    CHECK(QGuiApplication::overrideCursor() == nullptr);
}

TEST_CASE("window edge grip: dragging in the band moves the edges", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    const QRect f = window->geometry();

    SECTION("the right edge") {
        const QPoint start(f.right() + 3, f.center().y());
        REQUIRE(workspace.press(start));
        CHECK(workspace.grip.resizing());
        workspace.drag(start + QPoint(40, 25));
        CHECK(window->geometry() == QRect(200, 150, 340, 200));
        workspace.drag(start + QPoint(-20, 0));
        CHECK(window->geometry() == QRect(200, 150, 280, 200));
        REQUIRE(workspace.release(start + QPoint(-20, 0)));
        CHECK_FALSE(workspace.grip.resizing());
        CHECK(window->geometry() == QRect(200, 150, 280, 200));
        // Moving on without the button changes nothing.
        workspace.hover(start + QPoint(60, 0));
        CHECK(window->geometry() == QRect(200, 150, 280, 200));
    }
    SECTION("the left edge, with the right one staying where it is") {
        const QPoint start(f.left() - 3, f.center().y());
        REQUIRE(workspace.press(start));
        workspace.drag(start + QPoint(-30, 10));
        CHECK(window->geometry() == QRect(170, 150, 330, 200));
        workspace.release(start + QPoint(-30, 10));
        CHECK(window->geometry().right() == f.right());
    }
    SECTION("the top edge, with the bottom one staying where it is") {
        const QPoint start(f.center().x(), f.top() - 3);
        REQUIRE(workspace.press(start));
        workspace.drag(start + QPoint(5, 20));
        workspace.release(start + QPoint(5, 20));
        CHECK(window->geometry() == QRect(200, 170, 300, 180));
    }
    SECTION("a corner moves two edges") {
        const QPoint start(f.right() + 3, f.bottom() + 3);
        REQUIRE(workspace.press(start));
        workspace.drag(start + QPoint(35, 45));
        workspace.release(start + QPoint(35, 45));
        CHECK(window->geometry() == QRect(200, 150, 335, 245));
    }
    SECTION("the opposite corner") {
        const QPoint start(f.left() - 2, f.top() - 2);
        REQUIRE(workspace.press(start));
        workspace.drag(start + QPoint(-15, -25));
        workspace.release(start + QPoint(-15, -25));
        CHECK(window->geometry() == QRect(185, 125, 315, 225));
    }
    SECTION("an edge stops at the edge of the workspace") {
        // With Shift held, which keeps it from snapping to that edge (window_snap_test.cpp).
        const QPoint start(f.right() + 3, f.center().y());
        REQUIRE(workspace.press(start));
        workspace.drag({5000, f.center().y()}, Qt::ShiftModifier);
        workspace.release({5000, f.center().y()}, Qt::ShiftModifier);
        const int end = workspace.area.viewport()->rect().right() - 3;
        CHECK(window->geometry().right() == end);
    }
    SECTION("another button does not start it") {
        const QPoint start(f.right() + 3, f.center().y());
        workspace.mouse(QEvent::MouseButtonPress, start, Qt::RightButton, Qt::RightButton);
        CHECK_FALSE(workspace.grip.resizing());
        workspace.mouse(QEvent::MouseMove, start + QPoint(40, 0), Qt::NoButton, Qt::RightButton);
        CHECK(window->geometry() == f);
    }
    SECTION("a press beside the band does not start it") {
        workspace.press({f.right() + 40, f.center().y()});
        CHECK_FALSE(workspace.grip.resizing());
        workspace.drag({f.right() + 80, f.center().y()});
        CHECK(window->geometry() == f);
    }
}

TEST_CASE("window edge grip: a window keeps its least size", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    const QRect f = window->geometry();
    const QSize least = least_size(*window);
    REQUIRE(least.width() >= 120);
    REQUIRE(least.width() < 300);
    REQUIRE(least.height() < 200);

    SECTION("from the right") {
        const QPoint start(f.right() + 3, f.center().y());
        workspace.press(start);
        workspace.drag(start + QPoint(-290, 0));
        workspace.release(start + QPoint(-290, 0));
        CHECK(window->geometry() == QRect(200, 150, least.width(), 200));
    }
    SECTION("from the left: the right edge stays") {
        const QPoint start(f.left() - 3, f.center().y());
        workspace.press(start);
        workspace.drag(start + QPoint(290, 0));
        workspace.release(start + QPoint(290, 0));
        CHECK(window->geometry().width() == least.width());
        CHECK(window->geometry().right() == f.right());
    }
    SECTION("from the top: the bottom edge stays") {
        const QPoint start(f.center().x(), f.top() - 3);
        workspace.press(start);
        workspace.drag(start + QPoint(0, 190));
        workspace.release(start + QPoint(0, 190));
        CHECK(window->geometry().height() == least.height());
        CHECK(window->geometry().bottom() == f.bottom());
    }
}

TEST_CASE("window edge grip: a fixed width is not offered for change", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    window->setFixedWidth(300);
    const QRect f = window->geometry();
    const WindowEdgeGrip& grip = workspace.grip;

    CHECK(grip.grip_at({f.right() + 3, f.center().y()}).window == nullptr);
    CHECK(grip.grip_at({f.left() - 3, f.center().y()}).window == nullptr);
    CHECK(grip.grip_at({f.center().x(), f.bottom() + 3}).edges == Qt::Edges(Qt::BottomEdge));
    // A corner moves what can move.
    CHECK(grip.grip_at({f.right() + 3, f.bottom() + 3}).edges == Qt::Edges(Qt::BottomEdge));
    workspace.hover({f.right() + 3, f.bottom() + 3});
    CHECK(pointer_has(Qt::SizeVerCursor));
    workspace.hover({f.right() + 3, f.center().y()});
    CHECK(QGuiApplication::overrideCursor() == nullptr);
}

TEST_CASE("window edge grip: the band belongs to the topmost window", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* below = workspace.window(QRect(100, 100, 300, 200));
    // Over the right edge of the first window, and so over the band there.
    QMdiSubWindow* above = workspace.window(QRect(380, 150, 300, 200));
    const QRect b = below->geometry();
    const QRect a = above->geometry();
    const WindowEdgeGrip& grip = workspace.grip;

    // Inside the upper window there is no band of the lower one.
    const QPoint hidden(b.right() + 3, 200);
    REQUIRE(a.contains(hidden));
    CHECK(grip.grip_at(hidden).window == nullptr);
    // Where the upper window does not lie, the band of the lower one is there.
    CHECK(grip.grip_at({b.right() + 3, 120}).window == below);
    // The band of the upper window lies over the lower window.
    const QPoint over(a.left() - 3, 200);
    REQUIRE(b.contains(over));
    CHECK(grip.grip_at(over).window == above);
    CHECK(grip.grip_at(over).edges == Qt::Edges(Qt::LeftEdge));

    // With the lower window brought to the front it is the other way round.
    below->raise();
    QApplication::processEvents();
    CHECK(grip.grip_at(over).window == nullptr);
    CHECK(grip.grip_at(hidden).window == below);
}

TEST_CASE("window edge grip: dragging brings the window to the front", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* first = workspace.window(QRect(100, 100, 200, 150));
    QMdiSubWindow* second = workspace.window(QRect(400, 300, 200, 150));
    REQUIRE(workspace.area.subWindowList(QMdiArea::StackingOrder).constLast() == second);
    const QRect f = first->geometry();
    const QPoint start(f.right() + 3, f.center().y());
    workspace.press(start);
    workspace.release(start);
    CHECK(workspace.area.subWindowList(QMdiArea::StackingOrder).constLast() == first);
    CHECK(first->geometry() == f);
}

TEST_CASE("window edge grip: a maximised window has no band, and hides the others'",
          "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* small = workspace.window(QRect(100, 100, 200, 150));
    QMdiSubWindow* large = workspace.window(QRect(300, 200, 300, 200));
    const QRect s = small->geometry();
    REQUIRE(workspace.grip.grip_at({s.right() + 3, s.center().y()}).window == small);
    large->showMaximized();
    QApplication::processEvents();
    REQUIRE(large->isMaximized());
    CHECK(workspace.grip.grip_at({s.right() + 3, s.center().y()}).window == nullptr);
    CHECK(workspace.grip.grip_at({3, 300}).window == nullptr);
}

TEST_CASE("window edge grip: Escape puts the size back", "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    const QRect f = window->geometry();
    const QPoint start(f.right() + 3, f.bottom() + 3);
    workspace.press(start);
    workspace.drag(start + QPoint(60, 50));
    REQUIRE(window->geometry() == QRect(200, 150, 360, 250));

    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    CHECK(QApplication::sendEvent(workspace.area.viewport(), &escape));
    CHECK(window->geometry() == f);
    CHECK_FALSE(workspace.grip.resizing());
    CHECK(QGuiApplication::overrideCursor() == nullptr);
    // The button is still down; what the pointer does until it comes up changes nothing.
    workspace.drag(start + QPoint(80, 80));
    CHECK(window->geometry() == f);
}

TEST_CASE("window edge grip: a window closed while it is resized ends the resize",
          "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    const QRect f = window->geometry();
    const QPoint start(f.right() + 3, f.center().y());
    workspace.press(start);
    workspace.drag(start + QPoint(20, 0));
    delete window;
    workspace.drag(start + QPoint(40, 0));
    CHECK_FALSE(workspace.grip.resizing());
    CHECK(QGuiApplication::overrideCursor() == nullptr);
}

TEST_CASE("window edge grip: what the window itself receives is not of its band",
          "[app][window_edges]") {
    Workspace workspace;
    QMdiSubWindow* window = workspace.window(QRect(200, 150, 300, 200));
    const QRect f = window->geometry();
    // A widget follows the pointer beyond its window while a button is held, and receives the
    // events from there: a second button pressed then does not resize the window.
    QWidget* contents = window->widget();
    const QPoint in_band(f.right() + 3, f.center().y());
    REQUIRE(workspace.grip.grip_at(in_band).window == window);
    const QPointF local(contents->mapFrom(workspace.area.viewport(), in_band));
    QMouseEvent press(QEvent::MouseButtonPress, local, contents->mapToGlobal(local), Qt::LeftButton,
                      Qt::LeftButton | Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(contents, &press);
    CHECK_FALSE(workspace.grip.resizing());
    QMouseEvent move(QEvent::MouseMove, local, contents->mapToGlobal(local), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(contents, &move);
    CHECK(QGuiApplication::overrideCursor() == nullptr);
    CHECK(window->geometry() == f);
}

TEST_CASE("window edge grip: the band of a window over another resizes it, as the system delivers "
          "the press",
          "[app][window_edges]") {
    // Overlapping images: the band of the upper window lies over the lower one, whose contents
    // take the focus with a click. The press must resize the upper window, not activate the
    // lower one.
    Workspace workspace;
    workspace.activate();
    QMdiSubWindow* below = workspace.window(QRect(100, 100, 300, 200), Qt::ClickFocus);
    QMdiSubWindow* above = workspace.window(QRect(380, 150, 300, 200), Qt::ClickFocus);
    // A third window, elsewhere, is the active one: the window resized is not.
    QMdiSubWindow* elsewhere = workspace.window(QRect(100, 380, 200, 150), Qt::ClickFocus);
    workspace.area.setActiveSubWindow(elsewhere);
    QApplication::processEvents();
    REQUIRE(workspace.area.activeSubWindow() == elsewhere);
    const QRect a = above->geometry();
    const QPoint over(a.left() - 3, 200);
    REQUIRE(below->geometry().contains(over));
    REQUIRE(workspace.grip.grip_at(over).window == above);

    // The pointer shows the band before the press.
    workspace.system_move(over + QPoint(0, 12));
    workspace.system_move(over);
    CHECK(pointer_has(Qt::SizeHorCursor));
    workspace.system_press(over);
    CHECK(workspace.grip.resizing());
    // The press made the resized window the active one, in front of the lower one.
    CHECK(workspace.area.activeSubWindow() == above);
    const QList<QMdiSubWindow*> stacking = workspace.area.subWindowList(QMdiArea::StackingOrder);
    CHECK(stacking.indexOf(above) > stacking.indexOf(below));
    workspace.system_move(over + QPoint(-40, 0));
    workspace.system_release(over + QPoint(-40, 0));
    CHECK_FALSE(workspace.grip.resizing());
    CHECK(above->geometry() == QRect(a.left() - 40, a.top(), a.width() + 40, a.height()));
    CHECK(workspace.area.activeSubWindow() == above);
    CHECK(below->geometry() == QRect(100, 100, 300, 200));
}

TEST_CASE("window edge grip: the bar of a window below moves it, as the system delivers the press",
          "[app][window_edges]") {
    Workspace workspace;
    workspace.activate();
    QMdiSubWindow* below = workspace.window(QRect(100, 100, 300, 200), Qt::ClickFocus);
    QMdiSubWindow* above = workspace.window(QRect(300, 160, 300, 200), Qt::ClickFocus);
    REQUIRE(workspace.area.activeSubWindow() == above);
    // The middle of the lower window's bar, which the upper window does not cover.
    const QPoint bar(180, 100 + below->contentsMargins().top() / 2);
    REQUIRE(workspace.grip.grip_at(bar).window == nullptr);
    // The pointer comes over the bar, which lets the window choose what a press does there, once
    // it has settled after being resized: it then shows a pointer of its own.
    REQUIRE(starbench::app::test::wait_until([&] {
        workspace.system_move(bar + QPoint(12, 0));
        workspace.system_move(bar);
        return below->testAttribute(Qt::WA_SetCursor);
    }));
    workspace.system_press(bar);
    CHECK(workspace.area.activeSubWindow() == below);
    for (int step = 1; step <= 4; ++step) {
        workspace.system_move(bar + QPoint(-10, 5) * step);
    }
    workspace.system_release(bar + QPoint(-40, 20));
    CHECK(below->geometry() == QRect(60, 120, 300, 200));
    CHECK(workspace.area.subWindowList(QMdiArea::StackingOrder).constLast() == below);
}
