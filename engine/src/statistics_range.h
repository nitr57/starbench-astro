// SPDX-License-Identifier: GPL-3.0-or-later

// The median and the median absolute deviation of the samples that lie within a range of values,
// for processes that estimate a background level robustly (see neutral_background.cpp).

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <limits>
#include <optional>
#include <span>

namespace starbench::detail {

/// Median and MAD of a subset of samples; see ChannelStatistics for their definitions.
struct RangeStatistics {
    /// Number of samples in the subset.
    std::size_t count = 0;
    /// NaN when the subset is empty.
    double median = std::numeric_limits<double>::quiet_NaN();
    double mad = std::numeric_limits<double>::quiet_NaN();
};

/// The median and MAD of the finite samples from lower to upper, both inclusive, exactly as
/// image_statistics computes them for a whole channel (radix selection, deviations in double
/// precision). The result is the same with any number of threads. Bounds that are not finite, or
/// lower above upper, give an empty subset. The context's thread limit, cancellation flag
/// (ProcessCancelled is thrown) and progress callback are honoured; the last progress report is 1.
[[nodiscard]] RangeStatistics range_statistics(std::span<const float> samples, double lower,
                                               double upper, const ExecutionContext& context);

/// The count and the median of range_statistics alone, without the MAD (which stays NaN), in
/// about half the time.
[[nodiscard]] RangeStatistics range_median(std::span<const float> samples, double lower,
                                           double upper, const ExecutionContext& context);

/// The number of finite samples from lower to upper, both inclusive, counted on the threads of
/// the context; 0 for bounds that are not finite or lower above upper.
[[nodiscard]] std::size_t range_count(std::span<const float> samples, double lower, double upper,
                                      const ExecutionContext& context);

/// The number of finite samples, counted on the threads of the context.
[[nodiscard]] std::size_t finite_count(std::span<const float> samples,
                                       const ExecutionContext& context);

/// The finite sample of the given rank (0 for the smallest) among the finite samples, of which
/// there are count (as finite_count gives it), more than rank. Exact (radix selection); the
/// result is the same with any number of threads.
[[nodiscard]] double finite_sample_at_rank(std::span<const float> samples, std::size_t count,
                                           std::size_t rank, const ExecutionContext& context);

/// The median of the finite samples and the median of their absolute deviations from it, each
/// deviation computed in double precision and rounded to float before the median is taken (so a
/// deviation too large for a float counts as infinite). Each median is the middle value, or the
/// mean of the two middle values in double precision. These are exactly the values that sorting
/// the finite samples and then their deviations, rounded to float, would give: the rounding is
/// monotonic. count is the number of finite samples (finite_count); with none, both are NaN.
/// The result is the same with any number of threads.
[[nodiscard]] RangeStatistics rounded_deviation_statistics(std::span<const float> samples,
                                                           std::size_t count,
                                                           const ExecutionContext& context);

/// A background level and its noise: the clipped median of a plane and 1.4826 times the MAD of
/// the samples kept.
struct ClippedBackground {
    double level = 0.0;
    double noise = 0.0;
};

/// The clipped median of E. Bertin and S. Arnouts, "SExtractor: Software for source extraction",
/// A&AS 117 (1996), 393, with the MAD as the width (P. J. Rousseeuw and C. Croux, JASA 88,
/// 1993), as neutral_background measures it: the median and MAD of the finite samples up to the
/// ceiling, then again of those within tolerance noises of the median (and up to the ceiling),
/// until the set no longer changes, the level moves by at most a thousandth of the noise, or
/// after ten rounds. Nothing without a finite sample up to the ceiling. The result is the same
/// with any number of threads; the last progress report is 1.
[[nodiscard]] std::optional<ClippedBackground> clipped_background(std::span<const float> samples,
                                                                  double tolerance, double ceiling,
                                                                  const ExecutionContext& context);

} // namespace starbench::detail
