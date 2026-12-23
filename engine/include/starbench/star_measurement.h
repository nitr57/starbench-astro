// SPDX-License-Identifier: GPL-3.0-or-later

// Finding and measuring the stars of an image: positions to a fraction of a pixel, flux, size
// (FWHM) and elongation of each star, and the median size and elongation, the background and
// its noise of the image, by which frames can be compared and weighted. The stars are found as
// the process star_selection finds them and measured by fitting an elliptical Gaussian, or an
// elliptical Moffat profile, to each. docs/methods/star-detection.md and
// docs/methods/star-profiles.md give the method and its thresholds.
//
// Coordinates are those of starbench/layer_transform.h: x to the right, y downwards, the pixel
// at column i and row j is the square from (i, j) to (i + 1, j + 1), so the centre of the top
// left pixel is at (0.5, 0.5).

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <vector>

namespace starbench {

/// The profile fitted to each star.
enum class StarProfile {
    /// B + A exp(-Q / 2): the default, as registration uses it.
    gaussian,
    /// B + A (1 + Q)^-beta (A. F. J. Moffat, Astronomy and Astrophysics 3, 1969): with the
    /// stronger wings that seeing and scattering give real stars.
    moffat,
};

/// Which spots count as stars, and the profile fitted to them.
struct StarDetectionOptions {
    /// How far above the noise the peak of a star must stand, in noise widths of the band of
    /// small scales in which stars are found (as star_selection's "faintest"). From 2 to 100.
    double faintest = 5.0;
    /// Size in pixels beyond which bright spots count as extended objects (as star_selection's
    /// "largest"), unless they are round as a bright star or thin as its spikes. From 4 to 128.
    double largest = 16.0;
    /// The profile fitted to each star.
    StarProfile profile = StarProfile::gaussian;
    /// For the Moffat profile: the exponent beta, fixed for every star (from 1.5 to 10), or 0 to
    /// fit it for each star (within 1.2 to 20).
    double moffat_beta = 0.0;
    /// Where more stars than this are found, only a sample of them is fitted; 0 fits every one.
    /// The sample: this many stars chosen over a grid of 8 cells along the longer side of the
    /// image, each cell giving a share as large as its share of the stars, evenly over the
    /// ranks of their brightness (the light of the detection); and besides them the brightest
    /// stars, from the top down until 40 of them are fitted that are likely used (unsaturated,
    /// at a signal to noise ratio of 10 or more, away from the edge, with no other star found
    /// within twice their FWHM, not as sharp as a pixel and no poor fit by the measure of the
    /// sample's stars that summarise_star_field would take it from, those not crowded and away
    /// from the edge), so that the brightest used stars frame_star_weight takes
    /// (starbench/star_field.h) are among those fitted, with the stars near them, which decide
    /// whether they are crowded. Those besides the sample are MeasuredStar::extra: the medians
    /// are those of the sample alone and stand for those of every star (the extra stars, the
    /// brightest, would lean them towards the bright stars' widths and shapes);
    /// StarMeasurement::candidates counts every star found. From 0 to 1000000; below 16 counts
    /// as 16.
    std::size_t sample_stars = 0;
};

/// One star.
struct MeasuredStar {
    /// The centre of the fitted profile.
    double x = 0.0;
    double y = 0.0;
    /// The light of the star above the background: the integral of the fitted profile.
    double flux = 0.0;
    /// The height of the fitted profile above the background at its centre.
    double amplitude = 0.0;
    /// The local background under the star.
    double background = 0.0;
    /// Full width at half maximum, the geometric mean of those along the longest and the
    /// shortest axis, in pixels.
    double fwhm = 0.0;
    /// The full widths at half maximum along the longest and the shortest axis, in pixels.
    double fwhm_major = 0.0;
    double fwhm_minor = 0.0;
    /// The ratio of the longest to the shortest axis (1 for a round star).
    double elongation = 1.0;
    /// sqrt(1 - (shortest / longest axis)^2): 0 for a round star, towards 1 for a line.
    double eccentricity = 0.0;
    /// The direction of the longest axis in degrees, from the x axis towards the y axis (that is
    /// clockwise as the image is shown), from -90 to 90.
    double angle = 0.0;
    /// The half flux diameter of the fitted profile, in pixels: the diameter of the circle that
    /// holds half the light of the profile made round with the same area (the geometric mean
    /// of its axes). Equal to the FWHM for a Gaussian; larger for a Moffat profile.
    double hfd = 0.0;
    /// The Moffat exponent of the profile; 0 for a Gaussian.
    double beta = 0.0;
    /// The root mean square of what the profile leaves over the pixels of its fit, over the
    /// amplitude: small for a clean star, large for a blend, an extended object or a hot pixel
    /// beside the star.
    double residual = 0.0;
    /// The amplitude over the noise of one pixel.
    double signal_to_noise = 0.0;
    /// The top of the star is flat: clipped at the white point of the sensor. Its position is
    /// fitted to the wings; it does not count for the median size.
    bool saturated = false;
    /// Another star's centre lies within 2 x the larger of the two FWHM: the wings of the two
    /// overlap, which makes both look larger and longer.
    bool crowded = false;
    /// The centre lies closer to the edge of the image than 1.5 x the FWHM plus 2 pixels, so
    /// that the fit saw only part of the star.
    bool edge = false;
    /// Fitted besides the sample of StarDetectionOptions::sample_stars: one of the brightest
    /// stars or a star near one. It serves frame_star_weight and the crowding of the others, and
    /// takes no part in the medians and the figures of the field.
    bool extra = false;
};

/// The stars of an image and what they say about it.
struct StarMeasurement {
    std::size_t width = 0;
    std::size_t height = 0;
    /// The stars, brightest first (by flux; equal fluxes by position).
    std::vector<MeasuredStar> stars;
    /// The spots the detection took for stars, fitted or not: the stars and the rejected spots
    /// together, or more where StarDetectionOptions::sample_stars left some unfitted.
    std::size_t candidates = 0;
    /// Spots that were found but left out: as sharp as a single pixel (hot pixels, cosmic ray
    /// hits), or whose profile could not be fitted.
    std::size_t rejected = 0;
    /// Stars marked saturated.
    std::size_t saturated = 0;
    /// The stars the medians are taken over: not saturated, with a signal to noise ratio of at
    /// least 10 (all fitted stars if fewer than 5 are), and none of the extra ones
    /// (MeasuredStar::extra) unless no other star is fitted.
    std::size_t measured = 0;
    /// The median FWHM, elongation and eccentricity of those stars; NaN without any.
    double median_fwhm = 0.0;
    double median_elongation = 0.0;
    double median_eccentricity = 0.0;
    /// The median of the brightness of the image (the sample of a mono image, the luminance of a
    /// colour image), and the noise of one pixel: 1.4826 times the median absolute deviation of
    /// the finest starlet layer, divided by its noise factor (as estimate_noise in the engine).
    double background = 0.0;
    double noise = 0.0;
};

/// Finds and measures the stars of an image. Throws ParameterError for options outside their
/// ranges and ProcessCancelled. The result is the same with any number of threads.
[[nodiscard]] StarMeasurement measure_stars(const Image& image,
                                            const StarDetectionOptions& options = {},
                                            const ExecutionContext& context = {});

} // namespace starbench
