// SPDX-License-Identifier: GPL-3.0-or-later

// The handles of the Free Transform window on the image (transform_window.h), as geometry
// without widgets: where they lie, what a press at a point would drag, and the transform a drag
// makes. Points are in image coordinates (starbench/selection_shape.h) unless said otherwise.
//
// The frame of the layer has eight handles, its corners and the centres of its edges, and a
// marker of the centre the layer is scaled and rotated about (the pivot of
// starbench/layer_transform.h), drawn where that point of the layer lands. A press picks, in this
// order: the pivot's marker, a handle (both within a few pixels of the screen), the inside of
// the frame, and anywhere else.
// - Inside the frame: moves the layer by whole pixels of the image, as the Move tool does; with
//   Shift only horizontally or vertically, whichever is longer.
// - A handle: scales the layer along its own axes so that the handle follows the pointer while
//   the opposite handle stays where it is; the handle of an edge changes the width or the height
//   alone. With the proportions kept (Shift, or Keep proportions in the window) both scales
//   change by one factor: for a corner the projection of the pointer on the line from the
//   opposite corner through the handle, for an edge the change of its own scale. A drag across
//   the opposite handle flips the layer. The magnitudes of the scales stay from 1 % to 10000 %.
// - Anywhere else: rotates the layer about the pivot by the angle the pointer turns about the
//   pivot's marker; with Shift the rotation takes steps of 15 degrees.
// - The pivot's marker: moves the pivot to the point of the layer under the pointer. The layer
//   stays where it is: the move is changed to make up for the new pivot (with_pivot).
// Values are rounded as the window's fields hold them: moves and the pivot to 1/100 pixel,
// scales to 1/100 percent, angles to 1/100 degree. The scales of a handle are rounded before the
// move that keeps the opposite handle in place is computed, so that it stays there.

#pragma once

#include <starbench/layer_transform.h>

#include <QPointF>
#include <Qt>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>

namespace starbench::app {

/// What a drag on the image changes.
enum class TransformGrip { none, move, scale, rotate, pivot };

/// What lies under a point: the grip, and for scale the handle (0 to 7, see
/// transform_handle_fractions).
struct TransformTarget {
    TransformGrip grip = TransformGrip::none;
    int handle = -1;

    friend bool operator==(const TransformTarget&, const TransformTarget&) = default;
};

/// The handles on the layer's frame before the transform, as fractions of its width and height,
/// clockwise from the top left corner: the corners at even indices, the centres of the edges at
/// odd ones.
inline constexpr std::array<std::array<double, 2>, 8> transform_handle_fractions{{{0.0, 0.0},
                                                                                  {0.5, 0.0},
                                                                                  {1.0, 0.0},
                                                                                  {1.0, 0.5},
                                                                                  {1.0, 1.0},
                                                                                  {0.5, 1.0},
                                                                                  {0.0, 1.0},
                                                                                  {0.0, 0.5}}};

/// Where the handles land in an image of width x height pixels, in the order above. Requires a
/// transform without problem.
[[nodiscard]] std::array<QPointF, 8> transform_handles(const LayerTransform& transform,
                                                       std::size_t width, std::size_t height);

/// Where the pivot lands: the pivot moved by (dx, dy).
[[nodiscard]] QPointF transform_pivot_marker(const LayerTransform& transform, std::size_t width,
                                             std::size_t height);

/// What a press at a point of the view (widget coordinates) would drag. to_widget maps image
/// points to widget coordinates; reach is how far from a handle or the marker, in widget pixels,
/// a press still takes it.
[[nodiscard]] TransformTarget transform_target_at(const LayerTransform& transform,
                                                  std::size_t width, std::size_t height,
                                                  QPointF widget_point,
                                                  const std::function<QPointF(QPointF)>& to_widget,
                                                  double reach);

/// The transform about another pivot (nothing for the default) that places the layer exactly
/// where transform places it: the move changes by (I - M)(old pivot - new pivot), M the scaling
/// and rotation. The move is rounded to 1/100 pixel.
[[nodiscard]] LayerTransform with_pivot(const LayerTransform& transform,
                                        std::optional<ShapePoint> pivot, std::size_t width,
                                        std::size_t height);

/// A drag in progress: what was pressed, the transform then, and where (image coordinates).
struct TransformDrag {
    TransformTarget target;
    LayerTransform start;
    QPointF press;
};

/// The transform after dragging to point (see the top of this file). constrain is Shift: a
/// straight move, kept proportions or steps of 15 degrees; keep_proportions is the window's Keep
/// proportions. The result has the start's pivot, except for a drag of the pivot.
[[nodiscard]] LayerTransform dragged_transform(const TransformDrag& drag, QPointF point,
                                               bool constrain, bool keep_proportions,
                                               std::size_t width, std::size_t height);

/// The pointer for a handle: a double arrow along the line from the frame's centre to the
/// handle as the screen shows it (horizontal, vertical or one of the diagonals).
[[nodiscard]] Qt::CursorShape scale_cursor(QPointF centre, QPointF handle);

} // namespace starbench::app
