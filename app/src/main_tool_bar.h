// SPDX-License-Identifier: GPL-3.0-or-later

// The main tool bar: an option of the program, switched by View › Labelled Buttons and on unless
// the user switches it off. It adds three commands of the menus to the first tool bar, each as a
// button with its name beside its symbol: Open and Save As before Undo and Redo, and Show
// Selection Only after them, whose arrow opens the three ways of showing the selection (the
// entries of the Selection menu, selection_menu.h). The bar is then called Main Tool Bar, and at
// the top it has a row of its own above the other bars and the options, since the one row does
// not hold them all at 1366 pixels; it gets it back when it is put at the top again or the
// default arrangement is restored. Switched off, the bar is Undo and Redo again, at the front of
// the row of the others, with nothing of the option left in it, so that the window looks and
// measures as the program without the option.
//
// Each button is the menu's own action, with its text (without the mnemonic and the dots), tip
// and shortcut; it is enabled and checked with it and triggers it. Only the symbol is the
// button's own, since the menus show these entries without one and a tool button would take the
// action's.
//
// At the left and right edges, where the bar stands upright, the buttons show their symbols
// alone, as the tools do. The bar moves, floats and hides as one bar, as before (panel_dock.h).
// The choice is stored in the settings when it is made.
//
// The option is this file, the few lines in MainWindow::build_menus that make it and put its
// entry into the View menu, the signal PanelArrangement::tool_bars_placed, and the lines of the
// test settings and of the tour that start with it switched off, so that their windows look as
// without it.

#pragma once

#include <QObject>
#include <QString>

#include <vector>

class QAction;
class QMainWindow;
class QSettings;
class QToolBar;
class QToolButton;
class QWidgetAction;

namespace starbench::app {

class PanelArrangement;

class MainToolBar : public QObject {
    Q_OBJECT

  public:
    /// The actions the bar shows: Open and Save As go before `before`, the first action of the
    /// bar (Undo), and `overlay` (Show Selection Only) at the end, with the other actions of its
    /// group in the menu of its button.
    struct Commands {
        QAction* open;
        QAction* save;
        QAction* before;
        QAction* overlay;
    };

    /// The key of the choice in the settings.
    static const char* const key;
    /// Stores the choice as the View menu's entry does, for a window made afterwards.
    static void store_choice(QSettings& store, bool labelled);

    /// Takes the stored choice and applies it to the first of the arrangement's tool bars;
    /// options is the bar of the tools' options. The entry for the View menu is switch_action().
    MainToolBar(QMainWindow& window, PanelArrangement& arrangement, QToolBar& options,
                const Commands& commands, QSettings& store);

    /// The View menu's entry: checked while the buttons are in the bar.
    [[nodiscard]] QAction* switch_action() const noexcept { return switch_; }
    /// Whether the buttons are in the bar.
    [[nodiscard]] bool labelled() const;
    /// The buttons in their order: Open, Save As, Show Selection Only.
    [[nodiscard]] const std::vector<QToolButton*>& buttons() const noexcept { return buttons_; }

  private:
    void set_labelled(bool labelled);
    /// Whether the bar is docked at the top.
    [[nodiscard]] bool at_top() const;
    /// The bar the other bars at the top begin with: the first of them in their default order,
    /// or the first where they lie.
    [[nodiscard]] QToolBar* first_other(bool default_order) const;
    /// Gives the labelled bar a row of its own when it is at the top.
    void keep_row(bool default_order);
    /// Puts the bar into a row of its own above the other bars at the top.
    void own_row(bool default_order);
    /// Names beside the symbols in a bar lying along the window, the symbols alone upright.
    void show_orientation(Qt::Orientation orientation);

    QMainWindow& window_;
    PanelArrangement& arrangement_;
    QToolBar& options_;
    QToolBar& bar_;
    QAction* before_;
    QSettings& store_;
    QString title_;
    QAction* switch_ = nullptr;
    std::vector<QToolButton*> buttons_;
    std::vector<QWidgetAction*> actions_;
};

} // namespace starbench::app
