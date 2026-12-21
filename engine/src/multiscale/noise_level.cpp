// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/noise_level.h"

#include "multiscale/neighbour_noise.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace starbench::detail {

namespace {

/// Samples per block of the loops over whole planes; the blocks of the sorting into bins.
constexpr std::size_t samples_per_block = 1 << 16;

/// Width of the clipping of the noise of a bin, in noise widths.
constexpr double clip_widths = 3.0;

/// Edges of the bins: noise_level_bins + 1 quantiles.
using Edges = std::array<double, noise_level_bins + 1>;

/// The bin of a level: from its lower edge up to, not including, its upper edge; none (the
/// count of bins) below the first edge, from the last on, and for NaN.
std::size_t bin_of(double level, const Edges& edges) {
    if (!(level >= edges.front()) || !(level < edges.back())) {
        return noise_level_bins;
    }
    const auto above = std::upper_bound(edges.begin(), edges.end(), level);
    return static_cast<std::size_t>(above - edges.begin()) - 1;
}

/// The quantile q of the finite samples, of which there are count: the linear interpolation
/// between the samples of rank floor(q (count - 1)) and the next.
double quantile(std::span<const float> samples, std::size_t count, double q,
                const ExecutionContext& context) {
    const double position = q * static_cast<double>(count - 1);
    const auto lower = static_cast<std::size_t>(std::floor(position));
    const double fraction = position - static_cast<double>(lower);
    const double low = finite_sample_at_rank(samples, count, lower, context);
    if (fraction == 0.0 || lower + 1 >= count) {
        return low;
    }
    const double high = finite_sample_at_rank(samples, count, lower + 1, context);
    return low + fraction * (high - low);
}

} // namespace

double NoiseLevel::factor(double level) const noexcept {
    if (!fitted || !std::isfinite(level)) {
        return 1.0;
    }
    const double floor = offset + slope * sky;
    return std::sqrt(std::max(offset + slope * level, floor) / floor);
}

NoiseLevel measure_noise_level(std::span<const float> plane, PlaneSize size,
                               std::span<const std::uint8_t> usable, std::span<float> level,
                               const ExecutionContext& context) {
    const std::size_t count = size.count();
    if (plane.size() != count || level.size() != count ||
        (!usable.empty() && usable.size() != count)) {
        throw std::invalid_argument("measure_noise_level: invalid arguments");
    }
    // Samples of areas without noise take no part (neighbour_noise.h).
    std::vector<std::uint8_t> measured = flat_samples(plane, size, usable, context.part(0.0, 0.05));
    if (!measured.empty()) {
        for (std::size_t s = 0; s < count; ++s) {
            measured[s] = (usable.empty() || usable[s] != 0) && measured[s] == 0 ? 1 : 0;
        }
        usable = measured;
    }
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    constexpr float none = std::numeric_limits<float>::quiet_NaN();

    // The finest layer and the level, NaN where a sample does not take part.
    PlaneBuffer finest(count);
    for_each_starlet_layer(
        plane, size, noise_level_scales, usable, context.part(0.05, 0.4), 0.1,
        [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
            const ExecutionContext& part) {
            if (layer == 0) {
                parallel_for(
                    count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
                        for (std::size_t s = begin; s < end; ++s) {
                            finest[s] = taken(s) ? float_result(static_cast<double>(finer[s]) -
                                                                static_cast<double>(coarser[s]))
                                                 : none;
                        }
                    });
            } else if (layer + 1 == noise_level_scales) {
                parallel_for(count, samples_per_block, part,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t s = begin; s < end; ++s) {
                                     level[s] = taken(s) ? coarser[s] : none;
                                 }
                             });
            }
        });

    NoiseLevel function;
    const std::size_t usable_count = finite_count(level, context.part(0.4, 0.4));
    if (usable_count == 0) {
        context.report_progress(1.0);
        return function;
    }
    Edges edges{};
    for (std::size_t k = 0; k <= noise_level_bins; ++k) {
        const double q = noise_level_top_quantile * static_cast<double>(k) /
                         static_cast<double>(noise_level_bins);
        edges.at(k) = quantile(level, usable_count, q, context.part(0.4, 0.4));
    }
    context.part(0.4, 0.55).report_progress(1.0);
    constexpr auto largest = static_cast<double>(std::numeric_limits<float>::max());
    const RangeStatistics sky = range_median(level, -largest, largest, context.part(0.55, 0.6));
    function.sky = sky.median;

    // Sorting into bins: counts per block, then each block writes at its own offsets, so that the
    // order within a bin does not depend on the threads.
    const std::size_t blocks = (count + samples_per_block - 1) / samples_per_block;
    std::vector<std::array<std::size_t, noise_level_bins>> counts(blocks);
    parallel_for(count, samples_per_block, context.part(0.6, 0.65),
                 [&](std::size_t begin, std::size_t end) {
                     auto& block = counts[begin / samples_per_block];
                     block.fill(0);
                     for (std::size_t s = begin; s < end; ++s) {
                         const std::size_t bin = bin_of(level[s], edges);
                         if (bin < noise_level_bins) {
                             ++block.at(bin);
                         }
                     }
                 });
    std::array<std::size_t, noise_level_bins> sizes{};
    std::array<std::size_t, noise_level_bins + 1> starts{};
    for (const auto& block : counts) {
        for (std::size_t k = 0; k < noise_level_bins; ++k) {
            sizes.at(k) += block.at(k);
        }
    }
    for (std::size_t k = 0; k < noise_level_bins; ++k) {
        starts.at(k + 1) = starts.at(k) + sizes.at(k);
    }
    std::vector<std::array<std::size_t, noise_level_bins>> offsets(blocks);
    {
        std::array<std::size_t, noise_level_bins> running{};
        for (std::size_t k = 0; k < noise_level_bins; ++k) {
            running.at(k) = starts.at(k);
        }
        for (std::size_t b = 0; b < blocks; ++b) {
            offsets[b] = running;
            for (std::size_t k = 0; k < noise_level_bins; ++k) {
                running.at(k) += counts[b].at(k);
            }
        }
    }
    const std::size_t binned = starts.back();
    PlaneBuffer levels(binned);
    PlaneBuffer details(binned);
    parallel_for(count, samples_per_block, context.part(0.65, 0.7),
                 [&](std::size_t begin, std::size_t end) {
                     auto next = offsets[begin / samples_per_block];
                     for (std::size_t s = begin; s < end; ++s) {
                         const std::size_t bin = bin_of(level[s], edges);
                         if (bin < noise_level_bins) {
                             const std::size_t at = next.at(bin)++;
                             levels[at] = level[s];
                             details[at] = finest[s];
                         }
                     }
                 });

    // One point per bin of enough samples, and the weighted least squares of sigma^2 on the
    // level about the weighted mean level.
    const double e0 = starlet_noise_factor(0);
    std::vector<std::array<double, 3>> points; // level, sigma^2, weight
    for (std::size_t k = 0; k < noise_level_bins; ++k) {
        const ExecutionContext part =
            context.part(0.7 + 0.3 * static_cast<double>(k) / noise_level_bins,
                         0.7 + 0.3 * static_cast<double>(k + 1) / noise_level_bins);
        const std::size_t n = sizes.at(k);
        if (n < noise_level_least_bin) {
            part.report_progress(1.0);
            continue;
        }
        const std::span<const float> bin_levels(levels.data() + starts.at(k), n);
        const std::span<const float> bin_details(details.data() + starts.at(k), n);
        const RangeStatistics median =
            range_median(bin_levels, -largest, largest, part.part(0.0, 0.3));
        const std::optional<ClippedBackground> noise = clipped_background(
            bin_details, clip_widths, std::numeric_limits<float>::max(), part.part(0.3, 1.0));
        if (median.count == 0 || !noise || !std::isfinite(noise->noise)) {
            continue;
        }
        const double sigma = noise->noise / e0;
        points.push_back({median.median, sigma * sigma, static_cast<double>(n)});
    }
    function.points = points.size();
    if (points.size() < 2) {
        context.report_progress(1.0);
        return function;
    }
    double weight = 0.0;
    double mean_level = 0.0;
    double mean_variance = 0.0;
    for (const auto& [x, y, w] : points) {
        weight += w;
        mean_level += w * x;
        mean_variance += w * y;
    }
    mean_level /= weight;
    mean_variance /= weight;
    double sxx = 0.0;
    double sxy = 0.0;
    for (const auto& [x, y, w] : points) {
        sxx += w * (x - mean_level) * (x - mean_level);
        sxy += w * (x - mean_level) * (y - mean_variance);
    }
    const double slope = sxx > 0.0 ? sxy / sxx : 0.0;
    function.offset = mean_variance - slope * mean_level;
    function.slope = std::max(slope, 0.0);
    const double floor = function.offset + function.slope * function.sky;
    function.fitted = std::isfinite(floor) && floor > 0.0;
    context.report_progress(1.0);
    return function;
}

void noise_level_factors(const NoiseLevel& function, std::span<float> level,
                         const ExecutionContext& context) {
    parallel_for(level.size(), samples_per_block, context.part(0.0, 0.0),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t s = begin; s < end; ++s) {
                         level[s] = static_cast<float>(function.factor(level[s]));
                     }
                 });
}

} // namespace starbench::detail
