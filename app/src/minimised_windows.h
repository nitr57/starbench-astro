// SPDX-License-Identifier: GPL-3.0-or-later

// Minimised floating windows that stay where the user puts them.
//
// A floating window of the workspace that is minimised stays minimised in the sense of the
// workspace (QMdiSubWindow::isMinimized: its contents are hidden, its bar shows its title and
// the buttons to restore, maximise and close it, the lists of windows and Ctrl+Tab have it), but
// this object, not the workspace, decides where it lies:
// - A window that is minimised stays where its bar was: the top left corner of the minimised
//   window is the top left corner the window had (corner_place). Where another minimised
//   window lies there already, it goes below that one. That is so the first time: minimised
//   again, it goes back to the place it had when it was minimised last, also one the user
//   dragged it to, wherever the restored window was moved or resized to meanwhile. A window whose
//   place on the workspace is not known (a process window that floated beside the workspace) goes
//   to the first free place along the bottom edge of the workspace from the right, row by row
//   upwards (free_place): the process icons fill the bottom from the left.
// - Dragging it with the left button, by its bar (not its buttons) or what it shows below the
//   bar, moves it, snapping to the other minimised windows and the workspace's edges
//   (window_snap.h); that place is its place, also the next time it is minimised from where it
//   lies. It cannot be dragged beyond the edges of the visible workspace.
// - It lies in front of every window that is not minimised, whichever becomes active, comes to
//   the front or opens. Among themselves minimised windows keep their order, except that the
//   one made active comes in front of the others and one minimised comes in front of those
//   minimised before. Restored, a window goes back among the others as the active one. Widgets
//   of the workspace that are no windows keep their place above or below them (the layer of the
//   process icons, process_icon_layer.h, when it is in front).
// - Where it is shown is its place kept inside the visible workspace (shown_place): when the
//   workspace becomes smaller the window moves in as far as needed, and it goes back to its place
//   when the workspace grows again, as the process icons do. Nothing else moves it: not a change
//   of the workspace's size, not other windows being minimised or restored, not scrolling.
// - A double click on it (not on its buttons) restores it; a click with the right button, the
//   menu key or Shift+F10 opens the menu of the window (restore, maximise, stay on top, close,
//   Select All Minimised Windows). Its tooltip gives its whole title, which the bar may cut.
//
// Minimised windows are selected together as the process icons are (process_icon_layer.h), image
// and tool windows alike; only minimised windows are selected, and a window leaves the selection
// when it is restored, closed or shaded. A click on a window, by its bar (not its buttons) or
// what it shows below the bar, selects it alone and makes it active as before; Ctrl+click adds it
// or takes it away, Shift+click adds it. A click on one of several selected windows keeps them
// all while the button is down, so that dragging it drags them all by the same distance (the
// dragged one snaps to the windows not dragged, the others follow it, each kept inside the
// visible workspace), and selects it alone when it is released without a drag. A rubber band of
// the icons' layer selects the windows it touches with the icons (start_band, select_in_band),
// whether the layer lies behind the windows or in front of them; a click on the empty background
// or Escape there clears the selection (clear_selection). The menu of a selected window, while
// several are selected, begins with Restore Selected, Close Selected and Show or Hide Pictures;
// on the active window Enter restores the selected ones, Delete closes them and Escape clears the
// selection. Closing goes through the closer (set_closer), so that the main window asks once
// about unsaved changes of all of them. The style draws the bar of a selected window as a
// selected row framed in the accent colour (selected_state); no choice of the selection is
// stored.
//
// A window whose widget is a MinimisedFace (image windows) shows the face's widget below its bar
// while it is minimised, as wide as the bar within the frame and as high as the face asks for
// that width (QWidget::heightForWidth); the window is as wide as a minimised window without a
// face, which is as large as its bar, whatever else asks for another size. Its bar has one button
// more, left of the others (face_button), which switches the face off and on, as the entry "Show
// Picture" of the window's menu does: off, the window is its bar alone and the face's widget is
// hidden, so that it does no work. The bar stays where it is, so that the button stays under the
// pointer. The choice is the window's own from then on; a window minimised without one takes the
// choice made last on any window, which the settings keep for the next start
// (faces_shown_key). A window shaded (QMdiSubWindow::showShaded) is left as the workspace treats
// it.
//
// The style draws the button and finds it under the pointer (face_button_state); the floating
// window then shows it under the pointer and pressed as it does its own buttons, and does nothing
// when it is clicked, which this object handles. A double click on it switches once; its second
// click is taken here, since the window, which does not know the button, would restore itself.
//
// What this relies on, as Qt 6.10 does it (app/tests/minimised_windows_test.cpp checks the
// outcome): minimising resizes the window to its bar and then has the workspace place all
// minimised windows in rows from the bottom left, again whenever the workspace is resized or
// scrolled or another window is minimised or restored; it does so by moving them, and a
// minimised window cannot be moved by its bar. Restoring gives back the geometry from before
// minimising, which the workspace stores while it minimises. This object fits the window and
// moves it to its place after the workspace has minimised it (queued, so that the workspace has
// stored the geometry to restore first), and moves it back whenever something else moves it
// while it is minimised. Becoming active or inactive changes the window state too; that alone is
// ignored. The workspace also lowers a minimised window below all others when another window
// becomes the active one, and raises the window made active; this object puts the minimised
// windows back in front whenever the order of the windows changes.

#pragma once

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QStyle>

#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

class QAction;
class QKeyEvent;
class QMdiArea;
class QMdiSubWindow;
class QMenu;
class QSettings;
class QWidget;

namespace starbench::app {

/// Implemented by the widget of a floating window that shows more than its bar while minimised.
class MinimisedFace {
  public:
    MinimisedFace() = default;
    virtual ~MinimisedFace() = default;
    MinimisedFace(const MinimisedFace&) = delete;
    MinimisedFace& operator=(const MinimisedFace&) = delete;
    MinimisedFace(MinimisedFace&&) = delete;
    MinimisedFace& operator=(MinimisedFace&&) = delete;

    /// The widget shown below the bar while the window is minimised, a child of the floating
    /// window (QMdiSubWindow) the widget lies in; or null. It asks for its height by
    /// heightForWidth and calls updateGeometry when that changes.
    [[nodiscard]] virtual QWidget* minimised_face() const = 0;
};

class MinimisedWindows : public QObject {
    Q_OBJECT

  public:
    /// Room between minimised windows placed by the program.
    static constexpr int gap = 4;
    /// The button of the bar that switches the face off and on, a part of the bar (the title bar
    /// of a QMdiSubWindow is a complex control of the style) that only the program's style has.
    static constexpr QStyle::SubControl face_button = QStyle::SC_CustomBase;
    /// A property of a window that exists only minimised (a process window, which floats
    /// outside the workspace otherwise): where it lies while it is not minimised says nothing
    /// about where to minimise it.
    static constexpr const char* no_frame_property = "starbench_minimised_no_frame";
    /// The key of the settings under which the choice made last is kept.
    static constexpr const char* faces_shown_key = "workspace/minimised_pictures";

    /// Keeps the choice made last in store, if one is given, and reads it from there.
    explicit MinimisedWindows(QMdiArea& workspace, QSettings* store = nullptr,
                              QObject* parent = nullptr);
    ~MinimisedWindows() override;

    MinimisedWindows(const MinimisedWindows&) = delete;
    MinimisedWindows& operator=(const MinimisedWindows&) = delete;
    MinimisedWindows(MinimisedWindows&&) = delete;
    MinimisedWindows& operator=(MinimisedWindows&&) = delete;

    /// The window's place while minimised, in coordinates of the workspace's viewport: where the
    /// user put it, or where it went the first time; nothing before it was first minimised.
    [[nodiscard]] std::optional<QPoint> place(const QMdiSubWindow& window) const;
    /// Where the window lies while it is minimised: its place kept inside the viewport.
    [[nodiscard]] QPoint shown_place(const QMdiSubWindow& window) const;
    /// Gives the window a new place, kept inside the viewport, as dragging it does; it moves
    /// there if it is minimised.
    void move_to(QMdiSubWindow& window, QPoint point);
    /// Gives the minimised window the place whose top left corner is the point, or the nearest
    /// place below it that no other minimised window covers; kept inside the viewport.
    void move_to_corner(QMdiSubWindow& window, QPoint top_left);
    /// The face's widget of the window, or null.
    [[nodiscard]] static QWidget* face_of(const QMdiSubWindow& window);

    /// Whether the window shows its face while it is minimised: its own choice, or the choice
    /// made last when it was minimised.
    [[nodiscard]] bool face_shown(const QMdiSubWindow& window) const;
    /// Switches the face of the window off or on, as its button does; this is the window's own
    /// choice from now on and the one for windows minimised without one.
    void set_face_shown(QMdiSubWindow& window, bool shown);
    /// The choice made last, for windows minimised without one of their own.
    [[nodiscard]] bool faces_shown() const noexcept { return faces_shown_; }
    /// The entry of the window's menu that switches its face, or null.
    [[nodiscard]] QAction* face_action(const QMdiSubWindow& window) const;
    /// For the style: whether the bar of the window has the button that switches its face (a
    /// minimised window with a face, of a workspace this object looks after), and whether the
    /// face is shown.
    [[nodiscard]] static std::optional<bool> face_button_state(const QWidget* window);
    /// The part of the window's bar at a point of the window, as the style finds it; SC_None
    /// below the bar.
    [[nodiscard]] static QStyle::SubControl bar_part_at(const QMdiSubWindow& window, QPoint point);

    /// Closes the minimised windows of Close Selected and Delete: the main window asks once about
    /// unsaved changes of all of them and closes them, or none.
    using Closer = std::function<void(const std::vector<QMdiSubWindow*>&)>;
    /// The way to close the selected windows; without one each is closed.
    void set_closer(Closer closer) { closer_ = std::move(closer); }

    /// The selected minimised windows, in the order they were selected.
    [[nodiscard]] std::vector<QMdiSubWindow*> selection() const;
    [[nodiscard]] bool selected(const QMdiSubWindow& window) const;
    /// Selects these of the windows that are minimised, and no others.
    void set_selection(const std::vector<QMdiSubWindow*>& windows);
    void clear_selection();
    /// Selects every minimised window.
    void select_all();
    /// The minimised windows a rectangle of the workspace's viewport touches.
    [[nodiscard]] std::vector<QMdiSubWindow*> windows_in(const QRect& band) const;
    /// A rubber band starts on the empty background: it adds to the selection (Ctrl), or the
    /// selection is cleared.
    void start_band(bool add);
    /// The rubber band covers this rectangle of the viewport now.
    void select_in_band(const QRect& band);
    /// Restores the selected windows, the given one last, which becomes the active one.
    void restore_selection(QMdiSubWindow* active = nullptr);
    /// Closes the selected windows through the closer.
    void close_selection();
    /// Shows or hides the pictures of the selected windows that have one.
    void set_selection_faces_shown(bool shown);
    /// For the style: whether the window is a selected minimised window of a workspace this
    /// object looks after.
    [[nodiscard]] static bool selected_state(const QWidget* window);

    bool eventFilter(QObject* watched, QEvent* event) override;

  signals:
    void selection_changed();
    /// A selection of several windows came into being (from none or one).
    void several_selected(int count);

  private:
    struct Entry {
        std::optional<QPoint> place;
        /// Where the window lay when it was last not minimised, in the viewport; null before.
        QRect frame;
        /// Whether the window has been fitted and placed since it was last minimised; until
        /// then the workspace is still minimising it and it is left alone.
        bool settled = false;
        /// The window's own choice whether to show its face, once one was made on it; and
        /// whether it shows it, as it was minimised.
        std::optional<bool> chosen;
        bool face_shown = true;
        /// The entry of the window's menu.
        QPointer<QAction> action;
        /// The entries of the window's menu for the selection, shown while several are
        /// selected, the separator after them, and Select All Minimised Windows.
        std::vector<QPointer<QAction>> selection_actions;
        QPointer<QAction> select_all_action;
    };

    void watch(QMdiSubWindow& window);
    /// Whether the window is minimised and not shaded.
    [[nodiscard]] static bool minimised(const QMdiSubWindow& window);
    /// After the workspace has minimised the window: shows the face, sizes and places it.
    void settle(QMdiSubWindow* window);
    /// The size of the minimised window with its face, and lays the face out.
    void fit(QMdiSubWindow& window);
    void place_shown(QMdiSubWindow& window);
    void place_all();
    /// The place with its top left corner at the point, moved down past the minimised windows
    /// that lie there.
    [[nodiscard]] QPoint corner_place(const QMdiSubWindow& window, QPoint top_left) const;
    /// The first free place for a minimised window of the size (see the top of this file).
    [[nodiscard]] QPoint free_place(const QMdiSubWindow& window) const;
    /// Whether the point of the window lies on a button of its bar.
    [[nodiscard]] static bool on_button(const QMdiSubWindow& window, QPoint point);
    bool mouse_event(QMdiSubWindow& window, QEvent* event);
    /// The window's choice as the window is minimised, for the style to read.
    void take_face_choice(QMdiSubWindow& window, Entry& entry);
    /// Shows the entry of the window's menu for a minimised window with a face.
    void update_face_action(QMdiSubWindow& window);
    /// Puts the window in front of the other minimised ones, or takes it from among them.
    void bring_to_front(QMdiSubWindow& window);
    void take_from_front(const QMdiSubWindow& window);
    /// Puts the minimised windows in front of all other windows, in their order.
    void keep_in_front();
    /// Adds the entries for the selection to the window's menu.
    void add_selection_actions(QMdiSubWindow& window, QMenu& menu, Entry& entry);
    /// Shows the entries for the selection in the window's menu as they apply now.
    void update_selection_actions(QMdiSubWindow& window);
    /// Takes the window from the selection.
    void deselect(const QMdiSubWindow& window);
    /// What a click with the left button does to the selection, as it is pressed: whether the
    /// release keeps the selection as it is.
    bool select_on_press(QMdiSubWindow& window, Qt::KeyboardModifiers modifiers);
    /// Moves the windows dragged with the pressed one by the distance it moved.
    void move_dragged_with(const QMdiSubWindow& window);
    /// Handles the keys of the selection on the active window; whether one was taken.
    bool selection_key(QMdiSubWindow& window, const QKeyEvent& key);

    QMdiArea& workspace_;
    QSettings* store_;
    bool faces_shown_ = true;
    std::map<const QMdiSubWindow*, Entry> entries_;
    /// The window pressed with the left button, where (global) and where the window was; and
    /// whether it is being dragged.
    QPointer<QMdiSubWindow> pressed_;
    QPoint press_global_;
    QPoint press_position_;
    bool dragging_ = false;
    /// Whether the press changed the selection (the release then leaves it), and the other
    /// selected windows dragged with the pressed one, with where each was.
    bool press_changed_selection_ = false;
    std::vector<std::pair<QPointer<QMdiSubWindow>, QPoint>> dragged_with_;
    /// The window whose face button is pressed.
    QPointer<QMdiSubWindow> face_button_pressed_;
    /// The minimised window one of whose own buttons is pressed, and the button: a window that
    /// was not the active one does not act on the click itself.
    QPointer<QMdiSubWindow> button_pressed_;
    QStyle::SubControl button_ = QStyle::SC_None;
    /// The minimised windows from the back to the front, and whether this object is changing
    /// the order of the windows.
    std::vector<QPointer<QMdiSubWindow>> front_;
    bool restacking_ = false;
    /// The selected windows, and those selected before a rubber band that adds to them.
    std::vector<QPointer<QMdiSubWindow>> selection_;
    std::vector<QPointer<QMdiSubWindow>> before_band_;
    Closer closer_;
};

} // namespace starbench::app

Q_DECLARE_INTERFACE(starbench::app::MinimisedFace, "org.starbench.MinimisedFace")
