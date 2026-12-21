// SPDX-License-Identifier: GPL-3.0-or-later

// The fits of Field Illumination (starbench/illumination.h): the model of the falloff, a radial
// term about a free centre times a plane, fitted to the cell levels by nonlinear least squares
// with the cells that do not fit rejected; and the linear fit of the correction test. Positions
// are in half diagonals from the image centre.
//
// The falloff model follows D. B. Goldman and J.-H. Chen, "Vignette and exposure calibration
// and compensation", Proceedings of the Tenth IEEE International Conference on Computer Vision
// (ICCV 2005), 899-906, section 3 and equations 11 and 14: an even polynomial in the radius,
// normalised to 1 at the centre with the corners at radius 1, which they found to fit measured
// natural and optical vignetting of camera lenses, fitted by least squares to an image of an
// evenly lit card. They take the centre as the image centre and use the terms r^2, r^4 and r^6;
// here the centre is free (a tilted or shifted camera moves it), r^6 is left out (the cells of
// one image fix it poorly and it extrapolates badly into the corners), and the polynomial is
// multiplied by a plane, so that a gradient of the sky or of the light source of a flat is not
// taken for an off-centre falloff. The fit is the damped Gauss-Newton (Levenberg-Marquardt)
// step (J^T J + mu D) h = -J^T f of K. Madsen, H. B. Nielsen and O. Tingleff, "Methods for
// non-linear least squares problems", 2nd edition, Informatics and Mathematical Modelling,
// Technical University of Denmark, 2004, section 3.2, with the analytic Jacobian, D the
// diagonal of J^T J instead of the identity, and mu divided by 10 after a step that lowers the
// sum of squares and multiplied by 10 after one that does not (a simpler rule than their gain
// ratio). A centre that the data hardly fix (a weak falloff) would wander far off; a weak prior
// holds it, the centre of the falloff being taken as normally
// distributed about the image centre with a standard deviation of one half diagonal, which leaves
// a centre the data fix unchanged. The standard errors are those of the last fit, s^2 (J^T J +
// prior)^-1 with s^2 the mean square residual of the cells used, and those of the figures derived
// from the parameters follow by the propagation of errors through their gradients. They count
// each cell as independent; where the model does not follow the shape exactly, neighbouring
// cells err together and the errors are too small.
//
// Rejection: after each fit, cells whose residual lies more than 3 times the robust scatter
// (1.4826 times the median absolute deviation) from the median residual are left out, and the
// fit is repeated until the set no longer changes (at most 10 fits), as Gradient Removal rejects
// cells (processes/gradient_removal.cpp, step 3).

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace starbench::detail {

/// One cell: its position (half diagonals from the image centre) and level.
struct IlluminationPoint {
    double u = 0.0;
    double v = 0.0;
    double level = 0.0;
};

/// The parameters of the falloff model, in the order s, gx, gy, p, q, a2, a4.
inline constexpr std::size_t falloff_parameter_count = 7;
using FalloffParameters = std::array<double, falloff_parameter_count>;

/// The model at u, v.
[[nodiscard]] double falloff_model(const FalloffParameters& parameters, double u, double v);

/// The result of the falloff fit.
struct FalloffSolution {
    bool fitted = false;
    FalloffParameters parameters{};
    /// The covariance of the parameters, row by row.
    std::array<double, falloff_parameter_count * falloff_parameter_count> covariance{};
    /// Which points were used in the last fit.
    std::vector<char> used;
    /// The robust scatter of the residuals of the points used, in the unit of the levels.
    double scatter = 0.0;
};

/// The standard deviation of the prior of the falloff's centre, in half diagonals: wide, so that
/// the image itself places the centre.
inline constexpr double free_centre = 1.0;
/// A prior that holds the centre at the image centre.
inline constexpr double held_centre = 0.01;

/// Fits the model to the points (levels of order 1: divided by their median), the centre with a
/// Gaussian prior about the image centre of the given width. Returns a solution that is not
/// fitted with fewer than three points per parameter or when the fit fails.
[[nodiscard]] FalloffSolution fit_falloff(const std::vector<IlluminationPoint>& points,
                                          double centre_prior = free_centre);

/// The gradient of a figure of the parameters by central differences, and its standard error
/// from the covariance by the propagation of errors.
template <typename Figure>
double figure_error(const FalloffSolution& solution, const Figure& figure) {
    std::array<double, falloff_parameter_count> gradient{};
    for (std::size_t k = 0; k < falloff_parameter_count; ++k) {
        FalloffParameters up = solution.parameters;
        FalloffParameters down = solution.parameters;
        const double step = 1e-6 * std::max(1.0, std::abs(solution.parameters[k]));
        up[k] += step;
        down[k] -= step;
        gradient[k] = (figure(up) - figure(down)) / (2.0 * step);
    }
    double variance = 0.0;
    for (std::size_t i = 0; i < falloff_parameter_count; ++i) {
        for (std::size_t j = 0; j < falloff_parameter_count; ++j) {
            variance +=
                gradient[i] * solution.covariance[i * falloff_parameter_count + j] * gradient[j];
        }
    }
    return std::sqrt(std::max(variance, 0.0));
}

/// The fit of the correction test: level = A + B x + A (gx u + gy v), with x = 1 / F - 1.
struct CorrectionPoint {
    double u = 0.0;
    double v = 0.0;
    double x = 0.0;
    double level = 0.0;
};

struct CorrectionSolution {
    bool fitted = false;
    /// A, B, A gx, A gy.
    std::array<double, 4> coefficients{};
    std::array<double, 16> covariance{};
    /// The correlation of x with the plane over the points used: the square root of R^2 of x
    /// regressed on 1, u and v.
    double correlation = 0.0;
    std::vector<char> used;
    double scatter = 0.0;
};

[[nodiscard]] CorrectionSolution fit_correction(const std::vector<CorrectionPoint>& points);

/// The median of values (copied); NaN for none.
[[nodiscard]] double median_value(std::vector<double> values);

} // namespace starbench::detail
