// SPDX-License-Identifier: GPL-3.0-or-later

// The geometry of the drizzle integration (starbench/drizzle.h): where a point of a frame lies
// on the reference, exact for the matrix of the frame's transformation and within a stated
// error for its distortion model, and the area that a drop, the image of a pixel of the frame
// on the output grid, shares with each output pixel. See
// docs/procedures/drizzle_integration.md for both.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/registration.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace starbench::detail {

/// Below this magnitude floor_of and ceil_of serve.
inline constexpr double exact_whole_limit = 4503599627370496.0; // 2^52

/// std::floor and std::ceil of an x of magnitude below exact_whole_limit, bit for bit (a result
/// of 0 takes the sign of x, as theirs does), without a call to the library.
[[nodiscard]] inline double floor_of(double x) noexcept {
    const auto whole = static_cast<double>(static_cast<std::int64_t>(x));
    const double result = whole > x ? whole - 1.0 : whole;
    return result == 0.0 ? std::copysign(0.0, x) : result;
}

[[nodiscard]] inline double ceil_of(double x) noexcept {
    const auto whole = static_cast<double>(static_cast<std::int64_t>(x));
    const double result = whole < x ? whole + 1.0 : whole;
    return result == 0.0 ? std::copysign(0.0, x) : result;
}

/// A point of a plane, x to the right and y downwards.
using DropPoint = std::array<double, 2>;

/// A drop on the output grid: the images of the corners of a (shrunk) pixel of a frame, in the
/// order top left, top right, bottom right, bottom left of the pixel. The image of a square under
/// a projective map is a convex quadrilateral; it runs counter-clockwise or clockwise as the map
/// mirrors or not, which the areas below do not mind.
using DropQuad = std::array<DropPoint, 4>;

/// The signed area of a polygon of n points (the shoelace formula), positive for a polygon that
/// runs clockwise on the screen (x to the right, y downwards).
[[nodiscard]] inline double polygon_area(const DropPoint* points, std::size_t n) noexcept {
    double twice = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const DropPoint& a = points[i];
        const DropPoint& b = points[i + 1 == n ? 0 : i + 1];
        twice += a[0] * b[1] - b[0] * a[1];
    }
    return twice / 2.0;
}

/// The area of a convex quadrilateral.
[[nodiscard]] inline double quad_area(const DropQuad& quad) noexcept {
    return std::abs(polygon_area(quad.data(), quad.size()));
}

/// Keeps the part of the polygon of n points on the side of the line coordinate (of the axis,
/// 0 for x and 1 for y) = limit that is above it (above) or below it, adding the points where
/// its sides cross the line. Returns the number of points written to out.
template <std::size_t axis, bool above>
std::size_t clip_side(const DropPoint* points, std::size_t n, double limit,
                      DropPoint* out) noexcept {
    constexpr std::size_t other = 1 - axis;
    const auto keep = [limit](double v) { return above ? v >= limit : v <= limit; };
    std::size_t count = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const DropPoint& current = points[i];
        const DropPoint& next = points[i + 1 == n ? 0 : i + 1];
        const bool current_in = keep(current[axis]);
        const bool next_in = keep(next[axis]);
        if (current_in) {
            out[count++] = current;
        }
        if (current_in != next_in) {
            // The crossing, computed from the same end whichever way the side runs, so that two
            // polygons that share a side cut it at the same point.
            const bool forward = current[axis] < next[axis];
            const DropPoint& from = forward ? current : next;
            const DropPoint& to = forward ? next : current;
            const double t = (limit - from[axis]) / (to[axis] - from[axis]);
            DropPoint crossing{};
            crossing[axis] = limit;
            crossing[other] = from[other] + t * (to[other] - from[other]);
            out[count++] = crossing;
        }
    }
    return count;
}

/// Clips the convex polygon of n points (n at most 8) to the band low <= coordinate <= high of
/// the axis; a side that every point keeps would return the polygon as it is, point for point,
/// and is not clipped. Returns the clipped polygon, which is points itself, scratch (which must
/// hold n + 1 points) or out (n + 2), and its number of points (below 3 for nothing).
template <std::size_t axis>
std::pair<const DropPoint*, std::size_t> clip_band(const DropPoint* points, std::size_t n,
                                                   double low, double high, DropPoint* scratch,
                                                   DropPoint* out) noexcept {
    if (n < 3) {
        return {points, 0};
    }
    bool above_low = true;
    bool below_high = true;
    for (std::size_t i = 0; i < n; ++i) {
        above_low = above_low && points[i][axis] >= low;
        below_high = below_high && points[i][axis] <= high;
    }
    const DropPoint* source = points;
    std::size_t count = n;
    if (!above_low) {
        count = clip_side<axis, true>(points, n, low, scratch);
        if (count < 3) {
            return {scratch, 0};
        }
        source = scratch;
    }
    if (!below_high) {
        return {out, clip_side<axis, false>(source, count, high, out)};
    }
    return {source, count};
}

/// clip_band with the clipped polygon written to out, which must hold n + 2 points; scratch
/// holds n + 1. Returns its number of points (below 3 for nothing).
inline std::size_t clip_to_band(const DropPoint* points, std::size_t n, int axis, double low,
                                double high, DropPoint* scratch, DropPoint* out) noexcept {
    const auto [clipped, count] = axis == 0 ? clip_band<0>(points, n, low, high, scratch, out)
                                            : clip_band<1>(points, n, low, high, scratch, out);
    if (clipped != out) {
        std::copy(clipped, clipped + count, out);
    }
    return count;
}

/// The area that the disc of the radius about (0, 0) shares with the convex polygon of n points
/// (in either direction): the sum over its sides of the signed area the disc shares with the
/// triangle of (0, 0) and the side, each a triangle, a sector of the circle or both (the method
/// of the circle's intersection with a polygon by triangles from its centre). Exact within
/// rounding; 0 for a polygon of fewer than three points or a radius that is not positive.
[[nodiscard]] double disc_polygon_overlap(double radius, const DropPoint* points,
                                          std::size_t n) noexcept;

/// The area that the convex quadrilateral shares with the output pixel of column x and row y,
/// the square from (x, y) to (x + 1, y + 1): the quadrilateral clipped to the pixel's row of
/// pixels and then to its column (I. E. Sutherland and G. W. Hodgman, "Reentrant polygon
/// clipping", Communications of the ACM 17 (1974) 32), its area by the shoelace formula.
/// Exact within rounding for any convex quadrilateral.
[[nodiscard]] double quad_cell_overlap(const DropQuad& quad, std::int64_t x, std::int64_t y);

/// Calls cell(x, y, area) for every output pixel of the columns [x0, x1) and rows [y0, y1) that
/// the quadrilateral covers by more than 0, in order of rows, then columns; each row is clipped
/// once. The areas are those of quad_cell_overlap.
template <typename Cell>
void for_each_overlap(const DropQuad& quad, std::int64_t x0, std::int64_t x1, std::int64_t y0,
                      std::int64_t y1, Cell&& cell);

/// The map from points of a frame to the reference: the inverse of the frame's transformation
/// (FrameTransform maps the reference to the frame). Without a distortion model it is the
/// inverse of the matrix, exact within rounding, so the image of a pixel is a quadrilateral with
/// straight sides. With one, the exact inverse (FrameTransform::invert) is computed on a grid of
/// the frame every grid_spacing pixels and what it adds to the inverse of the matrix is
/// interpolated bilinearly between the grid points; the matrix itself stays exact. The spline
/// changes over hundreds of pixels: for a correction of 3 pixels over a frame of 6000 x 4000
/// the interpolation is off by less than a ten-thousandth of a pixel (tests/drizzle_test.cpp
/// measures it; the error grows with the square of the spacing and the bending). Beyond its bounds
/// the model holds the value at the nearest point of the bounds, which bends the correction
/// along their edges; in the cells of the grid those edges cross, every point is inverted
/// exactly.
class FrameToReference {
  public:
    static constexpr std::size_t grid_spacing = 16;

    /// The map of a frame of width x height pixels. Throws ProcessError if the matrix cannot be
    /// inverted or the inverse of the distortion does not converge at a grid point.
    FrameToReference(const FrameTransform& transform, std::size_t width, std::size_t height,
                     const ExecutionContext& context);

    /// The point of the reference that the point (x, y) of the frame shows.
    [[nodiscard]] DropPoint operator()(double x, double y) const noexcept {
        const double w = inverse_[6] * x + inverse_[7] * y + inverse_[8];
        DropPoint point{(inverse_[0] * x + inverse_[1] * y + inverse_[2]) / w,
                        (inverse_[3] * x + inverse_[4] * y + inverse_[5]) / w};
        if (!grid_.empty()) {
            const DropPoint d = correction(x, y);
            point[0] += d[0];
            point[1] += d[1];
        }
        return point;
    }

    /// Whether the map has a distortion part.
    [[nodiscard]] bool distorted() const noexcept { return !grid_.empty(); }

  private:
    [[nodiscard]] DropPoint correction(double x, double y) const noexcept;

    std::array<double, 9> inverse_{};
    FrameTransform transform_;
    /// The correction at the grid points (gx, gy) at x = (gx - 1) * spacing, y = (gy - 1) *
    /// spacing: one point before the frame and one after it on each side.
    std::vector<DropPoint> grid_;
    std::size_t columns_ = 0;
    std::size_t rows_ = 0;
    /// Per cell of the grid (columns_ - 1 per row): 1 where an edge of the model's bounds
    /// crosses it and its points are inverted exactly.
    std::vector<std::uint8_t> exact_;
};

/// resample_frame (starbench/registration.h) without giving back the light its clamp changes:
/// the clamp and the ringing limit alone, as resample_first_pass resamples.
[[nodiscard]] Image resample_frame_plain_clamp(const Image& frame, const FrameTransform& transform,
                                               std::size_t width, std::size_t height,
                                               const ResamplingOptions& options,
                                               const ExecutionContext& context = {});

/// resample_frame_plain_clamp with Lanczos-3 and the ringing limit, for the first result of the
/// drizzle's rejection: the same source points, taps, rules for samples that are not finite,
/// clamp and ringing limit, the same correction of a distortion, and the identity copies the
/// samples. The light the clamp changes is not given back here (sampling/clamped_light.h): the
/// first result only judges the samples, and giving the light back lowers the cores of
/// undersampled stars, whose samples it then rejects as too bright (tests/drizzle_test.cpp,
/// "drizzle recovers narrower stars than registration and integration": the light of the
/// drizzled stars of 1 pixel FWHM differs from the truth's by up to 5.3 % with it, 2.0 %
/// without). Only the sines of the kernel are found otherwise: resample_frame_plain_clamp
/// evaluates sin(pi t) and sin(pi t / 3) at each of the six or more taps of an axis; here they
/// are evaluated at the first tap and follow for the others by the addition theorem,
/// sin(a + k d) = sin a cos k d + cos a sin k d, with cos k d and sin k d made once for the
/// widening of the kernel, which is the same number to the last bit (frames/
/// resampling_kernel.h), as the taps are the same samples. The weights then differ from its
/// weights by rounding alone, a few units in the last place of a double, and the results at most
/// by a unit in the last place of a float (tests/drizzle_test.cpp). transforms holds one
/// transformation for every channel or one per channel, as resample_channels takes them, each
/// channel then resampled as resample_frame_plain_clamp resamples it alone.
[[nodiscard]] Image resample_first_pass(const Image& frame,
                                        std::span<const FrameTransform> transforms,
                                        std::size_t width, std::size_t height, double ringing_limit,
                                        const ExecutionContext& context);

template <typename Cell>
void for_each_overlap(const DropQuad& quad, std::int64_t x0, std::int64_t x1, std::int64_t y0,
                      std::int64_t y1, Cell&& cell) {
    double low_x = quad[0][0];
    double high_x = quad[0][0];
    double low_y = quad[0][1];
    double high_y = quad[0][1];
    for (const DropPoint& p : quad) {
        low_x = std::min(low_x, p[0]);
        high_x = std::max(high_x, p[0]);
        low_y = std::min(low_y, p[1]);
        high_y = std::max(high_y, p[1]);
    }
    // A quadrilateral with a corner that is not finite covers nothing it could be clipped to;
    // tested, and the bounds held to a pixel beyond the columns and rows, before they are made
    // whole numbers (which leaves the pixels found as they were).
    for (const DropPoint& p : quad) {
        if (!std::isfinite(p[0]) || !std::isfinite(p[1])) {
            return;
        }
    }
    const auto whole = [](double value, std::int64_t low, std::int64_t high) {
        return static_cast<std::int64_t>(std::floor(
            std::clamp(value, static_cast<double>(low) - 1.0, static_cast<double>(high) + 1.0)));
    };
    const auto first_x = std::max(x0, whole(low_x, x0, x1));
    const auto last_x = std::min(x1, whole(high_x, x0, x1) + 1);
    const auto first_y = std::max(y0, whole(low_y, y0, y1));
    const auto last_y = std::min(y1, whole(high_y, y0, y1) + 1);
    if (first_x >= last_x || first_y >= last_y) {
        return;
    }
    // A drop inside one pixel needs no clipping.
    if (last_x - first_x == 1 && last_y - first_y == 1 && low_x >= static_cast<double>(first_x) &&
        high_x <= static_cast<double>(first_x + 1) && low_y >= static_cast<double>(first_y) &&
        high_y <= static_cast<double>(first_y + 1)) {
        const double area = quad_area(quad);
        if (area > 0.0) {
            cell(first_x, first_y, area);
        }
        return;
    }
    // Up to 4 + 2 points after the row's two sides, and 2 more after the column's.
    std::array<DropPoint, 8> row;
    std::array<DropPoint, 8> scratch;
    std::array<DropPoint, 10> piece;
    std::array<DropPoint, 10> half;
    for (std::int64_t y = first_y; y < last_y; ++y) {
        const auto [band, band_points] =
            clip_band<1>(quad.data(), quad.size(), static_cast<double>(y),
                         static_cast<double>(y + 1), scratch.data(), row.data());
        if (band_points < 3) {
            continue;
        }
        for (std::int64_t x = first_x; x < last_x; ++x) {
            const auto [cut, n] =
                clip_band<0>(band, band_points, static_cast<double>(x), static_cast<double>(x + 1),
                             half.data(), piece.data());
            if (n < 3) {
                continue;
            }
            const double area = std::abs(polygon_area(cut, n));
            if (area > 0.0) {
                cell(x, y, area);
            }
        }
    }
}

} // namespace starbench::detail
