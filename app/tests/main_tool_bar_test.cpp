// SPDX-License-Identifier: GPL-3.0-or-later

// The labelled buttons of the first tool bar (main_tool_bar.h): off, the bars and the workspace
// are as without them, also after they were on; on, the buttons are the menus' actions in the
// order Open, Save As, Undo, Redo, Show Selection Only, none of them twice in the bars, they
// trigger their actions and follow their state, and the bars fit a window of 1366 × 768 with
// every button and option reachable; the View menu's entry switches them and the next window
// takes the choice from the settings. The bar at every edge and floating is in the test of the
// tool bars (panel_dock_test.cpp).

#include "app_test_support.h"
#include "image_window.h"
#include "main_tool_bar.h"
#include "main_window.h"
#include "panel_dock.h"
#include "selection_menu.h"
#include "selection_overlay.h"
#include "selection_tools.h"
#include "test_support.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDialog>
#include <QMdiArea>
#include <QMenu>
#include <QMenuBar>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWidgetAction>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using starbench::app::MainToolBar;
using starbench::app::MainWindow;
using starbench::app::SelectionOverlay;
using starbench::app::SelectionTool;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

void settle() {
    for (int round = 0; round < 3; ++round) {
        QApplication::processEvents();
    }
}

/// A main window of the size of a small screen, shown.
struct Shown {
    explicit Shown(const char* name)
        : settings(QStringLiteral("main-tool-bar-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        settle();
    }

    [[nodiscard]] MainToolBar& main_bar() const {
        auto* found = window.findChild<MainToolBar*>();
        REQUIRE(found != nullptr);
        return *found;
    }
    [[nodiscard]] QToolBar& first_bar() const {
        return *window.selection_menu().tools().tool_bars().front();
    }
    [[nodiscard]] QAction* entry() const { return main_bar().switch_action(); }
    [[nodiscard]] QAction* named(const char* name) const {
        auto* action = window.findChild<QAction*>(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        return action;
    }
    /// File › Save As..., which has no object name.
    [[nodiscard]] QAction* save_as() const {
        for (QAction* menu : window.menuBar()->actions()) {
            if (menu->menu() == nullptr) {
                continue;
            }
            for (QAction* action : menu->menu()->actions()) {
                if (action->text() == QStringLiteral("Save &As...")) {
                    return action;
                }
            }
        }
        FAIL("no Save As");
        return nullptr;
    }
    [[nodiscard]] QAction* overlay(const char* name) const {
        QAction* action = window.selection_menu().action(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        return action;
    }

    void open_image() {
        const std::filesystem::path directory = starbench::test::fresh_directory(
            std::string("app_main_tool_bar_") + settings.directory.filename().string());
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3, 7),
                              directory / "field.fits");
        window.open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        settle();
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// Where the bars, the panels and the workspace are.
std::vector<QRect> layout_of(const MainWindow& window) {
    std::vector<QRect> places;
    const starbench::app::SelectionTools& tools = window.selection_menu().tools();
    for (const QToolBar* bar : tools.tool_bars()) {
        places.push_back(bar->geometry());
        for (QAction* action : bar->actions()) {
            places.push_back(bar->widgetForAction(action)->geometry());
        }
    }
    places.push_back(tools.options_bar()->geometry());
    for (const starbench::app::PanelDock* dock : window.arrangement().docks()) {
        places.push_back(dock->geometry());
    }
    places.push_back(window.workspace().geometry());
    places.push_back(window.statusBar()->geometry());
    return places;
}

/// Whether the widget lies whole inside the bar, not folded into its extension menu.
bool inside(const QWidget& widget, const QToolBar& bar) {
    const QRect in_bar(widget.mapTo(&bar, QPoint(0, 0)), widget.size());
    const auto* more = bar.findChild<QWidget*>(QStringLiteral("qt_toolbar_ext_button"));
    return widget.isVisible() && bar.rect().contains(in_bar) &&
           (more == nullptr || !more->isVisible());
}

/// Whether every button of the bar lies whole inside it.
bool all_inside(const QToolBar& bar) {
    const QList<QAction*> actions = bar.actions();
    return std::all_of(actions.begin(), actions.end(),
                       [&](QAction* action) { return inside(*bar.widgetForAction(action), bar); });
}

/// Clicks the button where its action is triggered (not on the arrow of its menu) and returns
/// how often the action was triggered; a file dialog that opens is closed and its class noted.
int click(QToolButton& button, QStringList* dialogs = nullptr) {
    QSignalSpy triggered(button.defaultAction(), &QAction::triggered);
    QTimer closer;
    closer.setInterval(10);
    QObject::connect(&closer, &QTimer::timeout, &closer, [&] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            if (dialogs != nullptr) {
                dialogs->append(QString::fromLatin1(dialog->metaObject()->className()));
            }
            dialog->reject();
        }
    });
    closer.start();
    QTest::mouseClick(&button, Qt::LeftButton, {}, QPoint(6, button.height() / 2));
    settle();
    return static_cast<int>(triggered.count());
}

} // namespace

TEST_CASE("main tool bar: off, the bars and the workspace are as without the labelled buttons",
          "[app][panels][main_tool_bar]") {
    // Off from the start (the test settings): nothing of the option is in the bar.
    Shown plain("plain");
    QToolBar& bar = plain.first_bar();
    CHECK_FALSE(plain.main_bar().labelled());
    CHECK_FALSE(plain.entry()->isChecked());
    CHECK(bar.windowTitle() == QStringLiteral("Undo and Redo"));
    CHECK(bar.actions() == QList<QAction*>{plain.window.undo_action(), plain.named("redo")});
    for (const QToolButton* button : plain.main_bar().buttons()) {
        CHECK(button->parentWidget() == nullptr);
        CHECK_FALSE(button->isVisible());
    }

    // On and off again, in a window of its own: the same places as the one never switched on.
    Shown switched("switched");
    switched.entry()->trigger();
    settle();
    REQUIRE(switched.main_bar().labelled());
    CHECK(switched.first_bar().width() > bar.width());
    CHECK(switched.window.workspace().width() == plain.window.workspace().width());
    CHECK(switched.window.workspace().height() < plain.window.workspace().height());
    switched.entry()->trigger();
    settle();
    CHECK_FALSE(switched.main_bar().labelled());
    CHECK(switched.first_bar().windowTitle() == QStringLiteral("Undo and Redo"));
    CHECK(switched.first_bar().actions() ==
          QList<QAction*>{switched.window.undo_action(), switched.named("redo")});
    CHECK(layout_of(switched.window) == layout_of(plain.window));
    CHECK(switched.window.minimumSizeHint() == plain.window.minimumSizeHint());
}

TEST_CASE("main tool bar: the buttons are the actions of the menus",
          "[app][panels][main_tool_bar]") {
    Shown shown("actions");
    shown.entry()->trigger();
    settle();
    MainToolBar& main_bar = shown.main_bar();
    QToolBar& bar = shown.first_bar();
    REQUIRE(main_bar.labelled());
    CHECK(bar.windowTitle() == QStringLiteral("Main Tool Bar"));
    CHECK(bar.toggleViewAction()->text() == QStringLiteral("Main Tool Bar"));

    // In the order of the bar: Open, Save As, Undo, Redo, Show Selection Only.
    QAction* open = shown.named("open_action");
    QAction* save = shown.save_as();
    QAction* undo = shown.window.undo_action();
    QAction* redo = shown.named("redo");
    QAction* only = shown.overlay("overlay_selection_only");
    const std::vector<QToolButton*>& buttons = main_bar.buttons();
    REQUIRE(buttons.size() == 3);
    // The action of an entry of a bar, or of the button it holds.
    const auto action_of = [](const QToolBar& in, QAction* item) {
        const auto* button = qobject_cast<QToolButton*>(in.widgetForAction(item));
        return button != nullptr && button->defaultAction() != nullptr ? button->defaultAction()
                                                                       : item;
    };
    QList<QAction*> order;
    for (QAction* item : bar.actions()) {
        order << action_of(bar, item);
    }
    CHECK(order == QList<QAction*>{open, save, undo, redo, only});

    // None of them twice in the bars.
    const starbench::app::SelectionTools& tools = shown.window.selection_menu().tools();
    for (QAction* command : {open, save, undo, redo, only}) {
        CAPTURE(command->text());
        int times = 0;
        for (QToolBar* other : tools.tool_bars()) {
            for (QAction* item : other->actions()) {
                times += action_of(*other, item) == command ? 1 : 0;
            }
        }
        CHECK(times == 1);
    }

    // Each button is its action: its text without the mnemonic and the dots beside the symbol,
    // its tip, its shortcut and its state.
    const std::vector<std::pair<QAction*, const char*>> names{
        {open, "Open"}, {save, "Save As"}, {only, "Show Selection Only"}};
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        QToolButton& button = *buttons[i];
        CAPTURE(names[i].second);
        CHECK(button.defaultAction() == names[i].first);
        CHECK(button.text() == QString::fromLatin1(names[i].second));
        CHECK(button.toolButtonStyle() == Qt::ToolButtonTextBesideIcon);
        CHECK_FALSE(button.icon().isNull());
        CHECK(button.toolTip() == names[i].first->toolTip());
        CHECK(button.statusTip() == names[i].first->statusTip());
        CHECK(button.isVisible());
        CHECK(button.height() == bar.widgetForAction(undo)->height());
    }
    CHECK(open->shortcut() == QKeySequence(QKeySequence::Open));
    CHECK(save->shortcut() == QKeySequence(QKeySequence::SaveAs));
    // The menus still show these entries without a symbol.
    for (QAction* command : {open, save, only}) {
        CHECK(command->icon().isNull());
    }

    // Save As is enabled with an image open, as its menu entry; so is its button.
    QToolButton& save_button = *buttons[1];
    CHECK_FALSE(save->isEnabled());
    CHECK_FALSE(save_button.isEnabled());
    shown.open_image();
    CHECK(save->isEnabled());
    CHECK(save_button.isEnabled());
    // An action whose text changes keeps the button's symbol.
    const QIcon symbol = save_button.icon();
    save->setText(QStringLiteral("Save &As Copy..."));
    CHECK(save_button.text() == QStringLiteral("Save As Copy"));
    CHECK(save_button.icon().cacheKey() == symbol.cacheKey());
    save->setText(QStringLiteral("Save &As..."));

    // Open and Save As ask for files, as the menu does (file_dialogs.h; the test answers in
    // place of the dialogs).
    starbench::app::test::FileRequests files;
    QStringList dialogs;
    CHECK(click(*buttons[0], &dialogs) == 1);
    CHECK(click(save_button, &dialogs) == 1);
    CHECK(dialogs.isEmpty());
    REQUIRE(files.requests.size() == 2);
    CHECK(files.requests[0].mode == starbench::app::file_dialogs::Mode::open_files);
    CHECK(files.requests[1].mode == starbench::app::file_dialogs::Mode::save_file);

    // Show Selection Only shows the selection alone and is checked with its entry; its arrow
    // offers the three ways of showing the selection, which take it back.
    starbench::app::SelectionMenu& selection = shown.window.selection_menu();
    QToolButton& overlay = *buttons[2];
    REQUIRE(selection.overlay() == SelectionOverlay::tint);
    CHECK_FALSE(overlay.isChecked());
    CHECK(click(overlay) == 1);
    CHECK(selection.overlay() == SelectionOverlay::selection_only);
    CHECK(only->isChecked());
    CHECK(overlay.isChecked());
    REQUIRE(overlay.menu() != nullptr);
    CHECK(overlay.popupMode() == QToolButton::MenuButtonPopup);
    CHECK(overlay.menu()->actions() == only->actionGroup()->actions());
    CHECK(overlay.menu()->actions().contains(shown.overlay("overlay_tint")));
    shown.overlay("overlay_tint")->trigger();
    CHECK(selection.overlay() == SelectionOverlay::tint);
    CHECK_FALSE(overlay.isChecked());

    // Undo and redo stay the bar's own buttons, symbols alone.
    for (QAction* command : {undo, redo}) {
        const auto* button = qobject_cast<QToolButton*>(bar.widgetForAction(command));
        REQUIRE(button != nullptr);
        CHECK(button->toolButtonStyle() == Qt::ToolButtonIconOnly);
        CHECK(button->width() == button->height());
    }
}

TEST_CASE("main tool bar: on, the bars fit at 1366 x 768 with every button and option reachable",
          "[app][panels][main_tool_bar]") {
    Shown shown("fits");
    shown.open_image();
    const QRect workspace = shown.window.workspace().geometry();
    shown.entry()->trigger();
    settle();
    MainWindow& window = shown.window;
    starbench::app::SelectionTools& tools = window.selection_menu().tools();
    QToolBar& options = *tools.options_bar();
    REQUIRE(shown.main_bar().labelled());
    // The main tool bar in a row of its own under the menu bar; below it the other bars and the
    // options in their row as before. The workspace is as wide as without the buttons and lower
    // by the row.
    QToolBar& main_bar = shown.first_bar();
    CHECK(window.toolBarArea(&main_bar) == Qt::TopToolBarArea);
    CHECK(main_bar.geometry().left() == 0);
    CHECK(main_bar.geometry().top() == window.menuBar()->geometry().bottom() + 1);
    CHECK(main_bar.height() == options.height());
    CHECK(main_bar.geometry().bottom() + 1 == options.geometry().top());
    for (QToolBar* bar : tools.tool_bars()) {
        CAPTURE(bar->objectName());
        CHECK(window.toolBarArea(bar) == Qt::TopToolBarArea);
        if (bar != &main_bar) {
            CHECK(bar->geometry().top() == options.geometry().top());
        }
        CHECK(bar->height() == options.height());
        for (QAction* action : bar->actions()) {
            CAPTURE(action->objectName());
            CHECK(inside(*bar->widgetForAction(action), *bar));
        }
    }
    CHECK(tools.tool_bars()[1]->geometry().left() == 0);
    CHECK(options.geometry().left() == tools.tool_bars().back()->geometry().right() + 1);
    CHECK(window.workspace().width() == workspace.width());
    CHECK(window.workspace().geometry().top() == workspace.top() + main_bar.height());
    CHECK(window.workspace().geometry().bottom() == workspace.bottom());
    CHECK(window.minimumSizeHint().width() <= 1366);
    CHECK(window.minimumSizeHint().height() <= 768);
    // The options of every tool inside the options bar, the widest included.
    for (const SelectionTool tool :
         {SelectionTool::pointer, SelectionTool::rectangle, SelectionTool::wand,
          SelectionTool::brush, SelectionTool::eraser, SelectionTool::clone_stamp,
          SelectionTool::healing_brush, SelectionTool::spot_healing_brush, SelectionTool::gradient,
          SelectionTool::move}) {
        CAPTURE(starbench::app::SelectionTools::tool_name(tool));
        tools.set_tool(tool);
        settle();
        for (const QWidget* option : options.findChildren<QWidget*>()) {
            if (option->isVisible() && !option->objectName().isEmpty() &&
                !option->objectName().startsWith(QStringLiteral("qt_"))) {
                CAPTURE(option->objectName());
                CHECK(inside(*option, options));
            }
        }
        CHECK(options.geometry().right() < window.width());
    }
    tools.set_tool(SelectionTool::pointer);

    // Put back at the top from another edge, and by the default arrangement after it was moved
    // into the row of the others: in its own row again.
    starbench::app::PanelArrangement& arrangement = window.arrangement();
    const QRect row = main_bar.geometry();
    arrangement.move_tool_bar(main_bar, Qt::LeftToolBarArea);
    settle();
    REQUIRE(main_bar.orientation() == Qt::Vertical);
    arrangement.move_tool_bar(main_bar, Qt::TopToolBarArea);
    settle();
    CHECK(main_bar.geometry() == row);
    CHECK(window.workspace().geometry().top() == workspace.top() + main_bar.height());
    CHECK(all_inside(main_bar));
    window.insertToolBar(tools.options_bar(), &main_bar);
    settle();
    REQUIRE(main_bar.geometry().top() == options.geometry().top());
    arrangement.restore_default();
    settle();
    CHECK(main_bar.geometry() == row);
    CHECK(all_inside(main_bar));
    CHECK(options.geometry().left() == tools.tool_bars().back()->geometry().right() + 1);

    // Switched off, the bars are in one row again and the workspace has its room back.
    shown.entry()->trigger();
    settle();
    CHECK(main_bar.geometry().top() == options.geometry().top());
    CHECK(tools.tool_bars()[1]->geometry().left() == main_bar.geometry().right() + 1);
    CHECK(window.workspace().geometry() == workspace);
}

TEST_CASE("main tool bar: the View menu switches the buttons, and the next window keeps the "
          "choice",
          "[app][panels][main_tool_bar]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("main-tool-bar-stored"));
    {
        // Nothing stored: on, as the program starts.
        settings.store.remove(QString::fromLatin1(MainToolBar::key));
        MainWindow window(pool, settings.settings);
        auto* main_bar = window.findChild<MainToolBar*>();
        REQUIRE(main_bar != nullptr);
        CHECK(main_bar->labelled());
        QAction* entry = main_bar->switch_action();
        CHECK(entry->isCheckable());
        CHECK(entry->isChecked());
        CHECK(entry->objectName() == QStringLiteral("labelled_buttons"));
        CHECK_FALSE(entry->statusTip().isEmpty());
        // In the View menu with the entries of the panels, before Tool Bars.
        QMenu* view = nullptr;
        for (QAction* menu : window.menuBar()->actions()) {
            if (menu->menu() != nullptr && menu->menu()->actions().contains(entry)) {
                view = menu->menu();
            }
        }
        REQUIRE(view != nullptr);
        CHECK(view->title() == QStringLiteral("&View"));
        const QList<QAction*> entries = view->actions();
        CHECK(entries.indexOf(entry) + 1 ==
              entries.indexOf(window.arrangement().tool_bars_menu()->menuAction()));
        auto* tools = window.findChild<QAction*>(QStringLiteral("show_tool_panel"));
        auto* icons = window.findChild<QAction*>(QStringLiteral("show_process_icon_panel"));
        auto* workflows = window.findChild<QAction*>(QStringLiteral("show_workflows"));
        REQUIRE(entries.contains(tools));
        REQUIRE(entries.contains(icons));
        REQUIRE(entries.contains(workflows));
        CHECK(entries.indexOf(tools) + 1 == entries.indexOf(icons));
        CHECK(entries.indexOf(icons) + 1 == entries.indexOf(workflows));
        CHECK(entries.indexOf(workflows) + 1 == entries.indexOf(entry));
        // Switched off by the entry, and stored.
        entry->trigger();
        CHECK_FALSE(main_bar->labelled());
        CHECK_FALSE(settings.store.value(QString::fromLatin1(MainToolBar::key)).toBool());
    }
    {
        MainWindow window(pool, settings.settings);
        auto* main_bar = window.findChild<MainToolBar*>();
        REQUIRE(main_bar != nullptr);
        CHECK_FALSE(main_bar->labelled());
        CHECK_FALSE(main_bar->switch_action()->isChecked());
        main_bar->switch_action()->trigger();
        CHECK(main_bar->labelled());
    }
    MainWindow window(pool, settings.settings);
    auto* main_bar = window.findChild<MainToolBar*>();
    REQUIRE(main_bar != nullptr);
    CHECK(main_bar->labelled());
    CHECK(main_bar->switch_action()->isChecked());
}
