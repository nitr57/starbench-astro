// SPDX-License-Identifier: GPL-3.0-or-later

// The rows of the lists: one height, the selection's tint with the accent bar at the row's left
// edge only, symbols in the secondary grey at rest, metadata quiet, and the lists of files and
// frames drawn so.

#include "app_test_support.h"
#include "file_browser_window.h"
#include "icons.h"
#include "integration_window.h"
#include "list_rows.h"
#include "log.h"
#include "style.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QHeaderView>
#include <QImage>
#include <QPainter>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QThreadPool>
#include <QTreeView>

#include <cstdlib>

using starbench::app::list_row_height_for;
using starbench::app::ListRowDelegate;
using starbench::app::use_list_rows;

TEST_CASE("list rows: one height, the selection with its bar in the first cell",
          "[app][list_rows]") {
    QStandardItemModel model(3, 3);
    for (int row = 0; row < 3; ++row) {
        model.setItem(row, 0, new QStandardItem(QStringLiteral("frame %1").arg(row + 1)));
        model.setItem(row, 1, new QStandardItem(QStringLiteral("ok")));
        model.setItem(row, 2, new QStandardItem(QStringLiteral("12 MB")));
    }
    QTreeView view;
    view.setModel(&model);
    view.setRootIsDecorated(false);
    view.setUniformRowHeights(true);
    view.setAllColumnsShowFocus(true);
    view.setSelectionBehavior(QAbstractItemView::SelectRows);
    use_list_rows(view, {2});
    REQUIRE(qobject_cast<ListRowDelegate*>(view.itemDelegate()) != nullptr);
    view.resize(400, 200);
    view.show();
    QApplication::processEvents();

    // A row is 20 pixels high, or as high as the font with its padding.
    const int height = list_row_height_for(view.font());
    CHECK(height >= starbench::app::list_row_height);
    CHECK(view.visualRect(model.index(0, 0)).height() == height);
    CHECK(view.visualRect(model.index(2, 2)).height() == height);

    view.setCurrentIndex(model.index(1, 0));
    view.selectionModel()->select(model.index(1, 0),
                                  QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QApplication::processEvents();
    const QImage picture = view.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
    const QRect first = view.visualRect(model.index(1, 0));
    const QRect second = view.visualRect(model.index(1, 1));
    const QColor accent = starbench::app::accent_colour();
    // The bar at the row's left edge, 3 pixels wide: form as well as colour.
    CHECK(picture.pixelColor(first.left() + 1, first.center().y()) == accent);
    CHECK(picture.pixelColor(first.left() + 2, first.center().y()) == accent);
    // Not at the left edge of the other cells of the row, and not on the other rows.
    CHECK(picture.pixelColor(second.left() + 1, second.center().y()) != accent);
    const QRect other = view.visualRect(model.index(0, 0));
    CHECK(picture.pixelColor(other.left() + 1, other.center().y()) != accent);
    // The selected row is tinted across its cells.
    const QColor surface = view.viewport()->palette().color(view.viewport()->backgroundRole());
    CHECK(picture.pixelColor(second.right() - 2, second.center().y()) != surface);
    CHECK(picture.pixelColor(second.right() - 2, other.center().y()) == surface);

    // A table gets rows of the same height.
    QTableWidget table(2, 2);
    use_list_rows(table);
    CHECK(table.verticalHeader()->defaultSectionSize() == list_row_height_for(table.font()));
}

TEST_CASE("list rows: symbols take the colour of the row", "[app][list_rows]") {
    QImage picture(16, 16, QImage::Format_ARGB32);
    picture.fill(Qt::transparent);
    {
        QPainter painter(&picture);
        starbench::app::draw_row_symbol(
            painter, starbench::app::line_icon(starbench::app::Icon::folder), QRect(0, 0, 16, 16),
            starbench::app::secondary_text_colour());
    }
    const QColor ink = starbench::app::secondary_text_colour();
    int drawn = 0;
    for (int y = 0; y < picture.height(); ++y) {
        for (int x = 0; x < picture.width(); ++x) {
            const QColor pixel = picture.pixelColor(x, y);
            if (pixel.alpha() < 64) {
                continue;
            }
            ++drawn;
            CHECK(std::abs(pixel.red() - ink.red()) <= 3);
            CHECK(std::abs(pixel.green() - ink.green()) <= 3);
            CHECK(std::abs(pixel.blue() - ink.blue()) <= 3);
        }
    }
    CHECK(drawn > 10);
}

TEST_CASE("list rows: the lists of files and frames are drawn in them", "[app][list_rows]") {
    starbench::app::test::TestSettings settings(QStringLiteral("list-rows-windows"));
    starbench::app::FileBrowserWindow browser(&settings.store);
    auto* files = browser.findChild<QAbstractItemView*>(QStringLiteral("files"));
    REQUIRE(files != nullptr);
    CHECK(qobject_cast<ListRowDelegate*>(files->itemDelegate()) != nullptr);

    QThreadPool pool;
    starbench::app::Log log;
    starbench::app::IntegrationWindow integration(pool, log);
    auto* frames = integration.findChild<QTableWidget*>(QStringLiteral("frames"));
    REQUIRE(frames != nullptr);
    CHECK(qobject_cast<ListRowDelegate*>(frames->itemDelegate()) != nullptr);
    CHECK(frames->verticalHeader()->defaultSectionSize() == list_row_height_for(frames->font()));
}
