// SPDX-License-Identifier: GPL-3.0-or-later

// The catalogue stars of an image's field for a calibration against their spectra, shared by
// the spectrophotometric colour calibration (spectrophotometric_colour_calibration.cpp) and the
// flux calibration (flux_calibration.cpp): the image's astrometric solution (or one found by the
// plate solver from the header's hint), the stars in the image down to a magnitude limit chosen
// from the image's area and the stars wanted and made fainter step by step while too few come
// back, the spectra of the brightest of them, filled up with the brightest stars without one
// through their colour index, and the refusals with what to do. Both processes ask the catalogue
// alike, so that a field that one of them can calibrate the other can too.

#pragma once

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/image.h>
#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/spectral_calibration.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// What to ask the catalogue for.
struct StarRequest {
    /// The faintest star asked for (G), whether that limit is the automatic one (a catalogue
    /// that ends sooner then gives the stars it holds, with a warning), and at most this many
    /// stars, the brightest.
    double magnitude_limit = automatic_colour_magnitude_limit;
    bool automatic_limit = true;
    std::size_t most_stars = 600;
    /// Stars without a spectrum fill up to most_stars through their colour index.
    bool colour_index_stars = true;
    /// An image without a solution is solved first from its header's hint.
    bool solve_first = false;
    /// Fewer stars than this are a refusal.
    std::size_t fewest_stars = 10;
    /// Advice for a calibration with a fixed minimum and no colour-index fallback.
    std::string_view too_few_spectra_hint = {};
};

/// The stars of the field.
struct CalibrationStars {
    /// Why there are no stars to calibrate with, for the user; nothing when there are.
    std::optional<std::string> refusal;
    /// What the user should know although there are.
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
    /// The stars for the calibration and the same stars as the catalogue lists them, in one
    /// order: those with a spectrum first.
    std::vector<SpectralStar> stars;
    std::vector<CalibrationStar> listed;
    /// Where the catalogue ends above the limit asked for, or the archive cut a dense field short
    /// before the stars wanted, the sentence that says so; empty otherwise.
    std::string ended;
    /// The catalogue gave the stars but not their spectra (a warning says so).
    bool spectra_failed = false;
};

/// Asks the catalogue for the stars of the image's field as the colour calibration does (see
/// fit_colour_to_catalogue). Throws ProcessCancelled; progress goes to the context from 0.1 to
/// 0.4 of its bar.
[[nodiscard]] CalibrationStars gather_calibration_stars(const Image& image,
                                                        const StarRequest& request,
                                                        const StarCatalogue& catalogue,
                                                        const ExecutionContext& context);

// The parameters both calibrations declare alike: the camera (its kind, the colour sensor, the
// mono sensor, the glass, the filter in front, and the three filters of a mono camera as curves
// or narrowband lines, in the group "Camera"), the stars asked for (in the group "Stars") and
// the photometry (advanced).

/// camera, colour_sensor, sensor, glass, front_filter, filters, red_filter, green_filter,
/// blue_filter, red_centre, red_width, green_centre, green_width, blue_centre, blue_width.
[[nodiscard]] std::vector<ParameterDeclaration> calibration_camera_parameters();
/// star_limit (automatic or magnitude), magnitude_limit, solve_first.
[[nodiscard]] ParameterDeclaration star_limit_parameter();
[[nodiscard]] ParameterDeclaration magnitude_limit_parameter();
[[nodiscard]] ParameterDeclaration solve_first_parameter();
/// saturation_level, search_radius, aperture.
[[nodiscard]] ParameterDeclaration saturation_level_parameter();
[[nodiscard]] ParameterDeclaration search_radius_parameter();
[[nodiscard]] ParameterDeclaration aperture_parameter();

/// The camera the parameters of calibration_camera_parameters describe: each channel's curve,
/// the filter in front, the glass, and the sensor (flat for a colour camera and a camera not
/// known), as the colour calibration multiplies them. ProcessError with what to do for a curve
/// that is not available.
[[nodiscard]] CameraResponse chosen_camera(const ParameterSet& parameters);

/// The OSC response and the emission-line reference for the catalogue fit.
[[nodiscard]] CatalogueColourSettings duo_settings(const ParameterSet& parameters);

/// Adjust the relative red and cyan strengths in balanced mode. The fit itself
/// always reports the physical reference. Returns a warning on insufficient signal.
[[nodiscard]] std::optional<std::string> balance_duo(const Image& image,
                                                     const ParameterSet& parameters,
                                                     std::array<double, 3>& factors,
                                                     const ExecutionContext& context);

} // namespace starbench::detail
