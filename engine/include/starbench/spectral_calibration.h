// SPDX-License-Identifier: GPL-3.0-or-later

// Spectrophotometric colour calibration of a linear RGB image: three channel factors that make
// a white reference neutral, found from stars whose spectra are known.
//
// For every star the expected signals in red, green and blue follow from its spectrum and the
// camera's curves (synthetic_photometry.h); the measured ones from the image
// (star_photometry.h). In logarithms of the colour ratios,
//
//     y = ln(measured red / measured green),  x = ln(expected red / expected green)
//
// (and the same for blue over green), a camera that differs from the curves only by a gain per
// channel puts the stars on a line of slope 1, y = a + x, whose intercept a is the logarithm of
// the gain ratio. The line is fitted robustly, with the slope free unless told otherwise (a slope
// away from 1 means the curves do not quite describe the camera), and evaluated at the white
// reference's expected ratio x_w: the factor of red relative to green is exp(-(a + b x_w)), which
// turns the measured ratio of the white reference into 1.
// docs/processes/spectrophotometric_colour_calibration.md gives the method, its references and its
// limits.
//
//     starbench::CameraResponse camera;
//     camera.channels = {{"Red", {red_filter}}, {"Green", {green_filter}},
//                        {"Blue", {blue_filter}}};
//     camera.sensor = starbench::flat_quantum_efficiency();
//     std::vector<starbench::SpectralStar> stars = ...;   // positions and catalogue spectra
//     const starbench::SpectralColourReport report = starbench::calibrate_colour_from_spectra(
//         image, starbench::gaia_xp_wavelengths(), stars, camera,
//         starbench::find_curve("black_body_5772").value());
//     if (report.fit.refusal) { /* show *report.fit.refusal */ }
//     else { starbench::apply_colour_factors(image, report.fit.factors, true); }

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_colour.h>
#include <starbench/star_photometry.h>
#include <starbench/synthetic_photometry.h>

#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench {

// --- The fit ----------------------------------------------------------------------------------

/// One star for the fit: its measured and expected signals in red, green and blue.
struct ColourFitStar {
    /// Background-subtracted fluxes from the image.
    std::array<double, 3> measured{};
    /// Their standard deviations; 0 where unknown (the scatter of the stars then sets the
    /// weights alone).
    std::array<double, 3> uncertainty{};
    /// The signals the star's spectrum gives with the camera's curves (any common scale).
    std::array<double, 3> expected{};
    /// The standard deviations of the natural logarithms of the expected ratios red over green
    /// and blue over green: 0 for a measured spectrum, more for colours that come from a
    /// colour index (star_colour.h). They add to the variance of the star's measured colour.
    std::array<double, 2> expected_uncertainty{};
};

/// To which factor the others are related.
enum class FactorNormalisation {
    /// Green is 1: the green channel keeps its level, as in a camera's white balance.
    green,
    /// The largest factor is 1: no channel becomes brighter.
    largest,
};

/// What comes out neutral.
enum class WhitePoint {
    /// The white reference spectrum.
    reference,
    /// The typical star: the median expected colour of the stars used ("optimised for stars"),
    /// for narrowband images whose stars would otherwise look strongly tinted.
    median_star,
};

/// How the fit works and when it refuses.
struct ColourFitOptions {
    /// Fit the slope of the line; false fixes it at 1 (the curves are taken as exact and only the
    /// gains are fitted).
    bool free_slope = true;
    /// Tukey's biweight tuning constant c in units of each star's own uncertainty (its measurement
    /// error and the intrinsic scatter of the stars together): stars further from the line than c
    /// are rejected. From 2 to 10; 4.685 gives 95 % efficiency for Gaussian errors.
    double rejection = 4.685;
    /// The fit refuses with fewer stars used (in both colours). At least 3 (5 with a free
    /// slope).
    std::size_t fewest_stars = 10;
    /// The fit refuses when a factor's relative standard error exceeds this. From 0.001 to 1.
    double largest_factor_error = 0.05;
    /// The fit refuses when a slope lies outside 1 / this .. this. From 1.1 to 10.
    double largest_slope = 2.0;
    FactorNormalisation normalisation = FactorNormalisation::green;
    WhitePoint white_point = WhitePoint::reference;
};

/// The line of one colour (red over green, or blue over green).
struct ColourLine {
    /// y = intercept + slope * x in natural logarithms of the ratios.
    double intercept = 0.0;
    double slope = 1.0;
    /// Standard errors of intercept and slope (the slope's 0 when fixed).
    double intercept_error = 0.0;
    double slope_error = 0.0;
    /// The scatter of the stars around the line beyond their measurement errors (the colour
    /// errors of the catalogue spectra, for instance), in natural logarithms (about a fraction).
    double intrinsic_scatter = 0.0;
    /// The robust standard deviation of the residuals of the stars used (1.4826 times their
    /// median absolute residual), in natural logarithms: the quality of the fit.
    double scatter = 0.0;
    /// The expected log ratio of the white point, and the fitted measured log ratio there with its
    /// standard error.
    double white_expected = 0.0;
    double white_measured = 0.0;
    double white_error = 0.0;
    /// The range of x of the stars used.
    double expected_lowest = 0.0;
    double expected_highest = 0.0;
    /// Stars used and rejected as outliers in this colour.
    std::size_t used = 0;
    std::size_t rejected = 0;
    /// The slope was fixed at 1 although free_slope asked for it free, because the stars span too
    /// small a range of colours to tell it.
    bool slope_fixed = false;
};

/// What the fit says about one star.
struct ColourFitStarResult {
    /// False for a star with a measured or expected signal at or below 0 or not finite: it takes
    /// no part (counted in ColourFitResult::unusable).
    bool usable = false;
    /// Per colour (0: red over green, 1: blue over green): x, y, the residual y - line(x), its
    /// standard deviation from the measurement and the intrinsic scatter, the final biweight
    /// weight (0 to 1), and whether the star is used (weight above 0).
    std::array<double, 2> expected{};
    std::array<double, 2> measured{};
    std::array<double, 2> residual{};
    std::array<double, 2> sigma{};
    std::array<double, 2> weight{};
    std::array<bool, 2> used{};
};

/// The result of the fit.
struct ColourFitResult {
    /// The factors of red, green and blue: multiplied with the channels, they make the white
    /// point neutral. Normalised as asked. Computed also when the fit refuses, if it got that far
    /// (NaN otherwise), for showing.
    std::array<double, 3> factors{};
    /// Their relative standard errors, relative to green (whose own is therefore 0).
    std::array<double, 3> factor_errors{};
    /// Red over green, blue over green.
    std::array<ColourLine, 2> lines{};
    /// One per star given, in their order.
    std::vector<ColourFitStarResult> stars;
    /// Stars used in both colours, rejected in at least one, and unusable.
    std::size_t used = 0;
    std::size_t rejected = 0;
    std::size_t unusable = 0;
    /// Why the factors must not be applied, for the user; nothing when they may.
    std::optional<std::string> refusal;
    /// Things the user should know although the factors may be applied.
    std::vector<std::string> warnings;
};

/// Fits the colour lines and gives the factors for the white point white_expected (the signals of
/// the white reference with the camera's curves; unused with WhitePoint::median_star). Throws
/// ParameterError for options outside their ranges and for a white reference signal at or below
/// 0. The fit is serial and deterministic.
[[nodiscard]] ColourFitResult fit_colour(std::span<const ColourFitStar> stars,
                                         const std::array<double, 3>& white_expected,
                                         const ColourFitOptions& options = {});

// --- From an image ----------------------------------------------------------------------------

/// A star at a position in the image, with its spectrum or its Gaia magnitudes or both.
struct SpectralStar {
    StarPosition position;
    /// F_lambda sampled on the grid given to calibrate_colour_from_spectra (any common scale;
    /// a star's scale does not matter); empty for a star without a spectrum.
    std::vector<double> fluxes;
    /// Gaia's G, BP and RP (Vega magnitudes; NaN where not known). A star without a spectrum
    /// is calibrated through its colour index BP - RP (SpectralColourOptions::colour_index_stars);
    /// those of stars with a spectrum calibrate the field's relation.
    double g = std::numeric_limits<double>::quiet_NaN();
    double bp = std::numeric_limits<double>::quiet_NaN();
    double rp = std::numeric_limits<double>::quiet_NaN();
};

/// The curves of a camera: a response per channel (red, green, blue) and the sensor's quantum
/// efficiency (an empty curve counts as 1; with a colour sensor whose channel curves already
/// include it, leave it empty).
struct CameraResponse {
    std::array<ChannelResponse, 3> channels;
    Curve sensor;
    Detector detector = Detector::photon_counting;
};

/// Options of the whole calibration.
struct SpectralColourOptions {
    StarPhotometryOptions photometry;
    ColourFitOptions fit;
    /// Stars measured with a lower signal to noise ratio in any channel are left out of the fit.
    /// From 0 to 1000.
    double lowest_signal_to_noise = 10.0;
    /// A warning when more of a channel's response than this lies outside the grid of the
    /// spectra. From 0 to 1.
    double largest_uncovered_share = 0.02;
    /// Stars without a spectrum take part through their colour index BP - RP: as black bodies
    /// of the temperature it gives (star_colour.h), corrected by the field's relation where the
    /// stars with a spectrum allow one. Off, they are left out ("no spectrum").
    bool colour_index_stars = true;
    /// Whether the field's relation is fitted and used; off, stars without a spectrum are plain
    /// black bodies.
    bool field_relation = true;
    /// When the field's relation is fitted.
    ColourRelationOptions relation;
    /// The standard deviation of the expected colours (natural logarithms) of a black-body star
    /// where no star with a spectrum shows how far black bodies lie from the field's stars, and
    /// the least one in any case. From 0 to 1.
    double black_body_uncertainty = 0.05;
    double least_colour_uncertainty = 0.01;
    /// Relative camera signals at a discrete emission-line reference, in place of
    /// integrating a continuous white spectrum. All three must be positive.
    std::optional<std::array<double, 3>> line_reference;
};

/// Where the expected colours of a star come from.
enum class ExpectedColour {
    /// None: the star is left out.
    none,
    /// Its measured spectrum.
    spectrum,
    /// The black body of the temperature its colour index gives.
    black_body,
    /// That black body corrected by the field's relation.
    field_relation,
};

/// How the stars without a spectrum were calibrated.
struct ColourIndexReport {
    /// The field's relation (fitted or not, and why not), from the stars with a spectrum and a
    /// colour index that can be trusted.
    ColourRelation relation;
    /// Per colour (red over green, blue over green), the standard deviation given to the
    /// expected colours of the stars calibrated through their colour index, and whether it was
    /// measured on the stars with a spectrum (else it is black_body_uncertainty).
    std::array<double, 2> uncertainty{};
    bool uncertainty_measured = false;
    /// Stars without a spectrum whose colour index was left out because their BP and RP
    /// disagree with G (star_colour.h, bp_rp_excess), and those bluer or redder than the
    /// colour-temperature relation holds, whose temperature is held at its end.
    std::size_t unreliable = 0;
    std::size_t outside_relation = 0;
};

/// Everything the calibration found, for the process to show and decide on.
struct SpectralColourReport {
    StarPhotometryResult photometry;
    /// The expected signals of every star (NaN for a star that cannot be used), red, green,
    /// blue.
    std::vector<std::array<double, 3>> expected;
    /// Where they come from, per star.
    std::vector<ExpectedColour> expected_from;
    /// Why each star was left out before the fit, or empty: "not found", "saturated", "blended",
    /// "at the edge", "faint", "no spectrum" (and no colour index, or colour_index_stars off),
    /// "unreliable colour index".
    std::vector<std::string> left_out;
    /// The stars calibrated through their colour index.
    ColourIndexReport colour_index;
    /// The stars the fit used (in both colours) with their spectrum, and through their colour
    /// index.
    std::size_t spectrum_used = 0;
    std::size_t colour_index_used = 0;
    /// The white reference's signals.
    std::array<double, 3> white_expected{};
    /// Per channel, the share of its response outside the grid of the spectra.
    std::array<double, 3> uncovered_share{};
    /// The fit over the stars that were not left out; fit.stars holds those stars in their
    /// order, and fit_index maps each given star to its entry there (or SIZE_MAX).
    ColourFitResult fit;
    std::vector<std::size_t> fit_index;
};

/// Measures the stars at their positions, computes their expected signals and fits the factors
/// that make the white reference neutral. The caller supplies positions and spectra; nothing here
/// needs a catalogue or the image's coordinates on the sky. A star without a spectrum takes part
/// through its colour index (colour_index_stars): its BP and RP are checked against G, its
/// expected signals are those of the black body of the temperature BP - RP gives, corrected by
/// the relation that the stars with a spectrum and a colour index show where there are enough of
/// them, and the standard deviation of its expected colour is the scatter of those stars around
/// that relation (or around their black bodies; black_body_uncertainty without them, and for
/// colours outside the colour-temperature relation; at least least_colour_uncertainty). Stars
/// with a spectrum keep their expected colours and weights: given only such stars, the fit is
/// that of their spectra alone, to the bit. Throws ParameterError for options outside their
/// ranges or an image without three channels, CurveError for curves or spectra that cannot be
/// used (a spectrum with the wrong number of values), and ProcessCancelled. The result is the
/// same with any number of threads.
[[nodiscard]] SpectralColourReport calibrate_colour_from_spectra(
    const Image& image, const SpectrumGrid& grid, std::span<const SpectralStar> stars,
    const CameraResponse& camera, const Curve& white_reference,
    const SpectralColourOptions& options = {}, const ExecutionContext& context = {});

/// Applies factors with the process colour_balance (Keep brightness off) and then, if asked, makes
/// the background neutral with the process neutral_background at its defaults (an offset per
/// channel to the average background level), as a calibration usually ends. Throws ProcessError
/// as those processes do.
void apply_colour_factors(Image& image, const std::array<double, 3>& factors,
                          bool neutralise_background, const ExecutionContext& context = {});

} // namespace starbench
