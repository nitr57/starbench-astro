// SPDX-License-Identifier: GPL-3.0-or-later

// The spectrophotometric colour calibration of an image (starbench/spectral_calibration.h):
// photometry of the stars at their positions, synthetic photometry of their spectra and of the
// white reference, the fit, and the application of its factors with the processes
// colour_balance and neutral_background.

#include <starbench/spectral_calibration.h>

#include "text/number_text.h"

#include <starbench/star_colour.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

const double nan = std::numeric_limits<double>::quiet_NaN();

void check_range(const char* name, double value, double lowest, double highest) {
    if (!(value >= lowest && value <= highest)) {
        throw ParameterError(name, detail::shortest_real_text(value) +
                                       " is outside the allowed range " +
                                       detail::shortest_real_text(lowest) + " to " +
                                       detail::shortest_real_text(highest));
    }
}

const Process& process_of(std::string_view identifier) {
    const Process* process = find_process(identifier);
    if (process == nullptr) {
        throw ProcessError("the process " + std::string(identifier) + " is missing");
    }
    return *process;
}

/// The natural logarithms of red over green and blue over green of signals.
std::array<double, 2> log_colours(const std::array<double, 3>& signals) {
    return {std::log(signals[0] / signals[1]), std::log(signals[2] / signals[1])};
}

/// How far outside the colours of the stars that calibrated the field's relation a star may lie
/// before its expected colour counts as extrapolated, in magnitudes of BP - RP.
constexpr double relation_margin = 0.05;

/// The expected signals of the stars without a spectrum from their colour index (star_colour.h),
/// with the standard deviations of their expected colours, and the report on how.
void colour_index_colours(const SpectrumGrid& grid, std::span<const SpectralStar> stars,
                          const CameraResponse& camera, const SpectralColourOptions& options,
                          SpectralColourReport& report,
                          std::vector<std::array<double, 2>>& expected_uncertainty) {
    const auto has_colour = [](const SpectralStar& star) {
        return std::isfinite(star.g) && std::isfinite(star.bp) && std::isfinite(star.rp);
    };
    const bool needed = std::any_of(stars.begin(), stars.end(), [&](const SpectralStar& star) {
        return star.fluxes.empty() && has_colour(star);
    });
    if (!needed) {
        return;
    }
    const auto scale = temperature_scale();
    // Over the grid of the spectra only, so that black bodies and spectra count the same light.
    const BlackBodyPhotometry black_bodies(
        std::vector<ChannelResponse>(camera.channels.begin(), camera.channels.end()), camera.sensor,
        camera.detector, Curve(), grid.front(), grid.back());
    const auto black_body_signals = [&](double temperature) {
        const std::vector<double> signals = black_bodies.signals(temperature);
        return std::array<double, 3>{signals[0], signals[1], signals[2]};
    };

    // The stars with a spectrum and a colour index that can be trusted, inside the range of the
    // colour-temperature relation: how far their colours lie from those of their black bodies.
    std::vector<ColourRelationStar> relation_stars;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const SpectralStar& star = stars[i];
        if (report.expected_from[i] != ExpectedColour::spectrum || !has_colour(star) ||
            !bp_rp_excess(star.g, star.bp, star.rp).reliable) {
            continue;
        }
        const double bp_rp = star.bp - star.rp;
        const ColourTemperature temperature = scale->temperature(bp_rp);
        const std::array<double, 3>& expected = report.expected[i];
        if (temperature.range != ColourRange::inside ||
            !(expected[0] > 0.0 && expected[1] > 0.0 && expected[2] > 0.0)) {
            continue;
        }
        const std::array<double, 2> spectrum = log_colours(expected);
        const std::array<double, 2> black_body =
            log_colours(black_body_signals(temperature.temperature));
        relation_stars.push_back(
            ColourRelationStar{bp_rp, {spectrum[0] - black_body[0], spectrum[1] - black_body[1]}});
    }
    ColourIndexReport& colour_index = report.colour_index;
    ColourRelation& relation = colour_index.relation;
    relation = fit_colour_relation(relation_stars, options.relation);
    if (!options.field_relation && relation.fitted) {
        relation.fitted = false;
        relation.reason = "the field's relation is not used";
        relation.coefficients.clear();
        relation.scatter.clear();
    }
    // The standard deviations of the expected colours: the scatter of the stars with a
    // spectrum around the field's relation, or around their black bodies, where enough of them
    // show it; else the default.
    const bool measured = relation.stars >= options.relation.fewest_stars;
    colour_index.uncertainty_measured = measured;
    for (std::size_t colour = 0; colour < 2; ++colour) {
        const double spread = relation.fitted ? relation.scatter[colour]
                              : measured      ? relation.black_body_scatter[colour]
                                              : options.black_body_uncertainty;
        colour_index.uncertainty[colour] = std::max(spread, options.least_colour_uncertainty);
    }

    for (std::size_t i = 0; i < stars.size(); ++i) {
        const SpectralStar& star = stars[i];
        if (report.expected_from[i] != ExpectedColour::none || !has_colour(star)) {
            continue;
        }
        if (!bp_rp_excess(star.g, star.bp, star.rp).reliable) {
            report.left_out[i] = "unreliable colour index";
            ++colour_index.unreliable;
            continue;
        }
        const double bp_rp = star.bp - star.rp;
        const ColourTemperature temperature = scale->temperature(bp_rp);
        const std::array<double, 3> signals = black_body_signals(temperature.temperature);
        std::array<double, 2> uncertainty = colour_index.uncertainty;
        if (temperature.range != ColourRange::inside) {
            // Bluer or redder than the colour-temperature relation holds: its temperature is
            // held at the relation's end, and its colour is no better known than without stars
            // to compare with.
            ++colour_index.outside_relation;
            for (double& spread : uncertainty) {
                spread = std::max(spread, options.black_body_uncertainty);
            }
        }
        if (relation.fitted) {
            report.expected[i] = {signals[0] * std::exp(relation.difference(0, bp_rp)), signals[1],
                                  signals[2] * std::exp(relation.difference(1, bp_rp))};
            report.expected_from[i] = ExpectedColour::field_relation;
            // Beyond the colours that calibrated it, the relation is held at its end: as
            // uncertain there as a black body.
            if (bp_rp < relation.lowest - relation_margin ||
                bp_rp > relation.highest + relation_margin) {
                for (std::size_t colour = 0; colour < 2; ++colour) {
                    uncertainty[colour] =
                        std::max(uncertainty[colour], relation.black_body_scatter[colour]);
                }
            }
        } else {
            report.expected[i] = signals;
            report.expected_from[i] = ExpectedColour::black_body;
        }
        expected_uncertainty[i] = uncertainty;
    }
}

} // namespace

SpectralColourReport calibrate_colour_from_spectra(const Image& image, const SpectrumGrid& grid,
                                                   std::span<const SpectralStar> stars,
                                                   const CameraResponse& camera,
                                                   const Curve& white_reference,
                                                   const SpectralColourOptions& options,
                                                   const ExecutionContext& context) {
    if (image.channels() != 3) {
        throw ParameterError("image", "the colour calibration needs an image with three "
                                      "channels (red, green, blue)");
    }
    check_range("lowest_signal_to_noise", options.lowest_signal_to_noise, 0.0, 1000.0);
    check_range("largest_uncovered_share", options.largest_uncovered_share, 0.0, 1.0);
    check_range("black_body_uncertainty", options.black_body_uncertainty, 0.0, 1.0);
    check_range("least_colour_uncertainty", options.least_colour_uncertainty, 0.0, 1.0);
    if (!options.line_reference && white_reference.empty() &&
        options.fit.white_point == WhitePoint::reference) {
        throw CurveError("the colour calibration needs a white reference");
    }

    SpectralColourReport report;
    const SyntheticPhotometry photometry(
        grid, std::vector<ChannelResponse>(camera.channels.begin(), camera.channels.end()),
        camera.sensor, camera.detector);
    for (std::size_t c = 0; c < 3; ++c) {
        report.uncovered_share[c] = photometry.uncovered_share(c);
    }
    report.white_expected = {nan, nan, nan};
    if (options.line_reference) {
        report.white_expected = *options.line_reference;
    } else if (!white_reference.empty()) {
        for (std::size_t c = 0; c < 3; ++c) {
            report.white_expected[c] =
                synthetic_signal(white_reference, camera.channels[c], camera.sensor,
                                 camera.detector, grid.front(), grid.back());
        }
    }

    std::vector<StarPosition> positions;
    for (const SpectralStar& star : stars) {
        positions.push_back(star.position);
    }
    report.photometry = measure_star_fluxes(image, positions, options.photometry, context);

    report.expected.assign(stars.size(), {nan, nan, nan});
    report.expected_from.assign(stars.size(), ExpectedColour::none);
    report.left_out.assign(stars.size(), std::string());
    report.fit_index.assign(stars.size(), SIZE_MAX);
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const SpectralStar& star = stars[i];
        bool spectrum = !star.fluxes.empty();
        if (spectrum && star.fluxes.size() != grid.size()) {
            throw CurveError(
                "the spectrum of star " + detail::integer_text(static_cast<std::int64_t>(i + 1)) +
                " has " + detail::integer_text(static_cast<std::int64_t>(star.fluxes.size())) +
                " values, but the grid " +
                detail::integer_text(static_cast<std::int64_t>(grid.size())) + " wavelengths");
        }
        for (const double flux : star.fluxes) {
            spectrum = spectrum && std::isfinite(flux);
        }
        if (spectrum) {
            const std::vector<double> signals = photometry.signals(star.fluxes);
            report.expected[i] = {signals[0], signals[1], signals[2]};
            report.expected_from[i] = ExpectedColour::spectrum;
        }
    }
    // The stars without a spectrum, through their colour index.
    std::vector<std::array<double, 2>> expected_uncertainty(stars.size(), {0.0, 0.0});
    if (options.colour_index_stars) {
        colour_index_colours(grid, stars, camera, options, report, expected_uncertainty);
    }

    std::vector<ColourFitStar> fit_stars;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const StarPhotometry& measured = report.photometry.stars[i];
        std::string& reason = report.left_out[i];
        if (!reason.empty()) {
            // Left out for its colour index.
        } else if (report.expected_from[i] == ExpectedColour::none) {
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
            for (std::size_t c = 0; c < 3; ++c) {
                if (!(measured.signal_to_noise[c] >= options.lowest_signal_to_noise)) {
                    reason = "faint";
                }
            }
        }
        if (!reason.empty()) {
            continue;
        }
        ColourFitStar fit_star;
        for (std::size_t c = 0; c < 3; ++c) {
            fit_star.measured[c] = measured.flux[c];
            fit_star.uncertainty[c] = measured.uncertainty[c];
            fit_star.expected[c] = report.expected[i][c];
        }
        fit_star.expected_uncertainty = expected_uncertainty[i];
        report.fit_index[i] = fit_stars.size();
        fit_stars.push_back(fit_star);
    }

    report.fit = fit_colour(fit_stars, report.white_expected, options.fit);
    for (std::size_t i = 0; i < stars.size(); ++i) {
        const std::size_t entry = report.fit_index[i];
        if (entry < report.fit.stars.size() && report.fit.stars[entry].used[0] &&
            report.fit.stars[entry].used[1]) {
            ++(report.expected_from[i] == ExpectedColour::spectrum ? report.spectrum_used
                                                                   : report.colour_index_used);
        }
    }
    const std::array<const char*, 3> names{"red", "green", "blue"};
    for (std::size_t c = 0; c < 3; ++c) {
        if (report.uncovered_share[c] > options.largest_uncovered_share) {
            report.fit.warnings.push_back(
                std::string("The spectra end before the ") + names[c] + " channel does: " +
                detail::shortest_real_text(std::round(report.uncovered_share[c] * 1000.0) / 10.0) +
                " % of its response lies outside " + detail::shortest_real_text(grid.front()) +
                " to " + detail::shortest_real_text(grid.back()) + " nm and is not counted.");
        }
    }
    return report;
}

void apply_colour_factors(Image& image, const std::array<double, 3>& factors,
                          bool neutralise_background, const ExecutionContext& context) {
    const Process& balance = process_of("colour_balance");
    ParameterSet parameters = balance.default_parameters();
    parameters.set("red", factors[0]);
    parameters.set("green", factors[1]);
    parameters.set("blue", factors[2]);
    parameters.set("keep_brightness", false);
    if (!neutralise_background) {
        balance.apply(image, parameters, context);
        return;
    }
    // On a copy, so that a failure of the second process leaves the image as it was.
    Image result = image;
    balance.apply(result, parameters, context.part(0.0, 0.5));
    const Process& neutral = process_of("neutral_background");
    neutral.apply(result, neutral.default_parameters(), context.part(0.5, 1.0));
    image = std::move(result);
}

} // namespace starbench
