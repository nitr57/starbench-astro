// SPDX-License-Identifier: GPL-3.0-or-later

// The list of the frame commands' declarations, the parts they share, and the declarations of
// Plate Solve and Masters (starbench/frame_commands.h).

#include <starbench/frame_commands.h>

#include "frame_commands_parts.h"

#include <array>
#include <utility>

namespace starbench {

namespace detail {

ChoiceOption command_option(std::string identifier, std::string label, std::string help) {
    return ChoiceOption{std::move(identifier), std::move(label), std::move(help)};
}

ParameterDeclaration command_parameter(std::string identifier, std::string label, std::string help,
                                       ParameterKind kind, std::string group, bool advanced) {
    ParameterDeclaration parameter;
    parameter.identifier = std::move(identifier);
    parameter.label = std::move(label);
    parameter.help = std::move(help);
    parameter.kind = std::move(kind);
    parameter.group = std::move(group);
    parameter.advanced = advanced;
    return parameter;
}

ParameterCondition command_condition(std::string choice, std::vector<std::string> options) {
    return ParameterCondition{std::move(choice), std::move(options)};
}

void add_frame_output_parameters(ProcessDeclaration& declaration) {
    auto& parameters = declaration.parameters;
    parameters.push_back(command_parameter(
        "file_format", "File format",
        "The format of the results; the name of each is the frame's with the suffix and the "
        "format's extension.",
        ChoiceParameter{
            {command_option("input", "As the frame",
                            "FITS or XISF as the frame is; frames of other formats give FITS."),
             command_option("fits", "FITS", "always FITS."),
             command_option("xisf", "XISF", "always XISF.")},
            "input"},
        "Output"));
    parameters.push_back(command_parameter(
        "sample_format", "Samples",
        "How the results store their samples. Floating point keeps values below 0 and above 1; "
        "the integer formats limit them to 0 to 1, NaN becoming 0.",
        ChoiceParameter{
            {command_option("float32", "32-bit float",
                            "keeps every value; for further processing."),
             command_option("uint16", "16-bit integer", "half the size; values below 0 are cut."),
             command_option("uint32", "32-bit unsigned integer", "values below 0 are cut.")},
            "float32"},
        "Output"));
    parameters.push_back(command_parameter(
        "overwrite", "Replace results",
        "Replaces results that exist in the output folder. Off, a frame whose result exists "
        "fails. A frame itself is never replaced.",
        BooleanParameter{false}, "Output"));
    parameters.push_back(command_parameter(
        "stop_on_error", "Stop at a failure",
        "Stops at the first frame that fails; the frames after it are not started. Off, the "
        "other frames are done.",
        BooleanParameter{false}, "Output"));
}

std::optional<FileFormat> frame_output_format(const ParameterSet& parameters) {
    const std::string& format = parameters.choice("file_format");
    if (format == "fits") {
        return FileFormat::fits;
    }
    if (format == "xisf") {
        return FileFormat::xisf;
    }
    return std::nullopt;
}

SampleFormat frame_output_sample_format(const ParameterSet& parameters) {
    const std::string& format = parameters.choice("sample_format");
    if (format == "uint16") {
        return SampleFormat::uint16;
    }
    if (format == "uint32") {
        return SampleFormat::uint32;
    }
    return SampleFormat::float32;
}

} // namespace detail

namespace {

using detail::command_option;
using detail::command_parameter;

// The options of the scale of Plate Solve, and of its distortion order by the order.
constexpr const char* scale_from_image = "image";
constexpr const char* scale_pixel = "pixel_scale";
constexpr const char* scale_optics = "optics";
constexpr const char* scale_unknown = "unknown";
constexpr std::array<std::pair<int, const char*>, 5> orders{
    {{0, "none"}, {2, "order_2"}, {3, "order_3"}, {4, "order_4"}, {5, "order_5"}}};

ParameterDeclaration real(const char* identifier, const char* label, const char* help,
                          RealParameter kind) {
    return command_parameter(identifier, label, help, std::move(kind), {});
}

/// The settings in the units and ranges of the window of Plate Solve.
ProcessDeclaration make_plate_solve_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "plate_solve";
    declaration.label = "Plate Solve";
    declaration.summary = "Finds where on the sky the image looks, from its stars and those of "
                          "the Gaia catalogue, and writes it into the header keywords.";
    auto& parameters = declaration.parameters;
    parameters.push_back(command_parameter(
        "scale", "Scale",
        "How the size of a pixel on the sky is given: as the image gives it, as a pixel scale, "
        "as the optics, or unknown.",
        ChoiceParameter{
            {command_option(scale_from_image, "From the image",
                            "from the header keywords or the image's own solution, else "
                            "unknown."),
             command_option(scale_pixel, "Pixel scale", "the pixel scale below."),
             command_option(scale_optics, "Focal length and pixel size",
                            "the focal length and the pixel size below."),
             command_option(scale_unknown, "Unknown",
                            "scales from 0.3 to 30 arcseconds per pixel are tried.")},
            scale_from_image},
        {}));
    ParameterDeclaration scale =
        real("pixel_scale", "Pixel scale", "Arcseconds per pixel, about.",
             RealParameter{1.0, 0.01, 3600.0, 0.1, ControlScale::logarithmic, "″/pixel", 3});
    scale.used_when = ParameterCondition{"scale", {scale_pixel}};
    parameters.push_back(std::move(scale));
    ParameterDeclaration focal_length =
        real("focal_length", "Focal length",
             "The focal length of the optics, with a reducer or a Barlow lens.",
             RealParameter{500.0, 1.0, 100000.0, 10.0, ControlScale::logarithmic, "mm", 1});
    focal_length.used_when = ParameterCondition{"scale", {scale_optics}};
    parameters.push_back(std::move(focal_length));
    ParameterDeclaration pixel_size =
        real("pixel_size", "Pixel size", "The size of a pixel of the image, binning included.",
             RealParameter{3.76, 0.1, 100.0, 0.01, ControlScale::logarithmic, "µm", 2});
    pixel_size.used_when = ParameterCondition{"scale", {scale_optics}};
    parameters.push_back(std::move(pixel_size));
    parameters.push_back(real("search_radius", "Search radius",
                              "How far from the centre given the image's centre may lie.",
                              RealParameter{2.0, 0.0, 90.0, 0.5, ControlScale::linear, "°", 1}));
    std::vector<ChoiceOption> order_options;
    for (const auto& [order, identifier] : orders) {
        order_options.push_back(
            ChoiceOption{identifier, order == 0 ? std::string("None") : std::to_string(order), {}});
    }
    parameters.push_back(command_parameter(
        "distortion_order", "Distortion order",
        "The order of the polynomials (SIP) that follow the distortion of the optics. For "
        "mosaic panels try 3 and compare the RMS and alignment of stars in the overlaps.",
        ChoiceParameter{std::move(order_options), "order_2"}, {}));
    parameters.push_back(command_parameter(
        "blind", "Blind solve",
        "When Skyshot, a blind plate solver that runs as a separate program, looks for the "
        "position from the stars alone. Without Skyshot and its index, a run that needs it fails "
        "as without this setting.",
        ChoiceParameter{
            {command_option("when_needed", "When needed",
                            "when no centre is given, or when the search around it finds "
                            "nothing."),
             command_option("always", "Always",
                            "first, whatever centre is given; the search around it follows if "
                            "Skyshot finds nothing."),
             command_option("off", "Off", "never; a centre must be given.")},
            "when_needed"},
        {}));
    return declaration;
}

/// The limits of percentile clipping.
ParameterDeclaration share(const char* identifier, const char* label, const char* help,
                           double value) {
    return command_parameter(identifier, label, help,
                             RealParameter{value, 0.0, 1.0, 0.01, ControlScale::linear, "", 2}, {},
                             true);
}

ProcessDeclaration make_masters_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "masters";
    declaration.label = "Masters";
    declaration.summary =
        "Each group of bias, dark or flat frames becomes a master: the mean of each pixel over "
        "the frames, after leaving out samples that stand apart. Flats are scaled to the level "
        "of the first one before.";
    auto& parameters = declaration.parameters;
    parameters.push_back(command_parameter(
        "rejection", "Rejection",
        "How samples that stand apart from the others of their pixel, such as hot pixels and "
        "satellite trails, are left out before the mean.",
        ChoiceParameter{
            {command_option("automatic", "Automatic",
                            "by the number of frames: none for 1 or 2, for 3 to 5 percentile "
                            "clipping for flats and min/max for bias and dark frames, robust "
                            "sigma clipping for 6 to 9, robust winsorised sigma clipping from 10."),
             command_option("none", "None", "every sample counts."),
             command_option("min_max", "Min/max",
                            "leaves out the lowest and the highest samples of each pixel."),
             command_option("percentile_clipping", "Percentile clipping",
                            "leaves out samples further from the median than a share of it; "
                            "suits few frames far above zero, such as flats."),
             command_option("sigma_clipping", "Sigma clipping",
                            "leaves out samples beyond the limits around the median, in "
                            "standard deviations, while some are left out; finds outliers from "
                            "about 20 frames."),
             command_option("robust_sigma_clipping", "Robust sigma clipping",
                            "sigma clipping with the median absolute deviation as the spread: "
                            "finds outliers among few frames, but leaves out more good "
                            "samples."),
             command_option("winsorised_sigma_clipping", "Robust winsorised sigma clipping",
                            "as robust sigma clipping, with a centre and spread that outliers "
                            "move less; best from about 10 frames. It is Integration's method of "
                            "that name, not its winsorised sigma clipping.")},
            "automatic"},
        {}));
    parameters.push_back(command_parameter(
        "cfa_sites", "Scale Bayer sites separately",
        "Scale each of the four positions in a Bayer flat to the median of that position "
        "in the first flat. Keeps changes in the colour of the illumination out of the rejection.",
        BooleanParameter{true}, "Flats"));
    parameters.push_back(command_parameter(
        "large_scale_flats", "Large-scale rejection",
        "In flats, extend groups of rejected bright or dark pixels to cover their edges. "
        "Uses a second pass on the CPU.",
        BooleanParameter{false}, "Flats", true));
    const auto limit = [](const char* identifier, const char* label, const char* help,
                          double value) {
        return command_parameter(identifier, label, help,
                                 RealParameter{value, 0.5, 10.0, 0.1, ControlScale::linear, "σ", 1},
                                 {}, true);
    };
    parameters.push_back(limit("sigma_low", "Low limit",
                               "Sigma clipping: samples further below the centre than this many "
                               "standard deviations are left out; the robust methods take robust "
                               "ones.",
                               4.0));
    parameters.push_back(limit("sigma_high", "High limit",
                               "Sigma clipping: samples further above the centre than this many "
                               "standard deviations are left out; the robust methods take robust "
                               "ones.",
                               3.0));
    const auto count = [](const char* identifier, const char* label, const char* help) {
        return command_parameter(identifier, label, help,
                                 IntegerParameter{1, 0, 20, 1, ControlScale::linear, ""}, {}, true);
    };
    parameters.push_back(
        count("min_max_low", "Lowest left out",
              "Min/max: how many of the lowest samples of each pixel are left out."));
    parameters.push_back(
        count("min_max_high", "Highest left out",
              "Min/max: how many of the highest samples of each pixel are left out."));
    parameters.push_back(share("percentile_low", "Low share",
                               "Percentile clipping: samples further below the median than this "
                               "share of it are left out.",
                               default_percentile_low));
    parameters.push_back(share("percentile_high", "High share",
                               "Percentile clipping: samples further above the median than this "
                               "share of it are left out.",
                               default_percentile_high));
    return declaration;
}

} // namespace

std::span<const ProcessDeclaration* const> frame_command_declarations() {
    static const std::array<const ProcessDeclaration*, 9> all{&calibration_declaration(),
                                                              &cosmetic_correction_declaration(),
                                                              &debayer_declaration(),
                                                              &star_alignment_declaration(),
                                                              &local_normalisation_declaration(),
                                                              &integration_declaration(),
                                                              &drizzle_integration_declaration(),
                                                              &plate_solve_declaration(),
                                                              &masters_declaration()};
    return all;
}

ProcessDeclaration translated_frame_command(const ProcessDeclaration& declaration,
                                            const DeclarationTranslator& translate) {
    if (declaration.identifier == drizzle_integration_declaration().identifier) {
        return detail::make_drizzle_integration_declaration(translate);
    }
    return translated_declaration(declaration, translate);
}

const ProcessDeclaration& plate_solve_declaration() {
    static const ProcessDeclaration declaration = make_plate_solve_declaration();
    return declaration;
}

PlateSolveSettings plate_solve_settings(const ParameterSet& parameters) {
    PlateSolveSettings settings;
    const std::string& scale = parameters.choice("scale");
    if (scale == scale_pixel) {
        settings.scale = PlateSolveSettings::Scale::given;
        settings.pixel_scale = parameters.real("pixel_scale");
    } else if (scale == scale_optics) {
        settings.scale = PlateSolveSettings::Scale::given;
        settings.pixel_scale =
            pixel_scale_of(parameters.real("focal_length"), parameters.real("pixel_size"));
    } else if (scale == scale_unknown) {
        settings.scale = PlateSolveSettings::Scale::unknown;
    }
    settings.search_radius = parameters.real("search_radius");
    for (const auto& [order, identifier] : orders) {
        if (parameters.choice("distortion_order") == identifier) {
            settings.options.distortion_order = order;
        }
    }
    settings.blind = blind_solve_mode_from(parameters.choice("blind")).value_or(settings.blind);
    return settings;
}

const ProcessDeclaration& masters_declaration() {
    static const ProcessDeclaration declaration = make_masters_declaration();
    return declaration;
}

FrameCombinationOptions masters_options(const ParameterSet& parameters) {
    FrameCombinationOptions options;
    options.rejection =
        frame_rejection_from_identifier(parameters.choice("rejection")).value_or(options.rejection);
    options.cfa_sites = parameters.boolean("cfa_sites");
    options.large_scale_flats = parameters.boolean("large_scale_flats");
    options.sigma_low = parameters.real("sigma_low");
    options.sigma_high = parameters.real("sigma_high");
    options.min_max_low = static_cast<std::size_t>(parameters.integer("min_max_low"));
    options.min_max_high = static_cast<std::size_t>(parameters.integer("min_max_high"));
    options.percentile_low = parameters.real("percentile_low");
    options.percentile_high = parameters.real("percentile_high");
    return options;
}

} // namespace starbench
