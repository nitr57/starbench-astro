// SPDX-License-Identifier: GPL-3.0-or-later

// The 3 x 3 matrices of colours that the ICC profiles are made with (icc_profile.cpp) and read
// with (colour_profile.cpp).

#pragma once

#include <array>
#include <cstddef>

namespace starbench::detail {

/// Row by row: matrix[row][column].
using ColourMatrix = std::array<std::array<double, 3>, 3>;
using ColourVector = std::array<double, 3>;

[[nodiscard]] inline ColourVector multiply(const ColourMatrix& m, const ColourVector& v) {
    ColourVector result{};
    for (std::size_t r = 0; r < 3; ++r) {
        result[r] = m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2];
    }
    return result;
}

[[nodiscard]] inline ColourMatrix multiply(const ColourMatrix& a, const ColourMatrix& b) {
    ColourMatrix result{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            result[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
        }
    }
    return result;
}

[[nodiscard]] inline double determinant(const ColourMatrix& m) {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
           m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

/// The inverse by cofactors; the determinant must not be 0.
[[nodiscard]] inline ColourMatrix inverse(const ColourMatrix& m) {
    const double d = determinant(m);
    ColourMatrix result{};
    result[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / d;
    result[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / d;
    result[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / d;
    result[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / d;
    result[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / d;
    result[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / d;
    result[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / d;
    result[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / d;
    result[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / d;
    return result;
}

/// The white of the profile connection space, D50 (ICC.1:2001-04, 6.1.13 and annex A.1).
inline constexpr ColourVector profile_white{0.9642, 1.0, 0.8249};

} // namespace starbench::detail
