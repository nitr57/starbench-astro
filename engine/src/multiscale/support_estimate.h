// SPDX-License-Identifier: GPL-3.0-or-later

// An estimate of a plane without its noise by iterative filtering with the multiresolution
// support of the starlet transform: what the plane holds of stars and other significant
// structure, kept at their full height, and what is below the noise, left out.
//
// What is computed, with w_j the starlet layers of the plane x (multiscale/starlet.h), j < J =
// 5, c_J its last smoothed plane and t_j = 3 sigma_j f the threshold of layer j at a sample
// (sigma_j the noise of the layer, f a factor per sample, such as the noise-level factor of
// multiscale/noise_level.h, or 1):
//
// 1. The support: M_j = 1 where |w_j| >= t_j, else 0.
// 2. The first estimate: E = c_J + sum_j M_j w_j.
// 3. Three times: with v_j and e_J the layers and the last smoothed plane of E,
//        E <- max(E + (c_J - e_J) + sum_j M_j (w_j - v_j), floor),
//    floor the smallest usable sample of c_2 of x (the plane smoothed at 1 and 2 pixels): where
//    the plane has significant structure the estimate takes its coefficients back, and the rest
//    of the estimate stays as smooth as the iteration leaves it.
//
// So a faint star a few noise widths high keeps its peak and its flux, which plain thresholds of
// each layer take a large part of, while the noise between the structures is gone.
//
// Sources: J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution support applied to image
// filtering and restoration", Graphical Models and Image Processing 57 (1995), 420-431, and
// J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer (2006),
// chapter 6 (iterative filtering with the multiresolution support, the estimate kept above a
// floor). The constants (5 layers, 3 widths, 3 rounds, the floor from c_2) are Starbench's own
// choice, and no code was taken from anywhere.
//
// Samples that do not take part (NaN, infinities) are left out of every smoothing (normalised
// convolution, plane_filters.h) and of the floor; the estimate holds the plane's value there.
//
// Memory, besides the plane and the estimate: the support (1 byte per pixel), sum_j M_j w_j,
// c_J and the running sum of M_j v_j (4 each), and the planes of the starlet transform while it
// runs (8; with unusable samples 12). The result does not depend on the number of threads.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace starbench::detail {

/// The layers, the significance in noise widths and the rounds of the iteration.
inline constexpr std::size_t support_estimate_layers = 5;
inline constexpr double support_estimate_significance = 3.0;
inline constexpr std::size_t support_estimate_rounds = 3;

/// Writes the estimate of the plane (the top of this file) into estimate. layer_noise holds
/// sigma_j for the support_estimate_layers layers; factor holds f for every sample, or is empty
/// for 1. usable marks the samples that take part (plane_filters.h): empty if all do; every NaN
/// and infinite sample must be marked unusable. An empty plane gives an empty estimate. The
/// context's thread limit and cancellation are honoured; progress runs to 1. Throws
/// std::invalid_argument for spans of the wrong sizes.
void support_estimate(std::span<const float> plane, PlaneSize size,
                      std::span<const std::uint8_t> usable, std::span<const double> layer_noise,
                      std::span<const float> factor, std::span<float> estimate,
                      const ExecutionContext& context);

} // namespace starbench::detail
