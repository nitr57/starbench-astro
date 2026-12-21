// SPDX-License-Identifier: GPL-3.0-or-later

// View › Arrange Windows: puts the image windows of the workspace side by side, in a grid or
// cascaded, so that several images can be seen at once without placing each by hand.
//
// The windows arranged are the shown image windows that are not minimised, in the order they
// were opened (the order of View › Next Image); the main window chooses them. Minimised windows
// keep their place in front of the others (minimised_windows.h), process windows and process
// icons are no image windows and stay where they are. A maximised window is restored first, as
// the workspace shows every window maximised once one is.
//
// The area is the visible workspace (its viewport). The rules, on frames alone (arranged_frames):
// - Side by side: one column each across the whole width, as high as the area.
// - Grid: rows of columns that fill the area, as nearly square as the number allows and with more
//   columns than rows on an area wider than high (more rows on a higher one): 2 windows give
//   2 x 1, 3 give 2 x 2 with the last row one window wide, 4 give 2 x 2, 5 and 6 give 3 x 2. The
//   windows of a last row that is not full share its width, so that no hole stays.
// - Cascade: every window at the same size, two thirds of the area across and up and down, the
//   first at the top left and each further one a step to the right and down (the height of a
//   title bar), so that the title of every window shows; where the next step would leave the
//   area, it starts again at the top left. The last one lies in front.
// The edges of the columns and rows lie on whole pixels with the remainder spread over them, so
// that the frames touch without a gap or an overlap and end exactly at the area's edges. A
// window cannot become smaller than its least size: where the area is too small for all, frames
// overlap.
//
// After arranging, each image is fitted into its window (ImageView::zoom_to_fit), which it then
// keeps doing as the window changes; the active window stays the active one, except with a
// cascade, where the window in front becomes the active one.

#pragma once

#include <QRect>
#include <QSize>

#include <vector>

class QMdiSubWindow;

namespace starbench::app {

enum class WindowArrangement {
    side_by_side,
    grid,
    cascade,
};

/// The columns and rows of a grid for count windows on an area of the size: columns x rows,
/// both at least 1; the more of them along the longer side of the area.
[[nodiscard]] QSize grid_shape(int count, const QSize& area);

/// The frames of count windows in the arrangement on the area, in the order of the windows. step
/// is how far a cascaded window lies to the right and down of the one before; it is used by the
/// cascade only. Empty for no windows or an empty area.
[[nodiscard]] std::vector<QRect> arranged_frames(WindowArrangement arrangement, int count,
                                                 const QRect& area, int step);

/// Arranges the windows on the visible part of their workspace, all of which must float in it:
/// restores those that are maximised and gives each its frame, the first window first. A cascade
/// stacks them in their order and activates the last. Nothing happens without windows.
void arrange_windows(WindowArrangement arrangement, const std::vector<QMdiSubWindow*>& windows);

} // namespace starbench::app
