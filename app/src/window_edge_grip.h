// SPDX-License-Identifier: GPL-3.0-or-later

// Resizing the floating windows of the workspace from a band along their frame.
//
// The frame of a floating window is one pixel wide, which is a line to look at and not a place
// to grab. Along the frame of every window that is neither minimised nor maximised lies a band
// that is not drawn, `band` pixels outside the frame and `inside` pixels within it (the frame's
// line among them), 11 pixels in all: there the pointer shows which edges it would move, and
// dragging with the left button resizes the window, within its least and greatest size, the
// moving edges snapping to other windows and the workspace's edges (window_snap.h). A window
// that has the size of its contents (Qt::MSWindowsFixedSizeDialogHint, which keeps the
// workspace from resizing it from its frame as well) has no band. Near a corner both edges of
// the corner move. Where windows overlap, the band belongs to the topmost window at that place,
// and a window lying over a band hides it. Escape puts the size back while dragging. The part
// within the frame stays where the band outside cannot be reached: at the edge of the
// workspace, to which windows snap.
//
// What lies under the band outside (the empty workspace, an icon, a window below) does not get
// the click. That needs the press before any widget gets it: Qt gives the keyboard focus to the
// widget under the pointer before the application's event filters see a press, and a window
// below that gets the focus becomes the active one and comes to the front, over the band. The
// press is therefore taken where the window system delivers it, at the main window's QWindow;
// a press sent to a widget directly is looked at there too. A press on the band makes its
// window the active one and starts the resize at once.

#pragma once

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>

class QMdiArea;
class QMdiSubWindow;
class QMouseEvent;

namespace starbench::app {

class WindowEdgeGrip : public QObject {
    Q_OBJECT

  public:
    /// Width of the band outside the frame of a window, in pixels.
    static constexpr int band = 8;
    /// Width of the band within the frame of a window, its line included, in pixels.
    static constexpr int inside = 3;
    /// Along an edge, a point this close to a corner moves both edges of the corner.
    static constexpr int corner_reach = 18;

    /// A window and those of its edges that a point of the band moves; no window where there is
    /// no band.
    struct Grip {
        QMdiSubWindow* window = nullptr;
        Qt::Edges edges;
    };

    explicit WindowEdgeGrip(QMdiArea& workspace, QObject* parent = nullptr);
    ~WindowEdgeGrip() override;

    WindowEdgeGrip(const WindowEdgeGrip&) = delete;
    WindowEdgeGrip& operator=(const WindowEdgeGrip&) = delete;
    WindowEdgeGrip(WindowEdgeGrip&&) = delete;
    WindowEdgeGrip& operator=(WindowEdgeGrip&&) = delete;

    /// What the band does at a point of the workspace's viewport.
    [[nodiscard]] Grip grip_at(QPoint viewport_point) const;

    /// Whether a window is being resized at the moment.
    [[nodiscard]] bool resizing() const noexcept { return !dragged_.isNull(); }

    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// Whether the widget is the viewport of the workspace or lies in it.
    [[nodiscard]] bool in_workspace(const QObject* watched) const;
    /// What the band does for an event at a point of the viewport that receiver gets.
    [[nodiscard]] Grip grip_for(const QObject* receiver, QPoint viewport_point) const;
    /// A press or the second press of a double click with the left button, received by the
    /// widget, or by the main window's QWindow before any widget; true if the band takes it.
    bool press(const QObject* receiver, const QMouseEvent& mouse);
    void show_edges(Qt::Edges edges);
    void begin(const Grip& grip, QPoint viewport_point);
    void drag_to(QPoint viewport_point, Qt::KeyboardModifiers modifiers);
    void end(bool keep);

    QMdiArea& workspace_;
    /// The window being resized, the edges that move, where the pointer was when the button
    /// went down and the geometry the window had then.
    QPointer<QMdiSubWindow> dragged_;
    Qt::Edges edges_;
    QPoint start_point_;
    QRect start_geometry_;
    /// Whether the pointer currently has the shape this object gave it.
    bool cursor_shown_ = false;
};

} // namespace starbench::app
