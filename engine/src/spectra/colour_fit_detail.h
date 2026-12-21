// SPDX-License-Identifier: GPL-3.0-or-later

// A step of the robust fit of the colour lines (colour_fit.cpp) that the fit of the continuum
// weights (continuum_fit.cpp) takes too, and the robust line itself, which the flux calibration
// (flux_scale.cpp) fits to the logarithms of the stars' measured and expected light.

#pragma once

#include <starbench/spectral_calibration.h>

#include <array>
#include <vector>

namespace starbench::detail {

/// The scatter s beyond the measurement errors: the s for which the median of
/// r^2 / (sigma^2 + s^2) over the points equals the median of the chi-square distribution with
/// one degree of freedom (0.45494), so that the standardised residuals have the spread of a unit
/// Gaussian in the sense of the median; 0 if the measurement errors explain the residuals
/// already. residuals and sigma have the same length, at least 1.
[[nodiscard]] double intrinsic_scatter(const std::vector<double>& residuals,
                                       const std::vector<double>& sigma);

/// A robust line y = a + b x through points with standard deviations sigma, fitted as each colour
/// line of fit_colour is (colour_fit.cpp, steps 1 to 4): the repeated median start, the scatter
/// beyond the errors, Tukey's biweight of tuning constant c, and the standard errors. With
/// free_slope false, or x spread too narrowly (ColourLine::slope_fixed), b is 1.
struct RobustLine {
    /// The line, its errors, scatter, and the points used and rejected; white_* are unused.
    ColourLine line;
    /// Covariance of intercept and slope: var a, cov(a, b), var b.
    std::array<double, 3> covariance{};
    /// Per point, its residual, its standard deviation with the scatter and its final weight
    /// (0: rejected).
    std::vector<double> residual;
    std::vector<double> sigma;
    std::vector<double> weight;
    /// False where no line could be fitted (no point kept, a degenerate system).
    bool ok = false;
};

[[nodiscard]] RobustLine fit_robust_line(const std::vector<double>& x, const std::vector<double>& y,
                                         const std::vector<double>& sigma, bool free_slope,
                                         double c);

} // namespace starbench::detail
