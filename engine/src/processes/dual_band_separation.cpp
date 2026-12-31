// SPDX-License-Identifier: GPL-3.0-or-later

// dual_band_separation: separates H-alpha and O III in a linear colour image taken through a
// dual-band filter and puts them back as a colour image, H-alpha in red and O III in green and
// blue (starbench/dual_band.h, where the method and its sources are named; channels/dual_band.cpp
// computes it). The same parameters give the two lines as images of their own
// (separate_dual_band), which the command line, Python and the program offer beside the process.

#include <starbench/dual_band.h>

#include "process/credits.h"
#include "processes/camera_description.h"
#include "processes/curve_choices.h"
#include "processes/kept_curves.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/process.h>
#include <starbench/result_metadata.h>
#include <starbench/spectral_curves.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

constexpr const char* label = "Dual-Band Separation";

using detail::bandwidth_parameter;
using detail::camera_colour;
using detail::camera_not_known;
using detail::CurveList;
using detail::keepable_curve_choice;
using detail::shown_with;
using detail::used_with;
using detail::wavelength_parameter;

/// The option of the camera described by a curve for each channel and the sensor, as earlier
/// versions described it; their settings that name those curves mean it.
constexpr const char* camera_curves = "curves";

RealParameter coefficient(double default_value) {
    return RealParameter{.default_value = default_value,
                         .minimum = 0.0,
                         .maximum = 10.0,
                         .step = 0.001,
                         .scale = ControlScale::linear,
                         .unit = "",
                         .decimals = 4};
}

RealParameter channel_factor() {
    return RealParameter{.default_value = 1.0,
                         .minimum = 0.01,
                         .maximum = 100.0,
                         .step = 0.001,
                         .scale = ControlScale::logarithmic,
                         .unit = "",
                         .decimals = 4};
}

constexpr std::array<const char*, 6> coefficient_names{"red_ha",   "green_ha",   "blue_ha",
                                                       "red_oiii", "green_oiii", "blue_oiii"};

void check_own(const ParameterSet& parameters) {
    if (parameters.declaration().identifier != dual_band_identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + std::string(dual_band_identifier));
    }
}

// Both dual-band processes can reopen a step and opt into newly imported curves.
std::vector<detail::KeptCurve> kept_for_choices(const ParameterSet& parameters) {
    if (parameters.declaration().identifier != duo_narrowband_identifier) {
        check_own(parameters);
    }
    auto kept = detail::kept_curves_of(parameters);
    std::erase_if(kept, [&](const detail::KeptCurve& curve) {
        const auto* declared = parameters.declaration().find_parameter(curve.parameter);
        return !declared || declared->type() != ParameterType::choice ||
               parameters.choice(curve.parameter) != curve.value;
    });
    return kept;
}

/// The curves the parameters of a matrix from curves choose, kept or available now.
DualBandCurves curves_of(const ParameterSet& parameters, detail::CurveLookup& lookup);

/// The choices of curves, and of the colour sensor, of the process.
constexpr std::array<std::string_view, 6> curve_parameters{
    "glass", "sensor", "red_filter", "green_filter", "blue_filter", "filter_curve"};
constexpr std::array<std::string_view, 1> sensor_parameters{"colour_sensor"};

ProcessDeclaration dual_band_declaration() {
    ProcessDeclaration d;
    d.identifier = std::string(dual_band_identifier);
    d.label = label;
    d.summary = "Separates H-alpha and O III in a linear colour image taken through a dual-band "
                "filter, with the crosstalk of the camera's channels taken off, and puts H-alpha "
                "into red and O III into green and blue.";
    d.description =
        "A colour camera behind a dual-band filter records H-alpha mostly in red and O III "
        "mostly in green and blue, but every channel sees some of both lines, because the "
        "colour filters of the sensor overlap. This process works out how much of each line "
        "each channel sees, from the curves of the camera's red, green and blue pixels and of "
        "the filter at the lines' wavelengths (or from six coefficients), and solves every "
        "pixel for the two lines: a least-squares fit of all three channels, each weighted by "
        "its measured noise, after each channel's background level is taken off. The result "
        "says how much noise the separation costs, and the process refuses curves that cannot "
        "tell the lines apart.\n"
        "\n"
        "The result is a colour image with H-alpha in red and O III in green and blue (HOO), "
        "both lines on one scale: their ratio is that of the lines' light in front of the "
        "filter. Result: Open the lines as new images in the window (or 'starbench-cli "
        "separate-dual-band', starbench.separate_dual_band) gives the two lines as one-channel "
        "images instead, with "
        "their filters in the header, for Combine Channels, Pixel Math or Linear Fit (to bring "
        "O III to the level of H-alpha, fit one to the other).\n"
        "\n"
        "Use it on the linear image after gradient removal and before any stretch. Debayer "
        "with the method superpixel or bilinear if you can: RCD and VNG interpolate across the "
        "channels and mix their noise, which the result warns about.\n"
        "\n"
        "Camera: as in the colour calibration, the colour camera's sensor by maker and model, "
        "which stands for the curves of its red, green and blue pixels, and the protective "
        "glass in front of it; or a curve for each channel and the sensor's efficiency. "
        "Dual-band filter: its two bands by "
        "centre and width, or its curve. Light of H-beta, where the filter passes it, counts as "
        "H-alpha's at the Balmer decrement; the [N II] lines beside H-alpha count as H-alpha. "
        "The light of stars passes the same two bands and stays in the band it passes, as with "
        "a mono camera and two filters. An image whose channels were multiplied by factors "
        "since (a colour calibration) needs them under Red, Green and Blue factor; the window "
        "takes them, with the curves, from the image's colour calibration.\n"
        "\n"
        "Coefficients gives the six responses directly. Their defaults take each line from its "
        "own channels only, H-alpha from red and O III from green and blue, without the "
        "crosstalk: the plain assignment, but with green and blue weighted by their noise. "
        "Choose the camera's curves to take the crosstalk off as well.";
    d.credits = {detail::veralux_credit(CreditKind::idea, "VeraLux Alchemy")};
    d.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures the whole image.
    d.reduced_preview = ReducedPreview::full;
    d.keeps_linearity = true;

    d.parameters = {
        ParameterDeclaration{
            .identifier = "matrix",
            .label = "Mixing",
            .help = "Where the response of each channel to each line comes from: the curves of "
                    "the camera with the filter by its two bands or by its curve, or six "
                    "coefficients given directly.",
            .kind = ChoiceParameter{.options = {{.identifier = "filter_bands",
                                                 .label = "Curves, filter by its bands",
                                                 .help = "The camera's curves and a filter of "
                                                         "two bands of a centre and width."},
                                                {.identifier = "filter_curve",
                                                 .label = "Curves, filter as a curve",
                                                 .help = "The camera's curves and the filter's "
                                                         "own transmission curve."},
                                                {.identifier = "coefficients",
                                                 .label = "Coefficients",
                                                 .help = "The response of red, green and blue "
                                                         "to each line, given as numbers; by "
                                                         "default each line in its own "
                                                         "channels only."}},
                                    .default_value = "coefficients"}},
        ParameterDeclaration{
            .identifier = "camera",
            .label = "Kind of camera",
            .help = "How the colour camera is described: not known (the ideal bands), by its "
                    "sensor, or by a curve for each channel and the sensor's efficiency. Used "
                    "with Mixing: Curves.",
            .kind =
                ChoiceParameter{
                    .options = {detail::not_known_camera_option(),
                                detail::colour_camera_option(),
                                {.identifier = camera_curves,
                                 .label = "Curves of each channel",
                                 .help = "The sensor's efficiency and a curve for each "
                                         "channel, such as imported ones."}},
                    .default_value = camera_not_known,
                    .implied_by = {ImpliedOption{
                        .option = camera_curves,
                        .by = {"sensor", "red_filter", "green_filter", "blue_filter"}}}},
            .used_when = shown_with("matrix", {"filter_bands", "filter_curve"}),
            .group = "Camera"},
        ParameterDeclaration{
            .identifier = "colour_sensor",
            .label = "Sensor",
            .help = std::string("The colour camera's sensor, by maker and model: one choice for "
                                "the curves of its red, green and blue pixels. ") +
                    detail::colour_sensor_curves_note + " Used with Kind of camera: Colour camera.",
            .kind = detail::keepable_colour_sensor_choice(),
            .used_when = shown_with("camera", {camera_colour}),
            .group = "Camera"},
        ParameterDeclaration{
            .identifier = "glass",
            .label = "Protective glass",
            .help = "The window in front of the sensor: clear (anti-reflection coated only), a "
                    "UV/IR cut window (400 to 700 nm), or a camera's built-in filter. Used with "
                    "Kind of camera: Colour camera and Curves of each channel.",
            .kind = keepable_curve_choice(CurveList::glass, detail::no_filter),
            .used_when = shown_with("camera", {camera_colour, camera_curves}),
            .group = "Camera"},
        ParameterDeclaration{
            .identifier = "sensor",
            .label = "Sensor efficiency",
            .help = "The quantum efficiency of the sensor: Not known (flat) for channel curves "
                    "that include it. Used with Kind of camera: Curves of each channel.",
            .kind = keepable_curve_choice(CurveList::sensor, "flat_qe"),
            .used_when = shown_with("camera", {camera_curves}),
            .group = "Camera"},
        ParameterDeclaration{.identifier = "red_filter",
                             .label = "Red channel",
                             .help = "The response of the camera's red pixels. Used with "
                                     "Kind of camera: Curves of each channel.",
                             .kind = keepable_curve_choice(CurveList::red, "ideal_red"),
                             .used_when = shown_with("camera", {camera_curves}),
                             .group = "Camera"},
        ParameterDeclaration{.identifier = "green_filter",
                             .label = "Green channel",
                             .help = "The response of the camera's green pixels. Used with "
                                     "Kind of camera: Curves of each channel.",
                             .kind = keepable_curve_choice(CurveList::green, "ideal_green"),
                             .used_when = shown_with("camera", {camera_curves}),
                             .group = "Camera"},
        ParameterDeclaration{.identifier = "blue_filter",
                             .label = "Blue channel",
                             .help = "The response of the camera's blue pixels. Used with "
                                     "Kind of camera: Curves of each channel.",
                             .kind = keepable_curve_choice(CurveList::blue, "ideal_blue"),
                             .used_when = shown_with("camera", {camera_curves}),
                             .group = "Camera"},
        ParameterDeclaration{.identifier = "ha_centre",
                             .label = "H-alpha centre",
                             .help =
                                 "The centre of the filter's H-alpha band (H-alpha: 656.28 nm).",
                             .kind = wavelength_parameter(h_alpha_wavelength),
                             .used_when = used_with("matrix", {"filter_bands"}),
                             .group = "Dual-Band Filter"},
        ParameterDeclaration{.identifier = "ha_width",
                             .label = "H-alpha width",
                             .help = "The full width of the filter's H-alpha band.",
                             .kind = bandwidth_parameter(),
                             .used_when = used_with("matrix", {"filter_bands"}),
                             .group = "Dual-Band Filter"},
        ParameterDeclaration{
            .identifier = "oiii_centre",
            .label = "O III centre",
            .help = "The centre of the filter's O III band ([O III]: 500.68 nm; a band that "
                    "reaches 495.89 nm passes the weaker line too).",
            .kind = wavelength_parameter(oiii_wavelength),
            .used_when = used_with("matrix", {"filter_bands"}),
            .group = "Dual-Band Filter"},
        ParameterDeclaration{.identifier = "oiii_width",
                             .label = "O III width",
                             .help = "The full width of the filter's O III band.",
                             .kind = bandwidth_parameter(),
                             .used_when = used_with("matrix", {"filter_bands"}),
                             .group = "Dual-Band Filter"},
        ParameterDeclaration{
            .identifier = "filter_curve",
            .label = "Filter curve",
            .help = "The transmission curve of the dual-band filter, by maker and model, or one "
                    "imported from its maker's data sheet.",
            .kind = keepable_curve_choice(CurveList::front_filter, "ideal_luminance"),
            .used_when = used_with("matrix", {"filter_curve"}),
            .group = "Dual-Band Filter"},
        ParameterDeclaration{.identifier = "red_ha",
                             .label = "Red, H-alpha",
                             .help = "The response of the red channel to H-alpha.",
                             .kind = coefficient(1.0),
                             .used_when = used_with("matrix", {"coefficients"}),
                             .group = "Coefficients"},
        ParameterDeclaration{.identifier = "green_ha",
                             .label = "Green, H-alpha",
                             .help = "The response of the green channel to H-alpha.",
                             .kind = coefficient(0.0),
                             .used_when = used_with("matrix", {"coefficients"}),
                             .group = "Coefficients"},
        ParameterDeclaration{.identifier = "blue_ha",
                             .label = "Blue, H-alpha",
                             .help = "The response of the blue channel to H-alpha.",
                             .kind = coefficient(0.0),
                             .used_when = used_with("matrix", {"coefficients"}),
                             .group = "Coefficients"},
        ParameterDeclaration{.identifier = "red_oiii",
                             .label = "Red, O III",
                             .help = "The response of the red channel to O III.",
                             .kind = coefficient(0.0),
                             .used_when = used_with("matrix", {"coefficients"}),
                             .group = "Coefficients"},
        ParameterDeclaration{.identifier = "green_oiii",
                             .label = "Green, O III",
                             .help = "The response of the green channel to O III.",
                             .kind = coefficient(1.0),
                             .used_when = used_with("matrix", {"coefficients"}),
                             .group = "Coefficients"},
        ParameterDeclaration{.identifier = "blue_oiii",
                             .label = "Blue, O III",
                             .help = "The response of the blue channel to O III.",
                             .kind = coefficient(1.0),
                             .used_when = used_with("matrix", {"coefficients"}),
                             .group = "Coefficients"},
        ParameterDeclaration{
            .identifier = "red_factor",
            .label = "Red factor",
            .help = "The factor the red channel was multiplied by after the exposure, such as "
                    "by a colour calibration; 1 for an image as it was taken.",
            .kind = channel_factor(),
            .advanced = true,
            .used_when = used_with("matrix", {"filter_bands", "filter_curve"}),
            .group = "Channel Factors",
            .of_image = true},
        ParameterDeclaration{
            .identifier = "green_factor",
            .label = "Green factor",
            .help = "The factor the green channel was multiplied by after the exposure.",
            .kind = channel_factor(),
            .advanced = true,
            .used_when = used_with("matrix", {"filter_bands", "filter_curve"}),
            .group = "Channel Factors",
            .of_image = true},
        ParameterDeclaration{
            .identifier = "blue_factor",
            .label = "Blue factor",
            .help = "The factor the blue channel was multiplied by after the exposure.",
            .kind = channel_factor(),
            .advanced = true,
            .used_when = used_with("matrix", {"filter_bands", "filter_curve"}),
            .group = "Channel Factors",
            .of_image = true},
        ParameterDeclaration{
            .identifier = "balmer_decrement",
            .label = "Balmer decrement",
            .help = "H-alpha over H-beta, for a filter that passes H-beta (486.1 nm), whose "
                    "light then counts as H-alpha's: 2.86 for a nebula without dust in front of "
                    "it, more with dust.",
            .kind = RealParameter{.default_value = default_balmer_decrement,
                                  .minimum = 1.5,
                                  .maximum = 20.0,
                                  .step = 0.01,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
            .used_when = used_with("matrix", {"filter_bands", "filter_curve"})},
        ParameterDeclaration{
            .identifier = "pedestal",
            .label = "Background level",
            .help = "Where the background of both results ends up, in units of the larger of "
                    "their noises: 5 keeps hardly a background sample below 0, 0 leaves it at "
                    "0. Nothing is clipped either way.",
            .kind = RealParameter{.default_value = 5.0,
                                  .minimum = 0.0,
                                  .maximum = 100.0,
                                  .step = 0.5,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true},
        ParameterDeclaration{
            .identifier = "ceiling",
            .label = "Ceiling",
            .help = "Samples brighter than this never count as background. Leave it at 1 "
                    "unless the nebula fills most of the frame; then set it just above the "
                    "brightness of the sky between the stars.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.00001,
                                  .maximum = 1.0,
                                  .step = 0.00001,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 5},
            .advanced = true},
        detail::kept_curves_parameter(),
    };
    // The imported curves the matrix reads are kept with the parameters of a step or an
    // adjustment layer (processes/kept_curves.h).
    d.settle_files = [](const ParameterSet& parameters, const ImageMetadata& /*metadata*/) {
        detail::CurveLookup lookup(parameters);
        if (parameters.choice("matrix") != "coefficients") {
            (void)curves_of(parameters, lookup);
        }
        return lookup.settled();
    };
    return d;
}

std::string size_problem(std::size_t channels) {
    return std::string(label) +
           " needs a colour image of three channels (red, green, blue) from a colour camera "
           "behind a dual-band filter; this image has " +
           std::to_string(channels) +
           (channels == 1 ? " channel. A mono camera takes each line through its own filter "
                            "and needs no separation."
                          : " channels.");
}

class DualBandSeparationProcess final : public Process {
  public:
    DualBandSeparationProcess() : Process(dual_band_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const std::string& matrix = parameters.choice("matrix");
        if (matrix == "filter_bands") {
            const double oiii_high =
                parameters.real("oiii_centre") + 0.5 * parameters.real("oiii_width");
            const double ha_low = parameters.real("ha_centre") - 0.5 * parameters.real("ha_width");
            if (!(oiii_high < ha_low)) {
                return "The O III band must lie below the H-alpha band, without overlapping it: "
                       "lower O III centre or width, or raise H-alpha centre.";
            }
        } else if (matrix == "coefficients") {
            const auto zero = [&](std::size_t first) {
                return parameters.real(coefficient_names[first]) == 0.0 &&
                       parameters.real(coefficient_names[first + 1]) == 0.0 &&
                       parameters.real(coefficient_names[first + 2]) == 0.0;
            };
            if (zero(0)) {
                return "At least one channel must see H-alpha: give a coefficient above 0.";
            }
            if (zero(3)) {
                return "At least one channel must see O III: give a coefficient above 0.";
            }
        }
        // A choice that names a curve neither available nor kept, used now or not.
        if (std::optional<std::string> missing =
                detail::missing_curve(parameters, curve_parameters, sensor_parameters)) {
            return missing;
        }
        // The matrix itself: a line no channel sees, or channels that see both lines in (nearly)
        // the same ratio, are refused before the image is measured. The noise of the image
        // changes the amplification a little; solve_dual_band checks it again with the weights.
        std::optional<DualBandMatrix> mixing;
        try {
            mixing = dual_band_matrix_of(parameters);
        } catch (const ProcessError& error) {
            return std::string(error.what());
        }
        const std::array<double, 2> amplification = dual_band_amplification(*mixing);
        const double worst = std::max(amplification[0], amplification[1]);
        if (!(worst < largest_dual_band_amplification)) {
            return "The channels see H-alpha and O III in nearly the same ratio, so they cannot "
                   "be told apart: check the sensor's and the filter's curves (or the "
                   "coefficients).";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& /*parameters*/,
                                                        const ImageSize& size) const override {
        if (size.channels != 3) {
            return size_problem(size.channels);
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const DualBandMatrix matrix = dual_band_matrix_of(parameters);
        auto solution = std::make_shared<const DualBandSolution>(solve_dual_band(
            input, matrix, dual_band_options_of(parameters), context.part(0.0, 0.7)));
        for (const std::string& sentence : dual_band_report(*solution)) {
            context.report_message(sentence);
        }
        const std::array<Image, 2> lines =
            apply_dual_band(input, *solution, context.part(0.7, 0.95));
        context.report_findings(solution);
        Image output = Image::uninitialized(input.width(), input.height(), 3);
        output.metadata() = input.metadata();
        const std::array<std::size_t, 3> sources{0, 1, 1};
        for (std::size_t c = 0; c < 3; ++c) {
            const std::span<const float> plane = lines[sources[c]].plane(0);
            std::copy(plane.begin(), plane.end(), output.plane(c).begin());
        }
        return output;
    }
};

void set_filter(ImageMetadata& metadata, const std::string& filter) {
    std::erase_if(metadata.keywords,
                  [](const HeaderKeyword& keyword) { return keyword.name == "FILTER"; });
    metadata.keywords.push_back({"FILTER", filter, "Separated from a dual-band image"});
}

DualBandCurves curves_of(const ParameterSet& parameters, detail::CurveLookup& lookup) {
    DualBandCurves curves;
    const std::string& camera = parameters.choice("camera");
    if (camera == camera_curves) {
        curves.sensor = lookup.curve("sensor", CurveKind::sensor);
        curves.channels = {lookup.curve("red_filter", CurveKind::filter),
                           lookup.curve("green_filter", CurveKind::filter),
                           lookup.curve("blue_filter", CurveKind::filter)};
    } else {
        curves.sensor = *find_curve("flat_qe");
        curves.channels =
            camera == camera_colour ? lookup.colour_sensor("colour_sensor") : detail::ideal_bands();
    }
    if (camera != camera_not_known) {
        if (std::optional<Curve> glass = lookup.optional_filter("glass")) {
            curves.glass = std::move(*glass);
        }
    }
    if (parameters.choice("matrix") == "filter_curve") {
        curves.filter = lookup.curve("filter_curve", CurveKind::filter);
    } else {
        try {
            curves.filter =
                dual_band_filter(parameters.real("ha_centre"), parameters.real("ha_width"),
                                 parameters.real("oiii_centre"), parameters.real("oiii_width"));
        } catch (const CurveError& error) {
            throw ParameterError(error.what());
        }
    }
    curves.balmer_decrement = parameters.real("balmer_decrement");
    curves.channel_factors = {parameters.real("red_factor"), parameters.real("green_factor"),
                              parameters.real("blue_factor")};
    return curves;
}

} // namespace

namespace processes {

std::unique_ptr<Process> make_dual_band_separation() {
    return std::make_unique<DualBandSeparationProcess>();
}

} // namespace processes

DualBandMatrix dual_band_matrix_of(const ParameterSet& parameters) {
    check_own(parameters);
    const std::string& matrix = parameters.choice("matrix");
    if (matrix == "coefficients") {
        std::array<std::array<double, 2>, 3> coefficients{};
        for (std::size_t c = 0; c < 3; ++c) {
            coefficients[c] = {parameters.real(coefficient_names[c]),
                               parameters.real(coefficient_names[c + 3])};
        }
        return dual_band_matrix(coefficients);
    }
    detail::CurveLookup lookup(parameters);
    return dual_band_matrix(curves_of(parameters, lookup));
}

std::vector<KeptDualBandCurve> kept_dual_band_curves(const ParameterSet& parameters) {
    constexpr std::array<const char*, 3> channels{"red", "green", "blue"};
    std::vector<KeptDualBandCurve> curves;
    for (const detail::KeptCurve& kept : kept_for_choices(parameters)) {
        KeptDualBandCurve curve{.parameter = kept.parameter,
                                .identifier = kept.curve.identifier(),
                                .name = kept.curve.name(),
                                .channel = kept.channel ? channels.at(*kept.channel) : "",
                                .state = KeptCurveState::gone};
        if (const std::optional<Curve> now = find_curve(kept.curve.identifier())) {
            // The pixels depend on the points alone; a new name or source note is no change.
            const bool same = now->kind() == kept.curve.kind() &&
                              std::ranges::equal(now->points(), kept.curve.points());
            curve.state = same ? KeptCurveState::same : KeptCurveState::differs;
        }
        curves.push_back(std::move(curve));
    }
    return curves;
}

ParameterSet with_imported_curves(const ParameterSet& parameters) {
    std::vector<detail::KeptCurve> kept = kept_for_choices(parameters);
    const std::vector<KeptDualBandCurve> states = kept_dual_band_curves(parameters);
    // CurveLookup reads a colour sensor as a unit. Replace all three channels
    // when any differs, or keep all three when any is missing.
    const auto replace = [&](const detail::KeptCurve& curve) {
        bool differs = false;
        for (const auto& state : states) {
            if (state.parameter != curve.parameter) {
                continue;
            }
            if (state.state == KeptCurveState::gone) {
                return false;
            }
            differs = differs || state.state == KeptCurveState::differs;
        }
        return differs;
    };
    if (std::erase_if(kept, replace) == 0) {
        return parameters;
    }
    ParameterSet result = parameters;
    if (parameters.declaration().identifier == duo_narrowband_identifier) {
        // The new curves have the same identifiers but a different physical response.
        result.set("kept_response", std::string{});
    }
    result.set(detail::kept_curves_identifier,
               detail::kept_curves_text(std::move(kept), parameters.declaration()));
    return result;
}

DualBandOptions dual_band_options_of(const ParameterSet& parameters) {
    check_own(parameters);
    return DualBandOptions{.pedestal = parameters.real("pedestal"),
                           .tolerance = 3.0,
                           .ceiling = parameters.real("ceiling")};
}

DualBandSeparation separate_dual_band(const Image& colour, std::string_view name,
                                      const ParameterSet& parameters,
                                      const ExecutionContext& context) {
    check_own(parameters);
    const Process& process = *find_process(dual_band_identifier);
    if (const auto problem = process.check(parameters)) {
        throw ParameterError(*problem);
    }
    if (colour.channels() != 3) {
        throw ProcessError("'" + std::string(name) + "': " + size_problem(colour.channels()));
    }
    const DualBandMatrix matrix = dual_band_matrix_of(parameters);
    DualBandSolution solution =
        solve_dual_band(colour, matrix, dual_band_options_of(parameters), context.part(0.0, 0.7));
    std::array<Image, 2> lines = apply_dual_band(colour, solution, context.part(0.7, 1.0));
    constexpr std::array<const char*, 2> filters{"Ha", "OIII"};
    constexpr std::array<const char*, 2> words{"H-alpha", "O III"};
    for (std::size_t k = 0; k < 2; ++k) {
        ImageMetadata metadata = result_metadata(colour);
        set_filter(metadata, filters[k]);
        metadata.keywords.push_back({"HISTORY", std::monostate{},
                                     std::string("Starbench separate_dual_band: ") + words[k] +
                                         " of " + std::string(name)});
        lines[k].metadata() = std::move(metadata);
    }
    return DualBandSeparation{.h_alpha = std::move(lines[0]),
                              .oiii = std::move(lines[1]),
                              .solution = std::move(solution)};
}

} // namespace starbench
