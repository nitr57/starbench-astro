// SPDX-License-Identifier: GPL-3.0-or-later

// Bridges to Siril (siril.org) through its command-line program siril-cli and a script.
//
// Siril runs a script file with
//
//     siril-cli -d <working directory> -s <script>
//
// as its manual page describes. Starbench writes the script itself from a fixed template; no
// text of the user goes into it, only numbers and switches that the parameters allow:
//
//     requires 1.2.0
//     set32bits
//     load input
//     <one command of Siril's command reference>
//     save result
//
// "load input" reads input.fits from the working directory (Siril tries the name, then .fit,
// then .fits); "save result" writes result with the FITS extension set in Siril's preferences
// (.fit, .fits or .fts), as 32-bit floating point after set32bits. The commands, as Siril's
// command reference gives them:
//
//     rmgreen [-nopreserve] type [amount]       (type 0..3; amount 0..1 for types 2 and 3)
//     denoise [-nocosmetic] [-mod=m] [-vst] [-indep]
//     unclipstars
//
// Siril prints no progress that a script run could follow; it ends with a non-zero exit code
// when a command of the script fails.

#include "external/bridge.h"

#include <starbench/process_declaration.h>

#include <array>
#include <memory>
#include <string_view>

namespace starbench {

namespace {

using detail::Bridge;
using detail::ExchangeFolder;
using detail::ToolRun;
using detail::ToolRunState;

constexpr std::string_view common_description =
    "Siril, a separate program that is not part of Starbench, does the work: Starbench hands "
    "it the image as a 32-bit FITS file in a temporary folder together with a short script "
    "that Starbench writes, runs its command-line program siril-cli (Siril 1.2 or newer) and "
    "takes the result back; header keywords stay those of the image.\n\n"
    "A run cannot be previewed. The history keeps the result instead of running Siril again "
    "for undo and redo, since another version of Siril can give a different result.";

/// The common part of the Siril bridges: the script around one command.
class SirilBridge : public Bridge {
  protected:
    using Bridge::Bridge;

    /// The command of the script, built from the parameters only.
    [[nodiscard]] virtual std::string command(const ParameterSet& parameters) const = 0;

  private:
    ToolRun prepare(const ParameterSet& parameters, const std::filesystem::path& /*input*/,
                    const ExchangeFolder& folder) const final {
        ToolRun run;
        run.files = {{"starbench.ssf", "requires 1.2.0\n"
                                       "set32bits\n"
                                       "load input\n" +
                                           command(parameters) +
                                           "\n"
                                           "save result\n"}};
        run.arguments = {"-d", detail::path_argument(folder.path()), "-s",
                         detail::path_argument(folder.file("starbench.ssf"))};
        return run;
    }

    std::filesystem::path result_file(const ParameterSet& /*parameters*/,
                                      const ExchangeFolder& folder,
                                      const ToolRunState& /*state*/) const final {
        for (const char* name : std::array{"result.fit", "result.fits", "result.fts"}) {
            std::error_code error;
            if (std::filesystem::exists(folder.file(name), error)) {
                return folder.file(name);
            }
        }
        return folder.file("result.fit");
    }
};

ProcessDeclaration siril_declaration(std::string identifier, std::string label, std::string summary,
                                     std::string description) {
    ProcessDeclaration declaration;
    declaration.identifier = std::move(identifier);
    declaration.label = std::move(label);
    declaration.summary = std::move(summary);
    declaration.description = std::move(description) + "\n\n" + std::string(common_description);
    declaration.external_tool = "siril";
    declaration.keeps_size = true;
    // A reduced preview would mislead: another program judges the pixels.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    return declaration;
}

class SirilGreenNoiseRemoval final : public SirilBridge {
  public:
    SirilGreenNoiseRemoval() : SirilBridge(make_declaration()) {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration = siril_declaration(
            "siril_green_noise_removal", "Green Noise Removal (Siril)",
            "Removes a green cast with Siril's rmgreen command; Siril is a separate program "
            "that you install.",
            "Siril's rmgreen command lowers green where it is stronger than red and blue "
            "allow, which removes the green cast and green noise that colour images often show "
            "after a colour calibration. It works on colour images only. By default the "
            "lightness of each pixel is kept.");
        declaration.parameters = {
            {.identifier = "method",
             .label = "Method",
             .help = "How the neutral level for green is taken from red and blue.",
             .kind =
                 ChoiceParameter{
                     .options = {{.identifier = "average_neutral",
                                  .label = "Average neutral",
                                  .help = "Green at most the average of red and blue."},
                                 {.identifier = "maximum_neutral",
                                  .label = "Maximum neutral",
                                  .help = "Green at most the larger of red and blue."},
                                 {.identifier = "maximum_mask",
                                  .label = "Maximum mask",
                                  .help = "A mask from the larger of red and blue; the amount "
                                          "applies."},
                                 {.identifier = "additive_mask",
                                  .label = "Additive mask",
                                  .help = "A mask from red plus blue; the amount applies."}},
                     .default_value = "average_neutral"}},
            {.identifier = "amount",
             .label = "Amount",
             .help = "How strongly the masked methods act, from 0 to 1; the neutral methods do "
                     "not use it.",
             .kind = RealParameter{.default_value = 1.0,
                                   .minimum = 0.0,
                                   .maximum = 1.0,
                                   .step = 0.05,
                                   .scale = ControlScale::linear,
                                   .unit = "",
                                   .decimals = 2}},
            {.identifier = "preserve_lightness",
             .label = "Preserve lightness",
             .help = "Keeps the lightness of each pixel; off lets the image get darker where "
                     "green is taken out.",
             .kind = BooleanParameter{.default_value = true}},
        };
        return declaration;
    }

    std::optional<std::string> check_size(const ParameterSet& parameters,
                                          const ImageSize& size) const override {
        if (auto problem = Bridge::check_size(parameters, size)) {
            return problem;
        }
        if (size.channels != 3) {
            return "Siril's rmgreen works on colour images; this one has 1 channel.";
        }
        return std::nullopt;
    }

    std::string command(const ParameterSet& parameters) const override {
        const std::string& method = parameters.choice("method");
        const int type = method == "maximum_neutral" ? 1
                         : method == "maximum_mask"  ? 2
                         : method == "additive_mask" ? 3
                                                     : 0;
        std::string text = "rmgreen";
        if (!parameters.boolean("preserve_lightness")) {
            text += " -nopreserve";
        }
        text += " " + std::to_string(type);
        if (type >= 2) {
            text += " " + detail::argument_text(parameters.real("amount"));
        }
        return text;
    }
};

class SirilDenoise final : public SirilBridge {
  public:
    SirilDenoise() : SirilBridge(make_declaration()) {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration = siril_declaration(
            "siril_denoise", "Denoise (Siril)",
            "Reduces noise with Siril's denoise command (non-local Bayes); Siril is a separate "
            "program that you install.",
            "Siril's denoise command reduces noise with the non-local Bayes method of Lebrun, "
            "Buades and Morel. It works on linear and stretched images and does not stretch "
            "them. Before denoising it corrects hot and cold pixels unless that is switched "
            "off.");
        // It leaves what a sample unit stands for, so a flux calibration in the header holds
        // on.
        declaration.keeps_flux_scale = true;
        declaration.parameters = {
            {.identifier = "modulation",
             .label = "Modulation",
             .help = "How much of the denoised image the result holds, from 0 (the image "
                     "unchanged) to 1 (fully denoised): modulation x denoised + (1 - "
                     "modulation) x image.",
             .kind = RealParameter{.default_value = 1.0,
                                   .minimum = 0.0,
                                   .maximum = 1.0,
                                   .step = 0.05,
                                   .scale = ControlScale::linear,
                                   .unit = "",
                                   .decimals = 2}},
            {.identifier = "cosmetic_correction",
             .label = "Correct hot and cold pixels",
             .help = "Lets Siril correct isolated hot and cold pixels before denoising.",
             .kind = BooleanParameter{.default_value = true}},
            {.identifier = "stabilise_variance",
             .label = "Stabilise variance",
             .help = "Applies a variance-stabilising transform first, which helps images with "
                     "few photons, such as short or narrowband exposures.",
             .kind = BooleanParameter{.default_value = false},
             .advanced = true},
            {.identifier = "independent_channels",
             .label = "Channels separately",
             .help = "Denoises each channel of a colour image on its own: slower, avoids rare "
                     "blocky colour artefacts.",
             .kind = BooleanParameter{.default_value = false},
             .advanced = true},
        };
        return declaration;
    }

    std::string command(const ParameterSet& parameters) const override {
        std::string text = "denoise";
        if (!parameters.boolean("cosmetic_correction")) {
            text += " -nocosmetic";
        }
        text += " -mod=" + detail::argument_text(parameters.real("modulation"));
        if (parameters.boolean("stabilise_variance")) {
            text += " -vst";
        }
        if (parameters.boolean("independent_channels")) {
            text += " -indep";
        }
        return text;
    }
};

class SirilUnclipStars final : public SirilBridge {
  public:
    SirilUnclipStars() : SirilBridge(make_declaration()) {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration = siril_declaration(
            "siril_unclip_stars", "Unclip Stars (Siril)",
            "Gives clipped stars a rounded profile again with Siril's unclipstars command; "
            "Siril is a separate program that you install.",
            "Siril's unclipstars command finds stars whose cores are clipped (flat at the "
            "brightest value) and fills their cores with a fitted profile, then scales the "
            "whole image so that every sample is at most 1. It has no parameters.");
        // It leaves what a sample unit stands for, so a flux calibration in the header holds
        // on.
        declaration.keeps_flux_scale = true;
        return declaration;
    }

    std::string command(const ParameterSet& /*parameters*/) const override { return "unclipstars"; }
};

} // namespace

namespace processes {

std::unique_ptr<Process> make_siril_denoise() { return std::make_unique<SirilDenoise>(); }

std::unique_ptr<Process> make_siril_green_noise_removal() {
    return std::make_unique<SirilGreenNoiseRemoval>();
}

std::unique_ptr<Process> make_siril_unclip_stars() { return std::make_unique<SirilUnclipStars>(); }

} // namespace processes

} // namespace starbench
