// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic of one pixel of the LRGB combination (processes/lrgb_combination.cpp, whose
// header comment gives the method): the transfer curves, kept in small functions of their own so
// that their form can be changed in one place, and the pixel itself, in CIE L*a*b* over sRGB as
// channels/lightness.h defines it.

#pragma once

#include "channels/lightness.h"
#include "process/float_result.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace starbench::detail {

/// The scale of the chroma C* as the transfer sees it: C* / 200, the c of CIE L*c*h* as
/// split_channels writes it (starbench/channels.h), so that 1 lies beyond every colour of sRGB.
inline constexpr double lrgb_chroma_scale = 200.0;

/// The midtones balance curve f(x) = (m - 1) x / ((2m - 1) x - m) on 0 to 1 (the midtone transfer
/// function of the stretches, processes/midtone_transfer.h, without black and white point),
/// continued beyond 0 and 1 along its tangents, f'(0) = (1 - m) / m and f'(1) = m / (1 - m), so
/// that it is defined, continuous and rising everywhere. m = 1/2 is the identity, bit for bit;
/// below 1/2 it raises values inside 0 to 1, above it lowers them. 0 and 1 stay. Requires
/// 0 < m < 1.
[[nodiscard]] inline double midtones_balance(double m, double x) noexcept {
    if (m == 0.5) {
        return x;
    }
    if (x < 0.0) {
        return x * (1.0 - m) / m;
    }
    if (x > 1.0) {
        return 1.0 + (x - 1.0) * m / (1.0 - m);
    }
    return (m - 1.0) * x / ((2.0 * m - 1.0) * x - m);
}

/// The lightness transfer: the midtones balance of L* / 100.
[[nodiscard]] inline double lrgb_lightness_transfer(double m, double lightness) noexcept {
    return 100.0 * midtones_balance(m, lightness / 100.0);
}

/// The saturation transfer: the factor by which a* and b* are multiplied, the midtones balance of
/// C* / 200 divided by C* / 200, so that the hue angle stays. 1 for a grey and for m = 1/2.
[[nodiscard]] inline double lrgb_chroma_factor(double m, double a, double b) noexcept {
    if (m == 0.5) {
        return 1.0;
    }
    const double chroma = std::hypot(a, b) / lrgb_chroma_scale;
    if (!(chroma > 0.0)) {
        return 1.0;
    }
    return midtones_balance(m, chroma) / chroma;
}

/// What one pixel of the combination needs besides its samples.
struct LrgbPixelSettings {
    /// The share of the lightness taken from the luminance image, 0 to 1.
    double luminance_weight = 1.0;
    /// The midtones balances of the lightness and of the saturation, 0 to 1 exclusive.
    double lightness = 0.5;
    double saturation = 0.5;
    /// Whether colours outside the range are brought into it.
    bool keep_in_range = true;
};

/// The colour of a pixel from the colour (r, g, b, sRGB-encoded samples, the weights already
/// applied) and, if has_luminance, the luminance sample l, a grey as replace_lightness takes it
/// (starbench/channels.h). The a* and b* of the colour are taken as they are unless opponent is
/// not null: then it holds a* and b* to take instead (smoothed by the chrominance noise
/// reduction). A sample that is not finite (also in opponent) gives NaN in all three.
[[nodiscard]] inline std::array<float, 3> lrgb_pixel(double r, double g, double b, double l,
                                                     bool has_luminance, const float* opponent,
                                                     const LrgbPixelSettings& settings) noexcept {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) ||
        (has_luminance && !std::isfinite(l)) ||
        (opponent != nullptr && (!std::isfinite(opponent[0]) || !std::isfinite(opponent[1])))) {
        return {nan, nan, nan};
    }
    const double red = srgb_decode(r);
    const double green = srgb_decode(g);
    const double blue = srgb_decode(b);
    const double fx = lab_f(through_green(srgb_to_xyz[0], red, green, blue));
    const double fy = lab_f(through_green(srgb_to_xyz[1], red, green, blue));
    const double fz = lab_f(through_green(srgb_to_xyz[2], red, green, blue));
    // L* = 116 fy - 16 is affine in fy: mixing the lightness is mixing fy.
    double new_fy = fy;
    if (has_luminance) {
        const double w = settings.luminance_weight;
        new_fy = (1.0 - w) * fy + w * lab_f(srgb_decode(l));
    }
    if (settings.lightness != 0.5) {
        new_fy =
            (lrgb_lightness_transfer(settings.lightness, 116.0 * new_fy - 16.0) + 16.0) / 116.0;
    }
    double a = opponent != nullptr ? static_cast<double>(opponent[0]) : 500.0 * (fx - fy);
    double bb = opponent != nullptr ? static_cast<double>(opponent[1]) : 200.0 * (fy - fz);
    const double factor = lrgb_chroma_factor(settings.saturation, a, bb);
    a *= factor;
    bb *= factor;
    const double x = lab_f_inverse(new_fy + a / 500.0);
    const double y = lab_f_inverse(new_fy);
    const double z = lab_f_inverse(new_fy - bb / 200.0);
    std::array<double, 3> linear{through_y(srgb_from_xyz[0], x, y, z),
                                 through_y(srgb_from_xyz[1], x, y, z),
                                 through_y(srgb_from_xyz[2], x, y, z)};
    if (settings.keep_in_range) {
        // 0 to 1, widened to the colour's own samples and to the new luminance, as
        // replace_lightness widens it: a sample outside the range stays possible, the new
        // lightness is never cut.
        move_into_range(linear, y, std::min({0.0, red, green, blue, y}),
                        std::max({1.0, red, green, blue, y}));
    }
    return {float_result(srgb_encode(linear[0])), float_result(srgb_encode(linear[1])),
            float_result(srgb_encode(linear[2]))};
}

/// The luminance of samples as they are, with the BT.709 weights of the matrix: for the ratio
/// method on linear samples.
[[nodiscard]] inline double linear_luminance(double r, double g, double b) noexcept {
    return through_green(srgb_to_xyz[1], r, g, b);
}

/// The pixel by the luminance ratio, for linear samples: the colour (r, g, b, the weights
/// applied) is multiplied by Y' / Y, Y its luminance and Y' that luminance moved the fraction
/// luminance_weight of the way to l, so that its luminance becomes Y' and the ratios of its
/// channels stay. A colour without luminance (Y <= 0) gives the grey Y'. Keep in range as in
/// lrgb_pixel, on the samples themselves. A sample that is not finite gives NaN in all three.
[[nodiscard]] inline std::array<float, 3>
lrgb_ratio_pixel(double r, double g, double b, double l, bool has_luminance,
                 const LrgbPixelSettings& settings) noexcept {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) ||
        (has_luminance && !std::isfinite(l))) {
        return {nan, nan, nan};
    }
    const double y = linear_luminance(r, g, b);
    double new_y = y;
    if (has_luminance) {
        const double w = settings.luminance_weight;
        new_y = (1.0 - w) * y + w * l;
    }
    std::array<double, 3> result{r, g, b};
    if (new_y != y) {
        if (y > 0.0) {
            const double scale = new_y / y;
            result = {r * scale, g * scale, b * scale};
        } else {
            result = {new_y, new_y, new_y};
        }
    }
    if (settings.keep_in_range) {
        move_into_range(result, new_y, std::min({0.0, r, g, b, new_y}),
                        std::max({1.0, r, g, b, new_y}));
    }
    return {float_result(result[0]), float_result(result[1]), float_result(result[2])};
}

} // namespace starbench::detail
