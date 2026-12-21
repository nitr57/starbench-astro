// SPDX-License-Identifier: GPL-3.0-or-later

// Conversion between the 0..1 floating-point samples of the image model and stored unsigned
// integers. Every format uses these functions, so that all of them follow the same rules.

#pragma once

#include <starbench/sample_range.h>

#include <cstdint>
#include <limits>
#include <type_traits>

namespace starbench::detail {

/// Full-scale value of an unsigned integer type, as double (255, 65535, ...).
template <typename T>
inline constexpr double full_scale = static_cast<double>(std::numeric_limits<T>::max());

/// Maps a sample from 0..1 to 0..max of T, rounding to the nearest integer. Values below 0 and NaN
/// give 0, values above 1 give the maximum.
template <typename T> [[nodiscard]] constexpr T quantize(float sample) noexcept {
    static_assert(std::is_unsigned_v<T> && sizeof(T) <= 4);
    const auto value = static_cast<double>(sample);
    if (!(value > 0.0)) {
        return 0;
    }
    if (value >= 1.0) {
        return std::numeric_limits<T>::max();
    }
    return static_cast<T>(value * full_scale<T> + 0.5);
}

/// quantize, counting in limited a sample it limits: one outside 0 to 1, without a value or
/// infinite (SaveResult::limited of starbench/image_io.h).
template <typename T>
[[nodiscard]] inline T quantize_counted(float sample, SampleRangeCount& limited) noexcept {
    if (!(sample >= 0.0F && sample <= 1.0F)) {
        limited.count(sample);
    }
    return quantize<T>(sample);
}

/// Maps a stored unsigned integer to 0..1.
template <typename T> [[nodiscard]] constexpr float normalize(T stored) noexcept {
    static_assert(std::is_unsigned_v<T> && sizeof(T) <= 4);
    return static_cast<float>(static_cast<double>(stored) / full_scale<T>);
}

} // namespace starbench::detail
