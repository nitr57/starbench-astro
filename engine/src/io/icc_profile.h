// SPDX-License-Identifier: GPL-3.0-or-later

// The ICC profiles that exported JPEG files carry (image_export.cpp): sRGB, and grey with the tone
// curve of sRGB, each a small display profile of version 2 made here from the numbers of
// IEC 61966-2-1 alone. No byte of another product's profile is used.
//
// Sources:
// - IEC 61966-2-1:1999, Multimedia systems and equipment - Colour measurement and management -
//   Part 2-1: Default RGB colour space - sRGB: the chromaticities of the primaries (red 0.64,
//   0.33; green 0.30, 0.60; blue 0.15, 0.06), of the white D65 (0.3127, 0.3290) and the tone
//   curve (linear below 0.04045 with slope 1 / 12.92, above it ((V + 0.055) / 1.055)^2.4).
// - International Color Consortium, ICC.1:2001-04, File Format for Color Profiles (version
//   2.4.0), https://www.color.org/ICC_Minor_Revision_for_Web.pdf: the header (section 6.1), the
//   tag table (6.2), the required tags of RGB and of monochrome display profiles (6.3.2.2,
//   6.3.2.1) and the types curveType, textDescriptionType, textType and XYZType (6.5). The
//   profile connection space is XYZ under D50 (X 0.9642, Y 1, Z 0.8249); the media white point
//   of a display, to which the viewer adapts, is that white (annex A.3.1.1), and the colorants
//   are adapted from D65 to D50 with the linear Bradford transformation of annex E.1.2.

#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace starbench::detail {

/// Which profile: three-component sRGB, or grey with the sRGB tone curve.
enum class IccProfileKind { srgb, grey };

/// The profile as the bytes of an ICC file: version 2.4, class display ('mntr'), the data colour
/// space 'RGB ' or 'GRAY', the profile connection space 'XYZ '. Tags: desc, cprt, wtpt (D50) and
/// for sRGB rXYZ, gXYZ, bXYZ and rTRC, gTRC, bTRC (one curve shared by the three), for grey
/// kTRC. The tone curve is a table of icc_curve_points entries. The same bytes every time, so
/// that an export is reproducible.
[[nodiscard]] std::vector<std::byte> icc_profile(IccProfileKind kind);

/// Number of entries of the tone curve's table.
inline constexpr std::size_t icc_curve_points = 1024;

/// The colorants of sRGB adapted to D50, as the profile stores them before rounding: column c is
/// the XYZ of primary c (red, green, blue). Their sum is D50.
[[nodiscard]] std::array<std::array<double, 3>, 3> srgb_colorants_d50();

/// The sRGB tone curve (IEC 61966-2-1): the linear value of the encoded value v in 0..1.
[[nodiscard]] double srgb_to_linear(double v) noexcept;

} // namespace starbench::detail
