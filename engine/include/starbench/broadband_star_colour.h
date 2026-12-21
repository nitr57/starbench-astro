// SPDX-License-Identifier: GPL-3.0-or-later

// Broadband Star Colour estimates RGB ratios for stars in narrowband data (H-alpha, O III,
// S II or a dual-band exposure). The chosen broadband response curves determine the target
// colours. The input supplies each star's luminance.
//
// Each star's colour comes from the first of these that applies (docs/architecture.md, section
// "Broadband star colour"):
// 1. its Gaia spectrum through the target curves;
// 2. its colour index BP - RP through the relation that the field's stars with a spectrum show
//    between their colours and those of black bodies (starbench/star_colour.h);
// 3. its BP - RP as the black body of the temperature it gives, through the target curves;
// 4. its own light measured in the image's channels, turned into the temperature of the black
//    body that gives those signals through the channels' curves, the channels' gains taken from
//    the catalogue stars of the same image (or from the image's colour calibration, or a typical
//    star), and that black body through the target curves;
// 5. otherwise the star is left as it is, or takes the median colour of the others, or white.
// Stars whose BP and RP disagree with G take no colour from their colour index; saturated stars
// take their colour from the catalogue or from their wings, never from their flat core.
//
// The recolouring is per star: the light of each star above its local background, apportioned
// among overlapping stars by their fitted profiles, gets the star's colour at the luminance it
// has; pixels outside the stars stay as they are, bit for bit.
//
// What the catalogue says cannot be put into a few parameters (the colours of thousands of
// stars), so the process does not settle (ProcessDeclaration::settles_catalogue): a document's
// history keeps the step's result and never needs the catalogue again.
//
//     const starbench::Process& process =
//         *starbench::find_process(starbench::broadband_star_colour_identifier);
//     starbench::ExecutionContext context;
//     context.catalogue = catalogue.get();
//     context.findings = [&](const std::any& found) { /* BroadbandStarColours */ };
//     process.apply(image, process.default_parameters(), context);

#pragma once

#include <starbench/image.h>
#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/spectral_calibration.h>
#include <starbench/star_catalogue.h>
#include <starbench/star_colour.h>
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
inline constexpr std::string_view broadband_star_colour_identifier = "broadband_star_colour";

/// The faintest magnitude the automatic catalogue depth asks for.
inline constexpr double deepest_star_colour_limit = 19.0;

/// Where a star's colour came from.
enum class StarColourSource {
    /// Its Gaia spectrum through the target curves.
    spectrum,
    /// Its BP - RP through the relation of the field's stars with a spectrum.
    field_relation,
    /// Its BP - RP as a black body.
    black_body,
    /// Its own light in the image's channels.
    measured,
    /// None of these: the median colour of the others.
    median,
    /// None of these: white.
    white,
    /// None of these: left as it is.
    unchanged,
};

/// How many there are of each source, in the order of StarColourSource.
inline constexpr std::size_t star_colour_sources = 7;

/// The identifier of a source, for the command line, Python and MCP: "spectrum",
/// "field_relation", "black_body", "measured", "median", "white", "unchanged".
[[nodiscard]] std::string_view star_colour_source_identifier(StarColourSource source) noexcept;

/// How the gains of the image's channels were found for the colours measured in the image.
enum class ChannelAnchor {
    /// No colour was measured (the measured colours are off, or no star needed one).
    none,
    /// From the catalogue stars of the image: their measured colours against those their
    /// catalogue colours give through the channels' curves.
    catalogue,
    /// From the image's colour calibration, whose white reference it made neutral.
    calibration,
    /// From the assumption that the median star of the image is a black body of the typical
    /// temperature.
    typical_star,
};

/// One star of the image.
struct BroadbandStar {
    /// The centre of its fitted profile (the centre of the top left pixel is at 0.5, 0.5), its
    /// FWHM, and whether its top is flat.
    double x = 0.0;
    double y = 0.0;
    double fwhm = 0.0;
    bool saturated = false;
    /// The catalogue star it was matched to (source_id 0 for none), with G and BP - RP (NaN
    /// where unknown), and whether BP and RP agree with G.
    std::int64_t source_id = 0;
    double g = std::numeric_limits<double>::quiet_NaN();
    double bp_rp = std::numeric_limits<double>::quiet_NaN();
    bool trusted_colour_index = false;
    /// Where its colour came from, and the colour: linear red, green and blue of BT.709
    /// luminance 1, before Strength and Saturation (NaN for a star left unchanged).
    StarColourSource source = StarColourSource::unchanged;
    std::array<double, 3> colour{std::numeric_limits<double>::quiet_NaN(),
                                 std::numeric_limits<double>::quiet_NaN(),
                                 std::numeric_limits<double>::quiet_NaN()};
    /// The temperature of the black body its colour is (from BP - RP or measured), in K; NaN
    /// for a colour from a spectrum or the relation, and for none.
    double temperature = std::numeric_limits<double>::quiet_NaN();
    /// The colour measured in the image (natural logarithms of red over green and blue over
    /// green after the channels' gains) and the temperature it gives; NaN where not measured.
    std::array<double, 2> measured_colour{std::numeric_limits<double>::quiet_NaN(),
                                          std::numeric_limits<double>::quiet_NaN()};
    double measured_temperature = std::numeric_limits<double>::quiet_NaN();
    /// The measured colour disagrees with the catalogue's by more than the Disagreement
    /// (an emission-line star, a variable or a wrong match): the catalogue's colour is kept.
    bool disagrees = false;
};

/// What the process found: the stars and their colours, for the findings panel, the log, the
/// command line, Python and MCP.
struct BroadbandStarColours {
    /// Why nothing was recoloured, for the user; nothing when the stars were.
    std::optional<std::string> refusal;
    /// What the user should know although the stars were recoloured.
    std::vector<std::string> warnings;
    /// The solution that put the catalogue stars into the image, and the solve that found it
    /// when the image had none and Solve first asked for one.
    std::optional<WorldCoordinates> solution;
    std::optional<PlateSolution> solved;
    /// Whether the catalogue was asked, down to which G, and how many of its stars lie in the
    /// image, how many were matched to stars of the image, and how many of those have a
    /// spectrum that came.
    bool catalogue_asked = false;
    double magnitude_limit = 0.0;
    std::size_t catalogue_stars = 0;
    std::size_t matched = 0;
    std::size_t spectra = 0;
    /// The stars of the image found and fitted (brightest first), with their colours.
    std::vector<BroadbandStar> stars;
    /// The stars per source, in the order of StarColourSource.
    std::array<std::size_t, star_colour_sources> counts{};
    /// Saturated stars, and stars whose measured colour disagrees with the catalogue's.
    std::size_t saturated = 0;
    std::size_t disagreeing = 0;
    /// Stars of the catalogue whose BP and RP disagree with G.
    std::size_t untrusted_colour_index = 0;
    /// The median colour of the stars that got one (luminance 1); NaN without any.
    std::array<double, 3> median_colour{std::numeric_limits<double>::quiet_NaN(),
                                        std::numeric_limits<double>::quiet_NaN(),
                                        std::numeric_limits<double>::quiet_NaN()};
    /// The relation of source 2 through the target curves (fitted or not, and why not).
    ColourRelation relation;
    /// How the channels' gains were found for the measured colours, and the fit of the
    /// catalogue stars' measured colours against their catalogue colours through the channels'
    /// curves (with ChannelAnchor::catalogue; its lines have slope 1 and their intercepts are
    /// the logarithms of the gains of red and blue over green), with where each fitted star's
    /// catalogue colour came from.
    ChannelAnchor anchor = ChannelAnchor::none;
    ColourFitResult anchor_fit;
    std::vector<ExpectedColour> anchor_from;
    /// The logarithms of the gains of red over green and blue over green used.
    std::array<double, 2> channel_gains{std::numeric_limits<double>::quiet_NaN(),
                                        std::numeric_limits<double>::quiet_NaN()};
    /// The white reference the colours are relative to, and the curves the image's channels
    /// were taken to have (a name each, for the summary).
    std::string white_reference;
    std::array<std::string, 3> channel_curves;
    /// Pixels whose samples changed.
    std::size_t pixels_changed = 0;
};

/// The sentences that say what the process did, for a log and the command line: the stars per
/// source, the catalogue's depth, the relation and the gains of the channels, and the warnings.
[[nodiscard]] std::string broadband_star_colour_summary(const BroadbandStarColours& found);

// --- What the image's colour calibration remembers -----------------------------------------------

/// The settings of the colour calibration an image went through, as the calibration writes them
/// into its header keywords (spectrophotometric_colour_calibration): the white reference that it
/// made neutral ("typical_star" when it made the typical star neutral), the sensor, the filter in
/// front, per channel a curve identifier or a narrowband filter "line <centre> <width>", and the
/// protective glass. Whatever kind of camera the calibration described, the keywords hold the
/// curves: a colour camera's sensor as the curves of its three channels and the flat sensor.
struct RememberedCalibration {
    std::string white_reference;
    std::string sensor;
    std::string front_filter;
    std::array<std::string, 3> channels;
    /// The curve of the protective glass; "none" for clear glass, and for a calibration of an
    /// earlier version, which wrote no CALGLASS.
    std::string glass = "none";
};

/// The keywords of RememberedCalibration that every calibration wrote, in its order: CALWHITE,
/// CALSENS, CALFRONT, CALRED, CALGREEN, CALBLUE.
inline constexpr std::array<std::string_view, 6> calibration_keywords{
    "CALWHITE", "CALSENS", "CALFRONT", "CALRED", "CALGREEN", "CALBLUE"};

/// The keyword of the protective glass, which calibrations write since the glass can be chosen.
inline constexpr std::string_view calibration_glass_keyword = "CALGLASS";

/// Writes the settings into the header keywords (calibration_keywords and CALGLASS), replacing
/// those there were.
void remember_calibration(ImageMetadata& metadata, const RememberedCalibration& calibration);

/// The settings the header keywords hold; nothing unless all of calibration_keywords are there
/// as texts. Without CALGLASS the glass is "none".
[[nodiscard]] std::optional<RememberedCalibration>
remembered_calibration(const ImageMetadata& metadata);

/// The camera that remembered settings describe; ProcessError with what to do for a curve that
/// is not available.
[[nodiscard]] CameraResponse remembered_camera(const RememberedCalibration& calibration);

/// The colour sensor (an option of the colour_sensor parameters, such as "spcc.sony_imx571", or
/// "ideal" for the ideal bands) whose red, green and blue curves the channels are, with a flat
/// sensor; nothing for other curves, such as those of mono filters.
[[nodiscard]] std::optional<std::string>
colour_sensor_of_curves(const std::string& sensor, const std::array<std::string, 3>& channels);

/// The colour sensor of the identifier (an option of the colour_sensor parameters) as a person
/// reads it, "maker model", and the wavelengths in nm from the first to the last that its curves
/// cover; nothing for one that is not available.
struct ColourSensorCoverage {
    std::string name;
    double first_wavelength = 0.0;
    double last_wavelength = 0.0;
};
[[nodiscard]] std::optional<ColourSensorCoverage>
colour_sensor_coverage(std::string_view identifier);

} // namespace starbench
