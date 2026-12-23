// SPDX-License-Identifier: GPL-3.0-or-later

// Bridge to DeepSNR (starnetastro.com): noise reduction with its neural network.
//
// The command line of DeepSNR, as the README.txt of its command-line package and its --help
// describe it (version 1.3.2):
//
//     deepsnr --input <image> --output <denoised> [--model 1|2] [--stride <even, 2..512>]
//         [--linear [--shadows-clipping <negative>] [--target-background <0..1, exclusive>]]
//         [--quiet] [--machine-progress]
//
// Model 2, the default, takes colour and mono images; model 1 takes colour images only, and a
// colour image with three equal planes counts as mono. Images must be at least 512 x 512 pixels
// with one or three channels. Float FITS input must lie in 0..1 (with --linear, samples above 1
// are clipped with a warning) and must not hold NaN or infinities; FITS output from FITS input
// keeps the sample type, here 32-bit floating point. --linear brightens each channel with a
// midtones transfer function for the network and reverses it afterwards; --shadows-clipping (in
// normalised MAD units, default -2.8) and --target-background (default 0.25) set that stretch and
// are refused without --linear. The default stride is 480. --quiet leaves only warnings and errors.
// --machine-progress prints JSON lines on standard error: progress events of the schema
// "starnetastro.cli.progress.v1" ("start", "progress", "finish" with "current" of "total" and a
// "percent"; "error" with a "message" whose first line is the error and whose further lines name
// the program and its model files) and diagnostics of their own schema, which the bridge does not
// need. The program ends with a code other than 0 after an error.

#include "external/bridge.h"

#include "external/json.h"

#include <starbench/process_declaration.h>

#include <algorithm>
#include <memory>
#include <string>

namespace starbench {

namespace {

using detail::Bridge;
using detail::ExchangeFolder;
using detail::ToolRun;
using detail::ToolRunState;

/// The smallest width and height DeepSNR takes: the window it processes.
constexpr std::size_t least_size = 512;

class DeepsnrNoiseReduction final : public Bridge {
  public:
    DeepsnrNoiseReduction() : Bridge(make_declaration()) {}

  private:
    /// Its command line has no choice of device: the network runs on the graphics card where
    /// its runtime finds a usable one, so a run waits for the others that may use it.
    ExternalToolDevice tool_device(const ParameterSet& /*parameters*/) const override {
        return ExternalToolDevice::tool_chooses;
    }

    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration;
        declaration.identifier = "deepsnr_noise_reduction";
        declaration.label = "Noise Reduction (DeepSNR)";
        declaration.summary = "Reduces noise with DeepSNR's neural network; DeepSNR is a separate "
                              "program that you install.";
        declaration.description =
            "DeepSNR, a separate program by the author of StarNet2 that is not part of "
            "Starbench, reduces the noise of the image with its neural network. Starbench hands "
            "DeepSNR the image as a 32-bit FITS file in a temporary folder, runs it and takes its "
            "result back; header keywords stay those of the image. It needs the command-line "
            "program deepsnr.\n\n"
            "DeepSNR works on stretched images. For a linear image, switch on \"Linear image\": "
            "DeepSNR then brightens each channel for its network and reverses that afterwards, "
            "so that the result is linear too. DeepSNR takes samples from 0 to 1 only: Starbench "
            "limits samples outside that range to it, and sets samples without a value to 0, "
            "before DeepSNR sees them, and says after the step how many it changed and the "
            "highest and lowest.\n\n"
            "DeepSNR is made for noise that changes from pixel to pixel, as in a stack of many "
            "frames, not for noise that is correlated over several pixels, such as walking noise. "
            "It takes colour and mono images of at least 512 x 512 pixels. Model 1 takes colour "
            "images only, and DeepSNR counts a colour image whose three channels are equal as "
            "mono. It has no setting for the strength of the reduction.\n\n"
            "A run can take minutes on a large image and cannot be previewed. The history keeps "
            "the result instead of running DeepSNR again for undo and redo.\n\n"
            "DeepSNR comes with a licence agreement of its own, which you accept once: before "
            "DeepSNR first runs, Starbench shows the agreement of your copy and asks you to "
            "accept it. It asks again if the terms or their path change, or if the program "
            "changes after you selected the file of the agreement yourself.";
        declaration.external_tool = "deepsnr";
        declaration.keeps_size = true;
        // A reduced preview would mislead: another program judges the pixels.
        declaration.reduced_preview = ReducedPreview::full;
        declaration.keeps_linearity = true;
        // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
        declaration.keeps_flux_scale = true;
        declaration.parameters = {
            {.identifier = "model",
             .label = "Model",
             .help = "The neural network DeepSNR uses: model 2, its default, for colour and mono "
                     "images, or the older model 1 for colour images only.",
             .kind = ChoiceParameter{.options = {{.identifier = "v2",
                                                  .label = "Model 2",
                                                  .help = "For colour and mono images."},
                                                 {.identifier = "v1",
                                                  .label = "Model 1",
                                                  .help = "The older model, for colour images "
                                                          "only."}},
                                     .default_value = "v2"}},
            {.identifier = "linear",
             .label = "Linear image",
             .help = "On for a linear image (before any stretch): DeepSNR stretches each channel "
                     "for its network and reverses the stretch afterwards. Off for a stretched "
                     "image.",
             .kind = BooleanParameter{.default_value = false}},
            {.identifier = "stride",
             .label = "Stride",
             .help = "Step between the tiles of 512 pixels DeepSNR processes, an even number of "
                     "pixels. Smaller steps let the tiles overlap more and take longer; DeepSNR's "
                     "default is 480.",
             .kind = IntegerParameter{.default_value = 480,
                                      .minimum = 2,
                                      .maximum = 512,
                                      .step = 2,
                                      .scale = ControlScale::linear,
                                      .unit = "px"},
             .advanced = true},
            {.identifier = "shadows_clipping",
             .label = "Shadows clipping",
             .help = "Used with Linear image only: where the black point of DeepSNR's stretch "
                     "lies, in noise widths from the background (normalised median absolute "
                     "deviations), a negative number. DeepSNR's default is -2.8.",
             .kind = RealParameter{.default_value = -2.8,
                                   .minimum = -10.0,
                                   .maximum = -0.1,
                                   .step = 0.1,
                                   .scale = ControlScale::linear,
                                   .unit = "sigma",
                                   .decimals = 2},
             .advanced = true},
            {.identifier = "target_background",
             .label = "Target background",
             .help = "Used with Linear image only: the brightness the background has in "
                     "DeepSNR's stretch, from 0 (black) to 1 (white). DeepSNR's default is 0.25.",
             .kind = RealParameter{.default_value = 0.25,
                                   .minimum = 0.01,
                                   .maximum = 0.99,
                                   .step = 0.01,
                                   .scale = ControlScale::linear,
                                   .unit = "",
                                   .decimals = 2},
             .advanced = true},
        };
        return declaration;
    }

    std::optional<std::string> check_combination(const ParameterSet& parameters) const override {
        if (parameters.integer("stride") % 2 != 0) {
            return "stride: DeepSNR takes an even stride, not " +
                   std::to_string(parameters.integer("stride")) + ".";
        }
        return std::nullopt;
    }

    std::optional<std::string> check_size(const ParameterSet& parameters,
                                          const ImageSize& size) const override {
        if (auto problem = Bridge::check_size(parameters, size)) {
            return problem;
        }
        if (size.width < least_size || size.height < least_size) {
            return "DeepSNR needs an image of at least " + std::to_string(least_size) + " x " +
                   std::to_string(least_size) + " pixels; this one is " +
                   std::to_string(size.width) + " x " + std::to_string(size.height) + ".";
        }
        if (size.channels == 1 && parameters.choice("model") == "v1") {
            return "DeepSNR's model 1 takes colour images only; choose model 2 for this mono "
                   "image.";
        }
        return std::nullopt;
    }

    detail::ExchangeInput input_form(const ParameterSet& /*parameters*/) const override {
        return {.limit_to_unit_range = true};
    }

    ToolRun prepare(const ParameterSet& parameters, const std::filesystem::path& input,
                    const ExchangeFolder& folder) const override {
        ToolRun run;
        run.arguments = {"--input",  detail::path_argument(input),
                         "--output", detail::path_argument(folder.file("denoised.fits")),
                         "--model",  parameters.choice("model") == "v1" ? "1" : "2",
                         "--stride", std::to_string(parameters.integer("stride"))};
        // DeepSNR refuses the settings of its stretch without --linear.
        if (parameters.boolean("linear")) {
            run.arguments.insert(run.arguments.end(),
                                 {"--linear", "--shadows-clipping",
                                  detail::argument_text(parameters.real("shadows_clipping")),
                                  "--target-background",
                                  detail::argument_text(parameters.real("target_background"))});
        }
        // Quiet leaves out the long diagnostics, so that the last lines of an error message are
        // DeepSNR's warnings and errors.
        run.arguments.insert(run.arguments.end(), {"--quiet", "--machine-progress"});
        return run;
    }

    void read_line(detail::OutputStream /*stream*/, std::string_view line,
                   ToolRunState& state) const override {
        const auto event = detail::parse_json(line);
        if (!event || event->object() == nullptr) {
            return;
        }
        const auto* schema = event->member("schema");
        const auto* kind = event->member("event");
        if (schema == nullptr || schema->string() == nullptr ||
            *schema->string() != "starnetastro.cli.progress.v1" || kind == nullptr ||
            kind->string() == nullptr) {
            return;
        }
        if (*kind->string() == "error") {
            if (const auto* message = event->member("message");
                message != nullptr && message->string() != nullptr) {
                // The first line is the error; the further ones name the program and the paths
                // of its model files, which say nothing about the image.
                const std::string& text = *message->string();
                state.error = text.substr(0, std::min<std::size_t>(text.find('\n'), 400));
            }
            return;
        }
        const auto* current = event->member("current");
        const auto* total = event->member("total");
        if (current != nullptr && current->number() && total != nullptr && total->number() &&
            *total->number() > 0.0) {
            state.progress = *current->number() / *total->number();
            return;
        }
        if (const auto* percent = event->member("percent");
            percent != nullptr && percent->number()) {
            state.progress = *percent->number() / 100.0;
        }
    }

    std::filesystem::path result_file(const ParameterSet& /*parameters*/,
                                      const ExchangeFolder& folder,
                                      const ToolRunState& /*state*/) const override {
        return folder.file("denoised.fits");
    }
};

} // namespace

namespace processes {

std::unique_ptr<Process> make_deepsnr_noise_reduction() {
    return std::make_unique<DeepsnrNoiseReduction>();
}

} // namespace processes

} // namespace starbench
