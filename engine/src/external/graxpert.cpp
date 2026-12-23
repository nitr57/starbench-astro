// SPDX-License-Identifier: GPL-3.0-or-later

// Bridges to GraXpert (graxpert.com): background extraction and denoising with its AI models.
//
// GraXpert's command line, as its README and its --help describe it (versions 3 and 4):
//
//     GraXpert <image> -cli -cmd background-extraction -output <name> -correction
//         Subtraction|Division -smoothing <0..1> [-ai_version <version>] -gpu true|false
//     GraXpert <image> -cli -cmd denoising -output <name> -strength <0..1> -batch_size <1..32>
//         [-ai_version <version>] -gpu true|false
//
// -output takes the name without an extension; GraXpert adds the extension of the format it
// writes, which for a FITS input is ".fits". Without -ai_version GraXpert uses its newest model
// and downloads one it does not have. GraXpert prints no progress, only log lines on standard
// error; lines with the level ERROR are taken as its error message.

#include "external/bridge.h"

#include "external/tool_registry.h"

#include <starbench/process_declaration.h>

#include <algorithm>
#include <memory>

namespace starbench {

namespace {

using detail::Bridge;
using detail::ExchangeFolder;
using detail::ToolRun;
using detail::ToolRunState;

ParameterDeclaration ai_version_parameter() {
    return {.identifier = "ai_version",
            .label = "AI model version",
            .help = "The version of GraXpert's AI model, such as 1.1; empty for the newest one "
                    "GraXpert has or can download. GraXpert keeps its models itself; Starbench "
                    "neither downloads nor installs any.",
            .kind = TextParameter{.default_value = "", .maximum_length = 20, .examples = {"1.1"}},
            .advanced = true};
}

ParameterDeclaration gpu_parameter() {
    return {.identifier = "use_gpu",
            .label = "Use the GPU",
            .help = "Lets GraXpert run its AI model on a graphics card if it can use one (its own "
                    "choice of device, independent of the device chosen in Starbench). Off runs "
                    "it on the processor.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true};
}

/// Digits with single dots between them only, so that the text cannot be read as anything but a
/// version.
std::optional<std::string> check_ai_version(const ParameterSet& parameters) {
    const std::string& version = parameters.text("ai_version");
    const bool valid = std::all_of(version.begin(), version.end(),
                                   [](char c) { return (c >= '0' && c <= '9') || c == '.'; }) &&
                       (version.empty() || (version.front() != '.' && version.back() != '.')) &&
                       version.find("..") == std::string::npos;
    if (!valid) {
        return "ai_version: \"" + version +
               "\" is not a version number; write digits and dots, such as 1.1, or leave it "
               "empty for the newest model.";
    }
    return std::nullopt;
}

void add_common_arguments(const ParameterSet& parameters, std::vector<std::string>& arguments) {
    if (const std::string& version = parameters.text("ai_version"); !version.empty()) {
        arguments.insert(arguments.end(), {"-ai_version", version});
    }
    arguments.insert(arguments.end(), {"-gpu", parameters.boolean("use_gpu") ? "true" : "false"});
}

/// GraXpert runs its model through a runtime that fails on some graphics cards (older ones, or
/// with an older driver), and its packaged form then shows the reason in a window of its own
/// and logs nothing. Where it named no error itself and was to use the graphics card, the way
/// out is the processor.
std::string graxpert_failure_advice(const ParameterSet& parameters, const ToolRunState& state) {
    if (!state.error.empty() || !parameters.boolean("use_gpu")) {
        return {};
    }
    return "If it failed on the graphics card (an older card or driver, or too little memory "
           "on it), switch Use the GPU off: GraXpert then runs its model on the processor, "
           "slower but on every computer.";
}

/// GraXpert logs "<date> <time> <process> <logger> ERROR <message>"; the message of the last
/// such line is its error.
void read_graxpert_line(std::string_view line, ToolRunState& state) {
    const auto found = line.find(" ERROR ");
    if (found != line.npos) {
        std::string_view message = line.substr(found + 7);
        while (!message.empty() && message.front() == ' ') {
            message.remove_prefix(1);
        }
        if (!message.empty()) {
            state.error = std::string(message.substr(0, 400));
        }
    }
}

class GraxpertBackgroundExtraction final : public Bridge {
  public:
    GraxpertBackgroundExtraction() : Bridge(make_declaration()) {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration;
        declaration.identifier = "graxpert_background_extraction";
        declaration.label = "Background Extraction (GraXpert)";
        declaration.summary =
            "Removes gradients and light pollution with GraXpert's AI model; GraXpert is a "
            "separate program that you install.";
        declaration.description =
            "GraXpert, a separate program that is not part of Starbench, models the background "
            "of the image with its AI model and subtracts it from the image or divides the image "
            "by it. Starbench hands GraXpert the image as a 32-bit FITS file in a temporary "
            "folder, runs it and takes its result back; header keywords stay those of the "
            "image.\n\n"
            "GraXpert expects a linear image, before any stretch, as it comes from stacking. The "
            "result is linear too.\n\n"
            "GraXpert keeps its AI models itself and downloads them from its own server the "
            "first time it needs one; Starbench downloads nothing. A run can take a minute or "
            "more and cannot be previewed. Since GraXpert may give a slightly different result "
            "when it runs again (another model version, another device), the history keeps the "
            "result instead of running GraXpert again for undo and redo.";
        declaration.external_tool = "graxpert";
        declaration.keeps_size = true;
        // A reduced preview would mislead: another program judges the pixels.
        declaration.reduced_preview = ReducedPreview::full;
        declaration.keeps_linearity = true;
        // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
        declaration.keeps_flux_scale = true;
        declaration.parameters = {
            {.identifier = "correction",
             .label = "Correction",
             .help = "How the background is taken out: subtracted (for light pollution and "
                     "gradients) or divided (for vignetting that the flats did not correct).",
             .kind = ChoiceParameter{.options = {{.identifier = "subtraction",
                                                  .label = "Subtraction",
                                                  .help = "The background is subtracted."},
                                                 {.identifier = "division",
                                                  .label = "Division",
                                                  .help = "The image is divided by the "
                                                          "background."}},
                                     .default_value = "subtraction"}},
            {.identifier = "smoothing",
             .label = "Smoothing",
             .help = "How strongly GraXpert smooths the background model, from 0 (none) to 1 "
                     "(most).",
             .kind = RealParameter{.default_value = 0.0,
                                   .minimum = 0.0,
                                   .maximum = 1.0,
                                   .step = 0.05,
                                   .scale = ControlScale::linear,
                                   .unit = "",
                                   .decimals = 2}},
            ai_version_parameter(),
            gpu_parameter(),
        };
        return declaration;
    }

    std::optional<std::string> check_combination(const ParameterSet& parameters) const override {
        return check_ai_version(parameters);
    }

    ToolRun prepare(const ParameterSet& parameters, const std::filesystem::path& input,
                    const ExchangeFolder& folder) const override {
        ToolRun run;
        run.arguments = {detail::path_argument(input),
                         "-cli",
                         "-cmd",
                         "background-extraction",
                         "-output",
                         detail::path_argument(folder.file("result")),
                         "-correction",
                         parameters.choice("correction") == "division" ? "Division" : "Subtraction",
                         "-smoothing",
                         detail::argument_text(parameters.real("smoothing"))};
        add_common_arguments(parameters, run.arguments);
        return run;
    }

    void read_line(detail::OutputStream /*stream*/, std::string_view line,
                   ToolRunState& state) const override {
        read_graxpert_line(line, state);
    }

    std::string failure_advice(const ParameterSet& parameters,
                               const ToolRunState& state) const override {
        return graxpert_failure_advice(parameters, state);
    }

    /// With Use the GPU, GraXpert takes a graphics card where its runtime finds one.
    ExternalToolDevice tool_device(const ParameterSet& parameters) const override {
        return parameters.boolean("use_gpu") ? ExternalToolDevice::tool_chooses
                                             : ExternalToolDevice::processor;
    }

    std::string graphics_memory_advice(const ParameterSet& /*parameters*/) const override {
        return "Close other programs that use the graphics card and try again, or switch Use the "
               "GPU off: GraXpert then runs its model on the processor.";
    }

    std::filesystem::path result_file(const ParameterSet& /*parameters*/,
                                      const ExchangeFolder& folder,
                                      const ToolRunState& /*state*/) const override {
        return folder.file("result.fits");
    }
};

class GraxpertDenoising final : public Bridge {
  public:
    GraxpertDenoising() : Bridge(make_declaration()) {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration;
        declaration.identifier = "graxpert_denoising";
        declaration.label = "Denoising (GraXpert)";
        declaration.summary = "Reduces noise with GraXpert's AI model; GraXpert is a separate "
                              "program that you install.";
        declaration.description =
            "GraXpert, a separate program that is not part of Starbench, reduces the noise of "
            "the image with its AI model. Starbench hands GraXpert the image as a 32-bit FITS "
            "file in a temporary folder, runs it and takes its result back; header keywords "
            "stay those of the image.\n\n"
            "GraXpert takes linear and stretched images; it does not stretch the image itself, "
            "so a linear image stays linear.\n\n"
            "GraXpert keeps its AI models itself and downloads them from its own server the "
            "first time it needs one; Starbench downloads nothing. A run can take several "
            "minutes without a graphics card and cannot be previewed. Since GraXpert may give a "
            "slightly different result when it runs again, the history keeps the result instead "
            "of running GraXpert again for undo and redo.";
        declaration.external_tool = "graxpert";
        declaration.keeps_size = true;
        // A reduced preview would mislead: another program judges the pixels.
        declaration.reduced_preview = ReducedPreview::full;
        declaration.keeps_linearity = true;
        // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
        declaration.keeps_flux_scale = true;
        declaration.parameters = {
            {.identifier = "strength",
             .label = "Strength",
             .help = "How strongly the noise is reduced, from 0 (not at all) to 1 (GraXpert's "
                     "full result).",
             .kind = RealParameter{.default_value = 0.5,
                                   .minimum = 0.0,
                                   .maximum = 1.0,
                                   .step = 0.05,
                                   .scale = ControlScale::linear,
                                   .unit = "",
                                   .decimals = 2}},
            {.identifier = "batch_size",
             .label = "Batch size",
             .help = "Number of tiles GraXpert denoises at once. Larger batches can be faster on "
                     "a graphics card with much memory; too large ones run out of memory.",
             .kind = IntegerParameter{.default_value = 4,
                                      .minimum = 1,
                                      .maximum = 32,
                                      .step = 1,
                                      .scale = ControlScale::linear,
                                      .unit = ""},
             .advanced = true},
            ai_version_parameter(),
            gpu_parameter(),
        };
        return declaration;
    }

    std::optional<std::string> check_combination(const ParameterSet& parameters) const override {
        return check_ai_version(parameters);
    }

    ToolRun prepare(const ParameterSet& parameters, const std::filesystem::path& input,
                    const ExchangeFolder& folder) const override {
        ToolRun run;
        run.arguments = {detail::path_argument(input),
                         "-cli",
                         "-cmd",
                         "denoising",
                         "-output",
                         detail::path_argument(folder.file("result")),
                         "-strength",
                         detail::argument_text(parameters.real("strength")),
                         "-batch_size",
                         std::to_string(parameters.integer("batch_size"))};
        add_common_arguments(parameters, run.arguments);
        return run;
    }

    void read_line(detail::OutputStream /*stream*/, std::string_view line,
                   ToolRunState& state) const override {
        read_graxpert_line(line, state);
    }

    std::string failure_advice(const ParameterSet& parameters,
                               const ToolRunState& state) const override {
        return graxpert_failure_advice(parameters, state);
    }

    /// With Use the GPU, GraXpert takes a graphics card where its runtime finds one.
    ExternalToolDevice tool_device(const ParameterSet& parameters) const override {
        return parameters.boolean("use_gpu") ? ExternalToolDevice::tool_chooses
                                             : ExternalToolDevice::processor;
    }

    std::string graphics_memory_advice(const ParameterSet& /*parameters*/) const override {
        return "Close other programs that use the graphics card and try again, lower Batch size, "
               "or switch Use the GPU off: GraXpert then runs its model on the processor.";
    }

    std::filesystem::path result_file(const ParameterSet& /*parameters*/,
                                      const ExchangeFolder& folder,
                                      const ToolRunState& /*state*/) const override {
        return folder.file("result.fits");
    }
};

} // namespace

namespace processes {

std::unique_ptr<Process> make_graxpert_background_extraction() {
    return std::make_unique<GraxpertBackgroundExtraction>();
}

std::unique_ptr<Process> make_graxpert_denoising() { return std::make_unique<GraxpertDenoising>(); }

} // namespace processes

} // namespace starbench
