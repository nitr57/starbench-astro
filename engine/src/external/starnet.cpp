// SPDX-License-Identifier: GPL-3.0-or-later

// Bridge to StarNet2 (starnetastro.com): star removal with its neural network.
//
// The command line of StarNet2 2.6 and newer, as its command-line reference describes it:
//
//     starnet2 --input <image> --output <starless> [--mask <stars>] [--unscreen <stars>]
//         [--stride <even, 2..512>] [--upsample] [--linear] [--machine-progress]
//
// Float FITS input must lie in 0..1 without --linear and must not hold NaN or infinities; the
// bridge limits the samples to 0..1 with --linear too (input_form). Images must be at least
// 512 x 512 pixels (256 x 256 with --upsample). FITS output from FITS input keeps the sample
// type, here 32-bit floating point. --mask writes the stars as the positive difference
// input - starless, limited to 0..1; --unscreen writes a star layer for screen blending, with
// which 1 - (1 - starless) (1 - stars) gives the input back. --machine-progress prints progress
// events as JSON lines on standard error; their fields are not documented, so the bridge takes
// "current" of "total" where an event has them (as version 2.6.2 sends them), else "percent"
// (0 to 100), else a number from a field named progress, fraction or done (a percentage when
// above 1), and
// the message of an event whose event, type or level is "error".

#include "external/bridge.h"

#include "external/json.h"

#include <starbench/process_declaration.h>

#include <array>
#include <memory>

namespace starbench {

namespace {

using detail::Bridge;
using detail::ExchangeFolder;
using detail::ToolRun;
using detail::ToolRunState;

class StarnetStarRemoval final : public Bridge {
  public:
    StarnetStarRemoval() : Bridge(make_declaration()) {}

  private:
    /// Its command line has no choice of device: the network runs on the graphics card where
    /// its runtime finds a usable one, so a run waits for the others that may use it.
    ExternalToolDevice tool_device(const ParameterSet& /*parameters*/) const override {
        return ExternalToolDevice::tool_chooses;
    }

    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration;
        declaration.identifier = "starnet_star_removal";
        declaration.label = "Star Removal (StarNet)";
        declaration.summary = "Removes the stars, or keeps only them, with StarNet2; StarNet2 is "
                              "a separate program that you install.";
        declaration.description =
            "StarNet2, a separate program that is not part of Starbench, removes the stars of "
            "the image with its neural network. Starbench hands StarNet2 the image as a 32-bit "
            "FITS file in a temporary folder, runs it and takes its result back: the starless "
            "image, or the stars alone. Header keywords stay those of the image. It needs the "
            "command-line program starnet2 of StarNet2 2.6 or newer; Starbench does not check the "
            "version.\n"
            "\n"
            "StarNet2 works on stretched images. For a linear image, switch on \"Linear image\": "
            "StarNet2 then brightens the image for its network and reverses that afterwards, so "
            "that the result is linear too. StarNet2 takes samples from 0 to 1 only: Starbench "
            "limits samples outside that range to it, and sets samples without a value to 0, "
            "before StarNet2 sees them, and says after the step how many it changed and the "
            "highest and lowest. The image must be at least 512 x 512 pixels (256 x 256 "
            "with upsampling).\n\n"
            "The stars alone come in two forms, both written by StarNet2: subtracted (stars = "
            "image - starless, at least 0, so that starless + stars gives the image back where "
            "nothing was limited) and unscreened (so that 1 - (1 - starless) (1 - stars) gives "
            "the image back, the form for adding stars to a stretched image with screen "
            "blending).\n\n"
            "A run can take minutes and cannot be previewed. The history keeps the result "
            "instead of running StarNet2 again for undo and redo.\n\n"
            "StarNet2 comes with a licence agreement of its own, which you accept once: before "
            "StarNet2 first runs, Starbench shows the agreement of your copy and asks you to "
            "accept it. It asks again if the terms or their path change, or if the program "
            "changes after you selected the file of the agreement yourself.";
        declaration.external_tool = "starnet";
        declaration.keeps_size = true;
        // A reduced preview would mislead: another program judges the pixels.
        declaration.reduced_preview = ReducedPreview::full;
        declaration.keeps_linearity = true;
        // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
        declaration.keeps_flux_scale = true;
        declaration.parameters = {
            {.identifier = "result",
             .label = "Result",
             .help = "What becomes the image: the image without stars, or the stars alone.",
             .kind =
                 ChoiceParameter{
                     .options = {{.identifier = "starless",
                                  .label = "Starless image",
                                  .help = "The image with the stars removed."},
                                 {.identifier = "stars",
                                  .label = "Stars, subtracted",
                                  .help =
                                      "The stars alone: image minus starless image, at least 0."},
                                 {.identifier = "stars_unscreened",
                                  .label = "Stars, unscreened",
                                  .help = "The stars alone as a layer for screen blending with the "
                                          "starless image."}},
                     .default_value = "starless"}},
            {.identifier = "linear",
             .label = "Linear image",
             .help = "On for a linear image (before any stretch): StarNet2 stretches it for its "
                     "network and reverses the stretch afterwards. Off for a stretched image.",
             .kind = BooleanParameter{.default_value = false}},
            {.identifier = "upsample",
             .label = "Upsample",
             .help = "Lets StarNet2 work at twice the size, for small, tight stars; takes about "
                     "four times as long.",
             .kind = BooleanParameter{.default_value = false}},
            {.identifier = "stride",
             .label = "Stride",
             .help = "Step between the tiles StarNet2 processes, an even number of pixels. Its "
                     "author recommends the default of 256.",
             .kind = IntegerParameter{.default_value = 256,
                                      .minimum = 2,
                                      .maximum = 512,
                                      .step = 2,
                                      .scale = ControlScale::linear,
                                      .unit = "px"},
             .advanced = true},
        };
        return declaration;
    }

    std::optional<std::string> part_taken_out(const ParameterSet& parameters) const override {
        return parameters.choice("result") == "starless" ? std::optional<std::string>("Stars")
                                                         : std::nullopt;
    }

    std::optional<std::string> check_combination(const ParameterSet& parameters) const override {
        if (parameters.integer("stride") % 2 != 0) {
            return "stride: StarNet2 takes an even stride, not " +
                   std::to_string(parameters.integer("stride")) + ".";
        }
        return std::nullopt;
    }

    std::optional<std::string> check_size(const ParameterSet& parameters,
                                          const ImageSize& size) const override {
        if (auto problem = Bridge::check_size(parameters, size)) {
            return problem;
        }
        const std::size_t least = parameters.boolean("upsample") ? 256 : 512;
        if (size.width < least || size.height < least) {
            return "StarNet2 needs an image of at least " + std::to_string(least) + " x " +
                   std::to_string(least) + " pixels" +
                   (parameters.boolean("upsample") ? " with upsampling" : "") + "; this one is " +
                   std::to_string(size.width) + " x " + std::to_string(size.height) + ".";
        }
        return std::nullopt;
    }

    detail::ExchangeInput input_form(const ParameterSet& /*parameters*/) const override {
        return {.limit_to_unit_range = true};
    }

    ToolRun prepare(const ParameterSet& parameters, const std::filesystem::path& input,
                    const ExchangeFolder& folder) const override {
        ToolRun run;
        run.arguments = {"--input", detail::path_argument(input), "--output",
                         detail::path_argument(folder.file("starless.fits"))};
        const std::string& result = parameters.choice("result");
        if (result == "stars") {
            run.arguments.insert(run.arguments.end(),
                                 {"--mask", detail::path_argument(folder.file("stars.fits"))});
        } else if (result == "stars_unscreened") {
            run.arguments.insert(run.arguments.end(),
                                 {"--unscreen", detail::path_argument(folder.file("stars.fits"))});
        }
        run.arguments.insert(run.arguments.end(),
                             {"--stride", std::to_string(parameters.integer("stride"))});
        if (parameters.boolean("upsample")) {
            run.arguments.emplace_back("--upsample");
        }
        if (parameters.boolean("linear")) {
            run.arguments.emplace_back("--linear");
        }
        run.arguments.emplace_back("--machine-progress");
        return run;
    }

    void read_line(detail::OutputStream /*stream*/, std::string_view line,
                   ToolRunState& state) const override {
        const auto event = detail::parse_json(line);
        if (!event || event->object() == nullptr) {
            return;
        }
        for (const char* key : std::array{"event", "type", "level"}) {
            const auto* kind = event->member(key);
            const auto* message = event->member("message");
            if (kind != nullptr && kind->string() != nullptr && *kind->string() == "error" &&
                message != nullptr && message->string() != nullptr) {
                state.error = message->string()->substr(0, 400);
                return;
            }
        }
        // A count of a total says it without doubt; version 2.6.2 sends "current" and "total"
        // with a "percent" from 0 to 100.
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
            return;
        }
        for (const char* key : std::array{"progress", "fraction", "done"}) {
            const auto* value = event->member(key);
            if (value != nullptr && value->number()) {
                const double number = *value->number();
                state.progress = number > 1.0 ? number / 100.0 : number;
                return;
            }
        }
    }

    std::filesystem::path result_file(const ParameterSet& parameters, const ExchangeFolder& folder,
                                      const ToolRunState& /*state*/) const override {
        return folder.file(parameters.choice("result") == "starless" ? "starless.fits"
                                                                     : "stars.fits");
    }
};

} // namespace

namespace processes {

std::unique_ptr<Process> make_starnet_star_removal() {
    return std::make_unique<StarnetStarRemoval>();
}

} // namespace processes

} // namespace starbench
