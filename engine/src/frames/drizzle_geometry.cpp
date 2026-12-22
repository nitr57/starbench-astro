// SPDX-License-Identifier: GPL-3.0-or-later

// The geometry of the drizzle integration (frames/drizzle_geometry.h). The drop of a pixel is the
// image of the pixel's square, shrunk about its centre, on the output grid; the method is that of
// A. S. Fruchter and R. N. Hook, "Drizzle: A Method for the Linear Reconstruction of Undersampled
// Images", Publications of the Astronomical Society of the Pacific 114 (2002) 144, with the area
// of the overlap computed by clipping (Sutherland and Hodgman 1974) rather than by the sums of
// signed areas under the sides that the paper's implementation uses.

#include "frames/drizzle_geometry.h"

#include "frames/resampling_kernel.h"
#include "process/parallel.h"
#include "sampling/interpolation.h"

#include <starbench/process.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>

namespace starbench::detail {

namespace {

/// u[0] v[1] - u[1] v[0] within two units in the last place (W. Kahan's difference of products
/// with a fused multiply-add): its sign and its size where u and v nearly lie on one line, and
/// exactly 0 where they do.
double exact_cross(const DropPoint& u, const DropPoint& v) noexcept {
    const double w = u[1] * v[0];
    const double error = std::fma(-u[1], v[0], w);
    return std::fma(u[0], v[1], -w) + error;
}

/// The signed area that the disc of radius r about (0, 0) shares with the triangle of (0, 0), a
/// and b: positive where the triangle runs clockwise on the screen, as polygon_area counts it.
/// The chord's ends are found from the foot of the perpendicular from the centre to the side and
/// the half chord sqrt((r - h)(r + h)) at its distance h, not as roots of a quadratic in the
/// side's parameter: those lose the chord to cancellation where the radius is small beside the
/// side, and a side through the centre (h = 0, a triangle without area) counts nothing.
double disc_triangle_overlap(double r, const DropPoint& a, const DropPoint& b) noexcept {
    const auto cross = [](const DropPoint& u, const DropPoint& v) {
        return u[0] * v[1] - v[0] * u[1];
    };
    // The sector of the circle between the directions of u and v.
    const auto sector = [&](const DropPoint& u, const DropPoint& v) {
        return 0.5 * r * r * std::atan2(cross(u, v), u[0] * v[0] + u[1] * v[1]);
    };
    const double twice_area = exact_cross(a, b);
    if (twice_area == 0.0) {
        // The centre, a and b lie on one line (or a and b are one point).
        return 0.0;
    }
    const double r2 = r * r;
    const double aa = a[0] * a[0] + a[1] * a[1];
    const double bb = b[0] * b[0] + b[1] * b[1];
    if (aa <= r2 && bb <= r2) {
        return 0.5 * twice_area;
    }
    const DropPoint d{b[0] - a[0], b[1] - a[1]};
    const double length = std::hypot(d[0], d[1]);
    if (!(length > 0.0) || !std::isfinite(length)) {
        return 0.0;
    }
    // The distance of the side's line from the centre; a line that does not cut the circle, or
    // touches it, leaves the sector.
    const double distance = std::abs(twice_area) / length;
    if (!(distance < r)) {
        return sector(a, b);
    }
    const double half_chord = std::sqrt((r - distance) * (r + distance));
    const DropPoint along{d[0] / length, d[1] / length};
    // The foot of the perpendicular, at distance from the centre on the side's normal.
    const double signed_distance = twice_area / length;
    const DropPoint foot{signed_distance * along[1], -signed_distance * along[0]};
    // Which ends of the chord the side reaches follows from which of its ends lie outside; where
    // both do, the side holds the whole chord if it holds its middle, the foot, else none of it.
    // (A test of the chord's ends against the side's ends in units of its length would lose a
    // chord far shorter than the side.)
    const bool before = aa > r2;
    const bool after = bb > r2;
    if (before && after) {
        const double at = -(a[0] * along[0] + a[1] * along[1]);
        if (!(at > 0.0 && at < length)) {
            return sector(a, b);
        }
    }
    // Outside the circle before p (none where a lies inside), the triangle from p to q inside
    // it, outside again after q.
    const DropPoint p =
        before ? DropPoint{foot[0] - half_chord * along[0], foot[1] - half_chord * along[1]} : a;
    const DropPoint q =
        after ? DropPoint{foot[0] + half_chord * along[0], foot[1] + half_chord * along[1]} : b;
    return (before ? sector(a, p) : 0.0) + 0.5 * cross(p, q) + (after ? sector(q, b) : 0.0);
}

} // namespace

double disc_polygon_overlap(double radius, const DropPoint* points, std::size_t n) noexcept {
    if (n < 3 || !(radius > 0.0)) {
        return 0.0;
    }
    double twice = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        twice += disc_triangle_overlap(radius, points[i], points[i + 1 == n ? 0 : i + 1]);
    }
    return std::abs(twice);
}

double quad_cell_overlap(const DropQuad& quad, std::int64_t x, std::int64_t y) {
    double area = 0.0;
    for_each_overlap(quad, x, x + 1, y, y + 1,
                     [&](std::int64_t, std::int64_t, double piece) { area += piece; });
    return area;
}

namespace {

/// The spacing in reference pixels of the grid on which resample_frame evaluates a distortion.
constexpr std::size_t distortion_step = 16;
/// Rows of the result per block of the resampling's parallel loop.
constexpr std::size_t resampling_rows_per_block = 4;

/// The most taps along an axis that the kernel takes here: those of a widening up to 2.5. A wider
/// kernel takes axis_taps (sampling/interpolation.h).
constexpr std::size_t most_taps = 16;

/// cos k d, sin k d, cos k d / 3 and sin k d / 3 for d = pi / widen and k = 0, 1, ...: the
/// steps of the angles of the Lanczos-3 kernel from one tap to the next, by the addition theorem
/// too (a few units in the last place after the steps of a kernel).
struct TapAngles {
    double widen = 0.0;
    std::array<double, most_taps> cos_step{};
    std::array<double, most_taps> sin_step{};
    std::array<double, most_taps> cos_third{};
    std::array<double, most_taps> sin_third{};

    void prepare(double for_widen) {
        if (for_widen == widen) {
            return;
        }
        widen = for_widen;
        const double d = std::numbers::pi / widen;
        const double cos_d = std::cos(d);
        const double sin_d = std::sin(d);
        const double cos_d3 = std::cos(d / 3.0);
        const double sin_d3 = std::sin(d / 3.0);
        cos_step[0] = 1.0;
        sin_step[0] = 0.0;
        cos_third[0] = 1.0;
        sin_third[0] = 0.0;
        for (std::size_t k = 1; k < most_taps; ++k) {
            cos_step[k] = cos_step[k - 1] * cos_d - sin_step[k - 1] * sin_d;
            sin_step[k] = sin_step[k - 1] * cos_d + cos_step[k - 1] * sin_d;
            cos_third[k] = cos_third[k - 1] * cos_d3 - sin_third[k - 1] * sin_d3;
            sin_third[k] = sin_third[k - 1] * cos_d3 + cos_third[k - 1] * sin_d3;
        }
    }
};

/// The taps of an axis (as Taps), and whether they are consecutive samples from the first.
struct AxisTaps {
    std::size_t count = 0;
    bool consecutive = false;
    std::array<std::size_t, most_taps> index{};
    std::array<double, most_taps> weight{};
};

/// detail::axis_taps for Lanczos-3, with the sines of the kernel from those at the first tap.
/// False if the kernel needs more than most_taps.
bool lanczos3_taps(double q, double widen, std::size_t size, TapAngles& angles, AxisTaps& taps) {
    const auto last = static_cast<double>(size - 1);
    const auto clamped = [last](double i) {
        return static_cast<std::size_t>(std::clamp(i, 0.0, last));
    };
    const double position = q - 0.5;
    const double reach = 3.0 * widen;
    const double end = std::floor(position + reach);
    const double start = std::ceil(position - reach);
    taps.count = 0;
    if (!(end >= start)) {
        taps.index[0] = clamped(std::floor(q));
        taps.weight[0] = 1.0;
        taps.count = 1;
        taps.consecutive = true;
        return true;
    }
    if (end - start >= static_cast<double>(most_taps)) {
        return false;
    }
    angles.prepare(widen);
    // The angle pi t / 3 at the first tap, its sine and cosine, and those of pi t by the formulas
    // of the triple angle.
    const bool unwidened = widen == 1.0;
    const double third_first =
        std::numbers::pi / 3.0 * (unwidened ? start - position : (start - position) / widen);
    const double sin_first_third = std::sin(third_first);
    const double cos_first_third = std::cos(third_first);
    const double sin_first = sin_first_third * (3.0 - 4.0 * sin_first_third * sin_first_third);
    const double cos_first = cos_first_third * (4.0 * cos_first_third * cos_first_third - 3.0);
    // Without widening every tap lies a whole number from the source point or none does.
    const bool whole = unwidened && position == std::floor(position);
    constexpr double scale = 3.0 / (std::numbers::pi * std::numbers::pi);
    // The distance from the source point within which a weight is computed at its tap: beyond
    // it the rounding of the sines carried from the first tap, some 1e-16, is below 1e-14 of
    // the weight.
    constexpr double direct_within = 1.0 / 16.0;
    double sum = 0.0;
    std::size_t k = 0;
    for (double i = start; i <= end; i += 1.0, ++k) {
        const double t = unwidened ? i - position : (i - position) / widen;
        const double a = std::abs(t);
        double weight = 0.0;
        if (a >= 3.0) {
            weight = 0.0;
        } else if (a == 0.0) {
            weight = 1.0;
        } else if (whole || a == std::floor(a)) {
            // As the kernel of sampling/interpolation.h: 0 at a whole distance, also where only
            // the rounding of the distance made it whole.
            weight = 0.0;
        } else if (a < direct_within) {
            // Next to the source point the sines from the first tap's would carry its rounding
            // into a quotient of two tiny numbers: computed at the tap itself, as the kernel
            // of sampling/interpolation.h does.
            const double x = std::numbers::pi * a;
            weight = 3.0 * std::sin(x) * std::sin(x / 3.0) / (x * x);
        } else {
            // sin(pi t) sin(pi t / 3) is even in t, so the signed angles serve.
            const double sine = sin_first * angles.cos_step[k] + cos_first * angles.sin_step[k];
            const double third =
                sin_first_third * angles.cos_third[k] + cos_first_third * angles.sin_third[k];
            weight = scale * sine * third / (t * t);
            if (weight == 0.0) {
                // A rounding beside a whole distance the carried sines can cancel. The kernel's
                // is a tiny number there, and the sample counts for the range as resample_frame's.
                weight = resampling_lanczos3(t);
            }
        }
        if (weight == 0.0) {
            continue;
        }
        taps.index[taps.count] = clamped(i);
        taps.weight[taps.count] = weight;
        ++taps.count;
        sum += weight;
    }
    if (taps.count == 0) {
        taps.index[0] = clamped(std::floor(q));
        taps.weight[0] = 1.0;
        taps.count = 1;
        taps.consecutive = true;
        return true;
    }
    const double reciprocal = 1.0 / sum;
    taps.consecutive = true;
    for (std::size_t n = 0; n < taps.count; ++n) {
        taps.weight[n] *= reciprocal;
        taps.consecutive = taps.consecutive && taps.index[n] == taps.index[0] + n;
    }
    return true;
}

/// The taps of the ordinary kernel along an axis.
constexpr std::size_t six = 6;

/// lanczos3_taps where its kernel is the ordinary one: six taps, all inside the axis (none
/// clamped), none at a whole distance from the source point and none within direct_within of it,
/// so that every weight comes from the sines carried from the first tap. The same operations on
/// the same numbers in the same order, so the same taps bit for bit; without lanczos3_taps' tests
/// of each tap and with the six weights side by side. False (taps undefined) where the kernel is
/// not that one, or a weight is 0: then lanczos3_taps decides.
bool lanczos3_six(double q, double widen, std::size_t size, TapAngles& angles, AxisTaps& taps) {
    const double position = q - 0.5;
    const double reach = 3.0 * widen;
    // A finite position within the frame and a reach no wider than the frame (a wider one
    // reaches beyond it, and near the horizon of a projective transformation the widening grows
    // without bound): floor_of and ceil_of serve.
    if (!(reach <= static_cast<double>(size))) {
        return false;
    }
    const double end = floor_of(position + reach);
    const double start = ceil_of(position - reach);
    if (!(end - start == static_cast<double>(six - 1) && start >= 0.0 &&
          end <= static_cast<double>(size - 1))) {
        return false;
    }
    angles.prepare(widen);
    const bool unwidened = widen == 1.0;
    constexpr double direct_within = 1.0 / 16.0;
    std::array<double, six> t{};
    bool ordinary = true;
    for (std::size_t k = 0; k < six; ++k) {
        const double i = start + static_cast<double>(k);
        t[k] = unwidened ? i - position : (i - position) / widen;
        const double a = std::abs(t[k]);
        // Not 0 or a whole distance (the distances lie below 3 here), nor next to the source
        // point; a whole position makes every distance whole.
        ordinary = ordinary && a < 3.0 && a >= direct_within && a != 1.0 && a != 2.0;
    }
    if (!ordinary) {
        return false;
    }
    const double third_first =
        std::numbers::pi / 3.0 * (unwidened ? start - position : (start - position) / widen);
    const double sin_first_third = std::sin(third_first);
    const double cos_first_third = std::cos(third_first);
    const double sin_first = sin_first_third * (3.0 - 4.0 * sin_first_third * sin_first_third);
    const double cos_first = cos_first_third * (4.0 * cos_first_third * cos_first_third - 3.0);
    constexpr double scale = 3.0 / (std::numbers::pi * std::numbers::pi);
    std::array<double, six> weight{};
    for (std::size_t k = 0; k < six; ++k) {
        const double sine = sin_first * angles.cos_step[k] + cos_first * angles.sin_step[k];
        const double third =
            sin_first_third * angles.cos_third[k] + cos_first_third * angles.sin_third[k];
        weight[k] = scale * sine * third / (t[k] * t[k]);
    }
    double sum = 0.0;
    for (std::size_t k = 0; k < six; ++k) {
        if (weight[k] == 0.0) {
            return false;
        }
        sum += weight[k];
    }
    const double reciprocal = 1.0 / sum;
    const auto first = static_cast<std::size_t>(start);
    for (std::size_t k = 0; k < six; ++k) {
        taps.index[k] = first + k;
        taps.weight[k] = weight[k] * reciprocal;
    }
    taps.count = six;
    taps.consecutive = true;
    return true;
}

/// interpolate_taps<true> where both axes have the six consecutive taps of lanczos3_six: the same
/// sums in the same order, without the sums of the weights, which only samples that are not
/// finite need. False where a sample is not finite (then interpolate_taps decides).
bool interpolate_six(const float* plane, std::size_t width, const AxisTaps& columns,
                     const AxisTaps& rows, double* range, double& value) {
    double sum = 0.0;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    bool finite = true;
    const float* corner = plane + rows.index[0] * width + columns.index[0];
    for (std::size_t r = 0; r < six; ++r) {
        const float* row = corner + r * width;
        double row_sum = 0.0;
        for (std::size_t k = 0; k < six; ++k) {
            finite = finite & std::isfinite(row[k]);
            const double sample = row[k];
            row_sum += columns.weight[k] * sample;
            lowest = std::min(lowest, sample);
            highest = std::max(highest, sample);
        }
        sum += rows.weight[r] * row_sum;
    }
    if (!finite) {
        return false;
    }
    range[0] = lowest;
    range[1] = highest;
    value = std::clamp(sum, lowest, highest);
    return true;
}

/// interpolate_known<true, track> (sampling/interpolation.h) at the taps of AxisTaps, the same
/// sums in the same order.
template <bool track>
double interpolate_taps(const float* plane, std::size_t width, const AxisTaps& columns,
                        const AxisTaps& rows, std::size_t nearest_column, std::size_t nearest_row,
                        double* range) {
    const float nearest = plane[nearest_row * width + nearest_column];
    if (!std::isfinite(nearest)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    double sum = 0.0;
    double weights = 0.0;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    bool missing = false;
    for (std::size_t r = 0; r < rows.count; ++r) {
        const float* row = plane + rows.index[r] * width;
        double row_sum = 0.0;
        double row_weights = 0.0;
        const auto add = [&](float sample, double weight) {
            if (!std::isfinite(sample)) {
                missing = true;
                return;
            }
            const double value = sample;
            row_sum += weight * value;
            row_weights += weight;
            lowest = std::min(lowest, value);
            highest = std::max(highest, value);
        };
        if (columns.consecutive) {
            const float* samples = row + columns.index[0];
            for (std::size_t k = 0; k < columns.count; ++k) {
                add(samples[k], columns.weight[k]);
            }
        } else {
            for (std::size_t k = 0; k < columns.count; ++k) {
                add(row[columns.index[k]], columns.weight[k]);
            }
        }
        sum += rows.weight[r] * row_sum;
        weights += rows.weight[r] * row_weights;
    }
    if (missing) {
        if (!(weights >= least_known_weight)) {
            if constexpr (track) {
                range[0] = -std::numeric_limits<double>::infinity();
                range[1] = std::numeric_limits<double>::infinity();
            }
            return static_cast<double>(nearest);
        }
        sum /= weights;
    }
    if constexpr (track) {
        range[0] = lowest;
        range[1] = highest;
    }
    return std::clamp(sum, lowest, highest);
}

/// The channels [first, first + count) of resample_first_pass, all with one transformation.
void resample_planes(const Image& frame, std::size_t first, std::size_t count,
                     const FrameTransform& transform, Image& result, double limit,
                     const ExecutionContext& context) {
    const std::size_t width = result.width();
    const std::size_t height = result.height();
    const std::size_t frame_width = frame.width();
    const std::size_t frame_height = frame.height();
    if ((transform.matrix == FrameTransform::identity().matrix && !transform.distortion &&
         frame_width == width && frame_height == height) ||
        frame_width == 0 || frame_height == 0) {
        for (std::size_t c = first; c < first + count; ++c) {
            const auto out = result.plane(c);
            if (frame_width == 0 || frame_height == 0) {
                std::fill(out.begin(), out.end(), std::numeric_limits<float>::quiet_NaN());
            } else {
                const auto source = frame.plane(c);
                std::copy(source.begin(), source.end(), out.begin());
            }
        }
        return;
    }
    const auto& m = transform.matrix;
    const bool perspective = m[6] != 0.0 || m[7] != 0.0;
    // As resample_frame's, to the last bit: with it the same samples enter the kernel.
    const double affine_widen_x = resampling_widening(m[0], m[1]);
    const double affine_widen_y = resampling_widening(m[3], m[4]);
    const auto width_d = static_cast<double>(frame_width);
    const auto height_d = static_cast<double>(frame_height);
    const bool limited = limit < 1.0;
    const std::size_t grid_columns = width / distortion_step + 2;
    const std::size_t grid_rows = height / distortion_step + 2;
    std::vector<std::array<double, 2>> grid;
    if (transform.distortion) {
        grid.resize(grid_columns * grid_rows);
        parallel_for(grid_rows, 1, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t r = begin; r < end; ++r) {
                for (std::size_t c = 0; c < grid_columns; ++c) {
                    grid[r * grid_columns + c] = transform.distortion->displacement(
                        static_cast<double>(c * distortion_step),
                        static_cast<double>(r * distortion_step));
                }
            }
        });
    }
    const auto correction = [&](double px, double py) {
        const double gx = px / static_cast<double>(distortion_step);
        const double gy = py / static_cast<double>(distortion_step);
        const auto c = std::min(static_cast<std::size_t>(gx), grid_columns - 2);
        const auto r = std::min(static_cast<std::size_t>(gy), grid_rows - 2);
        const double fx = gx - static_cast<double>(c);
        const double fy = gy - static_cast<double>(r);
        const auto& a = grid[r * grid_columns + c];
        const auto& b = grid[r * grid_columns + c + 1];
        const auto& d = grid[(r + 1) * grid_columns + c];
        const auto& e = grid[(r + 1) * grid_columns + c + 1];
        std::array<double, 2> value{};
        for (std::size_t k = 0; k < 2; ++k) {
            value[k] =
                (1.0 - fy) * ((1.0 - fx) * a[k] + fx * b[k]) + fy * ((1.0 - fx) * d[k] + fx * e[k]);
        }
        return value;
    };
    parallel_for(
        height, resampling_rows_per_block, context, [&](std::size_t begin, std::size_t end) {
            AxisTaps columns;
            AxisTaps rows;
            Taps wide_columns;
            Taps wide_rows;
            TapAngles column_angles;
            TapAngles row_angles;
            std::vector<float*> out(first + count);
            for (std::size_t c = first; c < first + count; ++c) {
                out[c] = result.plane(c).data();
            }
            for (std::size_t j = begin; j < end; ++j) {
                for (std::size_t i = 0; i < width; ++i) {
                    const std::size_t pixel = j * width + i;
                    const double px = static_cast<double>(i) + 0.5;
                    const double py = static_cast<double>(j) + 0.5;
                    const double w = m[6] * px + m[7] * py + m[8];
                    const double matrix_x = (m[0] * px + m[1] * py + m[2]) / w;
                    const double matrix_y = (m[3] * px + m[4] * py + m[5]) / w;
                    double qx = matrix_x;
                    double qy = matrix_y;
                    if (!grid.empty()) {
                        const auto d = correction(px, py);
                        qx += d[0];
                        qy += d[1];
                    }
                    if (!(qx >= 0.0 && qx < width_d && qy >= 0.0 && qy < height_d && w > 0.0)) {
                        for (std::size_t c = first; c < first + count; ++c) {
                            out[c][pixel] = std::numeric_limits<float>::quiet_NaN();
                        }
                        continue;
                    }
                    double widen_x = affine_widen_x;
                    double widen_y = affine_widen_y;
                    if (perspective) {
                        // Only the matrix widens the kernel, before the distortion shifts it.
                        widen_x = resampling_widening((m[0] - matrix_x * m[6]) / w,
                                                      (m[1] - matrix_x * m[7]) / w);
                        widen_y = resampling_widening((m[3] - matrix_y * m[6]) / w,
                                                      (m[4] - matrix_y * m[7]) / w);
                    }
                    // The ordinary kernel along both axes (lanczos3_six), or lanczos3_taps'; a
                    // kernel wider than most_taps takes axis_taps'.
                    const bool six_columns =
                        lanczos3_six(qx, widen_x, frame_width, column_angles, columns);
                    const bool six_rows = lanczos3_six(qy, widen_y, frame_height, row_angles, rows);
                    const bool narrow =
                        (six_columns ||
                         lanczos3_taps(qx, widen_x, frame_width, column_angles, columns)) &&
                        (six_rows || lanczos3_taps(qy, widen_y, frame_height, row_angles, rows));
                    const bool ordinary = six_columns && six_rows;
                    if (!narrow) {
                        axis_taps(Interpolation::lanczos3, qx, widen_x, frame_width, wide_columns);
                        axis_taps(Interpolation::lanczos3, qy, widen_y, frame_height, wide_rows);
                    }
                    const auto nearest_column = static_cast<std::size_t>(qx);
                    const auto nearest_row = static_cast<std::size_t>(qy);
                    // The ordinary kernel's source point lies between its third and fourth taps,
                    // more than direct_within from each: those are ringing_box's samples.
                    const RingingBox box =
                        !limited ? RingingBox{}
                        : ordinary
                            ? RingingBox{columns.index[2], columns.index[3], rows.index[2],
                                         rows.index[3]}
                            : ringing_box(qx, qy, widen_x, widen_y, frame_width, frame_height);
                    for (std::size_t c = first; c < first + count; ++c) {
                        const float* source = frame.plane(c).data();
                        double value = 0.0;
                        if (limited) {
                            std::array<double, 2> range{};
                            if (!ordinary || !interpolate_six(source, frame_width, columns, rows,
                                                              range.data(), value)) {
                                value = narrow
                                            ? interpolate_taps<true>(source, frame_width, columns,
                                                                     rows, nearest_column,
                                                                     nearest_row, range.data())
                                            : interpolate_known<true, true>(
                                                  source, frame_width, wide_columns, wide_rows,
                                                  nearest_column, nearest_row, range.data(),
                                                  least_known_weight);
                            }
                            // The kernel's value is clamped already; the limit as
                            // resample_frame's (sampling/interpolation.h).
                            double lower = 0.0;
                            value = ringing_limited(value, range.data(), limit, source, frame_width,
                                                    box, lower);
                        } else {
                            std::array<double, 2> range{};
                            if (!ordinary || !interpolate_six(source, frame_width, columns, rows,
                                                              range.data(), value)) {
                                value = narrow
                                            ? interpolate_taps<false>(source, frame_width, columns,
                                                                      rows, nearest_column,
                                                                      nearest_row, nullptr)
                                            : interpolate_known<true>(source, frame_width,
                                                                      wide_columns, wide_rows,
                                                                      nearest_column, nearest_row,
                                                                      nullptr, least_known_weight);
                            }
                        }
                        out[c][pixel] = static_cast<float>(value);
                    }
                }
            }
        });
}

} // namespace

Image resample_first_pass(const Image& frame, std::span<const FrameTransform> transforms,
                          std::size_t width, std::size_t height, double ringing_limit,
                          const ExecutionContext& context) {
    const std::size_t channels = frame.channels();
    if (transforms.size() != 1 && transforms.size() != channels) {
        throw ParameterError("transforms", "one transformation, or one per channel, is needed");
    }
    if (!(ringing_limit >= 0.0 && ringing_limit <= 1.0)) {
        throw ParameterError("ringing_limit", "the ringing limit is outside 0 to 1");
    }
    for (const FrameTransform& transform : transforms) {
        for (const double value : transform.matrix) {
            if (!std::isfinite(value)) {
                throw ProcessError("the transformation of the frame is not finite");
            }
        }
    }
    Image result = Image::uninitialized(width, height, channels);
    result.metadata() = frame.metadata();
    if (transforms.size() == 1) {
        resample_planes(frame, 0, channels, transforms[0], result, ringing_limit, context);
        return result;
    }
    for (std::size_t c = 0; c < channels; ++c) {
        resample_planes(frame, c, 1, transforms[c], result, ringing_limit,
                        context.part(static_cast<double>(c) / static_cast<double>(channels),
                                     static_cast<double>(c + 1) / static_cast<double>(channels)));
    }
    return result;
}

FrameToReference::FrameToReference(const FrameTransform& transform, std::size_t width,
                                   std::size_t height, const ExecutionContext& context) {
    const auto& m = transform.matrix;
    // The inverse of the matrix by its adjugate; its scale does not matter for a projective map.
    inverse_ = {m[4] * m[8] - m[5] * m[7], m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4],
                m[5] * m[6] - m[3] * m[8], m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5],
                m[3] * m[7] - m[4] * m[6], m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3]};
    const double determinant = m[0] * inverse_[0] + m[1] * inverse_[3] + m[2] * inverse_[6];
    if (!std::isfinite(determinant) || determinant == 0.0) {
        throw ProcessError("the transformation's matrix cannot be inverted");
    }
    if (!transform.distortion) {
        return;
    }
    transform_ = transform;
    const auto& bounds = transform.distortion->bounds;
    const auto spacing = static_cast<double>(grid_spacing);
    columns_ = (width + grid_spacing - 1) / grid_spacing + 3;
    rows_ = (height + grid_spacing - 1) / grid_spacing + 3;
    grid_.resize(columns_ * rows_);
    std::vector<std::uint8_t> failed(rows_, 0);
    // Where each grid point lies against the bounds: 3 x (below, inside, above) for y plus the
    // same for x.
    std::vector<std::uint8_t> side(columns_ * rows_, 0);
    parallel_for(rows_, 1, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t gy = begin; gy < end; ++gy) {
            const double y = (static_cast<double>(gy) - 1.0) * spacing;
            for (std::size_t gx = 0; gx < columns_; ++gx) {
                const double x = (static_cast<double>(gx) - 1.0) * spacing;
                const auto exact = transform.invert(x, y);
                if (!exact) {
                    failed[gy] = 1;
                    continue;
                }
                const double w = inverse_[6] * x + inverse_[7] * y + inverse_[8];
                const double px = (inverse_[0] * x + inverse_[1] * y + inverse_[2]) / w;
                const double py = (inverse_[3] * x + inverse_[4] * y + inverse_[5]) / w;
                grid_[gy * columns_ + gx] = {(*exact)[0] - px, (*exact)[1] - py};
                const auto where = [](double value, double low, double high) {
                    return value < low ? 0 : (value > high ? 2 : 1);
                };
                side[gy * columns_ + gx] =
                    static_cast<std::uint8_t>(3 * where((*exact)[1], bounds[1], bounds[3]) +
                                              where((*exact)[0], bounds[0], bounds[2]));
            }
        }
    });
    if (std::find(failed.begin(), failed.end(), 1) != failed.end()) {
        throw ProcessError("the inverse of the transformation's distortion model does not "
                           "converge everywhere on the frame");
    }
    exact_.assign((columns_ - 1) * (rows_ - 1), 0);
    for (std::size_t gy = 0; gy + 1 < rows_; ++gy) {
        for (std::size_t gx = 0; gx + 1 < columns_; ++gx) {
            const std::uint8_t first = side[gy * columns_ + gx];
            exact_[gy * (columns_ - 1) + gx] = static_cast<std::uint8_t>(
                side[gy * columns_ + gx + 1] != first || side[(gy + 1) * columns_ + gx] != first ||
                side[(gy + 1) * columns_ + gx + 1] != first);
        }
    }
}

DropPoint FrameToReference::correction(double x, double y) const noexcept {
    const auto spacing = static_cast<double>(grid_spacing);
    const double fx = x / spacing + 1.0;
    const double fy = y / spacing + 1.0;
    const auto ix = static_cast<std::size_t>(
        std::clamp(std::floor(fx), 0.0, static_cast<double>(columns_ - 2)));
    const auto iy =
        static_cast<std::size_t>(std::clamp(std::floor(fy), 0.0, static_cast<double>(rows_ - 2)));
    if (exact_[iy * (columns_ - 1) + ix] != 0) {
        if (const auto exact = transform_.invert(x, y)) {
            const double w = inverse_[6] * x + inverse_[7] * y + inverse_[8];
            return {(*exact)[0] - (inverse_[0] * x + inverse_[1] * y + inverse_[2]) / w,
                    (*exact)[1] - (inverse_[3] * x + inverse_[4] * y + inverse_[5]) / w};
        }
    }
    const double tx = std::clamp(fx - static_cast<double>(ix), 0.0, 1.0);
    const double ty = std::clamp(fy - static_cast<double>(iy), 0.0, 1.0);
    const DropPoint& a = grid_[iy * columns_ + ix];
    const DropPoint& b = grid_[iy * columns_ + ix + 1];
    const DropPoint& c = grid_[(iy + 1) * columns_ + ix];
    const DropPoint& d = grid_[(iy + 1) * columns_ + ix + 1];
    DropPoint result{};
    for (std::size_t k = 0; k < 2; ++k) {
        const double top = a[k] + tx * (b[k] - a[k]);
        const double bottom = c[k] + tx * (d[k] - c[k]);
        result[k] = top + ty * (bottom - top);
    }
    return result;
}

} // namespace starbench::detail
