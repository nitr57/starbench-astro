// SPDX-License-Identifier: GPL-3.0-or-later

// The fit of one star found by find_star_candidates (stars/star_detection.h): an elliptical
// Gaussian on a constant background, fitted to the brightness plane in a window around the
// star's peak. measure_stars (starbench/star_measurement.h) fits every star this way; the
// photometry of stars at given positions (starbench/star_photometry.h) fits the stars near those
// positions. star_measurement.cpp gives the method, its window and the treatment of saturated
// stars and neighbours.

#pragma once

#include "stars/star_detection.h"

#include <starbench/star_measurement.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace starbench::detail {

/// What the fit of one candidate gave.
struct FittedStar {
    MeasuredStar star;
    /// The standard deviation of the Gaussian profile along its shortest axis, in pixels, and
    /// that profile's FWHM: the Gaussian is fitted first whichever profile is chosen, and tells
    /// hot pixels apart from stars.
    double narrow_sigma = 0.0;
    double gaussian_fwhm = 0.0;
    double gaussian_signal_to_noise = 0.0;
    /// The fit converged to a valid profile near the peak; star holds nothing otherwise.
    bool ok = false;
};

/// A fitted profile narrower than this along its shortest axis (standard deviation in pixels) is
/// a hot pixel or a cosmic ray hit rather than a star.
inline constexpr double narrowest_star_sigma = 0.4;

/// A poor fit (starbench/star_field.h, StarUse::poor_fit) leaves more than this share of the
/// amplitude beyond the noise (excess_residual), and more than poor_fit_factor x the median of
/// that of the stars.
inline constexpr double poor_fit_floor = 0.05;
inline constexpr double poor_fit_factor = 3.0;

/// What the profile leaves beyond the noise, as a share of the amplitude: the residual after the
/// share the noise explains (1 / signal to noise) is taken off in quadrature.
[[nodiscard]] inline double excess_residual(const MeasuredStar& star) noexcept {
    const double noise_share = star.signal_to_noise > 0.0 && std::isfinite(star.signal_to_noise)
                                   ? 1.0 / star.signal_to_noise
                                   : 0.0;
    return std::sqrt(std::max(0.0, star.residual * star.residual - noise_share * noise_share));
}

/// The least signal to noise ratio of a star that counts for the figures of a field
/// (starbench/star_field.h, StarUse::faint), as for the medians of measure_stars.
inline constexpr double least_field_snr = 10.0;

/// Whether the fit of a star counts for the limit of a poor fit (poor_fit_limit), as for the
/// figures of a field: not saturated, not faint, not crowded and not at the edge.
[[nodiscard]] inline bool counts_for_poor_fit(const MeasuredStar& star) noexcept {
    return !star.saturated && star.signal_to_noise >= least_field_snr && !star.crowded &&
           !star.edge;
}

/// The excess residual above which the fit of a star is poor: poor_fit_factor x the median of
/// that of the stars that count (counts_for_poor_fit), those of the sample where the stars are a
/// sample with extra ones besides (MeasuredStar::extra) unless none of the sample counts, and
/// poor_fit_floor at least. summarise_star_field takes it, and so does the search of
/// measure_stars for the brightest stars that are likely used, so that both leave out the same
/// fits.
[[nodiscard]] double poor_fit_limit(const std::vector<MeasuredStar>& stars);

/// The number of pixels within share of its height of its top that a star of this FWHM (pixels)
/// must at least have for the top to count as flat: three times what an unclipped Gaussian of
/// that width has (0.023 f^2 for a share of 0.02), so that a broad star that is not clipped is
/// not taken for saturated. The fixed least number of the callers holds for narrow stars.
[[nodiscard]] double flat_top_pixels(double fwhm, double share) noexcept;

/// Whether a fitted profile of this FWHM along its longest axis (pixels) is wider than the square
/// window of half-width half that it was fitted in, whose side is 2 half + 1 pixels; a FWHM equal
/// to the side is not. The window then ends inside the profile's half maximum, so its pixels no
/// longer tell width, height and background apart: a wider, higher profile on a lower background
/// fits them as well, and on a faint star beside a slope of the sky or the wings of a neighbour
/// the fit runs out to the widest profile allowed, with the background below the sky.
[[nodiscard]] bool wider_than_window(double fwhm_major, std::ptrdiff_t half) noexcept;

/// How a Moffat fit forms the power g^-beta of its profile: with std::pow for any exponent, or,
/// for the exponent fixed at 4 (fourth_power), as 1 / (g^2)^2, which is faster and differs from
/// std::pow in the last bits only. The PSF signal (starbench/psf_signal.h) takes the latter; every
/// other measurement the former, so that its results stay those of std::pow to the bit.
enum class MoffatPower { general, fourth_power };

/// Fits the star of the region label of found (a star that is not a spike piece taken with
/// another). largest is the size in pixels from which spots count as extended objects; profile
/// and moffat_beta choose the profile as StarDetectionOptions does, and power how the Moffat
/// fit forms its power (fourth_power fixes the exponent at 4 whatever moffat_beta says). Reads
/// found only, so stars can be fitted on several threads at once.
[[nodiscard]] FittedStar fit_star_candidate(const StarCandidates& found, std::size_t label,
                                            double largest,
                                            StarProfile profile = StarProfile::gaussian,
                                            double moffat_beta = 0.0,
                                            MoffatPower power = MoffatPower::general);

/// measure_stars without the background level of the image, which the PSF signal does not read:
/// the measurement's background is NaN, and everything else is what measure_stars gives, with
/// the Moffat fits forming their power as power says.
[[nodiscard]] StarMeasurement
measure_stars_without_background(const Image& image, const StarDetectionOptions& options,
                                 const ExecutionContext& context,
                                 MoffatPower power = MoffatPower::general);

} // namespace starbench::detail
