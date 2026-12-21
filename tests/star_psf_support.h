// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic star fields whose profile changes over the field, for the tests of the star
// measurement and the aberration inspector: Gaussian or Moffat stars integrated over each pixel
// (5 x 5 samples per pixel near the core), with a FWHM, an elongation and a direction that are
// functions of the position, on a flat sky with Gaussian noise of a fixed seed; optionally hot
// pixels, a white point that flattens the brightest stars, and an extended object (an
// elliptical exponential disc, as a galaxy).

#pragma once

#include "star_field_support.h"

#include <starbench/image.h>

#include <array>
#include <cstddef>
#include <functional>
#include <vector>

namespace starbench::test {

/// The profile at a place of the field.
struct ProfileAt {
    /// Geometric mean of the FWHM along the axes, in pixels.
    double fwhm = 3.5;
    /// Longest over shortest axis.
    double elongation = 1.0;
    /// The direction of the longest axis in radians from the x axis towards y.
    double angle = 0.0;
};

/// Normalised field coordinates: from the centre of a width x height image in units of half its
/// diagonal (the corners at distance 1).
[[nodiscard]] std::array<double, 2> field_position(double x, double y, std::size_t width,
                                                   std::size_t height);

struct ProfileFieldSettings {
    std::size_t width = 1024;
    std::size_t height = 768;
    /// Moffat stars with this beta, else Gaussian stars.
    bool moffat = false;
    double beta = 3.5;
    /// The profile at a position (pixels).
    std::function<ProfileAt(double x, double y)> profile = [](double, double) {
        return ProfileAt{};
    };
    double sky = 0.1;
    double noise = 0.002;
    unsigned seed = 7;
    double white_point = 1e30;
    std::vector<std::array<std::size_t, 2>> hot_pixels;
    double hot_value = 0.9;
    /// An extended object: centre, flux, scale length (pixels) and axis ratio; none if its flux
    /// is 0.
    double object_x = 0.0;
    double object_y = 0.0;
    double object_flux = 0.0;
    double object_scale = 12.0;
    double object_ratio = 0.6;
};

/// Renders the stars into a single-channel image.
[[nodiscard]] Image render_profile_field(const std::vector<FieldStar>& stars,
                                         const ProfileFieldSettings& settings);

/// The half flux diameter of a round Moffat profile of a FWHM and beta.
[[nodiscard]] double moffat_hfd(double fwhm, double beta);

/// Adds a sky that rises linearly by rise from the top left corner of a square image of one
/// channel to its bottom right, rise (0.6 x + 0.4 y) / width at pixel x, y, as light pollution or
/// the moon slope it.
void add_sky_slope(Image& image, double rise);

} // namespace starbench::test
