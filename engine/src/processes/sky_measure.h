// SPDX-License-Identifier: GPL-3.0-or-later

// The sky of a plane as the stretches that measure it from the darker half of its samples find
// it: statistical_stretch and detail_preserving_stretch. Of the samples, only the finite ones
// above 0 count (0 and below is the empty border of a registered image or clipped black, not
// sky). With m their median, q the median of those at or below m and v the smallest of them, the
// noise width is
//
//     w = 1.4826 (m - q),
//
// the median absolute deviation of the darker half, which for normally distributed noise is the
// MAD of all samples (q lies 0.6745 standard deviations below m) and which stars and nebulae,
// all brighter than the sky, do not widen; arcsinh_stretch measures the sky the same way. With
// the shadow clipping k the black point is
//
//     b = max(v, m - k w)          (b = 0 where w = 0, as in a constant image),
//
// so that it never lies below the darkest sample of the sky; v <= q < m when w > 0, so b < m.
//
// Source: the idea of measuring the noise of the sky on the darker half of the samples, and a black
// point a number of noise widths below the median and not below the darkest sample, are those of
// Statistical Stretch of Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
// https://github.com/setiastro/setiastrosuitepro). The noise width from the distance of the two
// medians and the restriction to samples above 0 are Starbench's own. No code was taken.

#pragma once

#include <starbench/process.h>

#include <cstddef>
#include <optional>
#include <span>

namespace starbench::detail {

/// The sky of a plane: the median m of its finite samples above 0, the noise width 1.4826 (m - q)
/// with q the median of those at or below m, the smallest of them and their number.
struct SkyMeasure {
    double median = 0.0;
    double noise_width = 0.0;
    double lowest = 0.0;
    std::size_t count = 0;
};

/// The sky of the samples (the top of this file); empty without a finite sample above 0. Exact
/// (radix selection) and the same with any number of threads; the context's progress runs from 0
/// to 1, its cancellation throws ProcessCancelled.
[[nodiscard]] std::optional<SkyMeasure> measure_sky(std::span<const float> samples,
                                                    const ExecutionContext& context);

/// The black point for a sky: shadow_clipping noise widths below its median, not below its
/// darkest sample; 0 for a sky without measurable noise.
[[nodiscard]] double sky_black_point(const SkyMeasure& sky, double shadow_clipping);

} // namespace starbench::detail
