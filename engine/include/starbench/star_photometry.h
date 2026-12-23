// SPDX-License-Identifier: GPL-3.0-or-later

// Photometry of stars at given positions, channel by channel: for each position (from catalogue
// stars projected into the image) the star found there, its centre, and in every channel the
// light of the star above the local background with its uncertainty, and whether it is
// saturated, blended with a neighbour or cut by the edge of the image.
//
// The stars of the image are found and fitted as measure_stars finds and fits them
// (starbench/star_measurement.h): the fit of an elliptical Gaussian to the brightness plane gives
// each star's centre, size and whether its top is flat. A position takes the fitted star nearest
// to it within the search radius. The fluxes are measured in a circular aperture of the same
// radius for all stars (a multiple of their median FWHM, so that every star loses the same share
// of its light in a channel), less the background from an annulus around it;
// docs/methods/aperture-photometry.md gives the radii, the uncertainty and the flags.
//
// Coordinates are those of starbench/star_measurement.h: the centre of the top left pixel is at
// (0.5, 0.5).
//
//     const std::vector<starbench::StarPosition> positions{{120.3, 88.9}, {431.0, 12.5}};
//     const starbench::StarPhotometryResult result =
//         starbench::measure_star_fluxes(image, positions);
//     for (const starbench::StarPhotometry& star : result.stars) {
//         if (star.usable()) { /* star.flux[0], star.flux[1], star.flux[2] ... */ }
//     }

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <span>
#include <vector>

namespace starbench {

/// A position in the image where a star is expected.
struct StarPosition {
    double x = 0.0;
    double y = 0.0;
};

/// How stars are measured.
struct StarPhotometryOptions {
    /// How far, in pixels, the centre of the star found may lie from the given position. From
    /// 0.5 to 50.
    double search_radius = 3.0;
    /// The radius of the aperture in median FWHMs of the stars. From 1 to 5. Two FWHMs hold all
    /// but 2^-16 of the light of a Gaussian star.
    double aperture = 2.0;
    /// The background annulus from inner to outer, in median FWHMs; inner at least aperture,
    /// outer above inner, at most 20.
    double annulus_inner = 3.0;
    double annulus_outer = 5.0;
    /// The sample value at which the sensor clips: a star with a pixel at or above it in its
    /// aperture is saturated. 0 recognises saturated stars by their flat top only.
    double saturation_level = 0.0;
    /// Electrons per unit of the samples, for the photon noise of the star in the uncertainty; 0
    /// when unknown, which leaves it out (the uncertainty is then that of the background only).
    double gain = 0.0;
    /// Which spots count as stars, as measure_stars's options.
    double faintest = 5.0;
    double largest = 16.0;
};

/// One star: what was found at one given position.
struct StarPhotometry {
    /// The given position.
    double given_x = 0.0;
    double given_y = 0.0;
    /// The centre of the star found; the given position if none was found.
    double x = 0.0;
    double y = 0.0;
    /// The FWHM of the star found in pixels; 0 if none was found.
    double fwhm = 0.0;
    /// Per channel of the image: the light of the star above the background (sample units times
    /// pixels), its standard deviation, the background level per pixel and the signal to noise
    /// ratio. NaN where the star was not measured (not found, or a pixel of its aperture has no
    /// value).
    std::vector<double> flux;
    std::vector<double> uncertainty;
    std::vector<double> background;
    std::vector<double> signal_to_noise;
    /// A star was found within the search radius.
    bool found = false;
    /// The star's top is flat in the brightness plane or in a channel, or reaches the given
    /// saturation level.
    bool saturated = false;
    /// Another star found, of at least a hundredth of this one's flux, lies with its centre
    /// within the aperture radius plus 1.5 FWHM; another given position took the same star; or
    /// the star is more elongated than the median of the stars by more than 0.3 (two stars
    /// found as one).
    bool blended = false;
    /// The aperture is not wholly inside the image or has a pixel without a value, or fewer than
    /// 20 pixels of the annulus have one.
    bool edge = false;

    /// Found, measured in every channel, and neither saturated, blended nor at the edge.
    [[nodiscard]] bool usable() const noexcept;
};

/// The stars at all given positions.
struct StarPhotometryResult {
    /// One per given position, in their order.
    std::vector<StarPhotometry> stars;
    /// Positions where a star was found.
    std::size_t found = 0;
    /// The median FWHM of the unsaturated stars found at the positions (of all stars of the image
    /// if fewer than 3 are), and the radii in pixels that follow from it; 0 without stars.
    double fwhm = 0.0;
    double aperture_radius = 0.0;
    double annulus_inner = 0.0;
    double annulus_outer = 0.0;
};

/// Measures the stars at the given positions in every channel of the image. Throws ParameterError
/// for options outside their ranges and ProcessCancelled. The result is the same with any number
/// of threads.
[[nodiscard]] StarPhotometryResult measure_star_fluxes(const Image& image,
                                                       std::span<const StarPosition> positions,
                                                       const StarPhotometryOptions& options = {},
                                                       const ExecutionContext& context = {});

} // namespace starbench
