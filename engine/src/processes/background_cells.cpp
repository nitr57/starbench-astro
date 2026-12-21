// SPDX-License-Identifier: GPL-3.0-or-later

// The cell measurement of Gradient Removal (processes/background_cells.h); the method and its
// sources are described at the top of processes/gradient_removal.cpp, step 1.

#include "processes/background_cells.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace starbench::detail {

namespace {

/// The clipping within a cell stops when its level moves by at most this fraction of the noise
/// width from one round to the next: far below the uncertainty of the level, and it saves the
/// rounds in which the edges of a clipped noise distribution shrink by single samples.
constexpr double settled_fraction = 0.001;

/// Splits extent pixels into count parts of nearly equal size (count between 1 and extent).
std::vector<std::size_t> edges(std::size_t extent, std::size_t count) {
    std::vector<std::size_t> result(count + 1);
    for (std::size_t i = 0; i <= count; ++i) {
        result[i] = i * extent / count;
    }
    return result;
}

/// Cells along a side of the given extent, when the longer side gets cells_across cells: as
/// close to square cells as possible, at least 1 and at most one per pixel.
std::size_t cells_along(std::size_t extent, std::size_t longer, std::size_t cells_across) {
    const auto exact = static_cast<double>(cells_across) * static_cast<double>(extent) /
                       static_cast<double>(longer);
    const auto rounded = static_cast<std::size_t>(std::llround(exact));
    return std::clamp<std::size_t>(rounded, 1, extent);
}

/// The median of values (reordered), exactly: the middle value, or the mean of the two middle
/// values for an even count. values must not be empty.
double median_of(std::vector<double>& values) {
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (n % 2 == 1) {
        return upper;
    }
    const double lower = *std::max_element(values.begin(), middle);
    return (lower + upper) * 0.5;
}

} // namespace

CellGrid cell_grid(std::size_t width, std::size_t height, std::size_t cells_across) {
    const std::size_t longer = std::max(width, height);
    return CellGrid{
        .x_edges = edges(width, cells_along(width, longer, cells_across)),
        .y_edges = edges(height, cells_along(height, longer, cells_across)),
    };
}

double clipped_cell_level(std::vector<double>& values, std::vector<double>& scratch,
                          std::size_t pixels, double tolerance) {
    return clipped_cell_measure(values, scratch, pixels, tolerance).level;
}

CellMeasure clipped_cell_measure(std::vector<double>& values, std::vector<double>& scratch,
                                 std::size_t pixels, double tolerance) {
    constexpr double nothing = std::numeric_limits<double>::quiet_NaN();
    double level = nothing;
    double last_noise = nothing;
    // Whether the last round left samples out after measuring its noise width.
    bool clipped_last = false;
    for (int round = 0; round < cell_clipping_rounds && !values.empty(); ++round) {
        scratch = values;
        const double median = median_of(scratch);
        for (std::size_t i = 0; i < values.size(); ++i) {
            scratch[i] = std::abs(values[i] - median);
        }
        const double mad = median_of(scratch);
        const double noise = mad_to_standard_deviation * mad;
        last_noise = noise;
        clipped_last = false;
        const bool settled = round > 0 && std::abs(median - level) <= settled_fraction * noise;
        level = median;
        if (settled) {
            break;
        }
        const double width = tolerance * noise;
        const auto kept = std::remove_if(values.begin(), values.end(), [&](double value) {
            return !(std::abs(value - median) <= width);
        });
        if (kept == values.end()) {
            break;
        }
        values.erase(kept, values.end());
        clipped_last = true;
    }
    if (clipped_last && !values.empty()) {
        // The rounds ran out after a round left samples out: the noise width of those that are
        // left (the level stays the median the last round measured).
        scratch = values;
        const double median = median_of(scratch);
        for (std::size_t i = 0; i < values.size(); ++i) {
            scratch[i] = std::abs(values[i] - median);
        }
        last_noise = mad_to_standard_deviation * median_of(scratch);
    }
    if (values.empty() || 2 * values.size() < pixels) {
        return CellMeasure{.level = nothing, .noise = nothing, .samples = values.size()};
    }
    return CellMeasure{.level = level, .noise = last_noise, .samples = values.size()};
}

double model_depth(std::vector<double>& all, std::vector<double>& used) {
    if (all.empty() || used.empty()) {
        return 0.0;
    }
    const auto rank = static_cast<std::ptrdiff_t>(0.05 * static_cast<double>(all.size() - 1));
    std::nth_element(all.begin(), all.begin() + rank, all.end());
    const double low = all[static_cast<std::size_t>(rank)];
    return median_of(used) - low;
}

} // namespace starbench::detail
