// SPDX-License-Identifier: GPL-3.0-or-later

// A small dense linear system, for the least-squares fits of star profiles and of the
// transformations between frames: Gaussian elimination with partial pivoting (G. H. Golub and
// C. F. Van Loan, "Matrix Computations", 4th edition, Johns Hopkins University Press 2013,
// section 3.4), in double precision and a fixed order, so that the result does not depend on
// anything but the numbers.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace starbench::detail {

/// Solves a x = b for a matrix of n x n (row by row) in place: b receives x. Returns false, and
/// leaves b undefined, if the matrix is singular or nearly so (a pivot below 1e-300 or below
/// 1e-14 times the largest magnitude in its column at the start).
template <std::size_t n> bool solve_linear(std::array<double, n * n> a, std::array<double, n>& b) {
    std::array<double, n> scale{};
    for (std::size_t c = 0; c < n; ++c) {
        for (std::size_t r = 0; r < n; ++r) {
            scale[c] = std::max(scale[c], std::abs(a[r * n + c]));
        }
    }
    for (std::size_t k = 0; k < n; ++k) {
        std::size_t pivot = k;
        for (std::size_t r = k + 1; r < n; ++r) {
            if (std::abs(a[r * n + k]) > std::abs(a[pivot * n + k])) {
                pivot = r;
            }
        }
        const double magnitude = std::abs(a[pivot * n + k]);
        if (!(magnitude > 1e-300) || !(magnitude > 1e-14 * scale[k])) {
            return false;
        }
        if (pivot != k) {
            for (std::size_t c = 0; c < n; ++c) {
                std::swap(a[k * n + c], a[pivot * n + c]);
            }
            std::swap(b[k], b[pivot]);
        }
        for (std::size_t r = k + 1; r < n; ++r) {
            const double factor = a[r * n + k] / a[k * n + k];
            if (factor == 0.0) {
                continue;
            }
            for (std::size_t c = k; c < n; ++c) {
                a[r * n + c] -= factor * a[k * n + c];
            }
            b[r] -= factor * b[k];
        }
    }
    for (std::size_t k = n; k-- > 0;) {
        double sum = b[k];
        for (std::size_t c = k + 1; c < n; ++c) {
            sum -= a[k * n + c] * b[c];
        }
        b[k] = sum / a[k * n + k];
    }
    for (std::size_t k = 0; k < n; ++k) {
        if (!std::isfinite(b[k])) {
            return false;
        }
    }
    return true;
}

} // namespace starbench::detail
