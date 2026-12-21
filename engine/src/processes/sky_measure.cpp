// SPDX-License-Identifier: GPL-3.0-or-later

// The sky of a plane from the darker half of its samples (see sky_measure.h).

#include "processes/sky_measure.h"

#include "process/parallel.h"
#include "statistics_range.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <limits>
#include <mutex>

namespace starbench::detail {

namespace {

/// Pixels per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 15U;

/// The smallest float above 0, as the lower bound of the samples that count as sky.
constexpr double above_zero = static_cast<double>(std::numeric_limits<float>::denorm_min());

} // namespace

std::optional<SkyMeasure> measure_sky(std::span<const float> samples,
                                      const ExecutionContext& context) {
    constexpr double largest = std::numeric_limits<double>::max();
    const RangeStatistics all = range_median(samples, above_zero, largest, context.part(0.0, 0.4));
    if (all.count == 0) {
        context.report_progress(1.0);
        return std::nullopt;
    }
    const RangeStatistics darker =
        range_median(samples, above_zero, all.median, context.part(0.4, 0.8));
    // The smallest sample above 0. The minimum does not depend on the order of the blocks.
    float lowest = std::numeric_limits<float>::infinity();
    std::mutex mutex;
    parallel_for(samples.size(), block_size, context.part(0.8, 1.0),
                 [&](std::size_t begin, std::size_t end) {
                     float block = std::numeric_limits<float>::infinity();
                     for (std::size_t i = begin; i < end; ++i) {
                         const float v = samples[i];
                         // NaN and infinity fail the comparisons.
                         if (v > 0.0F && v < block) {
                             block = v;
                         }
                     }
                     const std::lock_guard lock(mutex);
                     lowest = std::min(lowest, block);
                 });
    return SkyMeasure{.median = all.median,
                      .noise_width = mad_to_standard_deviation * (all.median - darker.median),
                      .lowest = static_cast<double>(lowest),
                      .count = all.count};
}

double sky_black_point(const SkyMeasure& sky, double shadow_clipping) {
    if (!(sky.noise_width > 0.0)) {
        return 0.0;
    }
    return std::max(sky.lowest, sky.median - shadow_clipping * sky.noise_width);
}

} // namespace starbench::detail
