// SPDX-License-Identifier: GPL-3.0-or-later

// Noise that grows with the signal: the noise-level function of a plane, fitted from the plane
// itself, as a factor on thresholds that are set in units of the noise of the sky.
//
// In linear data the noise of a sample has a part that does not depend on the light (read noise,
// the sky's own photon noise) and the photon noise of the object, whose variance grows in
// proportion to its light. A threshold of k sky noises is then too low on a bright nebula or a
// galaxy core, and noise reduction leaves grain there. The model is
//     sigma^2(level) = a + b level,   b >= 0,
// with level the plane smoothed to about 16 pixels: c_4 of the starlet transform, the plane
// smoothed with the B3 kernels of 1, 2, 4 and 8 pixels (multiscale/starlet.h). The samples of
// areas without noise (flat_samples in multiscale/neighbour_noise.h) take no part, as unusable
// samples do: a border of zeros or a clipped area would otherwise give bins without noise. Where
// there is no such area the result is the one without this rule, bit for bit. The usable samples
// are put into 24 bins between the quantiles 0, 0.995 / 24, ..., 0.995 of their level (each bin
// from its lower edge up to, not including, its upper edge; the brightest half percent, star
// cores, in none), and every bin of at least 2000 samples gives a point: the median level of its
// samples, and sigma_bin^2, sigma_bin the noise of the starlet layer of 1 pixel there (1.4826
// times the MAD clipped at 3 widths, clipped_background in statistics_range.h) over that layer's
// noise factor e_0 (starlet_noise_factor). a and b are fitted by least squares with each point
// weighed by its count of samples; a negative b is set to 0 (a stays). The factor of a sample is
//     f = sqrt(max(a + b level, a + b level_sky)) / sqrt(a + b level_sky),
// level_sky the median level of the usable samples, so that f >= 1 and f = 1 on the sky and
// below. Fewer than two points, or a + b level_sky not above 0, give no fit: f = 1 everywhere.
// Quantiles are taken as the linear interpolation between the two samples of neighbouring rank
// around q (n - 1).
//
// On stretched data the noise no longer grows in proportion to the level; the fit then finds a
// small or no slope (often a negative one, which is set to 0), and f stays near 1.
//
// Sources: the noise-level function fitted from a single image follows A. Foi, M. Trimeche,
// V. Katkovnik and K. Egiazarian, "Practical Poissonian-Gaussian noise modeling and fitting for
// single-image raw-data", IEEE Transactions on Image Processing 17 (2008), 1737-1754, where the
// variance is a + b times the expected value, measured in level sets of a smoothed image; the
// form here, with the starlet's finest layer, the bins and the floor at the sky, is Starbench's own
// construction, and no code was taken from anywhere.
//
// Memory: besides the plane and the level plane of the caller, the finest layer (4 bytes per
// pixel), the samples of the bins in their order (8), and the two planes of the starlet transform
// while it runs (8; with unusable samples 12), with areas without noise the marks of their
// samples (2). The result does not depend on the number of threads.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace starbench::detail {

/// The number of bins, the least count of samples of a bin that gives a point, and the quantile
/// of the upper edge of the last bin.
inline constexpr std::size_t noise_level_bins = 24;
inline constexpr std::size_t noise_level_least_bin = 2000;
inline constexpr double noise_level_top_quantile = 0.995;

/// The smoothing of the level: c_4 of the starlet transform.
inline constexpr std::size_t noise_level_scales = 4;

/// The fitted noise-level function sigma^2 = offset + slope level.
struct NoiseLevel {
    /// Whether a function was fitted; without one the factor is 1 everywhere.
    bool fitted = false;
    double offset = 0.0;
    double slope = 0.0;
    /// The median level of the usable samples.
    double sky = 0.0;
    /// The bins that gave a point.
    std::size_t points = 0;

    /// The factor f of a sample at the level (the top of this file); 1 without a fit and for a
    /// level that is not finite.
    [[nodiscard]] double factor(double level) const noexcept;
};

/// Measures the noise-level function of a plane (the top of this file) and writes its level
/// plane, c_4 of the starlet transform, into level (the size of the plane), NaN at the samples
/// that do not take part (unusable or in an area without noise). usable marks the samples that take
/// part (plane_filters.h): empty if all do; every NaN and infinite sample must be marked unusable.
/// The context's thread limit and cancellation are honoured; progress runs to 1.
[[nodiscard]] NoiseLevel measure_noise_level(std::span<const float> plane, PlaneSize size,
                                             std::span<const std::uint8_t> usable,
                                             std::span<float> level,
                                             const ExecutionContext& context);

/// Replaces each level of the plane by the factor of the function at it (1 where the level is
/// NaN), on the threads of the context, without progress.
void noise_level_factors(const NoiseLevel& function, std::span<float> level,
                         const ExecutionContext& context);

} // namespace starbench::detail
