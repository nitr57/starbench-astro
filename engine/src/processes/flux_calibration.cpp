// SPDX-License-Identifier: GPL-3.0-or-later

// flux_calibration: how much light one unit of the samples of a plate-solved linear image stands
// for in each channel, measured on the stars of its field whose spectra the Gaia DR3 catalogue
// gives through the image's filter and sensor curves, and recorded in the header
// (starbench/flux_scale.h; docs/processes/flux_calibration.md).
//
// The stars are asked for as the colour calibration asks for them (processes/calibration_stars.h)
// and the camera is described by the same parameters, so that the curves, the header's
// suggestions and the import of curves are those of that calibration; a one-channel image has
// one filter (a curve or a narrowband line) of its own. The measurement is
// measure_flux_scale (spectra/flux_scale.cpp).
//
// The process has two forms, as the colour calibration has: "fit" asks the catalogue, and
// settles into "given", which holds what was measured (measured_scale) and writes it into the
// header without the catalogue, so that a step of the history replays offline and after a curve
// was removed. It changes no sample unless Samples asks to scale them to janskys per square
// arcsecond.
//
// Sources. Read as well, nothing taken: Pleiades
// Astrophoto, PixInsight forum, thread "The New MultiscaleGradientCorrection Tool", posts by
// V. Peris (2024-11-30) and J. Conejero (2024-12-05),
// https://pixinsight.com/forum/index.php?threads/the-new-multiscalegradientcorrection-tool.24528/.
// For the Gaia BP/RP flux scale see P. Montegriffo et al., A&A 674 (2023), A3.
// The unit, the AB zero point and the keywords follow
// ESO, Science Data Products Standard, ESO-044286 version 8, 2022, section 5,
// https://www.eso.org/sci/observing/phase3/p3sdpstd.pdf, and the photometry keywords of the
// Hubble Space Telescope (PHOTPLAM, PHOTMODE; STScI, ACS "Zeropoints",
// https://www.stsci.edu/hst/instrumentation/acs/data-analysis/zeropoints); the derivation is in
// docs/methods/flux-scale.md.

#include <starbench/flux_scale.h>

#include "processes/calibration_stars.h"
#include "processes/camera_description.h"
#include "processes/curve_choices.h"
#include "processes/kept_curves.h"
#include "text/number_text.h"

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
#include <string_view>
#include <utility>
#include <vector>

namespace starbench {

namespace {

constexpr const char* label = "Flux Calibration";

using detail::camera_colour;
using detail::camera_mono;
using detail::camera_not_known;
using detail::CurveList;
using detail::no_filter;
using detail::shown_with;
using detail::used_with;

const std::array<const char*, 3> colour_names{"red", "green", "blue"};

std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    return stream.str();
}

std::string count(std::size_t value) {
    return detail::integer_text(static_cast<std::int64_t>(value));
}

/// A number written so that it reads back as the same double.
std::string exact(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(17) << value;
    return stream.str();
}

ProcessDeclaration flux_declaration() {
    ProcessDeclaration d;
    d.identifier = std::string(flux_calibration_identifier);
    d.label = label;
    d.summary = "Measures how much light one unit of a linear, plate-solved image stands for in "
                "each channel, from the stars of its field whose spectra the Gaia catalogue "
                "knows, and records it in the header.";
    d.description =
        "Flux calibration puts images on one physical scale: images of the same field from "
        "other telescopes, cameras, exposures and nights, or the fields of a mosaic. It asks "
        "the star catalogue (Gaia DR3) for the stars of the image's field and their measured "
        "spectra, finds them through the image's astrometric solution, measures their light in "
        "each channel, and compares it with what each spectrum gives through the camera's "
        "curves. A robust fit gives one factor per channel: how many janskys a star whose "
        "samples sum to 1 has, as the mean flux density over the channel's passband above the "
        "atmosphere. The header keeps it as an AB zero point per data unit (PHOTZP, or "
        "PHOTZP_R, PHOTZP_G and PHOTZP_B for a colour image) with its error, the pivot "
        "wavelength, the passband, the catalogue and the pixel scale; the samples stay as "
        "they are.\n"
        "\n"
        "Everything between the sky and the samples is in the factor: the exposure time, the "
        "aperture, the transmission of the optics, the efficiency and gain of the camera, and "
        "the extinction and transparency of the night's air. That is why no header keyword "
        "needs to be right, and why two frames of one field can be compared through it: their "
        "factors differ by what differed between them. The surface brightness of a sample "
        "value v is ZP - 2.5 log10(v / s^2) mag/arcsec^2 for pixels of s arcseconds; Statistics "
        "shows it for the image's median, the brightness of its sky, while the background has "
        "not been taken off.\n"
        "\n"
        "A colour image from a colour camera gets a factor for each of its channels; a mono "
        "image one through its filter. Through a narrowband filter the factor comes from the "
        "stars' continuum within the filter's band: it gives the mean flux density of light "
        "spread over the band, not the flux of an emission line, which needs the band's width "
        "as well (the line's flux is about the factor times the samples times the band's "
        "effective width in frequency). Stars without a spectrum take part through their G "
        "magnitude and colour, tied to the field's stars with a spectrum.\n"
        "\n"
        "It needs a linear image with an astrometric solution (Plate Solve, or Solve first) "
        "and the star catalogue. A stretched image is refused: its bright stars fall behind "
        "the faint ones. Saturated, blended and doubtful stars are left out, and stars far "
        "from the fit are rejected; the result says how many. The light outside each star's "
        "aperture is measured on the brightest single stars and added. A step of the history "
        "keeps what was measured (Measurement: Given), so it replays without the catalogue; a "
        "process icon measures anew on each image. A step that changes the scale of the "
        "samples afterwards (colour balance, colour calibration, a stretch, curves) would make "
        "the recorded factors wrong, so it removes them from the header and the console says "
        "so; undo brings them back. Calibrate the flux after such steps, while the image is "
        "still linear.\n"
        "\n"
        "Samples: Scale to Jy/arcsec^2 multiplies each channel by its factor over the area of "
        "a pixel, so that the samples are surface brightness in janskys per square arcsecond "
        "(BUNIT), the same on every image calibrated so. Their values become small (a dark sky "
        "is about 0.00001); the stretches find them from the median. The channels of a colour "
        "image then hold the colour of the light itself, white being a flat spectrum in "
        "frequency.";
    d.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures single stars against the catalogue.
    d.reduced_preview = ReducedPreview::full;
    d.keeps_linearity = true;
    // It writes the flux calibration, and where it scales the samples, the zero points of the
    // scaled ones.
    d.keeps_flux_scale = true;
    d.uses_catalogue = true;
    // The world coordinates (or the pointing to solve from), the time of the observation, and
    // the pixel scale written into the header.
    d.reads_metadata = true;

    const ParameterCondition fitting = used_with("measurement", {"fit"});
    // What the step does with the samples comes first, before the sections.
    d.parameters = {
        ParameterDeclaration{
            .identifier = "sample_scale",
            .label = "Samples",
            .help = "Keep: the samples stay as they are; only the header records the factors. "
                    "Scale to Jy/arcsec^2: each channel is multiplied by its factor over the "
                    "area of a pixel, so that the samples are surface brightness in janskys "
                    "per square arcsecond; the header's zero points follow.",
            .kind = ChoiceParameter{.options = {{.identifier = "keep",
                                                 .label = "Keep",
                                                 .help = "Record the factors only."},
                                                {.identifier = "scale",
                                                 .label = "Scale to Jy/arcsec^2",
                                                 .help = "Multiply the samples into surface "
                                                         "brightness."}},
                                    .default_value = "keep"}},
    };
    const std::vector<ParameterDeclaration> camera = detail::calibration_camera_parameters();
    d.parameters.insert(d.parameters.end(), camera.begin(), camera.end());
    d.parameters.insert(
        d.parameters.end(),
        {ParameterDeclaration{
             .identifier = "filter",
             .label = "Filter (one channel)",
             .help = "The filter of a one-channel image from a mono camera, by maker and model: "
                     "broadband and narrowband filters of the collections and imported curves. "
                     "Used with Kind of camera: Mono camera with filters and Filters: Filter "
                     "curves, for an image of one channel; a colour image takes Red, Green and "
                     "Blue filter.",
             .kind = detail::keepable_curve_choice(CurveList::broadband, "ideal_luminance"),
             .used_when = shown_with("filters", {"curves"}),
             .group = "Camera"},
         ParameterDeclaration{
             .identifier = "line_centre",
             .label = "Line centre (one channel)",
             .help = "The centre of the narrowband filter of a one-channel image (H-alpha: "
                     "656.28 nm). Used with Filters: Narrowband lines, for an image of one "
                     "channel.",
             .kind = detail::wavelength_parameter(656.28),
             .used_when = shown_with("filters", {"narrowband"}),
             .group = "Camera"},
         ParameterDeclaration{
             .identifier = "line_width",
             .label = "Line width (one channel)",
             .help = "The full width of the narrowband filter of a one-channel image. Used "
                     "with Filters: Narrowband lines, for an image of one channel.",
             .kind = detail::bandwidth_parameter(),
             .used_when = shown_with("filters", {"narrowband"}),
             .group = "Camera"},
         detail::star_limit_parameter(), detail::magnitude_limit_parameter(),
         ParameterDeclaration{
             .identifier = "colour_index_stars",
             .label = "Use stars without a spectrum",
             .help = "On: catalogue stars without a spectrum take part too, through their G "
                     "magnitude and colour BP - RP, tied to the light of the field's stars with "
                     "a spectrum of the same colour (at least 20 of them); they count less, and "
                     "one bluer or redder than all of those is left out. Off: only stars with a "
                     "spectrum.",
             .kind = BooleanParameter{.default_value = true},
             .group = "Stars"},
         detail::solve_first_parameter(),

         ParameterDeclaration{
             .identifier = "measurement",
             .label = "Measurement",
             .help = "Fit: the factors are measured on the stars of the catalogue. Given: the "
                     "factors in Measured scale are recorded as they are, without the catalogue; "
                     "the history stores a calibration this way.",
             .kind = ChoiceParameter{.options = {{.identifier = "fit",
                                                  .label = "Fit to the stars",
                                                  .help = "Ask the catalogue and measure."},
                                                 {.identifier = "given",
                                                  .label = "Given",
                                                  .help = "Record Measured scale."}},
                                     .default_value = "fit"},
             .advanced = true,
             .of_image = true},
         ParameterDeclaration{
             .identifier = "measured_scale",
             .label = "Measured scale",
             .help = "What a measurement found, as a step stores it: per channel a line "
                     "'channel', its AB zero point, its error (magnitudes), its pivot "
                     "wavelength (nm) and its passband; then the pixel scale (arcseconds) at "
                     "which it holds. Used with Measurement: Given.",
             .kind = TextParameter{.default_value = "",
                                   .maximum_length = 4000,
                                   .examples = {"channel 21.5 0.01 550 ideal_luminance\n"
                                                "pixel_scale 1.5"}},
             .advanced = true,
             .used_when = used_with("measurement", {"given"}),
             .of_image = true},
         ParameterDeclaration{
             .identifier = "most_stars",
             .label = "Most stars",
             .help = "The most catalogue stars asked for, the brightest in the image. More "
                     "stars take longer to fetch the first time.",
             .kind = IntegerParameter{.default_value = 600,
                                      .minimum = 20,
                                      .maximum = 5000,
                                      .step = 10,
                                      .scale = ControlScale::logarithmic,
                                      .unit = ""},
             .advanced = true,
             .used_when = fitting},
         ParameterDeclaration{
             .identifier = "rejection",
             .label = "Rejection",
             .help = "How far from the fit a star may lie before it is rejected, in units of its "
                     "own uncertainty: its measurement error and the scatter of the stars together "
                     "(variable stars, wrong matches, a neighbour the photometry missed). The "
                     "relation that ties the stars without a spectrum to "
                     "those with one has a fixed limit of its own, 4.685.",
             .kind = RealParameter{.default_value = 4.685,
                                   .minimum = 2.0,
                                   .maximum = 10.0,
                                   .step = 0.1,
                                   .scale = ControlScale::linear,
                                   .unit = "",
                                   .decimals = 3},
             .advanced = true,
             .used_when = fitting},
         ParameterDeclaration{
             .identifier = "fewest_stars",
             .label = "Fewest stars",
             .help = "The measurement refuses with fewer stars used in a channel than this.",
             .kind = IntegerParameter{.default_value = 10,
                                      .minimum = 5,
                                      .maximum = 1000,
                                      .step = 1,
                                      .scale = ControlScale::logarithmic,
                                      .unit = ""},
             .advanced = true,
             .used_when = fitting},
         ParameterDeclaration{
             .identifier = "largest_factor_error",
             .label = "Largest factor error",
             .help = "The measurement refuses when a factor is less certain than this.",
             .kind = RealParameter{.default_value = 5.0,
                                   .minimum = 0.1,
                                   .maximum = 100.0,
                                   .step = 0.1,
                                   .scale = ControlScale::logarithmic,
                                   .unit = "%",
                                   .decimals = 1},
             .advanced = true,
             .used_when = fitting},
         ParameterDeclaration{
             .identifier = "largest_slope",
             .label = "Largest slope",
             .help = "The measured light must grow with the expected light at a slope between "
                     "the inverse of this and this (in logarithms); otherwise the image is not "
                     "linear and the measurement refuses.",
             .kind = RealParameter{.default_value = 1.2,
                                   .minimum = 1.02,
                                   .maximum = 10.0,
                                   .step = 0.01,
                                   .scale = ControlScale::logarithmic,
                                   .unit = "",
                                   .decimals = 2},
             .advanced = true,
             .used_when = fitting},
         ParameterDeclaration{
             .identifier = "lowest_signal_to_noise",
             .label = "Lowest signal to noise",
             .help = "Stars measured with a lower signal to noise ratio in any channel are "
                     "left out.",
             .kind = RealParameter{.default_value = 10.0,
                                   .minimum = 0.0,
                                   .maximum = 1000.0,
                                   .step = 1.0,
                                   .scale = ControlScale::linear,
                                   .unit = "",
                                   .decimals = 1},
             .advanced = true,
             .used_when = fitting},
         ParameterDeclaration{
             .identifier = "aperture_correction",
             .label = "Aperture correction",
             .help = "On: the light outside the aperture is measured on the brightest "
                     "single stars with twice the aperture radius, up to 5 FWHM, and added. "
                     "Off: the light in the aperture counts as all of it.",
             .kind = BooleanParameter{.default_value = true},
             .advanced = true,
             .used_when = fitting},
         detail::saturation_level_parameter(), detail::search_radius_parameter(),
         detail::aperture_parameter()});
    return d;
}

bool fits(const ParameterSet& parameters) { return parameters.choice("measurement") == "fit"; }

void check_own(const ParameterSet& parameters) {
    if (parameters.declaration().identifier != flux_calibration_identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + std::string(flux_calibration_identifier));
    }
}

/// Parses measured_scale; the message of the first problem.
std::optional<FluxScale> parse_scale(std::string_view text, std::string& problem) {
    try {
        return read_flux_scale_text(text);
    } catch (const ParameterError& error) {
        problem = error.problem();
        return std::nullopt;
    }
}

/// The passband of a curve the parameters choose, as text: the curve's identifier, or the
/// narrowband line, then the filter in front, the glass and the sensor where there are any.
std::string passband_text(const ParameterSet& parameters, const std::string& curve) {
    std::string text = curve;
    const std::string& camera = parameters.choice("camera");
    if (parameters.choice("front_filter") != no_filter) {
        text += " + " + parameters.choice("front_filter");
    }
    if (camera != camera_not_known && parameters.choice("glass") != no_filter) {
        text += " + " + parameters.choice("glass");
    }
    if (camera == camera_mono && parameters.choice("sensor") != "flat_qe") {
        text += " + " + parameters.choice("sensor");
    }
    return text;
}

/// The channels' responses and the sensor the parameters describe for an image of one or three
/// channels, with their passbands as text.
struct ChosenChannels {
    std::vector<ChannelResponse> channels;
    Curve sensor;
    std::vector<std::string> passbands;
};

ChosenChannels chosen_channels(const ParameterSet& parameters, std::size_t count_channels) {
    ChosenChannels chosen;
    const std::string& camera = parameters.choice("camera");
    const bool lines = parameters.choice("filters") == "narrowband";
    if (count_channels == 3) {
        const CameraResponse response = detail::chosen_camera(parameters);
        chosen.channels.assign(response.channels.begin(), response.channels.end());
        chosen.sensor = response.sensor;
        std::array<std::string, 3> curves;
        if (camera == camera_not_known) {
            curves = {"ideal_red", "ideal_green", "ideal_blue"};
        } else if (camera == camera_colour) {
            if (const auto model = detail::find_colour_sensor(parameters.choice("colour_sensor"))) {
                curves = model->channels;
            } else {
                curves.fill(parameters.choice("colour_sensor"));
            }
        } else {
            for (std::size_t c = 0; c < 3; ++c) {
                const std::string name = colour_names[c];
                curves[c] = lines ? detail::narrowband_line_text(parameters.real(name + "_centre"),
                                                                 parameters.real(name + "_width"))
                                  : parameters.choice(name + "_filter");
            }
        }
        for (const std::string& curve : curves) {
            chosen.passbands.push_back(passband_text(parameters, curve));
        }
        return chosen;
    }
    // One channel: the filter of its own, then the filter in front and the glass, as the
    // camera of three channels multiplies them.
    ChannelResponse channel{.name = "image", .filters = {}};
    std::string curve;
    chosen.sensor = *find_curve("flat_qe");
    if (camera == camera_not_known) {
        channel.filters.push_back(*find_curve("ideal_luminance"));
        curve = "ideal_luminance";
    } else {
        if (lines) {
            channel.filters.push_back(
                narrowband_filter(parameters.real("line_centre"), parameters.real("line_width")));
            curve = detail::narrowband_line_text(parameters.real("line_centre"),
                                                 parameters.real("line_width"));
        } else {
            channel.filters.push_back(
                detail::chosen_curve(parameters, "filter", CurveKind::filter));
            curve = parameters.choice("filter");
        }
        chosen.sensor = detail::chosen_curve(parameters, "sensor", CurveKind::sensor);
    }
    if (const auto front = detail::optional_filter(parameters, "front_filter")) {
        channel.filters.push_back(*front);
    }
    if (camera != camera_not_known) {
        if (const auto glass = detail::optional_filter(parameters, "glass")) {
            channel.filters.push_back(*glass);
        }
    }
    chosen.channels.push_back(std::move(channel));
    chosen.passbands.push_back(passband_text(parameters, curve));
    return chosen;
}

/// What a fit needs that an image of this many channels does not give; nothing if it fits.
std::optional<std::string> channels_problem(const ParameterSet& parameters, std::size_t channels) {
    if (channels != 1 && channels != 3) {
        return std::string(label) +
               " measures images of one channel (mono) or three (red, green, "
               "blue); this image has " +
               count(channels) + " channels.";
    }
    if (channels == 1 && parameters.choice("camera") == camera_colour) {
        return std::string("A colour camera gives three channels, and this image has one. For "
                           "one channel of a colour camera, choose Kind of camera: Mono camera "
                           "with filters and that channel's curve under Filter (one channel).");
    }
    return std::nullopt;
}

/// The samples scaled to janskys per square arcsecond, and the zero points that follow.
void scale_samples(Image& image, FluxScale& scale, const ExecutionContext& context) {
    const double area = scale.pixel_scale * scale.pixel_scale;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        FluxChannelScale& channel = scale.channels[c];
        const double factor = channel.factor() / area;
        for (float& sample : image.plane(c)) {
            sample = static_cast<float>(static_cast<double>(sample) * factor);
        }
        channel.zero_point = ab_magnitude_of_jansky - 2.5 * std::log10(area);
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
    }
    scale.samples_scaled = true;
}

class FluxCalibrationProcess final : public Process {
  public:
    FluxCalibrationProcess() : Process(flux_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (fits(parameters)) {
            constexpr std::array<std::string_view, 6> curves{
                "sensor", "glass", "front_filter", "red_filter", "green_filter", "blue_filter"};
            constexpr std::array<std::string_view, 1> sensors{"colour_sensor"};
            if (auto problem = detail::unavailable_curve(parameters, curves, sensors)) {
                return problem;
            }
            constexpr std::array<std::string_view, 1> single{"filter"};
            return detail::unavailable_curve(parameters, single, {});
        }
        std::string problem;
        if (!parse_scale(parameters.text("measured_scale"), problem)) {
            return "Measured scale: " + problem;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        if (fits(parameters)) {
            return channels_problem(parameters, size.channels);
        }
        std::string problem;
        const std::optional<FluxScale> scale =
            parse_scale(parameters.text("measured_scale"), problem);
        if (scale && scale->channels.size() != size.channels) {
            return "The measured scale has " + count(scale->channels.size()) +
                   (scale->channels.size() == 1 ? " channel" : " channels") +
                   ", but the image has " + count(size.channels) + ".";
        }
        return std::nullopt;
    }

    [[nodiscard]] bool asks_catalogue(const ParameterSet& parameters) const override {
        return fits(parameters);
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        return parameters.choice("sample_scale") == "scale" ? "samples to Jy/arcsec^2" : "";
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        Image output = input;
        ParameterSet given = parameters;
        if (fits(parameters)) {
            // Process::apply makes sure there is a catalogue. Settled, the scale is given.
            Settlement settled = settle_with_catalogue(input, parameters, context.part(0.0, 0.95));
            if (settled.metadata) {
                output.metadata() = std::move(*settled.metadata);
            }
            given = std::move(settled.parameters);
        }
        FluxScale scale = read_flux_scale_text(given.text("measured_scale"));
        // A solution found since, or a scale that a resample changed, is the image's own.
        if (const WorldCoordinatesReading reading = read_world_coordinates(output.metadata());
            reading.solution && reading.solution->pixel_scale() > 0.0 &&
            std::isfinite(scale.pixel_scale) && scale.pixel_scale > 0.0) {
            const double present = reading.solution->pixel_scale();
            for (FluxChannelScale& channel : scale.channels) {
                channel.zero_point += 5.0 * std::log10(scale.pixel_scale / present);
            }
            scale.pixel_scale = present;
        }
        if (parameters.choice("sample_scale") == "scale") {
            if (!(scale.pixel_scale > 0.0)) {
                throw ProcessError(std::string(label) +
                                   ": the samples cannot be scaled to surface brightness without "
                                   "the pixel scale. Solve the image first.");
            }
            scale_samples(output, scale, context);
        }
        write_flux_scale(output.metadata(), scale);
        context.report_progress(0.99);
        return output;
    }

    [[nodiscard]] Settlement settle_with_catalogue(const Image& image,
                                                   const ParameterSet& parameters,
                                                   const ExecutionContext& context) const override {
        FluxCalibration found =
            fit_flux_to_catalogue(image, parameters, *context.catalogue, context);
        if (found.refusal) {
            throw ProcessError(std::string(label) + ": " + *found.refusal);
        }
        ImageMetadata metadata = image.metadata();
        if (found.solved) {
            apply_plate_solution(metadata, *found.solved);
        }
        Settlement settled{.parameters = *found.parameters, .metadata = std::move(metadata)};
        context.report_findings(std::make_shared<const FluxCalibration>(std::move(found)));
        return settled;
    }
};

} // namespace

FluxCalibration fit_flux_to_catalogue(const Image& image, const ParameterSet& parameters,
                                      const StarCatalogue& catalogue,
                                      const ExecutionContext& context) {
    check_own(parameters);
    const Process* process = find_process(flux_calibration_identifier);
    if (process == nullptr) {
        throw ProcessError("the process flux_calibration is missing");
    }
    if (const auto problem = process->check(parameters)) {
        throw ParameterError(*problem);
    }
    FluxCalibration result;
    const auto refuse = [&](std::string reason) {
        result.refusal = std::move(reason);
        return result;
    };
    if (!fits(parameters)) {
        return refuse("The scale is given (Measurement: Given), so there is nothing to measure.");
    }
    if (auto problem = channels_problem(parameters, image.channels())) {
        return refuse(std::move(*problem));
    }
    ChosenChannels chosen;
    try {
        chosen = chosen_channels(parameters, image.channels());
    } catch (const ProcessError& error) {
        return refuse(error.what());
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    FluxScaleOptions options;
    StarPhotometryOptions& photometry = options.photometry;
    photometry.search_radius = parameters.real("search_radius");
    photometry.aperture = parameters.real("aperture");
    photometry.annulus_inner = std::max(photometry.annulus_inner, photometry.aperture);
    photometry.annulus_outer = std::max(photometry.annulus_outer, photometry.annulus_inner + 2.0);
    photometry.saturation_level = parameters.real("saturation_level");
    options.rejection = parameters.real("rejection");
    options.fewest_stars = static_cast<std::size_t>(parameters.integer("fewest_stars"));
    options.largest_factor_error = parameters.real("largest_factor_error") / 100.0;
    options.largest_slope = parameters.real("largest_slope");
    options.lowest_signal_to_noise = parameters.real("lowest_signal_to_noise");
    options.colour_index_stars = parameters.boolean("colour_index_stars");
    options.aperture_correction = parameters.boolean("aperture_correction");

    const bool automatic = parameters.choice("star_limit") != "magnitude";
    detail::CalibrationStars gathered = detail::gather_calibration_stars(
        image,
        detail::StarRequest{.magnitude_limit = automatic ? automatic_colour_magnitude_limit
                                                         : parameters.real("magnitude_limit"),
                            .automatic_limit = automatic,
                            .most_stars =
                                static_cast<std::size_t>(parameters.integer("most_stars")),
                            .colour_index_stars = options.colour_index_stars,
                            .solve_first = parameters.boolean("solve_first"),
                            .fewest_stars = options.fewest_stars},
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
    const double pixel_scale = result.solution->pixel_scale();
    try {
        result.report =
            measure_flux_scale(image, gaia_xp_wavelengths(), gathered.stars, chosen.channels,
                               chosen.sensor, pixel_scale, options, context.part(0.4, 1.0));
    } catch (const CurveError& error) {
        return refuse(std::string("The curves cannot be used: ") + error.what());
    }
    const FluxScaleReport& report = result.report;
    result.warnings.insert(result.warnings.end(), report.warnings.begin(), report.warnings.end());
    if (result.spectrum_stars == 0 && !gathered.spectra_failed) {
        result.warnings.push_back("No star in the image has a spectrum in the catalogue, so the "
                                  "stars without one cannot be tied to a flux.");
    }
    for (const std::string& warning : result.warnings) {
        context.report_caution(warning);
    }
    if (report.refusal) {
        return refuse(gathered.ended.empty() ? *report.refusal
                                             : *report.refusal + " " + gathered.ended);
    }
    result.scale.pixel_scale = pixel_scale;
    result.scale.catalogue = std::string(flux_catalogue_name);
    for (std::size_t c = 0; c < report.channels.size(); ++c) {
        const FluxChannel& channel = report.channels[c];
        result.scale.channels.push_back(
            FluxChannelScale{.zero_point = channel.zero_point,
                             .zero_point_error = channel.zero_point_error,
                             .pivot_wavelength = channel.pivot_wavelength,
                             .passband = chosen.passbands[c]});
    }
    result.parameters = with_measured_flux(parameters, result.scale);
    context.report_message(flux_calibration_summary(result));
    return result;
}

std::string flux_scale_text(const FluxScale& scale) {
    std::string text;
    for (const FluxChannelScale& channel : scale.channels) {
        text += "channel " + exact(channel.zero_point) + " " + exact(channel.zero_point_error) +
                " " + exact(channel.pivot_wavelength) + " " + channel.passband + "\n";
    }
    text += "pixel_scale " + exact(scale.pixel_scale);
    return text;
}

FluxScale read_flux_scale_text(std::string_view text) {
    FluxScale scale;
    scale.catalogue = std::string(flux_catalogue_name);
    std::istringstream lines{std::string(text)};
    lines.imbue(std::locale::classic());
    std::string line;
    bool pixel_scale = false;
    std::size_t number = 0;
    const auto wrong = [&number](const std::string& why) {
        return ParameterError("measured_scale", "line " + count(number) + ": " + why);
    };
    while (std::getline(lines, line)) {
        ++number;
        if (line.find_first_not_of(" \t\r") == std::string::npos) {
            continue;
        }
        std::istringstream words(line);
        words.imbue(std::locale::classic());
        std::string word;
        words >> word;
        if (word == "channel") {
            FluxChannelScale channel;
            if (!(words >> channel.zero_point >> channel.zero_point_error >>
                  channel.pivot_wavelength) ||
                !std::isfinite(channel.zero_point) || !std::isfinite(channel.zero_point_error) ||
                !(channel.zero_point_error >= 0.0) || !std::isfinite(channel.pivot_wavelength) ||
                !(channel.pivot_wavelength > 0.0)) {
                throw wrong("a channel needs its zero point, its error (0 or more) and its pivot "
                            "wavelength (above 0), then its passband");
            }
            std::getline(words >> std::ws, channel.passband);
            while (!channel.passband.empty() &&
                   (channel.passband.back() == '\r' || channel.passband.back() == ' ')) {
                channel.passband.pop_back();
            }
            scale.channels.push_back(std::move(channel));
        } else if (word == "pixel_scale") {
            if (!(words >> scale.pixel_scale) || !(scale.pixel_scale > 0.0) ||
                !std::isfinite(scale.pixel_scale)) {
                throw wrong("the pixel scale must be a number above 0");
            }
            pixel_scale = true;
        } else {
            throw wrong("'" + word + "' is neither 'channel' nor 'pixel_scale'");
        }
    }
    if (scale.channels.size() != 1 && scale.channels.size() != 3) {
        throw ParameterError("measured_scale", "a measured scale has one channel or three, not " +
                                                   count(scale.channels.size()));
    }
    if (!pixel_scale) {
        throw ParameterError("measured_scale", "the line 'pixel_scale' is missing");
    }
    return scale;
}

ParameterSet with_measured_flux(const ParameterSet& settings, const FluxScale& scale) {
    check_own(settings);
    ParameterSet parameters = settings;
    parameters.set("measurement", std::string("given"));
    parameters.set("measured_scale", flux_scale_text(scale));
    return parameters;
}

std::string flux_calibration_summary(const FluxCalibration& found) {
    if (found.refusal) {
        return *found.refusal;
    }
    const FluxScaleReport& report = found.report;
    const std::size_t channels = report.channels.size();
    std::string summary = "Zero points (AB)";
    for (std::size_t c = 0; c < channels; ++c) {
        const FluxChannel& channel = report.channels[c];
        summary += std::string(c == 0 ? " " : ", ") + (channels == 1 ? "" : colour_names[c]) +
                   (channels == 1 ? "" : " ") + fixed(channel.zero_point, 3) + " +- " +
                   fixed(channel.zero_point_error, 3);
    }
    std::size_t asked = found.spectrum_stars + found.colour_index_stars;
    std::size_t left = asked - std::min(asked, report.used + report.rejected);
    double scatter = 0.0;
    for (const FluxChannel& channel : report.channels) {
        scatter = std::max(scatter, channel.scatter);
    }
    summary += " from " + count(report.used) + " stars (" + count(report.rejected) + " rejected, " +
               count(left) + " left out) with a scatter of " + fixed(scatter * 100.0, 1) + " %.";
    if (report.colour_index_used > 0) {
        summary += " " + count(report.spectrum_used) + " had a spectrum, " +
                   count(report.colour_index_used) +
                   (report.colour_index_used == 1 ? " was" : " were") +
                   " tied through G and BP - RP.";
    }
    std::string sky;
    for (std::size_t c = 0; c < channels; ++c) {
        if (std::isfinite(report.channels[c].sky_brightness)) {
            sky += std::string(sky.empty() ? "" : ", ") + (channels == 1 ? "" : colour_names[c]) +
                   (channels == 1 ? "" : " ") + fixed(report.channels[c].sky_brightness, 2);
        }
    }
    if (!sky.empty()) {
        summary += " Sky " + sky + " mag/arcsec^2.";
    }
    return summary;
}

namespace processes {

std::unique_ptr<Process> make_flux_calibration() {
    return std::make_unique<FluxCalibrationProcess>();
}

} // namespace processes

} // namespace starbench
