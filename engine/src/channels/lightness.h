// SPDX-License-Identifier: GPL-3.0-or-later

// The lightness of a pixel in CIE L*a*b* over sRGB, and replacing it while the colour stays: the
// arithmetic that replace_lightness and extract_luminance (starbench/channels.h) share, and the
// conversions of the colour spaces of combine_channels and split_channels
// (channels/colour_spaces.h) and the lightness mode of dynamic_range_compression (its transfer
// function and f, with a matrix of its own) build on. The lightness and chroma curves of curves
// use the same conversions.
//
// CIE L*a*b* (CIE 1976) as given in G. Wyszecki and W. S. Stiles, "Color Science", 2nd edition
// (Wiley 1982), section 3.3.9, with the sRGB primaries, white point and transfer function of
// IEC 61966-2-1 (1999). docs/architecture.md, section "Channels", gives the formulas.

#pragma once

#include "process/float_result.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace starbench::detail {

/// The sRGB transfer function of IEC 61966-2-1, from an encoded value to a linear one, extended
/// to negative values by symmetry.
[[nodiscard]] inline double srgb_decode(double value) noexcept {
    const double magnitude = std::abs(value);
    const double linear =
        magnitude <= 0.04045 ? magnitude / 12.92 : std::pow((magnitude + 0.055) / 1.055, 2.4);
    return value < 0.0 ? -linear : linear;
}

/// Its inverse.
[[nodiscard]] inline double srgb_encode(double value) noexcept {
    const double magnitude = std::abs(value);
    const double encoded =
        magnitude <= 0.0031308 ? magnitude * 12.92 : 1.055 * std::pow(magnitude, 1.0 / 2.4) - 0.055;
    return value < 0.0 ? -encoded : encoded;
}

/// The function f of CIE L*a*b* (CIE 15:2004, 8.2.1): the cube root above (6/29)^3, the tangent
/// line below, so that L* = 116 f(Y / Yn) - 16.
inline constexpr double lab_delta = 6.0 / 29.0;
[[nodiscard]] inline double lab_f(double t) noexcept {
    return t > lab_delta * lab_delta * lab_delta ? std::cbrt(t)
                                                 : t / (3.0 * lab_delta * lab_delta) + 4.0 / 29.0;
}
[[nodiscard]] inline double lab_f_inverse(double f) noexcept {
    return f > lab_delta ? f * f * f : 3.0 * lab_delta * lab_delta * (f - 4.0 / 29.0);
}

/// A row of a 3 x 3 matrix applied to colours, as weights of red, green and blue.
struct ColourRow {
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
};

/// The rows of the matrix from linear sRGB to XYZ of IEC 61966-2-1, each divided by the white of
/// the matrix (its row sum: Xn = 0.9505, Yn = 1, Zn = 1.0890, D65 as the standard rounds it), so
/// that every row adds up to 1 and (1, 1, 1) is the white. Written as weights of red and blue: a
/// row (w_r, w_g, w_b) gives w_r R + w_g G + w_b B = G + w_r (R - G) + w_b (B - G), so that a grey
/// pixel R = G = B gives X/Xn = Y/Yn = Z/Zn = G exactly.
inline constexpr double srgb_white_x = 0.4124 + 0.3576 + 0.1805;
inline constexpr double srgb_white_z = 0.0193 + 0.1192 + 0.9505;
inline constexpr std::array<ColourRow, 3> srgb_to_xyz{{
    {0.4124 / srgb_white_x, 0.3576 / srgb_white_x, 0.1805 / srgb_white_x},
    {0.2126, 0.7152, 0.0722},
    {0.0193 / srgb_white_z, 0.1192 / srgb_white_z, 0.9505 / srgb_white_z},
}};

/// The inverse of srgb_to_xyz, computed by cofactors; its rows add up to 1 as well.
[[nodiscard]] constexpr std::array<ColourRow, 3> srgb_from_xyz_rows() {
    const auto& m = srgb_to_xyz;
    const double a = m[0].red, b = m[0].green, c = m[0].blue;
    const double d = m[1].red, e = m[1].green, f = m[1].blue;
    const double g = m[2].red, h = m[2].green, i = m[2].blue;
    const double determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    return {{
        {(e * i - f * h) / determinant, (c * h - b * i) / determinant,
         (b * f - c * e) / determinant},
        {(f * g - d * i) / determinant, (a * i - c * g) / determinant,
         (c * d - a * f) / determinant},
        {(d * h - e * g) / determinant, (b * g - a * h) / determinant,
         (a * e - b * d) / determinant},
    }};
}
inline constexpr std::array<ColourRow, 3> srgb_from_xyz = srgb_from_xyz_rows();

/// A row applied to (R, G, B), through the green: exact for greys.
[[nodiscard]] inline double through_green(const ColourRow& row, double r, double g,
                                          double b) noexcept {
    return g + row.red * (r - g) + row.blue * (b - g);
}

/// The inverse applied to normalised (x, y, z): each row adds up to 1, so a row (p, q, s) gives
/// y + p (x - y) + s (z - y); x = y = z gives y exactly.
[[nodiscard]] inline double through_y(const ColourRow& row, double x, double y, double z) noexcept {
    return y + row.red * (x - y) + row.blue * (z - y);
}

/// f(X/Xn), f(Y/Yn) and f(Z/Zn) of a colour of linear RGB, from which L* = 116 fy - 16,
/// a* = 500 (fx - fy) and b* = 200 (fy - fz).
[[nodiscard]] inline std::array<double, 3> lab_f_of_linear(double r, double g, double b) noexcept {
    return {lab_f(through_green(srgb_to_xyz[0], r, g, b)),
            lab_f(through_green(srgb_to_xyz[1], r, g, b)),
            lab_f(through_green(srgb_to_xyz[2], r, g, b))};
}

/// The colour of linear RGB of normalised X, Y and Z.
[[nodiscard]] inline std::array<double, 3> linear_of_xyz(double x, double y, double z) noexcept {
    return {through_y(srgb_from_xyz[0], x, y, z), through_y(srgb_from_xyz[1], x, y, z),
            through_y(srgb_from_xyz[2], x, y, z)};
}

/// The relative luminance Y of a pixel of sRGB-encoded samples.
[[nodiscard]] inline double pixel_luminance(double red, double green, double blue) noexcept {
    return through_green(srgb_to_xyz[1], srgb_decode(red), srgb_decode(green), srgb_decode(blue));
}

/// The lightness sample of a pixel of sRGB-encoded samples: the sample of the grey that has the
/// pixel's CIE L*, srgb_encode(Y).
[[nodiscard]] inline double pixel_lightness(double red, double green, double blue) noexcept {
    return srgb_encode(pixel_luminance(red, green, blue));
}

/// Brings a colour of linear RGB whose channels leave the range low to high back into it: it
/// moves towards the grey (y, y, y) of its luminance y just far enough, which keeps Y, so L*, and
/// the dominant wavelength (the point moves on the line to the white in the chromaticity
/// diagram), while the saturation drops. A grey outside the range gives the grey; what rounding
/// leaves outside is put on the limit. A colour inside the range stays as it is.
inline void move_into_range(std::array<double, 3>& linear, double y, double low,
                            double high) noexcept {
    const double darkest = std::min({linear[0], linear[1], linear[2]});
    const double brightest = std::max({linear[0], linear[1], linear[2]});
    if (darkest < low || brightest > high) {
        double factor = 1.0;
        if (darkest < low) {
            factor = std::min(factor, y > low ? (y - low) / (y - darkest) : 0.0);
        }
        if (brightest > high) {
            factor = std::min(factor, y < high ? (high - y) / (brightest - y) : 0.0);
        }
        // Rounding may leave a channel a little outside the range, or the factor at 1 for a
        // channel only a rounding error outside it: it is put on the limit.
        for (double& value : linear) {
            value = std::clamp(y + (value - y) * factor, low, high);
        }
    }
}

/// What happens to the colour of a pixel whose lightness is replaced.
enum class ChromaRule {
    /// a* and b* stay: the chroma C* stays, so a darker pixel becomes more saturated.
    keep_chroma,
    /// a* and b* are scaled by the ratio of the new L* to the old one, so that the saturation,
    /// chroma relative to lightness C*/L* (the saturation s_uv = C*_uv / L* of CIE 15:2004,
    /// 8.2.2, taken over to L*a*b*), and the hue angle stay. A pixel without lightness (L* <= 0)
    /// keeps a* and b*; a new L* of 0 or below gives a grey.
    keep_saturation,
};

/// A pixel of sRGB-encoded samples with its lightness replaced: the L* of the pixel moves the
/// fraction strength (0 to 1) of the way to the L* of the grey sample lightness, and a* and b*
/// follow the rule. Where the result lies outside the range 0 to 1 (widened to the pixel's own
/// samples and to lightness), the pixel moves in linear RGB towards the grey of its new
/// luminance just far enough: lightness and dominant wavelength stay, the saturation drops. A NaN
/// or infinite sample or lightness gives NaN in all three.
[[nodiscard]] inline std::array<float, 3> lightness_replaced_pixel(float red, float green,
                                                                   float blue, float lightness,
                                                                   double strength,
                                                                   ChromaRule rule) noexcept {
    if (!std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue) ||
        !std::isfinite(lightness)) {
        constexpr float nan = std::numeric_limits<float>::quiet_NaN();
        return {nan, nan, nan};
    }
    const double r = srgb_decode(red);
    const double g = srgb_decode(green);
    const double b = srgb_decode(blue);
    const double target = srgb_decode(lightness);
    const auto [fx, fy, fz] = lab_f_of_linear(r, g, b);
    // L* = 116 fy - 16 is affine in fy, so mixing the lightness is mixing fy. a* = 500 (fx - fy)
    // and b* = 200 (fy - fz) stay, or are scaled with L*.
    const double new_fy = (1.0 - strength) * fy + strength * lab_f(target);
    double scale = 1.0;
    if (rule == ChromaRule::keep_saturation) {
        const double old_l = 116.0 * fy - 16.0;
        const double new_l = 116.0 * new_fy - 16.0;
        if (old_l > 0.0) {
            scale = std::max(new_l, 0.0) / old_l;
        }
    }
    const double x = lab_f_inverse(new_fy + scale * (fx - fy));
    const double y = lab_f_inverse(new_fy);
    const double z = lab_f_inverse(new_fy + scale * (fz - fy));
    std::array<double, 3> linear = linear_of_xyz(x, y, z);
    // The range the pixel stays in: 0 to 1, widened to its samples.
    move_into_range(linear, y, std::min({0.0, r, g, b, target}), std::max({1.0, r, g, b, target}));
    return {float_result(srgb_encode(linear[0])), float_result(srgb_encode(linear[1])),
            float_result(srgb_encode(linear[2]))};
}

} // namespace starbench::detail
