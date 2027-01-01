// SPDX-License-Identifier: GPL-3.0-or-later

// The frame of a process window: over the workspace one of the workspace's windows, beside the
// main window or on another screen a window of its own above the main window.
//
// The main window puts every process window it opens into a FloatingProcessWindow
// (MainWindow::open_process_window), and so it does with the other tool windows that are opened
// like process windows (Plate Solve, Combine and Split Channels, Preprocessing:
// MainWindow::open_tool_window). Minimised, the frame goes and the tool window's bar lies on the
// workspace among the minimised image windows (minimised_windows.h); restored from there, it gets
// a frame again where it was (MainWindow::minimise_process_window, restore_process_window). The
// widget inside is the same all the while, with its parameters, its target, its preview and its
// sections; only the frame around it changes.
//
// Two states. A frame that lies wholly within the visible workspace is held by it (held): it is
// the widget of a QMdiSubWindow of the workspace without a frame of its own, so that it stacks
// with the image windows by activation, as they do among themselves: a click on an image brings
// the image in front of it, a click on it brings it back. Every other frame floats (a tool window
// of the main window, below). The frame changes from one state to the other only when it is moved
// (by its bar) or opened, never by itself, and keeps its place on the screen, its size, its look
// and its contents: the contents are never taken out, only the frame is given another parent. A
// held frame floats as soon as a drag takes it beyond the workspace, and a floating frame let go
// wholly within the workspace is held (end of a drag). A frame opened or restored is held where
// it lies within the workspace (show_at); a frame whose height follows its contents counts as
// lying within it where it can be made low enough to fit below its top. Where the system places
// the windows itself (Wayland), the program cannot tell where a frame lies: every frame floats
// there (set_workspace is never given a workspace).
//
// Held, the frame stays where the user put it in the visible workspace (held place): scrolling
// the workspace does not move it, a workspace that becomes smaller moves it in as far as needed
// and lets it back when it grows again, as for minimised windows. Its height follows its contents
// against the lower edge of the workspace, and it is resized from the band of the workspace's
// windows (window_edge_grip.h) where it is resizable (its holder has its fixed size where it is
// not). The workspace never maximises it (the main window switches that off); arranging the
// image windows leaves it alone.
//
// Floating, the frame is a tool window of the main window (Qt::Tool with the main window as its
// parent, which makes the main window its transient parent): the system keeps it above the main
// window and never behind it, not above the windows of other programs, gives it no entry of its
// own in the task bar and closes it with the program, and while it is active the shortcuts of the
// main window's menus and tool bars keep working, as in a floating panel.
//
// In both states it has no frame of the system: it draws the bar and the frame line that the
// workspace draws around its windows, with the style's own title bar (QStyle::CC_TitleBar), so
// that it looks as the image windows and the floating panels do on every system: the symbol of
// its process and the title, brighter and of the title weight with the accent line while it is
// active, the button that minimises it onto the workspace and the one that closes it. There is
// no button to maximise it. A double click on the bar minimises it too, and the bar's menu (a
// click with the right button) minimises and closes it.
//
// The bar moves the window: the window follows the pointer while the left button holds the bar,
// and lies exactly where the pointer puts it. A tool window snaps to nothing, held or floating,
// and the image windows do not snap to it (window_snap.h): it lies over the images, anywhere.
// Where the system does not let programs place their windows or know where they are (Wayland),
// the system moves it instead (QWindow::startSystemMove), and it does not keep its place.
//
// Size. A window that gains from room (ProcessWindow::resizable, or what its opener says) is
// resized from a band of a few pixels inside the frame line: floating, by the window itself
// where it places its windows, and by the system otherwise
// (QWindow::startSystemResize); held, by the workspace's band. Every other one has the size its
// contents need: it has a fixed size, which only the window changes, as its contents ask. A
// resizable window that is no process window, and a process window whose contents take any
// height (the table of Image Header), keep the size the user gives them (keeps_size). The height
// of every other follows the contents (fit_to_contents, which the main window calls when the
// contents ask for another height), no taller than the room between its top and the lower edge
// of its room (room: the visible workspace while held, the screen it is on while floating) as far
// as its contents give way (settings scroll, a plot gets lower): a window that grows stays where
// it is and moves up only by what its contents need at the least, so that its command row stays
// in its room. It is never wider than its room either.
//
// The frame alone settles its height; it tells the system of no height for its width
// (hasHeightForWidth). On Windows, Qt would otherwise hold the system's window at the least height
// its layout gives for the width at every change of size. Where the contents have pages, that is
// the height of the longest page unscrolled (QStackedLayout), far more than the window needs: the
// window opened too high, and when made lower, the system's window stayed high and showed what was
// drawn there before.
//
// Closing. The frame closes its contents first (QWidget::close), so that a window whose work would
// end with it asks, and stays open with its frame if the user says so (running_work.h).
//
// Status tips of its controls reach the status line of the main window, as from a floating panel.

#pragma once

#include <QPointer>
#include <QRect>
#include <QStyle>
#include <QWidget>

#include <optional>

class QKeySequence;
class QMdiArea;
class QMdiSubWindow;
class QScreen;

namespace starbench::app {

class ProcessWindow;

class FloatingProcessWindow : public QWidget {
    Q_OBJECT

  public:
    /// Takes contents in, a process window or another tool window; main_window is the parent
    /// whose tool window it is while it floats. A resizable window is resized by hand; every
    /// other one has the size of its contents. It floats and is not shown yet.
    FloatingProcessWindow(QWidget& contents, bool resizable, QWidget& main_window);
    ~FloatingProcessWindow() override;

    FloatingProcessWindow(const FloatingProcessWindow&) = delete;
    FloatingProcessWindow& operator=(const FloatingProcessWindow&) = delete;
    FloatingProcessWindow(FloatingProcessWindow&&) = delete;
    FloatingProcessWindow& operator=(FloatingProcessWindow&&) = delete;

    /// Never: the frame settles its height itself (see Size at the top of this file).
    /// heightForWidth still gives the height the contents take at a width.
    [[nodiscard]] bool hasHeightForWidth() const override { return false; }

    /// The widget it holds; null once it has been taken away.
    [[nodiscard]] QWidget* contents() const;
    /// The process window it holds, or null when it holds another tool window or none.
    [[nodiscard]] ProcessWindow* process_window() const;
    /// Whether the window keeps the size the user gives it: a resizable window that is no
    /// process window, or a process window whose contents take any height
    /// (ProcessWindow::keeps_size). The height of every other window follows its contents.
    [[nodiscard]] bool keeps_size() const;
    /// Gives the contents up, hidden and without a parent; the window is empty then.
    QWidget* take_contents();
    [[nodiscard]] bool resizable() const noexcept { return resizable_; }
    /// The main window whose tool window it is.
    [[nodiscard]] QWidget& main_window() const noexcept { return main_window_; }

    /// The workspace that holds the frame where it lies within it; without one (Wayland) the
    /// frame always floats.
    void set_workspace(QMdiArea* workspace);
    /// Whether the workspace holds the frame (see the top of this file).
    [[nodiscard]] bool held() const;
    /// The window of the workspace that holds the frame, or null while it floats.
    [[nodiscard]] QMdiSubWindow* holder() const;
    /// The frame on the desktop, in either state.
    [[nodiscard]] QRect frame() const;
    /// Where the frame's height and place are kept: the visible workspace on the desktop while it
    /// is held, the available part of its screen while it floats.
    [[nodiscard]] QRect room() const;
    /// Whether the frame is the active window: floating, the active window of the program; held,
    /// the active window of the workspace while the main window is active.
    [[nodiscard]] bool active() const;
    /// Brings the frame to the front and makes it the active window, in either state.
    void activate();
    /// Shows a frame not shown yet at the frame on the desktop, held where it lies within the
    /// workspace (as far as its height gives way), floating otherwise.
    void show_at(const QRect& frame);
    /// Lets the workspace hold the frame where it is, or float it; nothing if it is in that state
    /// already or cannot be held.
    void hold();
    void float_free();
    /// Whether a frame at this place on the desktop lies within the visible workspace: wholly, or
    /// with leeway where its height follows its contents and gives way.
    [[nodiscard]] bool lies_within_workspace(const QRect& frame, bool with_leeway) const;
    /// Hides the frame and has it deleted (QObject::deleteLater), with the workspace's window
    /// that holds it, without closing it: for a frame whose contents were taken away.
    void dismiss();

    /// The key that minimises the process window in front and restores a minimised one (View ›
    /// Minimise Process Window), as the bar's tooltip and menu name it.
    [[nodiscard]] static QKeySequence minimise_shortcut();
    /// Whether the system moves the program's windows itself, because it does not let the
    /// program place them or tell it where they are (Wayland).
    [[nodiscard]] static bool system_places_windows();
    /// The available part of the screen the frame lies on most, or of the fallback screen.
    [[nodiscard]] static QRect available_room(const QRect& frame, const QScreen* fallback);
    /// The frame moved onto a screen if its bar's start lies on none (a screen that is no
    /// longer there), and kept inside the available part of the screen it is on.
    [[nodiscard]] static QRect onto_screen(QRect frame, const QScreen* fallback);
    /// Replaces the available part of every screen by room, or gives the screens' back with
    /// nothing; for tests, since the offscreen platform has one screen of a fixed size.
    static void set_room_for_tests(std::optional<QRect> room);

    /// The bar along the top, for tests and the tour.
    [[nodiscard]] QWidget& bar() const;
    /// Where a part of the bar lies, in coordinates of the bar: the minimise button
    /// (QStyle::SC_TitleBarMinButton), the close button (QStyle::SC_TitleBarCloseButton) or the
    /// title (QStyle::SC_TitleBarLabel).
    [[nodiscard]] QRect bar_part(QStyle::SubControl part) const;
    /// The part of the bar at a point of the bar, or SC_None.
    [[nodiscard]] QStyle::SubControl bar_part_at(QPoint point) const;
    /// The height of the bar, and the width of the frame line around the rest.
    [[nodiscard]] int bar_height() const;
    static constexpr int frame_line = 1;

    /// Gives the window this frame on the desktop, in either state, also when it has a fixed
    /// size. Held, that is its place in the workspace from then on.
    void set_frame(const QRect& frame);
    /// Moves the frame's top left corner to the point of the desktop, in either state.
    void move_frame(QPoint corner);

  public slots:
    /// Gives the window the size of its contents at its width (wider where they ask for more),
    /// no larger than the available part of its screen, and keeps it there (see the top of this
    /// file).
    void fit_to_contents();

  signals:
    /// The button, a double click on the bar or the bar's menu asks to minimise the window onto
    /// the workspace.
    void minimise_requested();
    /// The window was moved, resized or closed by the user; where it is now is worth
    /// remembering.
    void place_changed();
    /// The workspace took the frame in, or let it float.
    void held_changed(bool held);

  protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void moveEvent(QMoveEvent* event) override;

  private:
    friend class FloatingBar;

    /// Moving by the bar: began at the point of the desktop; to the point, with the keys held;
    /// let go.
    void begin_move(QPoint global);
    void move_to(QPoint global);
    void end_move();
    void show_context_menu(QPoint global);
    /// Where the window is resized from at a point of the desktop (resizable floating windows
    /// only; the workspace's band resizes a held one).
    [[nodiscard]] Qt::Edges edges_at(QPoint global) const;
    void show_resize_cursor(Qt::Edges edges);
    /// The visible workspace on the desktop.
    [[nodiscard]] QRect workspace_room() const;
    /// Puts the holder at the held place, moved in as far as the visible workspace needs.
    void place_held();
    /// Fits the window to its contents once their layouts have settled.
    void queue_fit();
    /// The widget inside that has the keyboard focus, or null.
    [[nodiscard]] QWidget* focus_inside() const;
    /// Gives a widget inside the focus back after a change of state, once the frame is active.
    void give_focus_back(const QPointer<QWidget>& focus);

    QWidget& main_window_;
    QPointer<QMdiArea> workspace_;
    QPointer<QWidget> contents_;
    QWidget* bar_ = nullptr;
    bool resizable_ = false;
    /// Held: where the user put the frame in the visible workspace, in coordinates of the
    /// workspace's viewport, and the holder's size, to tell a resize from the band from a move.
    QPoint held_place_;
    QSize held_size_;
    /// Held, while the workspace is too low for the frame where the user put it: its height there.
    std::optional<int> held_height_;
    /// The frame moves its holder itself.
    bool placing_ = false;
    /// Closed, the frame has closed its holder too (once).
    bool closing_holder_ = false;
    /// The window whose events the frame looks at to be resized from its band.
    QPointer<QObject> filtered_window_;
    /// Moving: the offset of the pointer from the window's corner.
    std::optional<QPoint> move_offset_;
    /// Resizing by hand where the system does not: the edges, where it began.
    Qt::Edges resizing_;
    QPoint resize_from_;
    QRect resize_geometry_;
    bool cursor_shown_ = false;
    /// A fit to the contents is queued (queue_fit).
    bool fit_queued_ = false;
    /// The place where the window was last kept inside its screen, as high as its contents
    /// allow: a window still there counts as inside even where its least height reaches below.
    std::optional<QPoint> kept_inside_;
};

} // namespace starbench::app
