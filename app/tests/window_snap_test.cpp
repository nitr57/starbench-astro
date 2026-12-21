// SPDX-License-Identifier: GPL-3.0-or-later

// Floating windows snapping to each other and to the edges of the workspace (window_snap.h):
// the rule on frames (side by side, lined up, both directions on their own, only windows beside
// the edge, the nearest line, the workspace's edges, how far), and in a workspace: moving a
// window by its bar, letting go beyond the distance, Shift switching it off, resizing from the
// band, and minimised windows among themselves. Pointer events are sent to the widgets directly,
// as the other tests of the floating windows do.

#include "app_test_support.h"
#include "minimised_windows.h"
#include "window_edge_grip.h"
#include "window_snap.h"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QStyle>
#include <QWidget>

#include <vector>

using starbench::app::MinimisedWindows;
using starbench::app::WindowEdgeGrip;
using starbench::app::WindowSnap;

namespace {

const QRect area(0, 0, 800, 600);
/// A window to snap to: left 300, right 499, top 200, bottom 349.
const QRect other(300, 200, 200, 150);

QRect moved(const QRect& wanted, const std::vector<QRect>& others = {other}) {
    return WindowSnap::snap_move(wanted, others, area);
}

/// A workspace of 800 x 600 on the offscreen platform, with the band along its windows and
/// snapping.
struct Workspace {
    Workspace() {
        area.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area.resize(800, 600);
        area.show();
        settle();
    }

    static void settle() {
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
        }
    }

    QMdiSubWindow* window(const QRect& frame) {
        auto* contents = new QWidget;
        contents->setMinimumSize(120, 80);
        QMdiSubWindow* sub = area.addSubWindow(contents);
        sub->show();
        sub->setGeometry(frame);
        settle();
        return sub;
    }

    /// Sends a pointer event at a point of the screen to the widget, as the pointer does.
    static void send(QWidget& widget, QEvent::Type type, QPoint global, Qt::MouseButton button,
                     Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers) {
        const QPoint local = widget.mapFromGlobal(global);
        QMouseEvent event(type, QPointF(local), QPointF(global), button, buttons, modifiers);
        QApplication::sendEvent(&widget, &event);
    }

    /// Presses the left button on the label of the window's bar, the pointer having come there.
    void press_bar(QMdiSubWindow& sub) {
        const QPoint label(sub.width() / 2, sub.contentsMargins().top() / 2);
        REQUIRE(MinimisedWindows::bar_part_at(sub, label) == QStyle::SC_TitleBarLabel);
        pressed = &sub;
        start = sub.mapToGlobal(label);
        // The window chooses what a press does from the pointer moving over it, once it has
        // settled after being resized: it then shows a pointer of its own.
        REQUIRE(starbench::app::test::wait_until([&] {
            send(sub, QEvent::MouseMove, start, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            return sub.testAttribute(Qt::WA_SetCursor);
        }));
        send(sub, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    }
    /// Moves the pointer, with the button held, to the place of the press plus the offset.
    void drag_by(QPoint offset, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        send(*pressed, QEvent::MouseMove, start + offset, Qt::NoButton, Qt::LeftButton, modifiers);
    }
    void release_by(QPoint offset, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        send(*pressed, QEvent::MouseButtonRelease, start + offset, Qt::LeftButton, Qt::NoButton,
             modifiers);
        settle();
    }

    /// A pointer event at a point of the viewport, sent to the viewport (the band).
    void band(QEvent::Type type, QPoint point, Qt::MouseButton button, Qt::MouseButtons buttons,
              Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QWidget* viewport = area.viewport();
        send(*viewport, type, viewport->mapToGlobal(point), button, buttons, modifiers);
    }

    QMdiArea area;
    WindowEdgeGrip grip{area};
    WindowSnap snap{area};
    QMdiSubWindow* pressed = nullptr;
    QPoint start;
};

} // namespace

TEST_CASE("window snap: an edge within the distance jumps onto the edge of another window",
          "[app][window_snap]") {
    const int distance = WindowSnap::distance;
    REQUIRE(distance == 8);

    // Side by side, right of the other: 5, 8 and 9 pixels apart.
    CHECK(moved(QRect(505, 220, 100, 80)) == QRect(500, 220, 100, 80));
    CHECK(moved(QRect(500 + distance, 220, 100, 80)) == QRect(500, 220, 100, 80));
    CHECK(moved(QRect(500 + distance + 1, 220, 100, 80)) == QRect(509, 220, 100, 80));
    // Left of it, its right edge flush with the other's left edge.
    CHECK(moved(QRect(194, 220, 100, 80)) == QRect(200, 220, 100, 80));
    // Its right edge lined up with the other's right edge.
    CHECK(moved(QRect(404, 220, 100, 80)) == QRect(400, 220, 100, 80));
    // Below it, both ways at once and each on its own: the top to the other's bottom, the left
    // edge lined up with the other's left edge.
    CHECK(moved(QRect(306, 352, 100, 80)) == QRect(300, 350, 100, 80));
    CHECK(moved(QRect(330, 352, 100, 80)) == QRect(330, 350, 100, 80));
    // Above it, the bottom to the other's top.
    CHECK(moved(QRect(330, 113, 100, 80)) == QRect(330, 120, 100, 80));
}

TEST_CASE("window snap: only windows beside the edge count, and the nearest line wins",
          "[app][window_snap]") {
    // Far below the other window, a side does not snap to its side.
    CHECK(moved(QRect(505, 450, 100, 80)) == QRect(505, 450, 100, 80));
    // Just below its corner (within the distance), it does.
    CHECK(moved(QRect(505, 355, 100, 80)) == QRect(500, 350, 100, 80));
    // Two lines within the distance: the nearer one.
    const QRect second(495, 360, 100, 100);
    CHECK(moved(QRect(497, 340, 100, 80), {other, second}) == QRect(495, 340, 100, 80));
    CHECK(moved(QRect(498, 340, 100, 80), {other, second}) == QRect(500, 340, 100, 80));
}

TEST_CASE("window snap: the edges of the workspace", "[app][window_snap]") {
    CHECK(moved(QRect(6, 515, 100, 80), {}) == QRect(0, 520, 100, 80));
    CHECK(moved(QRect(-5, -7, 100, 80), {}) == QRect(0, 0, 100, 80));
    CHECK(moved(QRect(695, 30, 100, 80), {}) == QRect(700, 30, 100, 80));
    CHECK(moved(QRect(691, 30, 100, 80), {}) == QRect(691, 30, 100, 80));
}

TEST_CASE("window snap: resizing snaps only the edges that move", "[app][window_snap]") {
    const std::vector<QRect> others{other};
    // The right edge 4 pixels short of the other's left edge.
    const QRect wanted(100, 220, 196, 80);
    CHECK(WindowSnap::snap_resize(wanted, Qt::RightEdge, others, area) == QRect(100, 220, 200, 80));
    CHECK(WindowSnap::snap_resize(wanted, Qt::LeftEdge, others, area) == wanted);
    // The top edge 4 pixels below the other's bottom; the bottom edge stays.
    const QRect tall(100, 354, 196, 80);
    CHECK(WindowSnap::snap_resize(tall, Qt::TopEdge, others, area) == QRect(100, 350, 196, 84));
    // A corner: both of its edges, the right one to the other, the bottom one to the workspace.
    const QRect corner(100, 300, 196, 295);
    CHECK(WindowSnap::snap_resize(corner, Qt::RightEdge | Qt::BottomEdge, others, area) ==
          QRect(100, 300, 200, 300));
}

TEST_CASE("window snap: a window moved by its bar snaps, lets go beyond the distance, and not "
          "with Shift",
          "[app][window_snap]") {
    Workspace workspace;
    QMdiSubWindow* moving = workspace.window(QRect(100, 100, 300, 200));
    QMdiSubWindow* fixed = workspace.window(QRect(500, 100, 200, 200));
    REQUIRE(moving->geometry() == QRect(100, 100, 300, 200));
    workspace.press_bar(*moving);

    // Its right edge 5 pixels short of the other's left edge, 6 pixels lower: flush beside it
    // and lined up with its top.
    workspace.drag_by({95, 6});
    CHECK(moving->geometry() == QRect(200, 100, 300, 200));
    // On, 8 pixels short: still.
    workspace.drag_by({92, 6});
    CHECK(moving->geometry() == QRect(200, 100, 300, 200));
    // 9 pixels short and 9 lower: the pointer has it again.
    workspace.drag_by({91, 9});
    CHECK(moving->geometry() == QRect(191, 109, 300, 200));
    // Back within the distance, and with Shift held where the pointer puts it.
    workspace.drag_by({95, 6});
    CHECK(moving->geometry() == QRect(200, 100, 300, 200));
    workspace.drag_by({95, 6}, Qt::ShiftModifier);
    workspace.drag_by({96, 6}, Qt::ShiftModifier);
    CHECK(moving->geometry() == QRect(196, 106, 300, 200));
    // To the left edge of the workspace, 6 pixels short of it.
    workspace.drag_by({-94, 30});
    CHECK(moving->geometry() == QRect(0, 130, 300, 200));
    workspace.release_by({-94, 30});
    CHECK(moving->geometry() == QRect(0, 130, 300, 200));
    // The other window stayed where it was; moving the pointer on moves nothing.
    CHECK(fixed->geometry() == QRect(500, 100, 200, 200));
    Workspace::send(*moving, QEvent::MouseMove, workspace.start + QPoint(40, 40), Qt::NoButton,
                    Qt::NoButton, Qt::NoModifier);
    CHECK(moving->geometry() == QRect(0, 130, 300, 200));
}

TEST_CASE("window snap: a moved window does not snap to minimised windows", "[app][window_snap]") {
    Workspace workspace;
    QMdiSubWindow* moving = workspace.window(QRect(100, 100, 300, 200));
    QMdiSubWindow* minimised = workspace.window(QRect(500, 100, 200, 200));
    minimised->showMinimized();
    Workspace::settle();
    REQUIRE(minimised->isMinimized());
    const QRect bar = minimised->geometry();
    REQUIRE(bar.left() < 300);
    REQUIRE(bar.top() > 400);
    workspace.press_bar(*moving);
    // The bottom edge 5 pixels above the minimised window's top edge.
    const int to_bar = bar.top() - 1 - 5 - 299;
    workspace.drag_by({40, to_bar});
    workspace.release_by({40, to_bar});
    CHECK(moving->geometry() == QRect(140, 100 + to_bar, 300, 200));
}

TEST_CASE("window snap: an edge resized from the band snaps, and not with Shift",
          "[app][window_snap]") {
    Workspace workspace;
    QMdiSubWindow* resized = workspace.window(QRect(100, 100, 300, 200));
    workspace.window(QRect(500, 100, 200, 200));
    const QPoint start(resized->geometry().right() + 3, 200);
    workspace.band(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    REQUIRE(workspace.grip.resizing());
    // The right edge 8 pixels short of the other's left edge: flush with it.
    workspace.band(QEvent::MouseMove, start + QPoint(92, 0), Qt::NoButton, Qt::LeftButton);
    CHECK(resized->geometry() == QRect(100, 100, 400, 200));
    // 10 pixels short: where the pointer puts it.
    workspace.band(QEvent::MouseMove, start + QPoint(90, 0), Qt::NoButton, Qt::LeftButton);
    CHECK(resized->geometry() == QRect(100, 100, 390, 200));
    // With Shift: likewise within the distance.
    workspace.band(QEvent::MouseMove, start + QPoint(95, 0), Qt::NoButton, Qt::LeftButton,
                   Qt::ShiftModifier);
    CHECK(resized->geometry() == QRect(100, 100, 395, 200));
    workspace.band(QEvent::MouseButtonRelease, start + QPoint(96, 0), Qt::LeftButton, Qt::NoButton);
    CHECK(resized->geometry() == QRect(100, 100, 400, 200));

    // The bottom edge onto the workspace's lower edge.
    const QPoint bottom(200, resized->geometry().bottom() + 3);
    workspace.band(QEvent::MouseButtonPress, bottom, Qt::LeftButton, Qt::LeftButton);
    REQUIRE(workspace.grip.resizing());
    workspace.band(QEvent::MouseMove, bottom + QPoint(0, 294), Qt::NoButton, Qt::LeftButton);
    workspace.band(QEvent::MouseButtonRelease, bottom + QPoint(0, 294), Qt::LeftButton,
                   Qt::NoButton);
    CHECK(resized->geometry() == QRect(100, 100, 400, 500));
}

TEST_CASE("window snap: minimised windows snap to each other", "[app][window_snap]") {
    Workspace workspace;
    MinimisedWindows minimised(workspace.area);
    QMdiSubWindow* first = workspace.window(QRect(100, 100, 300, 200));
    QMdiSubWindow* second = workspace.window(QRect(200, 150, 300, 200));
    first->showMinimized();
    Workspace::settle();
    second->showMinimized();
    Workspace::settle();
    // Each lies where its bar was; the first goes far from the second for what follows.
    minimised.move_to(*first, QPoint(600, 300));
    REQUIRE(first->pos() == QPoint(600, 300));
    minimised.move_to(*second, QPoint(100, 100));
    REQUIRE(second->pos() == QPoint(100, 100));
    const QRect bar = first->geometry();
    const QSize size = second->size();
    REQUIRE(bar.left() > 100 + size.width() + 20);

    // Dragged by its bar to 5 pixels left of the first and 3 pixels above it: flush beside it,
    // lined up with it.
    const QPoint label(size.width() / 3, second->contentsMargins().top() / 2);
    REQUIRE(MinimisedWindows::bar_part_at(*second, label) == QStyle::SC_TitleBarLabel);
    const QPoint start = second->mapToGlobal(label);
    const QPoint wanted(bar.left() - 5 - size.width(), bar.top() - 3);
    const QPoint offset = wanted - QPoint(100, 100);
    Workspace::send(*second, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton,
                    Qt::NoModifier);
    Workspace::send(*second, QEvent::MouseMove, start + offset / 2, Qt::NoButton, Qt::LeftButton,
                    Qt::NoModifier);
    Workspace::send(*second, QEvent::MouseMove, start + offset, Qt::NoButton, Qt::LeftButton,
                    Qt::NoModifier);
    CHECK(second->geometry().right() == bar.left() - 1);
    CHECK(second->y() == bar.top());
    // With Shift where the pointer puts it.
    Workspace::send(*second, QEvent::MouseMove, start + offset, Qt::NoButton, Qt::LeftButton,
                    Qt::ShiftModifier);
    CHECK(second->pos() == wanted);
    Workspace::send(*second, QEvent::MouseButtonRelease, start + offset, Qt::LeftButton,
                    Qt::NoButton, Qt::ShiftModifier);
    Workspace::settle();
    CHECK(second->pos() == wanted);
    CHECK(minimised.place(*second) == wanted);
}
