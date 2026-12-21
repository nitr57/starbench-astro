// SPDX-License-Identifier: GPL-3.0-or-later

// The fit of the colour lines (starbench/spectral_calibration.h).
//
// Each colour (red over green, blue over green) is fitted on its own, in natural logarithms of
// the ratios: x = ln(expected ratio), y = ln(measured ratio), y = a + b x. Logarithms make the
// errors of a ratio symmetric and its gain an offset; the standard deviation of y follows from
// the relative errors of the two fluxes, sigma_y^2 = (s_1 / f_1)^2 + (s_2 / f_2)^2, plus the
// variance of x where the expected colour is uncertain (a star without a spectrum, whose colour
// comes from its colour index; with a slope near 1 an error of x moves the residual as much).
//
// 1. A start that outliers cannot move: the repeated median line of A. F. Siegel, "Robust
//    regression using repeated medians", Biometrika 69 (1982), 242-244, which stands up to
//    almost half of the stars being outliers (with a fixed slope, the median of y - x).
// 2. The scatter beyond the measurement errors: the intrinsic scatter s for which the median of
//    r^2 / (sigma^2 + s^2) over the stars equals the median of the chi-square distribution with
//    one degree of freedom (0.45494), so that the standardised residuals have the spread of a
//    unit Gaussian in the sense of the median; 0 if the measurement errors explain the residuals
//    already. Each star's standard deviation is then t = sqrt(sigma^2 + s^2).
// 3. Iteratively reweighted least squares with Tukey's biweight, w = (1 - u^2)^2 for |u| < 1 and
//    0 beyond, u = r / (c t) (A. E. Beaton and J. W. Tukey, "The fitting of power series,
//    meaning polynomials, illustrated on band-spectroscopic data", Technometrics 16 (1974),
//    147-185; P. W. Holland and R. E. Welsch, "Robust regression using iteratively reweighted
//    least-squares", Communications in Statistics - Theory and Methods 6 (1977), 813-827, for the
//    iteration and c = 4.685 for 95 % efficiency): weighted least squares with weights w / t^2,
//    s estimated anew from the residuals each round, until the line no longer moves. Stars with
//    w = 0 are rejected: saturated, blended or variable stars, wrong matches.
// 4. Standard errors of a and b from the stars used with weights 1 / t^2 (the inverse of the
//    normal matrix), and of the line at the white point from those.
//
// Everything runs on one thread in a fixed order, so the result is the same on every run.

#include <starbench/spectral_calibration.h>

#include "spectra/colour_fit_detail.h"

#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// The median of the chi-square distribution with one degree of freedom.
constexpr double chi_square_median = 0.45493642311957283;

/// 1 / Phi^-1(3/4): the standard deviation of a Gaussian over its median absolute deviation.
constexpr double mad_scale = 1.482602218505602;

/// Below this robust spread of x (in natural logarithms) the stars span too few colours to tell
/// the slope, which is then fixed at 1.
constexpr double narrowest_colour_range = 0.05;

/// The repeated median start uses at most this many stars (spread evenly over the list), which
/// bounds its quadratic cost; it only has to be near the line.
constexpr std::size_t most_start_stars = 1000;

constexpr int most_iterations = 100;

/// The smallest standard deviation of a star, so that data without noise and without given
/// uncertainties still have finite weights.
constexpr double least_sigma = 1e-12;

const double nan = std::numeric_limits<double>::quiet_NaN();

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return nan;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

std::string percent_text(double fraction) {
    const double rounded = std::round(fraction * 1000.0) / 10.0;
    return detail::shortest_real_text(rounded) + " %";
}

std::string short_number(double value) {
    return detail::shortest_real_text(std::round(value * 1000.0) / 1000.0);
}

/// The points of one colour.
struct Points {
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> sigma;
};

/// The repeated median line of step 1.
std::array<double, 2> repeated_median(const Points& points, bool free_slope) {
    const std::size_t n = points.x.size();
    if (!free_slope) {
        std::vector<double> offsets;
        for (std::size_t i = 0; i < n; ++i) {
            offsets.push_back(points.y[i] - points.x[i]);
        }
        return {median_of(std::move(offsets)), 1.0};
    }
    std::vector<std::size_t> chosen;
    const std::size_t count = std::min(n, most_start_stars);
    for (std::size_t k = 0; k < count; ++k) {
        chosen.push_back(k * n / count);
    }
    std::vector<double> slopes;
    for (const std::size_t i : chosen) {
        std::vector<double> own;
        for (const std::size_t j : chosen) {
            const double dx = points.x[j] - points.x[i];
            if (dx != 0.0) {
                own.push_back((points.y[j] - points.y[i]) / dx);
            }
        }
        if (!own.empty()) {
            slopes.push_back(median_of(std::move(own)));
        }
    }
    const double slope = slopes.empty() ? 1.0 : median_of(std::move(slopes));
    std::vector<double> offsets;
    for (std::size_t i = 0; i < n; ++i) {
        offsets.push_back(points.y[i] - slope * points.x[i]);
    }
    return {median_of(std::move(offsets)), slope};
}

/// The fit of one colour; weights and residuals per point.
struct LineFit {
    ColourLine line;
    /// Covariance of intercept and slope.
    std::array<double, 3> covariance{};
    std::vector<double> residual;
    std::vector<double> sigma;
    std::vector<double> weight;
    bool ok = false;
};

LineFit fit_line(const Points& points, bool free_slope, double c) {
    LineFit fit;
    const std::size_t n = points.x.size();
    bool slope_free = free_slope;
    if (slope_free) {
        const double centre = median_of(points.x);
        std::vector<double> deviations;
        for (const double x : points.x) {
            deviations.push_back(std::abs(x - centre));
        }
        if (mad_scale * median_of(std::move(deviations)) < narrowest_colour_range) {
            slope_free = false;
            fit.line.slope_fixed = true;
        }
    }
    auto [a, b] = repeated_median(points, slope_free);
    fit.residual.assign(n, 0.0);
    fit.sigma.assign(n, 0.0);
    fit.weight.assign(n, 0.0);
    double scatter = 0.0;
    const auto residuals = [&] {
        for (std::size_t i = 0; i < n; ++i) {
            fit.residual[i] = points.y[i] - a - b * points.x[i];
        }
        scatter = detail::intrinsic_scatter(fit.residual, points.sigma);
        for (std::size_t i = 0; i < n; ++i) {
            fit.sigma[i] = std::max(
                std::sqrt(points.sigma[i] * points.sigma[i] + scatter * scatter), least_sigma);
            const double u = fit.residual[i] / (c * fit.sigma[i]);
            fit.weight[i] = std::abs(u) < 1.0 ? (1.0 - u * u) * (1.0 - u * u) : 0.0;
        }
    };
    residuals();
    for (int iteration = 0; iteration < most_iterations; ++iteration) {
        double s0 = 0.0;
        double s1 = 0.0;
        double s2 = 0.0;
        double t0 = 0.0;
        double t1 = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double w = fit.weight[i] / (fit.sigma[i] * fit.sigma[i]);
            s0 += w;
            s1 += w * points.x[i];
            s2 += w * points.x[i] * points.x[i];
            t0 += w * points.y[i];
            t1 += w * points.x[i] * points.y[i];
        }
        if (!(s0 > 0.0)) {
            return fit;
        }
        double next_a = 0.0;
        double next_b = 1.0;
        if (slope_free) {
            const double determinant = s0 * s2 - s1 * s1;
            if (!(determinant > 1e-12 * s0 * s2)) {
                return fit;
            }
            next_b = (s0 * t1 - s1 * t0) / determinant;
            next_a = (t0 - next_b * s1) / s0;
        } else {
            next_a = (t0 - s1) / s0;
        }
        const bool settled =
            std::abs(next_a - a) <= 1e-12 * (1.0 + std::abs(a)) && std::abs(next_b - b) <= 1e-12;
        a = next_a;
        b = next_b;
        residuals();
        if (settled) {
            break;
        }
    }

    ColourLine& line = fit.line;
    line.intercept = a;
    line.slope = b;
    line.intrinsic_scatter = scatter;
    double s0 = 0.0;
    double s1 = 0.0;
    double s2 = 0.0;
    std::vector<double> absolute;
    line.expected_lowest = std::numeric_limits<double>::infinity();
    line.expected_highest = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < n; ++i) {
        if (fit.weight[i] > 0.0) {
            ++line.used;
            const double w = 1.0 / (fit.sigma[i] * fit.sigma[i]);
            s0 += w;
            s1 += w * points.x[i];
            s2 += w * points.x[i] * points.x[i];
            absolute.push_back(std::abs(fit.residual[i]));
            line.expected_lowest = std::min(line.expected_lowest, points.x[i]);
            line.expected_highest = std::max(line.expected_highest, points.x[i]);
        } else {
            ++line.rejected;
        }
    }
    if (line.used == 0) {
        return fit;
    }
    line.scatter = mad_scale * median_of(std::move(absolute));
    if (slope_free) {
        const double determinant = s0 * s2 - s1 * s1;
        if (!(determinant > 0.0)) {
            return fit;
        }
        fit.covariance = {s2 / determinant, -s1 / determinant, s0 / determinant};
    } else {
        fit.covariance = {1.0 / s0, 0.0, 0.0};
    }
    line.intercept_error = std::sqrt(fit.covariance[0]);
    line.slope_error = std::sqrt(fit.covariance[2]);
    fit.ok = true;
    return fit;
}

void check_options(const ColourFitOptions& options) {
    if (!(options.rejection >= 2.0 && options.rejection <= 10.0)) {
        throw ParameterError("rejection", detail::shortest_real_text(options.rejection) +
                                              " is outside the allowed range 2 to 10");
    }
    const std::size_t least = options.free_slope ? 5 : 3;
    if (options.fewest_stars < least) {
        throw ParameterError("fewest_stars", "must be at least " +
                                                 detail::integer_text(static_cast<int>(least)) +
                                                 (options.free_slope ? " with a free slope" : ""));
    }
    if (!(options.largest_factor_error >= 0.001 && options.largest_factor_error <= 1.0)) {
        throw ParameterError("largest_factor_error",
                             detail::shortest_real_text(options.largest_factor_error) +
                                 " is outside the allowed range 0.001 to 1");
    }
    if (!(options.largest_slope >= 1.1 && options.largest_slope <= 10.0)) {
        throw ParameterError("largest_slope", detail::shortest_real_text(options.largest_slope) +
                                                  " is outside the allowed range 1.1 to 10");
    }
}

constexpr std::array<const char*, 2> colour_names{"red over green", "blue over green"};

} // namespace

namespace detail {

double intrinsic_scatter(const std::vector<double>& residuals, const std::vector<double>& sigma) {
    const auto median_ratio = [&](double s) {
        std::vector<double> ratios;
        for (std::size_t i = 0; i < residuals.size(); ++i) {
            const double variance = sigma[i] * sigma[i] + s * s;
            const double square = residuals[i] * residuals[i];
            ratios.push_back(square == 0.0 ? 0.0 : square / std::max(variance, 1e-300));
        }
        return median_of(std::move(ratios));
    };
    if (median_ratio(0.0) <= chi_square_median) {
        return 0.0;
    }
    double low = 0.0;
    double high = 0.0;
    for (const double residual : residuals) {
        high = std::max(high, 2.0 * std::abs(residual));
    }
    for (int step = 0; step < 100; ++step) {
        const double middle = 0.5 * (low + high);
        if (median_ratio(middle) > chi_square_median) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return high;
}

RobustLine fit_robust_line(const std::vector<double>& x, const std::vector<double>& y,
                           const std::vector<double>& sigma, bool free_slope, double c) {
    LineFit fit = fit_line(Points{.x = x, .y = y, .sigma = sigma}, free_slope, c);
    return RobustLine{.line = fit.line,
                      .covariance = fit.covariance,
                      .residual = std::move(fit.residual),
                      .sigma = std::move(fit.sigma),
                      .weight = std::move(fit.weight),
                      .ok = fit.ok};
}

} // namespace detail

ColourFitResult fit_colour(std::span<const ColourFitStar> stars,
                           const std::array<double, 3>& white_expected,
                           const ColourFitOptions& options) {
    check_options(options);
    if (options.white_point == WhitePoint::reference) {
        for (const double signal : white_expected) {
            if (!(signal > 0.0) || !std::isfinite(signal)) {
                throw ParameterError("white_expected",
                                     "the white reference must give a signal above 0 in every "
                                     "channel");
            }
        }
    }
    ColourFitResult result;
    result.factors = {nan, nan, nan};
    result.factor_errors = {nan, nan, nan};
    result.stars.resize(stars.size());

    // The usable stars and their points.
    std::vector<std::size_t> usable;
    std::array<Points, 2> points;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const ColourFitStar& star = stars[i];
        bool ok = true;
        for (std::size_t c = 0; c < 3; ++c) {
            ok = ok && star.measured[c] > 0.0 && std::isfinite(star.measured[c]) &&
                 star.expected[c] > 0.0 && std::isfinite(star.expected[c]) &&
                 star.uncertainty[c] >= 0.0 && std::isfinite(star.uncertainty[c]);
        }
        for (const double uncertainty : star.expected_uncertainty) {
            ok = ok && uncertainty >= 0.0 && std::isfinite(uncertainty);
        }
        if (!ok) {
            continue;
        }
        result.stars[i].usable = true;
        usable.push_back(i);
        const auto relative = [&](std::size_t c) { return star.uncertainty[c] / star.measured[c]; };
        for (std::size_t colour = 0; colour < 2; ++colour) {
            const std::size_t c = colour == 0 ? 0 : 2;
            const double x = std::log(star.expected[c] / star.expected[1]);
            const double y = std::log(star.measured[c] / star.measured[1]);
            points[colour].x.push_back(x);
            points[colour].y.push_back(y);
            // An expected colour from a colour index adds its own uncertainty; a spectrum's
            // (0) leaves the measured one as it is.
            const double measured_sigma = std::hypot(relative(c), relative(1));
            const double expected_sigma = star.expected_uncertainty[colour];
            points[colour].sigma.push_back(expected_sigma == 0.0
                                               ? measured_sigma
                                               : std::hypot(measured_sigma, expected_sigma));
            result.stars[i].expected[colour] = x;
            result.stars[i].measured[colour] = y;
        }
    }
    result.unusable = stars.size() - usable.size();
    const std::string fewest = detail::integer_text(static_cast<int>(options.fewest_stars));
    if (usable.size() < options.fewest_stars) {
        result.refusal = "Only " + detail::integer_text(static_cast<int>(usable.size())) +
                         " stars have usable measurements; the fit needs at least " + fewest + ".";
        return result;
    }

    std::array<LineFit, 2> fits;
    for (std::size_t colour = 0; colour < 2; ++colour) {
        fits[colour] = fit_line(points[colour], options.free_slope, options.rejection);
        result.lines[colour] = fits[colour].line;
        for (std::size_t k = 0; k < usable.size(); ++k) {
            ColourFitStarResult& star = result.stars[usable[k]];
            star.residual[colour] = fits[colour].residual[k];
            star.sigma[colour] = fits[colour].sigma[k];
            star.weight[colour] = fits[colour].weight[k];
            star.used[colour] = fits[colour].weight[k] > 0.0;
        }
        if (!fits[colour].ok) {
            result.refusal = std::string("The stars give no line for ") + colour_names[colour] +
                             ": their colours do not differ enough, or too few agree.";
            return result;
        }
    }
    std::vector<double> used_x[2];
    for (const std::size_t i : usable) {
        const ColourFitStarResult& star = result.stars[i];
        if (star.used[0] && star.used[1]) {
            ++result.used;
            used_x[0].push_back(star.expected[0]);
            used_x[1].push_back(star.expected[1]);
        } else {
            ++result.rejected;
        }
    }

    // The white point, the factors and their errors.
    std::array<double, 2> measured_white{};
    std::array<double, 2> white_error{};
    for (std::size_t colour = 0; colour < 2; ++colour) {
        ColourLine& line = result.lines[colour];
        const std::size_t c = colour == 0 ? 0 : 2;
        const double x = options.white_point == WhitePoint::reference
                             ? std::log(white_expected[c] / white_expected[1])
                             : median_of(used_x[colour]);
        const std::array<double, 3>& v = fits[colour].covariance;
        line.white_expected = x;
        line.white_measured = line.intercept + line.slope * x;
        line.white_error = std::sqrt(std::max(v[0] + 2.0 * x * v[1] + x * x * v[2], 0.0));
        measured_white[colour] = line.white_measured;
        white_error[colour] = line.white_error;
    }
    result.factors = {std::exp(-measured_white[0]), 1.0, std::exp(-measured_white[1])};
    result.factor_errors = {white_error[0], 0.0, white_error[1]};
    if (options.normalisation == FactorNormalisation::largest) {
        const double largest = std::max({result.factors[0], result.factors[1], result.factors[2]});
        for (double& factor : result.factors) {
            factor /= largest;
        }
    }

    // Warnings, then the refusals, the gravest first.
    for (std::size_t colour = 0; colour < 2; ++colour) {
        const ColourLine& line = result.lines[colour];
        if (line.slope_fixed) {
            result.warnings.push_back(std::string("The stars span too few colours in ") +
                                      colour_names[colour] +
                                      " to fit the slope; it is taken as 1.");
        }
        if (options.white_point == WhitePoint::reference &&
            (line.white_expected < line.expected_lowest ||
             line.white_expected > line.expected_highest)) {
            result.warnings.push_back(std::string("The white reference lies outside the colours "
                                                  "of the stars used in ") +
                                      colour_names[colour] + "; the factor is extrapolated.");
        }
    }
    const std::string used_text = detail::integer_text(static_cast<int>(result.used));
    const std::string usable_text = detail::integer_text(static_cast<int>(usable.size()));
    if (result.used < options.fewest_stars) {
        result.refusal = "Only " + used_text + " of " + usable_text +
                         " stars agree with their expected colours; the fit needs at least " +
                         fewest + ".";
        return result;
    }
    if (2 * result.used < usable.size()) {
        result.refusal = "Most stars (" +
                         detail::integer_text(static_cast<int>(usable.size() - result.used)) +
                         " of " + usable_text +
                         ") disagree with their expected colours: the curves may not describe "
                         "the camera, the image may not be linear, or the stars may be matched "
                         "with the wrong spectra.";
        return result;
    }
    for (std::size_t colour = 0; colour < 2; ++colour) {
        const double slope = result.lines[colour].slope;
        if (!(slope >= 1.0 / options.largest_slope && slope <= options.largest_slope)) {
            result.refusal =
                std::string("The measured colours change with the expected ones at a slope of ") +
                short_number(slope) + " in " + colour_names[colour] +
                " instead of about 1: the filter and sensor curves do not describe this camera, "
                "or the image is not linear.";
            return result;
        }
    }
    for (std::size_t colour = 0; colour < 2; ++colour) {
        if (!(white_error[colour] <= options.largest_factor_error)) {
            result.refusal = std::string("The factors are too uncertain: the ") +
                             (colour == 0 ? "red" : "blue") + " factor by " +
                             percent_text(white_error[colour]) + ", more than " +
                             percent_text(options.largest_factor_error) +
                             "; more stars or brighter ones are needed.";
            return result;
        }
    }
    for (const double factor : result.factors) {
        if (!(factor >= 0.01 && factor <= 100.0)) {
            result.refusal = "The factors " + short_number(result.factors[0]) + ", " +
                             short_number(result.factors[1]) + " and " +
                             short_number(result.factors[2]) +
                             " lie outside what Colour Balance takes (0.01 to 100).";
            return result;
        }
    }
    return result;
}

} // namespace starbench
