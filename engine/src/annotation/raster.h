// SPDX-License-Identifier: GPL-3.0-or-later

// Drawing of Annotation: paths of polygons, their coverage of the pixels, strokes along lines,
// and painting a colour into an image through a coverage.
//
// Coordinates are those of starbench/selection_shape.h: image pixels, x to the right, y
// downwards, the pixel (i, j) the unit square from (i, j) to (i + 1, j + 1). The coverage of a
// pixel is the fraction of its square inside the path, computed as selection_shape.h computes
// it: exact along x, and along y on shape_sub_scanlines lines through each row of pixels, at
// heights j + (k + 0.5) / shape_sub_scanlines (the midpoint rule), with the non-zero winding
// rule. A path's contours may overlap: where all of them run the same way round (strokes, see
// stroke_path), their union is covered once; the contours of a letter run against each other
// where it has a hole.
//
// A coverage is kept row by row, each row only over the pixels it touches, so that a long thin
// line across a large picture costs memory in proportion to its length and not to its bounding
// box.

#pragma once

#include <starbench/image.h>

#include <array>
#include <cstddef>
#include <vector>

namespace starbench::detail::annotation {

struct Point {
    double x = 0.0;
    double y = 0.0;
};

using Contour = std::vector<Point>;

/// Polygons, each closed from its last point back to its first.
struct Path {
    std::vector<Contour> contours;

    void add(Contour contour) {
        if (contour.size() >= 3) {
            contours.push_back(std::move(contour));
        }
    }
    void add(const Path& other) {
        contours.insert(contours.end(), other.contours.begin(), other.contours.end());
    }
    [[nodiscard]] bool empty() const noexcept { return contours.empty(); }
};

/// The coverage of the pixels of one row: values from first_x on.
struct CoverageRow {
    long y = 0;
    long first_x = 0;
    std::vector<float> values;
};

/// A coverage of pixels, rows in rising order, each row only over the pixels it touches.
struct Coverage {
    std::vector<CoverageRow> rows;

    [[nodiscard]] bool empty() const noexcept { return rows.empty(); }
    /// The coverage of a pixel; 0 outside the rows.
    [[nodiscard]] float at(long x, long y) const;
    /// The sum of all values: the area covered, in pixels.
    [[nodiscard]] double area() const;
};

/// The coverage of a path, within the image's width and height (pixels outside are left out).
[[nodiscard]] Coverage fill(const Path& path, std::size_t width, std::size_t height);

/// The union of the coverage with a disc of the radius around every point it covers: each
/// pixel takes the largest value within the radius, the pixels at the rim of the disc in
/// proportion to how far they reach into it, so that a halo grows smoothly with its radius.
/// Within the width and height.
[[nodiscard]] Coverage dilate(const Coverage& coverage, double radius, std::size_t width,
                              std::size_t height);

/// The coverage of a without what b covers: a (1 - b) per pixel.
[[nodiscard]] Coverage subtract(const Coverage& a, const Coverage& b);

/// A colour as the picture's samples hold it (stretched values from 0 to 1).
using Colour = std::array<double, 3>;

/// Paints the colour into the image with the weight opacity times the coverage of each pixel:
/// s + w (c - s). An image of three or more channels takes the colour in its first three; one of
/// one or two channels its luminance 0.2126 R + 0.7152 G + 0.0722 B in each.
void paint(Image& image, const Coverage& coverage, const Colour& colour, double opacity);

/// The contours that draw a line of the width along the points (closed: back to the first),
/// with round joins and, for an open line with round_caps, round ends: segments as rectangles
/// and the joins as discs, all running the same way round so that they fill as one.
[[nodiscard]] Path stroke_path(const std::vector<Point>& points, double width, bool closed,
                               bool round_caps = true);

/// The pieces of a line drawn in dashes: dash long, gap long, starting offset into the
/// pattern. Lengths in pixels along the line.
[[nodiscard]] std::vector<std::vector<Point>> dashed(const std::vector<Point>& points, bool closed,
                                                     double dash, double gap, double offset = 0.0);

/// A disc as a polygon fine enough for its radius.
[[nodiscard]] Contour disc(Point centre, double radius);

/// The total length of a line.
[[nodiscard]] double length(const std::vector<Point>& points, bool closed);

} // namespace starbench::detail::annotation
