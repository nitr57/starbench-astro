// SPDX-License-Identifier: GPL-3.0-or-later

// The panel of the process icons: its rows follow the icons of the workspace and their order, the
// selection is one in both places, renaming, opening, the keys and the context menu act on the
// icons, rows dropped on an image are applied and on the workspace move the icons, what the panel
// takes and what not; and its dock: hidden at first, also with an arrangement or a workspace
// stored before there was the panel, where it is when it is shown, and Default Arrangement.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "panel_dock.h"
#include "process_icon_layer.h"
#include "process_icon_panel.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "small_widgets.h"
#include "status_line.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QTreeWidget>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::PanelArrangement;
using starbench::app::PanelDock;
using starbench::app::PanelPlace;
using starbench::app::ProcessIcon;
using starbench::app::ProcessIconPanel;
using starbench::app::ProcessIcons;
using starbench::app::ProcessIconWorkspace;
using starbench::app::test::drag_and_drop;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

using Ids = std::vector<ProcessIcons::Id>;

QString text(const char* utf8) { return QString::fromUtf8(utf8); }

void settle() {
    for (int round = 0; round < 3; ++round) {
        QApplication::processEvents();
    }
}

/// A main window with the panel of the icons shown, and functions that make icons.
struct Fixture {
    explicit Fixture(const char* name, bool shown = true)
        : directory(starbench::test::fresh_directory(std::string("app_icon_panel_") + name)),
          settings(text("icon-panel-") + text(name)) {
        window = make();
        if (shown) {
            window->arrangement().show_panel(dock(), true);
            settle();
        }
    }
    ~Fixture() {
        window->close();
        window.reset();
        pool.waitForDone();
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    std::unique_ptr<MainWindow> make(bool restore = false) {
        auto made = std::make_unique<MainWindow>(pool, settings.settings);
        made->set_confirm_discard(false);
        made->resize(1366, 768);
        if (restore) {
            CHECK(made->restore_arrangement());
        }
        made->show();
        settle();
        return made;
    }
    /// Closes the window, which stores its arrangement, and makes it again.
    void restart() {
        window->close();
        window.reset();
        window = make(true);
    }

    [[nodiscard]] ProcessIconWorkspace& workspace() const { return window->process_icons(); }
    [[nodiscard]] ProcessIcons& icons() const { return workspace().icons(); }
    [[nodiscard]] ProcessIconPanel& panel() const { return window->process_icon_panel(); }
    [[nodiscard]] PanelDock& dock(const char* name = "process_icon_dock") const {
        PanelDock* found = window->arrangement().dock(text(name));
        REQUIRE(found != nullptr);
        return *found;
    }
    [[nodiscard]] QAction* view_action() const {
        auto* action = window->findChild<QAction*>(text("show_process_icon_panel"));
        REQUIRE(action != nullptr);
        return action;
    }

    ProcessIcons::Id add(const char* identifier, QPoint at, const char* name = "") const {
        ProcessIcon icon = ProcessIcon::with_defaults(process(identifier));
        icon.name = text(name);
        icon.position = at;
        return icons().add(std::move(icon));
    }
    ImageWindow& open() const {
        const std::filesystem::path path = directory / "image.fits";
        starbench::save_image(starbench::app::test::linear_image(64, 48, 3), path);
        window->open_files({QString::fromStdString(path.string())});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->image_windows().size() == 1);
        return *window->image_windows().front();
    }
    [[nodiscard]] QPoint middle_of(ProcessIcons::Id id) const {
        QTreeWidgetItem* row = panel().row_of(id);
        REQUIRE(row != nullptr);
        return panel().list()->visualItemRect(row).center();
    }
    void click(ProcessIcons::Id id, Qt::KeyboardModifiers modifiers = Qt::NoModifier) const {
        QTest::mouseClick(panel().list()->viewport(), Qt::LeftButton, modifiers, middle_of(id));
    }
    [[nodiscard]] QString cell(ProcessIcons::Id id, int column) const {
        QTreeWidgetItem* row = panel().row_of(id);
        REQUIRE(row != nullptr);
        return row->text(column);
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

/// Sets the runner of drags of the panel while it lives.
struct PanelDrags {
    explicit PanelDrags(ProcessIconPanel::DragRunner runner) {
        ProcessIconPanel::set_drag_runner(std::move(runner));
    }
    ~PanelDrags() { ProcessIconPanel::set_drag_runner({}); }
    PanelDrags(const PanelDrags&) = delete;
    PanelDrags& operator=(const PanelDrags&) = delete;
    PanelDrags(PanelDrags&&) = delete;
    PanelDrags& operator=(PanelDrags&&) = delete;
};

/// Selects the icons, drags them by the row of the last one with the mouse and drops them on the
/// target at a point; returns the action of the drop, or nothing if it was not taken.
std::optional<Qt::DropAction> drag_rows(const Fixture& f, const Ids& ids, QWidget& target,
                                        QPoint point) {
    f.icons().set_selection(ids);
    starbench::app::ProcessIconLayer& layer = f.workspace().layer();
    layer.set_in_front(true);
    int drags = 0;
    std::optional<Qt::DropAction> ended;
    const PanelDrags runner([&](const QDrag& drag) {
        ++drags;
        CHECK(layer.dragging());
        CHECK_FALSE(layer.in_front());
        CHECK_FALSE(drag.pixmap().isNull());
        // The status line says what the row can be dropped on, also when the pointer has left.
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(f.panel().list(), &leave);
        CHECK(f.window->status_line().explanation().contains(text("Drop on an image")));
        ended = drag_and_drop(target, *drag.mimeData(), point);
        return ended.value_or(Qt::IgnoreAction);
    });
    QWidget& viewport = *f.panel().list()->viewport();
    const QPoint start = f.middle_of(ids.back());
    const auto mouse = [&viewport](QEvent::Type type, QPoint at, Qt::MouseButtons held) {
        QMouseEvent event(type, at, viewport.mapToGlobal(at),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held,
                          Qt::NoModifier);
        QApplication::sendEvent(&viewport, &event);
    };
    mouse(QEvent::MouseButtonPress, start, Qt::LeftButton);
    for (int step = 1; step <= 3; ++step) {
        mouse(QEvent::MouseMove, start + QPoint(step * QApplication::startDragDistance(), 0),
              Qt::LeftButton);
    }
    mouse(QEvent::MouseButtonRelease, start, Qt::NoButton);
    CHECK(drags == 1);
    CHECK_FALSE(f.window->status_line().explanation().contains(text("Drop on an image")));
    CHECK_FALSE(layer.dragging());
    return ended;
}

} // namespace

TEST_CASE("icon panel: the rows are the icons of the workspace in their order",
          "[app][process_icons][panels]") {
    Fixture f("rows");
    ProcessIconPanel& panel = f.panel();
    CHECK(panel.empty_label()->isVisible());
    CHECK_FALSE(panel.list()->isVisible());

    const auto low = f.add("crop", {8, 200});
    const auto right = f.add("auto_stretch", {400, 8}, "For galaxies");
    const auto left = f.add("gaussian_blur", {8, 8});
    CHECK(panel.list()->isVisible());
    CHECK(panel.header()->subject()->text() == text("3"));
    CHECK(panel.rows() == Ids{left, right, low});
    CHECK(panel.rows() == f.icons().in_reading_order());
    // The process where the name does not say it.
    CHECK(f.cell(right, 0) == text("For galaxies"));
    CHECK(f.cell(right, 1) == f.icons().find(right)->icon.label());
    CHECK(f.cell(low, 0) == f.icons().find(low)->icon.label());
    CHECK(f.cell(low, 1).isEmpty());
    CHECK(panel.row_of(right)->toolTip(0) ==
          starbench::app::process_icon_tip(f.icons().find(right)->icon));
    CHECK_FALSE(panel.row_of(right)->icon(0).isNull());

    // Moved, renamed, removed and added on the workspace.
    const std::vector<std::pair<ProcessIcons::Id, QPoint>> up{{low, QPoint(200, 8)}};
    f.icons().move(up);
    CHECK(panel.rows() == Ids{left, low, right});
    REQUIRE(f.icons().rename(low, text("Frame")));
    CHECK(f.cell(low, 0) == text("Frame"));
    CHECK(f.cell(low, 1) == f.icons().find(low)->icon.label());
    f.icons().remove(Ids{left});
    CHECK(panel.rows() == Ids{low, right});
    const auto copies = f.icons().duplicate(Ids{low});
    CHECK(panel.rows() == f.icons().in_reading_order());
    CHECK(panel.row_of(copies.front()) != nullptr);

    // A narrower workspace pushes the icons together, which gives them another order.
    f.icons().remove(f.icons().in_reading_order());
    CHECK(panel.empty_label()->isVisible());
    CHECK(panel.header()->subject()->text().isEmpty());
    const auto second = f.add("crop", {600, 30});
    const auto first = f.add("auto_stretch", {900, 12});
    REQUIRE(panel.rows() == Ids{second, first});
    f.icons().set_area(QSize(300, 600));
    CHECK(panel.rows() == f.icons().in_reading_order());
}

TEST_CASE("icon panel: what is selected is one in the panel and on the workspace",
          "[app][process_icons][panels]") {
    Fixture f("selection");
    const auto a = f.add("crop", {8, 8});
    const auto b = f.add("auto_stretch", {200, 8});
    const auto c = f.add("gaussian_blur", {400, 8});
    ProcessIconPanel& panel = f.panel();

    QSignalSpy changes(&f.icons(), &ProcessIcons::selection_changed);
    f.click(b);
    CHECK(f.icons().selection() == Ids{b});
    CHECK(changes.size() == 1);
    CHECK(f.cell(b, 2).isEmpty());
    f.click(c, Qt::ControlModifier);
    f.click(a, Qt::ControlModifier);
    CHECK(panel.selected() == Ids{a, b, c});
    CHECK(f.icons().selection().size() == 3);
    // Their places in the order in which they are applied, as on the workspace.
    CHECK(f.cell(a, 2) == text("1"));
    CHECK(f.cell(b, 2) == text("2"));
    CHECK(f.cell(c, 2) == text("3"));

    // Chosen on the workspace: the keys act on what is chosen there.
    f.icons().set_selection(Ids{c});
    CHECK(panel.selected() == Ids{c});
    CHECK(panel.list()->currentItem() == panel.row_of(c));
    CHECK(f.cell(a, 2).isEmpty());
    f.icons().set_selection(Ids{a, c});
    const std::vector<std::pair<ProcessIcons::Id, QPoint>> swapped{{a, QPoint(600, 8)}};
    f.icons().move(swapped);
    CHECK(panel.selected() == Ids{c, a});
    CHECK(f.cell(c, 2) == text("1"));
    CHECK(f.cell(a, 2) == text("2"));

    panel.list()->setFocus();
    QTest::keyClick(panel.list(), Qt::Key_D, Qt::ControlModifier);
    CHECK(f.icons().size() == 5);
    CHECK(panel.selected().size() == 2);
    QTest::keyClick(panel.list(), Qt::Key_Delete);
    CHECK(f.icons().size() == 3);
    CHECK(f.icons().find(a) != nullptr);
    f.icons().set_selection(Ids{b});
    QTest::keyClick(panel.list(), Qt::Key_Escape);
    CHECK(f.icons().selection().empty());
}

TEST_CASE("icon panel: a narrow panel keeps the names and gives up the processes",
          "[app][process_icons][panels]") {
    Fixture f("width");
    const auto a = f.add("gaussian_blur", {8, 8}, "Kontrast Galaxien");
    f.add("crop", {200, 8});
    QTreeWidget* list = f.panel().list();
    constexpr int symbol = 16;
    const auto name_fits = [&] {
        const int text_width = list->fontMetrics().horizontalAdvance(f.cell(a, 0));
        return list->columnWidth(0) >= text_width + symbol;
    };
    // As wide as the panels at the left are at first.
    REQUIRE(f.dock().width() <= starbench::app::ToolPanelMeasures::default_width + 2);
    CHECK(name_fits());
    // On its own it has room for both.
    f.dock().float_out();
    f.dock().resize(400, 300);
    settle();
    CHECK(name_fits());
    CHECK(list->columnWidth(1) >= list->fontMetrics().horizontalAdvance(f.cell(a, 1)));
    // Where a longer name leaves too little to read, the process gives way altogether.
    REQUIRE(f.icons().rename(a, text("Kontrast in den Armen anheben")));
    f.dock().resize(250, 300);
    settle();
    CHECK(name_fits());
    CHECK(list->columnWidth(1) == 0);
}

TEST_CASE("icon panel: keys and the menu act on the current row while none is selected",
          "[app][process_icons][panels]") {
    Fixture f("current");
    const auto a = f.add("crop", {8, 8});
    const auto b = f.add("auto_stretch", {200, 8});
    QTreeWidget* list = f.panel().list();
    const auto menu_at = [&](QContextMenuEvent::Reason reason, QPoint at) {
        QContextMenuEvent event(reason, at, list->viewport()->mapToGlobal(at));
        QApplication::sendEvent(list->viewport(), &event);
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        REQUIRE(menu != nullptr);
        const bool of_icons = menu->findChild<QAction*>(text("rename_icon")) != nullptr;
        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return of_icons;
    };
    list->setFocus();
    f.click(b);
    QTest::keyClick(list, Qt::Key_Escape);
    REQUIRE(f.icons().selection().empty());
    CHECK(menu_at(QContextMenuEvent::Keyboard, {}));
    CHECK(f.icons().selection() == Ids{b});

    // On a row that is not selected, the menu is for that row, not for the selected ones.
    CHECK(menu_at(QContextMenuEvent::Mouse, f.middle_of(a)));
    CHECK(f.icons().selection() == Ids{a});
    // On one of several selected, it is for all of them; below the rows, for none.
    f.icons().set_selection(Ids{a, b});
    CHECK(menu_at(QContextMenuEvent::Mouse, f.middle_of(b)));
    CHECK(f.icons().selection().size() == 2);
    CHECK_FALSE(menu_at(QContextMenuEvent::Mouse, {20, list->viewport()->height() - 4}));

    f.click(b);
    QTest::keyClick(list, Qt::Key_Escape);
    QTest::keyClick(list, Qt::Key_D, Qt::ControlModifier);
    REQUIRE(f.icons().size() == 3);
    f.click(a);
    QTest::keyClick(list, Qt::Key_Escape);
    QTest::keyClick(list, Qt::Key_Delete);
    CHECK(f.icons().size() == 2);
    CHECK(f.icons().find(a) == nullptr);
}

TEST_CASE("icon panel: Shift selects a range that can shrink again",
          "[app][process_icons][panels]") {
    Fixture f("range");
    Ids ids;
    for (int i = 0; i < 6; ++i) {
        ids.push_back(f.add("crop", {8, 8 + 50 * i}));
    }
    QTreeWidget* list = f.panel().list();
    const auto chosen = [&] { return f.icons().in_reading_order(f.icons().selection()); };
    f.click(ids[0]);
    f.click(ids[4], Qt::ShiftModifier);
    CHECK(chosen() == Ids(ids.begin(), ids.begin() + 5));
    f.click(ids[2], Qt::ShiftModifier);
    CHECK(chosen() == Ids(ids.begin(), ids.begin() + 3));
    list->setFocus();
    f.click(ids[1]);
    QTest::keyClick(list, Qt::Key_Down, Qt::ShiftModifier);
    QTest::keyClick(list, Qt::Key_Down, Qt::ShiftModifier);
    CHECK(chosen() == Ids{ids[1], ids[2], ids[3]});
    QTest::keyClick(list, Qt::Key_Up, Qt::ShiftModifier);
    CHECK(chosen() == Ids{ids[1], ids[2]});

    // After a choice on the workspace the keys go on from there.
    f.click(ids[0]);
    f.icons().set_selection(Ids{ids[3]});
    QTest::keyClick(list, Qt::Key_Down, Qt::ShiftModifier);
    CHECK(chosen() == Ids{ids[3], ids[4]});
}

TEST_CASE("icon panel: Delete pressed again deletes nothing more", "[app][process_icons][panels]") {
    Fixture f("again");
    Ids ids;
    for (int i = 0; i < 5; ++i) {
        ids.push_back(f.add("crop", {8, 8 + 50 * i}));
    }
    f.click(ids[2]);
    for (int press = 0; press < 3; ++press) {
        QTest::keyClick(f.panel().list(), Qt::Key_Delete);
    }
    CHECK(f.panel().rows() == Ids{ids[0], ids[1], ids[3], ids[4]});
}

TEST_CASE("icon panel: the keys on the workspace act on the icon chosen in the panel",
          "[app][process_icons][panels]") {
    Fixture f("keys");
    const auto a = f.add("crop", {8, 8});
    const auto b = f.add("auto_stretch", {200, 8});
    starbench::app::ProcessIconLayer& layer = f.workspace().layer();
    layer.set_current(a);
    f.click(b);
    CHECK(layer.current() == b);
    QTest::keyClick(&layer, Qt::Key_F2);
    REQUIRE(layer.rename_field() != nullptr);
    CHECK(layer.rename_field()->text() == f.icons().find(b)->icon.name);
}

TEST_CASE("icon panel: the empty panel has the menu of the background",
          "[app][process_icons][panels]") {
    Fixture f("empty");
    QWidget& line = *f.panel().empty_label();
    REQUIRE(line.isVisible());
    const QPoint at = line.rect().center();
    QContextMenuEvent event(QContextMenuEvent::Mouse, at, line.mapToGlobal(at));
    QApplication::sendEvent(&line, &event);
    auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
    REQUIRE(menu != nullptr);
    auto* load = f.window->findChild<QAction*>(text("load_process_icons"));
    REQUIRE(load != nullptr);
    CHECK(menu->actions().contains(load));
    menu->close();
}

TEST_CASE("icon panel: a choice in the list leaves it where it is scrolled to",
          "[app][process_icons][panels]") {
    Fixture f("scroll");
    Ids ids;
    for (int i = 0; i < 40; ++i) {
        ids.push_back(f.add("crop", {8 + 190 * (i % 4), 8 + 50 * (i / 4)}));
    }
    ids = f.panel().rows();
    QScrollBar* bar = f.panel().list()->verticalScrollBar();
    settle();
    REQUIRE(bar->maximum() > 0);
    f.click(ids.front());
    bar->setValue(bar->maximum());
    f.click(ids.back(), Qt::ControlModifier);
    REQUIRE(f.icons().selection().size() == 2);
    f.click(ids.back(), Qt::ControlModifier);
    CHECK(f.icons().selection() == Ids{ids.front()});
    CHECK(bar->value() == bar->maximum());
    // A choice on the workspace is brought into sight.
    f.icons().set_selection(Ids{ids.at(1)});
    CHECK(bar->value() < bar->maximum());
    CHECK(f.panel().list()->currentItem() == f.panel().row_of(ids.at(1)));
}

TEST_CASE("icon panel: a name edited on the workspace ends with a click in the panel",
          "[app][process_icons][panels]") {
    Fixture f("focus");
    const auto a = f.add("crop", {8, 8});
    const auto b = f.add("auto_stretch", {200, 8});
    starbench::app::ProcessIconLayer& layer = f.workspace().layer();
    layer.start_rename(a);
    REQUIRE(layer.rename_field() != nullptr);
    layer.rename_field()->setText(text("Frame"));
    f.click(b);
    CHECK(layer.rename_field() == nullptr);
    CHECK(f.icons().find(a)->icon.name == text("Frame"));
    // The list keeps the focus that the click gave it, and with it the keys.
    CHECK(f.window->focusWidget() == f.panel().list());

    // Another window becomes the active one: the icons have the keys again afterwards.
    layer.start_rename(a);
    REQUIRE(f.window->focusWidget() == layer.rename_field());
    QWidget other;
    other.show();
    other.activateWindow();
    REQUIRE(wait_until([&] { return layer.rename_field() == nullptr; }));
    CHECK(f.window->focusWidget() == &layer);
}

TEST_CASE("icon panel: an icon is renamed in its row", "[app][process_icons][panels]") {
    Fixture f("rename");
    const auto a = f.add("crop", {8, 8});
    const auto b = f.add("auto_stretch", {200, 8});
    ProcessIconPanel& panel = f.panel();
    QTreeWidget* list = panel.list();
    const auto editor = [list] { return list->viewport()->findChild<QLineEdit*>(); };

    f.click(b);
    QTest::keyClick(list, Qt::Key_F2);
    REQUIRE(editor() != nullptr);
    editor()->setText(text("Bright"));
    // The icons go on moving while the name is typed: the text stays.
    const std::vector<std::pair<ProcessIcons::Id, QPoint>> swapped{{a, QPoint(600, 8)}};
    f.icons().move(swapped);
    CHECK(panel.rows() == Ids{b, a});
    REQUIRE(editor() != nullptr);
    CHECK(editor()->text() == text("Bright"));
    QTest::keyClick(editor(), Qt::Key_Return);
    settle();
    CHECK(f.icons().find(b)->icon.name == text("Bright"));
    CHECK(f.cell(b, 0) == text("Bright"));

    // So it does when an icon is added and selected.
    panel.start_rename(a);
    REQUIRE(editor() != nullptr);
    editor()->setText(text("Frame"));
    const auto kept = f.add("gaussian_blur", {8, 100});
    f.icons().set_selection(Ids{kept});
    REQUIRE(editor() != nullptr);
    CHECK(editor()->text() == text("Frame"));
    QTest::keyClick(editor(), Qt::Key_Return);
    settle();
    CHECK(f.icons().find(a)->icon.name == text("Frame"));
    f.icons().remove(Ids{kept});

    // An empty name is refused, and the row shows the name the icon has.
    panel.start_rename(b);
    REQUIRE(editor() != nullptr);
    editor()->setText(QString());
    QTest::keyClick(editor(), Qt::Key_Return);
    settle();
    CHECK(f.icons().find(b)->icon.name == text("Bright"));
    CHECK(f.cell(b, 0) == text("Bright"));

    // The menu opened in the panel renames there, the one of the workspace on the workspace.
    std::vector<ProcessIcons::Id> renamed;
    std::unique_ptr<QMenu> menu(f.workspace().context_menu(
        Ids{b}, [&renamed](ProcessIcons::Id id) { renamed.push_back(id); }));
    menu->findChild<QAction*>(text("rename_icon"))->trigger();
    CHECK(renamed == Ids{b});
    CHECK(f.workspace().layer().rename_field() == nullptr);
    std::unique_ptr<QMenu> there(f.workspace().context_menu(Ids{b}));
    there->findChild<QAction*>(text("rename_icon"))->trigger();
    CHECK(f.workspace().layer().rename_field() != nullptr);
    f.workspace().layer().rename_field()->clearFocus();

    // The icon goes while its name is edited.
    panel.start_rename(b);
    REQUIRE(editor() != nullptr);
    f.icons().remove(Ids{b});
    // The field goes on returning to the event loop.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    CHECK(panel.rows() == Ids{a});
    CHECK(editor() == nullptr);
}

TEST_CASE("icon panel: double-click and Return open an icon, and the status line explains it",
          "[app][process_icons][panels]") {
    Fixture f("open");
    const auto a = f.add("crop", {8, 8});
    const auto b = f.add("auto_stretch", {200, 8});
    QWidget* viewport = f.panel().list()->viewport();
    f.click(a);
    QTest::mouseDClick(viewport, Qt::LeftButton, Qt::NoModifier, f.middle_of(a));
    QTest::mouseRelease(viewport, Qt::LeftButton, Qt::NoModifier, f.middle_of(a));
    REQUIRE(f.window->process_windows().size() == 1);
    CHECK(&f.window->process_windows().front()->process() == &process("crop"));
    // It opens, and does not rename as well.
    CHECK(viewport->findChild<QLineEdit*>() == nullptr);
    f.icons().set_selection(Ids{b});
    QTest::keyClick(f.panel().list(), Qt::Key_Return);
    REQUIRE(f.window->process_windows().size() == 2);

    QSignalSpy explained(&f.panel(), &ProcessIconPanel::explanation_changed);
    // Sent, not moved with the cursor, which ends at the edge of the screen of the tests.
    for (const QPoint at : {f.middle_of(a), f.middle_of(b)}) {
        QMouseEvent move(QEvent::MouseMove, at, viewport->mapToGlobal(at), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(viewport, &move);
    }
    REQUIRE_FALSE(explained.isEmpty());
    CHECK(explained.back().front().toString() ==
          starbench::app::process_icon_explanation(f.icons().find(b)->icon));
    CHECK(f.window->status_line().explanation() == explained.back().front().toString());
}

TEST_CASE("icon panel: rows are dragged as icons are, and the workspace moves them",
          "[app][process_icons][panels]") {
    Fixture f("drag");
    const auto a = f.add("auto_stretch", {8, 8}, "First");
    const auto b = f.add("gaussian_blur", {200, 60}, "Second");
    ImageWindow& image = f.open();

    // Onto an image: applied in their order.
    CHECK(drag_rows(f, Ids{a, b}, image, {10, 10}).has_value());
    REQUIRE(wait_until([&] {
        return image.session().document().history_position() == 2 && !f.workspace().running();
    }));
    const auto history = image.session().document().history();
    CHECK(history[0].process->process == "auto_stretch");
    CHECK(history[1].process->process == "gaussian_blur");
    CHECK(f.icons().size() == 2);

    // Onto the workspace: the same icons move there and keep their places to each other.
    CHECK(drag_rows(f, Ids{a, b}, f.workspace().layer(), {500, 300}) == Qt::MoveAction);
    CHECK(f.icons().size() == 2);
    const QSize half = ProcessIcons::icon_size / 2;
    // The icon of the row that was dragged lies under the pointer.
    const QPoint held = f.icons().shown_position(*f.icons().find(b));
    CHECK(held == QPoint(500 - half.width(), 300 - half.height()));
    CHECK(f.icons().shown_position(*f.icons().find(a)) == held - QPoint(192, 52));

    // Onto the panel itself: nothing.
    CHECK_FALSE(drag_rows(f, Ids{a}, f.panel(), {20, 60}).has_value());
    CHECK(f.icons().size() == 2);
}

TEST_CASE("icon panel: what makes an icon is taken", "[app][process_icons][panels]") {
    Fixture f("take");
    ProcessIconPanel& panel = f.panel();
    // A process of the tool panel, also while the list is empty.
    QMimeData entry;
    entry.setData(QString::fromLatin1(starbench::app::process_mime_type), "crop");
    REQUIRE(panel.empty_label()->isVisible());
    CHECK(drag_and_drop(panel, entry, {20, 60}) == Qt::CopyAction);
    REQUIRE(f.icons().size() == 1);
    CHECK(panel.selected() == panel.rows());
    // While the drag is over the panel, it is marked, and the status line says what a drop does.
    auto* mark = panel.findChild<QWidget*>(text("process_icon_drop_mark"));
    REQUIRE(mark != nullptr);
    CHECK_FALSE(mark->isVisible());
    QDragEnterEvent enter({20, 60}, Qt::CopyAction, &entry, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&panel, &enter);
    CHECK(mark->isVisible());
    CHECK(mark->geometry() == panel.rect());
    CHECK(f.window->status_line().explanation() == text("Drop to add it to the process icons."));
    QDragLeaveEvent leave;
    QApplication::sendEvent(&panel, &leave);
    CHECK_FALSE(mark->isVisible());
    CHECK(f.window->status_line().explanation().isEmpty());
    // Keep as Icon of a window: icons that are not of this workspace.
    ProcessIcons others;
    others.set_area(QSize(800, 600));
    ProcessIcon kept = ProcessIcon::with_defaults(process("auto_stretch"));
    kept.position = f.icons().entries().front().icon.position;
    others.add(kept);
    QMimeData window;
    window.setData(QString::fromLatin1(starbench::app::process_icon_mime_type),
                   starbench::app::write_process_icons(others.icons(others.in_reading_order())));
    CHECK(drag_and_drop(panel, window, {20, 60}) == Qt::CopyAction);
    REQUIRE(f.icons().size() == 2);
    CHECK_FALSE(f.icons()
                    .shown_rect(f.icons().entries()[0])
                    .intersects(f.icons().shown_rect(f.icons().entries()[1])));
    // A file of icons, which says where they are.
    others.move(std::vector<std::pair<ProcessIcons::Id, QPoint>>{
        {others.entries().front().id, QPoint(320, 240)}});
    const QString path = QString::fromStdString((f.directory / "more.sbicons").string());
    REQUIRE(others.save(path).isEmpty());
    QMimeData file;
    file.setUrls({QUrl::fromLocalFile(path)});
    CHECK(drag_and_drop(panel, file, {20, 60}) == Qt::CopyAction);
    REQUIRE(f.icons().size() == 3);
    CHECK(f.icons().shown_position(f.icons().entries()[2]) == QPoint(320, 240));
    // Nothing else.
    QMimeData words;
    words.setText(text("crop"));
    CHECK_FALSE(drag_and_drop(panel, words, {20, 60}).has_value());
    CHECK(f.icons().size() == 3);
}

TEST_CASE("icon panel: hidden at first, shown below the tool panel, and stored",
          "[app][process_icons][panels]") {
    Fixture f("dock", false);
    CHECK_FALSE(f.dock().isVisible());
    CHECK_FALSE(f.view_action()->isChecked());
    const int tools_width = f.dock("tool_panel_dock").width();

    f.view_action()->trigger();
    settle();
    CHECK(f.view_action()->isChecked());
    CHECK(f.dock().isVisible());
    CHECK(f.dock().place() == PanelPlace::left);
    CHECK(f.dock().geometry().top() > f.dock("tool_panel_dock").geometry().bottom());
    // The column keeps its width, and the tool panel the larger part of it.
    CHECK(f.dock("tool_panel_dock").width() == tools_width);
    CHECK(f.dock().height() < f.dock("tool_panel_dock").height());

    SECTION("the View menu hides it again") {
        f.view_action()->trigger();
        settle();
        CHECK_FALSE(f.dock().isVisible());
        CHECK_FALSE(f.view_action()->isChecked());
    }
    SECTION("shown or hidden, it comes back at the next start") {
        f.restart();
        CHECK(f.dock().isVisible());
        CHECK(f.dock().place() == PanelPlace::left);
        f.view_action()->trigger();
        f.restart();
        CHECK_FALSE(f.dock().isVisible());
    }
    SECTION("floating, as on a second screen") {
        f.dock().float_out();
        settle();
        REQUIRE(f.dock().isFloating());
        f.restart();
        CHECK(f.dock().isFloating());
        CHECK(f.dock().isVisible());
        // Default Arrangement takes it away, as at the first start.
        f.window->arrangement().default_action()->trigger();
        settle();
        CHECK_FALSE(f.dock().isVisible());
        CHECK_FALSE(f.dock().isFloating());
        CHECK_FALSE(f.view_action()->isChecked());
        f.view_action()->trigger();
        settle();
        CHECK(f.dock().place() == PanelPlace::left);
    }
}

TEST_CASE("icon panel: what was stored before there was the panel leaves it hidden",
          "[app][process_icons][panels]") {
    Fixture f("old", false);
    SECTION("an arrangement in the settings") {
        // As a window without the panel stores it.
        f.window->removeDockWidget(&f.dock());
        f.dock("history_dock").hide();
        f.restart();
        CHECK_FALSE(f.dock("history_dock").isVisible());
        CHECK_FALSE(f.dock().isVisible());
        f.view_action()->trigger();
        settle();
        CHECK(f.dock().isVisible());
        CHECK(f.dock().geometry().top() > f.dock("tool_panel_dock").geometry().bottom());
    }
    SECTION("a workspace file, opened while the panel is shown") {
        const QString old = QString::fromStdString((f.directory / "old.sbworkspace").string());
        const QString now = QString::fromStdString((f.directory / "new.sbworkspace").string());
        // Out of the window the panel is not in the arrangement the file holds.
        f.window->removeDockWidget(&f.dock());
        REQUIRE(f.window->save_workspace(old).isEmpty());
        f.window->arrangement().restore_default();
        f.window->arrangement().show_panel(f.dock(), true);
        settle();
        REQUIRE(f.window->save_workspace(now).isEmpty());
        REQUIRE(f.window->open_workspace(old, true).isEmpty());
        settle();
        CHECK_FALSE(f.dock().isVisible());
        REQUIRE(f.window->open_workspace(now, true).isEmpty());
        settle();
        CHECK(f.dock().isVisible());
    }
}

TEST_CASE("icon panel: shown while its edge is folded or locked, and under a guide",
          "[app][process_icons][panels]") {
    Fixture f("edge", false);
    PanelDock& tools = f.dock("tool_panel_dock");
    SECTION("a folded edge unfolds with it") {
        tools.set_folded(true);
        settle();
        f.view_action()->trigger();
        settle();
        CHECK(f.dock().isVisible());
        CHECK_FALSE(f.dock().folded());
        CHECK_FALSE(tools.folded());
        // And folds with the tool panel.
        tools.set_folded(true);
        settle();
        CHECK(f.dock().folded());
    }
    SECTION("a folded edge gets back the width the user gave it") {
        f.window->resizeDocks({&tools}, {300}, Qt::Horizontal);
        settle();
        const int width = tools.width();
        REQUIRE(width > 250);
        tools.set_folded(true);
        settle();
        f.view_action()->trigger();
        settle();
        CHECK(tools.width() == width);
        CHECK(f.dock().width() == width);
    }
    SECTION("showing a panel leaves the sizes the user gave the others") {
        f.view_action()->trigger();
        settle();
        f.window->resizeDocks({&tools}, {300}, Qt::Horizontal);
        settle();
        const int width = tools.width();
        REQUIRE(width > 250);
        f.view_action()->trigger();
        settle();
        f.view_action()->trigger();
        settle();
        CHECK(tools.width() == width);
    }
    SECTION("locked") {
        f.window->arrangement().set_locked(true);
        f.view_action()->trigger();
        settle();
        CHECK(f.dock().isVisible());
        CHECK(f.dock().locked());
    }
    SECTION("the guide of the workflows opens at the top of the edge") {
        for (const bool shown : {true, false}) {
            CAPTURE(shown);
            Fixture g(shown ? "guide-shown" : "guide-hidden", shown);
            auto* workflows = g.window->findChild<QAction*>(text("show_workflows"));
            REQUIRE(workflows != nullptr);
            workflows->trigger();
            settle();
            g.window->arrangement().show_panel(g.dock(), true);
            settle();
            const QRect guide = g.dock("workflow_dock").geometry();
            const QRect list = g.dock("tool_panel_dock").geometry();
            CHECK(guide.bottom() < list.top());
            CHECK(list.bottom() < g.dock().geometry().top());
        }
    }
}
