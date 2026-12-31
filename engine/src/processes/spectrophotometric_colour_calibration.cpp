// SPDX-License-Identifier: GPL-3.0-or-later

// spectrophotometric_colour_calibration (SPCC): the channel factors that make a white reference
// neutral, fitted to the stars of the image's field whose spectra the Gaia DR3 catalogue gives,
// and their application (starbench/catalogue_colour_calibration.h).
//
// The method is that of starbench/spectral_calibration.h
// (docs/processes/spectrophotometric_colour_calibration.md): synthetic photometry of each star's
// sampled spectrum through the camera's curves (M. S. Bessell and S. Murphy, "Spectrophotometric
// Libraries, Revised Photonic Passbands, and Zero Points for UBVRI, Hipparcos, and Tycho
// Photometry", PASP 124, 2012), aperture photometry of the star in the image, and a robust line
// through the logarithms of the colour ratios. The stars and their spectra come from Gaia DR3 (De
// Angeli et al., A&A 674, A2, 2023; Montegriffo et al., A&A 674, A3, 2023); they are put into the
// image through its gnomonic solution (Calabretta and Greisen, A&A 395, 1077, 2002).
//
// What this file adds: the parameters (the curves are choices whose options are the curves
// available when the choice is made, imported ones included), the query of the catalogue, the
// positions, the refusals with what to do, and the two forms of the process: "fit" asks the
// catalogue, "given" applies factors found before, which is what a history records.

#include <starbench/catalogue_colour_calibration.h>

#include "processes/background_area.h"
#include "processes/calibration_stars.h"
#include "processes/camera_description.h"
#include "processes/curve_choices.h"
#include "processes/kept_curves.h"
#include "text/number_text.h"

#include <starbench/broadband_star_colour.h>
#include <starbench/process.h>
#include <starbench/spectral_curves.h>
#include <starbench/synthetic_photometry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

constexpr const char* label = "Spectrophotometric Colour Calibration";

using detail::camera_colour;
using detail::camera_mono;
using detail::camera_not_known;
using detail::CurveList;
using detail::keepable_curve_choice;
using detail::no_filter;

RealParameter factor() {
    return RealParameter{.default_value = 1.0,
                         .minimum = 0.01,
                         .maximum = 100.0,
                         .step = 0.001,
                         .scale = ControlScale::logarithmic,
                         .unit = "",
                         .decimals = 6};
}

ParameterCondition when(std::string parameter, std::string option) {
    return detail::used_with(std::move(parameter), {std::move(option)});
}

ProcessDeclaration calibration_declaration() {
    ProcessDeclaration d;
    d.identifier = std::string(colour_calibration_identifier);
    d.label = label;
    d.summary = "Calibrates the colours of a linear, plate-solved colour image (SPCC) with the "
                "stars of its field whose spectra the Gaia catalogue knows, so that the white "
                "reference comes out neutral.";
    d.description =
        "Spectrophotometric colour calibration (SPCC) finds three factors for red, green and blue "
        "that make the colours of a linear image right: it asks the star catalogue (Gaia DR3) for "
        "the stars of the image's field and their measured spectra, finds them in the image "
        "through its astrometric solution, measures their light in each channel, and compares "
        "it with what each spectrum gives through the camera's curves. Where the curves describe "
        "the camera, the measured colours of the stars follow the expected ones up to a factor "
        "per channel; a robust fit finds those factors and rejects stars that do not agree. The "
        "factors make the white reference neutral. By default the green factor is 1. With "
        "\"Largest is 1\", all three factors are divided by the largest so that no channel becomes "
        "brighter. Then the background is made grey, if asked.\n"
        "\n"
        "Stars without a spectrum take part too (Use stars without a spectrum): their Gaia "
        "colour BP - RP gives a temperature, and they count as black bodies of it, corrected by "
        "what the field's stars with a spectrum show where there are enough of them. They count "
        "less than stars with a spectrum, and the result says how many of each kind it used. "
        "Stars whose BP and RP disagree with their G (a neighbour or nebula in Gaia's window) are "
        "left out.\n"
        "\n"
        "It needs a linear colour image (before any stretch, after gradient removal) with an "
        "astrometric solution: solve the image first (Process > Astrometry > Plate Solve), or "
        "turn on Solve first, which solves it from the header's position and scale. It needs the "
        "star catalogue: a local catalogue, the cache, or the Gaia archive of ESA over the "
        "network (VizieR at the CDS or its mirrors where the archive does not answer, more "
        "slowly), which the program asks about first. It takes seconds to minutes, so it shows "
        "no live preview: apply it, and undo if the result does not suit.\n"
        "\n"
        "White reference: the spectrum that is to look white. The average spiral galaxy "
        "(galaxy_sb) is the usual choice for deep-sky images; the Sun (sun_measured) gives "
        "daylight white. Typical star makes the median star of the field neutral instead, which "
        "suits narrowband images.\n"
        "\n"
        "Camera: what kind of camera took the image, and what is in front of its sensor. A "
        "colour camera is described by its sensor, one choice that stands for the curves of "
        "its red, green and blue pixels (they include the sensor's efficiency); a mono camera "
        "by its sensor's efficiency and its three filters, as curves or as narrowband lines. "
        "Both have the protective glass in front of the sensor (clear, a UV/IR cut, or a "
        "camera's built-in filter), and any camera may have a filter in front of it, such as a "
        "light pollution filter. Not known takes the ideal bands, a rough start. Use Import "
        "Curve to download the optional Siril SPCC database for additional sensors and "
        "filters. Choose the maker, then the model. Curves from data sheets are "
        "imported as text files of wavelength and value (Import Curve in the window, or "
        "'starbench-cli curves --import'). The window says what the image's header suggests "
        "for the camera: a colour camera from the mosaic pattern, the sensor of the camera it "
        "names, the filter in front, and the filters of the channels of an image combined from "
        "mono channels; Take Suggestions sets them ('starbench-cli curves --suggest' prints "
        "them).\n"
        "\n"
        "Stars: Automatic takes the brightest stars of the field down to G = 15, where the "
        "catalogue's spectra end; a brighter magnitude limit takes fewer. The result says how "
        "many stars "
        "were used and rejected, and how far they scatter around the fit. The factors are "
        "stored in the step of the history, so that undo, redo and the history give the same "
        "pixels without the catalogue; a process icon keeps the settings and fits anew on each "
        "image. Factors: Given applies factors found before instead of fitting.";
    d.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures single stars against the catalogue.
    d.reduced_preview = ReducedPreview::full;
    d.keeps_linearity = true;
    d.uses_catalogue = true;
    // The world coordinates (or the pointing to solve from) and the time of the observation.
    d.reads_metadata = true;

    const ChoiceOption reference_option{
        .identifier = "reference",
        .label = "White reference",
        .help = "The spectrum chosen as White reference comes out neutral."};
    const ChoiceOption typical_option{
        .identifier = "typical_star",
        .label = "Typical star",
        .help = "The median colour of the stars used comes out neutral, so that stars look "
                "untinted; for narrowband images."};
    d.parameters = {
        ParameterDeclaration{
            .identifier = "white_point",
            .label = "Neutral",
            .help = "What comes out neutral: the white reference spectrum, or the typical star "
                    "of the field.",
            .kind = ChoiceParameter{.options = {reference_option, typical_option},
                                    .default_value = "reference"},
            .group = "White Balance"},
        ParameterDeclaration{
            .identifier = "white_reference",
            .label = "White reference",
            .help = "The spectrum that is to look white. The average spiral galaxy (Sb) is the "
                    "usual choice for deep-sky images; the Sun gives daylight white; a flat "
                    "spectrum suits narrowband images. Imported white references are listed too. "
                    "Used with Neutral: White reference.",
            .kind = keepable_curve_choice(CurveList::white_reference,
                                          std::string(default_white_reference)),
            .used_when = when("white_point", "reference"),
            .group = "White Balance"},
        ParameterDeclaration{
            .identifier = "neutralise_background",
            .label = "Neutralise background",
            .help = "On: after the factors, the background is made grey with Neutral Background "
                    "by shifting each channel to the average sky level. If a nebula fills the "
                    "field, choose Measured on Rectangle under Background and put the "
                    "rectangle on empty sky. The factors still use stars across the field and "
                    "the offsets apply to the whole image. Off: keep the colour the factors give "
                    "the sky.",
            .kind = BooleanParameter{.default_value = true},
            .group = "White Balance"},
    };
    // In a section of their own after White Balance, folded at first as advanced settings.
    for (auto& parameter : detail::background_area_parameters()) {
        if (parameter.identifier == "background_area") {
            parameter.used_when = ParameterCondition{.parameter = "neutralise_background"};
        }
        d.parameters.push_back(std::move(parameter));
    }
    for (ParameterDeclaration& parameter : detail::calibration_camera_parameters()) {
        d.parameters.push_back(std::move(parameter));
    }
    d.parameters.push_back(detail::star_limit_parameter());
    d.parameters.push_back(detail::magnitude_limit_parameter());
    d.parameters.insert(
        d.parameters.end(),
        {
            ParameterDeclaration{
                .identifier = "colour_index_stars",
                .label = "Use stars without a spectrum",
                .help = "On: catalogue stars without a spectrum take part too, as black bodies of "
                        "the temperature their Gaia colour (BP - RP) gives, corrected by what the "
                        "field's stars with a spectrum show where there are enough of them; they "
                        "count less than stars with a spectrum. Off: only stars with a spectrum.",
                .kind = BooleanParameter{.default_value = true},
                .group = "Stars"},
            detail::solve_first_parameter(),
            ParameterDeclaration{
                .identifier = "factors",
                .label = "Factors",
                .help =
                    "Fit: the factors are fitted to the stars of the catalogue. Given: the "
                    "factors below are applied as they are, without the catalogue, such as those "
                    "of an earlier calibration; the history stores a calibration this way.",
                .kind = ChoiceParameter{.options = {{.identifier = "fit",
                                                     .label = "Fit to the stars",
                                                     .help = "Ask the catalogue and fit."},
                                                    {.identifier = "given",
                                                     .label = "Given",
                                                     .help = "Apply the factors below."}},
                                        .default_value = "fit"},
                .advanced = true,
                .of_image = true,
            },
            ParameterDeclaration{
                .identifier = "red_factor",
                .label = "Red factor",
                .help = "The factor of the red channel. Used with Factors: Given.",
                .kind = factor(),
                .advanced = true,
                .used_when = when("factors", "given"),
                .of_image = true,
            },
            ParameterDeclaration{
                .identifier = "green_factor",
                .label = "Green factor",
                .help = "The factor of the green channel. Used with Factors: Given.",
                .kind = factor(),
                .advanced = true,
                .used_when = when("factors", "given"),
                .of_image = true,
            },
            ParameterDeclaration{
                .identifier = "blue_factor",
                .label = "Blue factor",
                .help = "The factor of the blue channel. Used with Factors: Given.",
                .kind = factor(),
                .advanced = true,
                .used_when = when("factors", "given"),
                .of_image = true,
            },
            ParameterDeclaration{
                .identifier = "normalisation",
                .label = "Normalisation",
                .help = "Which factor is 1: green, as a camera's white balance keeps it, or the "
                        "largest, so that no channel becomes brighter.",
                .kind = ChoiceParameter{.options = {{.identifier = "green",
                                                     .label = "Green is 1",
                                                     .help = "The green channel keeps its level."},
                                                    {.identifier = "largest",
                                                     .label = "Largest is 1",
                                                     .help = "No channel becomes brighter."}},
                                        .default_value = "green"},
                .advanced = true},
            ParameterDeclaration{
                .identifier = "most_stars",
                .label = "Most stars",
                .help = "The most catalogue stars with a spectrum asked for, the brightest in the "
                        "image. More stars take longer to fetch the first time.",
                .kind = IntegerParameter{.default_value = 600,
                                         .minimum = 20,
                                         .maximum = 5000,
                                         .step = 10,
                                         .scale = ControlScale::logarithmic,
                                         .unit = ""},
                .advanced = true},
            ParameterDeclaration{
                .identifier = "free_slope",
                .label = "Free slope",
                .help =
                    "On: the slope of the line through the stars' colours is fitted, which "
                    "absorbs curves that describe the camera only roughly. Off: it is fixed at 1, "
                    "for curves known to be right.",
                .kind = BooleanParameter{.default_value = true},
                .advanced = true},
            ParameterDeclaration{
                .identifier = "rejection",
                .label = "Rejection",
                .help =
                    "How far from the line a star may lie before it is rejected, in units of its "
                    "own uncertainty: its measurement error and the scatter of the stars together "
                    "(saturated, blended or variable stars, wrong matches). The "
                    "relation that ties the stars without a spectrum to those with one has a fixed "
                    "limit of its own, 4.685.",
                .kind = RealParameter{.default_value = 4.685,
                                      .minimum = 2.0,
                                      .maximum = 10.0,
                                      .step = 0.1,
                                      .scale = ControlScale::linear,
                                      .unit = "",
                                      .decimals = 3},
                .advanced = true},
            ParameterDeclaration{
                .identifier = "fewest_stars",
                .label = "Fewest stars",
                .help = "The fit refuses with fewer stars used than this (at least 5 with a free "
                        "slope).",
                .kind = IntegerParameter{.default_value = 10,
                                         .minimum = 3,
                                         .maximum = 1000,
                                         .step = 1,
                                         .scale = ControlScale::logarithmic,
                                         .unit = ""},
                .advanced = true},
            ParameterDeclaration{.identifier = "largest_factor_error",
                                 .label = "Largest factor error",
                                 .help = "The fit refuses when a factor is less certain than this.",
                                 .kind = RealParameter{.default_value = 5.0,
                                                       .minimum = 0.1,
                                                       .maximum = 100.0,
                                                       .step = 0.1,
                                                       .scale = ControlScale::logarithmic,
                                                       .unit = "%",
                                                       .decimals = 1},
                                 .advanced = true},
            ParameterDeclaration{
                .identifier = "largest_slope",
                .label = "Largest slope",
                .help =
                    "The fit refuses when the line through the stars' colours is steeper than "
                    "this or flatter than its inverse: the curves do not describe the camera, or "
                    "the image is not linear.",
                .kind = RealParameter{.default_value = 2.0,
                                      .minimum = 1.1,
                                      .maximum = 10.0,
                                      .step = 0.1,
                                      .scale = ControlScale::logarithmic,
                                      .unit = "",
                                      .decimals = 2},
                .advanced = true},
            ParameterDeclaration{
                .identifier = "lowest_signal_to_noise",
                .label = "Lowest signal to noise",
                .help = "Stars measured with a lower signal to noise ratio in any channel are left "
                        "out.",
                .kind = RealParameter{.default_value = 10.0,
                                      .minimum = 0.0,
                                      .maximum = 1000.0,
                                      .step = 1.0,
                                      .scale = ControlScale::linear,
                                      .unit = "",
                                      .decimals = 1},
                .advanced = true},
            detail::saturation_level_parameter(),
            detail::search_radius_parameter(),
            detail::aperture_parameter(),
        });
    return d;
}

bool fits(const ParameterSet& parameters) { return parameters.choice("factors") == "fit"; }

const Process& listed(std::string_view identifier) {
    const Process* process = find_process(identifier);
    if (process == nullptr) {
        throw ProcessError("the process " + std::string(identifier) + " is missing");
    }
    return *process;
}

void check_own(const ParameterSet& parameters) {
    if (parameters.declaration().identifier != colour_calibration_identifier &&
        parameters.declaration().identifier != duo_narrowband_identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + std::string(colour_calibration_identifier));
    }
}

/// The settings of a calibration as the image's header keywords keep them: the curves of the
/// channels and the sensor, whichever kind of camera they describe, so that the readers of the
/// keywords need not know the kind.
RememberedCalibration remembered_settings(const ParameterSet& parameters) {
    RememberedCalibration remembered;
    remembered.white_reference = parameters.choice("white_point") == "typical_star"
                                     ? std::string("typical_star")
                                     : parameters.choice("white_reference");
    remembered.front_filter = parameters.choice("front_filter");
    const std::string& camera = parameters.choice("camera");
    remembered.glass =
        camera == camera_not_known ? std::string(no_filter) : parameters.choice("glass");
    if (camera == camera_colour) {
        remembered.sensor = "flat_qe";
        if (const auto model = detail::find_colour_sensor(parameters.choice("colour_sensor"))) {
            remembered.channels = model->channels;
        }
        return remembered;
    }
    if (camera == camera_not_known) {
        remembered.sensor = "flat_qe";
        remembered.channels = {"ideal_red", "ideal_green", "ideal_blue"};
        return remembered;
    }
    remembered.sensor = parameters.choice("sensor");
    const std::array<const char*, 3> names{"red", "green", "blue"};
    for (std::size_t c = 0; c < 3; ++c) {
        const std::string name = names[c];
        remembered.channels[c] =
            parameters.choice("filters") == "narrowband"
                ? detail::narrowband_line_text(parameters.real(name + "_centre"),
                                               parameters.real(name + "_width"))
                : parameters.choice(name + "_filter");
    }
    return remembered;
}

Curve curve_named(const ParameterSet& parameters, std::string_view parameter, CurveKind kind) {
    return detail::chosen_curve(parameters, parameter, kind);
}

/// Numbers with a fixed count of decimals, in the C locale.
std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

std::string count(std::size_t value) {
    return detail::integer_text(static_cast<std::int64_t>(value));
}

/// What is wrong with the channels of a mono camera as the settings describe them, for a fit:
/// two channels that see the same light cannot be told apart, and the curve of a colour sensor's
/// channel already holds the sensor's efficiency. The other kinds of camera have three channels
/// of their own by their making.
std::optional<std::string> channel_problem(const ParameterSet& parameters) {
    if (parameters.choice("camera") != camera_mono) {
        return std::nullopt;
    }
    constexpr std::array<const char*, 3> names{"red", "green", "blue"};
    constexpr std::array<const char*, 3> labels{"Red", "Green", "Blue"};
    const bool lines = parameters.choice("filters") == "narrowband";
    const auto same = [&](std::size_t a, std::size_t b) {
        const std::string first = names[a];
        const std::string second = names[b];
        if (lines) {
            return parameters.real(first + "_centre") == parameters.real(second + "_centre") &&
                   parameters.real(first + "_width") == parameters.real(second + "_width");
        }
        return parameters.choice(first + "_filter") == parameters.choice(second + "_filter");
    };
    std::string alike;
    if (same(0, 1) && same(1, 2)) {
        alike = "Red, green and blue have";
    } else {
        for (const auto& [a, b] : {std::pair<std::size_t, std::size_t>{0, 1}, {1, 2}, {0, 2}}) {
            if (same(a, b)) {
                std::string second = labels[b];
                second[0] = static_cast<char>(second[0] - 'A' + 'a');
                alike = std::string(labels[a]) + " and " + second + " have";
                break;
            }
        }
    }
    if (!alike.empty()) {
        if (lines) {
            return alike + " the same narrowband line, so the calibration cannot tell the "
                           "colours of the stars apart. Give each channel the line of its "
                           "filter.";
        }
        return alike + " the same filter curve, so the calibration cannot tell the colours of "
                       "the stars apart. Give each channel the curve of its own filter. A "
                       "filter in front of the whole camera, such as a light pollution filter, "
                       "belongs under Filter in front; for a colour camera choose Kind of "
                       "camera: Colour camera and its sensor, which stands for its three "
                       "channels.";
    }
    if (!lines && parameters.choice("sensor") != "flat_qe") {
        for (const char* name : names) {
            const std::optional<Curve> curve =
                find_curve(parameters.choice(std::string(name) + "_filter"));
            if (curve && colour_sensor_channel(*curve)) {
                return "The curves of a colour sensor's channels already include the sensor's "
                       "efficiency, which a curve under Sensor would count a second time: "
                       "choose Kind of camera: Colour camera and the sensor there, which "
                       "stands for its three channels, or set Sensor to Not known. Three "
                       "imported channels are one sensor there when their identifiers differ "
                       "only in the ends _red, _green and _blue.";
            }
        }
    }
    return std::nullopt;
}

/// A caution for a fit where channel_problem finds nothing: three imported curves under the
/// filters of a mono camera whose import did not say whose response they are, but which are named
/// as the channels of a colour sensor are (camera_description.h), with a curve under Sensor. They
/// can be a set of filters as well.
std::optional<std::string> channel_caution(const ParameterSet& parameters) {
    if (parameters.choice("camera") != camera_mono ||
        parameters.choice("filters") == "narrowband" || parameters.choice("sensor") == "flat_qe") {
        return std::nullopt;
    }
    constexpr std::array<const char*, 3> names{"red", "green", "blue"};
    std::string model;
    for (std::size_t c = 0; c < 3; ++c) {
        const std::string& identifier = parameters.choice(std::string(names[c]) + "_filter");
        const auto parts = detail::imported_channel(identifier);
        if (!parts || parts->second != c || (c > 0 && parts->first != model) ||
            detail::shipped_curve(identifier)) {
            return std::nullopt;
        }
        const std::optional<Curve> curve = find_curve(identifier);
        if (!curve || curve->info().response) {
            return std::nullopt;
        }
        model = parts->first;
    }
    return "The imported curves of " + model +
           " may be those of a colour sensor's channels, which already include the sensor's "
           "efficiency; the curve under Sensor would then count it a second time. If they are, "
           "choose Kind of camera: Colour camera and " +
           model +
           " as its sensor. If they are filters, import them again as filters, and this note no "
           "longer appears.";
}

class SpectrophotometricColourCalibration final : public Process {
  public:
    SpectrophotometricColourCalibration() : Process(calibration_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (parameters.boolean("free_slope") && parameters.integer("fewest_stars") < 5) {
            return "With a free slope the fit needs at least 5 stars: raise Fewest stars to 5 "
                   "or turn Free slope off.";
        }
        // Given factors act on any image, whatever the curves say; only a fit reads them. A
        // settled step may therefore name a curve removed since, which a fit refuses, used by the
        // other settings or not.
        if (fits(parameters)) {
            constexpr std::array<std::string_view, 7> curves{
                "white_reference", "sensor",       "glass",      "front_filter",
                "red_filter",      "green_filter", "blue_filter"};
            constexpr std::array<std::string_view, 1> sensors{"colour_sensor"};
            if (auto problem = detail::unavailable_curve(parameters, curves, sensors)) {
                return problem;
            }
            return channel_problem(parameters);
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        // Given factors act as a colour balance does, on any image; a fit compares colours.
        if (fits(parameters) && size.channels != 3) {
            return std::string(label) +
                   " needs a colour image of three channels (red, green, "
                   "blue): it compares the colours of stars. This image "
                   "has " +
                   count(size.channels) + (size.channels == 1 ? " channel." : " channels.");
        }
        if (parameters.boolean("neutralise_background")) {
            const auto area = detail::background_area_in(size, parameters, label);
            if (const auto* problem = std::get_if<std::string>(&area)) {
                return *problem;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool asks_catalogue(const ParameterSet& parameters) const override {
        return fits(parameters);
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        Image output = input;
        // The process has no GPU implementation of its own: the colour balance and the neutral
        // background it ends with run on the CPU, so that its result is the same with a device.
        const auto on_cpu = [&](double from, double to) {
            ExecutionContext part = context.part(from, to);
            part.gpu = {};
            return part;
        };
        const auto apply = [&](const ParameterSet& given, const ExecutionContext& applying) {
            const bool neutralise = given.boolean("neutralise_background");
            const bool rectangle = neutralise && given.choice("background_area") == "rectangle";
            apply_colour_factors(
                output,
                {given.real("red_factor"), given.real("green_factor"), given.real("blue_factor")},
                neutralise && !rectangle, rectangle ? applying.part(0.0, 0.5) : applying);
            if (rectangle) {
                const Process& neutral = *find_process("neutral_background");
                auto background = neutral.default_parameters();
                for (const char* key :
                     {"background_area", "area_left", "area_top", "area_width", "area_height"}) {
                    background.set(key, given.value(key));
                }
                neutral.apply(output, background, applying.part(0.5, 1.0));
            }
        };
        if (!fits(parameters)) {
            apply(parameters, on_cpu(0.0, 0.99));
            return output;
        }
        // Process::apply makes sure there is a catalogue. Settled, the factors are given.
        Settlement settled = settle_with_catalogue(input, parameters, on_cpu(0.0, 0.9));
        if (settled.metadata) {
            output.metadata() = std::move(*settled.metadata);
        }
        apply(settled.parameters, on_cpu(0.9, 0.99));
        return output;
    }

    [[nodiscard]] Settlement settle_with_catalogue(const Image& image,
                                                   const ParameterSet& parameters,
                                                   const ExecutionContext& context) const override {
        CatalogueColourCalibration fit =
            fit_colour_to_catalogue(image, parameters, *context.catalogue, context);
        if (fit.refusal) {
            throw ProcessError(std::string(label) + ": " + *fit.refusal);
        }
        // The header keywords keep the solution found, and the settings the calibration used,
        // so that Broadband Star Colour knows the white the image's colours are relative to.
        ImageMetadata metadata = image.metadata();
        if (fit.solved) {
            apply_plate_solution(metadata, *fit.solved);
        }
        remember_calibration_settings(metadata, parameters);
        Settlement settled{.parameters = *fit.parameters, .metadata = std::move(metadata)};
        context.report_findings(std::make_shared<const CatalogueColourCalibration>(std::move(fit)));
        return settled;
    }
};

} // namespace

bool has_colour_index(const CatalogueSource& source) noexcept {
    return std::isfinite(source.g) && std::isfinite(source.bp) && std::isfinite(source.rp);
}

CatalogueColourSettings colour_settings_of(const ParameterSet& parameters) {
    check_own(parameters);
    const bool duo = parameters.declaration().identifier == duo_narrowband_identifier;
    CatalogueColourSettings settings =
        duo ? detail::duo_settings(parameters) : CatalogueColourSettings{};
    SpectralColourOptions& options = settings.options;
    options.photometry.search_radius = parameters.real("search_radius");
    options.photometry.aperture = parameters.real("aperture");
    options.photometry.annulus_inner =
        std::max(options.photometry.annulus_inner, options.photometry.aperture);
    options.photometry.annulus_outer =
        std::max(options.photometry.annulus_outer, options.photometry.annulus_inner + 2.0);
    options.photometry.saturation_level = parameters.real("saturation_level");
    settings.automatic_limit = parameters.choice("star_limit") != "magnitude";
    settings.magnitude_limit = settings.automatic_limit ? automatic_colour_magnitude_limit
                                                        : parameters.real("magnitude_limit");
    settings.solve_first = parameters.boolean("solve_first");
    if (duo) {
        return settings;
    }
    settings.camera = detail::chosen_camera(parameters);
    // With the typical star neutral the white reference only fills the report (its colour is
    // shown); a chosen one that is gone does not stop the calibration then.
    const bool typical = parameters.choice("white_point") == "typical_star";
    if (typical) {
        settings.white_reference = *find_curve(default_white_reference);
    } else {
        settings.white_reference =
            curve_named(parameters, "white_reference", CurveKind::white_reference);
    }
    options.fit.free_slope = parameters.boolean("free_slope");
    options.fit.rejection = parameters.real("rejection");
    options.fit.fewest_stars = static_cast<std::size_t>(parameters.integer("fewest_stars"));
    options.fit.largest_factor_error = parameters.real("largest_factor_error") / 100.0;
    options.fit.largest_slope = parameters.real("largest_slope");
    options.fit.normalisation = parameters.choice("normalisation") == "largest"
                                    ? FactorNormalisation::largest
                                    : FactorNormalisation::green;
    options.fit.white_point = typical ? WhitePoint::median_star : WhitePoint::reference;
    options.lowest_signal_to_noise = parameters.real("lowest_signal_to_noise");
    options.colour_index_stars = parameters.boolean("colour_index_stars");
    settings.most_stars = static_cast<std::size_t>(parameters.integer("most_stars"));
    settings.neutralise_background = parameters.boolean("neutralise_background");
    return settings;
}

CatalogueColourCalibration fit_colour_to_catalogue(const Image& image,
                                                   const ParameterSet& parameters,
                                                   const StarCatalogue& catalogue,
                                                   const ExecutionContext& context) {
    check_own(parameters);
    const Process& process = listed(parameters.declaration().identifier);
    const bool duo = parameters.declaration().identifier == duo_narrowband_identifier;
    if (const auto problem = process.check(parameters)) {
        throw ParameterError(*problem);
    }
    CatalogueColourCalibration result;
    const auto refuse = [&](std::string reason) {
        result.refusal = std::move(reason);
        return result;
    };
    if (!fits(parameters)) {
        if (duo) {
            return refuse("Choose Gaia photometry to fit the channel gains.");
        }
        return refuse("The factors are given (Factors: Given), so there is nothing to fit.");
    }
    if (const auto problem =
            process.check_for(parameters, {image.width(), image.height(), image.channels()})) {
        return refuse(*problem);
    }
    CatalogueColourSettings settings;
    std::optional<ParameterSet> kept;
    try {
        // A Gaia fit returns given factors. Capture imported Duo curves before
        // the catalogue query so the fit and a later refit use the same data.
        if (duo) {
            kept = process.declaration().settle_files(parameters, image.metadata());
        }
        settings = colour_settings_of(kept ? *kept : parameters);
    } catch (const ProcessError& error) {
        return refuse(error.what());
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    detail::CalibrationStars gathered = detail::gather_calibration_stars(
        image,
        detail::StarRequest{
            .magnitude_limit = settings.magnitude_limit,
            .automatic_limit = settings.automatic_limit,
            .most_stars = settings.most_stars,
            .colour_index_stars = settings.options.colour_index_stars,
            .solve_first = settings.solve_first,
            .fewest_stars = settings.options.fit.fewest_stars,
            .too_few_spectra_hint =
                duo ? "Use a catalogue with Gaia spectra or, for equal channel gains, "
                      "choose Sensor and filter only."
                    : ""},
        catalogue, context);
    result.warnings = std::move(gathered.warnings);
    result.solution = std::move(gathered.solution);
    result.solved = std::move(gathered.solved);
    result.magnitude_limit = gathered.magnitude_limit;
    result.catalogue_stars = gathered.catalogue_stars;
    result.field_stars = gathered.field_stars;
    result.spectrum_stars = gathered.spectrum_stars;
    result.colour_index_stars = gathered.colour_index_stars;
    result.stars = std::move(gathered.listed);
    if (gathered.refusal) {
        return refuse(std::move(*gathered.refusal));
    }
    const std::vector<SpectralStar>& stars = gathered.stars;
    const std::string& ended = gathered.ended;
    const bool spectra_failed = gathered.spectra_failed;

    try {
        result.report = calibrate_colour_from_spectra(image, gaia_xp_wavelengths(), stars,
                                                      settings.camera, settings.white_reference,
                                                      settings.options, context.part(0.4, 1.0));
    } catch (const CurveError& error) {
        // Curves that give no signal on the grid of the spectra, such as a narrowband filter
        // beyond 1020 nm.
        return refuse(std::string("The curves cannot be used: ") + error.what());
    }
    const ColourFitResult& fit = result.report.fit;
    result.warnings.insert(result.warnings.end(), fit.warnings.begin(), fit.warnings.end());
    if (result.spectrum_stars == 0 && !spectra_failed) {
        result.warnings.push_back(
            "No star in the image has a spectrum in the catalogue, so every star was calibrated "
            "as a black body of the temperature its colour index BP - RP gives. The factors are "
            "less exact than with spectra.");
    }
    if (!duo) {
        if (auto caution = channel_caution(parameters)) {
            result.warnings.push_back(std::move(*caution));
        }
    }
    // A line far from slope 1 is what a stretched image gives: the brighter colour grows
    // slower than the light.
    const std::array<const char*, 2> colours{"red over green", "blue over green"};
    for (std::size_t colour = 0; colour < 2; ++colour) {
        const ColourLine& line = fit.lines[colour];
        if (line.used > 0 && !line.slope_fixed && std::isfinite(line.slope) &&
            std::abs(std::log(line.slope)) > std::log(1.15)) {
            result.warnings.push_back(
                std::string("The measured colours (") + colours[colour] +
                ") follow the expected ones with a slope of " + fixed(line.slope, 2) +
                " instead of 1: the image may be stretched, or the curves may not describe "
                "the camera. The calibration needs a linear image.");
        }
    }
    for (const std::string& warning : result.warnings) {
        context.report_caution(warning);
    }
    if (fit.refusal) {
        return refuse(ended.empty() ? *fit.refusal : *fit.refusal + " " + ended);
    }
    result.factors = fit.factors;
    if (duo) {
        if (auto warning = detail::balance_duo(image, parameters, result.factors, context)) {
            context.report_caution(*warning);
            result.warnings.push_back(std::move(*warning));
        }
    }
    result.parameters = with_fitted_factors(kept ? *kept : parameters, result.factors);
    context.report_message(colour_calibration_summary(result));
    return result;
}

ParameterSet with_fitted_factors(const ParameterSet& settings,
                                 const std::array<double, 3>& factors) {
    check_own(settings);
    ParameterSet parameters = settings;
    parameters.set("factors", std::string("given"));
    parameters.set("red_factor", factors[0]);
    parameters.set("green_factor", factors[1]);
    parameters.set("blue_factor", factors[2]);
    return parameters;
}

void remember_calibration_settings(ImageMetadata& metadata, const ParameterSet& settings) {
    check_own(settings);
    if (settings.declaration().identifier == colour_calibration_identifier) {
        remember_calibration(metadata, remembered_settings(settings));
    }
}

std::string colour_calibration_summary(const CatalogueColourCalibration& fit) {
    if (fit.refusal) {
        return *fit.refusal;
    }
    const ColourFitResult& result = fit.report.fit;
    const double scatter = std::max(result.lines[0].scatter, result.lines[1].scatter) * 100.0;
    const std::size_t asked = fit.spectrum_stars + fit.colour_index_stars;
    std::string summary = "Factors red " + fixed(fit.factors[0], 4) + ", green " +
                          fixed(fit.factors[1], 4) + ", blue " + fixed(fit.factors[2], 4) +
                          " from " + count(result.used) + " stars (" + count(result.rejected) +
                          " rejected, " + count(asked - result.used - result.rejected) +
                          " left out) with a scatter of " + fixed(scatter, 1) + " %.";
    const std::size_t spectra = fit.report.spectrum_used;
    const std::size_t colours = fit.report.colour_index_used;
    const std::string how = fit.report.colour_index.relation.fitted
                                ? "through their colour index BP - RP and the relation the "
                                  "stars with a spectrum show"
                                : "as black bodies of the temperature of their colour index "
                                  "BP - RP";
    if (colours == 0) {
        summary += " All of them had a spectrum.";
    } else if (spectra == 0) {
        summary +=
            " None of them had a spectrum: all were calibrated " + how + ", which is less exact.";
    } else {
        summary += " " + count(spectra) + " had a spectrum, " + count(colours) +
                   (colours == 1 ? " was" : " were") + " calibrated " + how + ".";
    }
    return summary;
}

namespace processes {

std::unique_ptr<Process> make_spectrophotometric_colour_calibration() {
    return std::make_unique<SpectrophotometricColourCalibration>();
}

} // namespace processes

} // namespace starbench
