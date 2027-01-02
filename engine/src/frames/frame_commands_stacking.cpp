// SPDX-License-Identifier: GPL-3.0-or-later

// The declarations of Integration and Drizzle Integration and their conversions into the
// engine's options (starbench/frame_commands.h).

#include <starbench/frame_commands.h>

#include "frame_commands_parts.h"

#include <starbench/common_area.h>

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace starbench {

namespace {

using detail::command_condition;
using detail::command_option;
using detail::command_parameter;

std::vector<ChoiceOption> normalisation_options() {
    return {command_option("additive_with_scaling", "Additive with scaling",
                           "the median is moved to the reference frame's and the spread scaled "
                           "to it: a sky that changes over the night."),
            command_option("additive", "Additive", "the median is moved to the reference frame's."),
            command_option("multiplicative", "Multiplicative",
                           "each frame is scaled by the ratio of the medians; for flats."),
            command_option("multiplicative_with_scaling", "Multiplicative with scaling",
                           "each frame is scaled by the ratio of the medians and by the ratio of "
                           "the spreads."),
            command_option("local", "Local",
                           "each frame's local normalisation data, pixel by pixel; the data are "
                           "taken from beside the frames unless a folder is chosen."),
            command_option("none", "None", "the samples as they are.")};
}

void add_integration_normalisation(std::vector<ParameterDeclaration>& p) {
    p.push_back(command_parameter(
        "combination", "Method", "How the samples of a pixel that are kept become one.",
        ChoiceParameter{
            {command_option("average", "Average",
                            "the mean weighted by the frames' weights: the least noise."),
             command_option("median", "Median",
                            "the middle sample, without weights: robust, but noisier."),
             command_option("minimum", "Minimum", "the lowest sample."),
             command_option("maximum", "Maximum", "the highest sample.")},
            "average"},
        "Combination"));

    const char* const group = "Normalisation";
    p.push_back(command_parameter(
        "normalisation", "Output",
        "How the frames are brought to the level of the reference frame for the combination.",
        ChoiceParameter{normalisation_options(), "additive_with_scaling"}, group, true));
    p.push_back(command_parameter("rejection_normalisation", "For rejection",
                                  "How the frames are brought to the level of the reference "
                                  "frame before the rejection judges their samples.",
                                  ChoiceParameter{normalisation_options(), "additive_with_scaling"},
                                  group, true));
    p.push_back(command_parameter(
        "scale_estimator", "Scale",
        "How the spread of each frame is measured for scaling, weights and noise.",
        ChoiceParameter{{command_option("mad", "Median absolute deviation",
                                        "robust; 1.4826 times the median of the deviations."),
                         command_option("average_absolute_deviation", "Average absolute deviation",
                                        "the mean of the deviations from the median; less robust."),
                         command_option("biweight_midvariance", "Biweight midvariance",
                                        "robust and efficient (Beers, Flynn and Gebhardt 1990).")},
                        "biweight_midvariance"},
        group, true));
    p.push_back(command_parameter(
        "reference", "Reference", "The frame the others are brought to and weighed against.",
        ChoiceParameter{
            {command_option("marked", "Marked frame",
                            "the frame marked as the reference in the list."),
             command_option("best", "Highest weight", "the frame of the highest weight.")},
            "marked"},
        group, true));

    const char* const local_group = "Local Normalisation";
    p.push_back(command_parameter(
        "local_normalisation", "Data",
        "Brings each frame to the reference of its local normalisation data pixel by pixel, "
        "gradients included, instead of by its median and scale alone. The data come from Local "
        "Normalisation.",
        ChoiceParameter{
            {command_option("none", "None", "the frames are normalised as chosen above."),
             command_option("beside", "Beside the frames",
                            "the data file <frame>.sbnorm in each frame's folder."),
             command_option("folder", "In a folder", "the data files in the folder named below.")},
            "none"},
        local_group));
    const auto local_switch = [&](const char* identifier, const char* label, const char* help,
                                  bool value) {
        ParameterDeclaration declared =
            command_parameter(identifier, label, help, BooleanParameter{value}, local_group);
        declared.used_when = command_condition("local_normalisation", {"beside", "folder"});
        return declared;
    };
    p.push_back(local_switch("local_rejection", "For rejection",
                             "The rejection judges the samples normalised locally: a gradient of "
                             "one frame is no outlier.",
                             true));
    p.push_back(local_switch("local_output", "For the result",
                             "The samples combined are normalised locally: the result has the "
                             "gradients of the reference.",
                             true));
    p.push_back(local_switch("local_fallback", "Global where missing",
                             "If a frame has no data, every frame is normalised as chosen above "
                             "instead of stopping.",
                             false));
}

void add_integration_rejection_method(std::vector<ParameterDeclaration>& p) {
    const char* const group = "Rejection";
    p.push_back(command_parameter(
        "rejection", "Method",
        "How samples that stand apart from the others of their pixel, such as satellite trails, "
        "cosmic-ray hits and hot pixels, are left out.",
        ChoiceParameter{
            {command_option("winsorised_sigma_clipping", "Winsorised sigma clipping",
                            "as sigma clipping, the outliers first pulled in to the limits; best "
                            "from about 10 frames."),
             command_option("sigma_clipping", "Sigma clipping",
                            "leaves out samples beyond the limits around the median, in standard "
                            "deviations, until none is left out."),
             command_option("averaged_sigma_clipping", "Averaged sigma clipping",
                            "the spread from the noise of a sensor that counts photons, "
                            "estimated on each image row from all its pixels; for few frames."),
             command_option("sensor_noise_clipping", "Sensor noise model",
                            "the spread from the sensor's gain, read noise and scale noise, in "
                            "each frame's own units and scaled to the noise measured on it; for "
                            "frames whose normalisation brings their signal to one level, as "
                            "local normalisation does."),
             command_option("percentile_clipping", "Percentile clipping",
                            "leaves out samples further from the median than a share of it; for "
                            "very few frames."),
             command_option("min_max", "Min/max",
                            "leaves out the lowest and the highest samples of each pixel."),
             command_option("robust_sigma_clipping", "Robust sigma clipping",
                            "sigma clipping with the median absolute deviation as the spread, as "
                            "masters are combined; Preprocessing's automatic choice takes it for "
                            "6 to 9 lights."),
             command_option("robust_winsorised_sigma_clipping", "Robust winsorised sigma clipping",
                            "the winsorised clipping of masters, started from the median "
                            "absolute deviation, with a centre and spread that outliers move "
                            "less."),
             command_option("linear_fit_clipping", "Linear fit clipping",
                            "a straight line fitted to the sorted samples, samples far from it "
                            "left out; for many frames whose sky changes."),
             command_option("generalised_esd", "Generalised extreme deviate",
                            "a statistical test that finds up to a share of outliers; for many "
                            "frames."),
             command_option("none", "None", "every sample counts.")},
            "winsorised_sigma_clipping"},
        group));
    const std::vector<std::string> clipping{
        "sigma_clipping",        "winsorised_sigma_clipping", "averaged_sigma_clipping",
        "sensor_noise_clipping", "robust_sigma_clipping",     "robust_winsorised_sigma_clipping"};
    const auto sigma = [&](const char* identifier, const char* label, const char* help,
                           double value) {
        ParameterDeclaration declared = command_parameter(
            identifier, label, help,
            RealParameter{value, 0.1, 10.0, 0.1, ControlScale::linear, "σ", 2}, group);
        declared.used_when = command_condition("rejection", clipping);
        return declared;
    };
    p.push_back(sigma("sigma_low", "Low limit",
                      "Samples further below the centre than this many standard deviations are "
                      "left out.",
                      4.0));
    p.push_back(sigma("sigma_high", "High limit",
                      "Samples further above the centre than this many standard deviations are "
                      "left out.",
                      3.0));
    ParameterDeclaration cutoff = command_parameter(
        "winsorisation_cutoff", "Cutoff",
        "Samples further from the median than this many standard deviations are left out before "
        "the others are pulled in, so that they do not widen the spread. Use 0 for none or a value "
        "from 1 to 50.",
        RealParameter{5.0, 0.0, 50.0, 0.5, ControlScale::linear, "σ", 1, 1.0}, group, true);
    cutoff.used_when = command_condition("rejection", {"winsorised_sigma_clipping"});
    p.push_back(cutoff);
    const auto fit = [&](const char* identifier, const char* label, const char* help,
                         double value) {
        ParameterDeclaration declared = command_parameter(
            identifier, label, help,
            RealParameter{value, 0.1, 20.0, 0.1, ControlScale::linear, "σ", 2}, group);
        declared.used_when = command_condition("rejection", {"linear_fit_clipping"});
        return declared;
    };
    p.push_back(fit("linear_fit_low", "Low limit",
                    "Samples further below the fitted line than this many spreads are left out.",
                    5.0));
    p.push_back(fit("linear_fit_high", "High limit",
                    "Samples further above the fitted line than this many spreads are left out.",
                    4.0));
    const auto esd = [&](const char* identifier, const char* label, const char* help,
                         RealParameter kind) {
        ParameterDeclaration declared = command_parameter(identifier, label, help, kind, group);
        declared.used_when = command_condition("rejection", {"generalised_esd"});
        return declared;
    };
    p.push_back(esd("esd_outliers", "Outliers",
                    "The largest share of the samples of a pixel that may be outliers.",
                    RealParameter{0.3, 0.01, 1.0, 0.01, ControlScale::linear, "", 2}));
    p.push_back(esd("esd_significance", "Significance",
                    "The chance of taking a sample for an outlier that is none; lower leaves out "
                    "fewer.",
                    RealParameter{0.05, 0.001, 0.5, 0.005, ControlScale::logarithmic, "", 3}));
    p.push_back(esd("esd_low_relaxation", "Low relaxation",
                    "Samples below the mean are left out less readily by this factor; 1 treats "
                    "both sides alike.",
                    RealParameter{1.0, 1.0, 10.0, 0.1, ControlScale::linear, "", 1}));
    const auto count = [&](const char* identifier, const char* label, const char* help) {
        ParameterDeclaration declared =
            command_parameter(identifier, label, help,
                              IntegerParameter{1, 0, 100, 1, ControlScale::linear, ""}, group);
        declared.used_when = command_condition("rejection", {"min_max"});
        return declared;
    };
    p.push_back(count("min_max_low", "Lowest left out",
                      "How many of the lowest samples of each pixel are left out."));
    p.push_back(count("min_max_high", "Highest left out",
                      "How many of the highest samples of each pixel are left out."));
    const auto percentile = [&](const char* identifier, const char* label, const char* help,
                                double value) {
        ParameterDeclaration declared = command_parameter(
            identifier, label, help,
            RealParameter{value, 0.0, 1.0, 0.01, ControlScale::linear, "", 2}, group);
        declared.used_when = command_condition("rejection", {"percentile_clipping"});
        return declared;
    };
    p.push_back(percentile("percentile_low", "Low share",
                           "Samples below the median by more than this share of it are left out.",
                           0.2));
    p.push_back(percentile("percentile_high", "High share",
                           "Samples above the median by more than this share of it are left out.",
                           0.1));
}

void add_integration_rejection_limits(std::vector<ParameterDeclaration>& p) {
    const char* const group = "Rejection";
    const auto sensor = [&](const char* identifier, const char* label, const char* help,
                            RealParameter kind) {
        ParameterDeclaration declared = command_parameter(identifier, label, help, kind, group);
        declared.used_when = command_condition("rejection", {"sensor_noise_clipping"});
        return declared;
    };
    p.push_back(sensor(
        "sensor_gain", "Gain", "Electrons per data number of the sensor, as the frames were taken.",
        RealParameter{1.0, 0.01, 100.0, 0.01, ControlScale::logarithmic, "e⁻/DN", 3}));
    ParameterDeclaration from_header = command_parameter(
        "sensor_gain_from_header", "Gain from the header",
        "Takes the gain from the headers of the frames (EGAIN); the gain above counts only if none "
        "has it. The read noise then counts at most as high as the noise measured on the frames "
        "allows.",
        BooleanParameter{false}, group);
    from_header.used_when = command_condition("rejection", {"sensor_noise_clipping"});
    p.push_back(from_header);
    p.push_back(sensor("sensor_read_noise", "Read noise",
                       "The read noise of the sensor in electrons.",
                       RealParameter{10.0, 0.0, 100.0, 0.1, ControlScale::linear, "e⁻", 2}));
    p.push_back(sensor("sensor_scale_noise", "Scale noise",
                       "Noise in proportion to the signal, such as from flats, as a share of it; "
                       "0 for none.",
                       RealParameter{0.0, 0.0, 0.2, 0.001, ControlScale::linear, "", 3}));
    p.push_back(
        sensor("sensor_full_scale", "Full scale",
               "The data numbers of a sample of 1: 65535 for frames of 16 bits.",
               RealParameter{65535.0, 1.0, 4294967295.0, 1.0, ControlScale::logarithmic, "DN", 0}));
    ParameterDeclaration clip = command_parameter(
        "clip", "Reject", "On which side of the centre samples may be left out.",
        ChoiceParameter{
            {command_option("both", "Low and high", "samples below and above the centre."),
             command_option("low", "Low only", "only samples below the centre."),
             command_option("high", "High only", "only samples above the centre.")},
            "both"},
        group);
    clip.used_when = command_condition(
        "rejection",
        {"winsorised_sigma_clipping", "sigma_clipping", "averaged_sigma_clipping",
         "sensor_noise_clipping", "percentile_clipping", "min_max", "robust_sigma_clipping",
         "robust_winsorised_sigma_clipping", "linear_fit_clipping", "generalised_esd"});
    p.push_back(clip);
    p.push_back(command_parameter(
        "range", "Range rejection",
        "Leaves out samples at or beyond fixed values before anything else, such as the black of "
        "a frame's edge after registration or saturated stars.",
        ChoiceParameter{
            {command_option("low", "Low", "samples at or below the low value."),
             command_option("both", "Low and high",
                            "samples at or below the low value and at or above the high value."),
             command_option("high", "High", "samples at or above the high value."),
             command_option("none", "None", "no samples.")},
            "low"},
        group));
    ParameterDeclaration range_low =
        command_parameter("range_low", "Low value", "Samples at or below this value are left out.",
                          RealParameter{0.0, 0.0, 1.0, 0.001, ControlScale::linear, "", 3}, group);
    range_low.used_when = command_condition("range", {"low", "both"});
    p.push_back(range_low);
    ParameterDeclaration range_high = command_parameter(
        "range_high", "High value", "Samples at or above this value are left out.",
        RealParameter{0.98, 0.0, 1.0, 0.001, ControlScale::linear, "", 3}, group);
    range_high.used_when = command_condition("range", {"high", "both"});
    p.push_back(range_high);

    p.push_back(command_parameter(
        "large_scale", "Large-scale rejection",
        "After the pixel rejection, where a frame lost a large area (a trail, a cloud), its "
        "samples around that area are left out too: the faint edges and halo the pixel rejection "
        "keeps. An isolated rejected pixel is not grown. The frames are read twice.",
        ChoiceParameter{{command_option("none", "None", "the pixel rejection alone."),
                         command_option("high", "High", "areas rejected above the centre."),
                         command_option("low", "Low", "areas rejected below the centre."),
                         command_option("both", "Low and high", "both sides, each on its own.")},
                        "none"},
        group));
    const auto large_scale = [&](const char* identifier, const char* label, const char* help,
                                 std::size_t value, std::int64_t least, std::int64_t most,
                                 const char* side) {
        ParameterDeclaration declared =
            command_parameter(identifier, label, help,
                              IntegerParameter{static_cast<std::int64_t>(value), least, most, 1,
                                               ControlScale::linear, ""},
                              group, true);
        declared.used_when = command_condition("large_scale", {side, "both"});
        return declared;
    };
    const IntegrationOptions defaults;
    const char* const layers_help =
        "Areas narrower than about 2 to the power of this many pixels are not grown.";
    const char* const growth_help =
        "How far a large area grows, in steps of half the size it starts from (2 to the power of "
        "the layers less one pixels).";
    p.push_back(large_scale("large_scale_low_layers", "Low layers", layers_help,
                            defaults.large_scale_low_layers, 1, 6, "low"));
    p.push_back(large_scale("large_scale_low_growth", "Low growth", growth_help,
                            defaults.large_scale_low_growth, 0, 8, "low"));
    p.push_back(large_scale("large_scale_high_layers", "High layers", layers_help,
                            defaults.large_scale_high_layers, 1, 6, "high"));
    p.push_back(large_scale("large_scale_high_growth", "High growth", growth_help,
                            defaults.large_scale_high_growth, 0, 8, "high"));
}

void add_integration_weights_and_outputs(std::vector<ParameterDeclaration>& p) {
    const char* const weights_group = "Weights";
    p.push_back(command_parameter(
        "weights", "From", "How much each frame counts in the average.",
        ChoiceParameter{
            {command_option("noise", "Noise",
                            "the inverse of the frame's noise variance after scaling: the least "
                            "noise in the result."),
             command_option("snr", "Signal to noise",
                            "the square of the frame's scale over its noise."),
             command_option("psf_signal", "PSF signal",
                            "the light of the stars inside their fitted profiles times how "
                            "concentrated it is, over the noise and the spread of the "
                            "background: frames through cloud or haze, with softer stars or more "
                            "noise count less. Read from the header where calibration or "
                            "debayering wrote it, else measured; where the frames name different "
                            "profiles, those of another profile than the present one are "
                            "measured anew."),
             command_option("psf_snr", "PSF signal to noise",
                            "the light of the stars squared over the noise squared."),
             command_option("exposure_time", "Exposure time",
                            "the exposure time of the header (TEXPTIME, else EXPTIME, else "
                            "EXPOSURE)."),
             command_option("stored", "Stored weights",
                            "use channel weights or the SSWEIGHT keyword."),
             command_option("formula", "Formula", "compute a weight from frame measurements."),
             command_option("keyword", "Keyword", "the number in the header keyword named below."),
             command_option("none", "None", "every frame counts the same.")},
            "noise"},
        weights_group));
    TextParameter expression;
    expression.default_value = IntegrationOptions{}.weight_formula;
    expression.maximum_length = 512;
    expression.examples = {"psf_signal / max(fwhm, 0.1)", "stars * (1 - eccentricity)", "exposure"};
    auto formula = command_parameter(
        "weight_formula", "Weight formula",
        "A non-negative weight per channel. Use fwhm, eccentricity, stars (detected candidates), "
        "background (or median), noise, exposure (seconds), psf_signal and snr (or psf_snr; PSF "
        "signal to noise). "
        "When a resumed stack lacks candidate counts for any light, stars counts fitted stars "
        "throughout that stack. Zero excludes the frame. Try the formula in Frame Review.",
        std::move(expression), weights_group);
    formula.used_when = command_condition("weights", {"formula"});
    p.push_back(std::move(formula));
    ParameterDeclaration minimum = command_parameter(
        "minimum_weight", "Least weight",
        "Frames whose weight is below this share of the highest are left out.",
        RealParameter{0.005, 0.0, 0.99, 0.005, ControlScale::linear, "", 3}, weights_group);
    minimum.used_when =
        command_condition("weights", {"noise", "snr", "psf_signal", "psf_snr", "exposure_time",
                                      "keyword", "formula", "stored"});
    p.push_back(minimum);
    ParameterDeclaration overshoot = command_parameter(
        "weight_overshoot", "Overshooting weights",
        "What becomes of a frame whose weight lies far above the others' (beyond the limit "
        "below times the upper quartile of the weights; from four frames on): such a weight "
        "comes from a noise keyword that does not fit, other settings or a frame without sky "
        "rather than from a good frame, and would make one frame most of the result.",
        ChoiceParameter{{command_option("none", "Kept", "every weight counts as it is."),
                         command_option("median", "Median weight",
                                        "the frame counts with the median weight of the frames."),
                         command_option("leave_out", "Left out", "the frame is left out.")},
                        "none"},
        weights_group, true);
    overshoot.used_when = minimum.used_when;
    p.push_back(overshoot);
    ParameterDeclaration overshoot_limit = command_parameter(
        "weight_overshoot_limit", "Overshoot above",
        "The factor of the upper quartile of the weights above which a weight overshoots.",
        RealParameter{10.0, 2.0, 1000.0, 1.0, ControlScale::logarithmic, "×", 1}, weights_group,
        true);
    overshoot_limit.used_when = command_condition("weight_overshoot", {"median", "leave_out"});
    p.push_back(overshoot_limit);

    const char* const outputs_group = "Outputs";
    p.push_back(command_parameter("rejection_maps", "Rejection maps",
                                  "Opens two images more: the share of the frames left out at "
                                  "each pixel below the centre, and above it.",
                                  BooleanParameter{true}, outputs_group, true));
    ParameterDeclaration map_range = command_parameter(
        "map_range_rejection", "Range in maps",
        "The rejection maps count the samples the range rejection left out as well.",
        BooleanParameter{true}, outputs_group, true);
    map_range.used_when = ParameterCondition{"rejection_maps"};
    p.push_back(map_range);
    p.push_back(command_parameter(
        "evaluate_noise", "Noise of the result",
        "Estimates the noise of the result from the noise of the frames, the weights and the "
        "samples kept, measures it on the result as well, and writes both and the reduction "
        "against the reference frame into the header.",
        BooleanParameter{true}, outputs_group, true));
    p.push_back(command_parameter(
        "crop_to_common_area", "Crop to the area all frames cover",
        "Crops the result, and the rejection maps alike, to the largest upright rectangle where "
        "the share of the frames below has data, with the astrometric solution moved along. Off, "
        "the whole stack opens and records the area in its header; Crop's To the Area All Frames "
        "Cover takes it later, as a step that Undo takes back.",
        BooleanParameter{false}, outputs_group));
    p.push_back(command_parameter(
        "common_area_share", "Frames for the area",
        "The share of the frames every pixel of the area all frames cover has data from, rounded "
        "to whole frames: 1 asks every frame, so that one frame far off shrinks the area; 0.9 "
        "lets a tenth of them miss a pixel. The area is found and recorded in the header either "
        "way; the samples do not change.",
        RealParameter{default_common_area_share, 0.5, 1.0, 0.01, ControlScale::linear, "", 2},
        outputs_group, true));
}

void add_integration_region(std::vector<ParameterDeclaration>& p) {
    const char* const group = "Region";
    p.push_back(command_parameter(
        "region", "Area",
        "Integrates the whole frames, or only a rectangle of them, to try settings quickly; the "
        "frames are still measured whole.",
        ChoiceParameter{{command_option("whole", "Whole frames", "every pixel."),
                         command_option("rectangle", "Rectangle", "only the rectangle below.")},
                        "whole"},
        group, true));
    const auto corner = [&](const char* identifier, const char* label, const char* help,
                            std::int64_t value, std::int64_t least) {
        ParameterDeclaration declared = command_parameter(
            identifier, label, help,
            IntegerParameter{value, least, 100000, 1, ControlScale::linear, "px"}, group, true);
        declared.used_when = command_condition("region", {"rectangle"});
        return declared;
    };
    p.push_back(corner("region_x", "Left",
                       "The left edge of the rectangle, from the left of the frames.", 0, 0));
    p.push_back(corner("region_y", "Top",
                       "The top edge of the rectangle, from the top of the frames.", 0, 0));
    p.push_back(corner("region_width", "Width",
                       "The width of the rectangle; it must lie inside the frames.", 1024, 1));
    p.push_back(corner("region_height", "Height",
                       "The height of the rectangle; it must lie inside the frames.", 1024, 1));
}

ProcessDeclaration make_integration_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "integration";
    declaration.label = "Integration";
    declaration.credits = common_area_credits();
    declaration.summary = "Integrates registered frames into one image: each frame brought to "
                          "the level of the reference frame, samples that stand apart left out, "
                          "the rest combined with the frames' weights.";
    add_integration_normalisation(declaration.parameters);
    add_integration_rejection_method(declaration.parameters);
    add_integration_rejection_limits(declaration.parameters);
    add_integration_weights_and_outputs(declaration.parameters);
    add_integration_region(declaration.parameters);
    return declaration;
}

// The parameters Drizzle Integration takes over from Integration's declaration, with their
// labels, texts, groups and conditions: what drizzle shares with the integration.
constexpr std::array<std::string_view, 26> shared_parameters{"normalisation",
                                                             "rejection_normalisation",
                                                             "scale_estimator",
                                                             "rejection",
                                                             "sigma_low",
                                                             "sigma_high",
                                                             "winsorisation_cutoff",
                                                             "linear_fit_low",
                                                             "linear_fit_high",
                                                             "esd_outliers",
                                                             "esd_significance",
                                                             "esd_low_relaxation",
                                                             "min_max_low",
                                                             "min_max_high",
                                                             "percentile_low",
                                                             "percentile_high",
                                                             "sensor_gain",
                                                             "sensor_gain_from_header",
                                                             "sensor_read_noise",
                                                             "sensor_scale_noise",
                                                             "sensor_full_scale",
                                                             "clip",
                                                             "range",
                                                             "range_low",
                                                             "range_high",
                                                             "weights"};

const ParameterDeclaration& parameter_of(const ProcessDeclaration& declaration,
                                         std::string_view identifier) {
    const ParameterDeclaration* found = declaration.find_parameter(identifier);
    if (found == nullptr) {
        throw std::logic_error("the integration has no parameter " + std::string(identifier));
    }
    return *found;
}

/// The texts of Drizzle Integration's own parts, passed through translate.
class DrizzleTexts {
  public:
    explicit DrizzleTexts(const DeclarationTranslator& translate) : translate_(translate) {}

    [[nodiscard]] std::string operator()(const char* text) const {
        const std::string english(text);
        return translate_ && !english.empty() ? translate_("drizzle_integration", english)
                                              : english;
    }

    [[nodiscard]] ChoiceOption option(const char* identifier, const char* label,
                                      const char* help) const {
        return command_option(identifier, (*this)(label), (*this)(help));
    }

    [[nodiscard]] ParameterDeclaration parameter(const char* identifier, const char* label,
                                                 const char* help, ParameterKind kind,
                                                 const char* group, bool advanced = false) const {
        if (auto* real = std::get_if<RealParameter>(&kind)) {
            real->unit = (*this)(real->unit.c_str());
        }
        return command_parameter(identifier, (*this)(label), (*this)(help), std::move(kind),
                                 (*this)(group), advanced);
    }

  private:
    const DeclarationTranslator& translate_;
};

void add_drizzle_own(std::vector<ParameterDeclaration>& p, const DrizzleTexts& t,
                     const DrizzleOptions& defaults) {
    p.push_back(t.parameter(
        "scale", "Scale",
        "Output pixels per reference pixel along each side: 2 doubles the width and the height. "
        "Finer grids need more frames, dithered between them.",
        RealParameter{defaults.scale, least_drizzle_scale, largest_drizzle_scale, 0.1,
                      ControlScale::linear, "×", 2},
        "Drizzle"));
    p.push_back(t.parameter(
        "drop_shrink", "Drop shrink",
        "The side of a drop as a share of a frame pixel's side. Smaller drops keep more of the "
        "resolution and leave holes when there are too few frames.",
        RealParameter{defaults.drop_shrink, 0.1, 1.0, 0.05, ControlScale::linear, "", 2},
        "Drizzle"));
    p.push_back(t.parameter(
        "kernel", "Drop", "The shape of the drops.",
        ChoiceParameter{
            {t.option("square", "Square",
                      "the pixel's square, shrunk; the area it shares with each output pixel, "
                      "exactly."),
             t.option("gaussian", "Gaussian",
                      "a round drop of the square's spread: smoother, for few frames."),
             t.option("circular", "Circular",
                      "a disc of the square's area; the area it shares with each output pixel, "
                      "exactly: round, without the square's corners."),
             t.option("point", "Point",
                      "each sample into the output pixel of its centre: for many frames at a "
                      "scale close to 1.")},
            "square"},
        "Drizzle", true));
}

/// Takes over a parameter of Integration with Drizzle's own defaults where they differ.
void add_shared(std::vector<ParameterDeclaration>& p, const ProcessDeclaration& integration,
                std::string_view identifier, const DrizzleOptions& defaults) {
    p.push_back(parameter_of(integration, identifier));
    if (auto* choice = std::get_if<ChoiceParameter>(&p.back().kind)) {
        if (identifier == "rejection") {
            choice->default_value =
                std::string(starbench::identifier(defaults.integration.rejection));
        } else if (identifier == "scale_estimator") {
            choice->default_value =
                std::string(starbench::identifier(defaults.integration.scale_estimator));
        } else if (identifier == "normalisation" || identifier == "rejection_normalisation") {
            // Drizzle takes no local normalisation.
            std::erase_if(choice->options,
                          [](const ChoiceOption& entry) { return entry.identifier == "local"; });
        }
    }
}

void add_drizzle_rejection(std::vector<ParameterDeclaration>& p,
                           const ProcessDeclaration& integration, const DrizzleTexts& t,
                           const DrizzleOptions& defaults) {
    std::vector<std::string> rejecting;
    if (const auto* choice =
            std::get_if<ChoiceParameter>(&parameter_of(integration, "rejection").kind)) {
        for (const ChoiceOption& entry : choice_options(*choice)) {
            if (entry.identifier != "none") {
                rejecting.push_back(entry.identifier);
            }
        }
    }
    ParameterDeclaration tolerance = t.parameter(
        "rejection_tolerance", "Tolerance",
        "How far a sample may differ from the first result beyond its noise, as a share of what "
        "the first result's shape allows there: its change across the pixel plus its curvature "
        "times the stars' size. The cores of small stars and of stars that are sharper or softer "
        "in one frame than in the others stay; 0.8 allows for a FWHM that varies by 30 % from "
        "frame to frame. Groups of frames that the integration keeps, as on the two sides of a "
        "meridian flip, stay too.",
        RealParameter{defaults.rejection_tolerance, 0.0, 5.0, 0.1, ControlScale::linear, "", 2},
        "Rejection", true);
    tolerance.used_when = ParameterCondition{"rejection", rejecting};
    // They limit the test of each sample against the first result, whatever the method that
    // made it.
    for (ParameterDeclaration& declared : p) {
        if (declared.identifier == "sigma_low" || declared.identifier == "sigma_high") {
            declared.used_when = ParameterCondition{"rejection", rejecting};
        } else if (declared.identifier == "linear_fit_low") {
            // Shown beside those limits, so named apart from them.
            declared.label = t("Low fit limit");
            declared.help = t("In the first result, samples further below the fitted line than "
                              "this many spreads are left out.");
        } else if (declared.identifier == "linear_fit_high") {
            declared.label = t("High fit limit");
            declared.help = t("In the first result, samples further above the fitted line than "
                              "this many spreads are left out.");
        }
    }
    p.push_back(tolerance);
    ParameterDeclaration grow = t.parameter(
        "grow_rejection", "Grow",
        "Also leaves out the neighbours of a rejected sample that differ by more than half the "
        "limits: the edges of trails and cosmic-ray hits.",
        BooleanParameter{defaults.grow_rejection}, "Rejection", true);
    grow.used_when = ParameterCondition{"rejection", std::move(rejecting)};
    p.push_back(grow);
}

void add_drizzle_output(std::vector<ParameterDeclaration>& p, const ProcessDeclaration& integration,
                        const DrizzleTexts& t, const DrizzleOptions& defaults) {
    p.push_back(t.parameter("weight_map", "Weight map",
                            "Writes the weight map beside the result: how much of the frames "
                            "reached each output pixel, by their weights.",
                            BooleanParameter{defaults.weight_map}, "Output"));
    for (const char* identifier : {"crop_to_common_area", "common_area_share"}) {
        p.push_back(parameter_of(integration, identifier));
        p.back().group = t("Output");
    }
    p[p.size() - 2].help =
        t("Crops the result, and the weight map alike, to the largest upright rectangle where the "
          "share of the frames below has drops, with the astrometric solution moved along. Off, "
          "the whole result is written and records the area in its header; Crop's To the Area "
          "All Frames Cover takes it later, as a step that Undo takes back.");
    p.push_back(t.parameter("open_result", "Open the result",
                            "Opens the drizzled image once it is written.", BooleanParameter{true},
                            "Output"));
    p.push_back(t.parameter("overwrite", "Replace files",
                            "Replaces the output file and the weight map if they exist; without "
                            "it the run does not start.",
                            BooleanParameter{false}, "Output", true));
}

} // namespace

namespace detail {

ProcessDeclaration make_drizzle_integration_declaration(const DeclarationTranslator& translate) {
    const ProcessDeclaration integration =
        translate ? translated_declaration(integration_declaration(), translate)
                  : integration_declaration();
    const DrizzleTexts t(translate);
    const DrizzleOptions defaults;
    ProcessDeclaration declaration;
    declaration.identifier = "drizzle_integration";
    declaration.label = t("Drizzle Integration");
    declaration.credits = drizzle_credits();
    declaration.summary =
        t("Drizzles the frames of a registration record onto a finer grid than the reference's "
          "without interpolating them: each pixel shrunk to a drop and added to the output "
          "pixels it covers. Raw colour frames are drizzled straight from their mosaic.");
    auto& p = declaration.parameters;
    add_drizzle_own(p, t, defaults);
    for (const std::string_view identifier : shared_parameters) {
        add_shared(p, integration, identifier, defaults);
        if (identifier == "scale_estimator") {
            ParameterDeclaration reference = t.parameter(
                "reference", "Reference",
                "The frame the others are brought to and weighed against.",
                ChoiceParameter{
                    {t.option("record", "Record's reference",
                              "the reference frame of the registration record."),
                     t.option("best", "Highest weight", "the frame of the highest weight.")},
                    "record"},
                "", true);
            reference.group = parameter_of(integration, identifier).group;
            p.push_back(std::move(reference));
        }
        if (identifier == "range_high") {
            add_drizzle_rejection(p, integration, t, defaults);
        }
    }
    for (const char* identifier :
         {"weight_formula", "minimum_weight", "weight_overshoot", "weight_overshoot_limit"}) {
        p.push_back(parameter_of(integration, identifier));
    }
    add_drizzle_output(p, integration, t, defaults);
    return declaration;
}

} // namespace detail

const ProcessDeclaration& integration_declaration() {
    static const ProcessDeclaration declaration = make_integration_declaration();
    return declaration;
}

IntegrationOptions integration_options(const ParameterSet& parameters) {
    IntegrationOptions options;
    options.combination = integration_combination_from(parameters.choice("combination"))
                              .value_or(options.combination);
    options.output_normalisation =
        integration_normalisation_from(parameters.choice("normalisation"))
            .value_or(options.output_normalisation);
    options.rejection_normalisation =
        integration_normalisation_from(parameters.choice("rejection_normalisation"))
            .value_or(options.rejection_normalisation);
    options.scale_estimator = scale_estimator_from(parameters.choice("scale_estimator"))
                                  .value_or(options.scale_estimator);
    options.reference_highest_weight = parameters.choice("reference") == "best";
    options.rejection =
        integration_rejection_from(parameters.choice("rejection")).value_or(options.rejection);
    options.sigma_low = parameters.real("sigma_low");
    options.sigma_high = parameters.real("sigma_high");
    options.min_max_low = static_cast<std::size_t>(parameters.integer("min_max_low"));
    options.min_max_high = static_cast<std::size_t>(parameters.integer("min_max_high"));
    options.percentile_low = parameters.real("percentile_low");
    options.percentile_high = parameters.real("percentile_high");
    options.sensor_gain = parameters.real("sensor_gain");
    options.sensor_gain_from_header = parameters.boolean("sensor_gain_from_header");
    options.sensor_read_noise = parameters.real("sensor_read_noise");
    options.sensor_scale_noise = parameters.real("sensor_scale_noise");
    options.sensor_full_scale = parameters.real("sensor_full_scale");
    options.winsorisation_cutoff = parameters.real("winsorisation_cutoff");
    options.linear_fit_low = parameters.real("linear_fit_low");
    options.linear_fit_high = parameters.real("linear_fit_high");
    options.esd_outliers = parameters.real("esd_outliers");
    options.esd_significance = parameters.real("esd_significance");
    options.esd_low_relaxation = parameters.real("esd_low_relaxation");
    const std::string& clip = parameters.choice("clip");
    options.clip_low = clip != "high";
    options.clip_high = clip != "low";
    const std::string& range = parameters.choice("range");
    options.range_low = range == "low" || range == "both";
    options.range_high = range == "high" || range == "both";
    options.range_low_limit = parameters.real("range_low");
    options.range_high_limit = parameters.real("range_high");
    const std::string& large_scale = parameters.choice("large_scale");
    options.large_scale_low = large_scale == "low" || large_scale == "both";
    options.large_scale_high = large_scale == "high" || large_scale == "both";
    options.large_scale_low_layers =
        static_cast<std::size_t>(parameters.integer("large_scale_low_layers"));
    options.large_scale_low_growth =
        static_cast<std::size_t>(parameters.integer("large_scale_low_growth"));
    options.large_scale_high_layers =
        static_cast<std::size_t>(parameters.integer("large_scale_high_layers"));
    options.large_scale_high_growth =
        static_cast<std::size_t>(parameters.integer("large_scale_high_growth"));
    options.weighting =
        integration_weighting_from(parameters.choice("weights")).value_or(options.weighting);
    options.weight_formula = parameters.text("weight_formula");
    options.minimum_weight = parameters.real("minimum_weight");
    options.weight_overshoot = weight_overshoot_from(parameters.choice("weight_overshoot"))
                                   .value_or(options.weight_overshoot);
    options.weight_overshoot_limit = parameters.real("weight_overshoot_limit");
    options.local_rejection = parameters.boolean("local_rejection");
    options.local_output = parameters.boolean("local_output");
    options.local_fallback = parameters.boolean("local_fallback");
    options.rejection_maps = parameters.boolean("rejection_maps");
    options.map_range_rejection = parameters.boolean("map_range_rejection");
    options.evaluate_noise = parameters.boolean("evaluate_noise");
    options.crop_to_common_area = parameters.boolean("crop_to_common_area");
    options.common_area_share = parameters.real("common_area_share");
    if (parameters.choice("region") == "rectangle") {
        options.region =
            IntegrationRegion{static_cast<std::size_t>(parameters.integer("region_x")),
                              static_cast<std::size_t>(parameters.integer("region_y")),
                              static_cast<std::size_t>(parameters.integer("region_width")),
                              static_cast<std::size_t>(parameters.integer("region_height"))};
    }
    return options;
}

const ProcessDeclaration& drizzle_integration_declaration() {
    static const ProcessDeclaration declaration =
        detail::make_drizzle_integration_declaration(DeclarationTranslator{});
    return declaration;
}

DrizzleOptions drizzle_integration_options(const ParameterSet& parameters) {
    ParameterSet integration(integration_declaration());
    for (const std::string_view identifier : shared_parameters) {
        integration.set(identifier, parameters.value(identifier));
    }
    for (const char* identifier :
         {"weight_formula", "minimum_weight", "weight_overshoot", "weight_overshoot_limit"}) {
        integration.set(identifier, parameters.value(identifier));
    }
    integration.set("crop_to_common_area", parameters.value("crop_to_common_area"));
    integration.set("common_area_share", parameters.value("common_area_share"));
    DrizzleOptions options;
    options.integration = integration_options(integration);
    options.integration.reference_frame = 0;
    options.integration.reference_highest_weight = parameters.choice("reference") == "best";
    options.integration.rejection_maps = false;
    options.integration.evaluate_noise = false;
    options.scale = parameters.real("scale");
    options.drop_shrink = parameters.real("drop_shrink");
    options.kernel = drizzle_kernel_from(parameters.choice("kernel")).value_or(options.kernel);
    options.rejection_tolerance = parameters.real("rejection_tolerance");
    options.grow_rejection = parameters.boolean("grow_rejection");
    options.weight_map = parameters.boolean("weight_map");
    return options;
}

} // namespace starbench
