// SPDX-License-Identifier: GPL-3.0-or-later

// The drawings of the program's identity as data: the mark of the application icon and the
// lettering of the logo, as packaging/icons/generate.py reads them from icon.svg and
// logo-on-dark.svg into branding_drawing.cpp. The program draws them as vector paths
// (branding.h), so that they are sharp at every size and pixel ratio without a library for SVG.

#pragma once

#include <QPainterPath>
#include <QRgb>

#include <array>
#include <span>

namespace starbench::app {

/// A path as a stream of numbers: an operation, then its points as x and y. The operations are
/// 0 move to and 1 line to (one point), 2 quadratic (control point and end), 3 cubic (two control
/// points and end) and 4 close (no point).
using PathData = std::span<const float>;

/// The path of the data.
[[nodiscard]] QPainterPath path_of(PathData data);

struct BrandingDrawing {
    // The mark on the icon's grid of 1024 units.

    /// The brightness profile: a line of the width with round caps and joins.
    PathData profile;
    double profile_width = 0.0;
    QRgb profile_colour = 0;
    /// The star on the peak, filled.
    PathData star;
    QRgb star_colour = 0;
    /// The light under the curve: filled with the colour, from the opacity at the top of the
    /// shape to the one at its bottom.
    PathData light;
    QRgb light_colour = 0;
    std::array<double, 2> light_opacity{};
    /// The glow around the star: a disc of the radius, from the opacity at its centre to the one
    /// at its edge.
    std::array<double, 2> glow_centre{};
    double glow_radius = 0.0;
    QRgb glow_colour = 0;
    std::array<double, 2> glow_opacity{};

    // The logo, in the units of its view box.

    /// The view box: left, top, width, height.
    std::array<double, 4> logo_box{};
    /// The mark's place in the logo: the scale and the offsets of x' = s x + dx, y' = s y + dy.
    std::array<double, 3> mark_to_logo{};
    /// "starbench" and "astro", filled.
    PathData name;
    QRgb name_colour = 0;
    PathData descriptor;
    QRgb descriptor_colour = 0;
};

/// The drawings.
[[nodiscard]] const BrandingDrawing& branding_drawing();

} // namespace starbench::app
