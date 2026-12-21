// SPDX-License-Identifier: GPL-3.0-or-later

// The status line of the main window (status_line.h): a message before an explanation before the
// hint of the active tool; status tips as explanations that never wipe out a message; texts that
// do not fit cut with the whole text in the tooltip; the hint following the tool and the Free
// Transform window's text in its place; what the side panels say about the rows under the
// pointer, there while the pointer is and gone when it leaves; and the main window without the
// hint row under the tool strip and without boxes under the panels. Pointer events are sent to
// the widgets directly, so that nothing depends on where the platform puts the cursor.

#include "app_test_support.h"
#include "file_io.h"
#include "history_panel.h"
#include "image_view.h"
#include "image_window.h"
#include "layers_panel.h"
#include "main_window.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "small_widgets.h"
#include "status_line.h"
#include "style.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QEnterEvent>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMainWindow>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QStatusTipEvent>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

using starbench::app::HistoryPanel;
using starbench::app::LayersPanel;
using starbench::app::MainWindow;
using starbench::app::SelectionTool;
using starbench::app::SelectionTools;
using starbench::app::StatusLine;
using starbench::app::ToolPanel;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using Shown = starbench::app::StatusLine::Shown;

namespace {

/// The pointer comes into the widget.
void enter(QWidget& widget) {
    const QPointF inside(widget.width() / 2.0, widget.height() / 2.0);
    QEnterEvent event(inside, inside, widget.mapToGlobal(inside));
    QApplication::sendEvent(&widget, &event);
}

/// The pointer leaves the widget.
void leave(QWidget& widget) {
    QEvent event(QEvent::Leave);
    QApplication::sendEvent(&widget, &event);
}

/// The pointer moves to a point of the widget.
void move_to(QWidget& widget, QPoint at) {
    QMouseEvent event(QEvent::MouseMove, QPointF(at), widget.mapToGlobal(QPointF(at)), Qt::NoButton,
                      Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
}

/// Text far wider than any window, whatever the font.
QString long_text() {
    QString text;
    for (int i = 0; i < 200; ++i) {
        text += QStringLiteral("word%1 ").arg(i);
    }
    return text + QStringLiteral("<end>");
}

/// A main window with a status line of its own and a button with a status tip.
struct Bare {
    Bare() {
        window.resize(640, 300);
        auto* centre = new QWidget(&window);
        button = new QPushButton(QStringLiteral("Button"), centre);
        button->setStatusTip(QStringLiteral("What the button does."));
        // Away from the corner where the offscreen platform keeps its pointer.
        button->move(300, 150);
        window.setCentralWidget(centre);
        status = new StatusLine(window);
        device = new QLabel(QStringLiteral("Device: CPU"), &window);
        status->addPermanentWidget(device);
        // The pointer of the platform off the button before the window is there, wherever
        // earlier tests left it.
        QCursor::setPos(QPoint(0, 0));
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    QMainWindow window;
    QPushButton* button = nullptr;
    StatusLine* status = nullptr;
    QLabel* device = nullptr;
};

/// A main window at the size of a small screen with an image open.
struct WithImage {
    explicit WithImage(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_status_line_") + name)),
          settings(QStringLiteral("status-line-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        const auto file = directory / "field.fits";
        starbench::save_image(starbench::app::test::linear_image(96, 64, 3), file);
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        // The pointer of the platform on the image, where nothing explains itself, wherever
        // earlier tests left it.
        QWidget& view = window.image_windows().front()->view();
        QCursor::setPos(view.mapToGlobal(view.rect().center()));
        QApplication::processEvents();
    }

    [[nodiscard]] StatusLine& status() const { return window.status_line(); }
    [[nodiscard]] SelectionTools& tools() const { return window.selection_menu().tools(); }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

} // namespace

TEST_CASE("status line: a message before an explanation before the hint", "[app][status_line]") {
    Bare bare;
    StatusLine& status = *bare.status;
    CHECK(bare.window.statusBar() == &status);
    CHECK(status.shown() == Shown::nothing);
    CHECK(status.text().isEmpty());

    // At rest: the hint.
    status.set_hint(QStringLiteral("Pointer: drag to move the image."));
    CHECK(status.shown() == Shown::hint);
    CHECK(status.line()->text() == QStringLiteral("Pointer: drag to move the image."));

    // An explanation goes before it, and the explanation given last before the others.
    QObject first;
    QObject second;
    status.set_explanation(&first, QStringLiteral("The first row."));
    CHECK(status.shown() == Shown::explanation);
    CHECK(status.line()->text() == QStringLiteral("The first row."));
    status.set_explanation(&second, QStringLiteral("The second row."));
    CHECK(status.line()->text() == QStringLiteral("The second row."));

    // A message goes before both, for its time; what comes and goes below it waits.
    status.showMessage(QStringLiteral("Renamed the layer."));
    CHECK(status.shown() == Shown::message);
    CHECK(status.line()->text() == QStringLiteral("Renamed the layer."));
    status.set_explanation(&second, {});
    status.set_explanation(&first, QStringLiteral("The first row again."));
    status.set_hint(QStringLiteral("Rectangle: drag a rectangle."));
    CHECK(status.currentMessage() == QStringLiteral("Renamed the layer."));
    CHECK(status.line()->text() == QStringLiteral("Renamed the layer."));

    // When it ends, the explanation is back, and when that is taken back, the hint.
    status.clearMessage();
    CHECK(status.shown() == Shown::explanation);
    CHECK(status.line()->text() == QStringLiteral("The first row again."));
    status.set_explanation(&first, {});
    CHECK(status.shown() == Shown::hint);
    CHECK(status.line()->text() == QStringLiteral("Rectangle: drag a rectangle."));

    // An explanation goes with its source.
    {
        QObject passing;
        status.set_explanation(&passing, QStringLiteral("Passing by."));
        CHECK(status.line()->text() == QStringLiteral("Passing by."));
    }
    CHECK(status.shown() == Shown::hint);
    CHECK(status.explanation().isEmpty());

    // A message with a time of its own goes by itself.
    status.showMessage(QStringLiteral("Saved."), 50);
    CHECK(status.line()->text() == QStringLiteral("Saved."));
    CHECK(wait_until([&] { return status.shown() == Shown::hint; }));
    CHECK(status.line()->text() == QStringLiteral("Rectangle: drag a rectangle."));

    // The device stays at the right of the line.
    CHECK(status.line()->geometry().right() < bare.device->geometry().left());
    CHECK(bare.device->isVisible());
}

TEST_CASE("status line: a message in the text colour, hints quieter, cells after dividers",
          "[app][status_line]") {
    Bare bare;
    StatusLine& status = *bare.status;
    const auto colour = [&] { return status.line()->palette().color(QPalette::WindowText); };
    status.set_hint(QStringLiteral("Pointer: drag to move the image."));
    CHECK(colour() == starbench::app::secondary_text_colour());
    QObject source;
    status.set_explanation(&source, QStringLiteral("The row under the pointer."));
    CHECK(colour() == starbench::app::secondary_text_colour());
    status.showMessage(QStringLiteral("Renamed the layer."));
    CHECK(colour() == starbench::app::text_colour());
    status.clearMessage();
    CHECK(colour() == starbench::app::secondary_text_colour());

    // The device is a quiet cell: secondary text, after a divider in the band of the text.
    const std::vector<QWidget*> cells = status.cells();
    REQUIRE(cells.size() == 1);
    CHECK(cells.front() == bare.device);
    CHECK(bare.device->palette().color(QPalette::WindowText) ==
          starbench::app::secondary_text_colour());
    const QImage picture = status.grab().toImage();
    const QRect cell = bare.device->geometry();
    CHECK(picture.pixelColor(cell.left(), cell.center().y()) == starbench::app::divider_colour());
    CHECK(picture.pixelColor(cell.left() - 2, cell.center().y()) == starbench::app::bar_colour());
}

TEST_CASE("status line: status tips explain while the pointer is there and keep a message",
          "[app][status_line]") {
    Bare bare;
    StatusLine& status = *bare.status;
    status.set_hint(QStringLiteral("The hint."));

    // A control with a status tip explains itself while the pointer is over it.
    enter(*bare.button);
    CHECK(status.shown() == Shown::explanation);
    CHECK(status.text() == QStringLiteral("What the button does."));
    leave(*bare.button);
    CHECK(status.shown() == Shown::hint);
    CHECK(status.text() == QStringLiteral("The hint."));

    // The status tip of a menu entry, and the empty one when the menu closes.
    QAction action(QStringLiteral("Entry"));
    action.setStatusTip(QStringLiteral("What the entry does."));
    action.showStatusText(bare.window.menuBar());
    CHECK(status.text() == QStringLiteral("What the entry does."));
    QStatusTipEvent closed{QString()};
    QApplication::sendEvent(bare.window.menuBar(), &closed);
    CHECK(status.text() == QStringLiteral("The hint."));

    // A message is not wiped out by the pointer moving over controls, nor by menus.
    status.showMessage(QStringLiteral("Kept as the process icon."), 60000);
    enter(*bare.button);
    action.showStatusText(bare.window.menuBar());
    CHECK(status.currentMessage() == QStringLiteral("Kept as the process icon."));
    CHECK(status.text() == QStringLiteral("Kept as the process icon."));
    leave(*bare.button);
    QApplication::sendEvent(bare.window.menuBar(), &closed);
    CHECK(status.currentMessage() == QStringLiteral("Kept as the process icon."));
    status.clearMessage();
    CHECK(status.text() == QStringLiteral("The hint."));
}

TEST_CASE("status line: a text that does not fit is cut, and whole in the tooltip",
          "[app][status_line]") {
    Bare bare;
    StatusLine& status = *bare.status;
    QLabel& line = *status.line();
    const int least_width = bare.window.minimumSizeHint().width();

    // A short text is shown as it is, without a tooltip.
    status.set_hint(QStringLiteral("A"));
    QApplication::processEvents();
    CHECK(line.text() == QStringLiteral("A"));
    CHECK_FALSE(status.elided());
    CHECK(line.toolTip().isEmpty());

    // A long one is cut at its end; the tooltip has it whole, escaped (it holds a "<").
    const QString text = long_text();
    status.set_hint(text);
    QApplication::processEvents();
    CHECK(status.text() == text);
    CHECK(status.elided());
    CHECK(line.text().endsWith(QChar(0x2026)));
    CHECK(text.startsWith(line.text().chopped(1)));
    CHECK(line.fontMetrics().horizontalAdvance(line.text()) <= line.contentsRect().width());
    CHECK(line.toolTip().contains(text.toHtmlEscaped()));
    // It does not widen the window, and the line stays one line.
    CHECK(bare.window.minimumSizeHint().width() == least_width);
    CHECK(line.textFormat() == Qt::PlainText);
    CHECK_FALSE(line.wordWrap());

    // Line breaks read as spaces.
    status.showMessage(QStringLiteral("One\ntwo"));
    QApplication::processEvents();
    CHECK(line.text() == QStringLiteral("One two"));

    // Wider, the same text is cut further along; a short text again has no tooltip.
    status.clearMessage();
    const QString narrow = line.text();
    bare.window.resize(1200, 300);
    REQUIRE(wait_until([&] { return line.text() != narrow; }));
    CHECK(line.text().size() > narrow.size());
    status.set_hint(QStringLiteral("A"));
    CHECK(line.toolTip().isEmpty());
}

TEST_CASE("status line: the main window shows the hint of the active tool and its stand-in",
          "[app][status_line][main_window]") {
    WithImage fixture("hint");
    StatusLine& status = fixture.status();
    SelectionTools& tools = fixture.tools();
    status.clearMessage();

    // The hint follows the tool and what it does.
    CHECK(status.shown() == Shown::hint);
    CHECK(status.text() == tools.hint());
    CHECK(status.text().startsWith(QStringLiteral("Pointer")));
    for (const SelectionTool tool :
         {SelectionTool::rectangle, SelectionTool::brush, SelectionTool::gradient,
          SelectionTool::move, SelectionTool::pointer}) {
        tools.set_tool(tool);
        CAPTURE(SelectionTools::tool_name(tool));
        CHECK(status.hint() == tools.hint());
        CHECK(status.text() == tools.hint());
        CHECK(starbench::app::test::hint_shown(fixture.window, tools).whole());
    }
    tools.show_activity(QStringLiteral("Drawing a rectangle."));
    CHECK(status.text() == QStringLiteral("Drawing a rectangle."));
    tools.show_activity({});

    // The Free Transform window says what its handles do in its place, and gives it back.
    tools.set_hint_override(QStringLiteral("Free Transform: drag inside to move the layer."));
    CHECK(tools.hint() == QStringLiteral("Free Transform: drag inside to move the layer."));
    CHECK(status.text() == tools.hint());
    tools.set_tool(SelectionTool::rectangle);
    CHECK(status.text() == QStringLiteral("Free Transform: drag inside to move the layer."));
    tools.set_hint_override({});
    CHECK(status.text() == tools.hint());
    CHECK(status.text().contains(QStringLiteral("rectangle")));
    tools.set_tool(SelectionTool::pointer);

    // Menu entries and the buttons of the tool bars explain themselves.
    {
        QAction* settings = fixture.window.settings_action();
        settings->showStatusText(fixture.window.menuBar());
        CHECK(status.text() == settings->statusTip());
        QStatusTipEvent closed{QString()};
        QApplication::sendEvent(fixture.window.menuBar(), &closed);
        CHECK(status.text() == tools.hint());
    }
    QWidget* rectangle = tools.tool_bar(SelectionTool::rectangle)
                             ->widgetForAction(tools.action(SelectionTool::rectangle));
    REQUIRE(rectangle != nullptr);
    enter(*rectangle);
    CHECK(status.text() == tools.action(SelectionTool::rectangle)->statusTip());
    leave(*rectangle);
    CHECK(status.text() == tools.hint());
}

TEST_CASE("status line: the panels explain the rows under the pointer in their tooltips",
          "[app][status_line][main_window]") {
    WithImage fixture("panels");
    StatusLine& status = fixture.status();
    SelectionTools& tools = fixture.tools();
    status.clearMessage();
    REQUIRE(status.shown() == Shown::hint);
    using starbench::app::test::tooltip_of;

    SECTION("tool panel") {
        ToolPanel& panel = fixture.window.tool_panel();
        QTreeWidget& tree = *panel.tree();
        enter(panel);
        QTreeWidgetItem* group = tree.topLevelItem(0);
        REQUIRE(group != nullptr);
        REQUIRE(group->childCount() > 0);
        QTreeWidgetItem* row = group->child(0);
        move_to(*tree.viewport(), tree.visualItemRect(row).center());
        // The row says what its entry does; the status line keeps the hint of the tool.
        CHECK(tooltip_of(*tree.viewport(), tree.visualItemRect(row).center()) == row->toolTip(0));
        CHECK(panel.explanation().isEmpty());
        CHECK(status.text() == tools.hint());
        // Off the rows: how the list is used.
        const QTreeWidgetItem* last = tree.topLevelItem(tree.topLevelItemCount() - 1);
        const QRect after = tree.visualItemRect(last);
        if (after.bottom() + 20 < tree.viewport()->height()) {
            CHECK(tooltip_of(*tree.viewport(), QPoint(after.center().x(), after.bottom() + 20)) ==
                  ToolPanel::hint_text());
        }
        leave(panel);
        CHECK(status.text() == tools.hint());
    }
    SECTION("history panel") {
        HistoryPanel& panel = fixture.window.history_panel();
        QListView& list = *panel.list();
        REQUIRE(panel.model().rowCount() >= 1);
        enter(panel);
        CHECK(status.text() == tools.hint());
        const QModelIndex first = panel.model().index(0);
        const QString row = first.data(Qt::ToolTipRole).toString();
        REQUIRE_FALSE(row.isEmpty());
        CHECK(tooltip_of(*list.viewport(), list.visualRect(first).center()) == row);
        const QRect last = list.visualRect(panel.model().index(panel.model().rowCount() - 1));
        CHECK(tooltip_of(*list.viewport(), QPoint(last.center().x(), last.bottom() + 20)) ==
              HistoryPanel::hint_text());
        leave(panel);
        CHECK(status.text() == tools.hint());
    }
    SECTION("layers panel") {
        LayersPanel& panel = fixture.window.layers_panel();
        QListView& list = *panel.list();
        enter(panel);
        const QModelIndex first = list.model()->index(0, 0);
        REQUIRE(first.isValid());
        const QPoint middle = list.visualRect(first).center();
        move_to(*list.viewport(), middle);
        CHECK(status.text() == tools.hint());
        CHECK(tooltip_of(*list.viewport(), middle)
                  .startsWith(first.data(Qt::ToolTipRole).toString()));
        const QRect last = list.visualRect(list.model()->index(list.model()->rowCount() - 1, 0));
        const QPoint below(last.center().x(), last.bottom() + 20);
        if (below.y() < list.viewport()->height()) {
            move_to(*list.viewport(), below);
            CHECK(tooltip_of(*list.viewport(), below) == LayersPanel::hint_text());
        }
        leave(panel);
        CHECK(status.text() == tools.hint());
    }
}

TEST_CASE("status line: no hint row under the strip and no boxes under the panels",
          "[app][status_line][main_window]") {
    WithImage fixture("layout");
    MainWindow& window = fixture.window;

    // One row of tool bars: the bars of the tools, and after them the options of the active
    // tool.
    int bars = 0;
    std::vector<QToolBar*> row = fixture.tools().tool_bars();
    QToolBar* options = fixture.tools().options_bar();
    row.push_back(options);
    for (const QToolBar* bar : window.findChildren<QToolBar*>()) {
        if (bar->isVisible() && bar->parentWidget() == &window) {
            ++bars;
            CHECK(std::find(row.begin(), row.end(), bar) != row.end());
        }
    }
    CHECK(bars == static_cast<int>(row.size()));
    for (std::size_t i = 0; i < row.size(); ++i) {
        CAPTURE(i);
        CHECK_FALSE(window.toolBarBreak(row[i]));
        CHECK(row[i]->geometry().top() == row.front()->geometry().top());
        if (i > 0) {
            CHECK(row[i]->geometry().left() > row[i - 1]->geometry().left());
        }
    }
    CHECK(window.findChild<QWidget*>(QStringLiteral("tool_hint_bar")) == nullptr);
    CHECK(window.findChild<QWidget*>(QStringLiteral("tool_hint")) == nullptr);

    // No explanation boxes outside process windows (none is open).
    for (const char* name :
         {"tool_panel_explanation", "history_explanation", "layers_explanation"}) {
        CAPTURE(name);
        CHECK(window.findChild<QWidget*>(QString::fromLatin1(name)) == nullptr);
    }

    // The lists of the tool panel and of the history reach the bottom of their panels; the
    // buttons below the layers end the layers panel.
    const auto bottom_in = [](const QWidget& widget, const QWidget& panel) {
        return widget.mapTo(&panel, QPoint(0, widget.height())).y();
    };
    const ToolPanel& tools = window.tool_panel();
    CHECK(bottom_in(*tools.tree(), tools) >= tools.height() - 1);
    const HistoryPanel& history = window.history_panel();
    CHECK(bottom_in(*history.list(), history) >= history.height() - 1);
    const LayersPanel& layers = window.layers_panel();
    const auto* remove = layers.findChild<QToolButton*>(QStringLiteral("layers_remove"));
    REQUIRE(remove != nullptr);
    CHECK(bottom_in(*remove, layers) >= layers.height() - 1);

    // The status line is the line at the bottom of the window, with the device at its right.
    const StatusLine& status = window.status_line();
    CHECK(status.geometry().bottom() == window.rect().bottom());
    const auto* device = window.findChild<QLabel*>(QStringLiteral("device_status"));
    REQUIRE(device != nullptr);
    CHECK(status.line()->geometry().right() < device->geometry().left());
    CHECK(window.minimumSizeHint().width() <= 1366);
}
