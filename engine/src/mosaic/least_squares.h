// SPDX-License-Identifier: GPL-3.0-or-later

// The small dense least-squares tools of the joint solutions of a mosaic (mosaic/match.cpp,
// mosaic/placement.cpp): normal equations of a few unknowns per field, their Cholesky solution
// with the diagonal of the inverse for the standard errors, the weights of an iteratively
// reweighted solution (Huber's, then Tukey's biweight) and robust statistics. The systems hold a
// few unknowns per field of a mosaic, so a dense solution is far faster than any setting-up of a
// sparse one.
//
// Sources of the weights: P. J. Huber, "Robust estimation of a location parameter", Annals of
// Mathematical Statistics 35 (1964), 73-101; A. E. Beaton and J. W. Tukey, "The fitting of power
// series, meaning polynomials, illustrated on band-spectroscopic data", Technometrics 16 (1974),
// 147-185.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace starbench::detail::solve {

/// Huber's and Tukey's tuning constants.
inline constexpr double huber_k = 2.0;
inline constexpr double tukey_c = 4.685;

/// The rounds of the reweighting after the first, unweighted one: two of Huber's, then Tukey's.
inline constexpr std::size_t reweighting_rounds = 6;

/// The median (the mean of the middle two for an even count); NaN for none.
[[nodiscard]] inline double median_of(std::vector<double> values) {
    if (values.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    const double upper = values[middle];
    if (values.size() % 2 == 1) {
        return upper;
    }
    const double lower =
        *std::max_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle));
    return (lower + upper) / 2.0;
}

/// 1.4826 times the median absolute value.
[[nodiscard]] inline double robust_scale(const std::vector<double>& values) {
    std::vector<double> absolute;
    absolute.reserve(values.size());
    for (const double value : values) {
        absolute.push_back(std::abs(value));
    }
    return 1.4826 * median_of(std::move(absolute));
}

/// The basis of a second-degree surface at (u, w): 1, u, w, u^2, u w, w^2.
[[nodiscard]] inline std::array<double, 6> basis(double u, double w) {
    return {1.0, u, w, u * u, u * w, w * w};
}

/// A symmetric positive definite system of n unknowns, row by row.
struct Normal {
    std::size_t n = 0;
    std::vector<double> a;
    std::vector<double> b;

    explicit Normal(std::size_t size) : n(size), a(size * size, 0.0), b(size, 0.0) {}

    /// Adds w (sum_i c_i x_{k_i} - y)^2.
    void add(std::span<const std::size_t> columns, std::span<const double> coefficients, double y,
             double w) {
        for (std::size_t i = 0; i < columns.size(); ++i) {
            b[columns[i]] += w * coefficients[i] * y;
            for (std::size_t j = 0; j < columns.size(); ++j) {
                a[columns[i] * n + columns[j]] += w * coefficients[i] * coefficients[j];
            }
        }
    }
};

/// The Cholesky factor of a (lower, in place); false where a is not positive definite.
[[nodiscard]] inline bool cholesky(std::vector<double>& a, std::size_t n) {
    for (std::size_t j = 0; j < n; ++j) {
        double d = a[j * n + j];
        for (std::size_t k = 0; k < j; ++k) {
            d -= a[j * n + k] * a[j * n + k];
        }
        if (!(d > 0.0) || !std::isfinite(d)) {
            return false;
        }
        const double root = std::sqrt(d);
        a[j * n + j] = root;
        for (std::size_t i = j + 1; i < n; ++i) {
            double s = a[i * n + j];
            for (std::size_t k = 0; k < j; ++k) {
                s -= a[i * n + k] * a[j * n + k];
            }
            a[i * n + j] = s / root;
        }
    }
    return true;
}

/// Solves L L^T x = b in place.
inline void cholesky_solve(const std::vector<double>& l, std::size_t n, std::vector<double>& b) {
    for (std::size_t i = 0; i < n; ++i) {
        double s = b[i];
        for (std::size_t k = 0; k < i; ++k) {
            s -= l[i * n + k] * b[k];
        }
        b[i] = s / l[i * n + i];
    }
    for (std::size_t i = n; i-- > 0;) {
        double s = b[i];
        for (std::size_t k = i + 1; k < n; ++k) {
            s -= l[k * n + i] * b[k];
        }
        b[i] = s / l[i * n + i];
    }
}

/// The solution of a system and the diagonal of its inverse; empty where it is singular.
struct Solved {
    std::vector<double> x;
    std::vector<double> variance;
};

/// Solves the system for its own right-hand side and, if given, for further ones (each solved in
/// place), with the diagonal of the inverse if asked.
[[nodiscard]] inline Solved solve(const Normal& normal, bool with_variance,
                                  std::span<std::vector<double>> more = {}) {
    Solved solved;
    if (normal.n == 0) {
        return solved;
    }
    std::vector<double> l = normal.a;
    if (!cholesky(l, normal.n)) {
        return solved;
    }
    solved.x = normal.b;
    cholesky_solve(l, normal.n, solved.x);
    for (std::vector<double>& other : more) {
        cholesky_solve(l, normal.n, other);
    }
    if (with_variance) {
        solved.variance.assign(normal.n, 0.0);
        std::vector<double> unit(normal.n);
        for (std::size_t i = 0; i < normal.n; ++i) {
            std::fill(unit.begin(), unit.end(), 0.0);
            unit[i] = 1.0;
            cholesky_solve(l, normal.n, unit);
            solved.variance[i] = unit[i];
        }
    }
    return solved;
}

/// The weight of a standardised residual in round `round` (from 0) of the reweighting after the
/// first: Huber's in the first two, Tukey's biweight after.
[[nodiscard]] inline double robust_weight(double t, std::size_t round) {
    const double a = std::abs(t);
    if (round < 2) {
        return a <= huber_k ? 1.0 : huber_k / a;
    }
    if (a >= tukey_c) {
        return 0.0;
    }
    const double q = 1.0 - (a / tukey_c) * (a / tukey_c);
    return q * q;
}

} // namespace starbench::detail::solve
