// SPDX-License-Identifier: GPL-3.0-or-later

// Brush strokes: a path in image coordinates painted with a round brush, and the weight with
// which the stroke paints each pixel. Document::paint_stroke, Document::erase_stroke and
// Document::clone_stroke make a step of the history from a stroke.
//
// Coordinates are those of selection_shape.h: x to the right, y downwards, the pixel at column i
// and row j is the square from (i, j) to (i + 1, j + 1), and a pixel's value is taken at its
// centre (i + 0.5, j + 0.5). Points may lie outside the image; only the pixels of the image are
// painted.
//
// The brush. With R = diameter / 2 and the hardness h, the footprint of the brush at distance r
// from its centre is
//     f(r) = 1                         for r <= a,
//     f(r) = S((b - r) / (b - a))      for a < r < b,
//     f(r) = 0                         for r >= b,
// with the smoothstep S(t) = t^2 (3 - 2 t), a = h R and b = R. Where b - a is less than one
// pixel (hard brushes), the edge zone is widened to one pixel around its middle m = (a + b) / 2:
// a = m - 1/2 and b = m + 1/2. So a hard brush has an anti-aliased edge one pixel wide whose
// half value lies at R (the pixel at the edge gets about the fraction of its square inside the
// circle), and a soft brush falls off smoothly from h R to R.
//
// The stroke. With D(p) the distance from the centre of pixel p to the path (the polyline
// through the points; a single point is a click), the stroke paints p with the weight
//     w(p) = opacity x f(D(p)) x B(p),
// where B is the build-up of paint along the path:
//     B(p) = 1 - (1 - flow)^(E(p) / c),
//     E(p) = s x the integral over the path of g(|p - q(t)|) dt,
// with q(t) the point at arc length t of the path, the kernel g(r) = 1 - r^2 / b^2 for r < b
// and 0 beyond, c = 4 b / 3 its integral along a whole line through its centre, and
// s = max(1, c / L) for a path of length L, so that a short stroke counts as one pass (a click,
// L = 0, has E(p) = c g(|p - point|)). E is integrated exactly, segment by segment: for a pixel
// at the distance e from the line of a segment, the part of the segment within b of the pixel
// runs from u0 to u1 along the line (measured from the pixel's foot on it), and contributes
// (1 - e^2 / b^2)(u1 - u0) - (u1^3 - u0^3) / (3 b^2).
//
// Flow is thus the coverage that one straight pass leaves on its centre line (E = c there, away
// from the ends): flow 1 paints the full footprint at once (B = 1), and with a lower flow every
// further pass over a pixel within the same stroke, where the path crosses or doubles back on
// itself, builds up towards it. Since f and B are at most 1, a stroke never paints a pixel with
// more than its opacity, however often it crosses itself.
//
// No spacing. Both D and E are computed exactly from the segments, which is the limit of
// stamping dabs along the path ever closer together; so a stroke has no dab spacing to choose and
// does not depend on how densely its points lie on a line (a straight line given by two points or
// by a hundred gives the same weights, up to rounding). Everything is computed in double
// precision per pixel, from the stroke alone, so the result does not depend on the number of
// threads.
//
// Painting. A pixel with weight w and sample v becomes v + (paint - v) w by the mixing rule of
// document.h (exact at w = 0 and w = 1), channel by channel. A selection that is switched on
// multiplies w by its weight, as it limits processes. Only the pixels within b of the path are
// computed; the rest of the image is copied.
//
// Cloning. A clone stroke (Document::clone_stroke) paints with samples taken from elsewhere
// rather than with one paint value: the pixel at column i and row j gets the weight w of the
// stroke as above and the paint s(i + dx, j + dy), the samples of the source at the pixel moved by
// the offset (dx, dy). The offset is a whole number of pixels, so every painted sample is a
// sample of the source, copied without interpolation: at weight 1 a hard brush moves pixels as
// they are, with their noise, which keeps the noise statistics of an astronomical image intact
// (interpolating between neighbours would smooth the noise and leave a patch that is quieter
// than its surroundings). Where the moved pixel lies outside the image, the pixel keeps its sample
// (weight 0 there). The source is read as it was before the stroke, so a stroke never takes
// what it has just painted, also where its source and its path overlap.
//
// Method (provenance). Stamping a round footprint along a path is the usual way of drawing with a
// digital brush, described for example by S. Strassmann, "Hairy brushes", Computer Graphics 20(4)
// (Proceedings of SIGGRAPH 86), 225-232. Filtering an edge by the distance of the pixel's centre
// from it, so that the pixel gets about the fraction of its area inside, is due to S. Gupta and
// R. F. Sproull, "Filtering edges for gray-scale displays", Computer Graphics 15(3) (Proceedings
// of SIGGRAPH 81), 1-7; the smoothstep falloff is the cubic Hermite step of D. S. Ebert et al.,
// "Texturing and Modeling: A Procedural Approach", chapter 2. Stamps of coverage a_i accumulate
// as 1 - the product of (1 - a_i), the "over" operator of T. Porter and T. Duff, "Compositing
// digital images", Computer Graphics 18(3) (Proceedings of SIGGRAPH 84), 253-259; for stamps of
// coverage 1 - (1 - flow)^(g dt / c) placed ever closer that product becomes B. The kernel g is
// that of V. A. Epanechnikov, "Non-parametric estimation of a multivariate probability density",
// Theory of Probability and its Applications 14 (1969), 153-158, chosen because its integral
// along a segment has the closed form above. Starbench's own parts are taking the footprint of
// the whole stroke from the exact distance to the path, so that its edge is smooth, and the
// build-up from the exact integral of the kernel, so that no dab spacing enters the result.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace starbench {

/// The smallest and the largest diameter of a brush, in pixels.
inline constexpr double smallest_brush_diameter = 1.0;
inline constexpr double largest_brush_diameter = 5000.0;
/// The most points of a stroke.
inline constexpr std::size_t largest_stroke_point_count = 1'000'000;

/// A round brush (see the top of this file).
struct Brush {
    /// The diameter in pixels, smallest_brush_diameter to largest_brush_diameter.
    double diameter = 20.0;
    /// How much of the radius is painted fully, 0 (soft: a falloff from the centre) to 1 (hard,
    /// with an anti-aliased edge).
    double hardness = 0.8;
    /// The most a stroke paints any pixel, 0 to 1.
    double opacity = 1.0;
    /// How much one pass lays down, 0 to 1; passes of the same stroke build up to opacity.
    double flow = 1.0;

    friend bool operator==(const Brush&, const Brush&) = default;
};
/// A stroke: the path of the brush's centre, in image coordinates, and the brush.
struct BrushStroke {
    /// At least one point; one point is a single dab.
    std::vector<ShapePoint> points;
    Brush brush;

    friend bool operator==(const BrushStroke&, const BrushStroke&) = default;
};

/// Why the stroke cannot be painted, in words for the user, or nothing if it can: it needs 1 to
/// largest_stroke_point_count points with finite coordinates of a magnitude of at most
/// largest_shape_coordinate, and the brush's values in their ranges (finite numbers).
[[nodiscard]] std::optional<std::string> brush_stroke_problem(const BrushStroke& stroke);

/// The weight w with which the stroke paints each pixel of an image of the given width and
/// height (see the top of this file), without a selection: a single-channel image with values
/// from 0 to the brush's opacity. Computed on the threads of the context with its progress; one
/// image is allocated. Throws std::invalid_argument if brush_stroke_problem names a problem or the
/// size is 0, and ProcessCancelled.
[[nodiscard]] Image brush_stroke_weights(const BrushStroke& stroke, std::size_t width,
                                         std::size_t height, const ExecutionContext& context = {});

/// The largest offset of a clone stroke, in pixels, in either direction.
inline constexpr std::int64_t largest_clone_offset = 1'000'000'000;

/// How far a clone stroke takes its samples from where it paints, in whole pixels (see Cloning at
/// the top of this file): x to the right, y downwards. The pixel at column i and row j is painted
/// with the source's pixel at column i + x and row j + y.
struct PixelOffset {
    std::int64_t x = 0;
    std::int64_t y = 0;

    friend bool operator==(const PixelOffset&, const PixelOffset&) = default;
};

/// Copy the source samples, match the local background or choose a source automatically
/// and match its background. Spot healing takes no manual source point.
enum class CloneMode { copy, heal, spot_heal };

/// Where a clone stroke takes its samples from (see Document::clone_stroke).
enum class CloneSource {
    /// The pixels of the layer it paints on.
    layer,
    /// The composite of the layers up to and including the layer it paints on.
    image,
};

} // namespace starbench
