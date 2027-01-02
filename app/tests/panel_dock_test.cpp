// SPDX-License-Identifier: GPL-3.0-or-later

// The arrangement of the main window: the panels in dock widgets at their default places, moved
// to every edge, floated and put back, folded in each place, shown and hidden from the View
// menu, the console folded to its header; the tool bars in a row at the top, each at every edge
// and floating with every button reachable and working (also with the labelled buttons of the
// main tool bar), one choice of tool across them also with a bar hidden, shown and hidden from
// the View menu, their handles; the lock of the arrangement, which holds the headers, the
// separators, the tabs and the handles while folding, showing and hiding stay free; the floating
// panels hidden while the window is minimised and shown again with it; and the
// arrangement, the lock and the window's place, size and state stored by one window and
// restored by the next, and what an arrangement of the previous version gives. All through the
// program's own functions and simulated presses and drags of the pointer; how the
// window system moves and resizes windows by hand is not part of what the offscreen platform
// shows.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "panel_dock.h"
#include "selection_menu.h"
#include "selection_overlay.h"
#include "selection_tools.h"
#include "small_widgets.h"
#include "status_line.h"
#include "test_support.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QFontDatabase>
#include <QHoverEvent>
#include <QImage>
#include <QMdiArea>
#include <QMenu>
#include <QMenuBar>
#include <QMouseEvent>
#include <QScreen>
#include <QSignalSpy>
#include <QStatusBar>
#include <QStatusTipEvent>
#include <QStyle>
#include <QTabBar>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QWidgetAction>
#include <QWindow>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using starbench::app::MainWindow;
using starbench::app::PanelArrangement;
using starbench::app::PanelDock;
using starbench::app::PanelPlace;
using starbench::app::SectionBar;
using starbench::app::SelectionTool;
using starbench::app::SelectionTools;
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
    explicit Shown(const char* name, QSize size = {1366, 768})
        : settings(QStringLiteral("panels-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(size);
        window.show();
        settle();
    }

    [[nodiscard]] PanelArrangement& arrangement() const { return window.arrangement(); }
    [[nodiscard]] PanelDock& dock(const char* name) const {
        PanelDock* found = window.arrangement().dock(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return *found;
    }
    [[nodiscard]] SelectionTools& tools() const { return window.selection_menu().tools(); }
    [[nodiscard]] QAction* view_action(const char* name) const {
        auto* action = window.findChild<QAction*>(QString::fromLatin1(name));
        REQUIRE(action != nullptr);
        return action;
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// Drags the separator of the main window at the point by the distance, as the mouse does.
void drag_separator(MainWindow& window, QPoint at, QPoint by) {
    const auto send = [&](QEvent::Type type, QPoint point, Qt::MouseButton button,
                          Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(point), window.mapToGlobal(QPointF(point)), button, buttons,
                          {});
        QApplication::sendEvent(&window, &event);
    };
    send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
    send(QEvent::MouseMove, at + by, Qt::NoButton, Qt::LeftButton);
    // The main window moves its separators a moment after the pointer.
    QTest::qWait(20);
    send(QEvent::MouseButtonRelease, at + by, Qt::LeftButton, Qt::NoButton);
    settle();
}

/// Clicks the chevron of a panel's header, as the user folds or unfolds it.
void click_chevron(PanelDock& dock) {
    starbench::app::PanelHeader& header = dock.header();
    REQUIRE(header.isVisible());
    QTest::mouseClick(&header, Qt::LeftButton, {}, QPoint(10, header.height() / 2));
    settle();
}

bool fits_small_screen(const MainWindow& window) {
    return window.minimumSizeHint().width() <= 1366 && window.minimumSizeHint().height() <= 768;
}

/// Whether the start of the window's title lies on a screen.
bool on_a_screen(const QWidget& widget) {
    const QPoint corner = widget.frameGeometry().topLeft() + QPoint(4, 4);
    const QList<QScreen*> screens = QGuiApplication::screens();
    return std::any_of(screens.begin(), screens.end(), [&](const QScreen* screen) {
        return screen->availableGeometry().contains(corner);
    });
}

} // namespace

TEST_CASE("panels: the default arrangement", "[app][panels]") {
    Shown shown("default");
    MainWindow& window = shown.window;
    PanelDock& tools = shown.dock("tool_panel_dock");
    PanelDock& history = shown.dock("history_dock");
    PanelDock& layers = shown.dock("layers_dock");
    PanelDock& histogram = shown.dock("histogram_dock");
    PanelDock& console = shown.dock("console_dock");
    const QRect workspace = window.workspace().geometry();
    const std::vector<QToolBar*>& bars = shown.tools().tool_bars();
    REQUIRE(bars.size() == 4);
    QToolBar& options = *shown.tools().options_bar();

    // The tool panel at the left and the layers above the history above the histogram at the
    // right reach from the tool bars to the status line; the console lies below the workspace,
    // between them.
    CHECK(tools.place() == PanelPlace::left);
    CHECK(history.place() == PanelPlace::right);
    CHECK(layers.place() == PanelPlace::right);
    CHECK(histogram.place() == PanelPlace::right);
    CHECK(console.place() == PanelPlace::bottom);
    CHECK(tools.geometry().left() == 0);
    // 208 pixels since the quieter list (184 before), so that fewer names are cut.
    CHECK(tools.width() == 208);
    for (const PanelDock* column : {&layers, &history, &histogram}) {
        CHECK(column->width() == 240);
        CHECK(column->geometry().right() == window.width() - 1);
    }
    CHECK(layers.geometry().bottom() < history.geometry().top());
    CHECK(history.geometry().bottom() < histogram.geometry().top());
    CHECK(history.height() < layers.height());
    CHECK(histogram.height() <= history.height());
    CHECK(histogram.height() >= 120);
    CHECK(console.height() == 110);
    const int below_bars = bars.front()->geometry().bottom() + 1;
    const int status_top = window.statusBar()->geometry().top();
    for (const PanelDock* side : {&tools, &layers}) {
        CHECK(side->geometry().top() == below_bars);
    }
    CHECK(workspace.top() == below_bars);
    for (const PanelDock* side : {&tools, &histogram, &console}) {
        CHECK(side->geometry().bottom() + 1 == status_top);
    }
    // Between the panels and the workspace a line of one pixel, as between the panes before.
    CHECK(workspace.left() == tools.geometry().right() + 2);
    CHECK(workspace.right() + 2 == history.geometry().left());
    CHECK(histogram.geometry().left() == history.geometry().left());
    CHECK(workspace.bottom() + 2 == console.geometry().top());
    CHECK(console.geometry().left() == workspace.left());
    CHECK(console.geometry().right() == workspace.right());
    for (const PanelDock* dock : shown.arrangement().docks()) {
        CAPTURE(dock->objectName());
        // The list of the process icons waits for the View menu.
        CHECK(dock->isVisible() == (dock->objectName() != QStringLiteral("process_icon_dock")));
        CHECK_FALSE(dock->folded());
        CHECK_FALSE(dock->isFloating());
        // Docked, a panel's header is its title bar, without the buttons of a floating one.
        CHECK(dock->titleBarWidget() == &dock->header());
        const auto* hide =
            dock->header().findChild<QWidget*>(dock->objectName() + QStringLiteral("_hide"));
        REQUIRE(hide != nullptr);
        CHECK(hide->isHidden());
    }

    // The tool bars at the top in their order, side by side in one row, each with its handle
    // before its first button taking a few pixels; the options of the active tool after them in
    // the same row.
    const QStyle& style = *window.style();
    const int margin = style.pixelMetric(QStyle::PM_ToolBarItemMargin, nullptr, bars.front());
    const int spacing = style.pixelMetric(QStyle::PM_ToolBarItemSpacing, nullptr, bars.front());
    const int handle = style.pixelMetric(QStyle::PM_ToolBarHandleExtent, nullptr, bars.front());
    const int button = 30;
    const std::vector<std::pair<const char*, const char*>> names{
        {"undo_redo_bar", "Undo and Redo"},
        {"pointer_move_bar", "Pointer and Move"},
        {"selection_tool_bar", "Selection Tools"},
        {"painting_tool_bar", "Painting Tools"}};
    int row_width = 0;
    int buttons = 0;
    for (std::size_t i = 0; i < bars.size(); ++i) {
        QToolBar& bar = *bars[i];
        CAPTURE(i);
        CHECK(bar.objectName() == QString::fromLatin1(names[i].first));
        CHECK(bar.windowTitle() == QString::fromLatin1(names[i].second));
        CHECK(window.toolBarArea(&bar) == Qt::TopToolBarArea);
        CHECK_FALSE(window.toolBarBreak(&bar));
        CHECK(bar.isVisible());
        CHECK(bar.isMovable());
        CHECK(bar.isFloatable());
        CHECK(bar.orientation() == Qt::Horizontal);
        CHECK(bar.geometry().top() == bars.front()->geometry().top());
        // As high as the strip was: a button with the margins around it.
        CHECK(bar.height() == button + 2 * margin);
        if (i > 0) {
            CHECK(bar.geometry().left() == bars[i - 1]->geometry().right() + 1);
        }
        const QWidget* first = bar.widgetForAction(bar.actions().front());
        REQUIRE(first != nullptr);
        CHECK(first->x() - margin <= handle + spacing);
        row_width += bar.width();
        buttons += static_cast<int>(bar.actions().size());
    }
    CHECK(bars.front()->geometry().left() == 0);
    CHECK(window.toolBarArea(&options) == Qt::TopToolBarArea);
    CHECK_FALSE(options.isMovable());
    CHECK_FALSE(window.toolBarBreak(&options));
    CHECK(options.geometry().top() == bars.front()->geometry().top());
    CHECK(options.geometry().left() == bars.back()->geometry().right() + 1);
    CHECK(options.height() == bars.front()->height());
    // The row hardly longer than the one strip with its three separators was: its handle, the
    // buttons, the separators, the spacing between them and its margins.
    const int separator = style.pixelMetric(QStyle::PM_ToolBarSeparatorExtent, nullptr, &options);
    const int strip_width =
        2 * margin + handle + buttons * button + 3 * separator + (buttons + 2) * spacing;
    CAPTURE(row_width, strip_width);
    CHECK(row_width <= strip_width + 8);
    CHECK(fits_small_screen(window));
}

TEST_CASE("panels: every panel at every edge, folded there, floating and put back",
          "[app][panels]") {
    Shown shown("edges");
    MainWindow& window = shown.window;
    PanelArrangement& arrangement = shown.arrangement();
    const std::vector<std::pair<Qt::DockWidgetArea, PanelPlace>> edges{
        {Qt::LeftDockWidgetArea, PanelPlace::left},
        {Qt::RightDockWidgetArea, PanelPlace::right},
        {Qt::TopDockWidgetArea, PanelPlace::top},
        {Qt::BottomDockWidgetArea, PanelPlace::bottom}};
    for (const char* name :
         {"tool_panel_dock", "history_dock", "layers_dock", "histogram_dock", "console_dock"}) {
        PanelDock& dock = shown.dock(name);
        for (const auto& [area, place] : edges) {
            CAPTURE(name, static_cast<int>(place));
            arrangement.move_to(dock, area);
            settle();
            REQUIRE(dock.place() == place);
            CHECK(dock.isVisible());
            CHECK(fits_small_screen(window));
            // Only the panels sharing the edge fold with it.
            const auto others_unfolded = [&, edge = area] {
                return std::none_of(
                    arrangement.docks().begin(), arrangement.docks().end(), [&](PanelDock* other) {
                        return other != &dock && window.dockWidgetArea(other) != edge &&
                               other->folded();
                    });
            };

            // Folded by a click on its header: a strip at a side, its header elsewhere.
            const QSize unfolded = dock.size();
            click_chevron(dock);
            REQUIRE(dock.folded());
            const bool side = place == PanelPlace::left || place == PanelPlace::right;
            if (side) {
                CHECK(dock.width() == dock.strip_width());
                CHECK(dock.strip().isVisible());
            } else {
                CHECK(dock.height() == dock.header_height());
                CHECK(dock.header().isVisible());
            }
            CHECK_FALSE(dock.panel().isVisible());
            CHECK(others_unfolded());
            CHECK(fits_small_screen(window));

            // Unfolded by a click on the strip or the header: the size it had.
            if (side) {
                QTest::mouseClick(&dock.strip(), Qt::LeftButton, {},
                                  QPoint(dock.strip_width() / 2, 10));
                settle();
            } else {
                click_chevron(dock);
            }
            REQUIRE_FALSE(dock.folded());
            CHECK(dock.panel().isVisible());
            if (side) {
                CHECK(dock.width() == unfolded.width());
            } else {
                CHECK(dock.height() == unfolded.height());
            }
        }

        // Floating: a window of its own with the header as its title bar and the buttons that
        // put it back and hide it; folded it keeps its header, inside the frame line.
        CAPTURE(name);
        dock.float_out();
        settle();
        REQUIRE(dock.place() == PanelPlace::floating);
        CHECK(dock.isWindow());
        CHECK(dock.isVisible());
        CHECK((dock.windowFlags() & Qt::FramelessWindowHint) != 0);
        CHECK((dock.windowFlags() & Qt::X11BypassWindowManagerHint) == 0);
        CHECK(dock.titleBarWidget() == &dock.header());
        auto* put_back = dock.header().findChild<QAbstractButton*>(dock.objectName() +
                                                                   QStringLiteral("_put_back"));
        auto* hide =
            dock.header().findChild<QAbstractButton*>(dock.objectName() + QStringLiteral("_hide"));
        REQUIRE(put_back != nullptr);
        REQUIRE(hide != nullptr);
        CHECK(put_back->isVisible());
        CHECK(hide->isVisible());
        const int floating_width = dock.width();
        click_chevron(dock);
        REQUIRE(dock.folded());
        CHECK(dock.height() == dock.header_height() + 2);
        CHECK(dock.width() == floating_width);
        CHECK(dock.place() == PanelPlace::floating);
        click_chevron(dock);
        CHECK_FALSE(dock.folded());
        CHECK(dock.height() > dock.header_height() + 2);

        // Put back by its button: docked at the edge it lay at last.
        put_back->click();
        settle();
        CHECK_FALSE(dock.isFloating());
        CHECK(dock.place() == PanelPlace::bottom);
        CHECK_FALSE(put_back->isVisible());
        CHECK(dock.isVisible());
        arrangement.restore_default();
        settle();
    }
}

TEST_CASE("panels: the header of a panel shows where it is taken to be dragged", "[app][panels]") {
    Shown shown("grip");
    for (const char* name :
         {"tool_panel_dock", "history_dock", "layers_dock", "histogram_dock", "console_dock"}) {
        CAPTURE(name);
        PanelDock& dock = shown.dock(name);
        starbench::app::PanelHeader& header = dock.header();
        REQUIRE(header.isVisible());
        // The grip at the right end of the header, before the switches of the panel (Log of the
        // histogram), inside it, clear of the title's subject.
        const QRect grip = header.grip_rect();
        REQUIRE_FALSE(grip.isEmpty());
        CHECK(header.rect().contains(grip));
        int end = header.width();
        for (const QAbstractButton* button :
             header.findChildren<QAbstractButton*>(Qt::FindDirectChildrenOnly)) {
            if (button->isVisible()) {
                end = std::min(end, button->geometry().left());
            }
        }
        CHECK(grip.right() >= end - 4);
        CHECK(header.subject()->geometry().right() < grip.left());
        // It is drawn: its points differ from the bar around them.
        const QImage picture = header.grab().toImage();
        const QRgb bar = picture.pixel(grip.left() - 2, grip.center().y());
        int points = 0;
        for (int y = grip.top(); y <= grip.bottom(); ++y) {
            for (int x = grip.left(); x <= grip.right(); ++x) {
                points += picture.pixel(x, y) != bar ? 1 : 0;
            }
        }
        CHECK(points >= 12);
        // Over the part that drags, the pointer is an open hand and the grip brightens; over
        // the chevron and the title, which fold the panel, it is the usual one.
        const auto hover = [&](QPoint at) {
            QHoverEvent move(QEvent::HoverMove, QPointF(at), header.mapToGlobal(QPointF(at)),
                             QPointF(-1.0, -1.0));
            QApplication::sendEvent(&header, &move);
        };
        hover(grip.center());
        CHECK(header.cursor().shape() == Qt::OpenHandCursor);
        CHECK(header.grab().toImage().copy(grip) != picture.copy(grip));
        hover(QPoint(10, header.height() / 2));
        CHECK(header.cursor().shape() != Qt::OpenHandCursor);
        CHECK(header.grab().toImage().copy(grip) == picture.copy(grip));
    }
    // A header that is no dock widget's title bar drags nothing and shows no grip.
    starbench::app::PanelHeader plain(QStringLiteral("Plain"), starbench::app::Icon::chevron_down);
    plain.resize(200, plain.sizeHint().height());
    CHECK(plain.grip_rect().isEmpty());
}

TEST_CASE("panels: stacked as tabs, panels fold with their edge", "[app][panels]") {
    Shown shown("tabs");
    MainWindow& window = shown.window;
    PanelDock& history = shown.dock("history_dock");
    PanelDock& layers = shown.dock("layers_dock");
    window.tabifyDockWidget(&history, &layers);
    settle();
    CHECK(window.tabifiedDockWidgets(&history).contains(&layers));
    // The layers are in front; the View menu brings the history to the front.
    QAction* show_history = shown.view_action("show_history");
    CHECK_FALSE(show_history->isChecked());
    show_history->trigger();
    settle();
    CHECK(show_history->isChecked());
    CHECK_FALSE(history.visibleRegion().isEmpty());

    click_chevron(history);
    CHECK(history.folded());
    CHECK(layers.folded());
    CHECK(history.width() == history.strip_width());
    QAction* show_layers = shown.view_action("show_layers");
    CHECK_FALSE(show_layers->isChecked());
    show_layers->trigger();
    settle();
    CHECK_FALSE(layers.folded());
    CHECK_FALSE(history.folded());
    CHECK(show_layers->isChecked());
}

TEST_CASE("panels: four panels in a column have their heights again after folding",
          "[app][panels]") {
    Shown shown("column-of-four");
    PanelDock& history = shown.dock("history_dock");
    PanelDock& tools = shown.dock("tool_panel_dock");
    // The tool panel joins the three panels at the right.
    shown.arrangement().move_to(tools, Qt::RightDockWidgetArea);
    settle();
    std::vector<PanelDock*> column;
    for (PanelDock* dock : shown.arrangement().docks()) {
        if (!dock->isFloating() && dock->isVisible() &&
            shown.window.dockWidgetArea(dock) == Qt::RightDockWidgetArea) {
            column.push_back(dock);
        }
    }
    REQUIRE(column.size() == 4);
    std::vector<QSize> before;
    for (const PanelDock* dock : column) {
        before.push_back(dock->size());
    }

    for (int round = 0; round < 3; ++round) {
        history.set_folded(true);
        settle();
        REQUIRE(tools.folded());
        history.set_folded(false);
        settle();
        REQUIRE_FALSE(tools.folded());
        for (std::size_t i = 0; i < column.size(); ++i) {
            INFO(column[i]->objectName().toStdString() << " in round " << round);
            CHECK(column[i]->size() == before[i]);
        }
    }
}

TEST_CASE("panels: the View menu hides and shows each panel", "[app][panels]") {
    Shown shown("view");
    MainWindow& window = shown.window;
    const std::vector<std::pair<const char*, const char*>> entries{
        {"show_console", "console_dock"},
        {"show_history", "history_dock"},
        {"show_layers", "layers_dock"},
        {"show_histogram", "histogram_dock"},
        {"show_tool_panel", "tool_panel_dock"}};
    const auto area = [&] { return window.workspace().width() * window.workspace().height(); };
    for (const auto& [entry, name] : entries) {
        CAPTURE(entry);
        QAction* action = shown.view_action(entry);
        PanelDock& dock = shown.dock(name);
        REQUIRE(action->isChecked());
        const QSize workspace = window.workspace().size();
        const int before = area();
        // The layers, the history and the histogram share the column at the right: the others
        // take the room there; elsewhere the workspace takes it.
        const bool column = dock.place() == PanelPlace::right;
        const auto partners_height = [&] {
            int height = 0;
            for (const char* other : {"layers_dock", "history_dock", "histogram_dock"}) {
                if (std::string(other) != name) {
                    height += shown.dock(other).height();
                }
            }
            return height;
        };
        const int partner_height = partners_height();
        action->trigger();
        settle();
        CHECK_FALSE(action->isChecked());
        CHECK_FALSE(dock.isVisible());
        if (column) {
            CHECK(partners_height() > partner_height);
            CHECK(area() == before);
        } else {
            CHECK(area() > before);
        }
        action->trigger();
        settle();
        CHECK(action->isChecked());
        CHECK(dock.isVisible());
        CHECK(window.workspace().size() == workspace);

        // Folded, the entry is not checked; choosing it unfolds the panel.
        dock.set_folded(true);
        settle();
        CHECK_FALSE(action->isChecked());
        action->trigger();
        settle();
        CHECK(action->isChecked());
        CHECK_FALSE(dock.folded());
        CHECK(dock.isVisible());
    }
    // A floating panel is hidden by the button of its header too, and comes back floating.
    PanelDock& history = shown.dock("history_dock");
    history.float_out();
    settle();
    auto* hide = history.header().findChild<QAbstractButton*>(QStringLiteral("history_dock_hide"));
    REQUIRE(hide != nullptr);
    hide->click();
    settle();
    CHECK_FALSE(history.isVisible());
    CHECK_FALSE(shown.view_action("show_history")->isChecked());
    shown.view_action("show_history")->trigger();
    settle();
    CHECK(history.isVisible());
    CHECK(history.isFloating());
}

TEST_CASE("panels: folded, the console is its header at the bottom and the workspace gets the "
          "room",
          "[app][panels]") {
    Shown shown("console");
    MainWindow& window = shown.window;
    PanelDock& console = shown.dock("console_dock");
    const int status_top = window.statusBar()->geometry().top();
    const auto at_bottom = [&] { return console.geometry().bottom() + 1 == status_top; };
    const auto workspace_meets_console = [&] {
        return window.workspace().geometry().bottom() + 2 == console.geometry().top();
    };
    const auto divider = [&] {
        return QPoint(console.geometry().center().x(), console.geometry().top() - 1);
    };
    REQUIRE(console.height() == 110);

    // The divider between the workspace and the console dragged up: the console is higher.
    drag_separator(window, divider(), QPoint(0, -60));
    const int dragged = console.height();
    CHECK(dragged == 170);
    CHECK(at_bottom());
    CHECK(workspace_meets_console());

    // Folded by its chevron: exactly its header, directly above the status line.
    click_chevron(console);
    REQUIRE(console.folded());
    CHECK_FALSE(window.console().expanded());
    CHECK(console.height() == console.header_height());
    CHECK(console.header().height() == console.header_height());
    CHECK(console.header().geometry().bottom() == console.height() - 1);
    CHECK(at_bottom());
    CHECK(workspace_meets_console());
    // Folded, it cannot be dragged higher.
    drag_separator(window, divider(), QPoint(0, -60));
    CHECK(console.height() == console.header_height());
    CHECK(at_bottom());

    // Unfolded: the height it had.
    click_chevron(console);
    CHECK_FALSE(console.folded());
    CHECK(console.height() == dragged);
    CHECK(at_bottom());
    CHECK(workspace_meets_console());

    // Made as low as it goes: two lines of messages under its header.
    drag_separator(window, divider(), QPoint(0, 400));
    const int line =
        QFontMetrics(QFontDatabase::systemFont(QFontDatabase::FixedFont)).lineSpacing();
    const int lowest = console.height();
    CAPTURE(lowest, line, console.header_height());
    CHECK(lowest >= console.header_height() + 2 * line);
    CHECK(lowest <= console.header_height() + 2 * line + 16);
    CHECK(at_bottom());
    click_chevron(console);
    CHECK(console.height() == console.header_height());
    click_chevron(console);
    CHECK(console.height() == lowest);

    // At a side it folds to a strip, floating to its header.
    shown.arrangement().move_to(console, Qt::RightDockWidgetArea);
    settle();
    click_chevron(console);
    CHECK(console.width() == console.strip_width());
    console.set_folded(false);
    console.float_out();
    settle();
    click_chevron(console);
    CHECK(console.height() == console.header_height() + 2);
}

namespace {

/// The tools in the order of their bars.
const std::vector<SelectionTool> all_tools{
    SelectionTool::pointer,     SelectionTool::move,          SelectionTool::rectangle,
    SelectionTool::ellipse,     SelectionTool::lasso,         SelectionTool::polygon,
    SelectionTool::wand,        SelectionTool::brush,         SelectionTool::eraser,
    SelectionTool::clone_stamp, SelectionTool::healing_brush, SelectionTool::spot_healing_brush,
    SelectionTool::gradient};

/// A main window with an image open, so that the tools show all their options and undo and redo
/// have a step to take back.
struct WithImage : Shown {
    explicit WithImage(const char* name) : Shown(name) {
        const std::filesystem::path directory =
            starbench::test::fresh_directory(std::string("app_panels_") + name);
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3, 7),
                              directory / "field.fits");
        window.open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        settle();
    }

    [[nodiscard]] std::size_t position() const {
        return window.image_windows().front()->session().document().history_position();
    }

    /// Makes a step on the image, a selection, and waits for it.
    void make_step() {
        const std::size_t before = position();
        window.image_windows().front()->session().select_shape(
            tools().owner(), starbench::SelectionShape::rectangle(2.0, 2.0, 20.0, 18.0), 0.0,
            starbench::SelectionCombination::replace);
        REQUIRE(wait_until([&] { return position() == before + 1; }));
        settle();
    }
};

/// Whether the widget lies whole inside the bar, not folded into its extension menu.
bool inside(const QWidget& widget, const QToolBar& bar) {
    const QRect in_bar(widget.mapTo(&bar, QPoint(0, 0)), widget.size());
    const auto* more = bar.findChild<QWidget*>(QStringLiteral("qt_toolbar_ext_button"));
    return widget.isVisible() && bar.rect().contains(in_bar) &&
           (more == nullptr || !more->isVisible());
}

/// Clicks a labelled button of the main tool bar (main_tool_bar.h) and checks that it shows its
/// name beside its symbol along the window and its symbol alone upright, and that it triggers its
/// action; a file dialog it opens is closed.
void check_labelled(WithImage& shown, QToolButton& button, Qt::Orientation orientation) {
    CHECK(button.toolButtonStyle() ==
          (orientation == Qt::Vertical ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon));
    QAction* action = button.defaultAction();
    REQUIRE(action != nullptr);
    REQUIRE(action->isEnabled());
    const QSignalSpy triggered(action, &QAction::triggered);
    QTimer closer;
    closer.setInterval(10);
    QObject::connect(&closer, &QTimer::timeout, &closer, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
        }
    });
    closer.start();
    // Beside the arrow of a menu, where the action is triggered.
    QTest::mouseClick(&button, Qt::LeftButton, {}, QPoint(6, button.height() / 2));
    settle();
    CHECK(triggered.count() == 1);
    shown.window.selection_menu().set_overlay(starbench::app::SelectionOverlay::tint);
}

/// Clicks every button of the bar and checks that it works: a tool's button chooses the tool,
/// whose options are shown inside the options bar; undo and redo take a step back and forth.
void check_buttons(WithImage& shown, QToolBar& bar) {
    SelectionTools& tools = shown.tools();
    QToolBar& options = *tools.options_bar();
    for (QAction* action : bar.actions()) {
        CAPTURE(action->objectName());
        QWidget* button = bar.widgetForAction(action);
        REQUIRE(button != nullptr);
        CHECK(inside(*button, bar));
        if (qobject_cast<QWidgetAction*>(action) != nullptr) {
            auto* labelled = qobject_cast<QToolButton*>(button);
            REQUIRE(labelled != nullptr);
            check_labelled(shown, *labelled, bar.orientation());
            continue;
        }
        const auto tool = std::find_if(all_tools.begin(), all_tools.end(),
                                       [&](SelectionTool t) { return tools.action(t) == action; });
        if (tool == all_tools.end()) {
            // Undo or redo: a step to take back first.
            const bool undo = action == shown.window.undo_action();
            if (undo) {
                shown.make_step();
            }
            const std::size_t before = shown.position();
            REQUIRE(action->isEnabled());
            QTest::mouseClick(button, Qt::LeftButton);
            CHECK(wait_until([&] { return shown.position() == (undo ? before - 1 : before + 1); }));
            settle();
            continue;
        }
        tools.set_tool(*tool == SelectionTool::pointer ? SelectionTool::move
                                                       : SelectionTool::pointer);
        settle();
        QTest::mouseClick(button, Qt::LeftButton);
        settle();
        CHECK(tools.tool() == *tool);
        CHECK(action->isChecked());
        int shown_options = 0;
        for (const QWidget* option : options.findChildren<QWidget*>()) {
            if (option->isVisible() && !option->objectName().isEmpty() &&
                !option->objectName().startsWith(QStringLiteral("qt_"))) {
                CAPTURE(option->objectName());
                CHECK(inside(*option, options));
                ++shown_options;
            }
        }
        if (*tool != SelectionTool::move) {
            CHECK(shown_options > 0);
        }
    }
    tools.set_tool(SelectionTool::pointer);
    settle();
}

} // namespace

TEST_CASE("panels: each tool bar at every edge and floating, every button reachable and working",
          "[app][panels][tools]") {
    // Also with the labelled buttons of the main tool bar (main_tool_bar.h) in the first bar.
    const bool labelled = GENERATE(false, true);
    CAPTURE(labelled);
    WithImage shown(labelled ? "bars-labelled" : "bars");
    MainWindow& window = shown.window;
    if (labelled) {
        shown.view_action("labelled_buttons")->trigger();
        settle();
    }
    SelectionTools& tools = shown.tools();
    QToolBar& options = *tools.options_bar();
    PanelArrangement& arrangement = shown.arrangement();
    const int bar_height = options.height();
    const QSize workspace = window.workspace().size();

    for (QToolBar* bar : tools.tool_bars()) {
        CAPTURE(bar->objectName());
        for (const Qt::ToolBarArea area : {Qt::LeftToolBarArea, Qt::RightToolBarArea,
                                           Qt::BottomToolBarArea, Qt::TopToolBarArea}) {
            CAPTURE(static_cast<int>(area));
            arrangement.move_tool_bar(*bar, area);
            settle();
            CHECK(window.toolBarArea(bar) == area);
            CHECK_FALSE(bar->isFloating());
            CHECK(bar->isVisible());
            const bool side = area == Qt::LeftToolBarArea || area == Qt::RightToolBarArea;
            CHECK(bar->orientation() == (side ? Qt::Vertical : Qt::Horizontal));
            // The options stay at the top, at the height of the bars, after the bars there.
            CHECK(window.toolBarArea(&options) == Qt::TopToolBarArea);
            CHECK(options.isVisible());
            CHECK(options.height() == bar_height);
            for (const QToolBar* other : tools.tool_bars()) {
                if (other != bar) {
                    CHECK(window.toolBarArea(other) == Qt::TopToolBarArea);
                    // The labelled main tool bar has a row of its own above the others.
                    if (labelled && other == tools.tool_bars().front()) {
                        CHECK(other->geometry().bottom() < options.geometry().top());
                    } else {
                        CHECK(other->geometry().top() == options.geometry().top());
                    }
                    CHECK(other->geometry().left() < options.geometry().left());
                }
            }
            check_buttons(shown, *bar);
            CHECK(fits_small_screen(window));
        }
        // Back at the top, the workspace has the room it had.
        settle();
        CHECK(window.workspace().size() == workspace);

        // Floating: a small tool window of its own with the bar's name. The tools still answer
        // to their shortcuts in the main window, and the bar's status tips reach the main
        // window's status line.
        arrangement.move_tool_bar(*bar, Qt::NoToolBarArea);
        settle();
        REQUIRE(bar->isFloating());
        CHECK(bar->isWindow());
        CHECK(bar->isVisible());
        CHECK((bar->windowFlags() & Qt::Tool) == Qt::Tool);
        CHECK_FALSE(bar->windowTitle().isEmpty());
        CHECK(bar->width() < (labelled && bar == tools.tool_bars().front() ? 600 : 400));
        CHECK(bar->height() < 100);
        check_buttons(shown, *bar);
        window.status_line().clearMessage();
        QWidget* button = bar->widgetForAction(bar->actions().front());
        QStatusTipEvent tip(QStringLiteral("What the button does."));
        QApplication::sendEvent(button, &tip);
        CHECK(window.status_line().text() == QStringLiteral("What the button does."));
        QStatusTipEvent gone{QString()};
        QApplication::sendEvent(button, &gone);
        window.activateWindow();
        REQUIRE(QTest::qWaitForWindowActive(&window));
        for (const SelectionTool tool : all_tools) {
            if (tools.tool_bar(tool) == bar) {
                CAPTURE(SelectionTools::tool_name(tool));
                tools.set_tool(tool == SelectionTool::pointer ? SelectionTool::move
                                                              : SelectionTool::pointer);
                QTest::keySequence(&window.workspace(), tools.action(tool)->shortcut());
                settle();
                CHECK(tools.tool() == tool);
            }
        }
        tools.set_tool(SelectionTool::pointer);

        // Back at the top by the default arrangement, in its place, the options after the bars.
        arrangement.restore_default();
        settle();
        CHECK_FALSE(bar->isFloating());
        CHECK(window.toolBarArea(bar) == Qt::TopToolBarArea);
        // The labelled main tool bar in its row above the others.
        const std::size_t first = labelled ? 1 : 0;
        if (labelled) {
            CHECK(tools.tool_bars().front()->geometry().bottom() + 1 == options.geometry().top());
            CHECK(tools.tool_bars()[first]->geometry().left() == 0);
        }
        for (std::size_t i = first + 1; i < tools.tool_bars().size(); ++i) {
            CHECK(tools.tool_bars()[i]->geometry().left() ==
                  tools.tool_bars()[i - 1]->geometry().right() + 1);
        }
        CHECK(options.geometry().top() == tools.tool_bars()[first]->geometry().top());
        CHECK(options.geometry().left() == tools.tool_bars().back()->geometry().right() + 1);
        CHECK_FALSE(window.toolBarBreak(&options));
        CHECK(window.workspace().size() == workspace);
    }
}

TEST_CASE("panels: the tools are one choice across the bars, also with a bar hidden",
          "[app][panels][tools]") {
    WithImage shown("choice");
    MainWindow& window = shown.window;
    SelectionTools& tools = shown.tools();
    QToolBar& options = *tools.options_bar();
    window.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&window));
    const auto checked = [&] {
        int count = 0;
        for (const SelectionTool tool : all_tools) {
            count += tools.action(tool)->isChecked() ? 1 : 0;
        }
        return count;
    };
    const auto feather_shown = [&] {
        const auto* feather = options.findChild<QWidget*>(QStringLiteral("tool_feather"));
        return feather != nullptr && feather->isVisible();
    };
    const auto brush_shown = [&] {
        const auto* size = options.findChild<QWidget*>(QStringLiteral("brush_size"));
        return size != nullptr && size->isVisible();
    };
    // From a bar to another by a click: the tool of the first bar is no longer chosen, and the
    // options follow the tool, whichever bar it is in.
    QTest::mouseClick(
        tools.tool_bar(SelectionTool::brush)->widgetForAction(tools.action(SelectionTool::brush)),
        Qt::LeftButton);
    settle();
    CHECK(tools.tool() == SelectionTool::brush);
    CHECK(brush_shown());
    CHECK_FALSE(feather_shown());
    QTest::mouseClick(
        tools.tool_bar(SelectionTool::lasso)->widgetForAction(tools.action(SelectionTool::lasso)),
        Qt::LeftButton);
    settle();
    CHECK(tools.tool() == SelectionTool::lasso);
    CHECK_FALSE(tools.action(SelectionTool::brush)->isChecked());
    CHECK(checked() == 1);
    CHECK(feather_shown());
    CHECK_FALSE(brush_shown());

    // Every bar hidden in turn: its tools are still chosen by their keys and their menu
    // entries, one at a time.
    QMenu* selection_menu = window.selection_menu().menu();
    QMenu* layer_menu = window.layer_menu();
    for (QToolBar* bar : tools.tool_bars()) {
        CAPTURE(bar->objectName());
        QAction* entry = window.findChild<QAction*>(QStringLiteral("show_") + bar->objectName());
        REQUIRE(entry != nullptr);
        entry->trigger();
        settle();
        REQUIRE_FALSE(bar->isVisible());
        for (const SelectionTool tool : all_tools) {
            if (tools.tool_bar(tool) != bar) {
                continue;
            }
            CAPTURE(SelectionTools::tool_name(tool));
            QAction* action = tools.action(tool);
            const SelectionTool other =
                tool == SelectionTool::pointer ? SelectionTool::move : SelectionTool::pointer;
            tools.set_tool(other);
            QTest::keySequence(&window.workspace(), action->shortcut());
            settle();
            CHECK(tools.tool() == tool);
            CHECK(checked() == 1);
            tools.set_tool(other);
            CHECK((selection_menu->actions().contains(action) ||
                   layer_menu->actions().contains(action)));
            action->trigger();
            // The options row is laid out again when the alignment control changes.
            settle();
            CHECK(tools.tool() == tool);
            CHECK(checked() == 1);
            CHECK(brush_shown() == starbench::app::is_paint_tool(tool));
        }
        entry->trigger();
        settle();
        CHECK(bar->isVisible());
    }
    // Undo and redo work by their keys with their bar hidden too.
    QToolBar& history = *tools.tool_bars().front();
    window.findChild<QAction*>(QStringLiteral("show_undo_redo_bar"))->trigger();
    REQUIRE_FALSE(history.isVisible());
    const std::size_t before = shown.position();
    shown.make_step();
    QTest::keySequence(&window.workspace(), window.undo_action()->shortcut());
    CHECK(wait_until([&] { return shown.position() == before; }));
}

TEST_CASE("panels: the View menu hides and shows each tool bar", "[app][panels][tools]") {
    Shown shown("view-bars");
    MainWindow& window = shown.window;
    PanelArrangement& arrangement = shown.arrangement();
    QMenu* menu = arrangement.tool_bars_menu();
    REQUIRE(menu != nullptr);
    // The submenu is in the View menu, before Default Arrangement.
    QMenu* view = nullptr;
    for (QAction* entry : window.menuBar()->actions()) {
        if (entry->menu() != nullptr && entry->menu()->actions().contains(menu->menuAction())) {
            view = entry->menu();
        }
    }
    REQUIRE(view != nullptr);
    const QList<QAction*> entries = view->actions();
    CHECK(entries.indexOf(menu->menuAction()) + 1 == entries.indexOf(arrangement.default_action()));

    const std::vector<QToolBar*>& bars = shown.tools().tool_bars();
    REQUIRE(menu->actions().size() == static_cast<qsizetype>(bars.size()));
    for (std::size_t i = 0; i < bars.size(); ++i) {
        QToolBar& bar = *bars[i];
        CAPTURE(bar.objectName());
        QAction* entry = menu->actions()[static_cast<qsizetype>(i)];
        CHECK(entry->text() == bar.windowTitle());
        CHECK(entry->objectName() == QStringLiteral("show_") + bar.objectName());
        CHECK_FALSE(entry->statusTip().isEmpty());
        REQUIRE(entry->isChecked());
        const QRect before = bar.geometry();
        entry->trigger();
        settle();
        CHECK_FALSE(entry->isChecked());
        CHECK_FALSE(bar.isVisible());
        // The other bars and the options stay in the row.
        CHECK(window.toolBarArea(shown.tools().options_bar()) == Qt::TopToolBarArea);
        CHECK(shown.tools().options_bar()->isVisible());
        entry->trigger();
        settle();
        CHECK(entry->isChecked());
        CHECK(bar.isVisible());
        CHECK(bar.geometry() == before);
    }

    // A hidden bar keeps its place at another edge; Default Arrangement shows it at the top.
    QToolBar& painting = *bars.back();
    arrangement.move_tool_bar(painting, Qt::RightToolBarArea);
    settle();
    painting.toggleViewAction()->trigger();
    settle();
    REQUIRE_FALSE(painting.isVisible());
    painting.toggleViewAction()->trigger();
    settle();
    CHECK(window.toolBarArea(&painting) == Qt::RightToolBarArea);
    painting.toggleViewAction()->trigger();
    bars.front()->toggleViewAction()->trigger();
    settle();
    arrangement.default_action()->trigger();
    settle();
    for (QToolBar* bar : bars) {
        CAPTURE(bar->objectName());
        CHECK(bar->isVisible());
        CHECK(bar->toggleViewAction()->isChecked());
        CHECK(window.toolBarArea(bar) == Qt::TopToolBarArea);
    }
    CHECK(painting.geometry().right() + 1 == shown.tools().options_bar()->geometry().left());
}

TEST_CASE("panels: the handle of a tool bar shows where it is taken to be dragged",
          "[app][panels][tools]") {
    Shown shown("bar-grip");
    for (QToolBar* plain : shown.tools().tool_bars()) {
        auto* bar = qobject_cast<SectionBar*>(plain);
        REQUIRE(bar != nullptr);
        CAPTURE(bar->objectName());
        for (const Qt::ToolBarArea area : {Qt::TopToolBarArea, Qt::LeftToolBarArea}) {
            CAPTURE(static_cast<int>(area));
            shown.arrangement().move_tool_bar(*bar, area);
            settle();
            // The grip before the first button, the handle inside it.
            const QRect handle = bar->handle_rect();
            const QRect grip = bar->grip_rect();
            REQUIRE_FALSE(handle.isEmpty());
            CHECK(grip.contains(handle));
            CHECK(bar->rect().contains(grip));
            const QWidget* first = bar->widgetForAction(bar->actions().front());
            REQUIRE(first != nullptr);
            CHECK_FALSE(grip.intersects(first->geometry()));
            // It is drawn: points that differ from the bar around them, with a gap of two pixels
            // at least before the first button.
            const QImage picture = bar->grab().toImage();
            const QRgb ground = picture.pixel(grip.topLeft() + QPoint(1, 1));
            int points = 0;
            for (int y = grip.top(); y <= grip.bottom(); ++y) {
                for (int x = grip.left(); x <= grip.right(); ++x) {
                    points += picture.pixel(x, y) != ground ? 1 : 0;
                }
            }
            CHECK(points >= 24);
            const bool horizontal = area == Qt::TopToolBarArea;
            int in_gap = 0;
            for (int step = 1; step <= 2; ++step) {
                // Across the bar, but for the line that divides it from the workspace.
                for (int across = 0; across < (horizontal ? grip.height() : grip.width()) - 1;
                     ++across) {
                    const QPoint at = horizontal ? QPoint(first->x() - step, across)
                                                 : QPoint(across, first->y() - step);
                    in_gap += picture.pixel(at) != ground ? 1 : 0;
                }
            }
            CHECK(in_gap == 0);
            // Over the grip the pointer is an open hand and the grip brightens; over a button it
            // is the usual one.
            const auto hover = [&](QPoint at) {
                QHoverEvent move(QEvent::HoverMove, QPointF(at), bar->mapToGlobal(QPointF(at)),
                                 QPointF(-1.0, -1.0));
                QApplication::sendEvent(bar, &move);
            };
            for (const QPoint at : {handle.center(), grip.topLeft() + QPoint(1, 1)}) {
                hover(at);
                CHECK(bar->grip_hot());
                CHECK(bar->cursor().shape() == Qt::OpenHandCursor);
            }
            CHECK(bar->grab().toImage().copy(grip) != picture.copy(grip));
            hover(first->geometry().center());
            CHECK_FALSE(bar->grip_hot());
            CHECK(bar->cursor().shape() != Qt::OpenHandCursor);
            CHECK(bar->grab().toImage().copy(grip) == picture.copy(grip));
            // The tooltip names the bar and says where it can go.
            QHelpEvent help(QEvent::ToolTip, handle.center(), bar->mapToGlobal(handle.center()));
            QApplication::sendEvent(bar, &help);
            CHECK(QToolTip::text() == bar->grip_tip());
            CHECK(bar->grip_tip().startsWith(bar->windowTitle()));
            QToolTip::hideText();
        }
        shown.arrangement().restore_default();
        settle();
    }
}

TEST_CASE("panels: what a floating panel explains reaches the status line", "[app][panels]") {
    Shown shown("tips");
    PanelDock& history = shown.dock("history_dock");
    history.float_out();
    settle();
    REQUIRE(history.isWindow());
    QStatusTipEvent tip(QStringLiteral("What the row does."));
    QApplication::sendEvent(&history.header(), &tip);
    CHECK(shown.window.status_line().text() == QStringLiteral("What the row does."));
    QStatusTipEvent gone{QString()};
    QApplication::sendEvent(&history.header(), &gone);
}

TEST_CASE("panels: floating panels go with the minimised window and come back with it",
          "[app][panels][minimised]") {
    Shown shown("minimised");
    MainWindow& window = shown.window;
    PanelDock& layers = shown.dock("layers_dock");
    PanelDock& console = shown.dock("console_dock");
    PanelDock& history = shown.dock("history_dock");
    layers.float_out();
    console.float_out();
    // A floating panel hidden by hand stays hidden.
    history.float_out();
    settle();
    history.hide();
    settle();
    REQUIRE(layers.isVisible());
    REQUIRE(console.isVisible());

    window.showMinimized();
    settle();
    CHECK_FALSE(layers.isVisible());
    CHECK_FALSE(console.isVisible());
    // The docked panels are part of the main window.
    CHECK_FALSE(shown.dock("histogram_dock").isHidden());
    window.showNormal();
    settle();
    CHECK(layers.isVisible());
    CHECK(console.isVisible());
    CHECK(layers.isFloating());
    CHECK(console.isFloating());
    CHECK_FALSE(history.isVisible());
}

TEST_CASE("panels: the arrangement is stored by one window and restored by the next",
          "[app][panels]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panels-store"));
    // A size and place inside the screen, which the window gets back whole.
    const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
    const QRect stored(available.topLeft() + QPoint(13, 17), available.size() - QSize(40, 40));
    {
        MainWindow first(pool, settings.settings);
        first.set_confirm_discard(false);
        // Nothing stored yet: the default arrangement stays.
        CHECK_FALSE(first.restore_arrangement());
        first.setGeometry(stored);
        first.show();
        settle();
        PanelArrangement& arrangement = first.arrangement();
        arrangement.move_to(*arrangement.dock(QStringLiteral("tool_panel_dock")),
                            Qt::RightDockWidgetArea);
        arrangement.dock(QStringLiteral("history_dock"))->float_out();
        arrangement.dock(QStringLiteral("layers_dock"))->hide();
        arrangement.dock(QStringLiteral("console_dock"))->set_folded(true);
        // The tool bars: Undo and Redo at the left, Pointer and Move at the bottom, Selection
        // Tools floating, Painting Tools hidden.
        const std::vector<QToolBar*>& bars = first.selection_menu().tools().tool_bars();
        arrangement.move_tool_bar(*bars[0], Qt::LeftToolBarArea);
        arrangement.move_tool_bar(*bars[1], Qt::BottomToolBarArea);
        arrangement.move_tool_bar(*bars[2], Qt::NoToolBarArea);
        bars[3]->toggleViewAction()->trigger();
        settle();
        bars[2]->move(available.topLeft() + QPoint(200, 150));
        settle();
        REQUIRE(first.geometry() == stored);
        first.close();
    }
    MainWindow second(pool, settings.settings);
    second.set_confirm_discard(false);
    second.resize(600, 400);
    REQUIRE(second.restore_arrangement());
    CHECK_FALSE(second.findChild<QAction*>(QStringLiteral("show_layers"))->isChecked());
    second.show();
    settle();
    // The size exactly; the place within what the offscreen platform counts for a frame, which
    // it adds to or takes from a window that is placed before it is shown.
    CHECK(second.size() == stored.size());
    CHECK(std::abs(second.x() - stored.x()) <= 16);
    CHECK(std::abs(second.y() - stored.y()) <= 16);
    PanelArrangement& arrangement = second.arrangement();
    PanelDock& tools = *arrangement.dock(QStringLiteral("tool_panel_dock"));
    PanelDock& history = *arrangement.dock(QStringLiteral("history_dock"));
    PanelDock& layers = *arrangement.dock(QStringLiteral("layers_dock"));
    PanelDock& console = *arrangement.dock(QStringLiteral("console_dock"));
    PanelDock& histogram = *arrangement.dock(QStringLiteral("histogram_dock"));
    const std::vector<QToolBar*>& bars = second.selection_menu().tools().tool_bars();
    CHECK(tools.place() == PanelPlace::right);
    CHECK(histogram.place() == PanelPlace::right);
    CHECK(histogram.isVisible());
    CHECK(history.place() == PanelPlace::floating);
    CHECK(history.isVisible());
    CHECK((history.windowFlags() & Qt::FramelessWindowHint) != 0);
    CHECK(on_a_screen(history));
    CHECK_FALSE(layers.isVisible());
    CHECK(console.folded());
    CHECK(console.height() == console.header_height());
    CHECK(second.toolBarArea(bars[0]) == Qt::LeftToolBarArea);
    CHECK(bars[0]->orientation() == Qt::Vertical);
    CHECK(bars[0]->isVisible());
    CHECK(second.toolBarArea(bars[1]) == Qt::BottomToolBarArea);
    CHECK(bars[1]->isVisible());
    CHECK(bars[2]->isFloating());
    CHECK(bars[2]->isVisible());
    CHECK(on_a_screen(*bars[2]));
    CHECK(std::abs(bars[2]->x() - (available.left() + 200)) <= 16);
    CHECK(std::abs(bars[2]->y() - (available.top() + 150)) <= 16);
    CHECK_FALSE(bars[3]->isVisible());
    CHECK_FALSE(bars[3]->toggleViewAction()->isChecked());
    CHECK(second.toolBarArea(second.selection_menu().tools().options_bar()) == Qt::TopToolBarArea);
    CHECK_FALSE(second.findChild<QAction*>(QStringLiteral("show_layers"))->isChecked());

    // The default arrangement: every panel back in its place, the window's size left alone.
    const QSize chosen = stored.size() - QSize(20, 10);
    second.resize(chosen);
    settle();
    arrangement.default_action()->trigger();
    settle();
    CHECK(second.size() == chosen);
    CHECK(tools.place() == PanelPlace::left);
    CHECK(tools.width() == 208);
    CHECK(history.place() == PanelPlace::right);
    CHECK(layers.isVisible());
    CHECK(layers.place() == PanelPlace::right);
    CHECK_FALSE(console.folded());
    CHECK(console.height() == 110);
    for (std::size_t i = 0; i < bars.size(); ++i) {
        CAPTURE(i);
        CHECK(second.toolBarArea(bars[i]) == Qt::TopToolBarArea);
        CHECK(bars[i]->isVisible());
        CHECK_FALSE(bars[i]->isFloating());
        if (i > 0) {
            CHECK(bars[i]->geometry().left() == bars[i - 1]->geometry().right() + 1);
        }
    }
}

TEST_CASE("panels: an arrangement with the history above the layers is kept, the default puts "
          "the layers on top",
          "[app][panels]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panels-old-order"));
    const auto above = [](const PanelDock& upper, const PanelDock& lower) {
        return upper.place() == PanelPlace::right && lower.place() == PanelPlace::right &&
               upper.geometry().bottom() < lower.geometry().top() &&
               upper.geometry().left() == lower.geometry().left();
    };
    {
        // Arranged by hand as the right column was by default before: the history dragged above
        // the layers.
        MainWindow first(pool, settings.settings);
        first.set_confirm_discard(false);
        first.resize(1366, 768);
        first.show();
        settle();
        PanelArrangement& arrangement = first.arrangement();
        PanelDock& history = *arrangement.dock(QStringLiteral("history_dock"));
        PanelDock& layers = *arrangement.dock(QStringLiteral("layers_dock"));
        REQUIRE(above(layers, history));
        first.removeDockWidget(&history);
        first.removeDockWidget(&layers);
        first.addDockWidget(Qt::RightDockWidgetArea, &history);
        first.splitDockWidget(&history, &layers, Qt::Vertical);
        history.show();
        layers.show();
        settle();
        REQUIRE(above(history, layers));
        first.close();
    }
    MainWindow second(pool, settings.settings);
    second.set_confirm_discard(false);
    REQUIRE(second.restore_arrangement());
    second.show();
    settle();
    PanelArrangement& arrangement = second.arrangement();
    PanelDock& history = *arrangement.dock(QStringLiteral("history_dock"));
    PanelDock& layers = *arrangement.dock(QStringLiteral("layers_dock"));
    CHECK(above(history, layers));
    // Folding the edge and unfolding it keeps the order.
    history.set_folded(true);
    settle();
    CHECK(layers.folded());
    history.set_folded(false);
    settle();
    CHECK(above(history, layers));

    // The View menu's Default Arrangement puts the layers on top, at their default share of the
    // column.
    arrangement.default_action()->trigger();
    settle();
    CHECK(above(layers, history));
    CHECK(layers.height() > history.height());
    CHECK(layers.width() == 240);
}

TEST_CASE("panels: the window comes back maximised, and with its size when it is not",
          "[app][panels]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panels-maximised"));
    // The size before it is maximised, inside the screen.
    const QSize normal =
        QGuiApplication::primaryScreen()->availableGeometry().size() - QSize(30, 30);
    {
        MainWindow first(pool, settings.settings);
        first.set_confirm_discard(false);
        first.resize(normal);
        first.show();
        settle();
        first.showMaximized();
        settle();
        REQUIRE(first.isMaximized());
        first.close();
    }
    {
        MainWindow second(pool, settings.settings);
        second.set_confirm_discard(false);
        second.resize(700, 500);
        REQUIRE(second.restore_arrangement());
        // Maximised before it is shown, so that it opens so.
        CHECK((second.windowState() & Qt::WindowMaximized) != 0);
        second.show();
        settle();
        CHECK(second.isMaximized());
        // Made normal, it has the size it had before it was maximised.
        second.showNormal();
        settle();
        CHECK(second.size() == normal);
        second.close();
    }
    MainWindow third(pool, settings.settings);
    third.set_confirm_discard(false);
    REQUIRE(third.restore_arrangement());
    CHECK((third.windowState() & Qt::WindowMaximized) == 0);
    third.show();
    settle();
    CHECK_FALSE(third.isMaximized());
    CHECK(third.size() == normal);
}

TEST_CASE("panels: an arrangement that cannot be used gives the default one", "[app][panels]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panels-fallback"));
    QSettings& store = settings.store;
    const auto check_default = [](const MainWindow& window, const QStringList& folded = {}) {
        const PanelArrangement& arrangement = window.arrangement();
        CHECK(arrangement.dock(QStringLiteral("tool_panel_dock"))->place() == PanelPlace::left);
        CHECK(arrangement.dock(QStringLiteral("history_dock"))->place() == PanelPlace::right);
        CHECK(arrangement.dock(QStringLiteral("console_dock"))->place() == PanelPlace::bottom);
        for (const PanelDock* dock : arrangement.docks()) {
            CAPTURE(dock->objectName());
            // The list of the process icons is hidden by default.
            const bool hidden = dock->objectName() == QStringLiteral("process_icon_dock");
            CHECK(dock->isVisible() == !hidden);
            CHECK((hidden || dock->folded() == folded.contains(dock->objectName())));
        }
        const std::vector<QToolBar*>& bars = arrangement.tool_bars();
        REQUIRE(bars.size() == 4);
        for (std::size_t i = 0; i < bars.size(); ++i) {
            CAPTURE(i);
            CHECK(window.toolBarArea(bars[i]) == Qt::TopToolBarArea);
            CHECK(bars[i]->isVisible());
            if (i > 0) {
                CHECK(bars[i]->geometry().left() == bars[i - 1]->geometry().right() + 1);
            }
        }
    };

    SECTION("bytes that are no arrangement") {
        store.setValue(QString::fromLatin1(PanelArrangement::state_key), QByteArray("garbage"));
        store.setValue(QString::fromLatin1(PanelArrangement::geometry_key), QByteArray("bad"));
        store.setValue(QString::fromLatin1(PanelArrangement::folded_key), 17);
        MainWindow window(pool, settings.settings);
        window.resize(1366, 768);
        CHECK_FALSE(window.restore_arrangement());
        window.show();
        settle();
        CHECK(window.size() == QSize(1366, 768));
        check_default(window);
    }
    SECTION("an arrangement of another version") {
        {
            MainWindow other(pool, settings.settings);
            other.resize(1366, 768);
            other.show();
            settle();
            other.arrangement().dock(QStringLiteral("console_dock"))->hide();
            store.setValue(QString::fromLatin1(PanelArrangement::state_key),
                           other.saveState(PanelArrangement::version + 1));
        }
        MainWindow window(pool, settings.settings);
        window.resize(1366, 768);
        CHECK_FALSE(window.restore_arrangement());
        window.show();
        settle();
        check_default(window);
    }
    SECTION("an arrangement of the previous version, with the tools in one strip") {
        // Stored by the previous version: its window's place and size, its folded panels, and
        // an arrangement of version 1, here with the console hidden and the tool bars moved.
        const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
        const QRect stored(available.topLeft() + QPoint(21, 19), available.size() - QSize(50, 60));
        {
            MainWindow other(pool, settings.settings);
            other.setGeometry(stored);
            other.show();
            settle();
            other.arrangement().dock(QStringLiteral("console_dock"))->hide();
            other.arrangement().move_tool_bar(*other.arrangement().tool_bars().front(),
                                              Qt::LeftToolBarArea);
            settle();
            store.setValue(QString::fromLatin1(PanelArrangement::geometry_key),
                           other.saveGeometry());
            store.setValue(QString::fromLatin1(PanelArrangement::state_key), other.saveState(1));
            store.setValue(
                QString::fromLatin1(PanelArrangement::folded_key),
                QStringList{QStringLiteral("history_dock"), QStringLiteral("layers_dock")});
        }
        MainWindow window(pool, settings.settings);
        CHECK_FALSE(window.restore_arrangement());
        window.show();
        settle();
        CHECK(window.size() == stored.size());
        CHECK(std::abs(window.x() - stored.x()) <= 16);
        CHECK(std::abs(window.y() - stored.y()) <= 16);
        // The histogram, at the same edge, folds with them.
        check_default(window, {QStringLiteral("history_dock"), QStringLiteral("layers_dock"),
                               QStringLiteral("histogram_dock")});
    }
    SECTION("folded panels stored apart at one edge fold together there") {
        // As the first panel at the edge, the layers at the top of the right column.
        store.setValue(QString::fromLatin1(PanelArrangement::state_key), QByteArray("old"));
        store.setValue(QString::fromLatin1(PanelArrangement::folded_key),
                       QStringList{QStringLiteral("layers_dock")});
        MainWindow window(pool, settings.settings);
        window.resize(1366, 768);
        CHECK_FALSE(window.restore_arrangement());
        window.show();
        settle();
        // The histogram, at the same edge, folds with them.
        check_default(window, {QStringLiteral("history_dock"), QStringLiteral("layers_dock"),
                               QStringLiteral("histogram_dock")});
    }
    SECTION("a floating panel and a window far off every screen") {
        {
            MainWindow first(pool, settings.settings);
            first.set_confirm_discard(false);
            first.resize(1000, 600);
            first.show();
            settle();
            PanelDock& history = *first.arrangement().dock(QStringLiteral("history_dock"));
            history.float_out();
            settle();
            history.move(30000, 30000);
            first.move(-30000, 30000);
            settle();
            first.close();
        }
        MainWindow window(pool, settings.settings);
        REQUIRE(window.restore_arrangement());
        window.show();
        settle();
        CHECK(on_a_screen(window));
        PanelDock& history = *window.arrangement().dock(QStringLiteral("history_dock"));
        CHECK(history.isFloating());
        CHECK(on_a_screen(history));
    }
}

namespace {

/// Sends a press at from, moves in four steps to from + by and a release there, the points fixed
/// on the screen while the widget moves with the drag, as the mouse does.
void drag_by(QWidget& widget, QPoint from, QPoint by) {
    const QPoint start = widget.mapToGlobal(from);
    const auto send = [&](QEvent::Type type, QPoint global, Qt::MouseButton button,
                          Qt::MouseButtons buttons) {
        QMouseEvent event(type, widget.mapFromGlobal(QPointF(global)), QPointF(global), button,
                          buttons, {});
        QApplication::sendEvent(&widget, &event);
    };
    send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    for (int step = 1; step <= 4; ++step) {
        send(QEvent::MouseMove, start + by * step / 4, Qt::NoButton, Qt::LeftButton);
    }
    send(QEvent::MouseButtonRelease, start + by, Qt::LeftButton, Qt::NoButton);
    settle();
}

/// The same through the window system's window of the widget's window, at a point of that window,
/// so that every filter of the application and the widget under the pointer take part.
void drag_in_window(QWidget& window, QPoint from, QPoint by) {
    QWindow* handle = window.windowHandle();
    REQUIRE(handle != nullptr);
    QTest::mousePress(handle, Qt::LeftButton, {}, from);
    for (int step = 1; step <= 4; ++step) {
        QTest::mouseMove(handle, from + by * step / 4);
    }
    QTest::mouseRelease(handle, Qt::LeftButton, {}, from + by);
    settle();
}

/// Where each panel and tool bar is: the geometries of all, whether each floats, is hidden or is
/// folded, and the main window's areas of the docked ones.
std::vector<QString> arrangement_of(const Shown& shown) {
    std::vector<QString> places;
    const auto rect = [](const QRect& r) {
        return QStringLiteral("%1,%2 %3x%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
    };
    for (const PanelDock* dock : shown.arrangement().docks()) {
        places.push_back(
            dock->objectName() + QLatin1Char(' ') + rect(dock->geometry()) +
            QStringLiteral(" area %1 floating %2 hidden %3 folded %4")
                .arg(static_cast<int>(shown.window.dockWidgetArea(const_cast<PanelDock*>(dock))))
                .arg(dock->isFloating())
                .arg(dock->isHidden())
                .arg(dock->folded()));
    }
    for (QToolBar* bar : shown.arrangement().tool_bars()) {
        places.push_back(bar->objectName() + QLatin1Char(' ') + rect(bar->geometry()) +
                         QStringLiteral(" area %1 floating %2 hidden %3")
                             .arg(static_cast<int>(shown.window.toolBarArea(bar)))
                             .arg(bar->isFloating())
                             .arg(bar->isHidden()));
    }
    places.push_back(QStringLiteral("workspace ") + rect(shown.window.workspace().geometry()));
    return places;
}

/// The number of points of the image inside the rectangle that differ from its corner.
int points_in(const QImage& picture, const QRect& area) {
    const QRgb ground = picture.pixel(area.topLeft());
    int points = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            points += picture.pixel(x, y) != ground ? 1 : 0;
        }
    }
    return points;
}

/// The entries of the popup menu the call opens, read while it is open, and closed then.
std::vector<std::pair<QString, bool>> popup_entries(const std::function<void()>& open,
                                                    QString* tip_of_disabled = nullptr) {
    std::vector<std::pair<QString, bool>> entries;
    QTimer::singleShot(0, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        REQUIRE(menu != nullptr);
        CHECK(menu->toolTipsVisible());
        for (QAction* action : menu->actions()) {
            entries.emplace_back(action->text(), action->isEnabled());
            if (!action->isEnabled() && tip_of_disabled != nullptr) {
                *tip_of_disabled = action->toolTip();
            }
        }
        menu->close();
    });
    open();
    settle();
    return entries;
}

} // namespace

TEST_CASE("panels: Lock Arrangement is an entry of the View menu after Default Arrangement",
          "[app][panels][lock]") {
    Shown shown("lock-entry");
    MainWindow& window = shown.window;
    PanelArrangement& arrangement = shown.arrangement();
    QAction* lock = shown.view_action("lock_arrangement");
    QAction* restore = shown.view_action("default_arrangement");
    CHECK(lock == arrangement.lock_action());
    CHECK(lock->text() == QStringLiteral("Loc&k Arrangement"));
    CHECK(lock->isCheckable());
    CHECK_FALSE(lock->isChecked());
    CHECK(lock->shortcut().isEmpty());
    CHECK_FALSE(lock->statusTip().isEmpty());
    CHECK_FALSE(arrangement.locked());
    QMenu* view = nullptr;
    for (QAction* menu : window.menuBar()->actions()) {
        if (menu->menu() != nullptr && menu->menu()->actions().contains(lock)) {
            view = menu->menu();
        }
    }
    REQUIRE(view != nullptr);
    CHECK(view->actions().indexOf(lock) == view->actions().indexOf(restore) + 1);
    // Its mnemonic is no other entry's of the menu.
    for (const QAction* other : view->actions()) {
        const QString text = other->text();
        const auto mark = text.indexOf(QLatin1Char('&'));
        if (other != lock && mark >= 0 && mark + 1 < text.size()) {
            CAPTURE(text);
            CHECK(text.at(mark + 1).toLower() != QLatin1Char('k'));
        }
    }
    const QString restore_tip = restore->statusTip();

    // Locked: Default Arrangement is disabled and says why; unlocked, as before.
    const QSignalSpy changed(&arrangement, &PanelArrangement::locked_changed);
    lock->trigger();
    CHECK(arrangement.locked());
    CHECK(lock->isChecked());
    CHECK(changed.count() == 1);
    CHECK_FALSE(restore->isEnabled());
    CHECK(restore->statusTip() == PanelArrangement::locked_tip());
    CHECK(restore->toolTip() == PanelArrangement::locked_tip());
    CHECK(view->toolTipsVisible());
    for (const PanelDock* dock : arrangement.docks()) {
        CHECK(dock->locked());
    }
    lock->trigger();
    CHECK_FALSE(arrangement.locked());
    CHECK(changed.count() == 2);
    CHECK(restore->isEnabled());
    CHECK(restore->statusTip() == restore_tip);
    CHECK(restore->toolTip() == QStringLiteral("Default Arrangement"));
    for (const PanelDock* dock : arrangement.docks()) {
        CHECK_FALSE(dock->locked());
    }
}

TEST_CASE("panels: locking and unlocking moves and resizes nothing, nor does resizing the window",
          "[app][panels][lock]") {
    Shown shown("lock-still");
    PanelArrangement& arrangement = shown.arrangement();
    // Something of the user's own: a panel floating, a bar at the left, the console folded.
    shown.dock("histogram_dock").float_out();
    arrangement.move_tool_bar(*arrangement.tool_bars()[2], Qt::LeftToolBarArea);
    shown.dock("console_dock").set_folded(true);
    settle();
    const std::vector<QString> before = arrangement_of(shown);
    arrangement.set_locked(true);
    settle();
    CHECK(arrangement_of(shown) == before);
    arrangement.set_locked(false);
    settle();
    CHECK(arrangement_of(shown) == before);

    // The main window is not held: made larger while locked, the workspace takes the room and
    // the panels keep their widths, as without the lock.
    arrangement.set_locked(true);
    const int tools = shown.dock("tool_panel_dock").width();
    const int layers = shown.dock("layers_dock").width();
    const int workspace = shown.window.workspace().width();
    shown.window.resize(shown.window.size() + QSize(200, 50));
    settle();
    CHECK(shown.dock("tool_panel_dock").width() == tools);
    CHECK(shown.dock("layers_dock").width() == layers);
    CHECK(shown.window.workspace().width() == workspace + 200);
}

TEST_CASE("panels: locked, a panel's header drags nothing and shows no grip; unlocked it does",
          "[app][panels][lock]") {
    Shown shown("lock-header");
    PanelArrangement& arrangement = shown.arrangement();
    const QSignalSpy refused(&arrangement, &PanelArrangement::refused);
    for (const char* name : {"tool_panel_dock", "history_dock", "console_dock"}) {
        CAPTURE(name);
        PanelDock& dock = shown.dock(name);
        starbench::app::PanelHeader& header = dock.header();
        const QRect grip = header.grip_rect();
        REQUIRE_FALSE(grip.isEmpty());
        const QImage unlocked_picture = header.grab().toImage();
        REQUIRE(points_in(unlocked_picture, grip.adjusted(-2, 0, 0, 0)) >= 12);
        const std::vector<QString> before = arrangement_of(shown);
        const int refusals = static_cast<int>(refused.count());

        arrangement.set_locked(true);
        settle();
        // No grip, no open hand, no bright grip; the room stays.
        CHECK(header.grip_rect().isEmpty());
        CHECK(points_in(header.grab().toImage(), grip.adjusted(-2, 0, 0, 0)) == 0);
        CHECK(header.grab().toImage().copy(0, 0, grip.left() - 2, header.height()) ==
              unlocked_picture.copy(0, 0, grip.left() - 2, header.height()));
        QHoverEvent hover(QEvent::HoverMove, QPointF(grip.center()),
                          header.mapToGlobal(QPointF(grip.center())), QPointF(-1.0, -1.0));
        QApplication::sendEvent(&header, &hover);
        CHECK(header.cursor().shape() != Qt::OpenHandCursor);
        CHECK(header.toolTip().contains(PanelArrangement::locked_tip()));
        // Dragged from the grip's place and from the title to another edge: nothing moves, and
        // the status line says once why.
        drag_by(header, grip.center(), QPoint(-500, -200));
        CHECK(arrangement_of(shown) == before);
        CHECK(refused.count() == refusals + 1);
        CHECK(shown.window.status_line().text() == PanelArrangement::locked_tip());
        drag_by(header, QPoint(12, header.height() / 2), QPoint(-500, -200));
        CHECK(arrangement_of(shown) == before);
        CHECK(refused.count() == refusals + 2);
        // Such a drag is no click: the panel did not fold.
        CHECK_FALSE(dock.folded());

        // Unlocked, the same drag moves the panel: it floats or lies elsewhere.
        arrangement.set_locked(false);
        settle();
        CHECK(header.grip_rect() == grip);
        drag_by(header, grip.center(), QPoint(-500, -200));
        CHECK(arrangement_of(shown) != before);
        CHECK(refused.count() == refusals + 2);
        arrangement.restore_default();
        settle();
    }
}

TEST_CASE("panels: locked, a floating panel is neither moved nor resized nor put back by hand",
          "[app][panels][lock]") {
    Shown shown("lock-floating");
    PanelArrangement& arrangement = shown.arrangement();
    PanelDock& history = shown.dock("history_dock");
    history.float_out();
    settle();
    REQUIRE(history.isFloating());
    auto* put_back =
        history.header().findChild<QAbstractButton*>(QStringLiteral("history_dock_put_back"));
    auto* hide = history.header().findChild<QAbstractButton*>(QStringLiteral("history_dock_hide"));
    REQUIRE(put_back != nullptr);
    REQUIRE(hide != nullptr);
    REQUIRE(put_back->isVisible());
    const QPoint grip = history.header().grip_rect().center();
    const QSignalSpy refused(&arrangement, &PanelArrangement::refused);

    arrangement.set_locked(true);
    settle();
    CHECK_FALSE(put_back->isVisible());
    CHECK_FALSE(hide->isVisible());
    const QRect frame = history.geometry();
    // Its header does not move it.
    drag_by(history.header(), grip, QPoint(120, 80));
    CHECK(history.geometry() == frame);
    CHECK(history.isFloating());
    CHECK(refused.count() == 1);
    // Nor does the band inside its frame resize it, or show a resize pointer.
    const QPoint edge(history.width() - 2, history.height() / 2);
    QTest::mouseMove(history.windowHandle(), edge);
    CHECK_FALSE(QGuiApplication::overrideCursor() != nullptr);
    CHECK(history.cursor().shape() != Qt::SizeHorCursor);
    drag_in_window(history, edge, QPoint(60, 0));
    CHECK(history.geometry() == frame);
    CHECK(refused.count() == 2);
    // Its context menu does not float, put back or hide it, and says why; it still folds it.
    QString why;
    const auto entries = popup_entries(
        [&] { emit history.header().customContextMenuRequested(QPoint(10, 5)); }, &why);
    REQUIRE(entries.size() == 3);
    CHECK_FALSE(entries[0].second);
    CHECK(entries[1].second);
    CHECK_FALSE(entries[2].second);
    CHECK(why == PanelArrangement::locked_tip());
    // Folding and unfolding it by a click on its chevron stay free.
    click_chevron(history);
    CHECK(history.folded());
    click_chevron(history);
    CHECK_FALSE(history.folded());
    CHECK(history.geometry() == frame);

    // Unlocked, all of it again.
    arrangement.set_locked(false);
    settle();
    CHECK(put_back->isVisible());
    CHECK(hide->isVisible());
    const auto unlocked =
        popup_entries([&] { emit history.header().customContextMenuRequested(QPoint(10, 5)); });
    REQUIRE(unlocked.size() == 3);
    CHECK(std::all_of(unlocked.begin(), unlocked.end(), [](const auto& e) { return e.second; }));
    drag_in_window(history, edge, QPoint(60, 0));
    CHECK(history.width() == frame.width() + 60);
    CHECK(history.geometry().topLeft() == frame.topLeft());
    const QRect resized = history.geometry();
    drag_by(history.header(), grip, QPoint(120, 80));
    CHECK(history.geometry() != resized);
    CHECK(refused.count() == 2);
}

TEST_CASE("panels: locked, the separators between the panels and the workspace stay",
          "[app][panels][lock]") {
    Shown shown("lock-separators");
    MainWindow& window = shown.window;
    PanelArrangement& arrangement = shown.arrangement();
    PanelDock& tools = shown.dock("tool_panel_dock");
    PanelDock& history = shown.dock("history_dock");
    PanelDock& console = shown.dock("console_dock");
    const QSignalSpy refused(&arrangement, &PanelArrangement::refused);
    // Between the workspace and the console, between the tool panel and the workspace, and
    // between the layers and the history in the column at the right.
    const auto below_workspace = [&] {
        return QPoint(console.geometry().center().x(), console.geometry().top() - 1);
    };
    const auto beside_tools = [&] {
        return QPoint(tools.geometry().right() + 1, tools.geometry().center().y());
    };
    const auto above_history = [&] {
        return QPoint(history.geometry().center().x(), history.geometry().top() - 1);
    };
    const std::vector<QString> before = arrangement_of(shown);

    arrangement.set_locked(true);
    int presses = 0;
    for (const auto& [at, by] :
         std::vector<std::pair<QPoint, QPoint>>{{below_workspace(), QPoint(0, -60)},
                                                {beside_tools(), QPoint(80, 0)},
                                                {above_history(), QPoint(0, 90)}}) {
        CAPTURE(at.x(), at.y());
        // No resize pointer over it.
        QHoverEvent hover(QEvent::HoverMove, QPointF(at), window.mapToGlobal(QPointF(at)),
                          QPointF(-1.0, -1.0));
        QApplication::sendEvent(&window, &hover);
        CHECK(window.cursor().shape() != Qt::SplitVCursor);
        CHECK(window.cursor().shape() != Qt::SplitHCursor);
        // Dragged on the main window itself and through the window system: nothing moves, and
        // the status line says it once per press.
        drag_separator(window, at, by);
        CHECK(arrangement_of(shown) == before);
        CHECK(refused.count() == ++presses);
        drag_in_window(window, at, by);
        CHECK(arrangement_of(shown) == before);
        CHECK(refused.count() == ++presses);
        CHECK(window.status_line().text() == PanelArrangement::locked_tip());
    }
    // A press elsewhere, on the workspace, is not refused.
    drag_in_window(window, window.workspace().geometry().center(), QPoint(10, 10));
    CHECK(refused.count() == presses);

    // Unlocked, each moves again.
    arrangement.set_locked(false);
    QHoverEvent hover(QEvent::HoverMove, QPointF(below_workspace()),
                      window.mapToGlobal(QPointF(below_workspace())), QPointF(-1.0, -1.0));
    QApplication::sendEvent(&window, &hover);
    CHECK(window.cursor().shape() == Qt::SplitVCursor);
    drag_separator(window, below_workspace(), QPoint(0, -60));
    CHECK(console.height() == 170);
    const int tools_width = tools.width();
    drag_separator(window, beside_tools(), QPoint(80, 0));
    CHECK(tools.width() == tools_width + 80);
    const int history_height = history.height();
    drag_separator(window, above_history(), QPoint(0, 90));
    CHECK(history.height() != history_height);
    CHECK(refused.count() == presses);
}

TEST_CASE("panels: locked, the tabs of stacked panels are not reordered but still chosen",
          "[app][panels][lock]") {
    const bool locked_first = GENERATE(false, true);
    CAPTURE(locked_first);
    Shown shown(locked_first ? "lock-tabs-first" : "lock-tabs");
    MainWindow& window = shown.window;
    PanelArrangement& arrangement = shown.arrangement();
    PanelDock& history = shown.dock("history_dock");
    PanelDock& layers = shown.dock("layers_dock");
    // Stacked before the lock, or while it holds, which makes a tab bar then.
    if (locked_first) {
        arrangement.set_locked(true);
    }
    window.tabifyDockWidget(&history, &layers);
    settle();
    arrangement.set_locked(true);
    settle();
    QTabBar* tabs = nullptr;
    for (QTabBar* bar : window.findChildren<QTabBar*>(Qt::FindDirectChildrenOnly)) {
        if (bar->isVisible() && bar->count() == 2) {
            tabs = bar;
        }
    }
    REQUIRE(tabs != nullptr);
    CHECK_FALSE(tabs->isMovable());
    // Choosing the other tab brings its panel to the front.
    const int other = 1 - tabs->currentIndex();
    QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->tabRect(other).center());
    settle();
    CHECK(tabs->currentIndex() == other);
    arrangement.set_locked(false);
    CHECK(tabs->isMovable());
}

TEST_CASE("panels: locked, a tool bar's handle drags nothing and shows no grip; unlocked it does",
          "[app][panels][tools][lock]") {
    Shown shown("lock-bars");
    MainWindow& window = shown.window;
    PanelArrangement& arrangement = shown.arrangement();
    const QSignalSpy refused(&arrangement, &PanelArrangement::refused);
    auto* bar = qobject_cast<SectionBar*>(arrangement.tool_bars()[1]);
    REQUIRE(bar != nullptr);
    for (const bool floating : {false, true}) {
        CAPTURE(floating);
        if (floating) {
            arrangement.move_tool_bar(*bar, Qt::NoToolBarArea);
            settle();
            REQUIRE(bar->isFloating());
        }
        // Inside the grip, clear of the lines along the bar and the frame of a floating one.
        const QRect grip = bar->grip_rect().adjusted(1, 1, -1, -2);
        const QRect handle = bar->handle_rect();
        REQUIRE_FALSE(handle.isEmpty());
        REQUIRE(points_in(bar->grab().toImage(), grip) >= 24);
        const std::vector<QString> before = arrangement_of(shown);
        const QRect frame = bar->frameGeometry();
        const int refusals = static_cast<int>(refused.count());

        arrangement.set_locked(true);
        settle();
        CHECK(bar->locked());
        // The handle keeps its room but shows no grip, no bright grip and no open hand.
        CHECK(bar->handle_rect() == handle);
        CHECK(points_in(bar->grab().toImage(), grip) == 0);
        QHoverEvent hover(QEvent::HoverMove, QPointF(handle.center()),
                          bar->mapToGlobal(QPointF(handle.center())), QPointF(-1.0, -1.0));
        QApplication::sendEvent(bar, &hover);
        CHECK_FALSE(bar->grip_hot());
        CHECK(bar->cursor().shape() != Qt::OpenHandCursor);
        CHECK(bar->cursor().shape() != Qt::SizeAllCursor);
        CHECK(bar->grip_tip().contains(PanelArrangement::locked_tip()));
        // Dragged by its handle, out into the workspace: nothing moves.
        drag_by(*bar, handle.center(), QPoint(300, 260));
        CHECK(arrangement_of(shown) == before);
        CHECK(bar->frameGeometry() == frame);
        CHECK(refused.count() == refusals + 1);
        CHECK(window.status_line().text() == PanelArrangement::locked_tip());

        arrangement.set_locked(false);
        settle();
        CHECK_FALSE(bar->locked());
        CHECK(points_in(bar->grab().toImage(), grip) >= 24);
        drag_by(*bar, handle.center(), QPoint(300, 260));
        CHECK(arrangement_of(shown) != before);
        CHECK(refused.count() == refusals + 1);
    }
    arrangement.restore_default();
}

TEST_CASE("panels: locked, folding, showing and hiding stay free and Default Arrangement waits",
          "[app][panels][lock]") {
    Shown shown("lock-free");
    MainWindow& window = shown.window;
    PanelArrangement& arrangement = shown.arrangement();
    PanelDock& console = shown.dock("console_dock");
    PanelDock& layers = shown.dock("layers_dock");
    // An arrangement of the user's: the console at the top.
    arrangement.move_to(console, Qt::TopDockWidgetArea);
    settle();
    arrangement.set_locked(true);
    settle();
    const std::vector<QString> before = arrangement_of(shown);

    // Folded and unfolded by clicks: to the size it had.
    const QSize unfolded = layers.size();
    click_chevron(layers);
    CHECK(layers.folded());
    QTest::mouseClick(&layers.strip(), Qt::LeftButton, {}, QPoint(layers.strip_width() / 2, 10));
    settle();
    CHECK_FALSE(layers.folded());
    CHECK(layers.size() == unfolded);
    CHECK(arrangement_of(shown) == before);

    // Hidden and shown again from the View menu: at its place.
    QAction* show_layers = shown.view_action("show_layers");
    show_layers->trigger();
    settle();
    CHECK_FALSE(layers.isVisible());
    show_layers->trigger();
    settle();
    CHECK(layers.isVisible());
    CHECK(arrangement_of(shown) == before);
    // So is a tool bar.
    QToolBar& bar = *arrangement.tool_bars()[3];
    bar.toggleViewAction()->trigger();
    settle();
    CHECK_FALSE(bar.isVisible());
    bar.toggleViewAction()->trigger();
    settle();
    CHECK(bar.isVisible());
    CHECK(arrangement_of(shown) == before);

    // Default Arrangement waits for the lock to be taken off.
    QAction* restore = shown.view_action("default_arrangement");
    CHECK_FALSE(restore->isEnabled());
    restore->trigger();
    settle();
    CHECK(console.place() == PanelPlace::top);
    shown.view_action("lock_arrangement")->trigger();
    CHECK(restore->isEnabled());
    restore->trigger();
    settle();
    CHECK(console.place() == PanelPlace::bottom);
    CHECK(window.isVisible());
}

TEST_CASE("panels: the lock is stored and comes back; one stored without it comes back unlocked",
          "[app][panels][lock]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("panels-lock-store"));
    QSettings& store = settings.store;
    const QString key = QString::fromLatin1(PanelArrangement::locked_key);
    {
        MainWindow first(pool, settings.settings);
        first.set_confirm_discard(false);
        first.resize(1366, 768);
        first.show();
        settle();
        first.arrangement().move_to(*first.arrangement().dock(QStringLiteral("console_dock")),
                                    Qt::TopDockWidgetArea);
        first.findChild<QAction*>(QStringLiteral("lock_arrangement"))->trigger();
        settle();
        first.close();
    }
    CHECK(store.value(key).toBool());
    {
        MainWindow second(pool, settings.settings);
        second.set_confirm_discard(false);
        REQUIRE(second.restore_arrangement());
        second.show();
        settle();
        const PanelArrangement& arrangement = second.arrangement();
        CHECK(arrangement.locked());
        CHECK(arrangement.lock_action()->isChecked());
        CHECK_FALSE(arrangement.default_action()->isEnabled());
        CHECK(arrangement.dock(QStringLiteral("console_dock"))->place() == PanelPlace::top);
        for (const PanelDock* dock : arrangement.docks()) {
            CHECK(dock->locked());
        }
        for (QToolBar* bar : arrangement.tool_bars()) {
            CHECK(qobject_cast<SectionBar*>(bar)->locked());
        }
        // Unlocked, and stored so.
        second.arrangement().set_locked(false);
        second.close();
    }
    CHECK(store.contains(key));
    CHECK_FALSE(store.value(key).toBool());
    // The stored value is what decides.
    store.setValue(key, true);
    {
        MainWindow third(pool, settings.settings);
        third.set_confirm_discard(false);
        REQUIRE(third.restore_arrangement());
        CHECK(third.arrangement().locked());
    }
    // An arrangement stored before there was a lock: it comes back, unlocked.
    store.remove(key);
    MainWindow fourth(pool, settings.settings);
    fourth.set_confirm_discard(false);
    REQUIRE(fourth.restore_arrangement());
    fourth.show();
    settle();
    const PanelArrangement& arrangement = fourth.arrangement();
    CHECK_FALSE(arrangement.locked());
    CHECK_FALSE(arrangement.lock_action()->isChecked());
    CHECK(arrangement.default_action()->isEnabled());
    CHECK(arrangement.dock(QStringLiteral("console_dock"))->place() == PanelPlace::top);
    for (const PanelDock* dock : arrangement.docks()) {
        CHECK_FALSE(dock->locked());
    }
}
