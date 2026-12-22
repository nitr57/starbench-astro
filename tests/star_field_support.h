// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic star fields for the tests of star measurement and registration: stars with a
// circular or elliptical Gaussian profile integrated over each pixel, on a sky with a gradient,
// with Gaussian noise of a fixed seed (the Box-Muller transform of std::mt19937, which the C++
// standard fixes), and optionally hot pixels and cosmic ray hits. A frame shows the stars of the
// field through a transformation from reference coordinates to frame coordinates, so the true
// transformation of every frame is known.

#pragma once

#include <starbench/image.h>
#include <starbench/registration.h>

#include <array>
#include <cstddef>
#include <functional>
#include <random>
#include <vector>

namespace starbench::test {

/// A star of the field, in reference coordinates (the centre of the top left pixel at 0.5, 0.5).
struct FieldStar {
    double x = 0.0;
    double y = 0.0;
    /// The light of the star in units of the samples times pixels.
    double flux = 0.0;
};

/// count stars spread evenly at random over a region that reaches margin pixels beyond a
/// reference of width x height, with fluxes from a power law between faintest and brightest
/// (many faint stars, few bright ones).
[[nodiscard]] std::vector<FieldStar> star_field(std::size_t width, std::size_t height,
                                                std::size_t count, unsigned seed,
                                                double margin = 40.0, double faintest = 0.2,
                                                double brightest = 20.0);

/// How a frame is made.
struct FrameSettings {
    std::size_t width = 320;
    std::size_t height = 240;
    /// From reference to frame coordinates.
    std::function<std::array<double, 2>(double, double)> transform = [](double x, double y) {
        return std::array<double, 2>{x, y};
    };
    /// The full width at half maximum of the stars, and their elongation and the angle of their
    /// longest axis (radians from the x axis).
    double fwhm = 3.0;
    double elongation = 1.0;
    double angle = 0.0;
    /// Every star's flux and the sky are multiplied by this (the exposure).
    double exposure = 1.0;
    /// The sky: a level and a gradient per pixel along x.
    double sky = 0.1;
    double gradient = 0.0;
    /// The standard deviation of the noise of every pixel.
    double noise = 0.002;
    unsigned seed = 1;
    /// Samples are limited to this value (the white point of the sensor); infinity for none.
    double white_point = 1e30;
    /// Indices of stars of the field left out of this frame.
    std::vector<std::size_t> missing;
    /// Pixels (frame coordinates, whole pixels) set to hot_value.
    std::vector<std::array<std::size_t, 2>> hot_pixels;
    double hot_value = 0.8;
};

/// Renders the stars of the field into a single-channel frame.
[[nodiscard]] Image render_frame(const std::vector<FieldStar>& stars,
                                 const FrameSettings& settings);

/// A function for FrameSettings::transform from a 3 x 3 matrix, as FrameTransform applies it.
[[nodiscard]] std::function<std::array<double, 2>(double, double)>
matrix_transform(const std::array<double, 9>& matrix);

/// The matrix of a similarity about the centre of a width x height reference: the content
/// rotated by degrees (clockwise as shown) and scaled about the centre, then shifted by (dx, dy).
[[nodiscard]] std::array<double, 9> similarity_matrix(std::size_t width, std::size_t height,
                                                      double degrees, double scale, double dx,
                                                      double dy);

/// A frame and its transformation.
struct TransformedFrame {
    Image frame;
    FrameTransform transform;
};

/// The pixels along each side of the result of threshold_frame.
inline constexpr std::size_t threshold_side = 9;

/// A frame of 32 x 32 pixels with a random perspective in which the last place of the numbers
/// decides which samples a kernel of the given radius uses for the middle one of the result's
/// pixels: its source point lies on the middle or the edge of a sample, and the kernel is widened
/// along each axis by 1, 1.5, 2 or another simple fraction, so that samples lie at the end of
/// the kernel or at a whole distance from the point, where its weight is 0, each but for the
/// rounding of the matrix. Many of those samples are brighter than all others, so that the pixel
/// changes with the range of the samples used, and the samples next to the point outshine those
/// further out, so that the kernel overshoots. Every fourth map has a last row that differs
/// from 0, 0, 1 without changing a number, so that every pixel has the same widening.
[[nodiscard]] TransformedFrame threshold_frame(std::mt19937& generator, double radius);

/// The largest distance between the images of the points of a grid over the reference (every 16
/// pixels) under two transformations.
[[nodiscard]] double largest_difference(const FrameTransform& fitted,
                                        const std::array<double, 9>& truth, std::size_t width,
                                        std::size_t height);

} // namespace starbench::test
