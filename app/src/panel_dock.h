// SPDX-License-Identifier: GPL-3.0-or-later

// The arrangement of the main window: its panels (the tool panel, the process icons, the history,
// the layers, the histogram and the console) as dock widgets, and its tool bars.
//
// Every panel lies in a dock widget (PanelDock) whose title bar is the panel's own header
// (PanelHeader), so that docked panels look as before: no title bars of the system, one kind of
// header. Dragging the header moves the panel to another edge of the main window, onto another
// panel to stack the two as tabs, or out of the window, where it floats as a window of its own
// (also on another screen); a click on the header's chevron or title folds the panel. The two do
// not get in each other's way: a press starts both, and once the pointer has moved by the
// distance of a drag the click is given up.
//
// Folding. A panel folds to a strip along the edge it lies at: at the left or right edge to a
// narrow strip with its name written downwards, at the top or bottom edge, and as a floating
// window, to its header alone. The panels docked at one edge fold and unfold together, since they
// share that edge (the layers and the history at the right do so by default; panels stacked as
// tabs at an edge fold with it); a panel brought to an edge takes the state the panels there get
// from it. A floating panel folds alone. A folded strip is clicked to unfold, and is not dragged:
// the panel is unfolded to be moved. A panel unfolds to the width (at a side) or height (at the
// top or bottom, and floating) it had before it folded.
//
// A floating panel is a window without the system's frame: the header is its title bar and moves
// it (where the system does not let programs place their windows, Wayland, the system moves it),
// dropped onto an edge it docks there again, and two buttons at the right of the header put it
// back where it was docked last or hide it. A line of the separator colour frames it, and it is
// resized from a band of a few pixels inside that line. The header's context menu floats a panel,
// puts it back and hides it.
//
// Shown and hidden. The View menu has an entry per panel (view_action), checked while the panel
// is shown unfolded: choosing it shows and unfolds the panel (and brings its tab to the front), or
// hides it. A hidden panel keeps its place for when it is shown again.
//
// Tool bars. The tools lie in four bars (SelectionTools::tool_bars): Undo and Redo, Pointer and
// Move, Selection Tools and Painting Tools, side by side at the top by default in that order.
// Each is a SectionBar: dragged by its handle it moves on its own to another edge, where it is
// vertical at the left and right, or out of the window, where it floats as a small tool window
// of the main window with its name as the window's title. The handle shows the panels' grip
// (Icon::grip, drawn by the style), which brightens under the pointer, an open hand as the
// pointer and a tooltip that names the bar and says where it can go. The tools of all bars stay
// one exclusive choice, and a hidden bar's tools are still chosen by their keys and menus. The
// options of the active tool stay in a bar of their own at the top, after the tool bars there
// (SelectionTools::options_bar), laid out as a row as their tools need.
//
// What the panels and the bars say in a status tip reaches the status line of the main window
// also from a floating window, which keeps the shortcuts of the main window working while it is
// active (it is a tool window of the main window).
//
// The View menu has a submenu with an entry per tool bar (tool_bars_menu), checked while the bar
// is shown; choosing it shows or hides the bar, which keeps its place for when it is shown again.
// The View menu's Default Arrangement puts the panels and the tool bars back as they are at the
// first start.
//
// Locking. View › Lock Arrangement (lock_action) holds the panels and the tool bars where they are
// and at their sizes, so that a drag does not move them by accident; it is one state of
// PanelArrangement (set_locked), which each place where such a gesture starts asks:
// - a panel's header drags nothing: the dock widget loses its features Movable and Floatable,
//   which the header asks before it passes a drag on (PanelHeader), and it shows no grip and no
//   open hand; the context menu's Float, Put Back and Hide are disabled with a tip that says why;
// - a floating panel's band of the frame neither resizes it nor shows a resize pointer
//   (PanelDock::eventFilter), and the buttons of its header that put it back and hide it are
//   hidden;
// - the tabs of panels stacked at one place are not reordered (QTabBar::setMovable of the main
//   window's tab bars, also of those it makes while locked);
// - the separators of the main window, between the panels and between the panels and the
//   workspace, are not dragged and show no resize pointer: the arrangement filters the main
//   window's events and takes the presses, moves and hovers that lie on a separator, so that
//   the sizes stay those of the main window's own layout and a resize of the main window shares
//   its room as without the lock;
// - a tool bar's handle drags nothing and shows no grip, no bright grip and no open hand
//   (SectionBar::set_locked); the handle keeps its room, so that nothing shifts.
// A press that would have started such a drag says in the status line, once per press, that the
// arrangement is locked and where it is unlocked (signal refused). Free while locked: everything
// inside the panels, choosing a tab, folding and unfolding (a click, which gives back the sizes
// it took), and showing and hiding panels and bars from the View menu, each a deliberate
// command; Default Arrangement, which would throw the held arrangement away at one click, is
// disabled. The functions of the arrangement (move_to, float_out, restore_default ...) still do
// what they say: the lock holds gestures of the pointer, not commands. The image windows, the
// process windows and the process icons are not part of it; a switch of their own would be a
// second state beside this one, with its own entry, asked where their gestures start.
//
// The arrangement (where each panel and tool bar is, their sizes, the geometry of floating ones,
// which panels and bars are hidden and which panels folded, and whether it is locked) is stored
// in the program's settings when the main window closes and comes back at the next start; one
// stored without the lock comes back unlocked. Stored state of another version
// (an earlier one stored the tools as one strip), or one that cannot be read, gives the default
// arrangement without a message; the place, size and state of the main window and which panels
// were folded are taken from the settings all the same. A floating panel or bar that would lie on
// no screen any more is moved onto the screen of the main window. A panel that a stored
// arrangement does not name, since the program gained it after the arrangement was stored, is
// shown at its default place, folded as the panels at that edge are, and the others keep theirs;
// one that is hidden by default (the process icons) stays hidden.

#pragma once

#include <QDockWidget>
#include <QKeySequence>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QToolBar>

#include <functional>
#include <optional>
#include <vector>

class QAbstractButton;
class QAction;
class QMainWindow;
class QMenu;
class QSettings;

namespace starbench::app {

class FoldedPanelStrip;
class PanelHeader;

/// Where a panel lies.
enum class PanelPlace { left, right, top, bottom, floating };

/// A panel of the main window in a dock widget, with the panel's header as its title bar.
class PanelDock : public QDockWidget {
    Q_OBJECT

  public:
    /// How the dock widget asks the panel whether it is unfolded, and folds or unfolds it. The
    /// panel's signal that it folded or unfolded is connected to update_fold().
    struct Folding {
        std::function<bool()> expanded;
        std::function<void(bool)> set_expanded;
    };

    /// Takes the panel and its header, which becomes the title bar; name is the object name,
    /// by which the arrangement is stored. unfolded is the size the panel gets when it unfolds
    /// before it was ever unfolded on the screen: its width at a side, its height elsewhere.
    PanelDock(const QString& title, const QString& name, QWidget& panel, PanelHeader& header,
              Folding folding, QSize unfolded, QMainWindow& window);
    ~PanelDock() override;

    PanelDock(const PanelDock&) = delete;
    PanelDock& operator=(const PanelDock&) = delete;
    PanelDock(PanelDock&&) = delete;
    PanelDock& operator=(PanelDock&&) = delete;

    [[nodiscard]] QWidget& panel() const noexcept { return panel_; }
    [[nodiscard]] PanelHeader& header() const noexcept { return header_; }
    /// The strip the panel shows folded at a side.
    [[nodiscard]] FoldedPanelStrip& strip() const noexcept { return *strip_; }
    [[nodiscard]] PanelPlace place() const;

    [[nodiscard]] bool folded() const { return !folding_.expanded(); }
    void set_folded(bool folded) { folding_.set_expanded(!folded); }
    /// The width of the panel folded at a side, and its height folded elsewhere.
    [[nodiscard]] int strip_width() const;
    [[nodiscard]] int header_height() const;
    /// The frame around the panel while it floats.
    [[nodiscard]] int frame_width() const;
    /// The size the panel had when it was last unfolded on the screen, which it gets back when
    /// it unfolds: the width counts at a side, the height elsewhere.
    [[nodiscard]] QSize unfolded_size() const noexcept { return unfolded_size_; }
    void set_unfolded_size(QSize size);

    /// Shows the panel as its state and its place ask; called when it folds or unfolds and
    /// when it moves.
    void update_fold();
    /// Floats the panel as a window of its own where it is on the screen.
    void float_out();
    /// Docks a floating panel where it was docked last, or in its default place.
    void put_back();
    /// The edge the panel lies at by default.
    [[nodiscard]] Qt::DockWidgetArea home() const noexcept { return home_; }
    void set_home(Qt::DockWidgetArea area) { home_ = area; }
    /// Whether the arrangement is locked (PanelArrangement::set_locked): the panel's header and
    /// frame then neither move nor resize it. The dock widget's features say it: locked, it is
    /// neither movable nor floatable.
    [[nodiscard]] bool locked() const;

  signals:
    /// The panel was shown folded or unfolded.
    void folded_changed(bool folded);
    /// A press on the header or the frame would have moved or resized the panel, but the
    /// arrangement is locked; once per press.
    void refused();

  protected:
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// How the panel is shown: whole, as a strip at a side, or as its header.
    enum class Form { unfolded, strip, header };

    [[nodiscard]] Form form_for(PanelPlace place) const;
    void show_fold_icons(PanelPlace place);
    void show_context_menu(QPoint point);
    /// Where a floating panel is resized from at a point of the screen: the edges, or none.
    [[nodiscard]] Qt::Edges edges_at(QPoint global) const;
    void show_resize_cursor(Qt::Edges edges);

    QMainWindow& window_;
    QWidget& panel_;
    PanelHeader& header_;
    Folding folding_;
    /// Holds the panel, and the strip in its place while it is folded at a side.
    QWidget* body_;
    FoldedPanelStrip* strip_;
    /// The empty title bar while the panel is a strip.
    QWidget* no_title_;
    QAbstractButton* put_back_button_ = nullptr;
    QAbstractButton* hide_button_ = nullptr;
    QSize unfolded_size_;
    std::optional<Form> form_;
    bool folded_shown_ = false;
    Qt::DockWidgetArea home_ = Qt::LeftDockWidgetArea;
    /// Resizing a floating panel by hand, where the system does not: the edges that move, and
    /// where the pointer and the window were when it began.
    Qt::Edges resizing_;
    QPoint resize_from_;
    QRect resize_geometry_;
    bool cursor_shown_ = false;
    /// While the arrangement is locked: a press on the band was refused and the button is down.
    bool held_ = false;
};

/// A tool bar of the main window that moves on its own, taken by its handle: there the pointer
/// is an open hand (a closed one while the bar is dragged), the grip brightens, and a tooltip
/// names the bar and says where it can go. While the arrangement is locked the handle keeps its
/// room but shows no grip and drags nothing.
class SectionBar : public QToolBar {
    Q_OBJECT

  public:
    /// title is the bar's name, in the View menu and as the title of the floating bar; name is
    /// the object name, by which the arrangement is stored.
    SectionBar(const QString& title, const QString& name, QWidget* parent);

    /// The handle the style draws, where the bar is dragged; empty when it cannot move.
    [[nodiscard]] QRect handle_rect() const;
    /// Where a drag takes the bar: the handle with the margin before it, across the bar.
    [[nodiscard]] QRect grip_rect() const;
    /// Whether the pointer is over the grip, and the grip is drawn bright.
    [[nodiscard]] bool grip_hot() const noexcept { return grip_hot_; }
    /// The tooltip of the grip.
    [[nodiscard]] QString grip_tip() const;
    /// Holds the bar where it is (PanelArrangement::set_locked): the handle drags nothing and
    /// its grip is not drawn.
    void set_locked(bool locked);
    [[nodiscard]] bool locked() const noexcept { return locked_; }

  signals:
    /// A press on the handle would have moved the bar, but the arrangement is locked.
    void refused();

  protected:
    bool event(QEvent* event) override;

  private:
    void set_grip_hot(bool hot);
    void update_pointer();

    bool grip_hot_ = false;
    bool dragging_ = false;
    bool locked_ = false;
};

/// The panels and the tool bars of the main window, their default places, the View menu's
/// entries for them, and storing and restoring their arrangement.
class PanelArrangement : public QObject {
    Q_OBJECT

  public:
    /// The version of the stored arrangement; stored state of another version is not used.
    /// Version 1 held the tools in one strip; version 2 in a bar per section.
    static constexpr int version = 2;
    /// The keys in the settings.
    static const char* const state_key;
    static const char* const folded_key;
    static const char* const sizes_key;
    static const char* const geometry_key;
    static const char* const locked_key;

    PanelArrangement(QMainWindow& window, QSettings& store);

    /// Adds a panel at its default edge, after those added there before; below_of puts it
    /// below that panel in the same column. size is its default size: the width counts at a
    /// side (for a column, that of its first panel), the height at the top and bottom and in a
    /// column. A panel that is hidden by default is not shown until the View menu shows it.
    void add(PanelDock& dock, Qt::DockWidgetArea area, QSize size, PanelDock* below_of = nullptr,
             bool hidden = false);
    /// Add a panel at the head of a side column without moving a customised group of docks.
    void add_above(PanelDock& dock, PanelDock& below, QSize size);
    /// The tool bars, which may move each on its own, in their order at the top, and the bar of
    /// the options of the active tool, which stays at the top after them. Makes the View menu's
    /// entries for the tool bars (tool_bars_menu).
    void add_tool_bars(const std::vector<QToolBar*>& bars, QToolBar& options);
    /// The tool bars in their default order.
    [[nodiscard]] const std::vector<QToolBar*>& tool_bars() const noexcept { return bars_; }
    /// The submenu of the View menu with an entry per tool bar, checked while the bar is shown;
    /// choosing it shows or hides the bar. Null before add_tool_bars.
    [[nodiscard]] QMenu* tool_bars_menu() const noexcept { return bars_menu_; }

    [[nodiscard]] const std::vector<PanelDock*>& docks() const noexcept { return docks_; }
    /// The panel with the object name, or null.
    [[nodiscard]] PanelDock* dock(const QString& name) const;

    /// The View menu's entry for the panel: checked while it is shown unfolded; choosing it
    /// shows and unfolds the panel, or hides it.
    QAction* view_action(PanelDock& dock, const QString& text, const QString& name,
                         const QKeySequence& shortcut, const QString& tip);
    /// The View menu's entry that restores the default arrangement; disabled while the
    /// arrangement is locked.
    [[nodiscard]] QAction* default_action() const noexcept { return default_action_; }
    /// The View menu's entry Lock Arrangement, checked while the arrangement is locked.
    [[nodiscard]] QAction* lock_action() const noexcept { return lock_action_; }

    /// Whether the panels and the tool bars are held where they are and at their sizes: the
    /// gestures of the pointer that would move or resize them do nothing (the top of this file
    /// says which). Off by default.
    [[nodiscard]] bool locked() const noexcept { return locked_; }
    void set_locked(bool locked);
    /// What the status line says when a drag is refused while the arrangement is locked, which
    /// is also the tip of what is disabled while it is.
    [[nodiscard]] static QString locked_tip();

    /// Puts every panel and tool bar where the default arrangement has them, shown and unfolded,
    /// at their default sizes; the panels that are hidden by default are hidden.
    void restore_default();
    /// Hides the panels that are hidden by default: before a state of the main window is restored
    /// that may not name them (MainWindow::open_workspace).
    void hide_hidden_by_default();
    /// Docks the panel at the edge, after the panels there.
    void move_to(PanelDock& dock, Qt::DockWidgetArea area);
    /// Docks the tool bar at the edge, after the bars there and at the top before the options
    /// (Qt::NoToolBarArea floats it), and shows it.
    void move_tool_bar(QToolBar& bar, Qt::ToolBarArea area);
    /// Shows the panel unfolded and in front of the panels it shares a place with, or hides it.
    /// The panels folded at its edge unfold with it.
    void show_panel(PanelDock& dock, bool shown);

    /// Stores the arrangement in the settings, with the place, size and state of the main
    /// window and whether the arrangement is locked.
    void store() const;
    /// Restores the stored place, size and state of the main window (moved onto a screen if it
    /// would lie on none), then the arrangement; without a stored arrangement, or with one that
    /// cannot be used, the default arrangement stays (with the panels folded that were stored
    /// folded) and false is returned. A panel that the stored arrangement does not name, since
    /// it came after the arrangement was stored, is shown at its default place (unless it is
    /// hidden by default) and the others keep theirs. The lock comes back as it was stored, off
    /// where nothing of it was. Called before the main window is shown.
    bool restore();

  signals:
    /// The stored panel layout has been applied, before the window is shown.
    void arrangement_restored();
    /// move_tool_bar docked the bar moved, or restore_default put every bar in its default place
    /// (moved is null).
    void tool_bars_placed(QToolBar* moved);
    /// The arrangement was locked or unlocked.
    void locked_changed(bool locked);
    /// A drag of a panel, a tool bar or a separator was refused since the arrangement is locked,
    /// and the status line says so; once per press.
    void refused();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    /// Restores what restore() restores but the lock.
    bool restore_places();
    /// Whether the point of the main window lies on one of its separators, between the panels or
    /// between them and the workspace.
    [[nodiscard]] bool on_separator(QPoint point) const;
    /// Holds the tab bars of panels stacked at one place, or lets them reorder their tabs.
    void lock_tab_bars();
    /// Says in the status line that the arrangement is locked, and emits refused.
    void refuse();
    /// The panels docked at the edge, but not floating or hidden.
    [[nodiscard]] std::vector<PanelDock*> docked_at(Qt::DockWidgetArea area) const;
    /// Folds or unfolds the panels at the edge of the panel as it is.
    void fold_with(PanelDock& dock);
    /// Folds the panels named, and unfolds the others; the panels at one edge take the state of
    /// the first of them, since they fold together.
    void fold_stored(const QStringList& folded);
    /// Moves floating panels and bars that lie on no screen onto the main window's screen.
    void bring_onto_screen();
    /// Puts a panel that a restored arrangement did not name at its default place, and shows it
    /// unless it is hidden by default, as far as the arrangement allows: below the panel it lies
    /// below by default if that one is docked at the same edge, otherwise after the panels at its
    /// edge; folded as they are.
    void place_new(PanelDock& dock);

    struct Default {
        PanelDock* dock;
        Qt::DockWidgetArea area;
        QSize size;
        PanelDock* below_of;
        bool hidden;
    };
    /// Whether the panel lies below the other one by default, directly or further down.
    [[nodiscard]] bool below_by_default(const PanelDock& dock, const PanelDock& other) const;

    QMainWindow& window_;
    QSettings& store_;
    std::vector<PanelDock*> docks_;
    std::vector<Default> defaults_;
    std::vector<QToolBar*> bars_;
    QToolBar* options_ = nullptr;
    QMenu* bars_menu_ = nullptr;
    QAction* default_action_ = nullptr;
    QAction* lock_action_ = nullptr;
    /// The status tip of Default Arrangement while it can be used.
    QString default_tip_;
    bool locked_ = false;
    /// While panels fold together, their signals do not start it again.
    bool folding_ = false;
};

} // namespace starbench::app
