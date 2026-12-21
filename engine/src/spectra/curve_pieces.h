// SPDX-License-Identifier: GPL-3.0-or-later

// Exact integrals of products of curves (starbench/spectral_curves.h). Every curve is a straight
// line between consecutive points, so on an interval between two consecutive points of all the
// curves of a product (its pieces) the product is a polynomial whose degree is the number of
// factors. Each piece is integrated with the three-point Gauss-Legendre rule, exact up to degree
// 5 (M. Abramowitz and I. A. Stegun, "Handbook of Mathematical Functions", 1964, 25.4.29 and
// table 25.4).

#pragma once

#include <starbench/spectral_curves.h>

#include <array>
#include <span>
#include <vector>

namespace starbench::detail {

/// The abscissae of the three-point Gauss-Legendre rule on (0, 1), and its weights (summing to 1).
inline constexpr std::array<double, 3> gauss_nodes{0.11270166537925831, 0.5, 0.8872983346207417};
inline constexpr std::array<double, 3> gauss_weights{5.0 / 18.0, 8.0 / 18.0, 5.0 / 18.0};

/// The wavelengths of all points of the curves that lie strictly between lower and upper, and
/// lower and upper themselves, sorted, each once.
[[nodiscard]] std::vector<double> piece_bounds(std::span<const Curve* const> curves, double lower,
                                               double upper);

/// The product of the curves at a wavelength strictly inside a piece (no curve has a point
/// there, so no step matters). An empty pointer is skipped.
[[nodiscard]] double product_at(std::span<const Curve* const> curves, double wavelength);

} // namespace starbench::detail
