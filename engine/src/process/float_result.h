// SPDX-License-Identifier: GPL-3.0-or-later

// Rounding a result computed in double precision to a float sample.

#pragma once

#include <cmath>
#include <limits>

namespace starbench::detail {

/// value rounded to the nearest float, as IEEE 754 rounds: a value too large for a float becomes
/// an infinity of its sign, NaN stays NaN. C++ leaves the conversion of a finite double outside
/// the range of float undefined, so processes whose results can grow beyond it (by multiplying,
/// dividing or adding) convert through this function.
inline float float_result(double value) {
    constexpr auto largest = static_cast<double>(std::numeric_limits<float>::max());
    if (!(std::abs(value) > largest)) {
        return static_cast<float>(value); // in range, or NaN
    }
    // Halfway between the largest float and the next power of two, 2^128: from there on IEEE
    // 754 rounds to infinity (the largest float has an odd significand, so the tie goes up).
    constexpr double overflow = 0x1.ffffffp127;
    const float magnitude = std::abs(value) >= overflow ? std::numeric_limits<float>::infinity()
                                                        : std::numeric_limits<float>::max();
    return value > 0.0 ? magnitude : -magnitude;
}

} // namespace starbench::detail
