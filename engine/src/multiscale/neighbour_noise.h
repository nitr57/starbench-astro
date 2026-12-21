// SPDX-License-Identifier: GPL-3.0-or-later

// The noise of one sample and its correlation from robust differences of neighbours, and the
// noise that such noise leaves in each layer of the starlet transform.
//
// What is measured. With the lag l = 1 and 2, d_l are the differences x[i + l] - x[i] of the
// usable samples outside areas without noise (below) along the rows and along the columns, all in
// one set, and s_l is their noise:
// 1.4826 times their MAD, then again of those within 3 such widths of their median, until the
// set holds still, the median moves by at most a thousandth of the width, or after ten rounds;
// the last width measured counts (clipped_background in statistics_range.h). A median that stays
// where it was thus ends the clipping after the second measurement, also where the set would
// still shrink. The model is white noise of standard deviation
// sigma blurred by a sampled Gaussian of width b (weights exp(-k^2 / (2 b^2)) for |k| up to
// int(6 b + 1/2), scaled to a sum of 1; b = 0 is no blur), whose correlation at lag l along a
// row or a column is rho_l(b) = sum_k g_k g_(k+l) / sum_k g_k^2, so that
//     s_l^2 = 2 sigma^2 (1 - rho_l(b)).
// b is the width on the grid 0, 0.05, ..., 1.5 px whose ratio sqrt((1 - rho_1) / (1 - rho_2))
// lies nearest s_1 / s_2 (the first of equals), and sigma = s_1 / sqrt(2 (1 - rho_1(b))).
//
// Why from differences. A difference of neighbours holds almost nothing of a nebula or of the
// smooth part of a galaxy, and the clipping drops the stars, so neither is taken for noise; the
// correlation, which registration and stacking give to the noise of most images, comes from the
// two finest lags only. The noise of a larger layer is never measured on the layer itself,
// where nebulae and unresolved faint stars read as noise, but follows from the model: the noise
// of layer j is sigma e_j(b), e_j(b) the factor by which the starlet transform carries white
// noise of standard deviation 1 blurred by b into layer j (blurred_starlet_noise_factor). It
// assumes noise that is the same everywhere and blurred by a Gaussian; drizzled or strongly
// interpolated data with other shapes of correlation fit the model less well.
//
// Areas without noise. A border of zeros after registration or around a mosaic, a clipped area or
// a flat mask holds samples of one exact value. Every difference there is 0; such zeros narrow
// the MAD, the clipping closes in on them, and from about two fifths of the image on the measured
// noise is 0. These samples do not take part: a usable sample is in an area without noise if it
// lies in a block of 5 x 5 usable samples of one value, or is reached from such a block in at most
// two steps to a usable sample of the same value to its left or right, above or below
// (flat_samples). A block and its two steps reach every sample of a broad area with straight
// edges, such as a border, a wide strip or the corners of a rotated frame, and the rim of round
// areas, such as clipped star cores, that no block covers. Equal neighbours by chance are not
// taken for such an area: in noise quantised to whole steps, 25 equal samples in a square take
// noise well below half a step (a sky halfway between two steps with noise of 0.3 steps has one
// such block in about 2 x 10^7 samples). Where there is no such block, the measurement is the one
// without this rule, bit for bit.
//
// What the rule does not reach (tests/constant_area_noise_test.cpp fixes each case as it is):
// an area that holds no complete block takes part in the measurement, and its zero differences
// narrow it as before. So do strips narrower than 5 samples, squares of side 4 or less, an area
// with an unusable sample in every fifth row and column, and the tip of a narrow wedge beyond the
// two steps from its first row of 5. Where such areas cover much of the image, the noise
// measured is 0. Below about half a step of quantisation, at a sky on a whole step, more than half
// the differences are 0 with or without the rule, and the noise measured is 0 either way; a little
// more noise gives the full estimate at once.
//
// Sources: the estimate from differences of neighbours is the classical idea of J. Rice,
// "Bandwidth choice for nonparametric regression", Annals of Statistics 12 (1984), 1215-1230,
// and P. Hall, J. W. Kay and D. M. Titterington, "Asymptotically optimal difference-based
// estimation of variance in nonparametric regression", Biometrika 77 (1990), 521-528. The form
// here, with two lags fitted to a blurred-noise model and the exact layer factors of such noise,
// is Starbench's own construction, and no code was taken from anywhere.
//
// Memory: the differences of one lag as float samples, up to 8 bytes per pixel, besides what
// clipped_background holds, and two bytes per pixel for the areas without noise. The result does
// not depend on the number of threads.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// The widths of the blur b on the grid: index i stands for i * neighbour_blur_step px.
inline constexpr std::size_t neighbour_blur_count = 31;
inline constexpr double neighbour_blur_step = 0.05;

/// The width b of the grid index (0 .. neighbour_blur_count - 1), in pixels.
[[nodiscard]] double neighbour_blur(std::size_t index) noexcept;

/// The correlation at the lag (along a row or a column) of white noise blurred by the sampled
/// Gaussian of width blur, as the top of this file defines it; 0 for blur 0.
[[nodiscard]] double blurred_noise_correlation(double blur, std::size_t lag);

/// The standard deviation, far from the borders, of starlet layer layer + 1 (0-based index, below
/// max_starlet_layers) of white noise of standard deviation 1 blurred by the sampled Gaussian of
/// width blur (pixel noise 1 after the blur): the root of the sum of the squares of the layer's
/// impulse response convolved with the blur, over that of the blur, computed exactly from the
/// filters as starlet_noise_factor does (which it equals for blur 0).
[[nodiscard]] double blurred_starlet_noise_factor(std::size_t layer, double blur);

/// The samples of the areas without noise of a plane (the top of this file): 1 for a sample that
/// lies in a block of 5 x 5 usable samples of one value, or that is reached from such a block in
/// at most two steps to a usable sample of the same value to its left or right, above or below;
/// 0 for the others. Empty if the plane has no such block. usable as for neighbour_noise. Throws
/// std::invalid_argument if plane, or usable where it is not empty, does not hold size.count()
/// samples. The context's thread limit and cancellation are honoured; progress runs to 1.
[[nodiscard]] std::vector<std::uint8_t> flat_samples(std::span<const float> plane, PlaneSize size,
                                                     std::span<const std::uint8_t> usable,
                                                     const ExecutionContext& context);

/// Whether flat_samples marks the sample (x, y), decided from the samples within 6 of it alone,
/// as brightness_noise decides it for the samples of its pairs. Arguments as for flat_samples;
/// (x, y) must lie in the plane.
[[nodiscard]] bool flat_sample(std::span<const float> plane, PlaneSize size,
                               std::span<const std::uint8_t> usable, std::size_t x, std::size_t y);

/// The noise of a plane as measured from differences of neighbours.
struct NeighbourNoise {
    /// The standard deviation of the noise of one sample; 0 where nothing could be measured.
    double sigma = 0.0;
    /// The width b of the blur of the model, in pixels.
    double blur = 0.0;
    /// The noise of the differences at lag 1 and 2, s_1 and s_2.
    double lag1 = 0.0;
    double lag2 = 0.0;

    /// The noise of starlet layer layer + 1 (0-based) under the model: sigma e_layer(b).
    [[nodiscard]] double layer_noise(std::size_t layer) const;
};

/// Measures the noise of a plane (the top of this file). usable marks the samples that take part
/// (plane_filters.h): empty if all do; every NaN and infinite sample must be marked unusable. A
/// difference takes part only where both its samples do and neither lies in an area without
/// noise (flat_samples). Without any difference that takes part the result is 0. The context's
/// thread limit and cancellation are honoured; progress runs to 1.
[[nodiscard]] NeighbourNoise neighbour_noise(std::span<const float> plane, PlaneSize size,
                                             std::span<const std::uint8_t> usable,
                                             const ExecutionContext& context);

/// The sky noise of I1 of an RGB image, for with_brightness. The same estimate as
/// neighbour_noise on the float brightness plane, with its finite samples usable and the same
/// areas without noise left out, taking at most 32768 pairs per lag across the whole image. This
/// keeps the cost small even where the process needs no noise threshold. Whether a sample of a
/// pair lies in an area without noise is decided from the 13 x 13 samples about it. The pairs are
/// chosen before those areas and missing samples are left out; where fewer than a quarter of the
/// pairs of a lag remain, as in an image that is flat almost everywhere, the estimate is that of
/// neighbour_noise on the whole brightness plane instead. A quarter, 8192 pairs of a large image,
/// keeps the sampling error of the MAD near 1.3 per cent; a few dozen pairs, all that a noisy patch
/// of 64 x 64 in an empty image of 4096 x 4096 leaves, can miss the noise by a fifth or more.
[[nodiscard]] double brightness_noise(const Image& input, const ExecutionContext& context);

} // namespace starbench::detail
