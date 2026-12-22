// SPDX-License-Identifier: GPL-3.0-or-later

// The kernels with which registration resamples a frame (resample_frame, starbench/
// registration.h): those of sampling/interpolation.h, with the sine of the Lanczos-3 kernel and,
// under a perspective, the root of the widening computed by additions, multiplications and
// divisions alone, in a fixed order. The sine of the C++ library differs between libraries and has
// no counterpart on a GPU device; these operations are rounded alike everywhere, so that
// frames/resampling.comp gives the CPU's results bit for bit. docs/architecture.md ("Resampling")
// says how much they differ from the library's.
//
// The last place of the widening matters at 2: from there on the ringing limit takes more samples,
// so a reduction by two whose widening comes out one unit below 2 has visibly different pixels.
// There, and wherever the CPU computes it for the device, the widening is the library's.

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

/// The inverse root of t in [1, 4) begins at first - slope t, within 9 % of it, and takes this
/// many steps of Newton's method, which square the error each time.
inline constexpr double inverse_root_first = 1.066;
inline constexpr double inverse_root_slope = 0.152;
inline constexpr int inverse_root_steps = 5;

/// The squares of the widening between which the fixed sequence computes it. Up to the first it is
/// 1, and from the second on, a little below 2^2, the library's: the device leaves frames that
/// reach a widening of 2 to the CPU, and at 2 itself the ringing limit's samples change, where
/// drizzle's first result, which takes the library's root, must have the same.
inline constexpr double least_widening_square = 1.0 - 0x1p-40;
inline constexpr double most_widening_square = 4.0 - 0x1p-40;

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

/// The widening of the kernel along an axis of the source whose coordinate changes by a and b per
/// pixel of the result: max(1, sqrt(a^2 + b^2)), by the library.
inline double library_widening(double a, double b) { return std::max(1.0, std::hypot(a, b)); }

/// library_widening by the fixed sequence, for a map with a perspective, whose widening the device
/// computes for every pixel itself. The root from Newton's method, within 4 units in the last
/// place, is corrected by the difference of its square to a^2 + b^2, computed as the product
/// (root - longer) (root + longer) less the other square, whose first factor is exact. That leaves
/// less than one unit, and none where a or b is 0 (tests/resampling_gpu_test.cpp).
inline double resampling_widening(double a, double b) {
    const double t = a * a + b * b;
    if (t <= least_widening_square) {
        return 1.0;
    }
    if (!(t < most_widening_square)) {
        return library_widening(a, b);
    }
    double y = inverse_root_first - inverse_root_slope * t;
    for (int k = 0; k < inverse_root_steps; ++k) {
        y = y * (1.5 - 0.5 * t * y * y);
    }
    const double root = t * y;
    const double longer = std::max(std::abs(a), std::abs(b));
    const double shorter = std::min(std::abs(a), std::abs(b));
    const double excess = (root - longer) * (root + longer) - shorter * shorter;
    const double corrected = root - excess * (0.5 * y);
    return corrected < 1.0 ? 1.0 : corrected;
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
