// SPDX-License-Identifier: GPL-3.0-or-later

// The process broadband_star_colour (Broadband Star Colour): the stars of a narrowband image take
// the colours they would have through broadband curves (starbench/broadband_star_colour.h).
//
// The idea of mapping narrowband star colours through black bodies is that of R. Raupach,
// Planck Star Color Mapping, https://github.com/DrRaupach/PSCM (GPL-3.0); no code used. The
// colours from the catalogue use the shared core of the colour calibration (star_colour.h,
// synthetic_photometry.h); docs/processes/broadband_star_colour.md gives the method.

#include <starbench/broadband_star_colour.h>

#include "catalogue/sky_density.h"
#include "process/parallel.h"
#include "processes/camera_description.h"
#include "processes/curve_choices.h"
#include "processes/kept_curves.h"
#include "spectra/broadband_colours.h"
#include "text/number_text.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/star_measurement.h>
#include <starbench/star_photometry.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench {

namespace {

constexpr const char* label = "Broadband Star Colour";
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();

/// The magnitude limits of the automatic depth: the first query goes to where the densest sky
/// holds twice as many stars as the image shows; the second to the faintest star of the image,
/// by the zero point of the stars matched in the first, and a magnitude and a half more: through
/// narrowband channels, red and blue stars of the same G differ in brightness by about that much.
constexpr double brightest_limit = 6.0;
constexpr double dense_share = 3.0;
constexpr double faint_margin = 1.5;
/// A matched star whose G lies further than this from what its flux gives is taken for a wrong
/// match.
constexpr double largest_magnitude_difference = 2.5;
/// The standard deviation of a colour from a black body of a colour index, and the least one of
/// a fit of the channels' gains, in natural logarithms.
constexpr double black_body_uncertainty = 0.05;
constexpr double least_gain_scatter = 0.01;
/// The fewest catalogue stars with a measured colour from which the gains are fitted.
constexpr std::size_t fewest_anchor_stars = 3;

using detail::bandwidth_parameter;
using detail::camera_colour;
using detail::camera_mono;
using detail::camera_not_known;
using detail::CurveList;
using detail::keepable_curve_choice;
using detail::LogColour;
using detail::no_filter;
using detail::shown_with;
using detail::wavelength_parameter;

ParameterCondition when(std::string parameter, std::initializer_list<std::string> options) {
    return detail::used_with(std::move(parameter), options);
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

void read_curves(const ParameterSet& parameters, const ImageMetadata& metadata,
                 detail::CurveLookup& lookup);

ProcessDeclaration star_colour_declaration() {
    ProcessDeclaration d;
    d.identifier = std::string(broadband_star_colour_identifier);
    d.label = label;
    d.summary = "Estimates broadband star colours from Gaia or the measured starlight. "
                "Applies them to a narrowband colour image while preserving stellar brightness.";
    d.description =
        "In a narrowband image (H-alpha, O III, S II, or a colour camera behind a dual-band "
        "filter) the stars take the colours of the lines, not their own: most look pink, teal or "
        "white. The selected broadband filters determine the target RGB ratios for each star. "
        "The correction preserves stellar brightness. Pixels between stars remain bit-for-bit "
        "unchanged.\n"
        "\n"
        "Each star's colour comes from the first of these that applies: its Gaia spectrum "
        "through the broadband curves; its Gaia colour BP - RP through the relation the field's "
        "stars with a spectrum show; that colour as a black body of the temperature it gives; "
        "or its own light in the image's channels, turned into the temperature of the black body "
        "that gives the same colour through the channels' curves. For that last one the "
        "channels' balance is taken from the catalogue stars of the same image, or from the "
        "image's colour calibration, or from a typical star of the temperature chosen. Stars "
        "whose BP and RP disagree with G (a neighbour or nebula in Gaia's window) take no colour "
        "from BP - RP. Saturated stars take their colour from the catalogue or from their "
        "wings, never from their flat core, which stays white where all its channels are at 1. "
        "Stars that get no colour are left "
        "as they are, or take the median colour of the others, or white (Other stars).\n"
        "\n"
        "The light of each star above its local background takes the new colour at the "
        "luminance it has; overlapping stars share it by their fitted profiles, and the colour "
        "fades out at the edge of each star (Reach). It works on a linear image with its "
        "background and on an image of the stars alone, such as a star removal leaves.\n"
        "\n"
        "The catalogue stars need an astrometric solution: solve the image first (Process > "
        "Astrometry > Plate Solve), or turn on Solve first. Without one, the stars take their "
        "colours from their own light, or follow Other stars where Sources is Catalogue. The "
        "catalogue is asked for the stars inside the image "
        "down to the faintest star found (G 19 at most), from a local catalogue, the cache, or "
        "the Gaia archive of ESA over the network, which the program asks about first. Apply "
        "takes seconds to minutes, so there is no live preview; the history keeps the result, "
        "so undo and redo need neither the catalogue nor the network. A step keeps the imported "
        "curves it read as they were, so a curve imported again or removed afterwards changes "
        "nothing of it.";
    d.credits = {Credit{.kind = CreditKind::idea,
                        .work = "Planck Star Color Mapping",
                        .program = {},
                        .author = "R. Raupach",
                        .licence = "GPL-3.0",
                        .address = "https://github.com/DrRaupach/PSCM"}};
    d.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures single stars against the catalogue.
    d.reduced_preview = ReducedPreview::full;
    d.keeps_linearity = true;
    d.uses_catalogue = true;
    d.settles_catalogue = false;
    // The world coordinates and time of the observation, and the camera the header names.
    d.reads_metadata = true;
    d.folded_groups = {"Image Channels"};

    d.parameters = {
        ParameterDeclaration{
            .identifier = "strength",
            .label = "Strength",
            .help = "How far the stars' colours go to the broadband colours: 1 all the way, 0 "
                    "not at all.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2}},
        ParameterDeclaration{
            .identifier = "saturation",
            .label = "Saturation",
            .help = "The saturation of the new colours: 1 as the curves give them, 0 grey, "
                    "above 1 stronger.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 4.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2}},
        ParameterDeclaration{
            .identifier = "reach",
            .label = "Reach",
            .help = "How far out from its centre a star takes its colour, as a factor of its "
                    "fitted size: larger takes in more of the halo, smaller keeps to the core.",
            .kind = RealParameter{.default_value = 1.5,
                                  .minimum = 0.5,
                                  .maximum = 3.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2}},
        ParameterDeclaration{
            .identifier = "white_reference",
            .label = "White reference",
            .help = "The spectrum that is to look white. As the image's calibration: the white "
                    "reference its colour calibration made neutral, where the image remembers "
                    "it, else the average spiral galaxy (Sb).",
            .kind =
                keepable_curve_choice(CurveList::white_reference, "calibration",
                                      ChoiceOption{.identifier = "calibration",
                                                   .label = "As the image's calibration",
                                                   .help = "The white reference of the image's "
                                                           "colour calibration, else the average "
                                                           "spiral galaxy (Sb)."}),
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "target_camera",
            .label = "Camera",
            .help = "The camera the stars are to look as if taken with: not known (the ideal "
                    "broad bands with a flat efficiency), a colour camera by its sensor, or a "
                    "mono camera with red, green and blue filters.",
            .kind =
                ChoiceParameter{.options = {detail::not_known_camera_option(),
                                            detail::colour_camera_option(),
                                            detail::mono_camera_option()},
                                .default_value = camera_not_known,
                                .implied_by = {ImpliedOption{.option = camera_mono,
                                                             .by = {"target_sensor", "red_band",
                                                                    "green_band", "blue_band"}}}},
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "target_colour_sensor",
            .label = "Sensor",
            .help = std::string("The colour sensor the stars are to look as if taken with, by "
                                "maker and model. ") +
                    detail::colour_sensor_curves_note + " Used with Camera: Colour camera.",
            .kind = detail::keepable_colour_sensor_choice(),
            .used_when = shown_with("target_camera", {camera_colour}),
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "target_sensor",
            .label = "Sensor",
            .help = "The quantum efficiency of the mono sensor the stars are to look as if "
                    "taken with; Not known for a flat efficiency. Used with Camera: Mono camera "
                    "with filters.",
            .kind = keepable_curve_choice(CurveList::sensor, "flat_qe"),
            .used_when = shown_with("target_camera", {camera_mono}),
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "target_glass",
            .label = "Protective glass",
            .help = "The window in front of that sensor: clear, a UV/IR cut (400 to 700 nm), or "
                    "a camera's built-in filter. Used with Camera: Colour camera and Mono "
                    "camera with filters.",
            .kind = keepable_curve_choice(CurveList::glass, no_filter),
            .used_when = shown_with("target_camera", {camera_colour, camera_mono}),
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "red_band",
            .label = "Red",
            .help = "The broadband curve of the red channel the stars are to look as if taken "
                    "through. Used with Camera: Mono camera with filters.",
            .kind = keepable_curve_choice(CurveList::red, "ideal_red"),
            .used_when = shown_with("target_camera", {camera_mono}),
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "green_band",
            .label = "Green",
            .help = "The broadband curve of the green channel the stars are to look as if taken "
                    "through. Used with Camera: Mono camera with filters.",
            .kind = keepable_curve_choice(CurveList::green, "ideal_green"),
            .used_when = shown_with("target_camera", {camera_mono}),
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "blue_band",
            .label = "Blue",
            .help = "The broadband curve of the blue channel the stars are to look as if taken "
                    "through. Used with Camera: Mono camera with filters.",
            .kind = keepable_curve_choice(CurveList::blue, "ideal_blue"),
            .used_when = shown_with("target_camera", {camera_mono}),
            .group = "Broadband Colours"},
        ParameterDeclaration{
            .identifier = "colour_sources",
            .label = "Sources",
            .help = "Where the stars' colours come from: the catalogue first and the stars' own "
                    "light for the others, the catalogue alone, or the stars' own light alone "
                    "(without the catalogue).",
            .kind = ChoiceParameter{.options = {{.identifier = "catalogue_and_measured",
                                                 .label = "Catalogue, then measured",
                                                 .help = "The catalogue's spectra and colours, "
                                                         "and the stars' own light for stars "
                                                         "the catalogue does not give."},
                                                {.identifier = "catalogue",
                                                 .label = "Catalogue",
                                                 .help = "Only the catalogue's spectra and "
                                                         "colours."},
                                                {.identifier = "measured",
                                                 .label = "Measured",
                                                 .help = "Only the stars' own light in the "
                                                         "image's channels; the catalogue is "
                                                         "not asked."}},
                                    .default_value = "catalogue_and_measured"},
            .group = "Colour Sources"},
        ParameterDeclaration{
            .identifier = "other_stars",
            .label = "Other stars",
            .help = "What the stars get whose colour no source gives: they stay as they are, "
                    "take the median colour of the others, or turn white.",
            .kind = ChoiceParameter{.options = {{.identifier = "unchanged",
                                                 .label = "Unchanged",
                                                 .help = "They keep the colour they have."},
                                                {.identifier = "median",
                                                 .label = "Median colour",
                                                 .help = "The median colour of the stars that "
                                                         "got one."},
                                                {.identifier = "white",
                                                 .label = "White",
                                                 .help = "The colour of the white reference."}},
                                    .default_value = "unchanged"},
            .group = "Colour Sources"},
        ParameterDeclaration{
            .identifier = "catalogue_depth",
            .label = "Catalogue stars",
            .help = "How deep the catalogue is asked: automatically down to the faintest star "
                    "found in the image (G 19 at most), or down to a magnitude limit. "
                    "Automatically, a catalogue that ends sooner, such as a local catalogue "
                    "offline, gives the stars it holds, and a warning says how deep they go.",
            .kind = ChoiceParameter{.options = {{.identifier = "automatic",
                                                 .label = "Automatic",
                                                 .help = "Down to the faintest star found, G 19 "
                                                         "at most, or as deep as the catalogue "
                                                         "goes where it ends sooner."},
                                                {.identifier = "magnitude",
                                                 .label = "Magnitude limit",
                                                 .help = "Down to the magnitude limit."}},
                                    .default_value = "automatic"},
            .used_when = when("colour_sources", {"catalogue_and_measured", "catalogue"}),
            .group = "Colour Sources"},
        ParameterDeclaration{
            .identifier = "magnitude_limit",
            .label = "Magnitude limit",
            .help = "The faintest stars asked for, in Gaia's G magnitude. Used with Catalogue "
                    "stars: Magnitude limit.",
            .kind = RealParameter{.default_value = 17.0,
                                  .minimum = 6.0,
                                  .maximum = deepest_star_colour_limit,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "mag",
                                  .decimals = 1},
            .used_when = when("catalogue_depth", {"magnitude"}),
            .group = "Colour Sources"},
        ParameterDeclaration{
            .identifier = "solve_first",
            .label = "Solve first if the image has no solution",
            .help = "On: an image without an astrometric solution is plate solved first, from "
                    "the position and scale in its header, and the solution is written into its "
                    "header keywords. Off: such an image takes its stars' colours from their own "
                    "light, or with Sources Catalogue from Other stars.",
            .kind = BooleanParameter{.default_value = false},
            .used_when = when("colour_sources", {"catalogue_and_measured", "catalogue"}),
            .group = "Colour Sources"},
        ParameterDeclaration{
            .identifier = "typical_temperature",
            .label = "Typical star",
            .help = "The temperature of the median star of the image, for measured colours "
                    "when neither the catalogue nor the image's colour calibration gives the "
                    "balance of the channels.",
            .kind = RealParameter{.default_value = 5000.0,
                                  .minimum = 2500.0,
                                  .maximum = 40000.0,
                                  .step = 100.0,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "K",
                                  .decimals = 0},
            .used_when = when("colour_sources", {"catalogue_and_measured", "measured"}),
            .group = "Colour Sources"},
        ParameterDeclaration{
            .identifier = "channels",
            .label = "Channels",
            .help = "The curves of the image's own channels, for the colours measured in the "
                    "image: those of the image's colour calibration (else the narrowband lines "
                    "below), a colour camera by its sensor (behind a dual-band filter, say), a "
                    "mono camera's filter curves, or narrowband lines by their centre and width.",
            .kind = ChoiceParameter{.options = {{.identifier = "calibration",
                                                 .label = "As the image's calibration",
                                                 .help = "The curves of the image's colour "
                                                         "calibration, else the narrowband "
                                                         "lines below."},
                                                {.identifier = "colour",
                                                 .label = "Colour camera",
                                                 .help = "A one-shot colour camera by its "
                                                         "sensor, with the glass and filter in "
                                                         "front."},
                                                {.identifier = "curves",
                                                 .label = "Mono camera, filter curves",
                                                 .help = "The sensor's efficiency and a curve "
                                                         "for each channel's filter."},
                                                {.identifier = "narrowband",
                                                 .label = "Narrowband lines",
                                                 .help = "A band of a centre and width for each "
                                                         "channel."}},
                                    .default_value = "calibration"},
            .used_when = when("colour_sources", {"catalogue_and_measured", "measured"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "channel_colour_sensor",
            .label = "Sensor",
            .help = std::string("The image's colour sensor, by maker and model. ") +
                    detail::colour_sensor_curves_note + " Used with Channels: Colour camera.",
            .kind = detail::keepable_colour_sensor_choice(),
            .used_when = shown_with("channels", {"colour"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "channel_sensor",
            .label = "Sensor",
            .help = "The quantum efficiency of the image's mono sensor; Not known for a flat "
                    "efficiency. Used with Channels: Mono camera, filter curves.",
            .kind = keepable_curve_choice(CurveList::sensor, "flat_qe"),
            .used_when = shown_with("channels", {"curves"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "channel_glass",
            .label = "Protective glass",
            .help = "The window in front of the image's sensor: clear, a UV/IR cut (400 to 700 "
                    "nm), or a camera's built-in filter. Used with Channels: Colour camera and "
                    "Mono camera, filter curves.",
            .kind = keepable_curve_choice(CurveList::glass, no_filter),
            .used_when = shown_with("channels", {"colour", "curves"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "channel_front_filter",
            .label = "Filter in front",
            .help = "A filter in front of the whole camera, such as a dual-band filter in front "
                    "of a colour camera. Used with Channels: Colour camera and Mono camera, "
                    "filter curves.",
            .kind = keepable_curve_choice(CurveList::front_filter, no_filter),
            .used_when = shown_with("channels", {"colour", "curves"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "red_channel",
            .label = "Red filter",
            .help = "The curve of the image's red filter. Used with Channels: Mono camera, "
                    "filter curves.",
            .kind = keepable_curve_choice(CurveList::red, "ideal_red"),
            .used_when = shown_with("channels", {"curves"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "green_channel",
            .label = "Green filter",
            .help = "The curve of the image's green filter. Used with Channels: Mono camera, "
                    "filter curves.",
            .kind = keepable_curve_choice(CurveList::green, "ideal_green"),
            .used_when = shown_with("channels", {"curves"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "blue_channel",
            .label = "Blue filter",
            .help = "The curve of the image's blue filter. Used with Channels: Mono camera, "
                    "filter curves.",
            .kind = keepable_curve_choice(CurveList::blue, "ideal_blue"),
            .used_when = shown_with("channels", {"curves"}),
            .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "red_centre",
            .label = "Red centre",
            .help = "The centre of the line in the image's red channel (H-alpha: 656.28 nm, "
                    "SII: 672.4 nm).",
            .kind = wavelength_parameter(656.28),
            .used_when = when("channels", {"calibration", "narrowband"}),
            .group = "Image Channels"},
        ParameterDeclaration{.identifier = "red_width",
                             .label = "Red width",
                             .help = "The full width of the red channel's filter.",
                             .kind = bandwidth_parameter(),
                             .used_when = when("channels", {"calibration", "narrowband"}),
                             .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "green_centre",
            .label = "Green centre",
            .help = "The centre of the line in the image's green channel (OIII: 500.68 nm, "
                    "H-alpha: 656.28 nm).",
            .kind = wavelength_parameter(500.68),
            .used_when = when("channels", {"calibration", "narrowband"}),
            .group = "Image Channels"},
        ParameterDeclaration{.identifier = "green_width",
                             .label = "Green width",
                             .help = "The full width of the green channel's filter.",
                             .kind = bandwidth_parameter(),
                             .used_when = when("channels", {"calibration", "narrowband"}),
                             .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "blue_centre",
            .label = "Blue centre",
            .help = "The centre of the line in the image's blue channel (OIII: 500.68 nm).",
            .kind = wavelength_parameter(500.68),
            .used_when = when("channels", {"calibration", "narrowband"}),
            .group = "Image Channels"},
        ParameterDeclaration{.identifier = "blue_width",
                             .label = "Blue width",
                             .help = "The full width of the blue channel's filter.",
                             .kind = bandwidth_parameter(),
                             .used_when = when("channels", {"calibration", "narrowband"}),
                             .group = "Image Channels"},
        ParameterDeclaration{
            .identifier = "most_spectra",
            .label = "Most spectra",
            .help = "The most catalogue spectra asked for, those of the brightest stars of the "
                    "image; the others take their colours from BP - RP. More take longer to "
                    "fetch the first time.",
            .kind = IntegerParameter{.default_value = 2000,
                                     .minimum = 0,
                                     .maximum = 20000,
                                     .step = 100,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = true},
        ParameterDeclaration{
            .identifier = "search_radius",
            .label = "Search radius",
            .help = "How far from where the solution puts a catalogue star the star found in the "
                    "image may lie.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 0.5,
                                  .maximum = 50.0,
                                  .step = 0.5,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = true},
        ParameterDeclaration{
            .identifier = "disagreement",
            .label = "Disagreement",
            .help = "How far, in standard deviations, a star's measured colour may lie from its "
                    "catalogue colour before it is reported (an emission-line star, a variable, "
                    "a wrong match); the catalogue's colour is kept.",
            .kind = RealParameter{.default_value = 4.0,
                                  .minimum = 2.0,
                                  .maximum = 20.0,
                                  .step = 0.5,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = true},
        ParameterDeclaration{
            .identifier = "lowest_signal_to_noise",
            .label = "Lowest signal to noise",
            .help = "Stars measured with a lower signal to noise ratio in any channel take no "
                    "colour from their own light.",
            .kind = RealParameter{.default_value = 10.0,
                                  .minimum = 0.0,
                                  .maximum = 1000.0,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = true},
        ParameterDeclaration{
            .identifier = "saturation_level",
            .label = "Saturation level",
            .help = "The sample value at which the sensor clips; samples at or above it are not "
                    "measured. With 0 a star counts as saturated if its top is flat or two pixels "
                    "of its circle reach the largest value of the image.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 4},
            .advanced = true},
        ParameterDeclaration{
            .identifier = "faintest",
            .label = "Faintest",
            .help = "How far above the noise a star's peak must stand to be found, in noise "
                    "widths.",
            .kind = RealParameter{.default_value = 5.0,
                                  .minimum = 2.0,
                                  .maximum = 100.0,
                                  .step = 0.5,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = true},
        ParameterDeclaration{
            .identifier = "largest",
            .label = "Largest",
            .help = "The size beyond which bright spots count as extended objects, not stars, "
                    "unless they are round as a bright star or thin as its spikes.",
            .kind = RealParameter{.default_value = 16.0,
                                  .minimum = 4.0,
                                  .maximum = 128.0,
                                  .step = 1.0,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "px",
                                  .decimals = 0},
            .advanced = true},
        detail::kept_curves_parameter(),
    };
    // The imported curves a run reads, chosen by the settings or named by the header of the
    // image, are kept with the parameters of a step (processes/kept_curves.h): a step without
    // the catalogue is computed again from them.
    d.settle_files = [](const ParameterSet& parameters, const ImageMetadata& metadata) {
        detail::CurveLookup lookup(parameters, &metadata);
        read_curves(parameters, metadata, lookup);
        return lookup.settled();
    };
    return d;
}

bool wants_catalogue(const ParameterSet& parameters) {
    return parameters.choice("colour_sources") != "measured";
}

bool wants_measured(const ParameterSet& parameters) {
    return parameters.choice("colour_sources") != "catalogue";
}

/// The camera the stars are to look as if taken with.
CameraResponse target_camera_of(const ParameterSet& parameters, detail::CurveLookup& lookup) {
    const std::string& camera = parameters.choice("target_camera");
    if (camera == camera_not_known) {
        return detail::camera_of(detail::ideal_bands(), std::nullopt, std::nullopt,
                                 *find_curve("flat_qe"));
    }
    const std::optional<Curve> glass = lookup.optional_filter("target_glass");
    if (camera == camera_colour) {
        return detail::camera_of(lookup.colour_sensor("target_colour_sensor"), std::nullopt, glass,
                                 *find_curve("flat_qe"));
    }
    std::array<Curve, 3> bands{lookup.curve("red_band", CurveKind::filter),
                               lookup.curve("green_band", CurveKind::filter),
                               lookup.curve("blue_band", CurveKind::filter)};
    return detail::camera_of(bands, std::nullopt, glass,
                             lookup.curve("target_sensor", CurveKind::sensor));
}

/// The camera that the keywords of a colour calibration describe, each curve by curve_of(keyword,
/// text, kind).
template <typename CurveOf>
CameraResponse calibration_camera(const RememberedCalibration& calibration, CurveOf&& curve_of) {
    std::optional<Curve> front;
    if (calibration.front_filter != no_filter) {
        front = curve_of(calibration_keywords[2], calibration.front_filter, CurveKind::filter);
    }
    std::optional<Curve> glass;
    if (calibration.glass != no_filter) {
        glass = curve_of(calibration_glass_keyword, calibration.glass, CurveKind::filter);
    }
    std::array<Curve, 3> channels;
    for (std::size_t c = 0; c < 3; ++c) {
        channels[c] =
            curve_of(calibration_keywords[3 + c], calibration.channels[c], CurveKind::filter);
    }
    Curve sensor = curve_of(calibration_keywords[1], calibration.sensor, CurveKind::sensor);
    return detail::camera_of(channels, front, glass, std::move(sensor));
}

/// The image's channels as the settings and the image's header give them, with a name for each.
struct ChannelChoice {
    CameraResponse camera;
    std::array<std::string, 3> names;
    /// The image remembers no calibration, so the narrowband lines stood in.
    bool lines_for_calibration = false;
};

ChannelChoice image_channels(const ParameterSet& parameters, const ImageMetadata& metadata,
                             detail::CurveLookup& lookup) {
    ChannelChoice choice;
    const std::string& mode = parameters.choice("channels");
    if (mode == "calibration") {
        if (const auto remembered = remembered_calibration(metadata)) {
            choice.camera =
                calibration_camera(*remembered, [&lookup](std::string_view keyword,
                                                          std::string_view text, CurveKind kind) {
                    return lookup.header_curve(keyword, text, kind);
                });
            choice.names = remembered->channels;
            return choice;
        }
        choice.lines_for_calibration = true;
    }
    if (mode == "curves" || mode == "colour") {
        const std::optional<Curve> front = lookup.optional_filter("channel_front_filter");
        const std::optional<Curve> glass = lookup.optional_filter("channel_glass");
        if (mode == "colour") {
            const std::array<Curve, 3> curves = lookup.colour_sensor("channel_colour_sensor");
            choice.camera = detail::camera_of(curves, front, glass, *find_curve("flat_qe"));
            // The identifiers of the sensor's channels, also of a sensor only kept now.
            for (std::size_t c = 0; c < 3; ++c) {
                choice.names[c] = curves[c].identifier();
            }
            return choice;
        }
        const std::array<Curve, 3> filters{lookup.curve("red_channel", CurveKind::filter),
                                           lookup.curve("green_channel", CurveKind::filter),
                                           lookup.curve("blue_channel", CurveKind::filter)};
        choice.camera = detail::camera_of(filters, front, glass,
                                          lookup.curve("channel_sensor", CurveKind::sensor));
        choice.names = {parameters.choice("red_channel"), parameters.choice("green_channel"),
                        parameters.choice("blue_channel")};
        return choice;
    }
    const std::array<const char*, 3> names{"red", "green", "blue"};
    std::array<Curve, 3> lines;
    for (std::size_t c = 0; c < 3; ++c) {
        const std::string name = names[c];
        const double centre = parameters.real(name + "_centre");
        const double width = parameters.real(name + "_width");
        lines[c] = narrowband_filter(centre, width);
        choice.names[c] = detail::narrowband_line_text(centre, width);
    }
    choice.camera = detail::camera_of(lines, std::nullopt, std::nullopt, *find_curve("flat_qe"));
    return choice;
}

/// The white reference the image's colour calibration made neutral, where the header names one
/// that is available or kept; nothing otherwise.
std::optional<Curve> calibration_white(const ImageMetadata& metadata, detail::CurveLookup& lookup) {
    const auto remembered = remembered_calibration(metadata);
    if (!remembered || remembered->white_reference == "typical_star") {
        return std::nullopt;
    }
    return lookup.header_curve_if_any(calibration_keywords[0], remembered->white_reference,
                                      CurveKind::white_reference);
}

/// The white reference that the header names although it is not among the curves; empty if there
/// is none.
std::string missing_calibration_white(const ImageMetadata& metadata, detail::CurveLookup& lookup) {
    const auto remembered = remembered_calibration(metadata);
    return remembered && remembered->white_reference != "typical_star" &&
                   !calibration_white(metadata, lookup)
               ? remembered->white_reference
               : std::string();
}

/// The white reference of the settings, and its identifier.
std::pair<Curve, std::string> white_of(const ParameterSet& parameters,
                                       const ImageMetadata& metadata, detail::CurveLookup& lookup) {
    const std::string& chosen = parameters.choice("white_reference");
    if (chosen != "calibration") {
        return {lookup.curve("white_reference", CurveKind::white_reference), chosen};
    }
    if (std::optional<Curve> white = calibration_white(metadata, lookup)) {
        return {std::move(*white), remembered_calibration(metadata)->white_reference};
    }
    return {*find_curve(default_white_reference), std::string(default_white_reference)};
}

/// Reads through the lookup every curve a run of the settings on an image of the metadata can
/// read, so that the lookup settles the imported ones: the white reference and the target
/// camera, and where the stars' own light is measured, the image's channels and the white
/// reference of its calibration. Channels that cannot be described stop the measurement with a
/// warning, not the run, so they stop nothing here either.
void read_curves(const ParameterSet& parameters, const ImageMetadata& metadata,
                 detail::CurveLookup& lookup) {
    (void)white_of(parameters, metadata, lookup);
    (void)target_camera_of(parameters, lookup);
    if (wants_measured(parameters)) {
        try {
            (void)image_channels(parameters, metadata, lookup);
        } catch (const ProcessError&) {
        }
        (void)calibration_white(metadata, lookup);
    }
}

/// The median of the values; NaN for none.
double median(std::vector<double> values) {
    std::erase_if(values, [](double value) { return !std::isfinite(value); });
    if (values.empty()) {
        return not_a_number;
    }
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;
    return values.size() % 2 == 1 ? values[middle] : 0.5 * (values[middle - 1] + values[middle]);
}

std::string without_full_stop(std::string text) {
    while (!text.empty() && (text.back() == '.' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

/// A catalogue star matched to a star of the image.
struct Match {
    CatalogueStar star;
    std::size_t image_star = 0;
};

/// Pairs catalogue stars with stars of the image: the brightest catalogue star first takes the
/// nearest star of the image within the radius that no brighter one took.
std::vector<Match> match_stars(const std::vector<CatalogueStar>& catalogue,
                               const std::vector<MeasuredStar>& stars,
                               const WorldCoordinates& solution, double radius) {
    // The stars of the image in cells of the radius.
    const double cell = std::max(radius, 1.0);
    std::map<std::pair<long long, long long>, std::vector<std::size_t>> cells;
    const auto key = [cell](double x, double y) {
        return std::pair<long long, long long>{static_cast<long long>(std::floor(x / cell)),
                                               static_cast<long long>(std::floor(y / cell))};
    };
    for (std::size_t i = 0; i < stars.size(); ++i) {
        cells[key(stars[i].x, stars[i].y)].push_back(i);
    }
    std::vector<const CatalogueStar*> order;
    for (const CatalogueStar& star : catalogue) {
        order.push_back(&star);
    }
    std::stable_sort(order.begin(), order.end(), [](const auto* a, const auto* b) {
        return std::tie(a->source.g, a->source.source_id) <
               std::tie(b->source.g, b->source.source_id);
    });
    std::vector<bool> taken(stars.size(), false);
    std::vector<Match> matches;
    for (const CatalogueStar* star : order) {
        const auto pixel = solution.sky_to_pixel(star->position);
        if (!pixel) {
            continue;
        }
        const auto [cx, cy] = key(pixel->x, pixel->y);
        double nearest = radius * radius;
        std::optional<std::size_t> best;
        for (long long j = cy - 1; j <= cy + 1; ++j) {
            for (long long i = cx - 1; i <= cx + 1; ++i) {
                const auto found = cells.find({i, j});
                if (found == cells.end()) {
                    continue;
                }
                for (const std::size_t k : found->second) {
                    const double dx = stars[k].x - pixel->x;
                    const double dy = stars[k].y - pixel->y;
                    const double d = dx * dx + dy * dy;
                    if (!taken[k] && (d < nearest || (d == nearest && best && k < *best))) {
                        nearest = d;
                        best = k;
                    }
                }
            }
        }
        if (best) {
            taken[*best] = true;
            matches.push_back(Match{.star = *star, .image_star = *best});
        }
    }
    return matches;
}

/// The magnitude G that a flux in the brightness of the image gives with the zero point.
double magnitude_of(double flux, double zero_point) { return zero_point - 2.5 * std::log10(flux); }

/// The zero point of the matched stars that are not saturated: the median of G + 2.5 log10
/// flux; NaN with fewer than 3.
double zero_point_of(const std::vector<Match>& matches, const std::vector<MeasuredStar>& stars) {
    std::vector<double> points;
    for (const Match& match : matches) {
        const MeasuredStar& star = stars[match.image_star];
        if (!star.saturated && star.flux > 0.0 && std::isfinite(match.star.source.g)) {
            points.push_back(static_cast<double>(match.star.source.g) +
                             2.5 * std::log10(star.flux));
        }
    }
    return points.size() < 3 ? not_a_number : median(points);
}

/// Everything the computation of the colours needs and gives.
class StarColouring {
  public:
    StarColouring(const Image& image, const ParameterSet& parameters,
                  const StarCatalogue* catalogue, const ExecutionContext& context)
        : image_(image), parameters_(parameters), catalogue_(catalogue), context_(context),
          curves_(parameters, &image.metadata()) {}

    /// Finds the stars and their colours, and recolours output.
    BroadbandStarColours run(Image& output);

  private:
    void warn(std::string warning) {
        context_.report_caution(warning);
        found_.warnings.push_back(std::move(warning));
    }
    /// Asks the catalogue for the stars of the image and matches them; false when it could not.
    void ask_catalogue(const StarMeasurement& measured);
    /// The colours from the catalogue (sources 1 to 3).
    void catalogue_colours(const detail::TargetColours& target);
    /// The colours from the stars' own light (source 4), and the stars that disagree.
    void measured_colours(const detail::TargetColours& target, double typical_temperature);

    const Image& image_;
    const ParameterSet& parameters_;
    const StarCatalogue* catalogue_;
    const ExecutionContext& context_;
    const std::shared_ptr<const TemperatureScale> scale_ = temperature_scale();
    /// The curves: those the settings keep, else those available now.
    detail::CurveLookup curves_;
    BroadbandStarColours found_;
    std::vector<Match> matches_;
    /// The colours of each star in the target curves where a source gave one.
    std::vector<std::optional<LogColour>> colours_;
    /// The catalogue colours of each matched star in the image's channels, with their standard
    /// deviations, and where they came from.
    std::vector<std::optional<LogColour>> channel_expected_;
    std::vector<double> channel_expected_sigma_;
    std::vector<ExpectedColour> channel_expected_from_;
    /// The light of each star in the channels.
    std::vector<detail::ChannelFluxes> fluxes_;
};

void StarColouring::ask_catalogue(const StarMeasurement& measured) {
    const std::size_t width = image_.width();
    const std::size_t height = image_.height();
    const WorldCoordinates& solution = *found_.solution;
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    const auto in_image = [&solution, w, h](const CatalogueStar& star) {
        const auto pixel = solution.sky_to_pixel(star.position);
        return pixel && pixel->x >= 0.0 && pixel->x < w && pixel->y >= 0.0 && pixel->y < h;
    };
    ConeQuery query;
    query.centre = solution.field_centre(width, height);
    query.radius = std::clamp(solution.field_radius(width, height), 1e-6, 90.0);
    query.epoch = observation_epoch(image_.metadata());
    query.accept = in_image;
    const double scale = solution.pixel_scale() / 3600.0;
    const double area = w * h * scale * scale;

    QueryControl control;
    control.cancel = context_.cancel;
    control.progress = context_.messages;
    // The bar: the stars to 0.35, their spectra to 0.45, never going back.
    double shown = 0.2;
    control.figures = [this, &shown](const CatalogueProgress& figures) {
        double fraction = shown;
        if (figures.step == CatalogueProgress::Step::stars && figures.tiles_to_fetch > 0) {
            fraction = 0.2 + 0.15 * static_cast<double>(figures.tiles_fetched) /
                                 static_cast<double>(figures.tiles_to_fetch);
        } else if (figures.step == CatalogueProgress::Step::spectra &&
                   figures.spectra_to_fetch > 0) {
            fraction = 0.35 + 0.1 * static_cast<double>(figures.spectra_fetched) /
                                  static_cast<double>(figures.spectra_to_fetch);
        }
        if (fraction > shown) {
            shown = fraction;
            context_.report_progress(fraction);
        }
    };
    bool failed = false;
    const auto ask = [&](const ConeQuery& cone_query) -> std::optional<ConeResult> {
        try {
            return catalogue_->query(cone_query, control);
        } catch (const CatalogueCancelled&) {
            throw ProcessCancelled();
        } catch (const CatalogueError& error) {
            failed = true;
            warn("The star catalogue cannot give the stars of the image (" +
                 without_full_stop(error.what()) +
                 "), so the stars took their colours without it. Apply again when the catalogue "
                 "answers.");
            return std::nullopt;
        }
    };
    const bool automatic = parameters_.choice("catalogue_depth") == "automatic";
    // With the automatic depth, a catalogue that does not reach it gives the stars it holds
    // (query_as_deep_as_stored); shortfall says why they end where they do.
    std::string shortfall;
    const auto ask_to = [&](double limit) -> std::optional<ConeResult> {
        query.magnitude_limit = limit;
        context_.report_message("Asking the catalogue for the stars in the image down to G = " +
                                fixed(limit, 1));
        if (!automatic) {
            return ask(query);
        }
        try {
            StoredDepthAnswer answer = query_as_deep_as_stored(*catalogue_, query, control);
            shortfall = std::move(answer.shortfall);
            return std::move(answer.result);
        } catch (const CatalogueCancelled&) {
            throw ProcessCancelled();
        } catch (const CatalogueError& error) {
            failed = true;
            warn("The star catalogue cannot give the stars of the image (" +
                 without_full_stop(error.what()) +
                 "), so the stars took their colours without it. Apply again when the catalogue "
                 "answers.");
            return std::nullopt;
        }
    };

    double limit =
        automatic ? detail::limit_for_count(area, 2.0 * static_cast<double>(measured.stars.size()),
                                            dense_share, brightest_limit, deepest_star_colour_limit)
                  : parameters_.real("magnitude_limit");
    std::optional<ConeResult> field = ask_to(limit);
    if (!field) {
        return;
    }
    const double radius = parameters_.real("search_radius");
    matches_ = match_stars(field->stars, measured.stars, solution, radius);
    double zero_point = zero_point_of(matches_, measured.stars);
    if (automatic && field->complete_through >= limit - 1e-9) {
        // Down to the faintest star found, by the zero point of the stars matched.
        double faintest_flux = std::numeric_limits<double>::infinity();
        for (const MeasuredStar& star : measured.stars) {
            if (star.flux > 0.0) {
                faintest_flux = std::min(faintest_flux, star.flux);
            }
        }
        double deeper = std::isfinite(zero_point) && std::isfinite(faintest_flux)
                            ? magnitude_of(faintest_flux, zero_point) + faint_margin
                            : limit + 2.0;
        deeper = std::min(deepest_star_colour_limit, std::ceil(deeper * 10.0) / 10.0);
        if (deeper > limit + 0.05) {
            limit = deeper;
            field = ask_to(limit);
            if (!field) {
                matches_.clear();
                return;
            }
            matches_ = match_stars(field->stars, measured.stars, solution, radius);
            zero_point = zero_point_of(matches_, measured.stars);
        }
    }
    found_.catalogue_asked = true;
    found_.magnitude_limit = limit;
    found_.catalogue_stars = field->stars.size();
    if (!shortfall.empty()) {
        const double depth = std::min(limit, field->complete_through);
        found_.magnitude_limit = depth;
        warn("The catalogue holds the stars of this image only down to G = " + fixed(depth, 1) +
             ", not down to G = " + fixed(limit, 1) + " as Catalogue stars: Automatic asks (" +
             without_full_stop(shortfall) +
             "); the fainter stars of the image were not matched to it.");
        // The spectra too come from what is stored.
        query.magnitude_limit = depth;
        query.stored_only = true;
    } else if (field->complete_through < limit - 1e-9) {
        found_.magnitude_limit = field->complete_through;
        warn("The archive gives a limited number of stars at once, and this image has more: they "
             "came only down to G = " +
             fixed(found_.magnitude_limit, 1) + ", not down to G = " + fixed(limit, 1) +
             "; the fainter stars of the image were not matched to the catalogue.");
    }
    // A match whose G lies far from what the star's flux gives is a wrong one.
    if (std::isfinite(zero_point)) {
        std::erase_if(matches_, [&](const Match& match) {
            const MeasuredStar& star = measured.stars[match.image_star];
            return !star.saturated && star.flux > 0.0 &&
                   std::abs(static_cast<double>(match.star.source.g) -
                            magnitude_of(star.flux, zero_point)) > largest_magnitude_difference;
        });
    }

    // The spectra of the brightest matched stars that have one.
    const auto most = static_cast<std::size_t>(parameters_.integer("most_spectra"));
    std::vector<std::int64_t> wanted;
    for (const Match& match : matches_) {
        if (match.star.source.has_spectrum) {
            wanted.push_back(match.star.source.source_id);
        }
    }
    std::sort(wanted.begin(), wanted.end());
    if (!wanted.empty() && most > 0 && !failed) {
        ConeQuery spectra = query;
        spectra.spectra = true;
        spectra.max_sources = most;
        spectra.accept = [&wanted, &in_image](const CatalogueStar& star) {
            return star.source.has_spectrum &&
                   std::binary_search(wanted.begin(), wanted.end(), star.source.source_id) &&
                   in_image(star);
        };
        try {
            const ConeResult answer = catalogue_->query(spectra, control);
            std::map<std::int64_t, std::shared_ptr<const SampledSpectrum>> by_source;
            for (const CatalogueStar& star : answer.stars) {
                if (star.spectrum) {
                    by_source.emplace(star.source.source_id, star.spectrum);
                }
            }
            for (Match& match : matches_) {
                if (const auto at = by_source.find(match.star.source.source_id);
                    at != by_source.end()) {
                    match.star.spectrum = at->second;
                }
            }
        } catch (const CatalogueCancelled&) {
            throw ProcessCancelled();
        } catch (const CatalogueError& error) {
            warn("The catalogue could not give the spectra (" + without_full_stop(error.what()) +
                 "), so the stars took their colours from BP - RP, which is less exact. Apply "
                 "again when the catalogue answers to use the spectra.");
        }
    }
    found_.matched = matches_.size();
    for (const Match& match : matches_) {
        found_.spectra += match.star.spectrum ? 1U : 0U;
    }
}

void StarColouring::catalogue_colours(const detail::TargetColours& target) {
    // The field's relation from the matched stars with a spectrum and a trusted colour index.
    std::vector<ColourRelationStar> relation_stars;
    for (const Match& match : matches_) {
        const CatalogueSource& source = match.star.source;
        const double bp_rp = static_cast<double>(source.bp) - static_cast<double>(source.rp);
        if (!match.star.spectrum || !std::isfinite(bp_rp) || bp_rp < bluest_bp_rp ||
            bp_rp > reddest_bp_rp || !bp_rp_excess(source.g, source.bp, source.rp).reliable) {
            continue;
        }
        const std::vector<double> fluxes(match.star.spectrum->flux.begin(),
                                         match.star.spectrum->flux.end());
        const LogColour spectrum = target.spectrum(fluxes);
        const LogColour body = target.black_body(scale_->temperature(bp_rp).temperature);
        if (std::isfinite(spectrum[0]) && std::isfinite(spectrum[1]) && std::isfinite(body[0]) &&
            std::isfinite(body[1])) {
            relation_stars.push_back(ColourRelationStar{
                .bp_rp = bp_rp, .difference = {spectrum[0] - body[0], spectrum[1] - body[1]}});
        }
    }
    found_.relation = fit_colour_relation(relation_stars);

    for (const Match& match : matches_) {
        BroadbandStar& star = found_.stars[match.image_star];
        const CatalogueSource& source = match.star.source;
        star.source_id = source.source_id;
        star.g = static_cast<double>(source.g);
        star.bp_rp = static_cast<double>(source.bp) - static_cast<double>(source.rp);
        star.trusted_colour_index =
            std::isfinite(star.bp_rp) && bp_rp_excess(source.g, source.bp, source.rp).reliable;
        if (std::isfinite(star.bp_rp) && !star.trusted_colour_index) {
            ++found_.untrusted_colour_index;
        }
        if (match.star.spectrum) {
            const std::vector<double> fluxes(match.star.spectrum->flux.begin(),
                                             match.star.spectrum->flux.end());
            const LogColour colour = target.spectrum(fluxes);
            if (std::isfinite(colour[0]) && std::isfinite(colour[1])) {
                colours_[match.image_star] = colour;
                star.source = StarColourSource::spectrum;
                continue;
            }
        }
        if (star.trusted_colour_index) {
            const double temperature = scale_->temperature(star.bp_rp).temperature;
            LogColour colour = target.black_body(temperature);
            if (!std::isfinite(colour[0]) || !std::isfinite(colour[1])) {
                continue;
            }
            star.temperature = temperature;
            star.source = StarColourSource::black_body;
            if (found_.relation.fitted) {
                colour[0] += found_.relation.difference(0, star.bp_rp);
                colour[1] += found_.relation.difference(1, star.bp_rp);
                star.source = StarColourSource::field_relation;
                star.temperature = not_a_number;
            }
            colours_[match.image_star] = colour;
        }
    }
}

void StarColouring::measured_colours(const detail::TargetColours& target,
                                     double typical_temperature) {
    std::optional<ChannelChoice> choice;
    try {
        choice = image_channels(parameters_, image_.metadata(), curves_);
    } catch (const ProcessError& error) {
        warn(std::string("The image's channels cannot be described (") +
             without_full_stop(error.what()) + "), so no colour was measured in the image.");
        return;
    }
    if (choice->lines_for_calibration) {
        warn("The image remembers no colour calibration, so its channels were taken as the "
             "narrowband lines of Image Channels.");
    }
    found_.channel_curves = choice->names;
    std::optional<detail::ChannelTemperature> channels;
    try {
        channels.emplace(choice->camera);
    } catch (const CurveError& error) {
        warn(std::string("The curves of the image's channels cannot be used (") +
             without_full_stop(error.what()) + "), so no colour was measured in the image.");
        return;
    }
    const std::size_t n = found_.stars.size();
    const double lowest = parameters_.real("lowest_signal_to_noise");
    // The measured colours and their variances.
    std::vector<LogColour> colour(n, LogColour{not_a_number, not_a_number});
    std::vector<LogColour> variance(n, LogColour{not_a_number, not_a_number});
    std::vector<bool> usable(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        const detail::ChannelFluxes& f = fluxes_[i];
        if (!f.measured) {
            continue;
        }
        bool bright = true;
        for (std::size_t c = 0; c < 3; ++c) {
            bright = bright && f.flux[c] > 0.0 && f.flux[c] >= lowest * std::sqrt(f.variance[c]);
        }
        if (!bright) {
            continue;
        }
        usable[i] = true;
        const auto relative = [&](std::size_t c) {
            return f.variance[c] / (f.flux[c] * f.flux[c]);
        };
        colour[i] = {std::log(f.flux[0] / f.flux[1]), std::log(f.flux[2] / f.flux[1])};
        variance[i] = {relative(0) + relative(1), relative(2) + relative(1)};
    }

    // The catalogue colours of the matched stars in the image's channels.
    for (const Match& match : matches_) {
        const std::size_t i = match.image_star;
        const BroadbandStar& star = found_.stars[i];
        if (match.star.spectrum) {
            const std::vector<double> fluxes(match.star.spectrum->flux.begin(),
                                             match.star.spectrum->flux.end());
            const LogColour expected = channels->spectrum(fluxes);
            if (std::isfinite(expected[0]) && std::isfinite(expected[1])) {
                channel_expected_[i] = expected;
                channel_expected_sigma_[i] = 0.0;
                channel_expected_from_[i] = ExpectedColour::spectrum;
                continue;
            }
        }
        if (star.trusted_colour_index) {
            const LogColour expected =
                channels->colour(scale_->temperature(star.bp_rp).temperature);
            if (!std::isfinite(expected[0]) || !std::isfinite(expected[1])) {
                continue;
            }
            channel_expected_[i] = expected;
            channel_expected_sigma_[i] = black_body_uncertainty;
            channel_expected_from_[i] = ExpectedColour::black_body;
        }
    }

    // The gains of the channels: from the catalogue stars, the image's calibration, or the
    // typical star.
    LogColour gains{not_a_number, not_a_number};
    LogColour gain_scatter{0.0, 0.0};
    std::vector<ColourFitStar> anchor_stars;
    std::vector<ExpectedColour> anchor_from;
    for (std::size_t i = 0; i < n; ++i) {
        if (usable[i] && channel_expected_[i] && !found_.stars[i].saturated) {
            const LogColour& e = *channel_expected_[i];
            const detail::ChannelFluxes& f = fluxes_[i];
            anchor_stars.push_back(ColourFitStar{
                .measured = f.flux,
                .uncertainty = {std::sqrt(f.variance[0]), std::sqrt(f.variance[1]),
                                std::sqrt(f.variance[2])},
                .expected = {std::exp(e[0]), 1.0, std::exp(e[1])},
                .expected_uncertainty = {channel_expected_sigma_[i], channel_expected_sigma_[i]}});
            anchor_from.push_back(channel_expected_from_[i]);
        }
    }
    if (anchor_stars.size() >= fewest_anchor_stars) {
        ColourFitOptions options;
        options.free_slope = false;
        options.fewest_stars = fewest_anchor_stars;
        options.largest_factor_error = 1.0;
        ColourFitResult fit = fit_colour(anchor_stars, {1.0, 1.0, 1.0}, options);
        if (!fit.refusal) {
            for (std::size_t k = 0; k < 2; ++k) {
                gains[k] = fit.lines[k].intercept;
                gain_scatter[k] = std::max(least_gain_scatter, fit.lines[k].scatter);
            }
            found_.anchor = ChannelAnchor::catalogue;
            found_.anchor_fit = std::move(fit);
            found_.anchor_from = std::move(anchor_from);
        }
    }
    if (found_.anchor == ChannelAnchor::none) {
        if (const std::optional<Curve> white = calibration_white(image_.metadata(), curves_)) {
            // The calibration made the white reference neutral: a measured colour is the
            // channels' colour less the white's.
            const LogColour w = channels->white(*white);
            if (!std::isfinite(w[0]) || !std::isfinite(w[1])) {
                warn("The white reference of the calibration has no finite colour in the image's "
                     "channels, so no colour was measured in the image.");
                return;
            }
            gains = {-w[0], -w[1]};
            gain_scatter = {black_body_uncertainty, black_body_uncertainty};
            found_.anchor = ChannelAnchor::calibration;
        } else {
            std::vector<double> reds;
            std::vector<double> blues;
            for (std::size_t i = 0; i < n; ++i) {
                if (usable[i] && !found_.stars[i].saturated) {
                    reds.push_back(colour[i][0]);
                    blues.push_back(colour[i][1]);
                }
            }
            if (!reds.empty()) {
                const LogColour typical = channels->colour(typical_temperature);
                if (!std::isfinite(typical[0]) || !std::isfinite(typical[1])) {
                    warn("The typical star has no finite colour in the image's channels, so no "
                         "colour was measured in the image.");
                    return;
                }
                if (const std::string gone = missing_calibration_white(image_.metadata(), curves_);
                    !gone.empty()) {
                    warn("The white reference " + gone +
                         " that the header names is not among the curves, so the colours measured "
                         "in the image rest on the typical star and not on its calibration.");
                }
                gains = {median(reds) - typical[0], median(blues) - typical[1]};
                gain_scatter = {black_body_uncertainty, black_body_uncertainty};
                found_.anchor = ChannelAnchor::typical_star;
            }
        }
    }
    if (found_.anchor == ChannelAnchor::none) {
        return;
    }
    found_.channel_gains = gains;

    const double disagreement = parameters_.real("disagreement");
    for (std::size_t i = 0; i < n; ++i) {
        if (!usable[i]) {
            continue;
        }
        BroadbandStar& star = found_.stars[i];
        const LogColour corrected{colour[i][0] - gains[0], colour[i][1] - gains[1]};
        const LogColour spread{variance[i][0] + gain_scatter[0] * gain_scatter[0],
                               variance[i][1] + gain_scatter[1] * gain_scatter[1]};
        star.measured_colour = corrected;
        if (const auto temperature = channels->fit(corrected, spread)) {
            star.measured_temperature = *temperature;
        }
        if (channel_expected_[i]) {
            const LogColour& e = *channel_expected_[i];
            const double extra = channel_expected_sigma_[i] * channel_expected_sigma_[i];
            for (std::size_t k = 0; k < 2; ++k) {
                if (std::abs(corrected[k] - e[k]) > disagreement * std::sqrt(spread[k] + extra)) {
                    star.disagrees = true;
                }
            }
            found_.disagreeing += star.disagrees ? 1U : 0U;
        }
        if (!colours_[i] && std::isfinite(star.measured_temperature)) {
            const LogColour body = target.black_body(star.measured_temperature);
            if (!std::isfinite(body[0]) || !std::isfinite(body[1])) {
                continue;
            }
            colours_[i] = body;
            star.source = StarColourSource::measured;
            star.temperature = star.measured_temperature;
        }
    }
}

BroadbandStarColours StarColouring::run(Image& output) {
    const bool catalogue_wanted = wants_catalogue(parameters_);
    const bool measured_wanted = wants_measured(parameters_);

    // The target curves and the white reference: a curve that is gone stops the process.
    auto [white, white_name] = white_of(parameters_, image_.metadata(), curves_);
    found_.white_reference = white_name;
    if (parameters_.choice("white_reference") == "calibration") {
        if (const std::string gone = missing_calibration_white(image_.metadata(), curves_);
            !gone.empty()) {
            warn("The white reference " + gone +
                 " that the header names is not among the curves, so the average spiral galaxy "
                 "is the white of the stars' new colours. Import the curve, or choose a white "
                 "reference.");
        }
    }
    const CameraResponse target_camera = target_camera_of(parameters_, curves_);
    std::optional<detail::TargetColours> target;
    try {
        target.emplace(target_camera, white);
    } catch (const CurveError& error) {
        throw ProcessError(std::string(label) +
                           ": the broadband curves cannot be used: " + error.what());
    }

    // The stars of the image.
    const StarDetectionOptions detection{.faintest = parameters_.real("faintest"),
                                         .largest = parameters_.real("largest")};
    const StarMeasurement measured = measure_stars(image_, detection, context_.part(0.0, 0.15));
    const std::size_t n = measured.stars.size();
    for (const MeasuredStar& star : measured.stars) {
        found_.stars.push_back(BroadbandStar{
            .x = star.x, .y = star.y, .fwhm = star.fwhm, .saturated = star.saturated});
    }
    colours_.assign(n, std::nullopt);
    channel_expected_.assign(n, std::nullopt);
    channel_expected_sigma_.assign(n, 0.0);
    channel_expected_from_.assign(n, ExpectedColour::none);
    if (n == 0) {
        warn("No stars were found in the image, so nothing was changed.");
        return std::move(found_);
    }
    context_.report_progress(0.15);

    // The astrometric solution, found first if asked.
    if (catalogue_wanted) {
        const WorldCoordinatesReading reading = read_world_coordinates(image_.metadata());
        found_.solution = reading.solution;
        if (!found_.solution && parameters_.boolean("solve_first") && catalogue_ != nullptr) {
            const PlateSolveHint hint = hint_from_metadata(image_.metadata());
            if (!hint.centre) {
                warn("The image has no astrometric solution, and its header gives no position "
                     "to solve it from, so the catalogue was not asked. Solve it with Plate "
                     "Solve, giving the position of its centre.");
            } else {
                context_.report_message("Solving the image first.");
                PlateSolveLimits limits;
                limits.cancel = context_.cancel;
                limits.thread_limit = context_.thread_limit;
                limits.progress = context_.messages;
                const PlateSolveResult solve = solve_plate(image_, hint, *catalogue_, limits);
                if (solve.status == PlateSolveStatus::cancelled || context_.cancel_requested()) {
                    throw ProcessCancelled();
                }
                if (solve.solution) {
                    found_.solved = solve.solution;
                    found_.solution = solve.solution->coordinates;
                    apply_plate_solution(output.metadata(), *solve.solution);
                } else {
                    warn("Solving the image from its header failed (" +
                         without_full_stop(solve.message) +
                         "), so the catalogue was not asked. Solve it with Plate Solve, giving "
                         "its position and scale.");
                }
            }
        } else if (!found_.solution) {
            std::string why = "The image has no astrometric solution";
            if (!reading.problem.empty()) {
                why += " that can be used (" + reading.problem + ")";
            }
            warn(why + ", so the catalogue was not asked" +
                 (measured_wanted ? " and the stars took their colours from their own light" : "") +
                 ". Solve it first (Process > Astrometry > Plate Solve), or turn on Solve first.");
        }
        if (found_.solution && catalogue_ != nullptr) {
            ask_catalogue(measured);
        }
    }
    if (context_.cancel_requested()) {
        throw ProcessCancelled();
    }
    context_.report_progress(0.45);

    // The light of every star in the channels; saturated stars by their wings.
    const double fwhm = std::isfinite(measured.median_fwhm) && measured.median_fwhm > 0.0
                            ? measured.median_fwhm
                            : 3.0;
    const double saturation_level = parameters_.real("saturation_level");
    // The level at which a sample counts as clipped: the saturation level, else the largest
    // sample of the image. A star with two pixels of its aperture there in some channel is
    // clipped, although its brightness need not look flat (a star clipped in one channel).
    double clipped_at = saturation_level;
    if (clipped_at <= 0.0) {
        for (std::size_t c = 0; c < 3; ++c) {
            for (const float value : image_.plane(c)) {
                if (std::isfinite(value)) {
                    clipped_at = std::max(clipped_at, static_cast<double>(value));
                }
            }
        }
    }
    const auto width = static_cast<long long>(image_.width());
    const auto height = static_cast<long long>(image_.height());
    const auto clipped_pixels = [&](double x, double y, double radius) {
        std::size_t clipped = 0;
        for (auto row = std::max(0LL, static_cast<long long>(std::floor(y - radius)));
             row <= std::min(height - 1, static_cast<long long>(std::floor(y + radius))); ++row) {
            for (auto column = std::max(0LL, static_cast<long long>(std::floor(x - radius)));
                 column <= std::min(width - 1, static_cast<long long>(std::floor(x + radius)));
                 ++column) {
                const double dx = static_cast<double>(column) + 0.5 - x;
                const double dy = static_cast<double>(row) + 0.5 - y;
                if (dx * dx + dy * dy > radius * radius) {
                    continue;
                }
                const auto at = static_cast<std::size_t>(row * width + column);
                bool reached = false;
                for (std::size_t c = 0; c < 3; ++c) {
                    reached = reached || image_.plane(c)[at] >= clipped_at;
                }
                clipped += reached ? 1U : 0U;
            }
        }
        return clipped;
    };
    fluxes_.assign(n, detail::ChannelFluxes{});
    detail::parallel_for(n, 16, context_.part(0.45, 0.55), [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const MeasuredStar& star = measured.stars[i];
            detail::ApertureRadii radii{
                .aperture = 1.5 * fwhm, .inner = 2.5 * fwhm, .outer = 5.0 * fwhm};
            const bool flat =
                star.saturated ||
                (clipped_at > 0.0 && clipped_pixels(star.x, star.y, radii.aperture) >= 2);
            found_.stars[i].saturated = flat;
            double clip = saturation_level;
            if (flat) {
                const double size = std::max(fwhm, star.fwhm);
                radii = {.aperture = 3.0 * size, .inner = 4.0 * size, .outer = 6.0 * size};
                if (clip <= 0.0) {
                    // The flat top: the largest sample near the centre, a little below.
                    double top = 0.0;
                    const auto cx = static_cast<long long>(std::floor(star.x));
                    const auto cy = static_cast<long long>(std::floor(star.y));
                    for (long long y = std::max(0LL, cy - 1); y <= std::min(height - 1, cy + 1);
                         ++y) {
                        for (long long x = std::max(0LL, cx - 1); x <= std::min(width - 1, cx + 1);
                             ++x) {
                            for (std::size_t c = 0; c < 3; ++c) {
                                const float value =
                                    image_.plane(c)[static_cast<std::size_t>(y * width + x)];
                                if (std::isfinite(value)) {
                                    top = std::max(top, static_cast<double>(value));
                                }
                            }
                        }
                    }
                    clip = 0.98 * top;
                }
            }
            fluxes_[i] = detail::measure_channels(image_, star.x, star.y, radii, clip);
        }
    });
    found_.saturated = static_cast<std::size_t>(
        std::count_if(found_.stars.begin(), found_.stars.end(),
                      [](const BroadbandStar& star) { return star.saturated; }));

    if (catalogue_wanted) {
        catalogue_colours(*target);
    }
    if (measured_wanted) {
        measured_colours(*target, parameters_.real("typical_temperature"));
    }
    context_.report_progress(0.6);

    // The colours of the others.
    std::vector<double> reds;
    std::vector<double> blues;
    for (const auto& colour : colours_) {
        if (colour) {
            reds.push_back((*colour)[0]);
            blues.push_back((*colour)[1]);
        }
    }
    const LogColour median_colour{median(reds), median(blues)};
    if (!reds.empty()) {
        found_.median_colour = detail::unit_luminance_colour(median_colour);
    }
    const std::string& others = parameters_.choice("other_stars");
    for (std::size_t i = 0; i < n; ++i) {
        BroadbandStar& star = found_.stars[i];
        if (colours_[i]) {
            star.colour = detail::unit_luminance_colour(*colours_[i]);
            continue;
        }
        if (others == "median" && !reds.empty()) {
            star.source = StarColourSource::median;
            star.colour = found_.median_colour;
        } else if (others == "white") {
            star.source = StarColourSource::white;
            star.colour = {1.0, 1.0, 1.0};
        } else {
            star.source = StarColourSource::unchanged;
        }
    }
    for (const BroadbandStar& star : found_.stars) {
        ++found_.counts[static_cast<std::size_t>(star.source)];
    }

    // The recolouring.
    std::vector<detail::RecolourStar> recoloured;
    recoloured.reserve(n);
    constexpr double sigma_per_fwhm = 1.0 / 2.3548200450309493;
    for (std::size_t i = 0; i < n; ++i) {
        const MeasuredStar& star = measured.stars[i];
        const double elongation = std::max(star.elongation, 1.0);
        detail::RecolourStar r;
        r.x = star.x;
        r.y = star.y;
        r.amplitude = star.amplitude;
        r.sigma_long = star.fwhm * std::sqrt(elongation) * sigma_per_fwhm;
        r.sigma_short = star.fwhm / std::sqrt(elongation) * sigma_per_fwhm;
        r.angle = star.angle * std::numbers::pi / 180.0;
        const detail::ChannelFluxes& f = fluxes_[i];
        const auto flat = detail::BackgroundSurface::flat(star.background);
        r.background = f.has_background
                           ? f.background
                           : std::array<detail::BackgroundSurface, 3>{flat, flat, flat};
        if (found_.stars[i].source != StarColourSource::unchanged) {
            r.colour = found_.stars[i].colour;
        }
        recoloured.push_back(r);
    }
    const detail::RecolourOptions options{.strength = parameters_.real("strength"),
                                          .saturation = parameters_.real("saturation"),
                                          .reach = parameters_.real("reach"),
                                          .threshold = measured.noise};
    found_.pixels_changed =
        detail::recolour_stars(output, recoloured, options, context_.part(0.6, 1.0));
    return std::move(found_);
}

class BroadbandStarColour final : public Process {
  public:
    BroadbandStarColour() : Process(star_colour_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        // A choice that names a curve neither available nor kept, used now or not.
        std::vector<std::string_view> curves{
            "target_sensor", "target_glass",   "red_band",      "green_band",
            "blue_band",     "channel_sensor", "channel_glass", "channel_front_filter",
            "red_channel",   "green_channel",  "blue_channel"};
        if (parameters.choice("white_reference") != "calibration") {
            curves.emplace_back("white_reference");
        }
        constexpr std::array<std::string_view, 2> sensors{"target_colour_sensor",
                                                          "channel_colour_sensor"};
        return detail::missing_curve(parameters, curves, sensors);
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& /*parameters*/,
                                                        const ImageSize& size) const override {
        if (size.channels != 3) {
            return std::string(label) +
                   " needs a colour image of three channels: it changes the colours of the "
                   "stars. This image has " +
                   count(size.channels) + (size.channels == 1 ? " channel" : " channels") +
                   "; combine the narrowband images into a colour image first (File > Channels "
                   "> Combine Channels).";
        }
        return std::nullopt;
    }

    [[nodiscard]] bool asks_catalogue(const ParameterSet& parameters) const override {
        return wants_catalogue(parameters);
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        Image output = input;
        StarColouring colouring(input, parameters,
                                wants_catalogue(parameters) ? context.catalogue : nullptr, context);
        BroadbandStarColours found = colouring.run(output);
        context.report_message(broadband_star_colour_summary(found));
        context.report_findings(std::make_shared<const BroadbandStarColours>(std::move(found)));
        return output;
    }
};

} // namespace

std::string_view star_colour_source_identifier(StarColourSource source) noexcept {
    switch (source) {
    case StarColourSource::spectrum:
        return "spectrum";
    case StarColourSource::field_relation:
        return "field_relation";
    case StarColourSource::black_body:
        return "black_body";
    case StarColourSource::measured:
        return "measured";
    case StarColourSource::median:
        return "median";
    case StarColourSource::white:
        return "white";
    case StarColourSource::unchanged:
        return "unchanged";
    }
    return "unchanged";
}

std::string broadband_star_colour_summary(const BroadbandStarColours& found) {
    if (found.refusal) {
        return *found.refusal;
    }
    const auto at = [&found](StarColourSource source) {
        return found.counts[static_cast<std::size_t>(source)];
    };
    const std::size_t coloured = found.stars.size() - at(StarColourSource::unchanged);
    std::string summary = "Recoloured " + count(coloured) + " of " + count(found.stars.size()) +
                          " stars: " + count(at(StarColourSource::spectrum)) +
                          " from their spectrum, " + count(at(StarColourSource::field_relation)) +
                          " from BP - RP through the field's relation, " +
                          count(at(StarColourSource::black_body)) +
                          " from BP - RP as black bodies, " +
                          count(at(StarColourSource::measured)) + " from their own light";
    if (at(StarColourSource::median) > 0) {
        summary += ", " + count(at(StarColourSource::median)) + " with the median colour";
    }
    if (at(StarColourSource::white) > 0) {
        summary += ", " + count(at(StarColourSource::white)) + " white";
    }
    summary += ".";
    if (found.catalogue_asked) {
        summary += " The catalogue gave " + count(found.catalogue_stars) +
                   " stars in the image down to G = " + fixed(found.magnitude_limit, 1) + ", " +
                   count(found.matched) + " of them found in the image, " + count(found.spectra) +
                   " with a spectrum.";
    }
    switch (found.anchor) {
    case ChannelAnchor::catalogue:
        summary += " The balance of the image's channels came from " +
                   count(found.anchor_fit.used) + " catalogue stars.";
        break;
    case ChannelAnchor::calibration:
        summary += " The balance of the image's channels came from its colour calibration.";
        break;
    case ChannelAnchor::typical_star:
        summary += " The balance of the image's channels came from the typical star.";
        break;
    case ChannelAnchor::none:
        break;
    }
    if (found.disagreeing > 0) {
        summary += " " + count(found.disagreeing) +
                   (found.disagreeing == 1 ? " star's" : " stars'") +
                   " measured colour disagrees with the catalogue's, which was kept.";
    }
    return summary;
}

// --- What the image's colour calibration remembers -----------------------------------------------

void remember_calibration(ImageMetadata& metadata, const RememberedCalibration& calibration) {
    const std::array<const std::string*, 7> values{&calibration.white_reference,
                                                   &calibration.sensor,
                                                   &calibration.front_filter,
                                                   &calibration.channels[0],
                                                   &calibration.channels[1],
                                                   &calibration.channels[2],
                                                   &calibration.glass};
    const std::array<const char*, 7> comments{
        "colour calibration: white reference", "colour calibration: sensor",
        "colour calibration: filter in front", "colour calibration: red channel",
        "colour calibration: green channel",   "colour calibration: blue channel",
        "colour calibration: protective glass"};
    for (std::size_t k = 0; k < values.size(); ++k) {
        const std::string name(k < calibration_keywords.size() ? calibration_keywords[k]
                                                               : calibration_glass_keyword);
        const auto found =
            std::find_if(metadata.keywords.begin(), metadata.keywords.end(),
                         [&name](const HeaderKeyword& keyword) { return keyword.name == name; });
        HeaderKeyword keyword{.name = name, .value = *values[k], .comment = comments[k]};
        if (found != metadata.keywords.end()) {
            *found = std::move(keyword);
        } else {
            metadata.keywords.push_back(std::move(keyword));
        }
    }
}

std::optional<RememberedCalibration> remembered_calibration(const ImageMetadata& metadata) {
    std::array<std::string, 6> values;
    for (std::size_t k = 0; k < calibration_keywords.size(); ++k) {
        const auto found = std::find_if(
            metadata.keywords.begin(), metadata.keywords.end(),
            [&](const HeaderKeyword& keyword) { return keyword.name == calibration_keywords[k]; });
        if (found == metadata.keywords.end()) {
            return std::nullopt;
        }
        const auto* text = std::get_if<std::string>(&found->value);
        if (text == nullptr || text->empty()) {
            return std::nullopt;
        }
        values[k] = *text;
    }
    RememberedCalibration remembered{.white_reference = values[0],
                                     .sensor = values[1],
                                     .front_filter = values[2],
                                     .channels = {values[3], values[4], values[5]}};
    // The glass, which calibrations of earlier versions did not write: none then.
    const auto glass = std::find_if(
        metadata.keywords.begin(), metadata.keywords.end(),
        [](const HeaderKeyword& keyword) { return keyword.name == calibration_glass_keyword; });
    if (glass != metadata.keywords.end()) {
        if (const auto* text = std::get_if<std::string>(&glass->value);
            text != nullptr && !text->empty()) {
            remembered.glass = *text;
        }
    }
    return remembered;
}

std::optional<std::string> colour_sensor_of_curves(const std::string& sensor,
                                                   const std::array<std::string, 3>& channels) {
    if (sensor != "flat_qe") {
        return std::nullopt;
    }
    if (auto model = detail::colour_sensor_of_channels(channels)) {
        return std::move(model->identifier);
    }
    return std::nullopt;
}

std::optional<ColourSensorCoverage> colour_sensor_coverage(std::string_view identifier) {
    const auto model = detail::find_colour_sensor(identifier);
    if (!model) {
        return std::nullopt;
    }
    return ColourSensorCoverage{.name = model->group.empty() ? model->label
                                                             : model->group + " " + model->label,
                                .first_wavelength = model->first_wavelength,
                                .last_wavelength = model->last_wavelength};
}

CameraResponse remembered_camera(const RememberedCalibration& calibration) {
    return calibration_camera(calibration,
                              [](std::string_view /*keyword*/, std::string_view text,
                                 CurveKind kind) { return detail::curve_of_text(text, kind); });
}

namespace processes {

std::unique_ptr<Process> make_broadband_star_colour() {
    return std::make_unique<BroadbandStarColour>();
}

} // namespace processes

} // namespace starbench
