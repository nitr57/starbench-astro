// SPDX-License-Identifier: GPL-3.0-or-later

// The kernels with which registration resamples a frame (resample_frame, starbench/
// registration.h): those of sampling/interpolation.h, with the sine of the Lanczos-3 kernel and
// the widening of the kernel computed by additions, multiplications, divisions and one square
// root alone, in a fixed order. The sine and the hypotenuse of the C++ library differ between
// libraries and have no counterpart on a GPU device; these operations are rounded alike
// everywhere, so that frames/resampling.comp gives the CPU's results bit for bit.
// docs/architecture.md ("Resampling") says how much they differ from the library's.
//
// The last place of the widening matters wherever the kernel's end meets a sample, at widenings
// such as 1, 4/3, 1.5 and 2 and source points on the middle or the edge of a sample: one unit
// more gives that sample a weight of some 1e-17 instead of none, and its value then counts for
// the range the pixel is clamped to; one unit below 2 the ringing limit takes fewer samples.
// Pixels change visibly by either. So everything that must choose the same samples takes
// resampling_widening: registration on both sides and drizzle's first result
// (frames/drizzle_geometry.cpp).

#pragma once

#include "sampling/interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace starbench::detail {

/// The Taylor coefficients of sin(pi r) / r in powers of r^2: (-1)^k pi^(2k+1) / (2k+1)!. For
/// |r| <= 1/2 the next term is below 2^-60 of the sum.
inline constexpr std::array<double, 11> half_turn_sine_coefficients{
    3.141592653589793,       -5.16771278004997,       2.5501640398773455,
    -0.5992645293207921,     0.08214588661112823,     -0.0073704309457143504,
    0.00046630280576761255,  -2.1915353447830217e-05, 7.952054001475513e-07,
    -2.2948428997269873e-08, 5.392664662608129e-10};
/// The doubles nearest to pi and 1/3.
inline constexpr double resampling_pi = 3.141592653589793;
inline constexpr double resampling_third = 1.0 / 3.0;

/// Where samples are missing, the finite ones make up a pixel if their weights sum to at least
/// this, else the nearest one does: a quarter, less more than the rounding of the sums, some
/// 1e-16. A source point on the corner of a sample with samples on one side only along both axes
/// leaves a quarter exactly, and without the allowance the last place of the sines would decide
/// there, differently for registration and drizzle's first result.
inline constexpr double least_known_weight = 0.25 - 0x1p-49;

/// sin(pi r) for |r| <= 1/2, within 4 units in the last place.
inline double half_turn_sine(double r) {
    const double z = r * r;
    double sum = half_turn_sine_coefficients.back();
    for (std::size_t k = half_turn_sine_coefficients.size() - 1; k-- > 0;) {
        sum = sum * z + half_turn_sine_coefficients[k];
    }
    return sum * r;
}

/// The Lanczos-3 kernel 3 sin(pi a) sin(pi a / 3) / (pi a)^2, a = |t|, with both sines taken
/// from the distance of their angle to the nearest multiple of pi.
inline double resampling_lanczos3(double t) {
    const double a = std::abs(t);
    if (a >= 3.0) {
        return 0.0;
    }
    if (a == 0.0) {
        return 1.0;
    }
    const double whole = a < 1.0 ? 0.0 : (a < 2.0 ? 1.0 : 2.0);
    const double f = a - whole;
    if (f == 0.0) {
        return 0.0;
    }
    double sine = half_turn_sine(f <= 0.5 ? f : 1.0 - f);
    if (whole == 1.0) {
        sine = -sine;
    }
    const double u = a * resampling_third;
    const double third = half_turn_sine(u <= 0.5 ? u : 1.0 - u);
    const double x = resampling_pi * a;
    return 3.0 * sine * third / (x * x);
}

/// From this square of the widening on, far beyond any use, the library computes it.
inline constexpr double most_widening_square = 0x1p1000;

/// The widening of the kernel along an axis of the source whose coordinate changes by a and b per
/// pixel of the result: max(1, sqrt(a^2 + b^2)), the root within one unit in the last place, by the
/// corrected hypotenuse of C. F. Borges, "An Improved Algorithm for hypot(a,b)" (arXiv:1904.09481,
/// 2019), without a fused multiplication and addition: the rounded root h of the rounded sum less
/// (h^2 - a^2 - b^2) / 2h, that excess formed from the exact difference of h and one side. The
/// GNU C library computes std::hypot by the same operations where it is built without that
/// instruction, as for x86-64, so there both are the same number, bit for bit
/// (tests/resampling_gpu_test.cpp). Where the sum rounds to less than 1 the root cannot reach the
/// next number above 1.
inline double resampling_widening(double a, double b) {
    const double longer = std::max(std::abs(a), std::abs(b));
    const double shorter = std::min(std::abs(a), std::abs(b));
    const double square = longer * longer + shorter * shorter;
    if (square < 1.0) {
        return 1.0;
    }
    if (!(square < most_widening_square)) {
        return std::max(1.0, std::hypot(a, b));
    }
    // IEEE 754 rounds the square root correctly, as the operations above.
    const double root = std::sqrt(square);
    double first = 0.0;
    double second = 0.0;
    if (root <= 2.0 * shorter) {
        const double rest = root - shorter;
        first = longer * (2.0 * rest - longer);
        second = (rest - 2.0 * (longer - shorter)) * rest;
    } else {
        const double rest = root - longer;
        first = 2.0 * rest * (longer - 2.0 * shorter);
        second = (4.0 * rest - shorter) * shorter + rest * rest;
    }
    return std::max(1.0, root - (first + second) / (2.0 * root));
}

/// axis_taps (sampling/interpolation.h) with resampling_lanczos3 as the Lanczos-3 kernel.
inline void resampling_taps(Interpolation interpolation, double q, double widen, std::size_t size,
                            Taps& taps) {
    if (interpolation == Interpolation::lanczos3) {
        kernel_taps(&resampling_lanczos3, kernel_radius(interpolation), q, widen, size, taps);
    } else {
        axis_taps(interpolation, q, widen, size, taps);
    }
}

} // namespace starbench::detail
