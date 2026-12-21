// SPDX-License-Identifier: GPL-3.0-or-later

// The components of a pixel in the colour spaces of combine_channels and split_channels
// (starbench/channels.h, which states the mapping of every component to 0 to 1), and back.
//
// HSV is the hexcone model of A. R. Smith, "Color gamut transform pairs", Computer Graphics
// (SIGGRAPH '78 Proceedings) 12(3), 1978, pp. 12-19, on the samples as they are. HSI is the model
// of R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd edition (Pearson 2008),
// section 6.2.3, with its piecewise inverse by sectors of 120 degrees. CIE XYZ, L*a*b* and L*C*h
// follow CIE 15:2004, "Colorimetry", 3rd edition, section 8.2.1 (L*, a*, b*, C*ab, hab), over the
// sRGB primaries, D65 white and transfer function of IEC 61966-2-1 (1999), with the matrix, its
// normalisation to the white and the function f of channels/lightness.h, so that these spaces
// describe colours exactly as replace_lightness does.

#pragma once

#include "channels/lightness.h"

#include <starbench/channels.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>

namespace starbench::detail {

using ColourTriple = std::array<double, 3>;

/// The scale of a* and b* (0.5 + a* / 256) and of the chroma (C* / 200) as components.
inline constexpr double lab_opponent_scale = 256.0;
inline constexpr double lch_chroma_scale = 200.0;

/// The fraction of a turn a value of turns stands for: from 0 up to but not including 1.
[[nodiscard]] inline double turn_fraction(double turns) noexcept {
    const double fraction = turns - std::floor(turns);
    // A value just below a whole turn may round to 1 in the subtraction.
    return fraction < 1.0 ? fraction : 0.0;
}

/// The index of the hue among the components of a space, if it has one.
[[nodiscard]] constexpr std::optional<std::size_t> hue_component(ColourSpace space) noexcept {
    switch (space) {
    case ColourSpace::hsv:
    case ColourSpace::hsi:
        return 0;
    case ColourSpace::lch:
        return 2;
    case ColourSpace::rgb:
    case ColourSpace::xyz:
    case ColourSpace::lab:
        break;
    }
    return std::nullopt;
}

// --- HSV and HSI, on the samples as they are ----------------------------------------------------

/// Smith's hexcone: V the largest sample, S the spread relative to V, H the position on the
/// hexagon in sixths of a turn from red.
[[nodiscard]] inline ColourTriple hsv_from_rgb(double r, double g, double b) noexcept {
    const double value = std::max({r, g, b});
    const double chroma = value - std::min({r, g, b});
    const double saturation = value > 0.0 ? chroma / value : 0.0;
    double hue = 0.0;
    if (chroma > 0.0) {
        if (r == value) {
            hue = (g - b) / chroma;
        } else if (g == value) {
            hue = 2.0 + (b - r) / chroma;
        } else {
            hue = 4.0 + (r - g) / chroma;
        }
    }
    return {turn_fraction(hue / 6.0), saturation, value};
}

/// Smith's inverse: the sector i of the hexagon and the fraction f within it give the samples
/// V, V (1 - S), V (1 - S f) and V (1 - S (1 - f)) in the order of the sector.
[[nodiscard]] inline ColourTriple rgb_from_hsv(double hue, double saturation,
                                               double value) noexcept {
    const double position = turn_fraction(hue) * 6.0;
    const double sector = std::min(std::floor(position), 5.0);
    const double f = position - sector;
    const double p = value * (1.0 - saturation);
    const double q = value * (1.0 - saturation * f);
    const double t = value * (1.0 - saturation * (1.0 - f));
    switch (static_cast<int>(sector)) {
    case 0:
        return {value, t, p};
    case 1:
        return {q, value, p};
    case 2:
        return {p, value, t};
    case 3:
        return {p, q, value};
    case 4:
        return {t, p, value};
    default:
        return {value, p, q};
    }
}

/// HSI of Gonzalez and Woods. Their hue is theta = arccos(((r - g) + (r - b)) / 2 /
/// sqrt((r - g)^2 + (r - b)(g - b))) where b <= g, and a full turn minus theta elsewhere; the
/// same angle is atan2(sqrt(3) (g - b) / 2, ((r - g) + (r - b)) / 2), since the squares of the two
/// arguments add up to the square of the denominator: it is computed so, without the loss of
/// precision of arccos near 0 and a half turn.
[[nodiscard]] inline ColourTriple hsi_from_rgb(double r, double g, double b) noexcept {
    const double intensity = (r + g + b) / 3.0;
    const double darkest = std::min({r, g, b});
    const double saturation = intensity > 0.0 ? 1.0 - darkest / intensity : 0.0;
    double hue = 0.0;
    if (std::max({r, g, b}) > darkest) {
        hue =
            std::atan2(std::numbers::sqrt3 * (g - b), (r - g) + (r - b)) / (2.0 * std::numbers::pi);
    }
    return {turn_fraction(hue), saturation, intensity};
}

/// Their inverse, by sectors of a third of a turn: within a sector the angle H from its start
/// gives the sample of its first primary I (1 + S cos H / cos(60 degrees - H)), the sample
/// before it I (1 - S), and the third 3 I minus the other two.
[[nodiscard]] inline ColourTriple rgb_from_hsi(double hue, double saturation,
                                               double intensity) noexcept {
    const double position = turn_fraction(hue) * 3.0;
    const double sector = std::min(std::floor(position), 2.0);
    const double angle = (position - sector) * (2.0 * std::numbers::pi / 3.0);
    const double low = intensity * (1.0 - saturation);
    const double high =
        intensity * (1.0 + saturation * std::cos(angle) / std::cos(std::numbers::pi / 3.0 - angle));
    const double third = 3.0 * intensity - (low + high);
    switch (static_cast<int>(sector)) {
    case 0:
        return {high, third, low};
    case 1:
        return {low, high, third};
    default:
        return {third, low, high};
    }
}

// --- CIE XYZ, L*a*b*, L*C*h, over decoded sRGB --------------------------------------------------

/// X / Xn, Y / Yn, Z / Zn of a pixel of sRGB-encoded samples; a grey gives its decoded sample
/// three times, exactly.
[[nodiscard]] inline ColourTriple xyz_from_rgb(double r, double g, double b) noexcept {
    const double red = srgb_decode(r);
    const double green = srgb_decode(g);
    const double blue = srgb_decode(b);
    return {through_green(srgb_to_xyz[0], red, green, blue),
            through_green(srgb_to_xyz[1], red, green, blue),
            through_green(srgb_to_xyz[2], red, green, blue)};
}

/// L*, a*, b* (CIE 15:2004, 8.2.1) of normalised XYZ.
[[nodiscard]] inline ColourTriple lab_from_xyz(const ColourTriple& xyz) noexcept {
    const double fx = lab_f(xyz[0]);
    const double fy = lab_f(xyz[1]);
    const double fz = lab_f(xyz[2]);
    return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

/// Normalised XYZ from L*, a*, b* (not scaled as components).
[[nodiscard]] inline ColourTriple xyz_from_lab(double lightness, double a, double b) noexcept {
    const double fy = (lightness + 16.0) / 116.0;
    return {lab_f_inverse(fy + a / 500.0), lab_f_inverse(fy), lab_f_inverse(fy - b / 200.0)};
}

/// How far outside the range a sample may lie by the rounding of the components to float alone:
/// a few units in the last place of a float near 1, amplified by the conversions (the inverse
/// sRGB matrix, the cube of L*a*b*). Such a sample is put on the limit. Moving the colour towards
/// its grey instead would spread the rounding error of a bright colour on the edge of the range,
/// such as the yellow (1, 1, 0), to its dark channel, multiplied by Y / (1 - Y) and by the slope
/// 12.92 of the sRGB encoding near 0.
inline constexpr double rounding_slack = 0x1p-18;

/// Puts samples at most rounding_slack outside the range low to high on the limit.
inline void clamp_rounding(ColourTriple& values, double low, double high) noexcept {
    for (double& value : values) {
        if (value < low && value >= low - rounding_slack) {
            value = low;
        } else if (value > high && value <= high + rounding_slack) {
            value = high;
        }
    }
}

/// A colour of linear RGB with the luminance y brought into the range as combine_channels states
/// it, and encoded.
[[nodiscard]] inline ColourTriple encoded_in_range(ColourTriple linear, double y) noexcept {
    const double low = std::min(0.0, y);
    const double high = std::max(1.0, y);
    clamp_rounding(linear, low, high);
    move_into_range(linear, y, low, high);
    return {srgb_encode(linear[0]), srgb_encode(linear[1]), srgb_encode(linear[2])};
}

/// The colour of normalised XYZ as sRGB-encoded samples, brought into the range.
[[nodiscard]] inline ColourTriple rgb_from_xyz(const ColourTriple& xyz) noexcept {
    const double y = xyz[1];
    return encoded_in_range({through_y(srgb_from_xyz[0], xyz[0], y, xyz[2]),
                             through_y(srgb_from_xyz[1], xyz[0], y, xyz[2]),
                             through_y(srgb_from_xyz[2], xyz[0], y, xyz[2])},
                            y);
}

/// Samples computed in the encoded values (HSV, HSI) brought into the range: unchanged if they lie
/// in 0 to 1 (after clamp_rounding), else moved in linear RGB as rgb_from_xyz moves them.
[[nodiscard]] inline ColourTriple samples_in_range(ColourTriple samples) noexcept {
    clamp_rounding(samples, 0.0, 1.0);
    if (std::all_of(samples.begin(), samples.end(),
                    [](double value) { return value >= 0.0 && value <= 1.0; })) {
        return samples;
    }
    const ColourTriple linear{srgb_decode(samples[0]), srgb_decode(samples[1]),
                              srgb_decode(samples[2])};
    return encoded_in_range(linear, through_green(srgb_to_xyz[1], linear[0], linear[1], linear[2]));
}

// --- Both ways ----------------------------------------------------------------------------------

/// The components of a pixel in a space other than RGB, from its finite samples.
[[nodiscard]] inline ColourTriple colour_components(ColourSpace space, double r, double g,
                                                    double b) noexcept {
    switch (space) {
    case ColourSpace::hsv:
        return hsv_from_rgb(r, g, b);
    case ColourSpace::hsi:
        return hsi_from_rgb(r, g, b);
    case ColourSpace::xyz:
        return xyz_from_rgb(r, g, b);
    case ColourSpace::lab: {
        const ColourTriple lab = lab_from_xyz(xyz_from_rgb(r, g, b));
        return {lab[0] / 100.0, 0.5 + lab[1] / lab_opponent_scale,
                0.5 + lab[2] / lab_opponent_scale};
    }
    case ColourSpace::lch: {
        const ColourTriple lab = lab_from_xyz(xyz_from_rgb(r, g, b));
        const double chroma = std::hypot(lab[1], lab[2]);
        const double hue =
            chroma > 0.0 ? std::atan2(lab[2], lab[1]) / (2.0 * std::numbers::pi) : 0.0;
        return {lab[0] / 100.0, chroma / lch_chroma_scale, turn_fraction(hue)};
    }
    case ColourSpace::rgb:
        break;
    }
    return {r, g, b};
}

/// The sRGB-encoded samples finite components of a space other than RGB describe, in the range
/// as combine_channels states it.
[[nodiscard]] inline ColourTriple colour_from_components(ColourSpace space, double first,
                                                         double second, double third) noexcept {
    switch (space) {
    case ColourSpace::hsv:
        return samples_in_range(rgb_from_hsv(first, second, third));
    case ColourSpace::hsi:
        return samples_in_range(rgb_from_hsi(first, second, third));
    case ColourSpace::xyz:
        return rgb_from_xyz({first, second, third});
    case ColourSpace::lab:
        return rgb_from_xyz(xyz_from_lab(100.0 * first, (second - 0.5) * lab_opponent_scale,
                                         (third - 0.5) * lab_opponent_scale));
    case ColourSpace::lch: {
        const double chroma = second * lch_chroma_scale;
        const double angle = turn_fraction(third) * (2.0 * std::numbers::pi);
        return rgb_from_xyz(
            xyz_from_lab(100.0 * first, chroma * std::cos(angle), chroma * std::sin(angle)));
    }
    case ColourSpace::rgb:
        break;
    }
    return {first, second, third};
}

} // namespace starbench::detail
