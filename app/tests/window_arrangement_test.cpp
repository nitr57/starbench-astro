// SPDX-License-Identifier: GPL-3.0-or-later

// View › Arrange Windows (window_arrangement.h): the shape of a grid, the frames of side by side,
// grid and cascade on an area (touching without gaps, ending at the area's edges, a last row that
// is not full, the cascade starting again), and in a workspace: maximised windows restored, every
// window given its frame, a cascade stacked with the last in front.

#include "window_arrangement.h"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QStyle>
#include <QWidget>

#include <vector>

using starbench::app::arrange_windows;
using starbench::app::arranged_frames;
using starbench::app::grid_shape;
using starbench::app::WindowArrangement;

namespace {

const QRect area(0, 0, 800, 600);

/// Whether the frames cover the area exactly once: their areas add up to the area's and none
/// overlaps another or leaves the area.
bool tile_area(const std::vector<QRect>& frames, const QRect& covered) {
    long long sum = 0;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (!covered.contains(frames[i])) {
            return false;
        }
        sum += static_cast<long long>(frames[i].width()) * frames[i].height();
        for (std::size_t j = i + 1; j < frames.size(); ++j) {
            if (frames[i].intersects(frames[j])) {
                return false;
            }
        }
    }
    return sum == static_cast<long long>(covered.width()) * covered.height();
}

/// A workspace of 800 x 600 on the offscreen platform.
struct Workspace {
    Workspace() {
        area.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area.resize(800, 600);
        area.show();
        settle();
    }

    static void settle() {
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
        }
    }

    QMdiSubWindow* window(const QRect& frame) {
        auto* contents = new QWidget;
        contents->setMinimumSize(60, 40);
        QMdiSubWindow* sub = area.addSubWindow(contents);
        sub->show();
        sub->setGeometry(frame);
        settle();
        return sub;
    }

    QMdiArea area;
};

} // namespace

TEST_CASE("window arrangement: a grid is as square as the number allows, longer along the "
          "longer side",
          "[app][window_arrangement]") {
    const QSize wide(800, 600);
    CHECK(grid_shape(1, wide) == QSize(1, 1));
    CHECK(grid_shape(2, wide) == QSize(2, 1));
    CHECK(grid_shape(3, wide) == QSize(2, 2));
    CHECK(grid_shape(4, wide) == QSize(2, 2));
    CHECK(grid_shape(5, wide) == QSize(3, 2));
    CHECK(grid_shape(6, wide) == QSize(3, 2));
    CHECK(grid_shape(7, wide) == QSize(3, 3));
    CHECK(grid_shape(10, wide) == QSize(4, 3));
    // On a higher area the rows are the more.
    const QSize high(600, 800);
    CHECK(grid_shape(2, high) == QSize(1, 2));
    CHECK(grid_shape(5, high) == QSize(2, 3));
    CHECK(grid_shape(0, wide) == QSize(1, 1));
}

TEST_CASE("window arrangement: side by side gives columns across the whole area",
          "[app][window_arrangement]") {
    const std::vector<QRect> frames = arranged_frames(WindowArrangement::side_by_side, 3, area, 20);
    REQUIRE(frames.size() == 3);
    // 800 / 3 with the remainder spread: 266, 267, 267.
    CHECK(frames[0] == QRect(0, 0, 266, 600));
    CHECK(frames[1] == QRect(266, 0, 267, 600));
    CHECK(frames[2] == QRect(533, 0, 267, 600));
    CHECK(tile_area(frames, area));
    // An area that does not start at the origin.
    const QRect shifted(10, 20, 301, 100);
    const std::vector<QRect> two = arranged_frames(WindowArrangement::side_by_side, 2, shifted, 0);
    REQUIRE(two.size() == 2);
    CHECK(two[0].left() == 10);
    CHECK(two[1].right() == shifted.right());
    CHECK(tile_area(two, shifted));
}

TEST_CASE("window arrangement: a grid fills the area, a last row shares its width",
          "[app][window_arrangement]") {
    for (int count = 1; count <= 12; ++count) {
        const std::vector<QRect> frames = arranged_frames(WindowArrangement::grid, count, area, 0);
        REQUIRE(static_cast<int>(frames.size()) == count);
        CHECK(tile_area(frames, area));
    }
    const std::vector<QRect> three = arranged_frames(WindowArrangement::grid, 3, area, 0);
    CHECK(three[0] == QRect(0, 0, 400, 300));
    CHECK(three[1] == QRect(400, 0, 400, 300));
    // The last row holds one window, as wide as the area.
    CHECK(three[2] == QRect(0, 300, 800, 300));
    const std::vector<QRect> four = arranged_frames(WindowArrangement::grid, 4, area, 0);
    CHECK(four[3] == QRect(400, 300, 400, 300));
}

TEST_CASE("window arrangement: a cascade steps right and down and starts again at the top left",
          "[app][window_arrangement]") {
    const std::vector<QRect> frames = arranged_frames(WindowArrangement::cascade, 3, area, 24);
    REQUIRE(frames.size() == 3);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        CHECK(frames[i].size() == QSize(533, 400));
        CHECK(frames[i].topLeft() == QPoint(24 * static_cast<int>(i), 24 * static_cast<int>(i)));
    }
    // 200 pixels of room down at 24 a step: 9 places, the tenth window starts again.
    const std::vector<QRect> many = arranged_frames(WindowArrangement::cascade, 11, area, 24);
    REQUIRE(many.size() == 11);
    CHECK(many[8].topLeft() == QPoint(192, 192));
    CHECK(many[9].topLeft() == QPoint(0, 0));
    CHECK(many[10].topLeft() == QPoint(24, 24));
    for (const QRect& frame : many) {
        CHECK(area.contains(frame));
    }
}

TEST_CASE("window arrangement: nothing for no windows or an empty area",
          "[app][window_arrangement]") {
    CHECK(arranged_frames(WindowArrangement::grid, 0, area, 0).empty());
    CHECK(arranged_frames(WindowArrangement::side_by_side, 3, QRect(), 0).empty());
    CHECK(arranged_frames(WindowArrangement::cascade, 2, QRect(0, 0, 0, 10), 10).empty());
}

TEST_CASE("window arrangement: windows of a workspace get their frames, maximised ones restored",
          "[app][window_arrangement]") {
    Workspace workspace;
    QMdiSubWindow* first = workspace.window(QRect(50, 60, 200, 150));
    QMdiSubWindow* second = workspace.window(QRect(10, 10, 300, 200));
    QMdiSubWindow* third = workspace.window(QRect(400, 300, 250, 180));
    const std::vector<QMdiSubWindow*> windows{first, second, third};
    const QRect viewport = workspace.area.viewport()->rect();

    second->showMaximized();
    Workspace::settle();
    REQUIRE(second->isMaximized());
    arrange_windows(WindowArrangement::side_by_side, windows);
    Workspace::settle();
    const std::vector<QRect> wanted =
        arranged_frames(WindowArrangement::side_by_side, 3, viewport, 0);
    for (std::size_t i = 0; i < windows.size(); ++i) {
        CHECK_FALSE(windows[i]->isMaximized());
        CHECK(windows[i]->geometry() == wanted[i]);
    }

    arrange_windows(WindowArrangement::grid, windows);
    Workspace::settle();
    const std::vector<QRect> grid = arranged_frames(WindowArrangement::grid, 3, viewport, 0);
    for (std::size_t i = 0; i < windows.size(); ++i) {
        CHECK(windows[i]->geometry() == grid[i]);
    }

    // A cascade puts the last in front and makes it the active one.
    workspace.area.setActiveSubWindow(first);
    arrange_windows(WindowArrangement::cascade, windows);
    Workspace::settle();
    CHECK(workspace.area.activeSubWindow() == third);
    const QList<QMdiSubWindow*> stacking = workspace.area.subWindowList(QMdiArea::StackingOrder);
    CHECK(stacking.back() == third);
    const int step = workspace.area.style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, first);
    CHECK(second->geometry().topLeft() - first->geometry().topLeft() == QPoint(step, step));
    CHECK(first->size() == third->size());

    // Without windows nothing happens.
    arrange_windows(WindowArrangement::grid, {});
}
