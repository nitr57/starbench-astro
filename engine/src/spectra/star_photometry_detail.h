// SPDX-License-Identifier: GPL-3.0-or-later

// Star photometry (starbench/star_photometry.h) for the engine's own callers: at the stars an
// image shows itself, and with apertures smaller than the public function allows, as the
// brightness scale and the star-signal weight of local normalisation measure them
// (starbench/local_normalisation.h).

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/star_measurement.h>
#include <starbench/star_photometry.h>

#include <cstddef>
#include <span>
#include <vector>

namespace starbench::detail {

/// The smallest aperture radius, in FWHMs, of these functions (the public one starts at 1).
inline constexpr double least_detail_aperture = 0.5;

/// measure_star_fluxes, with the aperture from least_detail_aperture.
[[nodiscard]] StarPhotometryResult measure_fluxes_at(const Image& image,
                                                     std::span<const StarPosition> positions,
                                                     const StarPhotometryOptions& options,
                                                     const ExecutionContext& context);

/// measure_star_fluxes at the stars the image shows: the positions are the centres of the stars
/// found and fitted, the most_stars of the highest fitted flux, brightest first. The aperture
/// may be as small as least_detail_aperture.
[[nodiscard]] StarPhotometryResult measure_own_star_fluxes(const Image& image,
                                                           std::size_t most_stars,
                                                           const StarPhotometryOptions& options,
                                                           const ExecutionContext& context);

/// The stars an image shows, found and fitted as the functions above find them (by the faintest
/// and largest of the options), so that one image can be measured several times without finding
/// them again: the functions below give the same as those above.
struct PhotometryStars {
    std::vector<MeasuredStar> stars;
};

[[nodiscard]] PhotometryStars find_photometry_stars(const Image& image,
                                                    const StarPhotometryOptions& options,
                                                    const ExecutionContext& context);

[[nodiscard]] StarPhotometryResult measure_fluxes_at(const Image& image,
                                                     const PhotometryStars& found,
                                                     std::span<const StarPosition> positions,
                                                     const StarPhotometryOptions& options,
                                                     const ExecutionContext& context);

[[nodiscard]] StarPhotometryResult
measure_own_star_fluxes(const Image& image, const PhotometryStars& found, std::size_t most_stars,
                        const StarPhotometryOptions& options, const ExecutionContext& context);

} // namespace starbench::detail
