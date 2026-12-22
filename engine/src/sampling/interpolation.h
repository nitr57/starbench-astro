// SPDX-License-Identifier: GPL-3.0-or-later

// The interpolation kernels of transformed layers (starbench/layer_transform.h, which describes
// them, their clamp against ringing and their provenance), shared with the resampling of frames
// onto a reference (starbench/registration.h): the taps of a separable kernel along one axis and
// the interpolated value of a plane at a source point. The light the clamp changes is given back
// by sampling/clamped_light.h.

#pragma once

#include <starbench/layer_transform.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <vector>

namespace starbench::detail {

/// The radius r of the kernel of an interpolation.
inline double kernel_radius(Interpolation interpolation) {
    switch (interpolation) {
    case Interpolation::nearest:
    case Interpolation::bilinear:
        return 1.0;
    case Interpolation::bicubic:
        return 2.0;
    case Interpolation::lanczos3:
        return 3.0;
    }
    return 1.0;
}

/// The kernel k(t) of an interpolation (see the top of starbench/layer_transform.h).
inline double kernel(Interpolation interpolation, double t) {
    const double a = std::abs(t);
    switch (interpolation) {
    case Interpolation::nearest:
        return a < 0.5 ? 1.0 : 0.0;
    case Interpolation::bilinear:
        return a < 1.0 ? 1.0 - a : 0.0;
    case Interpolation::bicubic:
        if (a <= 1.0) {
            return (1.5 * a - 2.5) * a * a + 1.0;
        }
        if (a < 2.0) {
            return ((-0.5 * a + 2.5) * a - 4.0) * a + 2.0;
        }
        return 0.0;
    case Interpolation::lanczos3: {
        if (a >= 3.0) {
            return 0.0;
        }
        if (a == 0.0) {
            return 1.0;
        }
        if (a == std::floor(a)) {
            // sin(pi t) is 0 at whole numbers; computed it would be a tiny number.
            return 0.0;
        }
        const double x = std::numbers::pi * a;
        return 3.0 * std::sin(x) * std::sin(x / 3.0) / (x * x);
    }
    }
    return 0.0;
}

/// The samples along one axis that make up a result, and their weights, which sum to 1.
struct Taps {
    std::vector<std::size_t> index;
    std::vector<double> weight;
};

/// The taps along an axis of size samples for the source coordinate q (the pixel at index i
/// spans i to i + 1), with the kernel weight_at(t) of the radius widened by widen.
template <typename Kernel>
inline void kernel_taps(const Kernel& weight_at, double radius, double q, double widen,
                        std::size_t size, Taps& taps) {
    taps.index.clear();
    taps.weight.clear();
    const auto last = static_cast<double>(size - 1);
    const auto clamped = [last](double i) {
        return static_cast<std::size_t>(std::clamp(i, 0.0, last));
    };
    const double position = q - 0.5;
    const double reach = radius * widen;
    const double end = std::floor(position + reach);
    double sum = 0.0;
    for (double i = std::ceil(position - reach); i <= end; i += 1.0) {
        const double weight = weight_at((i - position) / widen);
        if (weight == 0.0) {
            continue;
        }
        taps.index.push_back(clamped(i));
        taps.weight.push_back(weight);
        sum += weight;
    }
    if (taps.index.empty()) {
        // Only where rounding leaves no tap inside the reach: the nearest sample.
        taps.index.push_back(clamped(std::floor(q)));
        taps.weight.push_back(1.0);
        return;
    }
    for (double& weight : taps.weight) {
        weight /= sum;
    }
}

/// kernel_taps for an interpolation; nearest takes the one sample that contains q.
inline void axis_taps(Interpolation interpolation, double q, double widen, std::size_t size,
                      Taps& taps) {
    if (interpolation == Interpolation::nearest) {
        taps.index.assign(1, static_cast<std::size_t>(
                                 std::clamp(std::floor(q), 0.0, static_cast<double>(size - 1))));
        taps.weight.assign(1, 1.0);
        return;
    }
    kernel_taps([interpolation](double t) { return kernel(interpolation, t); },
                kernel_radius(interpolation), q, widen, size, taps);
}

/// The interpolated value of a plane of width samples per row at the taps, in double
/// precision, with the rule for special samples and, with clamp, limited to the range of the
/// samples with a non-zero weight. With track, range receives the lowest and highest of those
/// samples where the result is finite.
template <bool clamp, bool track = false>
double interpolate(const float* plane, std::size_t width, const Taps& columns, const Taps& rows,
                   double* range = nullptr) {
    double sum = 0.0;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    bool nan = false;
    bool up = false;
    bool down = false;
    for (std::size_t r = 0; r < rows.index.size(); ++r) {
        const float* row = plane + rows.index[r] * width;
        double row_sum = 0.0;
        for (std::size_t k = 0; k < columns.index.size(); ++k) {
            const float sample = row[columns.index[k]];
            if (!std::isfinite(sample)) {
                if (std::isnan(sample)) {
                    nan = true;
                } else if (sample > 0.0F) {
                    up = true;
                } else {
                    down = true;
                }
                continue;
            }
            const double value = sample;
            row_sum += columns.weight[k] * value;
            if constexpr (clamp || track) {
                lowest = std::min(lowest, value);
                highest = std::max(highest, value);
            }
        }
        sum += rows.weight[r] * row_sum;
    }
    if constexpr (track) {
        range[0] = lowest;
        range[1] = highest;
    }
    if (nan || (up && down)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (up) {
        return std::numeric_limits<double>::infinity();
    }
    if (down) {
        return -std::numeric_limits<double>::infinity();
    }
    if constexpr (clamp) {
        return std::clamp(sum, lowest, highest);
    }
    return sum;
}

/// The interpolated value of a plane at the taps where samples that are not finite count as
/// unknown rather than spreading: NaN if the sample of the pixel at (nearest_column,
/// nearest_row), the one that contains the source point, is not finite; otherwise the weighted
/// sum over the finite samples divided by the sum of their weights (normalised convolution,
/// H. Knutsson and C.-F. Westin 1993, cited in multiscale/plane_filters.h), or the nearest sample
/// if those weights sum to less than least_weight, a quarter, and with clamp limited to the range
/// of the finite samples with a non-zero weight. Where every sample is finite this is
/// interpolate<clamp> exactly. With track, range receives the lowest and highest of those finite
/// samples (infinities where the nearest sample decides alone).
template <bool clamp, bool track = false>
double interpolate_known(const float* plane, std::size_t width, const Taps& columns,
                         const Taps& rows, std::size_t nearest_column, std::size_t nearest_row,
                         double* range = nullptr, double least_weight = 0.25) {
    const float nearest = plane[nearest_row * width + nearest_column];
    if (!std::isfinite(nearest)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    double sum = 0.0;
    double weights = 0.0;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    bool missing = false;
    for (std::size_t r = 0; r < rows.index.size(); ++r) {
        const float* row = plane + rows.index[r] * width;
        double row_sum = 0.0;
        double row_weights = 0.0;
        for (std::size_t k = 0; k < columns.index.size(); ++k) {
            const float sample = row[columns.index[k]];
            if (!std::isfinite(sample)) {
                missing = true;
                continue;
            }
            const double value = sample;
            row_sum += columns.weight[k] * value;
            row_weights += columns.weight[k];
            if constexpr (clamp || track) {
                lowest = std::min(lowest, value);
                highest = std::max(highest, value);
            }
        }
        sum += rows.weight[r] * row_sum;
        weights += rows.weight[r] * row_weights;
    }
    if (missing) {
        if (!(weights >= least_weight)) {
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
    if constexpr (clamp) {
        return std::clamp(sum, lowest, highest);
    }
    return sum;
}

/// The samples that give the ringing limit its range about a source point (ResamplingOptions in
/// starbench/registration.h): columns left to right and rows top to bottom of the source,
/// inclusive.
struct RingingBox {
    std::size_t left = 0;
    std::size_t right = 0;
    std::size_t top = 0;
    std::size_t bottom = 0;
};

/// The samples nearest the source point along an axis of size samples for the ringing limit,
/// with the kernel widened by widen: max(1, floor(widen)) samples on each side of the point
/// (the two around it where the kernel is not widened by 2 or more). That is the most samples on
/// each side that lie within the widened kernel's central lobe, which reaches widen samples
/// each way, at any position of the point, so that the value of a widened kernel, an average
/// over that lobe, lies within or near their range; the two nearest alone can miss it (rows 0,
/// 1, 1, 0 reduced by four would be held to 0.7 against their mean of 0.5).
inline void ringing_span(double q, double widen, std::size_t size, std::size_t& first,
                         std::size_t& last) {
    const auto before = static_cast<std::size_t>(
        std::clamp(std::floor(q - 0.5), 0.0, static_cast<double>(size - 1)));
    const auto each_side =
        widen < 2.0 ? std::size_t{1} : static_cast<std::size_t>(std::floor(widen));
    first = before >= each_side - 1 ? before - (each_side - 1) : 0;
    last = std::min(before + each_side, size - 1);
}

/// The box of samples for the ringing limit about the source point (qx, qy) of a plane of width
/// x height samples, with the kernel widened by widen_x and widen_y (ringing_span).
inline RingingBox ringing_box(double qx, double qy, double widen_x, double widen_y,
                              std::size_t width, std::size_t height) {
    RingingBox box;
    ringing_span(qx, widen_x, width, box.left, box.right);
    ringing_span(qy, widen_y, height, box.top, box.bottom);
    return box;
}

/// The value raw of a clamped kernel, with range the lowest and highest samples it used,
/// limited by the ringing limit t below 1: with n_lo and n_hi the lowest and highest finite
/// samples of the box (ringing_box), to [n_lo - t (n_lo - s_lo), n_hi + t (s_hi - n_hi)] within
/// the range; with t = 1 (or no finite sample in the box, or a value or range that is not
/// finite) to the range alone. lower receives the lower bound the value was held to.
inline double ringing_limited(double raw, const double* range, double limit, const float* plane,
                              std::size_t width, const RingingBox& box, double& lower) {
    double value = std::clamp(raw, range[0], range[1]);
    lower = range[0];
    if (!(limit < 1.0)) {
        return value;
    }
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (std::size_t y = box.top; y <= box.bottom; ++y) {
        const float* row = plane + y * width;
        for (std::size_t x = box.left; x <= box.right; ++x) {
            const float sample = row[x];
            if (std::isfinite(sample)) {
                low = std::min(low, static_cast<double>(sample));
                high = std::max(high, static_cast<double>(sample));
            }
        }
    }
    if (std::isfinite(value) && low <= high && std::isfinite(range[0]) && std::isfinite(range[1])) {
        const double limited_lower = low - limit * (low - std::min(range[0], low));
        const double upper = high + limit * (std::max(range[1], high) - high);
        value = std::clamp(value, limited_lower, upper);
        lower = std::max(lower, limited_lower);
    }
    return value;
}

} // namespace starbench::detail
