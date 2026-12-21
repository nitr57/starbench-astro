// SPDX-License-Identifier: GPL-3.0-or-later

// The frame of the Crop window on the image (geometry_panel.h), as geometry without widgets: the
// rectangle the crop keeps, where its handles lie, what a press at a point would drag, the frame
// a drag makes and the parameters of the crop for a frame. Points are in image coordinates
// (starbench/geometry.h: x to the right, y downwards, pixel (i, j) from (i, j) to (i + 1, j + 1))
// unless said otherwise.
//
// The frame is a rectangle about its centre, turned anticlockwise on the image by its angle, as
// the crop's mode "turned" describes it. It has eight handles, its corners and the centres of its
// edges, in the order of transform_handle_fractions (clockwise from the rectangle's own top left
// corner). A press picks, in this order: a handle (within a few pixels of the screen), the inside
// of the frame, a band just outside a corner; anywhere else it is not the frame's.
// - Inside the frame: moves it; with Shift only horizontally or vertically, whichever is longer.
//   An upright frame moves by whole pixels and stays on the image.
// - A handle: the handle follows the pointer while the opposite handle (corner or edge) stays
//   where it is; the handle of an edge changes the width or the height alone. With Shift the
//   proportions of the frame at the press are kept: a corner moves along the line from the
//   opposite corner through it (the projection of the pointer), an edge changes both sides by
//   its factor, the other side about its centre. The sides stay at least one pixel long; an
//   upright frame keeps its edges on pixel edges.
// - The band outside a corner: turns the frame about its centre by the angle the pointer turns
//   about it; with Shift the angle takes steps of 15 degrees.
//
// The parameters of a frame: an upright frame becomes the mode "rectangle" (the first version's
// whole-pixel rectangle, clipped to the image), unless the crop is a turned one that scales or
// flips, which stays turned; a turned frame becomes the mode "turned", its centre held on the
// image, its sides rounded to whole pixels and its angle to 1/100 degree, keeping the scale, the
// flips, the interpolation and the fill.

#pragma once

#include <starbench/process.h>

#include <QPointF>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>

namespace starbench::app {

/// A rectangle on the image: its centre, its sides in image pixels and how far it is turned
/// anticlockwise on the image, in degrees.
struct CropFrame {
    QPointF centre;
    double width = 0.0;
    double height = 0.0;
    double angle = 0.0;

    /// The point of the image at (u, v) in the frame's own axes from its centre (u to its right,
    /// v down its side).
    [[nodiscard]] QPointF point_at(double u, double v) const;
    /// The point in the frame's own axes of a point of the image.
    [[nodiscard]] QPointF local(QPointF point) const;
    /// The corners clockwise from the rectangle's top left.
    [[nodiscard]] std::array<QPointF, 4> corners() const;
    /// The eight handles, in the order of transform_handle_fractions.
    [[nodiscard]] std::array<QPointF, 8> handles() const;

    friend bool operator==(const CropFrame&, const CropFrame&) = default;
};

/// The frame of the crop with these parameters on an image of width x height pixels; nothing if
/// the crop refuses that size or the parameters have a problem.
[[nodiscard]] std::optional<CropFrame> crop_frame(const ParameterSet& parameters, std::size_t width,
                                                  std::size_t height);

/// The parameters of the crop for the frame (see the top of this file), the others from base.
[[nodiscard]] ParameterSet crop_parameters_for(const ParameterSet& base, const CropFrame& frame,
                                               std::size_t width, std::size_t height);

/// What a drag on the image changes.
enum class CropGrip { none, move, resize, rotate };

/// What lies under a point: the grip, and for resize the handle (0 to 7).
struct CropTarget {
    CropGrip grip = CropGrip::none;
    int handle = -1;

    friend bool operator==(const CropTarget&, const CropTarget&) = default;
};

/// How far from a handle, in widget pixels, a press still takes it.
inline constexpr double crop_handle_reach = 7.0;
/// How far beyond a corner, in widget pixels, a press turns the frame.
inline constexpr double crop_turn_reach = 30.0;

/// What a press at a point of the view (widget coordinates) would drag. to_widget maps image
/// points to widget coordinates.
[[nodiscard]] CropTarget crop_target_at(const CropFrame& frame, QPointF widget_point,
                                        const std::function<QPointF(QPointF)>& to_widget);

/// A drag in progress: what was pressed, the frame then, and where (image coordinates).
struct CropDrag {
    CropTarget target;
    CropFrame start;
    QPointF press;
};

/// The frame after dragging to point (see the top of this file) on an image of width x height
/// pixels; constrain is Shift.
[[nodiscard]] CropFrame dragged_crop_frame(const CropDrag& drag, QPointF point, bool constrain,
                                           std::size_t width, std::size_t height);

} // namespace starbench::app
