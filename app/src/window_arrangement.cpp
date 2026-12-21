// SPDX-License-Identifier: GPL-3.0-or-later

#include "window_arrangement.h"

#include <QMdiArea>
#include <QMdiSubWindow>
#include <QStyle>

#include <algorithm>
#include <cmath>

namespace starbench::app {

namespace {

/// The edge of part i of parts equal parts of a length starting at start, on a whole pixel: the
/// remainder is spread over the parts, and part parts ends at start + length.
int edge(int start, int length, int i, int parts) {
    return start + static_cast<int>((static_cast<long long>(length) * i) / parts);
}

std::vector<QRect> grid_frames(int count, const QRect& area, QSize shape) {
    const int columns = shape.width();
    const int rows = shape.height();
    std::vector<QRect> frames;
    frames.reserve(static_cast<std::size_t>(count));
    for (int row = 0; row < rows; ++row) {
        const int first = row * columns;
        if (first >= count) {
            break;
        }
        // The last row shares its width among the windows it holds.
        const int in_row = std::min(columns, count - first);
        const int top = edge(area.top(), area.height(), row, rows);
        const int bottom = edge(area.top(), area.height(), row + 1, rows);
        for (int column = 0; column < in_row; ++column) {
            const int left = edge(area.left(), area.width(), column, in_row);
            const int right = edge(area.left(), area.width(), column + 1, in_row);
            frames.emplace_back(QPoint(left, top), QPoint(right - 1, bottom - 1));
        }
    }
    return frames;
}

std::vector<QRect> cascade_frames(int count, const QRect& area, int step) {
    const QSize size(std::max(1, area.width() * 2 / 3), std::max(1, area.height() * 2 / 3));
    step = std::max(1, step);
    // How many windows fit before the next step would leave the area.
    const int room = std::min(area.width() - size.width(), area.height() - size.height());
    const int places = std::max(1, room / step + 1);
    std::vector<QRect> frames;
    frames.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const int offset = (i % places) * step;
        frames.emplace_back(area.topLeft() + QPoint(offset, offset), size);
    }
    return frames;
}

} // namespace

QSize grid_shape(int count, const QSize& area) {
    if (count <= 0) {
        return {1, 1};
    }
    // The fewest lines along the shorter side that make a square or nearly square grid.
    const int longer = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count))));
    const int shorter = (count + longer - 1) / longer;
    return area.height() > area.width() ? QSize(shorter, longer) : QSize(longer, shorter);
}

std::vector<QRect> arranged_frames(WindowArrangement arrangement, int count, const QRect& area,
                                   int step) {
    if (count <= 0 || area.isEmpty()) {
        return {};
    }
    switch (arrangement) {
    case WindowArrangement::side_by_side:
        return grid_frames(count, area, QSize(count, 1));
    case WindowArrangement::grid:
        return grid_frames(count, area, grid_shape(count, area.size()));
    case WindowArrangement::cascade:
        return cascade_frames(count, area, step);
    }
    return {};
}

void arrange_windows(WindowArrangement arrangement, const std::vector<QMdiSubWindow*>& windows) {
    if (windows.empty() || windows.front()->mdiArea() == nullptr) {
        return;
    }
    QMdiArea& workspace = *windows.front()->mdiArea();
    // The workspace shows every window maximised while one is: all are restored first.
    for (QMdiSubWindow* window : windows) {
        if (window->isMaximized()) {
            window->showNormal();
        }
    }
    const int step =
        workspace.style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, windows.front());
    const std::vector<QRect> frames = arranged_frames(arrangement, static_cast<int>(windows.size()),
                                                      workspace.viewport()->rect(), step);
    for (std::size_t i = 0; i < windows.size() && i < frames.size(); ++i) {
        windows[i]->setGeometry(frames[i]);
    }
    if (arrangement == WindowArrangement::cascade) {
        for (QMdiSubWindow* window : windows) {
            window->raise();
        }
        workspace.setActiveSubWindow(windows.back());
    }
}

} // namespace starbench::app
