// SPDX-License-Identifier: GPL-3.0-or-later

// The compact-source model of a plane: its stars and compact knots, S, low in noise, so that the
// rest x - S holds the extended structure and the noise alone. A noise reduction that thresholds
// the layers of the rest then takes no light from the stars and draws no halo around them, and a
// boost of the rest leaves the stars as they are.
//
// What is computed, for a plane x with sigma_j the noise of its starlet layer j (j < 5), f a
// factor per sample (the noise-level factor of multiscale/noise_level.h, or 1) and sigma the
// noise of one sample as multiscale/neighbour_noise.h measures it. For white noise sigma equals
// sigma_0 / e_0 (e_0 the noise factor of the finest starlet layer); noise blurred by registration
// and stacking leaves less of itself in the finest layer, and sigma_0 / e_0 would be a part of
// the sample noise (about 0.47 of it for a blur of width 1), so that the profile floor and the
// blend of steps 4 and 5 are reckoned in the noise of one sample also for correlated noise:
//
// 1. The estimate E of x by iterative filtering with the multiresolution support
//    (multiscale/support_estimate.h): stars at their full height, faint ones included, without
//    the noise between them.
// 2. S0 = max(0, E - M_8(M_4(M_2(M_1(E))))), the first four layers of the multiscale median
//    transform of E (M_r the median of the one disc dx^2 + dy^2 <= r^2 + r / 2,
//    MedianDiscs::one of multiscale/median_transform.h) added up: what is
//    brighter than its surroundings up to about 16 pixels across, without the negative rings that
//    layers of a linear transform would give it.
// 3. The centres of the sources: the samples where the starlet layer of 2 or of 4 pixels of x is
//    a local maximum (of the 3 x 3 samples about it, within the plane) and exceeds 3.5 sigma_j f.
// 4. For each centre the profile of S0 in rings of 1 pixel (the samples within 24 pixels along
//    each axis whose distance rounds to the ring's radius, inside the plane and usable): the
//    radius R of the source is the first ring, from 1 on, whose mean falls below 0.5 sigma f (f at
//    the centre) or rises again over the ring inside it, or that holds no sample; 24 if none
//    does. The window is the union of the discs of radius R + 1 about the centres, smoothed once
//    with the B3 kernel of 1 pixel (multiscale/starlet.h).
// 5. S1 = S0 times the window, and Ss = S1 smoothed once with the B3 kernel of 1 pixel. With d the
//    distance of a sample to the nearest centre, the core weight is kappa = exp(-d^2 / (2 0.7^2)),
//    and
//        a = max(clamp(Ss / (3 sigma f), 0, 1), kappa),   S = a S1 + (1 - a) Ss:
//    the model keeps the sharp S1 at the cores and where it stands well above the noise, and takes
//    the smoothed Ss where a source is faint, so that S holds little of the noise there.
//
// The constants (3.5 and 0.5 noise widths, the rings up to 24 pixels and the margin of 1 pixel,
// the core of 0.7 pixels, the 3 noise widths of the blend, the median radii up to 8) were chosen
// on made-up star fields with known truth; the detection by local maxima gives blended stars of a
// dense field one window together.
//
// Sources: the separation of point-like from extended content follows the idea of J.-L. Starck,
// M. Elad and D. L. Donoho, "Image decomposition via the combination of sparse representations
// and a variational approach", IEEE Transactions on Image Processing 14 (2005), 1570-1582; the
// estimate is that of Starck, Murtagh and Bijaoui (1995) (multiscale/support_estimate.h), the
// medians those of the multiscale median transform of J.-L. Starck, F. Murtagh and A. Bijaoui,
// "Image Processing and Data Analysis: The Multiscale Approach", Cambridge University Press
// (1998), chapter 1. The model as built here (steps 2 to 5) is Starbench's own construction, and
// no code was taken from anywhere.
//
// Samples that do not take part (NaN, infinities) are left out of the estimate, the medians,
// the smoothing of S1, the local maxima and the ring means; S and kappa are 0 there.
//
// Memory, besides the plane, the factor and the result (S and kappa, 4 bytes per pixel each):
// at most what the estimate holds (support_estimate.h, 21 bytes per pixel with the estimate),
// or the medians (multiscale/median_wavelet.h: 20 bytes per pixel and their working memory),
// or the distances to the centres (8), with the window and the marks of the centres (5). The
// result does not depend on the number of threads.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace starbench::detail {

class DeviceMedian;

/// The constants of the model (the top of this file).
inline constexpr std::size_t compact_source_median_layers = 4;
inline constexpr double compact_source_detection = 3.5;
inline constexpr double compact_source_profile_floor = 0.5;
inline constexpr std::size_t compact_source_largest_radius = 24;
inline constexpr std::size_t compact_source_margin = 1;
inline constexpr double compact_source_core = 0.7;
inline constexpr double compact_source_blend = 3.0;

/// The model of a plane.
struct CompactSourceModel {
    /// S, 0 at the samples that do not take part.
    PlaneBuffer model;
    /// kappa, the core weight, from 0 to 1; 0 at the samples that do not take part.
    PlaneBuffer core;
    /// The number of centres found.
    std::size_t sources = 0;
};

/// Computes the model of a plane (the top of this file). layer_noise holds sigma_j for at least
/// support_estimate_layers starlet layers, sample_noise (at least 0) sigma, the noise of one
/// sample; factor holds f for every sample, or is empty for 1.
/// usable marks the samples that take part (plane_filters.h): empty if all do; every NaN and
/// infinite sample must be marked unusable. An empty plane gives an empty model without sources.
/// With device, prepared for planes of the size, the medians it takes are computed there, with
/// the same result (median_device.h); a failure of the device throws GpuError.
/// The context's thread limit and cancellation are honoured; progress runs to 1. Throws
/// std::invalid_argument for spans of the wrong sizes and a sample noise below 0 or NaN.
[[nodiscard]] CompactSourceModel compact_source_model(std::span<const float> plane, PlaneSize size,
                                                      std::span<const std::uint8_t> usable,
                                                      std::span<const double> layer_noise,
                                                      double sample_noise,
                                                      std::span<const float> factor,
                                                      const ExecutionContext& context,
                                                      DeviceMedian* device = nullptr);

} // namespace starbench::detail
