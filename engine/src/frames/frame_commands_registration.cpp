// SPDX-License-Identifier: GPL-3.0-or-later

// The declarations of Star Alignment and Local Normalisation and their conversions into the
// engine's options (starbench/frame_commands.h).

#include <starbench/frame_commands.h>

#include "frame_commands_parts.h"

#include <starbench/layer_transform.h>

#include <string>
#include <utility>

namespace starbench {

namespace {

using detail::command_condition;
using detail::command_option;
using detail::command_parameter;

void add_alignment_stars(std::vector<ParameterDeclaration>& p,
                         const RegistrationOptions& defaults) {
    const char* const group = "Stars";
    p.push_back(command_parameter(
        "reference", "Reference",
        "The frame the others are aligned onto; its grid is the grid of every result.",
        ChoiceParameter{
            {command_option("automatic", "Automatic",
                            "the frame with the sharpest stars among those with at least three "
                            "quarters of the most stars."),
             command_option("marked", "Marked frame",
                            "the frame marked as the reference in the list."),
             command_option("open_image", "Open image",
                            "an image open in the program, chosen below, such as a stack of an "
                            "earlier night: not a frame of the list, and not written. It is taken "
                            "as it is when the run starts.")},
            "automatic"},
        group));
    TextParameter image;
    image.maximum_length = 255;
    image.names_image = true;
    ParameterDeclaration declared = command_parameter(
        "reference_image", "Reference image",
        "The open image the frames are aligned onto, with Reference at Open image: its grid is "
        "the grid of every result.",
        std::move(image), group);
    declared.used_when = ParameterCondition{"reference", {"open_image"}};
    p.push_back(std::move(declared));
    p.push_back(
        command_parameter("faintest", "Faintest",
                          "How far above the noise a star must stand to be found, in noise widths.",
                          RealParameter{defaults.detection.faintest, 2.0, 100.0, 0.5,
                                        ControlScale::logarithmic, "σ", 1},
                          group, true));
    p.push_back(command_parameter(
        "largest", "Largest",
        "Spots of more than this size count as extended objects, such as galaxies, and are not "
        "used, unless they are round as a bright star or thin as its spikes.",
        RealParameter{defaults.detection.largest, 4.0, 128.0, 1.0, ControlScale::logarithmic, "px",
                      0},
        group, true));
}

void add_alignment_matching(std::vector<ParameterDeclaration>& p,
                            const RegistrationOptions& defaults) {
    const char* const group = "Matching";
    p.push_back(command_parameter(
        "model", "Model", "The transformation fitted to the pairs of stars.",
        ChoiceParameter{
            {command_option("projective", "Projective",
                            "projective where the stars show perspective, as across a meridian "
                            "flip with a tilted sensor, else affine."),
             command_option("affine", "Affine",
                            "shift, rotation, scale and shear; parallel lines stay parallel."),
             command_option("similarity", "Similarity", "shift, rotation and one scale only.")},
            "projective"},
        group));
    p.push_back(command_parameter(
        "distortion", "Distortion",
        "Follows with a smooth surface (a thin-plate spline) what the stars show beyond the "
        "transformation, such as the distortion of a lens at the edges of a wide field; it is "
        "kept only where it predicts pairs it was not fitted to better than the transformation "
        "alone. Off by default: on frames with very little noise it can follow lopsided stars at "
        "the edges (coma, a tilted sensor) across a meridian flip as well, and then the stack "
        "gets no sharper.",
        BooleanParameter{defaults.matching.distortion}, group));
    p.push_back(command_parameter(
        "align_channels", "Channels separately",
        "Aligns the red, green and blue of colour frames each by itself onto the reference's "
        "green, or onto the stars of a mono reference, so that the colours of every star lie on "
        "each other in the stack: against the dispersion of the air, which moves the colours "
        "apart the more the lower the object stands, and the lateral colour of the optics. The "
        "reference's red and blue are aligned too. A channel with too few stars keeps the frame's "
        "transformation; mono frames are "
        "aligned as a whole. Takes about two to three times as long.",
        BooleanParameter{false}, group));
    p.push_back(command_parameter("allow_mirrored", "Mirrored frames",
                                  "Also matches frames that are mirror images of the reference, "
                                  "such as from another telescope with a diagonal.",
                                  BooleanParameter{false}, group, true));
    // From 4 on, where the engine and Python take 3 as well: three pairs fit an affine
    // transformation exactly, so that no residual shows a wrong one. For a whole frame the search
    // asks for more than either (its test against chance); a channel aligned by itself does not.
    p.push_back(command_parameter(
        "minimum_pairs", "Least pairs",
        "A frame needs at least this many pairs of stars with the reference.",
        IntegerParameter{static_cast<std::int64_t>(defaults.matching.minimum_pairs), 4, 1000, 1,
                         ControlScale::linear, ""},
        group, true));
    p.push_back(
        command_parameter("match_radius", "Match radius",
                          "How close a star must come to its partner to pair at first, in pixels.",
                          RealParameter{defaults.matching.match_radius, 0.5, 20.0, 0.1,
                                        ControlScale::linear, "px", 1},
                          group, true));
    p.push_back(command_parameter(
        "scale_tolerance", "Scale tolerance",
        "How much the scale of a frame may differ from the reference's, as a share.",
        RealParameter{defaults.matching.scale_tolerance, 0.0, 1.0, 0.01, ControlScale::linear, "",
                      2},
        group, true));
}

void add_alignment_resampling(std::vector<ParameterDeclaration>& p,
                              const RegistrationOptions& defaults) {
    const char* const group = "Resampling";
    p.push_back(command_parameter(
        "interpolation", "Interpolation", "How the frames are resampled onto the reference's grid.",
        ChoiceParameter{
            {command_option("lanczos3", "Lanczos-3",
                            "the sharpest; limited to the range of the samples it reads."),
             command_option("bicubic", "Bicubic",
                            "sharp; limited to the range of the samples it reads."),
             command_option("bilinear", "Bilinear", "smooth, without dark rings, a little softer."),
             command_option("nearest", "Nearest", "the nearest sample, unchanged; for tests.")},
            "lanczos3"},
        group));
    ParameterDeclaration ringing = command_parameter(
        "ringing_limit", "Ringing limit",
        "Keeps dark rings from forming next to bright stars: how far a value may go beyond the "
        "four nearest samples (more where the frame is reduced by 2 or more), as a share of the "
        "step to the lowest or highest sample the interpolation reads; 0 allows none, 1 the whole "
        "step.",
        RealParameter{defaults.ringing_limit, 0.0, 1.0, 0.05, ControlScale::linear, "", 2}, group);
    ringing.used_when = command_condition("interpolation", {"lanczos3", "bicubic"});
    p.push_back(ringing);
}

void add_alignment_acceptance(std::vector<ParameterDeclaration>& p) {
    const char* const group = "Frame Acceptance";
    p.push_back(command_parameter("minimum_stars", "Least stars",
                                  "Frames with fewer stars are left out, such as frames taken "
                                  "through cloud; 0 for no limit.",
                                  IntegerParameter{0, 0, 100000, 1, ControlScale::linear, ""},
                                  group));
    p.push_back(command_parameter(
        "maximum_fwhm_ratio", "Widest stars",
        "Frames whose stars are wider (median FWHM) than this many times the reference's are "
        "left out, such as frames of poor seeing or focus; 0 for no limit, else 1 or more.",
        RealParameter{0.0, 0.0, 10.0, 0.05, ControlScale::linear, "×", 2, 1.0}, group));
    p.push_back(command_parameter(
        "maximum_elongation", "Most elongated",
        "Frames whose stars are longer than wide by more than this (median elongation) are left "
        "out, such as frames with trailing; 0 for no limit, else 1 or more.",
        RealParameter{0.0, 0.0, 10.0, 0.05, ControlScale::linear, "", 2, 1.0}, group));
    p.push_back(command_parameter(
        "maximum_rms", "Largest residual",
        "Frames whose pairs of stars miss their partners by more than this (RMS) after the fit "
        "are left out; 0 for no limit.",
        RealParameter{0.0, 0.0, 10.0, 0.05, ControlScale::linear, "px", 2}, group, true));
}

void add_alignment_output(std::vector<ParameterDeclaration>& p) {
    const char* const group = "Output";
    p.push_back(command_parameter(
        "output", "Write", "What is written into the output folder.",
        ChoiceParameter{
            {command_option("images", "Registered frames",
                            "each frame resampled onto the reference's grid."),
             command_option("images_and_record", "Frames and record",
                            "the registered frames and a registration record of their "
                            "transformations (registration.json)."),
             command_option("record", "Record only",
                            "only the registration record (registration.json), no image: the "
                            "transformations, for an integration that resamples the frames "
                            "itself.")},
            "images_and_record"},
        group));
    ParameterDeclaration format = command_parameter(
        "format", "Format", "The file format of the registered frames.",
        ChoiceParameter{
            {command_option("input", "As the frame", "FITS or XISF as the frame is, else FITS."),
             command_option("fits", "FITS", "FITS files."),
             command_option("xisf", "XISF", "XISF files.")},
            "input"},
        group, true);
    format.used_when = command_condition("output", {"images", "images_and_record"});
    p.push_back(format);
    p.push_back(command_parameter("overwrite", "Replace results",
                                  "Replaces results that exist already; without it a frame whose "
                                  "result exists fails. A frame is never replaced.",
                                  BooleanParameter{false}, group, true));
}

ProcessDeclaration make_star_alignment_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "star_alignment";
    declaration.label = "Star Alignment";
    declaration.summary = "Aligns frames onto a reference frame by their stars, whatever their "
                          "shift, rotation and scale, and resamples them onto its grid, ready to "
                          "be stacked.";
    const RegistrationOptions defaults;
    add_alignment_stars(declaration.parameters, defaults);
    add_alignment_matching(declaration.parameters, defaults);
    add_alignment_resampling(declaration.parameters, defaults);
    add_alignment_acceptance(declaration.parameters);
    add_alignment_output(declaration.parameters);
    return declaration;
}

void add_normalisation_reference_and_model(std::vector<ParameterDeclaration>& p,
                                           const LocalNormalisationOptions& defaults) {
    const char* const reference_group = "Reference";
    p.push_back(command_parameter(
        "reference", "Reference",
        "What the frames are brought to. Its gradients are those of the result.",
        ChoiceParameter{
            {command_option("best_frames", "Best frames integrated",
                            "an integration of the best frames by the measure below: a third "
                            "of them, at least 3, at most the number below; little noise."),
             command_option("best_frame", "Best frame", "the best frame by the measure below."),
             command_option("file", "File",
                            "the image named below, such as a frame set as the reference or an "
                            "integration with its gradient removed.")},
            "best_frames"},
        reference_group));
    ParameterDeclaration best =
        command_parameter("reference_frames", "Most frames",
                          "At most this many of the best frames make the reference.",
                          IntegerParameter{static_cast<std::int64_t>(defaults.reference_frames), 3,
                                           1000, 1, ControlScale::logarithmic, ""},
                          reference_group);
    best.used_when = ParameterCondition{"reference", {"best_frames"}};
    p.push_back(best);
    ParameterDeclaration criterion = command_parameter(
        "reference_criterion", "Best by", "How the frames are ranked for the reference.",
        ChoiceParameter{
            {command_option("star_signal", "Star signal",
                            "the light of the stars and how concentrated it is, against the "
                            "noise and the background."),
             command_option("psf_signal_weight", "PSF signal weight",
                            "the light of the stars inside their fitted profiles, as "
                            "Integration's weights by the PSF signal judge it; slower."),
             command_option("stars", "Stars", "the number of stars: the clearest sky.")},
            "star_signal"},
        reference_group, true);
    criterion.used_when = ParameterCondition{"reference", {"best_frames", "best_frame"}};
    p.push_back(criterion);

    const char* const model_group = "Model";
    std::vector<ChoiceOption> scales;
    for (const std::size_t scale : local_normalisation_scales()) {
        const std::string pixels = std::to_string(scale);
        scales.push_back(
            command_option(pixels, pixels + " px",
                           "structures larger than " + pixels + " pixels follow the reference."));
    }
    p.push_back(command_parameter(
        "scale", "Scale",
        "Structures of the frames larger than this follow the reference: the gradients of the "
        "sky. Smaller ones, such as satellite trails, stay for the rejection of Integration to "
        "judge. Smaller scales follow the reference more closely but take more of the frames' own "
        "structures with them.",
        ChoiceParameter{std::move(scales),
                        std::to_string(snapped_local_normalisation_scale(defaults.scale))},
        model_group));
    p.push_back(
        command_parameter("samples_per_scale", "Nodes per scale",
                          "Nodes of the smooth surface of the offsets per scale length.",
                          IntegerParameter{static_cast<std::int64_t>(defaults.samples_per_scale), 1,
                                           32, 1, ControlScale::linear, ""},
                          model_group, true));
    p.push_back(command_parameter(
        "match_brightness", "Match brightness",
        "Scales each frame so that its stars are as bright as the reference's, with a scale that "
        "changes evenly across the frame where its stars show such a change, as under a gradient "
        "of transparency; off keeps the scale at 1, offsets only.",
        BooleanParameter{true}, model_group));
}

void add_normalisation_outliers(std::vector<ParameterDeclaration>& p,
                                const LocalNormalisationOptions& defaults) {
    const char* const group = "Outliers";
    p.push_back(command_parameter(
        "outlier_rejection", "Reject outliers",
        "Leaves structures out of a frame's background that the reference does not show, such as "
        "satellite trails, planes and clouds, so that they do not bend the frame's offsets.",
        BooleanParameter{true}, group));
    p.push_back(command_parameter(
        "frame_threshold", "Frame limit",
        "With outlier rejection: a structure counts when it stands this many noise widths above "
        "the frame's background.",
        RealParameter{defaults.frame_threshold, 0.5, 50.0, 0.1, ControlScale::logarithmic, "σ", 2},
        group, true));
    p.push_back(command_parameter(
        "reference_threshold", "Reference limit",
        "With outlier rejection: and when the reference stands less than this many noise widths "
        "above its own background there.",
        RealParameter{defaults.reference_threshold, 0.5, 50.0, 0.1, ControlScale::logarithmic, "σ",
                      2},
        group, true));
    p.push_back(command_parameter(
        "hot_pixel_radius", "Hot pixel radius",
        "With outlier rejection: a structure that a median filter of this radius removes, a hot "
        "pixel, is no outlier; 0 for none.",
        IntegerParameter{static_cast<std::int64_t>(defaults.hot_pixel_radius), 0, 4, 1,
                         ControlScale::linear, "px"},
        group, true));
}

void add_normalisation_stars(std::vector<ParameterDeclaration>& p,
                             const LocalNormalisationOptions& defaults) {
    const char* const group = "Stars";
    p.push_back(command_parameter(
        "faintest_star_snr", "Faintest star",
        "The signal to noise ratio a star needs in the frame and in the reference to count for "
        "the brightness scale.",
        RealParameter{defaults.faintest_star_snr, 1.0, 1000.0, 1.0, ControlScale::logarithmic, "",
                      0},
        group, true));
    p.push_back(command_parameter(
        "rejection_limit", "Rejection limit",
        "Limit of the robust Chauvenet rejection of the stars' flux ratios: larger rejects more.",
        RealParameter{defaults.rejection_limit, 0.01, 1.0, 0.01, ControlScale::linear, "", 2},
        group, true));
    p.push_back(command_parameter(
        "growth", "Aperture",
        "The radius of the photometry in half widths of the stars at a tenth of their maximum. "
        "The brightness scale is corrected for the light outside it, measured on single stars in "
        "a wider aperture.",
        RealParameter{defaults.stars.growth, 0.55, 2.7, 0.05, ControlScale::linear, "", 2}, group,
        true));
    p.push_back(
        command_parameter("most_stars", "Most stars", "At most this many of the brightest stars.",
                          IntegerParameter{static_cast<std::int64_t>(defaults.stars.most_stars), 1,
                                           1000000, 1, ControlScale::logarithmic, ""},
                          group, true));
    p.push_back(command_parameter(
        "saturation", "Saturation",
        "Stars with a pixel above this share of the brightest sample do not count.",
        RealParameter{defaults.stars.saturation_level, 0.01, 1.0, 0.01, ControlScale::linear, "",
                      2},
        group, true));
    p.push_back(command_parameter("least_stars", "Least stars",
                                  "A frame needs this many star ratios for its brightness scale.",
                                  IntegerParameter{static_cast<std::int64_t>(defaults.least_stars),
                                                   3, 1000, 1, ControlScale::logarithmic, ""},
                                  group, true));
    p.push_back(command_parameter(
        "unmeasured_scale", "Without a scale",
        "What happens to a frame whose brightness scale cannot be measured, such as a frame in "
        "cloud.",
        ChoiceParameter{
            {command_option("skip", "Skip",
                            "no data file; Integration then stops at the frame, and "
                            "Preprocessing leaves it out with a warning, unless Integration may "
                            "fall back to the global normalisation."),
             command_option("mark_invalid", "Mark invalid",
                            "a data file marked invalid; Integration leaves the frame out."),
             command_option("offsets_only", "Offsets only",
                            "the scale is set to 1, the offsets are fitted.")},
            "skip"},
        group));
}

void add_normalisation_samples_and_outputs(std::vector<ParameterDeclaration>& p,
                                           const LocalNormalisationOptions& defaults) {
    const char* const sample_group = "Samples";
    p.push_back(command_parameter(
        "lowest_usable", "Lowest",
        "Samples at or below this take no part, such as edges of 0 around registered frames; "
        "Star Alignment writes NaN there.",
        RealParameter{defaults.lowest_usable, 0.0, 1.0, 0.00001, ControlScale::linear, "", 6},
        sample_group, true));
    p.push_back(command_parameter(
        "highest_usable", "Highest",
        "Samples at or above this take no part, such as the cores of bright stars.",
        RealParameter{defaults.highest_usable, 0.0, 1.0, 0.01, ControlScale::linear, "", 3},
        sample_group, true));
    p.push_back(command_parameter("fill_spacing", "Sample spacing",
                                  "Pixels between the samples of the background.",
                                  IntegerParameter{static_cast<std::int64_t>(defaults.fill_spacing),
                                                   8, 64, 1, ControlScale::linear, "px"},
                                  sample_group, true));

    const char* const output_group = "Outputs";
    p.push_back(command_parameter(
        "normalised_frames", "Normalised frames",
        "Also writes each frame normalised into the output folder, named with the suffix below, "
        "to look at; Integration needs only the data files.",
        BooleanParameter{false}, output_group));
    p.push_back(command_parameter("truncate", "Limit to 0 to 1",
                                  "Limits the normalised frames to 0 to 1.", BooleanParameter{true},
                                  output_group, true));
    p.push_back(command_parameter("save_reference", "Save the reference",
                                  std::string("Saves the reference used into the output folder "
                                              "as ") +
                                      local_normalisation_reference_file + ".",
                                  BooleanParameter{false}, output_group, true));
    p.push_back(command_parameter(
        "overwrite", "Replace files",
        "Replaces data files and normalised frames that exist; without it a frame whose file "
        "exists fails. A frame is never replaced.",
        BooleanParameter{false}, output_group));
}

ProcessDeclaration make_local_normalisation_declaration() {
    const LocalNormalisationOptions defaults;
    ProcessDeclaration declaration;
    declaration.identifier = "local_normalisation";
    declaration.label = "Local Normalisation";
    declaration.summary = "Brings registered frames to a reference pixel by pixel: the "
                          "brightness of their stars and the gradients of their sky. Writes a "
                          "data file per frame that Integration uses.";
    add_normalisation_reference_and_model(declaration.parameters, defaults);
    add_normalisation_outliers(declaration.parameters, defaults);
    add_normalisation_stars(declaration.parameters, defaults);
    add_normalisation_samples_and_outputs(declaration.parameters, defaults);
    return declaration;
}

} // namespace

const ProcessDeclaration& star_alignment_declaration() {
    static const ProcessDeclaration declaration = make_star_alignment_declaration();
    return declaration;
}

RegistrationOptions star_alignment_options(const ParameterSet& parameters,
                                           const std::optional<std::filesystem::path>& reference) {
    RegistrationOptions options;
    if (parameters.choice("reference") == "marked" ||
        parameters.choice("reference") == "open_image") {
        options.reference = reference;
    }
    options.detection.faintest = parameters.real("faintest");
    options.detection.largest = parameters.real("largest");
    options.matching.model = transform_model_from_identifier(parameters.choice("model"))
                                 .value_or(options.matching.model);
    options.matching.distortion = parameters.boolean("distortion");
    options.align_channels = parameters.boolean("align_channels");
    options.matching.allow_mirrored = parameters.boolean("allow_mirrored");
    options.matching.minimum_pairs = static_cast<std::size_t>(parameters.integer("minimum_pairs"));
    options.matching.match_radius = parameters.real("match_radius");
    options.matching.scale_tolerance = parameters.real("scale_tolerance");
    options.interpolation =
        find_interpolation(parameters.choice("interpolation")).value_or(options.interpolation);
    options.ringing_limit = parameters.real("ringing_limit");
    options.acceptance.minimum_stars =
        static_cast<std::size_t>(parameters.integer("minimum_stars"));
    options.acceptance.maximum_fwhm_ratio = parameters.real("maximum_fwhm_ratio");
    options.acceptance.maximum_elongation = parameters.real("maximum_elongation");
    options.acceptance.maximum_rms_residual = parameters.real("maximum_rms");
    return options;
}

RegistrationOutput star_alignment_output(const ParameterSet& parameters) {
    RegistrationOutput output;
    const std::string& written = parameters.choice("output");
    output.write_images = written != "record";
    if (written != "images") {
        output.record = star_alignment_record_file;
    }
    const std::string& format = parameters.choice("format");
    if (format == "fits") {
        output.format = FileFormat::fits;
    } else if (format == "xisf") {
        output.format = FileFormat::xisf;
    }
    output.overwrite = parameters.boolean("overwrite");
    return output;
}

const ProcessDeclaration& local_normalisation_declaration() {
    static const ProcessDeclaration declaration = make_local_normalisation_declaration();
    return declaration;
}

LocalNormalisationOptions local_normalisation_options(const ParameterSet& parameters,
                                                      const std::filesystem::path& output_directory,
                                                      const std::filesystem::path& reference_file) {
    LocalNormalisationOptions options;
    options.reference =
        normalisation_reference_from(parameters.choice("reference")).value_or(options.reference);
    if (options.reference == NormalisationReference::file) {
        options.reference_file = reference_file;
    }
    options.reference_frames = static_cast<std::size_t>(parameters.integer("reference_frames"));
    options.reference_criterion = reference_criterion_from(parameters.choice("reference_criterion"))
                                      .value_or(options.reference_criterion);
    options.scale = static_cast<double>(std::stoul(parameters.choice("scale")));
    options.samples_per_scale = static_cast<std::size_t>(parameters.integer("samples_per_scale"));
    options.match_brightness = parameters.boolean("match_brightness");
    options.outlier_rejection = parameters.boolean("outlier_rejection");
    options.frame_threshold = parameters.real("frame_threshold");
    options.reference_threshold = parameters.real("reference_threshold");
    options.hot_pixel_radius = static_cast<std::size_t>(parameters.integer("hot_pixel_radius"));
    options.faintest_star_snr = parameters.real("faintest_star_snr");
    options.rejection_limit = parameters.real("rejection_limit");
    options.stars.growth = parameters.real("growth");
    options.stars.most_stars = static_cast<std::size_t>(parameters.integer("most_stars"));
    options.stars.saturation_level = parameters.real("saturation");
    options.least_stars = static_cast<std::size_t>(parameters.integer("least_stars"));
    options.unmeasured_scale = unmeasured_scale_from(parameters.choice("unmeasured_scale"))
                                   .value_or(options.unmeasured_scale);
    options.lowest_usable = parameters.real("lowest_usable");
    options.highest_usable = parameters.real("highest_usable");
    options.fill_spacing = static_cast<std::size_t>(parameters.integer("fill_spacing"));
    options.write_normalised_frames = parameters.boolean("normalised_frames");
    options.truncate = parameters.boolean("truncate");
    options.overwrite = parameters.boolean("overwrite");
    options.output_directory = output_directory;
    if (parameters.boolean("save_reference")) {
        options.reference_output = output_directory / local_normalisation_reference_file;
    }
    return options;
}

} // namespace starbench
