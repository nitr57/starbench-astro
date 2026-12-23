// SPDX-License-Identifier: GPL-3.0-or-later

// The multiscale decomposition of the engine: the stationary ("a trous", "with holes") wavelet
// transform with the B3-spline scaling function, also called the starlet transform.
//
// Sources: J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The
// Multiscale Approach", Cambridge University Press (1998), chapter 1 (the a trous algorithm);
// J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
// (2006), chapter 2 (the starlet transform with the B3 spline, its noise behaviour, and
// filtering by thresholding its coefficients). The algorithm goes back to M. Holschneider,
// R. Kronland-Martinet, J. Morlet and Ph. Tchamitchian, "A real-time algorithm for signal
// analysis with the help of the wavelet transform", in "Wavelets: Time-Frequency Methods and
// Phase Space", Springer (1989), 286-297.
//
// What is computed. With c_0 the plane, each scale is smoothed further:
//
//     c_{j+1}(x, y) = sum over k, l in -2..2 of h(k) h(l) c_j(x + 2^j k, y + 2^j l),
//     h = (1, 4, 6, 4, 1) / 16,
//
// separable (a row pass and a column pass), and the detail layers are the differences
// w_{j+1} = c_j - c_{j+1}, for j = 0 .. J-1. Layer 1 (index 0 here) holds the finest details,
// about 1 to 2 pixels across; layer j holds structures about 2^(j-1) to 2^j pixels across. The
// plane is exactly the sum of its layers and the last smoothed plane (the residual):
// c_0 = w_1 + ... + w_J + c_J, since the sum telescopes. h is the filter of the two-scale
// relation of the cubic B-spline, so c_j is the plane smoothed with a sampled B3 spline of width
// 2^j (tests/starlet_test.cpp checks the impulse response against the analytic spline).
//
// Borders follow the mirror rule (plane_filters.h); unusable samples (NaN, infinities) take no
// part in any smoothing (normalised convolution, plane_filters.h), so they do not spread. The
// smoothed planes are finite everywhere; at an unusable sample they hold the weighted mean of
// usable neighbours (or 0), which no following smoothing reads.
//
// Rounding. The sums of the smoothing are taken in double precision and each smoothed plane is
// stored as float. Stored as floats (starlet_decompose), the layers are rounded once each, and
// their sum with the residual in double precision, rounded to float, is within
//     2^-24 (|w_1| + ... + |w_J| + |c_0|)
// of c_0 at every usable sample (plus at most one subnormal step); tests/starlet_test.cpp
// checks this bound. The processes do not add the layers up again: they compute each detail in
// double precision from the two smoothed planes and subtract from (or add to) the plane only
// what they change, so that a process that changes nothing gives back the plane bit for bit.
//
// Memory. for_each_starlet_layer holds two planes (c_j and c_{j+1}) of float samples, plus one
// for the sums of the weights when there are unusable samples, plus a few rows per thread. The
// processes work channel by channel, so this is per channel, besides the input and result images.
//
// Results do not depend on the number of threads (plane_filters.h).

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace starbench::detail {

/// Largest number of detail layers the decomposition offers.
inline constexpr std::size_t max_starlet_layers = 10;

/// The smoothing kernel from scale j to scale j + 1: h = (1, 4, 6, 4, 1) / 16 with spacing 2^j.
[[nodiscard]] SymmetricKernel starlet_kernel(std::size_t scale);

/// How far the smoothing from c_0 to c_layers reaches on each side: 2 (2^layers - 1) samples.
[[nodiscard]] std::size_t starlet_reach(std::size_t layers);

/// The standard deviation of white Gaussian noise of standard deviation 1 in detail layer
/// layer + 1 (0-based index; layer < max_starlet_layers), far from the borders.
///
/// It is the root of the sum of the squares of the layer's impulse response, computed exactly
/// from the filter: with a and b the one-dimensional impulse responses of c_j and c_{j+1}, the
/// two-dimensional detail response is a(x) a(y) - b(x) b(y), and the sum of its squares is
/// (a.a)^2 - 2 (a.b)^2 + (b.b)^2. The values are 0.8908, 0.2007, 0.0855, 0.0412, 0.0204, 0.0102,
/// 0.0051, ... Starck and Murtagh (2006), chapter 2, give a table of the same quantity, to three
/// decimals: 0.889, 0.200, 0.086, 0.041, 0.020, 0.010, 0.005; tests/starlet_test.cpp
/// derives the values from the impulse response of the transform and compares both.
[[nodiscard]] double starlet_noise_factor(std::size_t layer);

/// The same for the sum of the detail layers first + 1 to last, the plane c_first - c_last
/// (first < last <= max_starlet_layers): with a and b the impulse responses of c_first and c_last.
/// Neighbouring layers share noise, so this is more than the root of the sum of the squares of
/// their factors, but for a single layer: 0.2548 for layers 2 to 3, 0.2687 for 2 to 4.
[[nodiscard]] double starlet_band_noise_factor(std::size_t first, std::size_t last);

/// Receives one detail layer: layer is its 0-based index, finer the plane c_layer and coarser the
/// plane c_{layer+1}; the details are finer - coarser, best computed in double precision. Both
/// spans stay valid only during the call. context is a part of the caller's context for the
/// visitor's own work (it reports progress within the share given to visitors).
using StarletVisitor =
    std::function<void(std::size_t layer, std::span<const float> finer,
                       std::span<const float> coarser, const ExecutionContext& context)>;

/// Computes the layers of a plane one after the other and hands each to visit, holding only two
/// smoothed planes at a time. After the last visit, coarser of that visit was the residual.
///
/// usable marks the usable samples (plane_filters.h): empty if all are; every NaN and infinite
/// sample must be marked unusable. finer of the first visit is a copy of the plane itself, with
/// its unusable samples as they were. layers must be from 1 to max_starlet_layers. Each layer
/// takes an equal share of the progress range, of which visitor_share goes to visit.
void for_each_starlet_layer(std::span<const float> plane, PlaneSize size, std::size_t layers,
                            std::span<const std::uint8_t> usable, const ExecutionContext& context,
                            double visitor_share, const StarletVisitor& visit);

/// All layers of a plane, stored.
struct StarletLayers {
    PlaneSize size;
    /// details[j] holds w_{j+1} = c_j - c_{j+1}, rounded to float (to an infinity if the
    /// difference of two huge samples is too large for a float). details[0] is NaN or infinite
    /// where the plane is; every other layer is finite.
    std::vector<std::vector<float>> details;
    /// The last smoothed plane c_J; finite.
    std::vector<float> residual;
};

/// The decomposition of a plane into layers detail layers and the residual, stored in full
/// (layers + 1 planes): for tests and for callers that need all layers at once.
[[nodiscard]] StarletLayers starlet_decompose(std::span<const float> plane, PlaneSize size,
                                              std::size_t layers,
                                              std::span<const std::uint8_t> usable,
                                              const ExecutionContext& context = {});

/// The sum of the layers and the residual, in double precision, rounded to float.
[[nodiscard]] std::vector<float> starlet_reconstruct(const StarletLayers& layers);

/// The noise of a plane, estimated from its first detail layer: 1.4826 times the median absolute
/// deviation of the usable details finer - coarser, divided by starlet_noise_factor(0). This is
/// the estimate of D. L. Donoho and I. M. Johnstone, "Ideal spatial adaptation by wavelet
/// shrinkage", Biometrika 81 (1994), 425-455 (the MAD of the finest-scale coefficients divided
/// by 0.6745, that is multiplied by 1.4826), for the starlet transform as Starck and Murtagh
/// (2006), chapter 2, use it: in the finest layer almost every coefficient is noise, and the
/// median ignores the few that are stars and edges. It assumes noise that is independent from
/// pixel to pixel. scratch is working memory of at least the size of the planes; its contents
/// are overwritten. The median and the MAD are exact (radix selection, statistics_range.h) and
/// do not depend on the number of threads; details that overflow to infinity are left out. 0 if
/// no detail is usable. The context's thread limit, cancellation and progress are honoured.
[[nodiscard]] double estimate_noise(std::span<const float> finer, std::span<const float> coarser,
                                    std::span<const std::uint8_t> usable, std::span<float> scratch,
                                    const ExecutionContext& context);

} // namespace starbench::detail
