// SPDX-License-Identifier: GPL-3.0-or-later

// Shapes that make a selection: a rectangle, an ellipse, a polygon and the freehand lasso, drawn
// in image coordinates, and their coverage of the pixels of an image (Document::select_shape
// makes the selection of a document from one).
//
// Coordinates. Points are in image pixels as doubles: x grows to the right, y downwards, and the
// pixel at column i and row j is the unit square from (i, j) to (i + 1, j + 1); its centre is at
// (i + 0.5, j + 0.5). So the rectangle from (0, 0) to (width, height) covers the whole image.
// Shapes may lie partly or wholly outside the image; only the part inside counts.
//
// Coverage. The coverage of a pixel is the fraction of its square that lies inside the shape,
// from 0 to 1, which gives anti-aliased edges:
// - axis-aligned rectangle: exact, as the product of the overlaps along x and y. A rotated
//   rectangle at other angles uses its four corners as a polygon;
// - ellipse, polygon and lasso: exact along x and sampled along y. Each row of pixels is cut by
//   shape_sub_scanlines horizontal lines at heights j + (k + 0.5) / shape_sub_scanlines; on each
//   line the shape's inside is a set of intervals, computed exactly (for the ellipse from its
//   equation, for a polygon from the crossings of its edges with the line), and each pixel gets
//   the length of those intervals within its square, divided by shape_sub_scanlines. This is
//   the area of the pixel inside the shape, integrated along y with the midpoint rule, so a
//   pixel wholly inside gets exactly 1 and one wholly outside exactly 0. An edge that runs
//   nearly horizontally through a pixel moves its value in steps of 1 / shape_sub_scanlines,
//   so the value is off by at most 1 / (2 shape_sub_scanlines) for each such edge; steeper
//   edges are much closer. The result does not depend on the number of threads.
//
// A polygon is closed from its last point back to its first. It may cross itself; its inside is
// decided by the non-zero winding rule: a point is inside if the polygon winds around it at
// least once in either direction, so a lasso that loops twice around a region still selects it
// and a figure eight selects both loops.
//
// Method (provenance). Filling a polygon line by line from the crossings of its edges, kept in a
// list of active edges sorted by height, is the scan-line polygon fill described by J. D. Foley,
// A. van Dam, S. K. Feiner and J. F. Hughes, "Computer Graphics: Principles and Practice", 2nd
// edition, Addison-Wesley 1990, section 3.6, which also defines the winding rules; taking the
// covered area of each pixel as its value is unweighted area sampling, section 3.17 of the same
// book, after F. C. Crow, "The aliasing problem in computer-generated shaded images",
// Communications of the ACM 20 (1977), 799-805. Starbench evaluates the area exactly along x and
// with a fixed number of lines along y, as described above.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace starbench {

/// A point in image coordinates (see the top of this file).
struct ShapePoint {
    double x = 0.0;
    double y = 0.0;

    friend bool operator==(const ShapePoint&, const ShapePoint&) = default;
};

/// The kinds of shape. A lasso is a polygon of the points of a freehand line; it differs from a
/// polygon only in the words of its history step.
enum class ShapeKind { rectangle, ellipse, polygon, lasso };

/// Lines per row of pixels on which the coverage of ellipses and polygons is measured.
inline constexpr std::size_t shape_sub_scanlines = 16;

/// The largest magnitude of a coordinate: 1e9 pixels.
inline constexpr double largest_shape_coordinate = 1e9;

/// A shape of a selection.
struct SelectionShape {
    ShapeKind kind = ShapeKind::rectangle;
    /// Rectangle and ellipse: two opposite corners of the rectangle that bounds the shape, in
    /// any order, before rotation. Polygon and lasso: the points in
    /// order; the shape is closed from the last back to the first.
    std::vector<ShapePoint> points;
    /// For a rectangle or ellipse, degrees clockwise about its centre in the image.
    double rotation = 0.0;

    [[nodiscard]] static SelectionShape rectangle(double left, double top, double right,
                                                  double bottom);
    [[nodiscard]] static SelectionShape ellipse(double left, double top, double right,
                                                double bottom, double rotation = 0.0);
    [[nodiscard]] static SelectionShape polygon(std::vector<ShapePoint> points);
    [[nodiscard]] static SelectionShape lasso(std::vector<ShapePoint> points);

    friend bool operator==(const SelectionShape&, const SelectionShape&) = default;
};

/// Why the shape cannot be used, in words for the user, or nothing if it can: a rectangle or an
/// ellipse needs exactly two points, and every coordinate must be finite with a magnitude of at
/// most largest_shape_coordinate. Degenerate shapes can be used: a rectangle or an ellipse
/// without width or height, and a polygon with fewer than three points or without area, cover
/// nothing.
[[nodiscard]] std::optional<std::string> shape_problem(const SelectionShape& shape);

/// The coverage of the pixels of an image of the given width and height by the shape, by the
/// rules at the top of this file: a single-channel image with values from 0 to 1. Computed on
/// the threads of the context, with its progress; one image is allocated. Throws
/// std::invalid_argument if shape_problem names a problem or the size is 0, and
/// ProcessCancelled.
[[nodiscard]] Image shape_coverage(const SelectionShape& shape, std::size_t width,
                                   std::size_t height, const ExecutionContext& context = {});

} // namespace starbench
