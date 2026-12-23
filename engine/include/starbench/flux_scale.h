// SPDX-License-Identifier: GPL-3.0-or-later

// The flux calibration of a plate-solved linear image with the stars of the star catalogue: how
// much light, in physical units, one unit of the image's samples stands for in each channel,
// found from the stars of the field whose spectra Gaia DR3 gives, put through the image's filter
// and sensor curves, and recorded in its header (the process flux_calibration).
//
// The unit. The light of a source in a channel is the photon-weighted mean of its spectral flux
// density f_nu over the channel's response R (filters times sensor, photon counting), above the
// atmosphere:
//
//     <f_nu> = integral f_nu R dnu/nu / integral R dnu/nu
//            = (1 / c) integral F_lambda R lambda dlambda / integral R / lambda dlambda,
//
// in janskys, which is the AB magnitude system: m_AB = 8.90 - 2.5 log10(<f_nu> / Jy) (J. B. Oke
// and J. E. Gunn, ApJ 266, 713, 1983; M. Bessell and S. Murphy, PASP 124, 140, 2012, eq. 2). The
// scale of R drops out, so a relative efficiency curve gives the same unit as an absolute one.
// A star's signal in the image is the sum of its samples above the background; the factor of a
// channel is <f_nu> over that sum, and the header keeps it as an AB zero point per data unit,
// m = PHOTZP - 2.5 log10(sum of samples), the definition of the ESO Science Data Products
// Standard (ESO-044286, section 5.5). Exposure time, aperture, transmission, gain, the
// efficiency of the sensor and the extinction of the night's air are all in the factor: nothing
// is divided out, so no header keyword needs to be right. The pixel scale comes from the
// astrometric solution: the surface brightness of a sample value v is
// mu = PHOTZP - 2.5 log10(v / s^2) mag/arcsec^2 for a pixel of s arcseconds.
//
// docs/methods/flux-scale.md gives the derivation of the unit, docs/processes/flux_calibration.md
// the fit and its limits.
//
//     const starbench::Process& flux =
//         *starbench::find_process(starbench::flux_calibration_identifier);
//     const auto catalogue = starbench::open_star_catalogue(catalogue_settings);
//     const starbench::FluxCalibration found =
//         starbench::fit_flux_to_catalogue(image, flux.default_parameters(), *catalogue);
//     if (!found.refusal) { flux.apply(image, *found.parameters); }   // writes the keywords
//     const auto scale = starbench::read_flux_scale(image.metadata(), image.channels());

#pragma once

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/image.h>
#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/spectral_calibration.h>
#include <starbench/star_catalogue.h>
#include <starbench/star_colour.h>
#include <starbench/synthetic_photometry.h>
#include <starbench/world_coordinates.h>

#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view flux_calibration_identifier = "flux_calibration";

/// The spectral flux density of AB magnitude 0, in janskys, and the AB magnitude of 1 Jy
/// (2.5 log10 3631).
inline constexpr double ab_zero_flux_jansky = 3631.0;
inline constexpr double ab_magnitude_of_jansky = 8.900065622282230;

// --- The measurement --------------------------------------------------------------------------

/// How the stars are measured and the factors fitted.
struct FluxScaleOptions {
    StarPhotometryOptions photometry;
    /// Tukey's biweight tuning constant in units of each star's own uncertainty (its measurement
    /// error and the intrinsic scatter of the stars together): stars further from the relation are
    /// rejected. From 2 to 10.
    double rejection = 4.685;
    /// Fewer stars used in a channel are a refusal. At least 5.
    std::size_t fewest_stars = 10;
    /// A factor less certain than this (relative standard error) is a refusal. From 0.001 to 1.
    double largest_factor_error = 0.05;
    /// The measured light must grow with the expected light at a slope (in logarithms) between
    /// 1 / this and this; outside, the image is not linear (a stretch), and the fit refuses.
    /// From 1.02 to 10.
    double largest_slope = 1.2;
    /// Stars measured with a lower signal to noise ratio in any channel are left out. 0 to 1000.
    double lowest_signal_to_noise = 10.0;
    /// A warning when more of a channel's response than this lies outside the grid of the
    /// spectra. From 0 to 1.
    double largest_uncovered_share = 0.02;
    /// Stars without a spectrum take part through their G magnitude and colour BP - RP, tied to
    /// the field's stars with a spectrum (see measure_flux_scale).
    bool colour_index_stars = true;
    ColourRelationOptions relation;
    /// The light a star's aperture misses: measured on the brightest single stars in a large
    /// aperture and corrected for (see measure_flux_scale).
    bool aperture_correction = true;
};

/// One star of the measurement.
struct FluxStar {
    /// Per channel: the light its spectrum (or colour index) gives through the channel, in Jy,
    /// NaN where it has none; the light measured, in sample units summed over the star (with the
    /// aperture correction), NaN where not measured.
    std::vector<double> expected;
    std::vector<double> measured;
    /// Where the expected light comes from.
    ExpectedColour from = ExpectedColour::none;
    /// Why it was left out before the fit ("not found", "saturated", "blended", "at the edge",
    /// "faint", "no spectrum", "unreliable colour index", "no relation", "colour outside the
    /// relation"), or "off the relation" when the fit rejected it in a channel; empty for a star
    /// used in every channel.
    std::string left_out;
    /// Per channel: whether the fit used it, and ln(measured) - ln(expected) - the fitted
    /// intercept (NaN where not in the fit).
    std::vector<bool> used;
    std::vector<double> residual;
};

/// The result of one channel.
struct FluxChannel {
    /// Janskys per sample unit summed over a point source, and its relative standard error.
    double factor = std::numeric_limits<double>::quiet_NaN();
    double factor_error = std::numeric_limits<double>::quiet_NaN();
    /// The same as an AB zero point and its standard error in magnitudes.
    double zero_point = std::numeric_limits<double>::quiet_NaN();
    double zero_point_error = std::numeric_limits<double>::quiet_NaN();
    /// The pivot wavelength of the channel's response in nm, sqrt(integral R lambda dlambda /
    /// integral R / lambda dlambda) (A. T. Tokunaga and W. D. Vacca, PASP 117, 421, 2005).
    double pivot_wavelength = std::numeric_limits<double>::quiet_NaN();
    /// The robust standard deviation of the stars used around the factor (natural logarithms,
    /// about a fraction), and the scatter beyond their measurement errors.
    double scatter = 0.0;
    double intrinsic_scatter = 0.0;
    /// The slope of ln(measured) against ln(expected) with the slope free: 1 for a linear image.
    double slope = std::numeric_limits<double>::quiet_NaN();
    double slope_error = std::numeric_limits<double>::quiet_NaN();
    /// The faintest and brightest expected light of the stars used, in Jy.
    double faintest = std::numeric_limits<double>::quiet_NaN();
    double brightest = std::numeric_limits<double>::quiet_NaN();
    /// The aperture correction applied (1 for none) and the stars that measured it.
    double aperture_correction = 1.0;
    std::size_t aperture_stars = 0;
    /// The share of the response outside the grid of the spectra.
    double uncovered_share = 0.0;
    /// Stars used and rejected.
    std::size_t used = 0;
    std::size_t rejected = 0;
    /// The background of the image (median sample) and its noise (1.4826 MAD), and the surface
    /// brightness of that background in mag/arcsec^2 (NaN without a pixel scale, or a
    /// background at or below 0).
    double background = std::numeric_limits<double>::quiet_NaN();
    double background_noise = std::numeric_limits<double>::quiet_NaN();
    double sky_brightness = std::numeric_limits<double>::quiet_NaN();
};

/// What measure_flux_scale found.
struct FluxScaleReport {
    StarPhotometryResult photometry;
    std::vector<FluxStar> stars;
    /// How stars without a spectrum were tied to the field's stars with one.
    ColourRelation relation;
    /// One per channel of the image.
    std::vector<FluxChannel> channels;
    /// Stars used in every channel, rejected in at least one, and used through their colour
    /// index.
    std::size_t used = 0;
    std::size_t rejected = 0;
    std::size_t spectrum_used = 0;
    std::size_t colour_index_used = 0;
    /// Why the factors must not be recorded, for the user; nothing when they may.
    std::optional<std::string> refusal;
    /// What the user should know although they may.
    std::vector<std::string> warnings;
};

/// Measures the factors of an image whose channels have the given responses (one per channel
/// of the image, with the sensor's efficiency, an empty curve counting as 1), from stars at
/// their positions with their spectra sampled on the grid (F_lambda in W m^-2 nm^-1, as Gaia's
/// sampled spectra are) or their G, BP and RP. pixel_scale is the image's in arcseconds (NaN
/// where it is not known: no sky brightness then).
///
/// For each star and channel, the expected light <f_nu> from its spectrum (as above, through the
/// grid only: SyntheticPhotometry, and the AB spectrum sampled on the same grid), and the
/// measured light (measure_star_fluxes, times the aperture correction). A star without a
/// spectrum (colour_index_stars) is tied through its G magnitude and colour: the field's stars
/// with a spectrum and a trusted colour index give, per channel, the relation of
/// ln(<f_nu> / 10^(-0.4 G)) to BP - RP (fit_colour_relation), whose value at the star's colour
/// gives its expected light, with the relation's scatter as its uncertainty; without such a
/// relation they are left out ("no relation"), and so is one bluer or redder than the stars that
/// made it ("colour outside the relation").
///
/// Per channel, a robust line of ln(measured) against ln(expected) with the slope 1 (the
/// robust line of the colour fit: repeated median start, Tukey's biweight) gives the factor
/// exp(-intercept) and its error; a second fit with the slope free tells whether the image is
/// linear. Refusals: fewer than fewest_stars used in a channel, most stars rejected, a slope
/// outside largest_slope, an error above largest_factor_error. Throws ParameterError for
/// options out of range or a number of responses that is not the image's channels, CurveError
/// for curves or spectra that cannot be used, ProcessCancelled. The result is the same with any
/// number of threads.
[[nodiscard]] FluxScaleReport measure_flux_scale(const Image& image, const SpectrumGrid& grid,
                                                 std::span<const SpectralStar> stars,
                                                 std::span<const ChannelResponse> channels,
                                                 const Curve& sensor, double pixel_scale,
                                                 const FluxScaleOptions& options = {},
                                                 const ExecutionContext& context = {});

// --- The header -------------------------------------------------------------------------------

/// The calibration of one channel as the header keeps it.
struct FluxChannelScale {
    /// AB zero point per data unit and its standard error, magnitudes.
    double zero_point = std::numeric_limits<double>::quiet_NaN();
    double zero_point_error = std::numeric_limits<double>::quiet_NaN();
    /// Pivot wavelength in nm (written in angstroms).
    double pivot_wavelength = std::numeric_limits<double>::quiet_NaN();
    /// The curves of the passband, as text.
    std::string passband;

    /// Janskys per data unit summed over a point source: 3631 * 10^(-0.4 zero_point).
    [[nodiscard]] double factor() const;

    friend bool operator==(const FluxChannelScale&, const FluxChannelScale&) = default;
};

/// The flux calibration of an image.
struct FluxScale {
    /// One per channel.
    std::vector<FluxChannelScale> channels;
    /// The pixel scale (arcseconds) at which the zero points hold.
    double pixel_scale = std::numeric_limits<double>::quiet_NaN();
    /// The catalogue that gave the stars.
    std::string catalogue;
    /// Whether the samples were scaled to janskys per square arcsecond (BUNIT).
    bool samples_scaled = false;

    friend bool operator==(const FluxScale&, const FluxScale&) = default;
};

/// The catalogue as the header names it.
inline constexpr std::string_view flux_catalogue_name = "Gaia DR3 XP sampled spectra";

/// The unit of samples scaled to the unit, as BUNIT writes it.
inline constexpr std::string_view flux_sample_unit = "Jy/arcsec**2";

/// The keyword of a quantity for a channel: for an image of one channel the name itself
/// (PHOTZP, PHOTZPER, PHOTPLAM, PHOTMODE), for one of three the short name with _R, _G or _B
/// (PHOTZP_R, PHZPER_R, PHPLAM_R, PHMODE_R). quantity is 0 to 3 in that order.
[[nodiscard]] std::string flux_keyword(std::size_t quantity, std::size_t channel,
                                       std::size_t channels);

/// Writes the calibration into the header: per channel the zero point, its error, the pivot
/// wavelength and the passband, and PHOTSYS 'AB', FLUXCAL 'ABSOLUTE', FLUXCAT (the catalogue),
/// FLUXPSCL (the pixel scale) and, for scaled samples, BUNIT. Every keyword of an earlier flux
/// calibration, for any number of channels, is removed first. One or three channels.
void write_flux_scale(ImageMetadata& metadata, const FluxScale& scale);

/// Removes every keyword write_flux_scale writes.
void remove_flux_scale(ImageMetadata& metadata);

/// Whether the header holds a keyword that write_flux_scale writes.
[[nodiscard]] bool holds_flux_scale(const ImageMetadata& metadata);

/// What a process does to a recorded flux calibration: removes it from the header where the
/// process does not keep what a sample unit stands for (ProcessDeclaration::keeps_flux_scale),
/// or does not with these parameters (ProcessDeclaration::changes_flux_scale_with), since the
/// zero points would be wrong from then on. A process that changes only the header or makes a
/// selection leaves it. Returns whether the header held one that was removed. Process::apply
/// does this with every result.
bool remove_stale_flux_scale(ImageMetadata& metadata, const ProcessDeclaration& declaration,
                             const ParameterSet& parameters);

/// The sentence that says the flux calibration was removed after the process of the label,
/// for a log.
[[nodiscard]] std::string flux_scale_removed_message(std::string_view label);

/// Says flux_scale_removed_message through the context (ExecutionContext::report_caution) when
/// a step has removed the flux calibration: the header held one before (held_before) and
/// holds none after. For whoever runs a step for a user: a document, the command line, Python.
/// Process::apply itself says nothing, since it also runs where nothing should be said (a
/// preview, a layer's render, the history computing a step again).
void report_flux_scale_removed(bool held_before, const ImageMetadata& after, std::string_view label,
                               const ExecutionContext& context);

/// Moves a recorded flux calibration to pixels whose side is factor times as long on the sky,
/// for a resampling that keeps the surface brightness of the samples: every zero point becomes
/// zero_point - 5 log10(factor), since the sum over a star falls with the area of a pixel, and
/// the pixel scale beside them (FLUXPSCL) is multiplied by factor. A factor that is 1 but for
/// rounding (1e-12), or that is not finite and above 0, changes nothing.
void rescale_flux_scale(ImageMetadata& metadata, double factor);

/// What to tell the user after a step that edits the header (ProcessDeclaration::header_only)
/// changed a part of its flux calibration: values of keywords that write_flux_scale writes are
/// others than before, or some of these keywords were removed or added. It names them. Empty
/// where the header held no calibration before or none of its keywords is left, and where only
/// comments or the order changed.
[[nodiscard]] std::string flux_scale_edited_message(const ImageMetadata& before,
                                                    const ImageMetadata& after,
                                                    std::string_view label);

/// Says flux_scale_edited_message, if there is one, through the context
/// (ExecutionContext::report_caution). For whoever runs such a step for a user, as with
/// report_flux_scale_removed.
void report_flux_scale_edited(const ImageMetadata& before, const ImageMetadata& after,
                              std::string_view label, const ExecutionContext& context);

/// The calibration the header holds for an image of the number of channels, if it holds one
/// whole (a zero point for every channel). Where the image's astrometric solution has another
/// pixel scale than the one recorded (a file resampled by a version that left the keywords as
/// they were, or by another program that keeps the surface brightness), the zero points are
/// moved to the present scale, zero_point + 5 log10(recorded / present), and pixel_scale is the
/// present one.
[[nodiscard]] std::optional<FluxScale> read_flux_scale(const ImageMetadata& metadata,
                                                       std::size_t channels);

/// The surface brightness in mag/arcsec^2 of a sample value in a channel of the zero point, for
/// pixels of pixel_scale arcseconds; NaN for a value at or below 0 or a scale that is not
/// above 0.
[[nodiscard]] double surface_brightness(double value, double zero_point, double pixel_scale);

// --- The process ------------------------------------------------------------------------------

/// What fit_flux_to_catalogue found.
struct FluxCalibration {
    std::optional<std::string> refusal;
    std::vector<std::string> warnings;
    /// The solution that put the stars into the image, and the solve that found it.
    std::optional<WorldCoordinates> solution;
    std::optional<PlateSolution> solved;
    /// As CatalogueColourCalibration has them.
    double magnitude_limit = 0.0;
    std::size_t catalogue_stars = 0;
    std::size_t field_stars = 0;
    std::size_t spectrum_stars = 0;
    std::size_t colour_index_stars = 0;
    std::vector<CalibrationStar> stars;
    FluxScaleReport report;
    /// What the header is to hold, and the parameters that write it without the catalogue (the
    /// settings with measurement "given"); empty with a refusal.
    FluxScale scale;
    std::optional<ParameterSet> parameters;
};

/// Measures the factors of an image with the stars of the catalogue, asked for as the colour
/// calibration asks (fit_colour_to_catalogue), with the curves the parameters choose. Refusals as
/// there, and: an image of other than one or three channels, a colour camera for an image of one
/// channel, the measurement's own (measure_flux_scale). Throws ParameterError for a set of
/// another process or one that fails the process's check, ProcessCancelled.
[[nodiscard]] FluxCalibration fit_flux_to_catalogue(const Image& image,
                                                    const ParameterSet& parameters,
                                                    const StarCatalogue& catalogue,
                                                    const ExecutionContext& context = {});

/// The text of the parameter measured_scale that holds a calibration, and back; ParameterError
/// for a text that is not one.
[[nodiscard]] std::string flux_scale_text(const FluxScale& scale);
[[nodiscard]] FluxScale read_flux_scale_text(std::string_view text);

/// The settings with measurement "given" and the calibration in measured_scale.
[[nodiscard]] ParameterSet with_measured_flux(const ParameterSet& settings, const FluxScale& scale);

/// The sentences that say what a measurement found, for a log and the command line.
[[nodiscard]] std::string flux_calibration_summary(const FluxCalibration& found);

} // namespace starbench
