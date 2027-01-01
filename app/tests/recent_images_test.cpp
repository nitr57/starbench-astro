// SPDX-License-Identifier: GPL-3.0-or-later

// The images opened last: the list in the settings, File › Open Recent with Clear Recent, the
// list on the empty workspace whose entries open on a click, a file that is gone and leaves the
// list; and the one muted line of the empty panels.

#include "app_test_support.h"
#include "history_panel.h"
#include "image_window.h"
#include "layers_panel.h"
#include "main_window.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "recent_images.h"
#include "status_line.h"
#include "style.h"
#include "test_support.h"
#include "workspace_background.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QFontMetricsF>
#include <QLabel>
#include <QMdiArea>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QTest>
#include <QThreadPool>

#include <filesystem>

using starbench::app::MainWindow;
using starbench::app::RecentImages;
using starbench::app::WorkspaceBackgroundPainter;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// A left click at a point of the widget.
void click_at(QWidget& widget, QPoint point) {
    QMouseEvent press(QEvent::MouseButtonPress, point, widget.mapToGlobal(point), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, point, widget.mapToGlobal(point),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
}

/// The entries of the menu as it shows.
QList<QAction*> shown_entries(QMenu& menu) {
    emit menu.aboutToShow();
    return menu.actions();
}

} // namespace

TEST_CASE("recent images: newest first, once each, kept in the settings", "[app][recent]") {
    TestSettings settings(QStringLiteral("recent-list"));
    const QString a = QStringLiteral("/data/a.fits");
    const QString b = QStringLiteral("/data/b.xisf");
    {
        RecentImages recent(settings.store);
        CHECK(recent.files().isEmpty());
        int changes = 0;
        QObject::connect(&recent, &RecentImages::changed, [&] { ++changes; });
        recent.note(a);
        recent.note(b);
        recent.note(a);
        CHECK(recent.files() == QStringList{a, b});
        CHECK(changes == 3);
        // At most the last ten.
        for (int i = 0; i < 12; ++i) {
            recent.note(QStringLiteral("/data/frame_%1.fits").arg(i));
        }
        CHECK(recent.files().size() == RecentImages::most_kept);
        CHECK(recent.files().front() == QStringLiteral("/data/frame_11.fits"));
        recent.forget(QStringLiteral("/data/frame_11.fits"));
        CHECK(recent.files().front() == QStringLiteral("/data/frame_10.fits"));
    }
    // At the next start, from the settings.
    RecentImages again(settings.store);
    CHECK(again.files().size() == RecentImages::most_kept - 1);
    again.clear();
    CHECK(again.files().isEmpty());
    CHECK(RecentImages(settings.store).files().isEmpty());
}

TEST_CASE("recent images: File › Open Recent, the empty workspace and a file that is gone",
          "[app][recent]") {
    const std::filesystem::path folder = starbench::test::fresh_directory("app_recent_images");
    const std::filesystem::path file = folder / "nebula.fits";
    starbench::save_image(starbench::app::test::linear_image(32, 24, 1), file);
    const QString path = QString::fromStdString(file.string());
    QThreadPool pool;
    TestSettings settings(QStringLiteral("recent-window"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    auto* background = window.findChild<WorkspaceBackgroundPainter*>();
    REQUIRE(background != nullptr);
    auto* menu = window.findChild<QMenu*>(QStringLiteral("open_recent_menu"));
    REQUIRE(menu != nullptr);
    CHECK(menu->title() == QStringLiteral("Open &Recent"));

    // Nothing opened yet: no list on the workspace, the menu says so.
    CHECK(background->recent_image_lines().empty());
    QList<QAction*> entries = shown_entries(*menu);
    REQUIRE(entries.size() == 3);
    CHECK(entries[0]->text() == QStringLiteral("No Recent Images"));
    CHECK_FALSE(entries[0]->isEnabled());
    CHECK(entries[2]->text() == QStringLiteral("Clear Recent"));
    CHECK_FALSE(entries[2]->isEnabled());

    // An image that opened enters the list, through File › Open's way of opening.
    window.open_files({path});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.image_windows().size() == 1);
    CHECK(window.recent_images().files() == QStringList{QFileInfo(path).absoluteFilePath()});
    // With an image open the workspace lists nothing.
    CHECK(wait_until([&] { return background->recent_image_lines().empty(); }));
    window.close_image_window(window.image_windows().front());
    REQUIRE(wait_until([&] { return window.image_windows().empty(); }));
    REQUIRE(wait_until([&] { return !background->recent_image_lines().empty(); }));

    // On the empty workspace, below the line about opening images; a click opens it.
    const auto lines = background->recent_image_lines();
    REQUIRE(lines.size() == 1);
    CHECK(lines.front().first == QFileInfo(path).absoluteFilePath());
    QWidget& viewport = *window.workspace().viewport();
    CHECK(viewport.rect().contains(lines.front().second));
    CHECK(lines.front().second.top() > viewport.height() / 2);
    // A line for the name, a quarter larger than the texts of the workspace, and room around it.
    CHECK(lines.front().second.height() >= 1.25 * QFontMetricsF(viewport.font()).height() + 6.0);
    starbench::app::ProcessIconLayer& layer = window.process_icons().layer();
    click_at(layer, layer.mapFrom(&viewport, lines.front().second.center()));
    REQUIRE(wait_until([&] { return window.image_windows().size() == 1; }));
    window.close_image_window(window.image_windows().front());
    REQUIRE(wait_until([&] { return window.image_windows().empty(); }));

    // The menu lists it, and opens it.
    entries = shown_entries(*menu);
    REQUIRE(entries.size() == 3);
    CHECK(entries[0]->text() == QStringLiteral("nebula.fits"));
    CHECK(entries[0]->toolTip().contains(QStringLiteral("nebula.fits")));
    CHECK(entries[2]->isEnabled());

    // A file that is gone says so and leaves the list; nothing opens.
    std::filesystem::remove(file);
    entries[0]->trigger();
    QApplication::processEvents();
    CHECK(window.image_windows().empty());
    CHECK(window.files_opening() == 0);
    CHECK(window.status_line().currentMessage().contains(QStringLiteral("no longer there")));
    CHECK(window.recent_images().files().isEmpty());
    CHECK(background->recent_image_lines().empty());

    // Clear Recent empties the list.
    window.recent_images().note(QStringLiteral("/data/other.fits"));
    entries = shown_entries(*menu);
    REQUIRE(entries.size() == 3);
    entries[2]->trigger();
    CHECK(window.recent_images().files().isEmpty());
}

TEST_CASE("recent images: empty panels say in one muted line what they will show",
          "[app][recent]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("recent-empty-panels"));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    for (QLabel* line :
         {window.layers_panel().empty_label(), window.history_panel().empty_label()}) {
        REQUIRE(line != nullptr);
        CAPTURE(line->text().toStdString());
        CHECK(line->isVisible());
        CHECK_FALSE(line->wordWrap());
        CHECK((line->alignment() & Qt::AlignHCenter) != 0);
        CHECK(line->palette().color(QPalette::WindowText) == starbench::app::muted_text_colour());
    }
    CHECK(window.layers_panel().empty_label()->text() ==
          QStringLiteral("The layers of the active image"));
    CHECK(window.history_panel().empty_label()->text() ==
          QStringLiteral("The steps of the active image"));
}

TEST_CASE("recent workspaces: saving under two names keeps the image list separate",
          "[app][recent][workspace]") {
    const auto folder = starbench::test::fresh_directory("named_workspaces");
    const auto file = folder / "field.fits";
    starbench::save_image(starbench::app::test::linear_image(32, 24, 1), file);
    const auto path = QString::fromStdString(file.string());
    QThreadPool pool;
    TestSettings settings(QStringLiteral("named-workspaces"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.open_files({path});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.image_windows().size() == 1);

    auto* menu = window.findChild<QMenu*>(QStringLiteral("recent_workspaces"));
    auto* save = window.findChild<QAction*>(QStringLiteral("save_workspace_as"));
    REQUIRE(menu);
    REQUIRE(save);
    starbench::app::test::FileRequests requests;
    for (const auto& name : {"A&B", "Second"}) {
        const auto stem = QString::fromStdString((folder / name).string());
        requests.answer.paths = {stem};
        save->trigger();
        REQUIRE(window.workspace_path() == stem + QStringLiteral(".sbworkspace"));
        CHECK(QFileInfo::exists(window.workspace_path()));
    }
    const auto entries = shown_entries(*menu);
    REQUIRE(entries.size() == 4);
    CHECK(entries.front()->text() == QStringLiteral("Second"));
    CHECK(entries.front()->isChecked());
    CHECK(entries[1]->text() == QStringLiteral("A&&B"));
    CHECK_FALSE(entries[1]->isChecked());
    entries.back()->trigger();
    CHECK(shown_entries(*menu).size() == 2);
    CHECK(window.recent_images().files() == QStringList{path});
    CHECK(QFileInfo::exists(window.workspace_path()));
}
