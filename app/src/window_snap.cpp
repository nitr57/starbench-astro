// SPDX-License-Identifier: GPL-3.0-or-later

#include "window_snap.h"

#include "floating_process_window.h"
#include "minimised_windows.h"

#include <QChildEvent>
#include <QEvent>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QStyle>

#include <cstdlib>
#include <optional>

namespace starbench::app {

namespace {

/// The same rectangle with across and up and down exchanged, so that one way of snapping across
/// serves for up and down too.
QRect swapped(const QRect& rect) { return {rect.y(), rect.x(), rect.height(), rect.width()}; }

std::vector<QRect> swapped(std::span<const QRect> rects) {
    std::vector<QRect> result;
    result.reserve(rects.size());
    for (const QRect& rect : rects) {
        result.push_back(swapped(rect));
    }
    return result;
}

/// Where the left and the right edge of a window snap to across.
struct Lines {
    std::vector<int> left;
    std::vector<int> right;
};

Lines lines_across(const QRect& wanted, std::span<const QRect> others, const QRect& area) {
    Lines lines{{area.left()}, {area.right()}};
    for (const QRect& other : others) {
        // Only a window beside the edges, not one far above or below.
        if (other.top() > wanted.bottom() + WindowSnap::distance ||
            other.bottom() < wanted.top() - WindowSnap::distance) {
            continue;
        }
        // Lined up with it, or flush beside it.
        lines.left.push_back(other.left());
        lines.left.push_back(other.right() + 1);
        lines.right.push_back(other.right());
        lines.right.push_back(other.left() - 1);
    }
    return lines;
}

/// The smallest shift, at most the distance either way, that puts the edge onto one of the
/// lines.
std::optional<int> shift_to(int edge, const std::vector<int>& lines) {
    std::optional<int> best;
    for (const int line : lines) {
        const int shift = line - edge;
        if (std::abs(shift) <= WindowSnap::distance &&
            (!best || std::abs(shift) < std::abs(*best))) {
            best = shift;
        }
    }
    return best;
}

QRect move_across(const QRect& wanted, std::span<const QRect> others, const QRect& area) {
    const Lines lines = lines_across(wanted, others, area);
    const std::optional<int> left = shift_to(wanted.left(), lines.left);
    const std::optional<int> right = shift_to(wanted.right(), lines.right);
    std::optional<int> shift = left;
    if (right && (!shift || std::abs(*right) < std::abs(*shift))) {
        shift = right;
    }
    return shift ? wanted.translated(*shift, 0) : wanted;
}

QRect resize_across(const QRect& wanted, Qt::Edges edges, std::span<const QRect> others,
                    const QRect& area) {
    const Lines lines = lines_across(wanted, others, area);
    QRect result = wanted;
    if (edges.testFlag(Qt::LeftEdge)) {
        if (const std::optional<int> shift = shift_to(wanted.left(), lines.left)) {
            result.setLeft(wanted.left() + *shift);
        }
    }
    if (edges.testFlag(Qt::RightEdge)) {
        if (const std::optional<int> shift = shift_to(wanted.right(), lines.right)) {
            result.setRight(wanted.right() + *shift);
        }
    }
    return result;
}

/// The edges across in the frame of the edges up and down, exchanged.
Qt::Edges swapped(Qt::Edges edges) {
    Qt::Edges result;
    if (edges.testFlag(Qt::TopEdge)) {
        result |= Qt::LeftEdge;
    }
    if (edges.testFlag(Qt::BottomEdge)) {
        result |= Qt::RightEdge;
    }
    if (edges.testFlag(Qt::LeftEdge)) {
        result |= Qt::TopEdge;
    }
    if (edges.testFlag(Qt::RightEdge)) {
        result |= Qt::BottomEdge;
    }
    return result;
}

/// Whether the window is minimised and not shaded (a shaded window is a bar at its own place).
bool minimised(const QMdiSubWindow& window) { return window.isMinimized() && !window.isShaded(); }

} // namespace

QRect WindowSnap::snap_move(const QRect& wanted, std::span<const QRect> others, const QRect& area) {
    const QRect across = move_across(wanted, others, area);
    const std::vector<QRect> others_swapped = swapped(others);
    return swapped(move_across(swapped(across), others_swapped, swapped(area)));
}

QRect WindowSnap::snap_resize(const QRect& wanted, Qt::Edges edges, std::span<const QRect> others,
                              const QRect& area) {
    const QRect across = resize_across(wanted, edges, others, area);
    const std::vector<QRect> others_swapped = swapped(others);
    return swapped(resize_across(swapped(across), swapped(edges), others_swapped, swapped(area)));
}

bool WindowSnap::snaps(const QMdiSubWindow& window) {
    return qobject_cast<FloatingProcessWindow*>(window.widget()) == nullptr;
}

std::vector<QRect> WindowSnap::others_of(const QMdiSubWindow& window) {
    std::vector<QRect> others;
    const QMdiArea* workspace = window.mdiArea();
    if (workspace == nullptr || !snaps(window)) {
        return others;
    }
    const bool moved_minimised = minimised(window);
    for (const QMdiSubWindow* other : workspace->subWindowList()) {
        if (other == &window || !other->isVisible() || other->isMaximized() ||
            minimised(*other) != moved_minimised || !snaps(*other)) {
            continue;
        }
        others.push_back(other->geometry());
    }
    return others;
}

QRect WindowSnap::area_of(const QMdiSubWindow& window) {
    const QMdiArea* workspace = window.mdiArea();
    return workspace != nullptr ? workspace->viewport()->rect() : QRect();
}

WindowSnap::WindowSnap(QMdiArea& workspace, QObject* parent)
    : QObject(parent), workspace_(workspace) {
    workspace_.viewport()->installEventFilter(this);
    for (QMdiSubWindow* window : workspace_.subWindowList()) {
        watch(*window);
    }
}

// The workspace may be gone first; Qt forgets an event filter that is destroyed.
WindowSnap::~WindowSnap() = default;

void WindowSnap::watch(QMdiSubWindow& window) {
    // Installing again moves the filter to the front without adding it twice.
    window.installEventFilter(this);
}

bool WindowSnap::eventFilter(QObject* watched, QEvent* event) {
    if (watched == workspace_.viewport()) {
        if (event->type() == QEvent::ChildAdded || event->type() == QEvent::ChildPolished) {
            // A window being made is a QMdiSubWindow only once it is polished.
            if (auto* window =
                    qobject_cast<QMdiSubWindow*>(static_cast<QChildEvent*>(event)->child())) {
                watch(*window);
            }
        }
        return false;
    }
    auto* window = qobject_cast<QMdiSubWindow*>(watched);
    if (window == nullptr) {
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        // Where the workspace starts moving the window: its bar, beside the buttons. A minimised
        // window is moved by MinimisedWindows, a maximised one not at all.
        if (mouse->button() == Qt::LeftButton && mouse->buttons() == Qt::LeftButton &&
            !minimised(*window) && !window->isMaximized() &&
            MinimisedWindows::bar_part_at(*window, mouse->position().toPoint()) ==
                QStyle::SC_TitleBarLabel) {
            moved_ = window;
            modifiers_ = mouse->modifiers();
        }
        return false;
    }
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (moved_ == window) {
            if (mouse->buttons().testFlag(Qt::LeftButton)) {
                modifiers_ = mouse->modifiers();
            } else {
                moved_ = nullptr;
            }
        }
        return false;
    }
    case QEvent::MouseButtonRelease:
        if (moved_ == window && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            moved_ = nullptr;
        }
        return false;
    case QEvent::Move:
        if (moved_ == window && !placing_ && snaps(modifiers_) && snaps(*window)) {
            const QRect wanted = window->geometry();
            const QRect snapped = snap_move(wanted, others_of(*window), area_of(*window));
            if (snapped != wanted) {
                placing_ = true;
                window->move(snapped.topLeft());
                placing_ = false;
            }
        }
        return false;
    case QEvent::WindowStateChange:
    case QEvent::Hide:
        if (moved_ == window) {
            moved_ = nullptr;
        }
        return false;
    default:
        return false;
    }
}

} // namespace starbench::app
