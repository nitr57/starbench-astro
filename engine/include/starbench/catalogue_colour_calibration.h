// SPDX-License-Identifier: GPL-3.0-or-later

// The spectrophotometric colour calibration of a plate-solved image with the stars of the star
// catalogue: the process spectrophotometric_colour_calibration (SPCC) and the fit behind it.
//
// The fit asks the catalogue (starbench/star_catalogue.h) for the stars of the image's field
// with their sampled spectra, puts them into the image through its astrometric solution
// (starbench/world_coordinates.h), and hands positions and spectra to the calibration of
// starbench/spectral_calibration.h, which measures the stars, computes what their spectra give
// through the chosen curves and fits the channel factors. The settings are the process's
// parameters, so that the program, the command line, Python, the MCP server and process icons
// carry the same ones.
//
// Applying the factors is deterministic; finding them is not, since the catalogue may answer
// differently or not at all. So the process has two forms, chosen by its parameter "factors":
// "fit" asks the catalogue (ExecutionContext::catalogue) and fits, "given" applies the factors
// in red_factor, green_factor and blue_factor. A program fits first (fit_colour_to_catalogue),
// then applies the process with the parameters of the result (with_fitted_factors), so that the
// step its history records holds the factors and is computed again bit for bit without the
// catalogue. docs/processes/spectrophotometric_colour_calibration.md has the details.
//
//     const starbench::Process& spcc =
//         *starbench::find_process(starbench::colour_calibration_identifier);
//     starbench::ParameterSet settings = spcc.default_parameters();
//     settings.set("white_reference", std::string("sun_measured"));
//     const auto catalogue = starbench::open_star_catalogue(catalogue_settings);
//     const starbench::CatalogueColourCalibration fit =
//         starbench::fit_colour_to_catalogue(image, settings, *catalogue);
//     if (fit.refusal) { /* show *fit.refusal */ }
//     else { spcc.apply(image, *fit.parameters); }

#pragma once

#include <starbench/image.h>
#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/spectral_calibration.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The identifier of the process.
inline constexpr std::string_view colour_calibration_identifier =
    "spectrophotometric_colour_calibration";

/// The OSC calibration uses the same fit with an emission-line reference.
inline constexpr std::string_view duo_narrowband_identifier = "duo_narrowband_calibration";

/// Findings of a sensor-only Duo Narrowband run. A Gaia run reports a
/// CatalogueColourCalibration with the stars and fit as well.
struct DuoNarrowbandFactors {
    std::array<double, 3> factors;
    std::optional<std::string> warning;
};

/// The magnitude limit of "automatic": Gaia DR3 publishes sampled spectra for stars down to
/// about G = 15 (the limit of SampledSpectrum), so that is where stars with a spectrum end.
inline constexpr double automatic_colour_magnitude_limit = 15.0;

/// The parameters of either calibration as the fit uses them.
struct CatalogueColourSettings {
    CameraResponse camera;
    /// With WhitePoint::median_star the default reference only fills the report.
    /// Empty for a line reference supplied in options.
    Curve white_reference;
    SpectralColourOptions options;
    /// The faintest catalogue star asked for (G), and at most this many with a spectrum in the
    /// image, the brightest.
    double magnitude_limit = automatic_colour_magnitude_limit;
    /// Whether the limit is the automatic one: where the catalogue does not reach it (offline,
    /// with stored stars down to a brighter magnitude), the stars that are there are used and the
    /// result says how deep they went (query_as_deep_as_stored); a limit the user chose is kept.
    bool automatic_limit = true;
    std::size_t most_stars = 600;
    bool solve_first = false;
    bool neutralise_background = true;
};

/// The settings of a parameter set of the process: the curves it names (built-in or imported,
/// as available_curves lists them now; narrowband filters made by narrowband_filter) and the
/// options. Throws ParameterError for a set of another process, and ProcessError with what to
/// do for a curve that is not available any more.
[[nodiscard]] CatalogueColourSettings colour_settings_of(const ParameterSet& parameters);

/// A catalogue star put into the image.
struct CalibrationStar {
    std::int64_t source_id = 0;
    /// Its G magnitude, and its position in the image through the solution.
    double g = 0.0;
    StarPosition position;
    /// Whether its spectrum came (else its colour index BP - RP stands in for it; NaN where
    /// the catalogue has none).
    bool spectrum = true;
    double bp_rp = std::numeric_limits<double>::quiet_NaN();
};

/// Whether a catalogue star has the magnitudes G, BP and RP that its colour index needs.
[[nodiscard]] bool has_colour_index(const CatalogueSource& source) noexcept;

/// What fit_colour_to_catalogue found.
struct CatalogueColourCalibration {
    /// Why there are no factors to apply, for the user (English, one or two sentences); nothing
    /// when the factors may be applied.
    std::optional<std::string> refusal;
    /// What the user should know although the factors may be applied, such as a slope far from
    /// 1, which a stretched image gives.
    std::vector<std::string> warnings;
    /// The solution that put the stars into the image, and the solve that found it when the
    /// image had none and solve_first asked for one (to be written into its header keywords).
    std::optional<WorldCoordinates> solution;
    std::optional<PlateSolution> solved;
    /// The stars asked for: G down to magnitude_limit (the last limit of the queries, see
    /// fit_colour_to_catalogue, or the depth the catalogue's stars reach where that is less), the
    /// stars the catalogue gave (only those that fall into the image are asked for, so field_stars
    /// is the same number), those of the brightest most_stars of them with a spectrum whose
    /// spectrum came, and (with colour_index_stars) the brightest of the others with a colour index
    /// that fill up to most_stars.
    double magnitude_limit = 0.0;
    std::size_t catalogue_stars = 0;
    std::size_t field_stars = 0;
    std::size_t spectrum_stars = 0;
    std::size_t colour_index_stars = 0;
    /// The stars in the image, in the order of report's stars: those with a spectrum first.
    std::vector<CalibrationStar> stars;
    /// The photometry, the expected signals, why stars were left out and the fit; empty (no
    /// stars, no fit) when the calibration did not get that far.
    SpectralColourReport report;
    /// The final factors of red, green and blue (including any aesthetic adjustment
    /// after report.fit.factors), and the process's parameters
    /// that apply them: the settings with factors "given". Empty with a refusal.
    std::array<double, 3> factors{};
    std::optional<ParameterSet> parameters;
};

/// Fits the factors of an image with the stars of the catalogue: the image's solution (or with
/// solve_first, one found by the plate solver from the header's hint when it has none), the
/// stars in the image down to a magnitude limit chosen from the image's area and most_stars and
/// made fainter step by step, up to the magnitude limit of the settings, while too few of them
/// have a spectrum (or, with colour_index_stars, a spectrum or a colour index); the spectra of
/// the brightest most_stars of them, filled up to most_stars with the brightest stars without
/// one through their colour index, the photometry and the fit of spectral_calibration.h with
/// the settings of the parameters. With colour_index_stars a catalogue that cannot give the
/// spectra is a warning, and every star is calibrated through its colour index. Whatever keeps
/// it from factors that may be applied is a refusal: a set without factors "fit" (nothing to
/// fit), an image without three channels or without a solution, a catalogue that cannot give
/// the field (its message), too few stars, a curve that is gone, and the fit's own refusals. Throws
/// ParameterError for a set of another process or one that fails the process's check, and
/// ProcessCancelled when context.cancel is set (between catalogue requests and while stars are
/// measured). Progress and messages go to the context. The result is the same with any number of
/// threads for the same answers of the catalogue.
[[nodiscard]] CatalogueColourCalibration
fit_colour_to_catalogue(const Image& image, const ParameterSet& parameters,
                        const StarCatalogue& catalogue, const ExecutionContext& context = {});

/// The parameters that apply fitted factors: the settings with "factors" set to "given" and the
/// factors in red_factor, green_factor and blue_factor. Throws ParameterError for a set of
/// another process and for factors outside 0.01 to 100.
[[nodiscard]] ParameterSet with_fitted_factors(const ParameterSet& settings,
                                               const std::array<double, 3>& factors);

/// Writes into an image's header keywords the curves and the white reference that the settings
/// of a calibration stand for (remember_calibration of starbench/broadband_star_colour.h), as
/// the process does when it fits the factors itself: for a program that fits first and applies
/// the factors after. For Duo Narrowband the line reference has no corresponding broadband
/// keywords and this does nothing. Throws ParameterError for a set of another process.
void remember_calibration_settings(ImageMetadata& metadata, const ParameterSet& settings);

/// The sentences that say what a fit found, for a log and the command line: the factors, the
/// stars used and rejected and the scatter, then how many of the stars used had a spectrum and
/// how many were calibrated through their colour index (as black bodies or through the field's
/// relation).
[[nodiscard]] std::string colour_calibration_summary(const CatalogueColourCalibration& fit);

} // namespace starbench
