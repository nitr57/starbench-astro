// SPDX-License-Identifier: GPL-3.0-or-later

// Floating windows of the workspace snap to each other and to the edges of the workspace while
// they are moved or resized.
//
// An edge of a window being dragged that comes within `distance` pixels of an edge of another
// window, or of an edge of the visible workspace, jumps flush to it: its left edge to the other's
// right edge (the windows side by side) or to its left edge (lined up), its right edge to the
// other's left or right edge, and the same for the top and bottom edges; across and up and down
// each on its own, the nearest edge winning. Another window counts only where it lies beside the
// edge, its extent along that edge overlapping the dragged window's give or take the distance, so
// that a window far above does not pull at a window's side. A window moved by its bar snaps with
// all its edges; a window resized from its band (window_edge_grip.h) only with the edges that
// move, within its least and greatest size. Holding Shift while dragging leaves the window where
// the pointer puts it: many desktops take Alt with a press of the mouse for moving the whole main
// window, and Shift does nothing else to a window being dragged.
//
// The pointer always decides: the window is first put where the drag puts it and then snapped,
// at every movement anew, so moving on beyond the distance lets go of an edge at once.
//
// What snaps to what: a window that is not minimised to the shown windows that are neither
// minimised nor maximised; a minimised window, which MinimisedWindows moves, to the other
// minimised windows; both to the edges of the visible workspace. The process icons are no
// windows and lie anywhere; they do not count. Neither do the tool windows
// (floating_process_window.h): they lie over the images wherever the pointer puts them, snap to
// nothing while the workspace holds them or they float, and no image window snaps to one.
//
// The workspace moves a window by its bar itself (QMdiSubWindow), at every movement of the
// pointer to the place of the press plus the movement. This object follows a press on the bar
// with the left button to its release and puts the window where it snaps whenever it moves in
// between; the next movement starts from the pointer again.

#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>

#include <span>
#include <vector>

class QMdiArea;
class QMdiSubWindow;

namespace starbench::app {

class WindowSnap : public QObject {
    Q_OBJECT

  public:
    /// How close, in pixels, an edge comes to another before it jumps onto it.
    static constexpr int distance = 8;
    /// Held while dragging, the window does not snap.
    static constexpr Qt::KeyboardModifier free_modifier = Qt::ShiftModifier;

    /// The frame wanted for a window moved as a whole, snapped: shifted by at most `distance`
    /// across and up or down, its size unchanged. others are the frames it snaps to, area the
    /// visible workspace, all in the same coordinates.
    [[nodiscard]] static QRect snap_move(const QRect& wanted, std::span<const QRect> others,
                                         const QRect& area);
    /// The frame wanted for a window resized by the edges, with those edges snapped and the
    /// others where they are.
    [[nodiscard]] static QRect snap_resize(const QRect& wanted, Qt::Edges edges,
                                           std::span<const QRect> others, const QRect& area);

    /// Whether the window is one of those that snap: every window of the workspace but one that
    /// holds a tool window.
    [[nodiscard]] static bool snaps(const QMdiSubWindow& window);
    /// The frames of the windows the window snaps to in its workspace (see the top of this file).
    [[nodiscard]] static std::vector<QRect> others_of(const QMdiSubWindow& window);
    /// The visible workspace of the window, in the coordinates of its frame; empty without one.
    [[nodiscard]] static QRect area_of(const QMdiSubWindow& window);
    /// Whether a drag with these keys held snaps.
    [[nodiscard]] static bool snaps(Qt::KeyboardModifiers modifiers) {
        return !modifiers.testFlag(free_modifier);
    }

    explicit WindowSnap(QMdiArea& workspace, QObject* parent = nullptr);
    ~WindowSnap() override;

    WindowSnap(const WindowSnap&) = delete;
    WindowSnap& operator=(const WindowSnap&) = delete;
    WindowSnap(WindowSnap&&) = delete;
    WindowSnap& operator=(WindowSnap&&) = delete;

    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void watch(QMdiSubWindow& window);

    QMdiArea& workspace_;
    /// The window pressed by its bar, until the button comes up, and the keys held at the last
    /// movement of the pointer.
    QPointer<QMdiSubWindow> moved_;
    Qt::KeyboardModifiers modifiers_;
    /// While this object moves the window itself.
    bool placing_ = false;
};

} // namespace starbench::app
