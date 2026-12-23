// SPDX-License-Identifier: GPL-3.0-or-later

// The fits of Field Illumination; the methods and their sources are described in
// illumination/illumination_fit.h.

#include "illumination/illumination_fit.h"

#include "stars/linear_solve.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

namespace starbench::detail {

namespace {

constexpr std::size_t np = falloff_parameter_count;
constexpr double nan = std::numeric_limits<double>::quiet_NaN();

/// Robust widths a cell may lie from the median residual and still be used.
constexpr double rejection_widths = 3.0;
/// Most fits with rejection between them.
constexpr int rejection_rounds = 10;
/// Most steps of one Levenberg-Marquardt fit.
constexpr int most_steps = 200;
/// The fewest points per parameter.
constexpr std::size_t points_per_parameter = 3;
/// The fewest cells the correction test is fitted to.
constexpr std::ptrdiff_t least_correction_points = 12;

/// The radial factor and its parts at u, v.
struct Radial {
    double r2 = 0.0;
    double factor = 1.0;
};

Radial radial(const FalloffParameters& t, double u, double v) {
    const double du = u - t[3];
    const double dv = v - t[4];
    const double r2 = du * du + dv * dv;
    return Radial{.r2 = r2, .factor = 1.0 + t[5] * r2 + t[6] * r2 * r2};
}

/// The derivatives of the model at a point with respect to the parameters.
std::array<double, np> jacobian_row(const FalloffParameters& t, double u, double v) {
    const Radial r = radial(t, u, v);
    const double plane = 1.0 + t[1] * u + t[2] * v;
    const double s = t[0];
    // d factor / d r2.
    const double slope = t[5] + 2.0 * t[6] * r.r2;
    return {plane * r.factor,
            s * u * r.factor,
            s * v * r.factor,
            s * plane * slope * (-2.0 * (u - t[3])),
            s * plane * slope * (-2.0 * (v - t[4])),
            s * plane * r.r2,
            s * plane * r.r2 * r.r2};
}

/// The inverse of a symmetric n x n matrix (row by row) by solving for each column; nothing if
/// it is singular.
template <std::size_t n>
std::optional<std::array<double, n * n>> inverse(const std::array<double, n * n>& matrix) {
    std::array<double, n * n> result{};
    for (std::size_t c = 0; c < n; ++c) {
        std::array<double, n> column{};
        column[c] = 1.0;
        if (!solve_linear<n>(matrix, column)) {
            return std::nullopt;
        }
        for (std::size_t r = 0; r < n; ++r) {
            result[r * n + c] = column[r];
        }
    }
    return result;
}

double robust_scatter(const std::vector<double>& residuals, const std::vector<char>& used,
                      double& median) {
    std::vector<double> values;
    for (std::size_t i = 0; i < residuals.size(); ++i) {
        if (used[i] != 0) {
            values.push_back(residuals[i]);
        }
    }
    median = median_value(values);
    for (double& value : values) {
        value = std::abs(value - median);
    }
    return mad_to_standard_deviation * median_value(values);
}

/// The sum of squares of the residuals of the points used plus the prior on the centre.
double cost_of(const FalloffParameters& t, const std::vector<IlluminationPoint>& points,
               const std::vector<char>& used, double prior_weight) {
    double sum = 0.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (used[i] != 0) {
            const double r = falloff_model(t, points[i].u, points[i].v) - points[i].level;
            sum += r * r;
        }
    }
    return sum + prior_weight * (t[3] * t[3] + t[4] * t[4]);
}

/// J^T J (with the prior) and J^T r over the points used.
void normal_equations(const FalloffParameters& t, const std::vector<IlluminationPoint>& points,
                      const std::vector<char>& used, double prior_weight,
                      std::array<double, np * np>& jtj, std::array<double, np>& jtr) {
    jtj.fill(0.0);
    jtr.fill(0.0);
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (used[i] == 0) {
            continue;
        }
        const std::array<double, np> row = jacobian_row(t, points[i].u, points[i].v);
        const double r = falloff_model(t, points[i].u, points[i].v) - points[i].level;
        for (std::size_t a = 0; a < np; ++a) {
            jtr[a] += row[a] * r;
            for (std::size_t b = 0; b < np; ++b) {
                jtj[a * np + b] += row[a] * row[b];
            }
        }
    }
    for (const std::size_t k : {std::size_t{3}, std::size_t{4}}) {
        jtj[k * np + k] += prior_weight;
        jtr[k] += prior_weight * t[k];
    }
}

/// Levenberg-Marquardt from t over the points used.
FalloffParameters levenberg_marquardt(FalloffParameters t,
                                      const std::vector<IlluminationPoint>& points,
                                      const std::vector<char>& used, double prior_weight) {
    double damping = 1e-3;
    double cost = cost_of(t, points, used, prior_weight);
    std::array<double, np * np> jtj{};
    std::array<double, np> jtr{};
    normal_equations(t, points, used, prior_weight, jtj, jtr);
    for (int step = 0; step < most_steps && damping < 1e12; ++step) {
        std::array<double, np * np> a = jtj;
        for (std::size_t k = 0; k < np; ++k) {
            a[k * np + k] += damping * std::max(jtj[k * np + k], 1e-30);
        }
        std::array<double, np> delta{};
        for (std::size_t k = 0; k < np; ++k) {
            delta[k] = -jtr[k];
        }
        if (!solve_linear<np>(a, delta)) {
            damping *= 10.0;
            continue;
        }
        FalloffParameters next = t;
        for (std::size_t k = 0; k < np; ++k) {
            next[k] += delta[k];
        }
        const double next_cost = cost_of(next, points, used, prior_weight);
        if (std::isfinite(next_cost) && next_cost < cost) {
            const double gain = (cost - next_cost) / std::max(cost, 1e-300);
            t = next;
            cost = next_cost;
            damping = std::max(damping * 0.1, 1e-12);
            normal_equations(t, points, used, prior_weight, jtj, jtr);
            if (gain < 1e-12) {
                break;
            }
        } else {
            damping *= 10.0;
        }
    }
    return t;
}

} // namespace

double median_value(std::vector<double> values) {
    std::erase_if(values, [](double value) { return std::isnan(value); });
    if (values.empty()) {
        return nan;
    }
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (n % 2 == 1) {
        return upper;
    }
    return 0.5 * (*std::max_element(values.begin(), middle) + upper);
}

double falloff_model(const FalloffParameters& t, double u, double v) {
    return t[0] * (1.0 + t[1] * u + t[2] * v) * radial(t, u, v).factor;
}

FalloffSolution fit_falloff(const std::vector<IlluminationPoint>& points, double centre_prior) {
    FalloffSolution solution;
    const std::size_t n = points.size();
    const std::size_t fewest = points_per_parameter * np;
    if (n < fewest) {
        return solution;
    }
    // The start: the linear fit level = c0 + c1 u + c2 v + c3 r^2 + c4 r^4 about the image
    // centre.
    std::array<double, 25> xtx{};
    std::array<double, 5> xty{};
    double largest = 0.0;
    for (const IlluminationPoint& point : points) {
        const double r2 = point.u * point.u + point.v * point.v;
        const std::array<double, 5> row{1.0, point.u, point.v, r2, r2 * r2};
        for (std::size_t a = 0; a < 5; ++a) {
            xty[a] += row[a] * point.level;
            for (std::size_t b = 0; b < 5; ++b) {
                xtx[a * 5 + b] += row[a] * row[b];
            }
        }
        largest = std::max(largest, std::abs(point.level));
    }
    FalloffParameters t{};
    if (solve_linear<5>(xtx, xty) && xty[0] != 0.0) {
        t = {xty[0], xty[1] / xty[0], xty[2] / xty[0], 0.0, 0.0, xty[3] / xty[0], xty[4] / xty[0]};
    } else {
        std::vector<double> levels;
        for (const IlluminationPoint& point : points) {
            levels.push_back(point.level);
        }
        t = {median_value(levels), 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    }
    // Differences below the precision of float samples carry no information (as in Gradient
    // Removal).
    const double floor =
        std::max(static_cast<double>(std::numeric_limits<float>::epsilon()) * largest, 1e-300);

    std::vector<char> used(n, 1);
    std::vector<double> residuals(n);
    double scatter = floor;
    const auto update_residuals = [&] {
        for (std::size_t i = 0; i < n; ++i) {
            residuals[i] = points[i].level - falloff_model(t, points[i].u, points[i].v);
        }
    };
    update_residuals();
    double median = 0.0;
    scatter = std::max(robust_scatter(residuals, used, median), floor);
    for (int round = 0; round < rejection_rounds; ++round) {
        const double prior_weight = scatter * scatter / (centre_prior * centre_prior);
        t = levenberg_marquardt(t, points, used, prior_weight);
        update_residuals();
        scatter = std::max(robust_scatter(residuals, used, median), floor);
        std::vector<char> next(n);
        for (std::size_t i = 0; i < n; ++i) {
            next[i] = std::abs(residuals[i] - median) <= rejection_widths * scatter ? 1 : 0;
        }
        // The last fit is kept with the cells it was made with.
        if (round + 1 == rejection_rounds || next == used ||
            static_cast<std::size_t>(std::count(next.begin(), next.end(), 1)) < fewest) {
            break;
        }
        used = std::move(next);
    }
    for (const double value : t) {
        if (!std::isfinite(value)) {
            return solution;
        }
    }

    // For the covariance s^2 (J^T J + prior)^-1 the prior weight uses the residual variance
    // below. The fit uses the square of the robust scatter.
    std::size_t count = 0;
    double sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (used[i] != 0) {
            sum += residuals[i] * residuals[i];
            ++count;
        }
    }
    const double variance = std::max(sum / static_cast<double>(count - np), floor * floor);
    std::array<double, np * np> jtj{};
    std::array<double, np> jtr{};
    normal_equations(t, points, used, variance / (centre_prior * centre_prior), jtj, jtr);
    const auto inverted = inverse<np>(jtj);
    if (!inverted) {
        return solution;
    }
    solution.fitted = true;
    solution.parameters = t;
    for (std::size_t k = 0; k < np * np; ++k) {
        solution.covariance[k] = (*inverted)[k] * variance;
    }
    solution.used = std::move(used);
    solution.scatter = scatter;
    return solution;
}

CorrectionSolution fit_correction(const std::vector<CorrectionPoint>& points) {
    CorrectionSolution solution;
    const std::size_t n = points.size();
    if (n < least_correction_points) {
        return solution;
    }
    double largest = 0.0;
    for (const CorrectionPoint& point : points) {
        largest = std::max(largest, std::abs(point.level));
    }
    const double floor =
        std::max(static_cast<double>(std::numeric_limits<float>::epsilon()) * largest, 1e-300);
    std::vector<char> used(n, 1);
    std::vector<double> residuals(n);
    std::array<double, 4> c{};
    std::array<double, 16> xtx{};
    double scatter = floor;
    for (int round = 0; round < rejection_rounds; ++round) {
        xtx.fill(0.0);
        std::array<double, 4> xty{};
        for (std::size_t i = 0; i < n; ++i) {
            if (used[i] == 0) {
                continue;
            }
            const std::array<double, 4> row{1.0, points[i].x, points[i].u, points[i].v};
            for (std::size_t a = 0; a < 4; ++a) {
                xty[a] += row[a] * points[i].level;
                for (std::size_t b = 0; b < 4; ++b) {
                    xtx[a * 4 + b] += row[a] * row[b];
                }
            }
        }
        if (!solve_linear<4>(xtx, xty)) {
            return solution;
        }
        c = xty;
        for (std::size_t i = 0; i < n; ++i) {
            residuals[i] = points[i].level -
                           (c[0] + c[1] * points[i].x + c[2] * points[i].u + c[3] * points[i].v);
        }
        double median = 0.0;
        scatter = std::max(robust_scatter(residuals, used, median), floor);
        std::vector<char> next(n);
        for (std::size_t i = 0; i < n; ++i) {
            next[i] = std::abs(residuals[i] - median) <= rejection_widths * scatter ? 1 : 0;
        }
        // The last fit is kept with the cells it was made with.
        if (round + 1 == rejection_rounds || next == used ||
            std::count(next.begin(), next.end(), 1) < least_correction_points) {
            break;
        }
        used = std::move(next);
    }
    std::size_t count = 0;
    double sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (used[i] != 0) {
            sum += residuals[i] * residuals[i];
            ++count;
        }
    }
    const double variance = std::max(sum / static_cast<double>(count - 4), floor * floor);
    const auto inverted = inverse<4>(xtx);
    if (!inverted) {
        return solution;
    }
    // How well 1, u and v explain x over the cells used.
    std::array<double, 9> ata{};
    std::array<double, 3> atx{};
    double mean_x = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (used[i] == 0) {
            continue;
        }
        const std::array<double, 3> row{1.0, points[i].u, points[i].v};
        for (std::size_t a = 0; a < 3; ++a) {
            atx[a] += row[a] * points[i].x;
            for (std::size_t b = 0; b < 3; ++b) {
                ata[a * 3 + b] += row[a] * row[b];
            }
        }
        mean_x += points[i].x;
    }
    mean_x /= static_cast<double>(count);
    double total = 0.0;
    double left = 0.0;
    if (solve_linear<3>(ata, atx)) {
        for (std::size_t i = 0; i < n; ++i) {
            if (used[i] == 0) {
                continue;
            }
            const double d = points[i].x - mean_x;
            const double e = points[i].x - (atx[0] + atx[1] * points[i].u + atx[2] * points[i].v);
            total += d * d;
            left += e * e;
        }
    }
    solution.correlation = total > 0.0 ? std::sqrt(std::clamp(1.0 - left / total, 0.0, 1.0)) : 1.0;
    solution.fitted = true;
    solution.coefficients = c;
    for (std::size_t k = 0; k < 16; ++k) {
        solution.covariance[k] = (*inverted)[k] * variance;
    }
    solution.used = std::move(used);
    solution.scatter = scatter;
    return solution;
}

} // namespace starbench::detail
