// SPDX-License-Identifier: GPL-3.0-or-later

// Gradients: a ramp between two points in image coordinates, linear or radial, from a start value
// to an end value. Document::paint_gradient paints one into a layer's pixels or a mask, and
// Document::fill fills a target with one value; both are steps of the history.
//
// Coordinates are those of selection_shape.h: x to the right, y downwards, the pixel at column i
// and row j is the square from (i, j) to (i + 1, j + 1), and a gradient is evaluated at the
// centre (i + 0.5, j + 0.5) of each pixel, in double precision. Points may lie outside the image.
//
// The ramp. With a the start point, b the end point and p the centre of a pixel, the position
//     linear:  t = clamp(((p - a) . (b - a)) / |b - a|^2, 0, 1),
//     radial:  t = clamp(|p - a| / |b - a|, 0, 1)
// runs from 0 at the start to 1 at the end and stays constant beyond them: a linear gradient is
// constant across its direction and before a and after b, a radial one is a disk around the
// centre a whose radius reaches b, constant outside it. The ramp is s = t (linear) or, smooth,
// the smoothstep s = t^2 (3 - 2 t), which leaves the ends with zero slope so that no edge shows
// where the gradient meets the constant parts.
//
// Painting. The gradient's value at a pixel is g = v0 + (v1 - v0) s per channel, from the start
// value v0 and the end value v1, computed in double precision, limited to the range between v0
// and v1 against rounding, and rounded once to 32-bit floating point. A pixel with sample v
// becomes v + (g - v) w by the mixing rule of document.h (exact at w = 0 and w = 1), with the
// weight w = opacity x the selection's weight (1 without a selection or with one that is switched
// off), as the selection limits a process. Every pixel is computed on its own from the gradient
// alone, so the result does not depend on the number of threads.
//
// Method (provenance). A linear ramp from the projection of the pixel onto the axis of two
// points, and a radial one from the distance to a centre, are the axial and radial shadings of
// the PDF specification (ISO 32000-1:2008, section 8.7.4.5, shading types 2 and 3, extended
// beyond their ends; the radial one here with a start circle of radius 0); the smooth ramp is the
// cubic Hermite step of D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach",
// chapter 2. Starbench evaluates them at pixel centres in double precision and mixes the result
// into the image by its own mixing rule.

#pragma once

#include <starbench/selection_shape.h>

#include <optional>
#include <string>

namespace starbench {

/// The shape of a gradient (see the top of this file).
enum class GradientShape {
    /// Along the line from the start to the end point, constant across it.
    linear,
    /// Around the start point, reaching the end value at the distance of the end point.
    radial,
};

/// A gradient between two points in image coordinates (see the top of this file). The values
/// it paints are given with it to Document::paint_gradient.
struct Gradient {
    GradientShape shape = GradientShape::linear;
    /// Where the ramp starts (s = 0); the centre of a radial gradient.
    ShapePoint start;
    /// Where the ramp ends (s = 1); for a radial gradient a point on the circle where it ends.
    ShapePoint end;
    /// The smoothstep instead of the linear ramp.
    bool smooth = false;
    /// The most the gradient covers what it is painted on, 0 to 1.
    double opacity = 1.0;

    friend bool operator==(const Gradient&, const Gradient&) = default;
};

/// Why the gradient cannot be painted, in words for the user, or nothing if it can: its points
/// need finite coordinates of a magnitude of at most largest_shape_coordinate and must differ
/// (a gradient without length has no direction), and the opacity must be a number from 0 to 1.
[[nodiscard]] std::optional<std::string> gradient_problem(const Gradient& gradient);

/// The ramp s of the gradient at a point, from 0 to 1, without opacity (see the top of this
/// file); a pixel takes it at its centre. Requires a gradient without problem.
[[nodiscard]] double gradient_ramp(const Gradient& gradient, ShapePoint point) noexcept;

} // namespace starbench
