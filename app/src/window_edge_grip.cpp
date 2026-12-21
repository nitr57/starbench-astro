// SPDX-License-Identifier: GPL-3.0-or-later

#include "window_edge_grip.h"

#include "window_snap.h"

#include <QCoreApplication>
#include <QCursor>
#include <QEnterEvent>
#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QWidget>
#include <QWindow>

#include <algorithm>

namespace starbench::app {

namespace {

/// The least size a window can be given: what it asks for and what its contents need.
QSize least_size(const QMdiSubWindow& window) {
    return window.minimumSize().expandedTo(window.minimumSizeHint());
}

/// The greatest size a window can be given, never below its least size.
QSize greatest_size(const QMdiSubWindow& window) {
    return window.maximumSize().expandedTo(least_size(window));
}

Qt::CursorShape shape_for(Qt::Edges edges) {
    const bool left = edges.testFlag(Qt::LeftEdge);
    const bool right = edges.testFlag(Qt::RightEdge);
    const bool top = edges.testFlag(Qt::TopEdge);
    const bool bottom = edges.testFlag(Qt::BottomEdge);
    if ((left && top) || (right && bottom)) {
        return Qt::SizeFDiagCursor;
    }
    if ((right && top) || (left && bottom)) {
        return Qt::SizeBDiagCursor;
    }
    return left || right ? Qt::SizeHorCursor : Qt::SizeVerCursor;
}

} // namespace

WindowEdgeGrip::WindowEdgeGrip(QMdiArea& workspace, QObject* parent)
    : QObject(parent), workspace_(workspace) {
    // The band lies over whatever is beside a window, so the events of every widget are looked
    // at; those that are not pointer events of the workspace pass at once.
    QCoreApplication::instance()->installEventFilter(this);
}

WindowEdgeGrip::~WindowEdgeGrip() { show_edges({}); }

bool WindowEdgeGrip::in_workspace(const QObject* watched) const {
    if (watched == nullptr || !watched->isWidgetType()) {
        return false;
    }
    const auto* widget = static_cast<const QWidget*>(watched);
    const QWidget* viewport = workspace_.viewport();
    return widget == viewport || viewport->isAncestorOf(widget);
}

WindowEdgeGrip::Grip WindowEdgeGrip::grip_at(QPoint viewport_point) const {
    if (!workspace_.viewport()->rect().contains(viewport_point)) {
        return {};
    }
    const QList<QMdiSubWindow*> windows = workspace_.subWindowList(QMdiArea::StackingOrder);
    const int x = viewport_point.x();
    const int y = viewport_point.y();
    // From the topmost window down: the first window at the point, or with its band there,
    // decides.
    for (auto it = windows.crbegin(); it != windows.crend(); ++it) {
        QMdiSubWindow* window = *it;
        if (!window->isVisible()) {
            continue;
        }
        if (window->isMaximized()) {
            // It covers the workspace, and with it every band below.
            return {};
        }
        const QRect frame = window->geometry();
        const bool minimised_or_shaded = window->isMinimized() || window->isShaded();
        const bool near_left = x < frame.left() + inside;
        const bool near_right = x > frame.right() - inside;
        const bool near_top = y < frame.top() + inside;
        const bool near_bottom = y > frame.bottom() - inside;
        if (frame.contains(viewport_point)) {
            // The window shown here: its band along the frame, or else nothing below it.
            if (minimised_or_shaded || !(near_left || near_right || near_top || near_bottom)) {
                return {};
            }
        } else if (minimised_or_shaded ||
                   !frame.adjusted(-band, -band, band, band).contains(viewport_point)) {
            continue;
        }
        const bool across_edge = near_top || near_bottom;
        const bool along_edge = near_left || near_right;
        Qt::Edges edges;
        if (near_left || (across_edge && x < frame.left() + corner_reach)) {
            edges |= Qt::LeftEdge;
        } else if (near_right || (across_edge && x > frame.right() - corner_reach)) {
            edges |= Qt::RightEdge;
        }
        if (near_top || (along_edge && y < frame.top() + corner_reach)) {
            edges |= Qt::TopEdge;
        } else if (near_bottom || (along_edge && y > frame.bottom() - corner_reach)) {
            edges |= Qt::BottomEdge;
        }
        // A window whose width or height is fixed keeps it, and so does one that has the size of
        // its contents (the flag that keeps the workspace from resizing it from its frame).
        if (window->windowFlags().testFlag(Qt::MSWindowsFixedSizeDialogHint)) {
            return {};
        }
        const QSize least = least_size(*window);
        const QSize greatest = greatest_size(*window);
        if (least.width() >= greatest.width()) {
            edges &= ~Qt::Edges(Qt::LeftEdge | Qt::RightEdge);
        }
        if (least.height() >= greatest.height()) {
            edges &= ~Qt::Edges(Qt::TopEdge | Qt::BottomEdge);
        }
        if (edges == Qt::Edges()) {
            return {};
        }
        return {window, edges};
    }
    return {};
}

WindowEdgeGrip::Grip WindowEdgeGrip::grip_for(const QObject* receiver,
                                              QPoint viewport_point) const {
    const Grip grip = grip_at(viewport_point);
    if (grip.window == nullptr || !receiver->isWidgetType()) {
        return grip;
    }
    // Beyond its frame, an event that the window itself or something in it receives is not one
    // of its band: the window follows the pointer there while a button is held.
    const auto* widget = static_cast<const QWidget*>(receiver);
    if ((widget == grip.window || grip.window->isAncestorOf(widget)) &&
        !grip.window->geometry().contains(viewport_point)) {
        return {};
    }
    return grip;
}

bool WindowEdgeGrip::press(const QObject* receiver, const QMouseEvent& mouse) {
    // With another button held something else is being dragged.
    if (mouse.button() != Qt::LeftButton || mouse.buttons() != Qt::LeftButton) {
        return false;
    }
    const QPoint global = mouse.globalPosition().toPoint();
    const QWidget* widget = nullptr;
    if (receiver->isWidgetType()) {
        widget = static_cast<const QWidget*>(receiver);
    } else {
        // The main window's QWindow, before Qt gives the focus to the widget under the pointer
        // (window_edge_grip.h): the widget that would get the press.
        QWidget* top = workspace_.window();
        if (receiver != top->windowHandle()) {
            return false;
        }
        widget = top->childAt(top->mapFromGlobal(global));
        if (widget == nullptr) {
            widget = top;
        }
    }
    if (!in_workspace(widget)) {
        return false;
    }
    const QPoint point = workspace_.viewport()->mapFromGlobal(global);
    const Grip grip = grip_for(widget, point);
    if (grip.window == nullptr) {
        return false;
    }
    if (mouse.type() == QEvent::MouseButtonPress) {
        begin(grip, point);
    }
    // What lies under the band gets neither the click nor the second click of two.
    return true;
}

void WindowEdgeGrip::show_edges(Qt::Edges edges) {
    if (edges == Qt::Edges()) {
        if (cursor_shown_) {
            QGuiApplication::restoreOverrideCursor();
            cursor_shown_ = false;
        }
        return;
    }
    const QCursor cursor(shape_for(edges));
    if (cursor_shown_) {
        QGuiApplication::changeOverrideCursor(cursor);
    } else {
        QGuiApplication::setOverrideCursor(cursor);
        cursor_shown_ = true;
    }
}

void WindowEdgeGrip::begin(const Grip& grip, QPoint viewport_point) {
    dragged_ = grip.window;
    edges_ = grip.edges;
    start_point_ = viewport_point;
    start_geometry_ = grip.window->geometry();
    show_edges(edges_);
    // As a click on its frame does: the window comes to the front.
    workspace_.setActiveSubWindow(grip.window);
}

void WindowEdgeGrip::drag_to(QPoint viewport_point, Qt::KeyboardModifiers modifiers) {
    if (dragged_.isNull()) {
        return;
    }
    // An edge follows the pointer no further than the workspace shows.
    const QRect area = workspace_.viewport()->rect();
    const QPoint point(std::clamp(viewport_point.x(), area.left(), area.right()),
                       std::clamp(viewport_point.y(), area.top(), area.bottom()));
    const QPoint moved = point - start_point_;
    const QSize least = least_size(*dragged_);
    const QSize greatest = greatest_size(*dragged_);
    QRect frame = start_geometry_;
    if (edges_.testFlag(Qt::LeftEdge)) {
        const int end = frame.left() + frame.width();
        frame.setLeft(
            std::clamp(frame.left() + moved.x(), end - greatest.width(), end - least.width()));
    } else if (edges_.testFlag(Qt::RightEdge)) {
        frame.setWidth(std::clamp(frame.width() + moved.x(), least.width(), greatest.width()));
    }
    if (edges_.testFlag(Qt::TopEdge)) {
        const int end = frame.top() + frame.height();
        frame.setTop(
            std::clamp(frame.top() + moved.y(), end - greatest.height(), end - least.height()));
    } else if (edges_.testFlag(Qt::BottomEdge)) {
        frame.setHeight(std::clamp(frame.height() + moved.y(), least.height(), greatest.height()));
    }
    if (WindowSnap::snaps(modifiers) && WindowSnap::snaps(*dragged_)) {
        // The moving edges snap where the size stays within the window's bounds.
        const QRect snapped = WindowSnap::snap_resize(
            frame, edges_, WindowSnap::others_of(*dragged_), WindowSnap::area_of(*dragged_));
        if (snapped.width() >= least.width() && snapped.width() <= greatest.width()) {
            frame.setLeft(snapped.left());
            frame.setRight(snapped.right());
        }
        if (snapped.height() >= least.height() && snapped.height() <= greatest.height()) {
            frame.setTop(snapped.top());
            frame.setBottom(snapped.bottom());
        }
    }
    if (frame != dragged_->geometry()) {
        dragged_->setGeometry(frame);
    }
}

void WindowEdgeGrip::end(bool keep) {
    if (!keep && !dragged_.isNull()) {
        dragged_->setGeometry(start_geometry_);
    }
    dragged_.clear();
    edges_ = {};
    show_edges({});
}

bool WindowEdgeGrip::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (edges_ != Qt::Edges()) {
        // A resize is under way. The window may have been closed meanwhile.
        if (dragged_.isNull()) {
            end(false);
            return false;
        }
        switch (type) {
        case QEvent::ShortcutOverride:
        case QEvent::KeyPress:
            if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
                // Taken as a key, so that no command bound to Escape runs instead.
                if (type == QEvent::KeyPress) {
                    end(false);
                }
                event->accept();
                return true;
            }
            return false;
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseButtonRelease: {
            // Taken where the window system delivers it, so that no widget under the pointer
            // gets a press or the focus meanwhile; one sent to a widget directly, there.
            const bool from_system = watched == workspace_.window()->windowHandle();
            if (!from_system && !watched->isWidgetType()) {
                return false;
            }
            const auto* mouse = static_cast<QMouseEvent*>(event);
            const QPoint point =
                workspace_.viewport()->mapFromGlobal(mouse->globalPosition().toPoint());
            if (type == QEvent::MouseMove) {
                drag_to(point, mouse->modifiers());
            } else if (type == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton) {
                drag_to(point, mouse->modifiers());
                end(true);
                if (!from_system) {
                    show_edges(grip_for(watched, point).edges);
                }
            }
            return true;
        }
        default:
            return false;
        }
    }

    switch (type) {
    case QEvent::MouseMove:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (type != QEvent::MouseMove) {
            return press(watched, *mouse);
        }
        if (!watched->isWidgetType()) {
            return false;
        }
        if (!in_workspace(watched)) {
            show_edges({});
            return false;
        }
        const QPoint point =
            workspace_.viewport()->mapFromGlobal(mouse->globalPosition().toPoint());
        // With a button down something else is being dragged across the band.
        show_edges(mouse->buttons() == Qt::NoButton ? grip_for(watched, point).edges : Qt::Edges());
        return false;
    }
    case QEvent::Enter: {
        if (!watched->isWidgetType()) {
            return false;
        }
        // Not every widget reports where the pointer moves, but each reports that it came.
        const auto* enter = static_cast<QEnterEvent*>(event);
        const QPoint point =
            workspace_.viewport()->mapFromGlobal(enter->globalPosition().toPoint());
        show_edges(in_workspace(watched) && QGuiApplication::mouseButtons() == Qt::NoButton
                       ? grip_for(watched, point).edges
                       : Qt::Edges());
        return false;
    }
    case QEvent::Leave:
        if (watched == workspace_.window()) {
            show_edges({});
        }
        return false;
    default:
        return false;
    }
}

} // namespace starbench::app
