// SPDX-License-Identifier: GPL-3.0-or-later

// Photometry of stars at given positions (starbench/star_photometry.h).
//
// The stars are found and fitted as measure_stars does (stars/star_detection.h,
// stars/star_fit.h). Each given position takes the nearest fitted star within the search radius.
// Its light is then measured in every channel by aperture photometry: the sum of the samples in a
// circle of radius r_ap around the fitted centre (pixels cut by the circle count with the share
// of their area inside it, from 8 x 8 sample points), less the background level times the area.
// An aperture of the same radius for every star, a multiple of their median FWHM, makes every
// star lose the same share of its light in a channel, so the ratios of channels do not depend on
// the brightness of the star; a profile fit would assume the same profile in every channel, which
// colour-dependent focus and seeing break.
//
// The background of a channel is the clipped median of the pixels of the annulus from r_in to
// r_out, without those near other stars found: the median and 1.4826 times the median absolute
// deviation, clipped at 3 of those widths and repeated until nothing changes, ten times at most, as
// the background of neutral_background (E. Bertin and S. Arnouts, Astronomy and Astrophysics
// Supplement Series 117 (1996), 393-404). The uncertainty of the flux F from N_ap pixels with an
// annulus of N_ann pixels of noise sigma is
//
//     var F = N_ap sigma^2 + (pi / 2) N_ap^2 sigma^2 / N_ann + F / g,
//
// the noise of the aperture's pixels, of the background level (a median has pi / 2 times the
// variance of a mean), and the photon noise of the star for a gain g in electrons per unit, left
// out when g is not known (W. J. Merline and S. B. Howell, "A realistic model for point-sources
// imaged on array detectors: the model and initial results", Experimental Astronomy 6 (1995),
// 163-210).

#include <starbench/star_photometry.h>

#include "spectra/star_photometry_detail.h"

#include "process/parallel.h"
#include "stars/star_detection.h"
#include "stars/star_fit.h"
#include "text/number_text.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

namespace starbench {

namespace {

constexpr std::size_t stars_per_block = 16;

/// A star's top is flat in a channel when at least flat_pixels pixels of its aperture lie
/// within flat_share of its height of the highest one, and its height is at least flat_snr
/// background noise widths (the rule of measure_stars for the brightness plane); for a broad
/// star the pixels needed grow with its width, as there (detail::flat_top_pixels).
constexpr std::size_t flat_pixels = 5;
constexpr double flat_share = 0.02;
constexpr double flat_snr = 50.0;

/// A neighbour blends with a star when its centre lies within the aperture radius plus
/// neighbour_reach FWHMs and its flux is at least neighbour_share of the star's.
constexpr double neighbour_reach = 1.5;
constexpr double neighbour_share = 0.01;

/// A star more elongated than the median of the stars by this much is two stars that were
/// found as one (a pair closer than the detection separates).
constexpr double elongation_margin = 0.3;

/// Annulus pixels within this many FWHMs (at least min_exclusion pixels) of another star are
/// left out of the background.
constexpr double exclusion_fwhm = 2.0;
constexpr double min_exclusion = 3.0;

/// The annulus is at least this many pixels wide and must keep at least this many pixels.
constexpr double least_annulus_width = 2.0;
constexpr std::size_t fewest_annulus_pixels = 20;

/// The clipping of the background.
constexpr double clip_widths = 3.0;
constexpr int most_clip_rounds = 10;
constexpr double mad_scale = 1.482602218505602;

/// The median FWHM over the stars at the positions needs at least this many of them; otherwise
/// all stars of the image are taken.
constexpr std::size_t fewest_for_median = 3;

const double nan = std::numeric_limits<double>::quiet_NaN();

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return nan;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

void check_range(const char* name, double value, double lowest, double highest) {
    if (!(value >= lowest && value <= highest)) {
        throw ParameterError(name, detail::shortest_real_text(value) +
                                       " is outside the allowed range " +
                                       detail::shortest_real_text(lowest) + " to " +
                                       detail::shortest_real_text(highest));
    }
}

void check_options(const StarPhotometryOptions& options, double least_aperture = 1.0) {
    check_range("search_radius", options.search_radius, 0.5, 50.0);
    check_range("aperture", options.aperture, least_aperture, 5.0);
    check_range("annulus_inner", options.annulus_inner, options.aperture, 20.0);
    check_range("annulus_outer", options.annulus_outer, options.annulus_inner, 20.0);
    if (!(options.annulus_outer > options.annulus_inner)) {
        throw ParameterError("annulus_outer", "must be above annulus_inner");
    }
    if (!(options.saturation_level >= 0.0) || !std::isfinite(options.saturation_level)) {
        throw ParameterError("saturation_level", "must be 0 or above");
    }
    if (!(options.gain >= 0.0) || !std::isfinite(options.gain)) {
        throw ParameterError("gain", "must be 0 or above");
    }
    check_range("faintest", options.faintest, 2.0, 100.0);
    check_range("largest", options.largest, 4.0, 128.0);
}

/// The clipped median and noise of background samples.
std::pair<double, double> clipped_background(std::vector<double> values) {
    double level = nan;
    double width = nan;
    for (int round = 0; round < most_clip_rounds && !values.empty(); ++round) {
        level = median_of(values);
        std::vector<double> deviations;
        deviations.reserve(values.size());
        for (const double value : values) {
            deviations.push_back(std::abs(value - level));
        }
        width = mad_scale * median_of(std::move(deviations));
        std::vector<double> kept;
        for (const double value : values) {
            if (std::abs(value - level) <= clip_widths * width) {
                kept.push_back(value);
            }
        }
        if (kept.size() == values.size() || kept.empty()) {
            break;
        }
        values = std::move(kept);
    }
    return {level, width};
}

/// The share of the pixel at (px, py) (its top left corner) inside the circle.
double area_inside(double px, double py, double cx, double cy, double radius) {
    const double dx = px + 0.5 - cx;
    const double dy = py + 0.5 - cy;
    const double distance = std::sqrt(dx * dx + dy * dy);
    constexpr double half_diagonal = 0.7071067811865476;
    if (distance + half_diagonal <= radius) {
        return 1.0;
    }
    if (distance - half_diagonal >= radius) {
        return 0.0;
    }
    constexpr int sub = 8;
    int inside = 0;
    for (int j = 0; j < sub; ++j) {
        for (int i = 0; i < sub; ++i) {
            const double sx = px + (i + 0.5) / sub - cx;
            const double sy = py + (j + 0.5) / sub - cy;
            inside += sx * sx + sy * sy <= radius * radius ? 1 : 0;
        }
    }
    return static_cast<double>(inside) / (sub * sub);
}

} // namespace

bool StarPhotometry::usable() const noexcept {
    if (!found || saturated || blended || edge || flux.empty()) {
        return false;
    }
    for (std::size_t c = 0; c < flux.size(); ++c) {
        if (!std::isfinite(flux[c]) || !std::isfinite(uncertainty[c])) {
            return false;
        }
    }
    return true;
}

namespace {

void prepare_stars(StarPhotometryResult& result, std::span<const StarPosition> positions,
                   std::size_t channels) {
    result.stars.resize(positions.size());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        StarPhotometry& star = result.stars[i];
        star.given_x = star.x = positions[i].x;
        star.given_y = star.y = positions[i].y;
        star.flux.assign(channels, nan);
        star.uncertainty.assign(channels, nan);
        star.background.assign(channels, nan);
        star.signal_to_noise.assign(channels, nan);
    }
}

/// The stars of the image, found and fitted as measure_stars fits them.
std::vector<MeasuredStar> detect(const Image& image, const StarPhotometryOptions& options,
                                 const ExecutionContext& context) {
    const detail::StarDetectionSettings settings{
        .faintest = options.faintest, .largest = options.largest, .compactness = 0.3};
    const detail::StarCandidates found =
        detail::find_star_candidates(image, settings, context.part(0.0, 0.7));
    std::vector<std::size_t> labels;
    for (std::size_t label = 1; label < found.parts.size(); ++label) {
        if (found.parts[label].star && !found.parts[label].attached) {
            labels.push_back(label);
        }
    }
    std::vector<detail::FittedStar> fits(labels.size());
    detail::parallel_for(labels.size(), stars_per_block, context.part(0.7, 1.0),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t k = begin; k < end; ++k) {
                                 fits[k] =
                                     detail::fit_star_candidate(found, labels[k], options.largest);
                             }
                         });
    std::vector<MeasuredStar> detected;
    for (const detail::FittedStar& fit : fits) {
        if (fit.ok && fit.narrow_sigma >= detail::narrowest_star_sigma) {
            detected.push_back(fit.star);
        }
    }
    return detected;
}

/// measure_star_fluxes at the given positions, or, with own_stars, at the stars the image shows
/// (the most_stars of the highest fitted flux, brightest first), with the stars the image
/// shows found already (detect). The callers check the options.
StarPhotometryResult measure_detected(const Image& image, std::vector<MeasuredStar> detected,
                                      std::span<const StarPosition> given, bool own_stars,
                                      std::size_t most_stars, const StarPhotometryOptions& options,
                                      const ExecutionContext& context) {
    StarPhotometryResult result;
    const std::size_t channels = image.channels();
    std::span<const StarPosition> positions = given;
    if (!own_stars) {
        prepare_stars(result, positions, channels);
    }
    if (image.empty() || (!own_stars && positions.empty())) {
        context.report_progress(1.0);
        return result;
    }
    // The image's own stars: brightest first, equal fluxes by position.
    std::vector<StarPosition> brightest_positions;
    if (own_stars) {
        std::vector<MeasuredStar> brightest = detected;
        std::sort(brightest.begin(), brightest.end(),
                  [](const MeasuredStar& a, const MeasuredStar& b) {
                      if (a.flux != b.flux) {
                          return a.flux > b.flux;
                      }
                      return a.y != b.y ? a.y < b.y : a.x < b.x;
                  });
        for (std::size_t i = 0; i < brightest.size() && i < most_stars; ++i) {
            brightest_positions.push_back({brightest[i].x, brightest[i].y});
        }
        positions = brightest_positions;
        prepare_stars(result, positions, channels);
        if (positions.empty()) {
            context.report_progress(1.0);
            return result;
        }
    }
    // Sorted by x, then y, for the search by position.
    std::sort(detected.begin(), detected.end(), [](const MeasuredStar& a, const MeasuredStar& b) {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    });
    const auto stars_near = [&](double x, double y, double reach, auto&& visit) {
        auto it = std::lower_bound(detected.begin(), detected.end(), x - reach,
                                   [](const MeasuredStar& star, double v) { return star.x < v; });
        for (; it != detected.end() && it->x <= x + reach; ++it) {
            const double dx = it->x - x;
            const double dy = it->y - y;
            if (dx * dx + dy * dy <= reach * reach) {
                visit(static_cast<std::size_t>(it - detected.begin()),
                      std::sqrt(dx * dx + dy * dy));
            }
        }
    };

    // Each position takes the nearest star within the search radius.
    std::vector<std::size_t> taken(positions.size(), SIZE_MAX);
    std::vector<std::size_t> takers(detected.size(), 0);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        double nearest = std::numeric_limits<double>::infinity();
        stars_near(positions[i].x, positions[i].y, options.search_radius,
                   [&](std::size_t index, double distance) {
                       if (distance < nearest) {
                           nearest = distance;
                           taken[i] = index;
                       }
                   });
        if (taken[i] != SIZE_MAX) {
            ++takers[taken[i]];
            ++result.found;
        }
    }

    // The common radii from the median FWHM, and the median elongation.
    std::vector<double> widths;
    std::vector<double> elongations;
    const auto take = [&](const MeasuredStar& star) {
        widths.push_back(star.fwhm);
        elongations.push_back(star.elongation);
    };
    for (std::size_t i = 0; i < positions.size(); ++i) {
        if (taken[i] != SIZE_MAX && !detected[taken[i]].saturated) {
            take(detected[taken[i]]);
        }
    }
    if (widths.size() < fewest_for_median) {
        widths.clear();
        elongations.clear();
        for (const MeasuredStar& star : detected) {
            if (!star.saturated) {
                take(star);
            }
        }
    }
    if (widths.empty()) {
        for (const MeasuredStar& star : detected) {
            take(star);
        }
    }
    if (widths.empty()) {
        context.report_progress(1.0);
        return result;
    }
    const double fwhm = median_of(widths);
    const double most_elongated = median_of(elongations) + elongation_margin;
    const double r_ap = options.aperture * fwhm;
    const double r_in = options.annulus_inner * fwhm;
    const double r_out = std::max(options.annulus_outer * fwhm, r_in + least_annulus_width);
    result.fwhm = fwhm;
    result.aperture_radius = r_ap;
    result.annulus_inner = r_in;
    result.annulus_outer = r_out;
    const double exclusion = std::max(exclusion_fwhm * fwhm, min_exclusion);

    const auto width = static_cast<std::ptrdiff_t>(image.width());
    const auto height = static_cast<std::ptrdiff_t>(image.height());
    detail::parallel_for(
        positions.size(), stars_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                if (taken[i] == SIZE_MAX) {
                    continue;
                }
                StarPhotometry& star = result.stars[i];
                const MeasuredStar& own = detected[taken[i]];
                star.found = true;
                star.x = own.x;
                star.y = own.y;
                star.fwhm = own.fwhm;
                star.saturated = own.saturated;
                star.blended = takers[taken[i]] > 1 || own.elongation > most_elongated;
                stars_near(own.x, own.y, r_ap + neighbour_reach * fwhm,
                           [&](std::size_t index, double /*distance*/) {
                               if (index != taken[i] &&
                                   detected[index].flux >= neighbour_share * own.flux) {
                                   star.blended = true;
                               }
                           });
                star.edge = own.x - r_ap < 0.0 || own.y - r_ap < 0.0 ||
                            own.x + r_ap > static_cast<double>(width) ||
                            own.y + r_ap > static_cast<double>(height);

                // The pixels of the aperture with their shares, and those of the annulus.
                struct Share {
                    std::size_t index = 0;
                    double weight = 0.0;
                };
                std::vector<Share> aperture;
                std::vector<std::size_t> annulus;
                const auto x0 = std::max<std::ptrdiff_t>(
                    0, static_cast<std::ptrdiff_t>(std::floor(own.x - r_out)));
                const auto x1 = std::min<std::ptrdiff_t>(
                    width - 1, static_cast<std::ptrdiff_t>(std::floor(own.x + r_out)));
                const auto y0 = std::max<std::ptrdiff_t>(
                    0, static_cast<std::ptrdiff_t>(std::floor(own.y - r_out)));
                const auto y1 = std::min<std::ptrdiff_t>(
                    height - 1, static_cast<std::ptrdiff_t>(std::floor(own.y + r_out)));
                std::vector<std::size_t> others;
                stars_near(own.x, own.y, r_out + exclusion,
                           [&](std::size_t index, double /*distance*/) {
                               if (index != taken[i]) {
                                   others.push_back(index);
                               }
                           });
                for (std::ptrdiff_t py = y0; py <= y1; ++py) {
                    for (std::ptrdiff_t px = x0; px <= x1; ++px) {
                        const std::size_t index = static_cast<std::size_t>(py) * image.width() +
                                                  static_cast<std::size_t>(px);
                        const double share = area_inside(
                            static_cast<double>(px), static_cast<double>(py), own.x, own.y, r_ap);
                        if (share > 0.0) {
                            aperture.push_back({index, share});
                            continue;
                        }
                        const double dx = static_cast<double>(px) + 0.5 - own.x;
                        const double dy = static_cast<double>(py) + 0.5 - own.y;
                        const double distance = std::sqrt(dx * dx + dy * dy);
                        if (distance < r_in || distance > r_out) {
                            continue;
                        }
                        const bool near_other =
                            std::any_of(others.begin(), others.end(), [&](std::size_t other) {
                                const double ox = static_cast<double>(px) + 0.5 - detected[other].x;
                                const double oy = static_cast<double>(py) + 0.5 - detected[other].y;
                                return ox * ox + oy * oy < exclusion * exclusion;
                            });
                        if (!near_other) {
                            annulus.push_back(index);
                        }
                    }
                }

                for (std::size_t c = 0; c < channels; ++c) {
                    const std::span<const float> plane = image.plane(c);
                    std::vector<double> sky;
                    for (const std::size_t index : annulus) {
                        const double value = plane[index];
                        if (std::isfinite(value)) {
                            sky.push_back(value);
                        }
                    }
                    if (sky.size() < fewest_annulus_pixels) {
                        star.edge = true;
                        continue;
                    }
                    const std::size_t sky_count = sky.size();
                    const auto [level, noise] = clipped_background(std::move(sky));
                    double sum = 0.0;
                    double area = 0.0;
                    double highest = -std::numeric_limits<double>::infinity();
                    bool complete = true;
                    for (const Share& share : aperture) {
                        const double value = plane[share.index];
                        if (!std::isfinite(value)) {
                            complete = false;
                            break;
                        }
                        sum += share.weight * (value - level);
                        area += share.weight;
                        highest = std::max(highest, value);
                    }
                    if (!complete || aperture.empty()) {
                        star.edge = true;
                        continue;
                    }
                    std::size_t near_top = 0;
                    for (const Share& share : aperture) {
                        if (static_cast<double>(plane[share.index]) >=
                            highest - flat_share * (highest - level)) {
                            ++near_top;
                        }
                    }
                    // A broad star needs more pixels near its top (stars/star_fit.h).
                    const double star_width = star.fwhm > 0.0 ? star.fwhm : fwhm;
                    const bool flat = near_top >= flat_pixels &&
                                      static_cast<double>(near_top) >=
                                          detail::flat_top_pixels(star_width, flat_share) &&
                                      noise > 0.0 && (highest - level) / noise >= flat_snr;
                    const bool clipped =
                        options.saturation_level > 0.0 && highest >= options.saturation_level;
                    star.saturated = star.saturated || flat || clipped;
                    double variance = area * noise * noise + 0.5 * std::numbers::pi * area * area *
                                                                 noise * noise /
                                                                 static_cast<double>(sky_count);
                    if (options.gain > 0.0) {
                        variance += std::max(sum, 0.0) / options.gain;
                    }
                    star.flux[c] = sum;
                    star.background[c] = level;
                    star.uncertainty[c] = std::sqrt(variance);
                    star.signal_to_noise[c] = variance > 0.0
                                                  ? sum / std::sqrt(variance)
                                                  : std::numeric_limits<double>::infinity();
                }
            }
        });
    context.report_progress(1.0);
    return result;
}

/// measure_detected with the stars found first.
StarPhotometryResult measure(const Image& image, std::span<const StarPosition> given,
                             bool own_stars, std::size_t most_stars,
                             const StarPhotometryOptions& options,
                             const ExecutionContext& context) {
    if (image.empty() || (!own_stars && given.empty())) {
        return measure_detected(image, {}, given, own_stars, most_stars, options, context);
    }
    std::vector<MeasuredStar> detected = detect(image, options, context.part(0.0, 0.85));
    return measure_detected(image, std::move(detected), given, own_stars, most_stars, options,
                            context.part(0.85, 1.0));
}

} // namespace

StarPhotometryResult measure_star_fluxes(const Image& image,
                                         std::span<const StarPosition> positions,
                                         const StarPhotometryOptions& options,
                                         const ExecutionContext& context) {
    check_options(options);
    return measure(image, positions, false, 0, options, context);
}

namespace detail {

StarPhotometryResult measure_fluxes_at(const Image& image, std::span<const StarPosition> positions,
                                       const StarPhotometryOptions& options,
                                       const ExecutionContext& context) {
    check_options(options, least_detail_aperture);
    return measure(image, positions, false, 0, options, context);
}

StarPhotometryResult measure_own_star_fluxes(const Image& image, std::size_t most_stars,
                                             const StarPhotometryOptions& options,
                                             const ExecutionContext& context) {
    check_options(options, least_detail_aperture);
    return measure(image, {}, true, most_stars, options, context);
}

PhotometryStars find_photometry_stars(const Image& image, const StarPhotometryOptions& options,
                                      const ExecutionContext& context) {
    check_options(options, least_detail_aperture);
    PhotometryStars found;
    if (!image.empty()) {
        found.stars = detect(image, options, context);
    }
    context.report_progress(1.0);
    return found;
}

StarPhotometryResult measure_fluxes_at(const Image& image, const PhotometryStars& found,
                                       std::span<const StarPosition> positions,
                                       const StarPhotometryOptions& options,
                                       const ExecutionContext& context) {
    check_options(options, least_detail_aperture);
    return measure_detected(image, found.stars, positions, false, 0, options, context);
}

StarPhotometryResult measure_own_star_fluxes(const Image& image, const PhotometryStars& found,
                                             std::size_t most_stars,
                                             const StarPhotometryOptions& options,
                                             const ExecutionContext& context) {
    check_options(options, least_detail_aperture);
    return measure_detected(image, found.stars, {}, true, most_stars, options, context);
}

} // namespace detail

} // namespace starbench
