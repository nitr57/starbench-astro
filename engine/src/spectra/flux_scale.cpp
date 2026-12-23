// SPDX-License-Identifier: GPL-3.0-or-later

// The measurement of the flux calibration (starbench/flux_scale.h, measure_flux_scale) and
// the header keywords that keep it. docs/methods/flux-scale.md derives the unit,
// docs/processes/flux_calibration.md describes the fit.
//
// The expected light of a star in a channel is its photon-weighted mean flux density <f_nu>:
// with the weights w_k of SyntheticPhotometry (the integral of the response times lambda times
// the interpolation function of sample k, over h c), S = sum w_k F_k counts photons, and the
// same sum over the spectrum of AB magnitude 0, F_lambda = 3631 Jy c / lambda^2 sampled on the
// same grid, gives S_AB, so that <f_nu> = 3631 Jy S / S_AB (the AB definition of M. Bessell and
// S. Murphy, PASP 124 (2012), 140, eq. 2, in photon counts). Both sums run over the grid of the
// spectra only, so light of a channel beyond the grid is left out of both alike. The pivot
// wavelength is sqrt(sum w_k / sum w_k / lambda_k^2), the photon-counting pivot of A. T. Tokunaga
// and W. D. Vacca, PASP 117 (2005), 421, eq. A11, over the same weights.
//
// Stars without a spectrum have a colour index and a G magnitude but no flux in the channel.
// They are tied to the stars with a spectrum: for those, per channel, d = ln(<f_nu>) + 0.4 ln(10)
// G - ln(B_c(T) / B_ref(T)), with B_c the signal of the black body of the temperature that BP - RP
// gives through the channel and B_ref its signal through a flat band over the grid (which stands
// for Gaia's G up to what d absorbs), is a smooth function of BP - RP: fit_colour_relation fits
// it robustly, as the colour calibration fits its field's relation, and a star without a spectrum
// expects 10^(-0.4 G) B_c / B_ref exp(d(BP - RP)), with the relation's scatter, at least 0.01, as
// the uncertainty of its logarithm. Nothing ties a star bluer or redder than those that made the
// relation, so it is left out.
//
// The aperture loses the light of a star's wings, a share that depends on the image's star
// profile, not on the star. It is measured on the image: the median, over the bright stars with
// no catalogue neighbour near, of their light in an aperture of twice the radius (at most five
// FWHMs, with the background annulus beyond it) over their light in the aperture of the fit,
// all channels together; the measured light is multiplied by it where it lies more than three
// standard errors above 1, and its error adds to the factors'. Without enough such stars it
// stays 1, with a warning.
//
// The fit of a channel is the robust line of the colour calibration (colour_fit.cpp,
// detail::fit_robust_line) through x = ln(expected), y = ln(measured), with the slope 1: the
// intercept a is the logarithm of samples per jansky, the factor exp(-a). The same fit with a
// free slope says whether the samples grow in proportion to the light; a stretch bends bright
// stars down and gives a slope well below 1.

#include <starbench/flux_scale.h>

#include "spectra/colour_fit_detail.h"
#include "text/number_text.h"

#include <starbench/header_keywords.h>
#include <starbench/star_colour.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <numbers>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

const double nan = std::numeric_limits<double>::quiet_NaN();

/// The speed of light in nm per second.
constexpr double light_nm_per_second = 2.99792458e17;

/// One jansky in W m^-2 Hz^-1.
constexpr double jansky = 1e-26;

/// 2.5 / ln 10: magnitudes per natural logarithm.
constexpr double magnitudes_per_log = 1.0857362047581294;

/// 1.4826: the standard deviation of a Gaussian over its median absolute deviation.
constexpr double mad_scale = 1.482602218505602;

/// The aperture correction: the fewest stars that measure it, the least signal to noise ratio
/// of each in the large aperture, and the range beyond which it is suspicious.
constexpr std::size_t fewest_aperture_stars = 5;
constexpr double aperture_signal_to_noise = 30.0;
constexpr double largest_aperture_correction = 1.3;

/// A slope further from 1 than this (in natural logarithms) earns a warning.
constexpr double slope_warning = 0.05;

/// A background below this many of its noise widths cannot give the sky's brightness.
constexpr double sky_noise_widths = 3.0;

const std::array<const char*, 3> colour_names{"red", "green", "blue"};

void check_range(const char* name, double value, double lowest, double highest) {
    if (!(value >= lowest && value <= highest)) {
        throw ParameterError(name, detail::shortest_real_text(value) +
                                       " is outside the allowed range " +
                                       detail::shortest_real_text(lowest) + " to " +
                                       detail::shortest_real_text(highest));
    }
}

double median_of(std::vector<double> values) {
    if (values.empty()) {
        return nan;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

std::string count(std::size_t value) {
    return detail::integer_text(static_cast<std::int64_t>(value));
}

/// The name of a channel for the user.
std::string channel_name(std::size_t channel, std::size_t channels) {
    return channels == 1 ? std::string("the image") : std::string(colour_names.at(channel));
}

/// The aperture correction: the share of light the aperture of the fit misses.
struct ApertureCorrection {
    /// The factor the measured light is multiplied by (1 for none) and its relative error.
    double factor = 1.0;
    double error = 0.0;
    /// What the stars gave, applied or not, and how many there were.
    double measured = 1.0;
    std::size_t stars = 0;
};

/// The aperture correction: the median, over single stars bright in all channels together, of
/// their light in a large aperture over their light in the aperture of the fit. The light of all
/// channels counts together (a star's profile differs little between them, and the noise of the
/// ratio is smaller so); a correction within three of its standard errors of 1 is left at 1, so
/// that the correction does not add the noise of few stars to a profile that loses nothing.
ApertureCorrection aperture_correction(const Image& image, std::span<const StarPosition> positions,
                                       const StarPhotometryResult& small,
                                       const StarPhotometryOptions& options,
                                       const ExecutionContext& context) {
    const std::size_t channels = image.channels();
    StarPhotometryOptions wide = options;
    wide.aperture = std::min(5.0, 2.0 * options.aperture);
    wide.annulus_inner = std::min(19.0, wide.aperture + 1.0);
    wide.annulus_outer = std::min(20.0, wide.annulus_inner + 3.0);
    const StarPhotometryResult large = measure_star_fluxes(image, positions, wide, context);
    // Only stars without another catalogue star within the large aperture and a FWHM beyond:
    // a neighbour's light there would count as the star's wings.
    std::vector<double> widths;
    for (const StarPhotometry& star : small.stars) {
        if (star.usable() && star.fwhm > 0.0) {
            widths.push_back(star.fwhm);
        }
    }
    const double isolation = (wide.aperture + 1.0) * median_of(widths);
    const auto isolated = [&](std::size_t i) {
        for (std::size_t j = 0; j < positions.size(); ++j) {
            if (j != i && std::hypot(positions[j].x - positions[i].x,
                                     positions[j].y - positions[i].y) < isolation) {
                return false;
            }
        }
        return true;
    };
    std::vector<double> ratios;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const StarPhotometry& a = small.stars[i];
        const StarPhotometry& b = large.stars[i];
        if (!a.usable() || !b.usable() || !isolated(i)) {
            continue;
        }
        double inside = 0.0;
        double total = 0.0;
        double variance = 0.0;
        for (std::size_t c = 0; c < channels; ++c) {
            inside += a.flux[c];
            total += b.flux[c];
            variance += b.uncertainty[c] * b.uncertainty[c];
        }
        if (inside > 0.0 && total >= aperture_signal_to_noise * std::sqrt(variance)) {
            ratios.push_back(total / inside);
        }
    }
    ApertureCorrection correction;
    correction.stars = ratios.size();
    if (ratios.size() < fewest_aperture_stars) {
        return correction;
    }
    correction.measured = median_of(ratios);
    std::vector<double> deviations;
    for (const double ratio : ratios) {
        deviations.push_back(std::abs(ratio - correction.measured));
    }
    // The standard error of a median: sqrt(pi / 2) times that of a mean.
    const double error = 1.2533141373155003 * mad_scale * median_of(deviations) /
                         std::sqrt(static_cast<double>(ratios.size()));
    if (correction.measured - 1.0 > 3.0 * error) {
        correction.factor = correction.measured;
        correction.error = error / correction.measured;
    }
    return correction;
}

/// The keywords of one channel's quantities: zero point, its error, pivot, passband.
constexpr std::array<const char*, 4> mono_names{"PHOTZP", "PHOTZPER", "PHOTPLAM", "PHOTMODE"};
constexpr std::array<const char*, 4> colour_stems{"PHOTZP_", "PHZPER_", "PHPLAM_", "PHMODE_"};
constexpr std::array<char, 3> colour_letters{'R', 'G', 'B'};

/// The keywords shared by all channels.
constexpr std::array<const char*, 5> common_names{"PHOTSYS", "FLUXCAL", "FLUXCAT", "FLUXPSCL",
                                                  "BUNIT"};

const HeaderKeyword* find_keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

std::optional<double> keyword_number(const ImageMetadata& metadata, std::string_view name) {
    const HeaderKeyword* keyword = find_keyword(metadata, name);
    if (keyword == nullptr) {
        return std::nullopt;
    }
    if (const auto* real = std::get_if<double>(&keyword->value)) {
        return std::isfinite(*real) ? std::optional<double>(*real) : std::nullopt;
    }
    if (const auto* integer = std::get_if<std::int64_t>(&keyword->value)) {
        return static_cast<double>(*integer);
    }
    return std::nullopt;
}

std::string keyword_text(const ImageMetadata& metadata, std::string_view name) {
    const HeaderKeyword* keyword = find_keyword(metadata, name);
    if (keyword == nullptr) {
        return {};
    }
    const auto* text = std::get_if<std::string>(&keyword->value);
    return text == nullptr ? std::string() : *text;
}

} // namespace

FluxScaleReport measure_flux_scale(const Image& image, const SpectrumGrid& grid,
                                   std::span<const SpectralStar> stars,
                                   std::span<const ChannelResponse> channels, const Curve& sensor,
                                   double pixel_scale, const FluxScaleOptions& options,
                                   const ExecutionContext& context) {
    const std::size_t count_channels = image.channels();
    if (channels.size() != count_channels) {
        throw ParameterError("channels", "the flux calibration needs one response per channel "
                                         "of the image");
    }
    check_range("rejection", options.rejection, 2.0, 10.0);
    check_range("fewest_stars", static_cast<double>(options.fewest_stars), 5.0, 1e9);
    check_range("largest_factor_error", options.largest_factor_error, 0.001, 1.0);
    check_range("largest_slope", options.largest_slope, 1.02, 10.0);
    check_range("lowest_signal_to_noise", options.lowest_signal_to_noise, 0.0, 1000.0);
    check_range("largest_uncovered_share", options.largest_uncovered_share, 0.0, 1.0);

    FluxScaleReport report;
    report.channels.assign(count_channels, FluxChannel{});
    const SyntheticPhotometry photometry(
        grid, std::vector<ChannelResponse>(channels.begin(), channels.end()), sensor,
        Detector::photon_counting);

    // The spectrum of AB magnitude 0 on the grid, its signals, and the pivot wavelengths.
    std::vector<double> ab(grid.size());
    for (std::size_t k = 0; k < grid.size(); ++k) {
        ab[k] = ab_zero_flux_jansky * jansky * light_nm_per_second / (grid[k] * grid[k]);
    }
    const std::vector<double> ab_signals = photometry.signals(ab);
    for (std::size_t c = 0; c < count_channels; ++c) {
        FluxChannel& channel = report.channels[c];
        channel.uncovered_share = photometry.uncovered_share(c);
        const std::span<const double> weights = photometry.weights(c);
        double sum = 0.0;
        double inverse = 0.0;
        for (std::size_t k = 0; k < grid.size(); ++k) {
            sum += weights[k];
            inverse += weights[k] / (grid[k] * grid[k]);
        }
        channel.pivot_wavelength = inverse > 0.0 ? std::sqrt(sum / inverse) : nan;
    }

    // The photometry, and the light the aperture misses.
    std::vector<StarPosition> positions;
    for (const SpectralStar& star : stars) {
        positions.push_back(star.position);
    }
    report.photometry =
        measure_star_fluxes(image, positions, options.photometry, context.part(0.0, 0.45));
    ApertureCorrection correction;
    if (options.aperture_correction) {
        correction = aperture_correction(image, positions, report.photometry, options.photometry,
                                         context.part(0.45, 0.9));
    }
    for (std::size_t c = 0; c < count_channels; ++c) {
        report.channels[c].aperture_correction = correction.factor;
        report.channels[c].aperture_stars = correction.stars;
    }

    // The expected light of the stars with a spectrum.
    report.stars.assign(stars.size(), FluxStar{});
    std::vector<std::vector<double>> expected_sigma(stars.size(),
                                                    std::vector<double>(count_channels, 0.0));
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const SpectralStar& star = stars[i];
        FluxStar& result = report.stars[i];
        result.expected.assign(count_channels, nan);
        result.measured.assign(count_channels, nan);
        result.used.assign(count_channels, false);
        result.residual.assign(count_channels, nan);
        if (star.fluxes.empty()) {
            continue;
        }
        if (star.fluxes.size() != grid.size()) {
            throw CurveError("the spectrum of star " + count(i + 1) + " has " +
                             count(star.fluxes.size()) + " values, but the grid " +
                             count(grid.size()) + " wavelengths");
        }
        if (!std::all_of(star.fluxes.begin(), star.fluxes.end(),
                         [](double flux) { return std::isfinite(flux); })) {
            continue;
        }
        const std::vector<double> signals = photometry.signals(star.fluxes);
        for (std::size_t c = 0; c < count_channels; ++c) {
            result.expected[c] = ab_zero_flux_jansky * signals[c] / ab_signals[c];
        }
        result.from = ExpectedColour::spectrum;
    }

    // The stars without a spectrum, through G and BP - RP and the field's relation.
    const auto has_colour = [](const SpectralStar& star) {
        return std::isfinite(star.g) && std::isfinite(star.bp) && std::isfinite(star.rp);
    };
    const bool wanted = options.colour_index_stars &&
                        std::any_of(stars.begin(), stars.end(), [&](const SpectralStar& star) {
                            return star.fluxes.empty() && has_colour(star);
                        });
    if (wanted) {
        const BlackBodyPhotometry black_bodies(
            std::vector<ChannelResponse>(channels.begin(), channels.end()), sensor,
            Detector::photon_counting, Curve(), grid.front(), grid.back());
        const BlackBodyPhotometry reference(
            {ChannelResponse{"reference", {band_pass(grid.front(), grid.back())}}}, Curve(),
            Detector::photon_counting, Curve(), grid.front(), grid.back());
        const auto scale = temperature_scale();
        // ln(B_c(T) / B_ref(T)) - 0.4 ln(10) G for a star: what the relation adds to.
        const auto base = [&](const SpectralStar& star) {
            const double temperature = scale->temperature(star.bp - star.rp).temperature;
            const std::vector<double> signals = black_bodies.signals(temperature);
            const double total = reference.signals(temperature)[0];
            std::vector<double> logs(count_channels);
            for (std::size_t c = 0; c < count_channels; ++c) {
                logs[c] = std::log(signals[c] / total) - 0.4 * std::numbers::ln10 * star.g;
            }
            return logs;
        };
        std::vector<ColourRelationStar> relation_stars;
        for (std::size_t i = 0; i < stars.size(); ++i) {
            const SpectralStar& star = stars[i];
            const FluxStar& result = report.stars[i];
            if (result.from != ExpectedColour::spectrum || !has_colour(star) ||
                !bp_rp_excess(star.g, star.bp, star.rp).reliable ||
                !std::all_of(result.expected.begin(), result.expected.end(),
                             [](double value) { return value > 0.0; })) {
                continue;
            }
            const std::vector<double> logs = base(star);
            ColourRelationStar entry{.bp_rp = star.bp - star.rp, .difference = {}};
            for (std::size_t c = 0; c < count_channels; ++c) {
                entry.difference.push_back(std::log(result.expected[c]) - logs[c]);
            }
            relation_stars.push_back(std::move(entry));
        }
        report.relation = fit_colour_relation(relation_stars, options.relation);
        for (std::size_t i = 0; i < stars.size(); ++i) {
            const SpectralStar& star = stars[i];
            FluxStar& result = report.stars[i];
            if (result.from != ExpectedColour::none || !has_colour(star)) {
                continue;
            }
            if (!bp_rp_excess(star.g, star.bp, star.rp).reliable) {
                result.left_out = "unreliable colour index";
                continue;
            }
            if (!report.relation.fitted) {
                result.left_out = "no relation";
                continue;
            }
            const double bp_rp = star.bp - star.rp;
            if (bp_rp < report.relation.lowest || bp_rp > report.relation.highest) {
                result.left_out = "colour outside the relation";
                continue;
            }
            const std::vector<double> logs = base(star);
            for (std::size_t c = 0; c < count_channels; ++c) {
                result.expected[c] = std::exp(logs[c] + report.relation.difference(c, bp_rp));
                expected_sigma[i][c] = std::max(report.relation.scatter[c], 0.01);
            }
            result.from = ExpectedColour::field_relation;
        }
    }

    // Who takes part, and the points of each channel.
    std::vector<std::size_t> taking;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        FluxStar& result = report.stars[i];
        const StarPhotometry& measured = report.photometry.stars[i];
        std::string& reason = result.left_out;
        if (!reason.empty()) {
            // Left out for its colour index.
        } else if (result.from == ExpectedColour::none) {
            reason = "no spectrum";
        } else if (!measured.found) {
            reason = "not found";
        } else if (measured.edge) {
            reason = "at the edge";
        } else if (measured.saturated) {
            reason = "saturated";
        } else if (measured.blended) {
            reason = "blended";
        } else {
            for (std::size_t c = 0; c < count_channels; ++c) {
                if (!(measured.signal_to_noise[c] >= options.lowest_signal_to_noise) ||
                    !(measured.flux[c] > 0.0) || !(result.expected[c] > 0.0)) {
                    reason = "faint";
                }
            }
        }
        if (measured.found) {
            for (std::size_t c = 0; c < count_channels; ++c) {
                result.measured[c] = measured.flux[c] * correction.factor;
            }
        }
        if (reason.empty()) {
            taking.push_back(i);
        }
    }
    if (taking.size() < options.fewest_stars) {
        report.refusal = "Only " + count(taking.size()) + " of the " + count(stars.size()) +
                         " catalogue stars could be measured (the others are left out: not "
                         "found, saturated, blended, at the edge, faint, or without a spectrum "
                         "and not to be tied to the stars with one); the calibration needs at "
                         "least " +
                         count(options.fewest_stars) + ".";
        return report;
    }

    std::vector<bool> rejected_somewhere(stars.size(), false);
    std::vector<std::size_t> used_count(stars.size(), 0);
    for (std::size_t c = 0; c < count_channels; ++c) {
        FluxChannel& channel = report.channels[c];
        std::vector<double> x;
        std::vector<double> y;
        std::vector<double> sigma;
        for (const std::size_t i : taking) {
            const StarPhotometry& measured = report.photometry.stars[i];
            const FluxStar& star = report.stars[i];
            x.push_back(std::log(star.expected[c]));
            y.push_back(std::log(star.measured[c]));
            sigma.push_back(
                std::hypot(measured.uncertainty[c] / measured.flux[c], expected_sigma[i][c]));
        }
        const detail::RobustLine fixed_fit =
            detail::fit_robust_line(x, y, sigma, false, options.rejection);
        const detail::RobustLine free_fit =
            detail::fit_robust_line(x, y, sigma, true, options.rejection);
        if (!fixed_fit.ok) {
            report.refusal = "The stars give no factor for " + channel_name(c, count_channels) +
                             ": too few of them agree.";
            return report;
        }
        const double intercept = fixed_fit.line.intercept;
        channel.factor = std::exp(-intercept);
        // The aperture correction is common to all stars: its error adds to the factor's.
        channel.factor_error = std::hypot(fixed_fit.line.intercept_error, correction.error);
        channel.zero_point = ab_magnitude_of_jansky - 2.5 * std::log10(channel.factor);
        channel.zero_point_error = magnitudes_per_log * channel.factor_error;
        channel.scatter = fixed_fit.line.scatter;
        channel.intrinsic_scatter = fixed_fit.line.intrinsic_scatter;
        channel.used = fixed_fit.line.used;
        channel.rejected = fixed_fit.line.rejected;
        if (free_fit.ok && !free_fit.line.slope_fixed) {
            channel.slope = free_fit.line.slope;
            channel.slope_error = free_fit.line.slope_error;
        }
        double faintest = std::numeric_limits<double>::infinity();
        double brightest = 0.0;
        for (std::size_t k = 0; k < taking.size(); ++k) {
            FluxStar& star = report.stars[taking[k]];
            star.residual[c] = fixed_fit.residual[k];
            star.used[c] = fixed_fit.weight[k] > 0.0;
            if (star.used[c]) {
                ++used_count[taking[k]];
                faintest = std::min(faintest, star.expected[c]);
                brightest = std::max(brightest, star.expected[c]);
            } else {
                rejected_somewhere[taking[k]] = true;
            }
        }
        channel.faintest = faintest;
        channel.brightest = brightest;
    }
    for (const std::size_t i : taking) {
        FluxStar& star = report.stars[i];
        if (used_count[i] == count_channels) {
            ++report.used;
            ++(star.from == ExpectedColour::spectrum ? report.spectrum_used
                                                     : report.colour_index_used);
        } else {
            ++report.rejected;
            star.left_out = "off the relation";
        }
    }

    // The background, and the sky's brightness there.
    StatisticsOptions statistics;
    statistics.compute.median = true;
    statistics.compute.mad = true;
    const std::vector<ChannelStatistics> levels =
        image_statistics(image, statistics, context.part(0.9, 1.0));
    for (std::size_t c = 0; c < count_channels; ++c) {
        FluxChannel& channel = report.channels[c];
        channel.background = levels[c].median;
        channel.background_noise = mad_scale * levels[c].mad;
        if (channel.background > sky_noise_widths * channel.background_noise) {
            channel.sky_brightness =
                surface_brightness(channel.background, channel.zero_point, pixel_scale);
        }
    }

    // Warnings, then the refusals, the gravest first.
    for (std::size_t c = 0; c < count_channels; ++c) {
        const FluxChannel& channel = report.channels[c];
        const std::string name = channel_name(c, count_channels);
        if (channel.uncovered_share > options.largest_uncovered_share) {
            report.warnings.push_back(
                "The spectra end before the response of " + name +
                " does: " + fixed(channel.uncovered_share * 100.0, 1) + " % of it lies outside " +
                detail::shortest_real_text(grid.front()) + " to " +
                detail::shortest_real_text(grid.back()) + " nm and is not counted.");
        }
        if (!std::isfinite(channel.slope)) {
            report.warnings.push_back("The stars of " + name +
                                      " span too small a range of brightness to tell whether "
                                      "the image is linear.");
        } else if (std::abs(std::log(channel.slope)) > slope_warning &&
                   channel.slope >= 1.0 / options.largest_slope &&
                   channel.slope <= options.largest_slope) {
            report.warnings.push_back("The light measured in " + name +
                                      " grows with the expected light at a slope of " +
                                      fixed(channel.slope, 3) +
                                      " instead of 1: the image may not be quite linear, or "
                                      "the faint stars' background is off.");
        }
        if (!(channel.background > sky_noise_widths * channel.background_noise)) {
            report.warnings.push_back(
                "The background of " + name + " lies at " +
                detail::shortest_real_text(channel.background) + ", within " +
                detail::shortest_real_text(sky_noise_widths) + " noise widths of 0: it was " +
                "taken off (gradient or background removal) or the sky is very dark, so the " +
                "sky's brightness cannot be read from it. The factor does not depend on it.");
        }
    }
    if (options.aperture_correction && correction.stars < fewest_aperture_stars) {
        report.warnings.push_back(
            "Only " + count(correction.stars) +
            " single bright stars could measure the light outside the aperture, so it was not "
            "corrected for: the factors may be a few percent too high. A larger Aperture "
            "loses less.");
    } else if (correction.factor > largest_aperture_correction) {
        report.warnings.push_back(
            "The stars hold " + fixed((correction.factor - 1.0) * 100.0, 0) +
            " % more light outside the aperture than in it: wide wings, a halo, or a background "
            "that is not flat around them. The factors are corrected for it; a larger Aperture "
            "makes them surer.");
    }
    const std::size_t usable = taking.size();
    for (std::size_t c = 0; c < count_channels; ++c) {
        const FluxChannel& channel = report.channels[c];
        const std::string name = channel_name(c, count_channels);
        if (channel.used < options.fewest_stars) {
            report.refusal = "Only " + count(channel.used) + " of " + count(usable) +
                             " stars agree with their expected light in " + name +
                             "; the calibration needs at least " + count(options.fewest_stars) +
                             ".";
            return report;
        }
        if (2 * channel.used < usable) {
            report.refusal = "Most stars (" + count(usable - channel.used) + " of " +
                             count(usable) + ") disagree with their expected light in " + name +
                             ": the curves may not describe the camera, the image may not be "
                             "linear, or the stars may be matched with the wrong ones.";
            return report;
        }
        if (std::isfinite(channel.slope) && !(channel.slope >= 1.0 / options.largest_slope &&
                                              channel.slope <= options.largest_slope)) {
            report.refusal = "The light measured in " + name +
                             " grows with the expected light at a slope of " +
                             fixed(channel.slope, 3) +
                             " instead of 1: the image is not linear (stretched, or clipped "
                             "in its bright stars). Calibrate the linear image.";
            return report;
        }
        if (!(channel.factor_error <= options.largest_factor_error)) {
            report.refusal = "The factor of " + name + " is too uncertain: by " +
                             fixed(channel.factor_error * 100.0, 1) + " %, more than " +
                             fixed(options.largest_factor_error * 100.0, 1) +
                             " %; more stars or brighter ones are needed.";
            return report;
        }
    }
    return report;
}

// --- The header -------------------------------------------------------------------------------

double FluxChannelScale::factor() const {
    return ab_zero_flux_jansky * std::pow(10.0, -0.4 * zero_point);
}

std::string flux_keyword(std::size_t quantity, std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return mono_names.at(quantity);
    }
    return std::string(colour_stems.at(quantity)) + colour_letters.at(channel);
}

namespace {

/// Whether write_flux_scale writes a keyword of this name; BUNIT only where it names the flux
/// unit: another unit stays.
bool of_flux_scale(const HeaderKeyword& keyword) {
    for (std::size_t quantity = 0; quantity < 4; ++quantity) {
        if (keyword.name == mono_names[quantity]) {
            return true;
        }
        for (const char letter : colour_letters) {
            if (keyword.name == std::string(colour_stems[quantity]) + letter) {
                return true;
            }
        }
    }
    for (const char* name : common_names) {
        if (keyword.name == name) {
            if (keyword.name == "BUNIT") {
                const auto* text = std::get_if<std::string>(&keyword.value);
                return text != nullptr && *text == flux_sample_unit;
            }
            return true;
        }
    }
    return false;
}

} // namespace

void remove_flux_scale(ImageMetadata& metadata) { std::erase_if(metadata.keywords, of_flux_scale); }

bool holds_flux_scale(const ImageMetadata& metadata) {
    ImageMetadata without;
    without.keywords = metadata.keywords;
    remove_flux_scale(without);
    return without.keywords.size() != metadata.keywords.size();
}

bool remove_stale_flux_scale(ImageMetadata& metadata, const ProcessDeclaration& declaration,
                             const ParameterSet& parameters) {
    const bool keeps =
        declaration.keeps_flux_scale &&
        !(declaration.changes_flux_scale_with && declaration.changes_flux_scale_with(parameters));
    if (keeps || declaration.header_only || declaration.makes_selection) {
        return false;
    }
    const std::size_t before = metadata.keywords.size();
    remove_flux_scale(metadata);
    return metadata.keywords.size() != before;
}

std::string flux_scale_removed_message(std::string_view label) {
    return std::string(label) +
           " changes what one unit of the samples stands for: the flux calibration recorded in "
           "the header no longer held and was removed (PHOTZP and the keywords with it).";
}

void report_flux_scale_removed(bool held_before, const ImageMetadata& after, std::string_view label,
                               const ExecutionContext& context) {
    if (held_before && !holds_flux_scale(after)) {
        context.report_caution(flux_scale_removed_message(label));
    }
}

std::string flux_scale_edited_message(const ImageMetadata& before, const ImageMetadata& after,
                                      std::string_view label) {
    if (!holds_flux_scale(before) || !holds_flux_scale(after)) {
        return {};
    }
    // The values under a name, in the order of the header: the first is the one that is read.
    const auto values = [](const ImageMetadata& metadata, const std::string& name) {
        std::vector<HeaderValue> found;
        for (const HeaderKeyword& keyword : metadata.keywords) {
            if (keyword.name == name && of_flux_scale(keyword)) {
                // 21 and 21.0 are the same value.
                const auto* whole = std::get_if<std::int64_t>(&keyword.value);
                found.push_back(whole != nullptr ? HeaderValue(static_cast<double>(*whole))
                                                 : keyword.value);
            }
        }
        return found;
    };
    std::vector<std::string> changed;
    for (const ImageMetadata* metadata : {&before, &after}) {
        for (const HeaderKeyword& keyword : metadata->keywords) {
            if (of_flux_scale(keyword) &&
                std::find(changed.begin(), changed.end(), keyword.name) == changed.end() &&
                values(before, keyword.name) != values(after, keyword.name)) {
                changed.push_back(keyword.name);
            }
        }
    }
    if (changed.empty()) {
        return {};
    }
    std::string names;
    for (const std::string& name : changed) {
        names += (names.empty() ? "" : ", ") + name;
    }
    return std::string(label) + " changed a part of the flux calibration in the header (" + names +
           "). The samples are as before, so the calibration may no longer fit them: a changed "
           "zero point is used as it stands, and without the zero point of a channel the image "
           "counts as not calibrated. Flux Calibration measures it anew.";
}

void report_flux_scale_edited(const ImageMetadata& before, const ImageMetadata& after,
                              std::string_view label, const ExecutionContext& context) {
    if (const std::string text = flux_scale_edited_message(before, after, label); !text.empty()) {
        context.report_caution(text);
    }
}

void write_flux_scale(ImageMetadata& metadata, const FluxScale& scale) {
    const std::size_t channels = scale.channels.size();
    if (channels != 1 && channels != 3) {
        throw ParameterError("scale", "a flux calibration has one or three channels");
    }
    remove_flux_scale(metadata);
    if (scale.samples_scaled) {
        std::erase_if(metadata.keywords,
                      [](const HeaderKeyword& keyword) { return keyword.name == "BUNIT"; });
    }
    std::vector<HeaderKeyword>& keywords = metadata.keywords;
    const auto round_to = [](double value, double step) { return std::round(value / step) * step; };
    for (std::size_t c = 0; c < channels; ++c) {
        const FluxChannelScale& channel = scale.channels[c];
        const std::string which =
            channels == 1 ? std::string() : std::string(" ") + colour_names[c];
        keywords.push_back({flux_keyword(0, c, channels), channel.zero_point,
                            "[mag] AB zero point" + which + ", m = ZP - 2.5 log(sum)"});
        keywords.push_back({flux_keyword(1, c, channels), channel.zero_point_error,
                            "[mag] error of the zero point" + which});
        keywords.push_back({flux_keyword(2, c, channels),
                            round_to(channel.pivot_wavelength * 10.0, 0.01),
                            "[Angstrom] pivot wavelength" + which});
        keywords.push_back({flux_keyword(3, c, channels), channel.passband, "passband" + which});
    }
    keywords.push_back({"PHOTSYS", std::string("AB"), "photometric system of the zero points"});
    keywords.push_back({"FLUXCAL", std::string("ABSOLUTE"), "flux calibrated on catalogue stars"});
    keywords.push_back({"FLUXCAT", scale.catalogue, "catalogue of the flux calibration"});
    keywords.push_back({"FLUXPSCL", scale.pixel_scale, "[arcsec] pixel scale of the zero points"});
    if (scale.samples_scaled) {
        keywords.push_back(
            {"BUNIT", std::string(flux_sample_unit), "samples scaled to surface brightness"});
    }
}

void rescale_flux_scale(ImageMetadata& metadata, double factor) {
    if (!std::isfinite(factor) || !(factor > 0.0) || std::abs(factor - 1.0) <= 1e-12) {
        return;
    }
    for (HeaderKeyword& keyword : metadata.keywords) {
        const bool zero_point =
            keyword.name == mono_names[0] ||
            std::any_of(colour_letters.begin(), colour_letters.end(), [&](char letter) {
                return keyword.name == std::string(colour_stems[0]) + letter;
            });
        if (!zero_point && keyword.name != "FLUXPSCL") {
            continue;
        }
        double value = 0.0;
        if (const auto* real = std::get_if<double>(&keyword.value)) {
            value = *real;
        } else if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            value = static_cast<double>(*integer);
        } else {
            continue;
        }
        keyword.value = zero_point ? value - 5.0 * std::log10(factor) : value * factor;
    }
}

std::optional<FluxScale> read_flux_scale(const ImageMetadata& metadata, std::size_t channels) {
    if (channels != 1 && channels != 3) {
        return std::nullopt;
    }
    FluxScale scale;
    for (std::size_t c = 0; c < channels; ++c) {
        FluxChannelScale channel;
        const std::optional<double> zero_point =
            keyword_number(metadata, flux_keyword(0, c, channels));
        if (!zero_point) {
            return std::nullopt;
        }
        channel.zero_point = *zero_point;
        channel.zero_point_error =
            keyword_number(metadata, flux_keyword(1, c, channels)).value_or(nan);
        channel.pivot_wavelength =
            keyword_number(metadata, flux_keyword(2, c, channels)).value_or(nan) / 10.0;
        channel.passband = keyword_text(metadata, flux_keyword(3, c, channels));
        scale.channels.push_back(std::move(channel));
    }
    scale.pixel_scale = keyword_number(metadata, "FLUXPSCL").value_or(nan);
    scale.catalogue = keyword_text(metadata, "FLUXCAT");
    scale.samples_scaled = keyword_text(metadata, "BUNIT") == flux_sample_unit;
    // Where the keywords did not follow a resampling, the zero points move with the area of the
    // pixels: the samples keep their surface brightness.
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (reading.solution) {
        const double present = reading.solution->pixel_scale();
        if (std::isfinite(scale.pixel_scale) && scale.pixel_scale > 0.0 && present > 0.0 &&
            std::abs(present / scale.pixel_scale - 1.0) > 1e-6) {
            for (FluxChannelScale& channel : scale.channels) {
                channel.zero_point += 5.0 * std::log10(scale.pixel_scale / present);
            }
        }
        if (present > 0.0) {
            scale.pixel_scale = present;
        }
    }
    return scale;
}

double surface_brightness(double value, double zero_point, double pixel_scale) {
    if (!(value > 0.0) || !(pixel_scale > 0.0) || !std::isfinite(zero_point)) {
        return nan;
    }
    return zero_point - 2.5 * std::log10(value / (pixel_scale * pixel_scale));
}

} // namespace starbench
