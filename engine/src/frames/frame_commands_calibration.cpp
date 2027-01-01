// SPDX-License-Identifier: GPL-3.0-or-later

// The declarations of Calibration, Cosmetic Correction and Debayer and their conversions into the
// engine's options (starbench/frame_commands.h).

#include <starbench/frame_commands.h>

#include "frame_commands_parts.h"

#include <starbench/colour_filter_array.h>
#include <starbench/defects.h>
#include <starbench/line_pattern.h>

#include <string>
#include <utility>

namespace starbench {

namespace {

using detail::command_option;
using detail::command_parameter;

ParameterDeclaration boolean(const char* identifier, const char* label, const char* help,
                             bool value, const char* group, bool advanced = false) {
    return command_parameter(identifier, label, help, BooleanParameter{value}, group, advanced);
}

ParameterDeclaration real(const char* identifier, const char* label, const char* help,
                          RealParameter kind, const char* group, bool advanced = false) {
    return command_parameter(identifier, label, help, std::move(kind), group, advanced);
}

ParameterDeclaration choice(const char* identifier, const char* label, const char* help,
                            std::vector<ChoiceOption> options, std::string value,
                            const char* group) {
    return command_parameter(identifier, label, help,
                             ChoiceParameter{std::move(options), std::move(value)}, group);
}

ChoiceOption option(std::string_view identifier, const char* label, const char* help) {
    return command_option(std::string(identifier), label, help);
}

void add_calibration_dark(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Dark";
    ParameterDeclaration dark_bias = choice(
        "dark_includes_bias", "Contains the bias",
        "Whether the master dark still contains the bias, as a master made from plain dark "
        "frames does: it is then subtracted as it is, and a master bias is not needed. Without "
        "it the master dark holds the dark current only, and the master bias is subtracted as "
        "well.",
        {option("automatic", "Automatic",
                "no where the dark's HISTORY says a master was subtracted when it was made; "
                "else, with a master bias, yes where the dark's median lies above half the "
                "bias's; else yes. The line below says what it gives."),
         option("yes", "Yes", "a dark made from plain dark frames, subtracted as it is."),
         option("no", "No", "the dark current only; the master bias is subtracted as well.")},
        "automatic", group);
    // Settings written when this was a switch keep their value.
    std::get<ChoiceParameter>(dark_bias.kind).former_options = {
        FormerChoiceOption{.identifier = "true", .read_as = "yes"},
        FormerChoiceOption{.identifier = "false", .read_as = "no"}};
    parameters.push_back(std::move(dark_bias));
    ParameterDeclaration optimisation = choice(
        "dark_optimisation", "Dark optimisation",
        "Whether the dark current of the master dark is fitted to each light by a factor.",
        {option("automatic", "Automatic",
                "a dark that fits the lights by exposure, temperature and gain is subtracted as it "
                "is, one that does not fit is optimised. For a dark that fits, the factor is "
                "measured all the same if there is a master bias or the dark is free of the bias, "
                "and a warning names it where it lies more than three of its standard errors and "
                "more than 0.1 from 1: the dark then fits by its header only."),
         option("always", "Always",
                "for each light the factor that leaves the least noise of the dark current, "
                "measured on the pixels of strong dark current (warm and hot pixels), each less "
                "the median of its neighbours, so that stars, nebulae, gradients and vignetting "
                "do not move it; pixels in stars and outliers are left out. A factor whose "
                "uncertainty exceeds both 5 % of it and 0.025 is not used: the dark is then "
                "subtracted as it is, with a warning. It needs the dark current apart from the "
                "bias: a dark that contains the bias needs a master bias, without one it is "
                "subtracted as it is."),
         option("never", "Never", "subtracted as it is, or scaled by the dark time (below).")},
        "automatic", group);
    // Settings written when the choice had two options keep their meaning.
    std::get<ChoiceParameter>(optimisation.kind).former_options = {
        FormerChoiceOption{.identifier = "optimise", .read_as = "always"},
        FormerChoiceOption{.identifier = "off", .read_as = "never"}};
    // Settings written before this choice existed name scale_dark: they keep their meaning.
    std::get<ChoiceParameter>(optimisation.kind).implied_by = {
        ImpliedOption{.option = "never", .by = {"scale_dark"}}};
    parameters.push_back(std::move(optimisation));
    ParameterDeclaration threshold =
        real("dark_optimisation_threshold", "Strong dark current",
             "The pixels the optimisation measures: those whose dark current lies more than this "
             "many standard deviations above its median.",
             RealParameter{3.0, 0.0, 10.0, 0.5, ControlScale::linear, "σ", 1}, group, true);
    threshold.used_when = ParameterCondition{"dark_optimisation", {"automatic", "always"}};
    parameters.push_back(std::move(threshold));
    ParameterDeclaration window = command_parameter(
        "dark_optimisation_window", "Optimisation square",
        "The side of the square in the middle of the frame that the optimisation measures, in "
        "pixels; 0 for the whole frame.",
        IntegerParameter{0, 0, 65536, 256, ControlScale::linear, "px"}, group, true);
    window.used_when = ParameterCondition{"dark_optimisation", {"automatic", "always"}};
    parameters.push_back(std::move(window));
    ParameterDeclaration scale = boolean(
        "scale_dark", "Scale by dark time",
        "Scales the dark current by the ratio of the light's dark time to the dark's (DARKTIME, "
        "else the exposure of one frame: DIT, else EXPTIME or EXPOSURE where no TEXPTIME marks a "
        "total of several exposures), so that a dark of another exposure can be used. A light "
        "without one is left out. A dark that contains the bias needs a master bias for this.",
        false, group);
    scale.used_when = ParameterCondition{"dark_optimisation", {"never"}};
    parameters.push_back(std::move(scale));
}

void add_calibration_flat(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Flat";
    const auto normalisation = [](FlatNormalisation value) {
        return flat_normalisation_identifier(value);
    };
    parameters.push_back(choice(
        "flat_normalisation", "Flat normalisation",
        "How the master flat is scaled to a mean of 1: each group of its samples is divided by "
        "its own trimmed mean.",
        {option(normalisation(FlatNormalisation::automatic), "Automatic",
                "per CFA colour for raw colour data whose pattern the header or the XISF file "
                "names, per CFA site for raw data with a pattern of another kind, per channel "
                "otherwise."),
         option(normalisation(FlatNormalisation::per_channel), "Per channel",
                "each channel by its own mean."),
         option(normalisation(FlatNormalisation::per_cfa_colour), "Per CFA colour",
                "red, green and blue of raw colour data each by its own mean, the two greens "
                "together; needs the flat's Bayer pattern."),
         option(normalisation(FlatNormalisation::per_cfa_site), "Per CFA site",
                "each of the four places of the 2 × 2 cell of raw colour data by its own mean; "
                "the pattern need not be known.")},
        std::string(normalisation(FlatNormalisation::automatic)), group));
    parameters.push_back(real(
        "flat_trim", "Trimmed share",
        "The share of the flat's samples left out at each end before its mean is taken, so that "
        "dust shadows, dead columns, hot pixels and dark corners do not move it; 0 takes the "
        "plain mean.",
        RealParameter{5.0, 0.0, 49.0, 0.5, ControlScale::linear, "%", 1}, group));
    parameters.push_back(real(
        "minimum_flat", "Lowest flat value",
        "Samples where the scaled flat is below this value have no usable flat and become NaN, "
        "rather than being divided by almost nothing.",
        RealParameter{0.005, 0.001, 0.5, 0.001, ControlScale::logarithmic, "", 3}, group));
}

void add_calibration_pedestals(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Pedestals";
    const auto input = [](InputPedestal value) { return input_pedestal_identifier(value); };
    parameters.push_back(choice(
        "input_pedestal", "Input pedestal",
        "The pedestal subtracted from every light and master before anything else, in data "
        "numbers of 16 bits.",
        {option(input(InputPedestal::none), "None", "nothing is subtracted."),
         option(input(InputPedestal::keyword), "From keyword",
                "each file's own header keyword (below), PEDESTAL by default; a file without it "
                "has none."),
         option(input(InputPedestal::literal), "Fixed", "the value below, from every file.")},
        std::string(input(InputPedestal::keyword)), group));
    ParameterDeclaration input_value =
        real("input_pedestal_value", "Input value",
             "The pedestal subtracted from every file, in data numbers of 16 bits; used with a "
             "fixed input pedestal.",
             RealParameter{0.0, 0.0, 65535.0, 1.0, ControlScale::linear, "DN", 0}, group);
    input_value.used_when =
        ParameterCondition{"input_pedestal", {std::string(input(InputPedestal::literal))}};
    parameters.push_back(input_value);
    const auto output = [](OutputPedestal value) { return output_pedestal_identifier(value); };
    parameters.push_back(choice(
        "output_pedestal_mode", "Output pedestal",
        "Added to every result and recorded as PEDESTAL, so that values below 0 (noise around a "
        "background near the bias) keep their values in integer files and in programs that cut "
        "them.",
        {option(output(OutputPedestal::literal), "Fixed", "the value below for every frame."),
         option(output(OutputPedestal::automatic), "Automatic",
                "for each frame the least whole number of data numbers, at most 1000, that "
                "leaves no more than the share below under 0.")},
        std::string(output(OutputPedestal::literal)), group));
    ParameterDeclaration output_value =
        real("output_pedestal", "Output value",
             "The pedestal added to every result, in data numbers of 16 bits; used with a fixed "
             "output pedestal.",
             RealParameter{0.0, 0.0, 65535.0, 1.0, ControlScale::linear, "DN", 0}, group);
    output_value.used_when =
        ParameterCondition{"output_pedestal_mode", {std::string(output(OutputPedestal::literal))}};
    parameters.push_back(output_value);
    ParameterDeclaration limit =
        real("automatic_pedestal_limit", "Share below 0",
             "The share of a frame's samples that the automatic output pedestal may leave below "
             "0; used with an automatic output pedestal.",
             RealParameter{0.01, 0.0, 5.0, 0.001, ControlScale::linear, "%", 3}, group);
    limit.used_when = ParameterCondition{"output_pedestal_mode",
                                         {std::string(output(OutputPedestal::automatic))}};
    parameters.push_back(limit);
}

void add_calibration_output(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Output";
    parameters.push_back(
        choice("file_format", "File format",
               "The format of the results; the name of each is the light's with the suffix and the "
               "format's extension.",
               {option("input", "As the light",
                       "FITS or XISF as the light is; lights of other formats give FITS."),
                option("fits", "FITS", "always FITS."), option("xisf", "XISF", "always XISF.")},
               "input", group));
    parameters.push_back(choice(
        "sample_format", "Sample format",
        "How the results store their samples. Floating point keeps values below 0 and above 1; "
        "the integer formats limit them to 0 to 1, NaN becoming 0.",
        {option("float32", "32-bit float", "keeps every value; for further processing."),
         option("uint16", "16-bit integer",
                "half the size; values below 0 are cut, so an output pedestal is advised."),
         option("uint32", "32-bit unsigned integer",
                "values below 0 are cut, so an output pedestal is advised.")},
        "float32", group));
    parameters.push_back(boolean(
        "clip", "Limit to 0 to 1",
        "Cuts the results to 0 to 1 also in floating point. Off, they keep their values, so that "
        "noise below 0 does not raise the mean of a dark background.",
        true, group));
    // Named overwrite, as when it was a switch, so that settings of that time keep their value.
    ParameterDeclaration existing = choice(
        "overwrite", "Existing results",
        "What becomes of a light whose result is in the output folder already. A light itself "
        "is never replaced.",
        {option("skip", "Skip",
                "keeps the result and calibrates the others, so that a second run does the "
                "lights that failed or were added."),
         option("replace", "Replace", "writes the result again."),
         option("fail", "Fail", "reports the light as failed.")},
        "skip", group);
    std::get<ChoiceParameter>(existing.kind).former_options = {
        FormerChoiceOption{.identifier = "true", .read_as = "replace"},
        FormerChoiceOption{.identifier = "false", .read_as = "fail"}};
    parameters.push_back(std::move(existing));
}

void add_calibration_overscan_and_checks(std::vector<ParameterDeclaration>& parameters) {
    TextParameter overscan_text;
    overscan_text.maximum_length = 200;
    overscan_text.examples = {"8,0,4000,3000; 0,0,8,3000 > 8,0,4000,3000"};
    parameters.push_back(command_parameter(
        "overscan", "Overscan",
        "For sensors with covered (overscan) areas: the image area as x,y,width,height, then for "
        "each of up to four regions source > target, separated by semicolons. The median of "
        "each source is subtracted from its target, then the frames are cut to the image area. "
        "Masters of the image area's size count as corrected already. Empty for none.",
        std::move(overscan_text), "Overscan", true));

    const char* const group = "Checks";
    parameters.push_back(boolean(
        "detect_data_numbers", "Detect data numbers",
        "Takes a file whose samples are in data numbers (0 to 65535) rather than in 0 to 1 back "
        "to 0 to 1, and says so in the frame's warnings. A master dark on the scale of another bit "
        "depth than the lights, such as 12 bits for 16, is taken to theirs.",
        true, group, true));
    parameters.push_back(boolean(
        "skip_empty_frames", "Skip empty frames",
        "Leaves out a light with no finite sample other than 0 and writes no result for it.", true,
        group, true));
    parameters.push_back(boolean("measure_noise", "Measure the noise",
                                 "Measures the noise of each channel of every result and records "
                                 "it as NOISE00, NOISE01, ...",
                                 true, group, true));
    parameters.push_back(boolean(
        "stop_on_error", "Stop at a failure",
        "Stops at the first light that fails; the lights after it are not started. Off, the "
        "other lights are calibrated.",
        false, group, true));
}

/// The cosmetic correction within the run: the options and defaults of Cosmetic Correction. The
/// window puts the defect map and the defect list into this section, below its switch.
void add_calibration_cosmetic(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Cosmetic Correction";
    const ParameterCondition cosmetic_on{.parameter = "cosmetic_correction"};
    const auto when = [&](const char* parameter) {
        return ParameterCondition{.parameter = parameter, .all = {cosmetic_on}};
    };
    parameters.push_back(boolean(
        "cosmetic_correction", "On",
        "Replaces the defective pixels of each light within the run, as Cosmetic Correction does "
        "with the same settings: after the bias, the dark, the flat and a fixed output pedestal, "
        "before an automatic pedestal is chosen, the noise measured and the results limited to "
        "0 to 1. Its sources are the master dark, the defect map and the defect list, and what "
        "it finds in each light.",
        false, group, true));
    parameters.push_back(boolean("cosmetic_from_dark", "From the master dark",
                                 "Takes the hot and cold pixels and defective columns of the "
                                 "master dark, as the run loaded it, when a master dark is given.",
                                 true, group, true));
    parameters.back().used_when = cosmetic_on;
    const auto dark_limit = [&](const char* identifier, const char* label, const char* help,
                                RealParameter kind) {
        ParameterDeclaration parameter =
            real(identifier, label, help, std::move(kind), group, true);
        parameter.used_when = when("cosmetic_from_dark");
        parameters.push_back(std::move(parameter));
    };
    dark_limit("cosmetic_dark_hot_sigma", "Dark hot limit",
               "Pixels of the master dark more than this many noise units above the median of "
               "their neighbours are hot; 0 leaves the test out.",
               RealParameter{20.0, 0.0, 200.0, 1.0, ControlScale::linear, "σ", 1});
    dark_limit("cosmetic_dark_cold_sigma", "Dark cold limit",
               "Pixels of the master dark more than this many noise units below it are cold; 0 "
               "leaves the test out.",
               RealParameter{20.0, 0.0, 200.0, 1.0, ControlScale::linear, "σ", 1});
    dark_limit("cosmetic_dark_hot_share", "Hottest share",
               "The share of the pixels of the master dark that are hot in any case, the hottest "
               "first; 0 for none.",
               RealParameter{0.0, 0.0, 5.0, 0.01, ControlScale::linear, "%", 2});
    dark_limit("cosmetic_dark_cold_share", "Coldest share",
               "The share of the pixels of the master dark that are cold in any case, the coldest "
               "first; 0 for none.",
               RealParameter{0.0, 0.0, 5.0, 0.01, ControlScale::linear, "%", 2});
    dark_limit("cosmetic_dark_column_sigma", "Column limit",
               "Columns of the master dark more than this many robust deviations from the others "
               "are defective in their whole height; 0 for none.",
               RealParameter{5.0, 0.0, 50.0, 0.5, ControlScale::linear, "σ", 1});
    parameters.push_back(boolean("cosmetic_detect", "Find defects in each light",
                                 "Finds pixels in each calibrated light that are far above or "
                                 "below their neighbours and sharper than a star, such as hot "
                                 "pixels and cosmic-ray hits.",
                                 true, group, true));
    parameters.back().used_when = cosmetic_on;
    parameters.push_back(boolean(
        "cosmetic_series", "Find defects that recur in the lights",
        "Averages the calibrated lights, each against its own noise, and finds the pixels that "
        "stand above or below their neighbours at the same place in nine lights of ten: hot "
        "pixels too faint to be told from a star in one light. They are replaced in every light. "
        "Calibrates the lights once more before; needs at least 8 lights, with fewer it finds "
        "nothing and says so.",
        true, group, true));
    parameters.back().used_when = cosmetic_on;
    // The limits and the test across the colours are read by the detection in each light and by
    // the series alike.
    const auto detection = [&](ParameterDeclaration parameter) {
        parameter.used_when =
            ParameterCondition{.parameter = "cosmetic_detect",
                               .all = {cosmetic_on},
                               .any = {ParameterCondition{.parameter = "cosmetic_series"}}};
        parameters.push_back(std::move(parameter));
    };
    detection(real("cosmetic_hot_sigma", "Hot limit",
                   "Pixels more than this many noise units above the median of their neighbours, "
                   "and too sharp for a star, are hot.",
                   RealParameter{5.0, 2.0, 50.0, 0.5, ControlScale::linear, "σ", 1}, group, true));
    detection(real("cosmetic_cold_sigma", "Cold limit",
                   "Pixels more than this many noise units below the median of their neighbours, "
                   "and below the darker quarter of the pixels around, are cold.",
                   RealParameter{5.0, 2.0, 50.0, 0.5, ControlScale::linear, "σ", 1}, group, true));
    ParameterDeclaration sharpest = real(
        "cosmetic_star_fwhm", "Sharpest stars",
        "The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a "
        "defect, and hot pixels of the sources that lie in such a star keep their values. "
        "Automatic (0) measures the stars of each light and takes 0.8 × their median FWHM, at "
        "most 2 px; 1 px with fewer than 10 stars; for raw colour lights 2 px where defects are "
        "found with Look at the other colours, else 1 px. A value set by hand from 0.5 px on "
        "gets a warning where it lies above the stars' width.",
        RealParameter{automatic_star_fwhm, 0.0, 5.0, 0.1, ControlScale::linear, "px", 1, 0.5},
        group, true);
    sharpest.used_when = cosmetic_on;
    parameters.push_back(std::move(sharpest));
    detection(boolean("cosmetic_cfa_star_test", "Look at the other colours",
                      "In raw colour lights a pixel is kept as part of a star when the pixels of "
                      "the other colours next to it carry the star's light on both axes; a hot "
                      "pixel lights none of them.",
                      true, group, true));
    const auto neighbours = [](DefectNeighbours value) {
        return defect_neighbours_identifier(value);
    };
    ParameterDeclaration around = choice(
        "cosmetic_neighbours", "Neighbours",
        "The pixels a defect is compared with and replaced by the median of.",
        {option(neighbours(DefectNeighbours::automatic), "Automatic",
                "of the same colour for a raw colour light whose header names its Bayer pattern, "
                "adjacent otherwise."),
         option(neighbours(DefectNeighbours::adjacent), "Adjacent", "the eight adjacent pixels."),
         option(neighbours(DefectNeighbours::cfa), "Same colour",
                "the eight pixels of the same colour, two pixels away, for raw colour lights.")},
        std::string(neighbours(DefectNeighbours::automatic)), group);
    around.advanced = true;
    around.used_when = cosmetic_on;
    parameters.push_back(std::move(around));
}

/// Defects, as settings written before the cosmetic correction within the run name them: a
/// window shows the section only while its switch is on.
void add_calibration_defects(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Defects";
    const ParameterCondition cosmetic_off{.parameter = "cosmetic_correction", .when_on = false};
    parameters.push_back(boolean(
        "detect_defects", "Find defects in each light",
        "Finds pixels in each calibrated light that are far above or below their neighbours and "
        "sharper than a star, such as hot pixels and cosmic-ray hits, and replaces them by the "
        "median of their neighbours.",
        false, group, true));
    parameters.back().used_when = cosmetic_off;
    parameters.push_back(
        real("hot_sigma", "Hot limit",
             "Pixels more than this many noise units above the median of their neighbours, and too "
             "sharp for a star, are hot; used when defects are found in the lights.",
             RealParameter{5.0, 2.0, 50.0, 0.5, ControlScale::linear, "σ", 1}, group, true));
    parameters.back().used_when = cosmetic_off;
    parameters.push_back(real(
        "cold_sigma", "Cold limit",
        "Pixels more than this many noise units below the median of their neighbours, and below "
        "the darker quarter of the pixels around, are cold; used when defects are found in the "
        "lights.",
        RealParameter{5.0, 2.0, 50.0, 0.5, ControlScale::linear, "σ", 1}, group, true));
    parameters.back().used_when = cosmetic_off;
    parameters.push_back(real(
        "star_fwhm", "Sharpest stars",
        "The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a "
        "defect, and hot pixels of the defect map that lie in such a star keep their values. "
        "Automatic (0) chooses it for each light as in the cosmetic correction; otherwise from "
        "0.5 px.",
        RealParameter{automatic_star_fwhm, 0.0, 5.0, 0.1, ControlScale::linear, "px", 1, 0.5},
        group, true));
    parameters.back().used_when = cosmetic_off;
}

ProcessDeclaration make_calibration_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "calibration";
    declaration.label = "Calibration";
    declaration.summary = "Each light has its pedestal, the bias and the dark current subtracted "
                          "and is divided by the flat scaled to a mean of 1.";
    declaration.keeps_size = true;
    // The cosmetic correction within the run takes up its test across the colours of raw frames.
    declaration.credits = cosmetic_correction_credits();
    // Most nights need the defaults of the flat and the pedestals; their titles say what holds.
    declaration.folded_groups = {"Flat", "Pedestals"};
    add_calibration_dark(declaration.parameters);
    add_calibration_flat(declaration.parameters);
    add_calibration_pedestals(declaration.parameters);
    add_calibration_output(declaration.parameters);
    add_calibration_overscan_and_checks(declaration.parameters);
    add_calibration_cosmetic(declaration.parameters);
    add_calibration_defects(declaration.parameters);
    return declaration;
}

void add_cosmetic_detection(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Detection";
    parameters.push_back(boolean("detect", "Find defects in each frame",
                                 "Finds pixels in each frame that are far above or below their "
                                 "neighbours and sharper than a star, such as hot pixels and "
                                 "cosmic-ray hits.",
                                 true, group));
    parameters.push_back(boolean(
        "series", "Find defects that recur in the frames",
        "Averages the frames, each against its own noise, and finds the pixels that stand above "
        "or below their neighbours at the same place in nine frames of ten: hot pixels too faint "
        "to be told from a star in one frame. They are replaced in every frame. Reads the frames "
        "once more; needs at least 8 frames, with fewer it finds nothing and says so.",
        true, group));
    parameters.push_back(real("hot_sigma", "Hot limit",
                              "Pixels more than this many noise units above the median of their "
                              "neighbours, and too sharp for a star, are hot.",
                              RealParameter{5.0, 2.0, 50.0, 0.5, ControlScale::linear, "σ", 1},
                              group));
    parameters.push_back(real("cold_sigma", "Cold limit",
                              "Pixels more than this many noise units below the median of their "
                              "neighbours, and below the darker quarter of the pixels around, "
                              "are cold.",
                              RealParameter{5.0, 2.0, 50.0, 0.5, ControlScale::linear, "σ", 1},
                              group));
    parameters.push_back(real(
        "star_fwhm", "Sharpest stars",
        "The FWHM of the cores of the sharpest stars, in pixels: nothing as wide is taken for a "
        "defect. Automatic (0) measures the stars of each frame and takes 0.8 × their median "
        "FWHM, at most 2 px; 1 px with fewer than 10 stars; for raw colour frames 2 px where "
        "defects are found with Look at the other colours, else 1 px. A value set by hand from "
        "0.5 px on gets a warning where it lies above the stars' width, since their cores are "
        "then taken for defects.",
        RealParameter{automatic_star_fwhm, 0.0, 5.0, 0.1, ControlScale::linear, "px", 1, 0.5},
        group));
    parameters.push_back(boolean("cfa_star_test", "Look at the other colours",
                                 "In raw colour frames a pixel is kept as part of a star when "
                                 "the pixels of the other colours next to it carry the star's "
                                 "light on both axes; a hot pixel lights none of them.",
                                 true, group));
    const auto neighbours = [](DefectNeighbours value) {
        return defect_neighbours_identifier(value);
    };
    parameters.push_back(choice(
        "neighbours", "Neighbours",
        "The pixels a defect is compared with and replaced by the median of.",
        {option(neighbours(DefectNeighbours::automatic), "Automatic",
                "of the same colour for a raw colour frame whose header names its Bayer pattern, "
                "adjacent otherwise."),
         option(neighbours(DefectNeighbours::adjacent), "Adjacent", "the eight adjacent pixels."),
         option(neighbours(DefectNeighbours::cfa), "Same colour",
                "the eight pixels of the same colour, two pixels away, for raw colour frames.")},
        std::string(neighbours(DefectNeighbours::automatic)), group));
}

void add_cosmetic_dark(std::vector<ParameterDeclaration>& parameters) {
    const char* const group = "Master Dark";
    parameters.push_back(real("dark_hot_sigma", "Hot limit",
                              "Pixels of the master dark more than this many noise units above "
                              "the median of their neighbours are hot; 0 leaves the test out.",
                              RealParameter{20.0, 0.0, 200.0, 1.0, ControlScale::linear, "σ", 1},
                              group, true));
    parameters.push_back(real("dark_cold_sigma", "Cold limit",
                              "Pixels of the master dark more than this many noise units below "
                              "it are cold; 0 leaves the test out.",
                              RealParameter{20.0, 0.0, 200.0, 1.0, ControlScale::linear, "σ", 1},
                              group, true));
    parameters.push_back(real("dark_hot_share", "Hottest share",
                              "The share of the pixels of the master dark that are hot in any "
                              "case, the hottest first; 0 for none.",
                              RealParameter{0.0, 0.0, 5.0, 0.01, ControlScale::linear, "%", 2},
                              group, true));
    parameters.push_back(real("dark_cold_share", "Coldest share",
                              "The share of the pixels of the master dark that are cold in any "
                              "case, the coldest first; 0 for none.",
                              RealParameter{0.0, 0.0, 5.0, 0.01, ControlScale::linear, "%", 2},
                              group, true));
    parameters.push_back(real("dark_hot_level", "Hot level",
                              "Every pixel of the master dark above this level (0 to 1) is hot "
                              "as well; 0 for none.",
                              RealParameter{0.0, 0.0, 1.0, 0.001, ControlScale::linear, "", 4},
                              group, true));
    parameters.push_back(real("dark_column_sigma", "Column limit",
                              "Columns of the master dark more than this many robust deviations "
                              "from the others are defective in their whole height; 0 for none.",
                              RealParameter{5.0, 0.0, 50.0, 0.5, ControlScale::linear, "σ", 1},
                              group, true));
}

/// The line pattern, removed after the defects (starbench/line_pattern.h).
void add_cosmetic_lines(ProcessDeclaration& declaration) {
    auto& parameters = declaration.parameters;
    const char* const group = "Line Pattern";
    const ParameterCondition when_lines{.parameter = "line_pattern"};
    parameters.push_back(boolean(
        "line_pattern", "Remove line pattern",
        "Measures an offset of each row and column of each frame against the sky beside it and "
        "subtracts it: the banding of many cameras, which differs from frame to frame. Stars, "
        "nebulae, galaxies and the gradient stay. The noise keywords of calibration are measured "
        "again.",
        false, group));
    const auto lines = [](PatternLines value) { return pattern_lines_identifier(value); };
    parameters.push_back(
        choice("line_lines", "Lines",
               "Which lines carry the pattern; a direction without one is left as it is.",
               {option(lines(PatternLines::both), "Rows and columns", "both directions."),
                option(lines(PatternLines::rows), "Rows", "the rows only."),
                option(lines(PatternLines::columns), "Columns", "the columns only.")},
               std::string(lines(PatternLines::both)), group));
    parameters.back().used_when = when_lines;
    parameters.push_back(boolean("line_partial", "Partly defective lines",
                                 "Also finds lines whose offset changes part way, such as a "
                                 "column that sits higher from one row on, and corrects each part "
                                 "on its own.",
                                 true, group));
    parameters.back().used_when = when_lines;
    parameters.push_back(real("line_partial_limit", "Step limit",
                              "How certain a change of offset along a line must be, in units of "
                              "its uncertainty; higher finds fewer.",
                              RealParameter{8.0, 4.0, 50.0, 0.5, ControlScale::linear, "σ", 1},
                              group));
    parameters.back().used_when =
        ParameterCondition{.parameter = "line_partial", .all = {when_lines}};
    parameters.push_back(command_parameter(
        "line_pieces", "Pieces along a line",
        "Measures each line in this many pieces, joined smoothly, for an offset that changes "
        "gradually along it; 1 gives each line one offset.",
        IntegerParameter{1, 1, 16, 1, ControlScale::linear, ""}, group));
    parameters.back().used_when = when_lines;
    parameters.push_back(real("line_protection", "Object limit",
                              "Areas brighter than the smoothed background by more than this "
                              "many noise units, or darker by more than twice as many, are left "
                              "out of the measurement of their lines.",
                              RealParameter{3.0, 1.5, 10.0, 0.1, ControlScale::linear, "σ", 1},
                              group));
    parameters.back().used_when = when_lines;
    parameters.push_back(real(
        "line_scale", "Background scale",
        "The size of the cells of the background surface, in pixels; a pattern that changes over "
        "fewer lines than about half of this is removed.",
        RealParameter{64.0, 16.0, 1024.0, 1.0, ControlScale::logarithmic, "px", 0}, group));
    parameters.back().used_when = when_lines;
    parameters.push_back(boolean(
        "line_per_colour", "Each colour on its own",
        "Raw colour frames whose header names the Bayer pattern are measured colour by colour.",
        true, group));
    parameters.back().used_when = when_lines;
    declaration.folded_groups.emplace_back(group);
}

ProcessDeclaration make_cosmetic_correction_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "cosmetic_correction";
    declaration.label = "Cosmetic Correction";
    declaration.summary = "Replaces the hot, cold and dead pixels and the defective columns of "
                          "frames by the median of their neighbours.";
    add_cosmetic_detection(declaration.parameters);
    add_cosmetic_dark(declaration.parameters);
    add_cosmetic_lines(declaration);
    detail::add_frame_output_parameters(declaration);
    declaration.credits = cosmetic_correction_credits();
    return declaration;
}

ProcessDeclaration make_debayer_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "debayer";
    declaration.label = "Debayer";
    declaration.summary = "Makes the raw frames of a one-shot colour camera, in which each pixel "
                          "saw one colour of a Bayer pattern, into colour images.";
    declaration.keeps_size = false;
    auto& parameters = declaration.parameters;
    const auto method = [](DebayerMethod value) { return debayer_method_identifier(value); };
    parameters.push_back(choice(
        "method", "Method",
        "How the two colours each pixel did not see are found from its neighbours.",
        {option(method(DebayerMethod::rcd), "RCD",
                "ratio corrected demosaicing: sharp, with round stars and the fewest colour "
                "fringes; for most frames."),
         option(method(DebayerMethod::vng), "VNG",
                "variable number of gradients: interpolates along the directions of least "
                "change."),
         option(method(DebayerMethod::bilinear), "Bilinear",
                "the mean of the nearest pixels of each colour: soft, with colour fringes at "
                "stars; the flux of each colour is kept closest."),
         option(method(DebayerMethod::superpixel), "Superpixel",
                "each cell of 2 × 2 pixels becomes one pixel: half the width and height, nothing "
                "interpolated; the astrometric solution is removed.")},
        std::string(method(DebayerMethod::rcd)), "Debayering"));
    parameters.push_back(choice(
        "pattern", "Bayer pattern", "The colours of the top left cell of 2 × 2 pixels.",
        {option("auto", "From the frame",
                "the colour filter array of an XISF file, else BAYERPAT moved by XBAYROFF and "
                "YBAYROFF and by the row order of a FITS file; a frame without them fails."),
         option("RGGB", "RGGB", "red at the top left."),
         option("BGGR", "BGGR", "blue at the top left."),
         option("GRBG", "GRBG", "green, then red, in the top row."),
         option("GBRG", "GBRG", "green, then blue, in the top row.")},
        "auto", "Debayering"));
    const auto kind = [](DebayerOutputKind value) { return debayer_output_identifier(value); };
    parameters.push_back(choice(
        "output", "Write", "What is written for each frame.",
        {option(kind(DebayerOutputKind::colour), "Colour image", "one colour image."),
         option(kind(DebayerOutputKind::channels), "Channels",
                "the red, green and blue channels as three files, with _R, _G and _B after the "
                "suffix."),
         option(kind(DebayerOutputKind::both), "Both", "the colour image and its three channels.")},
        std::string(kind(DebayerOutputKind::colour)), "Output"));
    parameters.push_back(boolean("measure_noise", "Measure the noise",
                                 "Measures the noise of each colour on its own samples, before "
                                 "anything is interpolated, and records it as NOISE00 to NOISE02. "
                                 "Also measures the PSF signal of the colour image, for the "
                                 "weights of Integration, and records it as PSFFLX00 and the "
                                 "keywords beside it.",
                                 true, "Output"));
    detail::add_frame_output_parameters(declaration);
    declaration.credits = debayer_credits();
    return declaration;
}

} // namespace

const ProcessDeclaration& calibration_declaration() {
    static const ProcessDeclaration declaration = make_calibration_declaration();
    return declaration;
}

CalibrationOptions calibration_options(const ParameterSet& parameters,
                                       const CalibrationFiles& files) {
    CalibrationOptions options;
    options.master_bias = files.master_bias;
    options.master_dark = files.master_dark;
    options.master_flat = files.master_flat;
    options.master_flat_dark = files.master_flat_dark;
    options.defect_map = files.defect_map;
    const std::string& dark_bias = parameters.choice("dark_includes_bias");
    options.dark_includes_bias = dark_bias != "no";
    options.detect_dark_bias = dark_bias == "automatic";
    const std::string& optimisation = parameters.choice("dark_optimisation");
    if (optimisation == "automatic") {
        options.dark_scaling = DarkScaling::automatic;
    } else if (optimisation == "always") {
        options.dark_scaling = DarkScaling::optimise;
    } else {
        options.dark_scaling =
            parameters.boolean("scale_dark") ? DarkScaling::exposure_time : DarkScaling::none;
    }
    options.dark_optimisation_threshold = parameters.real("dark_optimisation_threshold");
    options.dark_optimisation_window =
        static_cast<std::size_t>(parameters.integer("dark_optimisation_window"));
    options.overscan = parse_overscan(parameters.text("overscan"));
    options.flat_normalisation =
        flat_normalisation_from_identifier(parameters.choice("flat_normalisation"))
            .value_or(options.flat_normalisation);
    options.flat_trim = parameters.real("flat_trim") / 100.0;
    options.minimum_flat = parameters.real("minimum_flat");
    options.input_pedestal = input_pedestal_from_identifier(parameters.choice("input_pedestal"))
                                 .value_or(options.input_pedestal);
    options.input_pedestal_keyword = files.input_pedestal_keyword;
    options.input_pedestal_value = parameters.real("input_pedestal_value");
    options.output_pedestal_mode =
        output_pedestal_from_identifier(parameters.choice("output_pedestal_mode"))
            .value_or(options.output_pedestal_mode);
    options.output_pedestal = parameters.real("output_pedestal");
    options.automatic_pedestal_limit = parameters.real("automatic_pedestal_limit") / 100.0;
    options.clip = parameters.boolean("clip");
    options.detect_data_numbers = parameters.boolean("detect_data_numbers");
    options.skip_empty_frames = parameters.boolean("skip_empty_frames");
    options.measure_noise = parameters.boolean("measure_noise");
    options.detect_defects = parameters.boolean("detect_defects");
    options.defect_detection.hot_sigma = parameters.real("hot_sigma");
    options.defect_detection.cold_sigma = parameters.real("cold_sigma");
    options.defect_detection.star_fwhm = parameters.real("star_fwhm");
    if (parameters.boolean("cosmetic_correction")) {
        CosmeticCorrectionOptions cosmetic;
        if (parameters.boolean("cosmetic_from_dark")) {
            cosmetic.master_dark = options.master_dark;
        }
        cosmetic.defect_map = std::exchange(options.defect_map, std::nullopt);
        cosmetic.defect_list = files.defect_list;
        cosmetic.dark.hot_sigma = parameters.real("cosmetic_dark_hot_sigma");
        cosmetic.dark.cold_sigma = parameters.real("cosmetic_dark_cold_sigma");
        cosmetic.dark.hot_share = parameters.real("cosmetic_dark_hot_share") / 100.0;
        cosmetic.dark.cold_share = parameters.real("cosmetic_dark_cold_share") / 100.0;
        cosmetic.dark.column_sigma = parameters.real("cosmetic_dark_column_sigma");
        cosmetic.detect = parameters.boolean("cosmetic_detect");
        cosmetic.series = parameters.boolean("cosmetic_series");
        cosmetic.detection.hot_sigma = parameters.real("cosmetic_hot_sigma");
        cosmetic.detection.cold_sigma = parameters.real("cosmetic_cold_sigma");
        cosmetic.detection.star_fwhm = parameters.real("cosmetic_star_fwhm");
        cosmetic.detection.cfa_star_test = parameters.boolean("cosmetic_cfa_star_test");
        cosmetic.neighbours =
            defect_neighbours_from_identifier(parameters.choice("cosmetic_neighbours"))
                .value_or(cosmetic.neighbours);
        options.cosmetic_correction = std::move(cosmetic);
        options.detect_defects = false;
    }
    return options;
}

CalibrationOutput calibration_output(const ParameterSet& parameters) {
    CalibrationOutput output;
    const std::string& format = parameters.choice("file_format");
    if (format == "fits") {
        output.format = FileFormat::fits;
    } else if (format == "xisf") {
        output.format = FileFormat::xisf;
    }
    const std::string& samples = parameters.choice("sample_format");
    output.sample_format = samples == "uint16"   ? SampleFormat::uint16
                           : samples == "uint32" ? SampleFormat::uint32
                                                 : SampleFormat::float32;
    output.existing = existing_results_from_identifier(parameters.choice("overwrite"))
                          .value_or(ExistingResults::skip);
    output.stop_on_error = parameters.boolean("stop_on_error");
    return output;
}

const ProcessDeclaration& cosmetic_correction_declaration() {
    static const ProcessDeclaration declaration = make_cosmetic_correction_declaration();
    return declaration;
}

CosmeticCorrectionOptions cosmetic_correction_options(const ParameterSet& parameters) {
    CosmeticCorrectionOptions options;
    options.dark.hot_sigma = parameters.real("dark_hot_sigma");
    options.dark.cold_sigma = parameters.real("dark_cold_sigma");
    options.dark.hot_share = parameters.real("dark_hot_share") / 100.0;
    options.dark.cold_share = parameters.real("dark_cold_share") / 100.0;
    options.dark.column_sigma = parameters.real("dark_column_sigma");
    if (parameters.real("dark_hot_level") > 0.0) {
        options.dark_hot_level = parameters.real("dark_hot_level");
    }
    options.detect = parameters.boolean("detect");
    options.series = parameters.boolean("series");
    options.detection.hot_sigma = parameters.real("hot_sigma");
    options.detection.cold_sigma = parameters.real("cold_sigma");
    options.detection.star_fwhm = parameters.real("star_fwhm");
    options.detection.cfa_star_test = parameters.boolean("cfa_star_test");
    if (const auto found = defect_neighbours_from_identifier(parameters.choice("neighbours"))) {
        options.neighbours = *found;
    }
    if (parameters.boolean("line_pattern")) {
        LinePatternOptions lines;
        lines.lines = pattern_lines_from_identifier(parameters.choice("line_lines"))
                          .value_or(PatternLines::both);
        lines.partial = parameters.boolean("line_partial");
        lines.partial_limit = parameters.real("line_partial_limit");
        lines.pieces = static_cast<std::size_t>(parameters.integer("line_pieces"));
        lines.protection = parameters.real("line_protection");
        lines.background_scale = parameters.real("line_scale");
        lines.per_cfa_place = parameters.boolean("line_per_colour");
        options.line_pattern = lines;
    }
    return options;
}

CosmeticOutput cosmetic_correction_output(const ParameterSet& parameters) {
    CosmeticOutput output;
    output.format = detail::frame_output_format(parameters);
    output.sample_format = detail::frame_output_sample_format(parameters);
    output.overwrite = parameters.boolean("overwrite");
    output.stop_on_error = parameters.boolean("stop_on_error");
    return output;
}

const ProcessDeclaration& debayer_declaration() {
    static const ProcessDeclaration declaration = make_debayer_declaration();
    return declaration;
}

DebayerOptions debayer_options(const ParameterSet& parameters) {
    DebayerOptions options;
    if (const auto method = debayer_method_from_identifier(parameters.choice("method"))) {
        options.method = *method;
    }
    if (parameters.choice("pattern") != "auto") {
        options.pattern = parse_cfa_pattern(parameters.choice("pattern"));
    }
    options.measure_noise = parameters.boolean("measure_noise");
    return options;
}

DebayerOutput debayer_output(const ParameterSet& parameters) {
    DebayerOutput output;
    if (const auto kind = debayer_output_from_identifier(parameters.choice("output"))) {
        output.kind = *kind;
    }
    output.format = detail::frame_output_format(parameters);
    output.sample_format = detail::frame_output_sample_format(parameters);
    output.overwrite = parameters.boolean("overwrite");
    output.stop_on_error = parameters.boolean("stop_on_error");
    return output;
}

} // namespace starbench
