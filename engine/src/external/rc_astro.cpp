// SPDX-License-Identifier: GPL-3.0-or-later

// Bridges to the RC-Astro tools (rc-astro.com) through their command-line program rc-astro:
// StarXTerminator (sxt), NoiseXTerminator (nxt) and BlurXTerminator (bxt).
//
// The command line, as the integrator documentation that comes with the program describes it:
//
//     rc-astro <product> <input> -o <output> --json [--device auto|cpu|gpu]
//              [--ml-version <version>] [options...]
//
// with the options of each product from its parameter document (rc-astro <product> --json):
//     sxt  --depth 32F  --overlap 0..0.5  --difference (formerly --stars)  --unscreen
//     nxt  --overlap 0..0.5  --it 1..5  and the strengths 0..1 of one of four combinations:
//              --dn                                  (no separation)
//              --di --dc                             (intensity and colour)
//              --dhf --dlf --fs 1..100               (high and low frequencies)
//              --dihf --dilf --dchf --dclf --fs      (both)
//          The two separations are switches of the document without a flag of their own: the
//          strengths given say which one is meant. Strengths of two combinations together are
//          refused as a conflict (they cover the same band of noise), so only the strengths of
//          the chosen combination are given, and --fs only with frequency separation.
//     bxt  --overlap 0..0.5  --ss 0..0.7  --ash -0.5..0.5  --sn 0..1  --ansp=false
//          --nsd 0..8 (only with --ansp=false or --lp)  --lp (lunar/planetary mode; disables
//          ss, ash and ansp, which must then be left at 0, 0 and false)  --correct-only (pins
//          ss, ash, nsd, ansp, sn and lp; their own flags are then left out)
//          In lunar/planetary mode Starbench gives --lp, --nsd and --sn only.
// A boolean is switched on by its bare flag and off by "<flag>=false". --ml-version takes a model
// version that the licence covers, as the products document (rc-astro --json) lists them per
// product (mlVersions, newest first, such as 3.1 for a bugfix of 3); without it the program runs
// the newest of them. StarXTerminator requests that default explicitly with --ml-version 0.
//
// With --json the program writes one JSON event per line on standard output: "progress" with
// "done" in percent, "status" with the phase "complete" and the "output" file for every file
// written (with --difference the stars are written beside the starless image), and "error"
// with a "message" before it ends with a non-zero code. Exit code 77 means that the product is
// not licensed on this computer. FITS output keeps the input's row order and sample type, and
// floating-point samples outside 0..1 are rescaled into that range, so Starbench limits the
// input to 0..1 itself. Not every build reports the model in the events.

#include "external/bridge.h"

#include "external/json.h"
#include "external/tool_registry.h"

#include <starbench/process_declaration.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string_view>
#include <utility>

namespace starbench {

namespace {

using detail::Bridge;
using detail::ExchangeFolder;
using detail::ToolRun;
using detail::ToolRunState;

constexpr std::string_view common_description =
    "Starbench hands the image to the RC-Astro command line as a 32-bit FITS file in a "
    "temporary folder, runs it and takes its result back; header keywords stay those of the "
    "image. The tools rescale an image with samples outside 0 to 1 into that range. So that they "
    "do not, Starbench limits such samples to it, and sets samples without a value to 0, before "
    "the tool sees them, and says after the step how many it changed and the highest and lowest.\n"
    "\n"
    "The RC-Astro command line downloads its AI models from RC Astro the first time it needs "
    "them. Starbench downloads nothing and neither activates nor stores a licence; it asks the "
    "tool which model versions your licence covers. A run can take minutes without a graphics "
    "card and cannot be previewed. The history keeps the result instead of running the tool "
    "again for undo and redo, since another version or model can give a different result.";

/// The option of the newest model version the licence covers.
constexpr std::string_view newest_version = "newest";

/// The model versions of the product that its licence covers, newest first, as texts such as
/// "3.1"; nothing while the program was not probed since it last changed (or is not found).
std::optional<std::vector<std::string>> covered_versions(const std::string& product) {
    const auto fact = detail::probed_fact("rc_astro", "ml_versions:" + product);
    if (!fact) {
        return std::nullopt;
    }
    std::vector<std::string> versions;
    std::size_t start = 0;
    while (start < fact->size()) {
        const std::size_t end = std::min(fact->find(',', start), fact->size());
        versions.push_back(fact->substr(start, end - start));
        start = end + 1;
    }
    return versions;
}

/// The identifier of the option of a version: "ml_" and the version with '_' for the point,
/// such as "ml_3_1"; the same on every computer.
std::string version_identifier(const std::string& version) {
    std::string identifier = "ml_" + version;
    std::replace(identifier.begin(), identifier.end(), '.', '_');
    return identifier;
}

/// The version an identifier of that form names, such as "3.1" for "ml_3_1"; nothing for another
/// text.
std::optional<std::string> version_of(std::string_view identifier) {
    if (!identifier.starts_with("ml_")) {
        return std::nullopt;
    }
    identifier.remove_prefix(3);
    const auto digits = [](std::string_view text) {
        return !text.empty() && text.size() <= 3 && text.front() != '0' &&
               std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
    };
    const std::size_t separator = identifier.find('_');
    if (separator == identifier.npos) {
        return digits(identifier) ? std::optional<std::string>(identifier) : std::nullopt;
    }
    const std::string_view whole = identifier.substr(0, separator);
    const std::string_view tenth = identifier.substr(separator + 1);
    if (!digits(whole) || tenth.size() != 1 || tenth.front() < '1' || tenth.front() > '9') {
        return std::nullopt;
    }
    return std::string(whole) + "." + std::string(tenth);
}

/// Read a concrete version only. Zero selects the newest model and is never its version.
std::optional<std::string> reported_model(const detail::JsonValue& document) {
    const auto* field = document.member("mlVersion");
    const auto version = field ? field->number() : std::nullopt;
    if (!version || *version < 1 || *version >= 1000) {
        return std::nullopt;
    }
    return detail::argument_text(*version);
}

/// The versions as a list for a message: "ML 5, ML 4 and ML 2".
std::string version_list(const std::vector<std::string>& versions) {
    std::string text;
    for (std::size_t i = 0; i < versions.size(); ++i) {
        text += (i == 0 ? "" : i + 1 == versions.size() ? " and " : ", ") + ("ML " + versions[i]);
    }
    return text;
}

ParameterDeclaration model_version_parameter(const std::string& product,
                                             const std::string& product_name) {
    ChoiceParameter choice;
    choice.default_value = std::string(newest_version);
    // The covered versions once the program was probed; before, only the newest, and a version
    // stored earlier (a process icon, a step, a script) is kept for the program to judge.
    choice.current_options = [product, product_name] {
        const auto versions = covered_versions(product);
        std::vector<ChoiceOption> options;
        options.push_back(
            {.identifier = std::string(newest_version),
             .label = versions && !versions->empty() ? "Newest (ML " + versions->front() + ")"
                                                     : "Newest",
             .help = "The newest model version that the licence of " + product_name +
                     " covers, the one the RC-Astro command line runs unless told otherwise."});
        for (const std::string& version : versions.value_or(std::vector<std::string>{})) {
            options.push_back({.identifier = version_identifier(version),
                               .label = "ML " + version,
                               .help = "Model version " + version + " of " + product_name + "."});
        }
        return options;
    };
    choice.unlisted_option =
        [product, product_name](std::string_view identifier) -> std::optional<ChoiceOption> {
        const auto version = version_of(identifier);
        if (!version || covered_versions(product)) {
            return std::nullopt;
        }
        return ChoiceOption{.identifier = std::string(identifier),
                            .label = "ML " + *version,
                            .help = "Model version " + *version + " of " + product_name +
                                    ", if the licence covers it.",
                            .offer = OptionOffer::hidden};
    };
    choice.unavailable_help =
        "The licence of " + product_name +
        " on this computer does not cover that model version; choose the newest or one that "
        "it covers.";
    return {.identifier = "ml_version",
            .label = "Model version",
            .help = "Which version of the AI model of " + product_name +
                    " runs: the newest that its licence covers, or an earlier one, such as the "
                    "one an earlier result was made with. Test in the settings of External Tools "
                    "asks the RC-Astro command line for the versions; they are then listed here "
                    "until Starbench closes, and one that the licence does not cover is refused. "
                    "Without that answer the version is passed on as it is.",
            .kind = std::move(choice),
            .advanced = true};
}

ParameterDeclaration overlap_parameter() {
    return {.identifier = "overlap",
            .label = "Tile overlap",
            .help = "How much neighbouring tiles overlap, as a fraction of a tile. More overlap "
                    "can hide tile seams and takes longer.",
            .kind = RealParameter{.default_value = 0.2,
                                  .minimum = 0.0,
                                  .maximum = 0.5,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true};
}

ParameterDeclaration device_parameter() {
    return {.identifier = "tool_device",
            .label = "Device",
            .help = "Where the RC-Astro tool runs its AI model (its own choice of device, "
                    "independent of the device chosen in Starbench).",
            .kind = ChoiceParameter{.options = {{.identifier = "auto",
                                                 .label = "Automatic",
                                                 .help = "The first usable graphics card, else "
                                                         "the processor."},
                                                {.identifier = "gpu",
                                                 .label = "Graphics card",
                                                 .help = "A graphics card."},
                                                {.identifier = "cpu",
                                                 .label = "Processor",
                                                 .help = "The processor."}},
                                    .default_value = "auto"},
            .advanced = true};
}

/// The parameter in the group of that title.
ParameterDeclaration in_group(ParameterDeclaration parameter, std::string group) {
    parameter.group = std::move(group);
    return parameter;
}

/// The parameter used under the condition.
ParameterDeclaration used_when(ParameterDeclaration parameter, ParameterCondition condition) {
    parameter.used_when = std::move(condition);
    return parameter;
}

/// A test of a boolean parameter: on or off.
ParameterCondition is_on(std::string parameter, bool on = true) {
    return {.parameter = std::move(parameter), .when_on = on};
}

/// A strength from 0 to 1, by default 0.9 as in the RC-Astro command line.
ParameterDeclaration strength(std::string identifier, std::string label, std::string help) {
    return {.identifier = std::move(identifier),
            .label = std::move(label),
            .help = std::move(help),
            .kind = RealParameter{.default_value = 0.9,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2}};
}

ProcessDeclaration rc_astro_declaration(std::string identifier, std::string label,
                                        std::string summary, std::string description) {
    ProcessDeclaration declaration;
    declaration.identifier = std::move(identifier);
    declaration.label = std::move(label);
    declaration.summary = std::move(summary);
    declaration.description = std::move(description) + "\n\n" + std::string(common_description);
    declaration.external_tool = "rc_astro";
    declaration.keeps_size = true;
    // A reduced preview would mislead: another program judges the pixels.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    return declaration;
}

/// The common part of the RC-Astro bridges: the command line around the product's options, the
/// model version and the event stream.
class RcAstroBridge : public Bridge {
  protected:
    RcAstroBridge(ProcessDeclaration declaration, std::string product, std::string product_name)
        : Bridge(std::move(declaration)), product_(std::move(product)),
          product_name_(std::move(product_name)) {}

    /// The options of the product.
    virtual void add_options(const ParameterSet& parameters,
                             std::vector<std::string>& arguments) const = 0;

    /// Conditions of the product's options; see Process::check_combination. The default
    /// accepts every set.
    [[nodiscard]] virtual std::optional<std::string>
    check_options(const ParameterSet& /*parameters*/) const {
        return std::nullopt;
    }

    [[nodiscard]] const std::string& product_name() const { return product_name_; }

  private:
    std::optional<std::string> check_available() const final {
        if (auto problem = Bridge::check_available()) {
            return problem;
        }
        // Known only once the program was probed (the version check of the settings, or the
        // tools command); otherwise the run itself tells.
        if (detail::probed_fact("rc_astro", "license_valid:" + product_) == "false") {
            const auto message = detail::probed_fact("rc_astro", "license_message:" + product_);
            return product_name_ + " is not licensed on this computer" +
                   (message ? " (" + *message + ")" : std::string()) +
                   ". It is commercial software of RC Astro, not part of Starbench; buy or "
                   "activate its licence at rc-astro.com.";
        }
        return std::nullopt;
    }

    std::optional<std::string> check_combination(const ParameterSet& parameters) const final {
        // A version stored before the program was probed, which the licence turns out not to
        // cover; the program would refuse it.
        const auto version = version_of(parameters.choice("ml_version"));
        if (const auto covered = covered_versions(product_);
            version && covered &&
            std::find(covered->begin(), covered->end(), *version) == covered->end()) {
            return "ml_version: the licence of " + product_name_ +
                   " on this computer does not cover model version ML " + *version +
                   (covered->empty() ? std::string(".")
                                     : "; it covers " + version_list(*covered) + ".") +
                   " Choose the newest or a version it covers.";
        }
        return check_options(parameters);
    }

    detail::ExchangeInput input_form(const ParameterSet& /*parameters*/) const final {
        return {.limit_to_unit_range = true};
    }

    ToolRun prepare(const ParameterSet& parameters, const std::filesystem::path& input,
                    const ExchangeFolder& folder) const final {
        ToolRun run;
        run.arguments = {product_,
                         detail::path_argument(input),
                         "-o",
                         detail::path_argument(folder.file("result.fits")),
                         "--json",
                         "--device",
                         parameters.choice("tool_device")};
        const auto version = version_of(parameters.choice("ml_version"));
        if (version || product_ == "sxt") {
            run.arguments.insert(run.arguments.end(), {"--ml-version", version.value_or("0")});
        }
        add_options(parameters, run.arguments);
        return run;
    }

    void read_line(detail::OutputStream /*stream*/, std::string_view line,
                   ToolRunState& state) const final {
        const auto event = detail::parse_json(line);
        if (!event || event->object() == nullptr) {
            return;
        }
        const auto* kind = event->member("event");
        if (kind == nullptr || kind->string() == nullptr) {
            return;
        }
        const std::string& name = *kind->string();
        if (product_ == "sxt" && (name == "info" || name == "status")) {
            if (const auto version = reported_model(*event)) {
                state.message = product_name_ + " reported ML " + *version + " during processing.";
            }
        }
        if (name == "progress") {
            if (const auto* done = event->member("done"); done != nullptr && done->number()) {
                state.progress = *done->number() / 100.0;
            }
        } else if (name == "error") {
            if (const auto* message = event->member("message");
                message != nullptr && message->string() != nullptr) {
                state.error = message->string()->substr(0, 400);
            }
        } else if (name == "status") {
            const auto* phase = event->member("phase");
            const auto* output = event->member("output");
            if (phase != nullptr && phase->string() != nullptr && *phase->string() == "complete" &&
                output != nullptr && output->string() != nullptr) {
                const std::string& text = *output->string();
                state.written.emplace_back(std::u8string(text.begin(), text.end()));
            }
        }
    }

    /// Device: Automatic lets the tool choose, the other two say where.
    ExternalToolDevice tool_device(const ParameterSet& parameters) const final {
        const std::string& device = parameters.choice("tool_device");
        return device == "cpu"   ? ExternalToolDevice::processor
               : device == "gpu" ? ExternalToolDevice::graphics_card
                                 : ExternalToolDevice::tool_chooses;
    }

    std::string graphics_memory_advice(const ParameterSet& /*parameters*/) const final {
        return "Close other programs that use the graphics card and try again, or set Device "
               "(among the advanced parameters) to Processor, which is slower but uses the "
               "computer's memory.";
    }

    std::optional<std::string> exit_code_message(int exit_code) const final {
        if (exit_code == 77) {
            return product_name_ +
                   " is not licensed on this computer (the RC-Astro command line ended with "
                   "code 77). It is commercial software of RC Astro, not part of Starbench; buy "
                   "or activate its licence at rc-astro.com.";
        }
        return std::nullopt;
    }

    std::string product_;
    std::string product_name_;
};

/// With no input file the CLI describes the selected model and its flags. This also works
/// before a probe in Settings. Never infer the model from a cached list of available versions.
std::optional<detail::JsonValue> star_removal_schema(detail::SubprocessRequest& run,
                                                     const std::string& version) {
    detail::SubprocessRequest probe;
    probe.program = run.program;
    probe.working_directory = run.working_directory;
    probe.arguments = {"sxt", "--ml-version", version, "--json"};
    probe.cancel = run.cancel;
    probe.on_tick = run.on_tick;
    probe.time_limit = std::chrono::seconds(15);
    if (run.time_limit.count() > 0) {
        probe.time_limit = std::min(probe.time_limit, run.time_limit);
    }
    probe.line_limit = probe.kept_bytes;
    const auto result = detail::run_subprocess(probe);
    if (result.end == detail::SubprocessEnd::cancelled) {
        throw ProcessCancelled();
    }
    // Both calls share the user's time limit. A shorter probe timeout only skips discovery.
    if (run.time_limit.count() > 0) {
        const auto used = std::chrono::duration_cast<std::chrono::milliseconds>(result.run_time);
        run.time_limit = std::max(std::chrono::milliseconds(1), run.time_limit - used);
    }
    if (result.end != detail::SubprocessEnd::exited || result.exit_code != 0 ||
        result.dropped_lines != 0) {
        return std::nullopt;
    }
    std::string text;
    for (const auto& line : result.output_lines) {
        text += line + '\n';
    }
    auto schema = detail::parse_json(text);
    const auto* key = schema ? schema->member("key") : nullptr;
    if (key == nullptr || key->string() == nullptr || *key->string() != "sxt") {
        return std::nullopt;
    }
    return schema;
}

/// Prefer the current flag if both names are advertised or the schema is unavailable.
std::string difference_flag(const detail::JsonValue& schema) {
    bool legacy = false;
    const auto* parameters = schema.member("parameters");
    if (parameters == nullptr || parameters->array() == nullptr) {
        return "--difference";
    }
    for (const auto& parameter : *parameters->array()) {
        const auto* flag = parameter.member("flag");
        if (flag == nullptr || flag->string() == nullptr) {
            continue;
        }
        if (*flag->string() == "--difference") {
            return "--difference";
        }
        legacy = legacy || *flag->string() == "--stars";
    }
    return legacy ? "--stars" : "--difference";
}

class RcAstroStarRemoval final : public RcAstroBridge {
  public:
    RcAstroStarRemoval() : RcAstroBridge(make_declaration(), "sxt", "StarXTerminator") {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration = rc_astro_declaration(
            "rc_astro_star_removal", "Star Removal (StarXTerminator)",
            "Removes the stars, or keeps only them, with RC-Astro's StarXTerminator; it is a "
            "separate, commercial program that you install and license.",
            "StarXTerminator of RC Astro, a separate program that is not part of Starbench, "
            "removes the stars of the image with its AI model. It works on linear and "
            "stretched images. The result is the starless image, or the stars alone, which "
            "StarXTerminator writes as the image minus the starless image (stars, subtracted) "
            "or as a layer for screen blending, so that 1 - (1 - starless) (1 - stars) gives "
            "the image back (stars, unscreened).");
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
                                  .help = "The stars alone: image minus starless image."},
                                 {.identifier = "stars_unscreened",
                                  .label = "Stars, unscreened",
                                  .help = "The stars alone as a layer for screen blending with the "
                                          "starless image."}},
                     .default_value = "starless"}},
            model_version_parameter("sxt", "StarXTerminator"),
            overlap_parameter(),
            device_parameter(),
        };
        return declaration;
    }

    std::optional<std::string> part_taken_out(const ParameterSet& parameters) const override {
        return parameters.choice("result") == "starless" ? std::optional<std::string>("Stars")
                                                         : std::nullopt;
    }

    void add_options(const ParameterSet& parameters,
                     std::vector<std::string>& arguments) const override {
        arguments.insert(arguments.end(),
                         {"--overlap", detail::argument_text(parameters.real("overlap"))});
        arguments.insert(arguments.end(), {"--depth", "32F"});
    }

    void configure_request(const ParameterSet& parameters, detail::SubprocessRequest& request,
                           ToolRunState& state, const ExecutionContext& context) const override {
        const auto& result = parameters.choice("result");
        if (result == "starless" && !context.messages) {
            return;
        }
        const auto version = version_of(parameters.choice("ml_version")).value_or("0");
        const auto schema = star_removal_schema(request, version);
        if (result != "starless") {
            request.arguments.push_back(schema ? difference_flag(*schema) : "--difference");
        }
        if (result == "stars_unscreened") {
            request.arguments.emplace_back("--unscreen");
        }
        const auto model = schema ? reported_model(*schema) : std::nullopt;
        state.message = "Starbench requested " + product_name() + " --ml-version " + version +
                        (version == "0" ? " (newest)." : ".");
        if (model) {
            state.message += " The RC-Astro parameter report lists ML " + *model + ".";
        } else {
            state.message += " RC-Astro did not report the model version.";
        }
    }

    std::filesystem::path result_file(const ParameterSet& parameters, const ExchangeFolder& folder,
                                      const ToolRunState& state) const override {
        const std::filesystem::path starless = folder.file("result.fits");
        if (parameters.choice("result") == "starless") {
            return starless;
        }
        // The stars file is the one written besides the starless image; its name is the
        // program's choice and comes from its events.
        for (const std::filesystem::path& written : state.written) {
            if (written.filename() != starless.filename()) {
                const std::filesystem::path file =
                    written.is_absolute() ? written : folder.path() / written;
                if (file.parent_path() != folder.path()) {
                    throw ProcessError(product_name() + " reported a stars image outside its "
                                                        "temporary folder; Starbench does not "
                                                        "read it. The image is unchanged.");
                }
                return file;
            }
        }
        throw ProcessError(product_name() + " ended without reporting a stars image." +
                           (state.last_words.empty() ? "" : " " + state.last_words) +
                           " The image is unchanged.");
    }
};

class RcAstroNoiseReduction final : public RcAstroBridge {
  public:
    RcAstroNoiseReduction() : RcAstroBridge(make_declaration(), "nxt", "NoiseXTerminator") {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration = rc_astro_declaration(
            "rc_astro_noise_reduction", "Noise Reduction (NoiseXTerminator)",
            "Reduces noise with RC-Astro's NoiseXTerminator; it is a separate, commercial "
            "program that you install and license.",
            "NoiseXTerminator of RC Astro, a separate program that is not part of Starbench, "
            "reduces the noise of the image with its AI model. It works on linear and "
            "stretched images and does not stretch them. One strength serves the whole image; "
            "intensity/colour separation gives the noise of the intensity and that of the "
            "colour strengths of their own, frequency separation the fine and the coarse "
            "noise, and both together all four.");
        const std::string separate_colour = "intensity_colour_separation";
        const std::string separate_frequencies = "frequency_separation";
        // The strengths of each combination of the two separations; the rows of the others are
        // hidden.
        const auto combination = [&](bool colour, bool frequencies) {
            ParameterCondition condition = is_on(separate_colour, colour);
            condition.all = {is_on(separate_frequencies, frequencies)};
            condition.hide = true;
            return condition;
        };
        constexpr std::string_view alone = "; used with intensity/colour separation alone.";
        constexpr std::string_view frequencies_alone = "; used with frequency separation alone.";
        constexpr std::string_view both = "; used with intensity/colour and frequency separation.";
        constexpr std::string_view mono = " It does nothing on a mono image.";
        const std::string fine = "fine noise (small scales, below the frequency scale)";
        const std::string coarse = "coarse noise (large scales, above the frequency scale)";
        const auto in_denoise = [](ParameterDeclaration parameter, ParameterCondition condition) {
            return in_group(used_when(std::move(parameter), std::move(condition)),
                            "Noise reduction");
        };
        ParameterCondition scale_used = is_on(separate_frequencies);
        scale_used.hide = true;
        declaration.parameters = {
            {.identifier = separate_colour,
             .label = "Intensity/colour separation",
             .help = "Reduces the noise of the intensity and that of the colour with strengths "
                     "of their own. On a mono image only the intensity strengths count.",
             .kind = BooleanParameter{.default_value = false}},
            {.identifier = separate_frequencies,
             .label = "Frequency separation",
             .help = "Reduces the fine and the coarse noise with strengths of their own, "
                     "divided at the frequency scale.",
             .kind = BooleanParameter{.default_value = false}},
            in_denoise(strength("denoise", "Denoise",
                                "How strongly the noise is reduced, from 0 (not at all) to 1 "
                                "(fully); used without intensity/colour and frequency "
                                "separation."),
                       combination(false, false)),
            in_denoise(strength("denoise_intensity", "Denoise intensity",
                                "How strongly the noise of the intensity is reduced, from 0 to 1" +
                                    std::string(alone)),
                       combination(true, false)),
            in_denoise(strength("denoise_colour", "Denoise colour",
                                "How strongly the noise of the colour is reduced, from 0 to 1" +
                                    std::string(alone) + std::string(mono)),
                       combination(true, false)),
            in_denoise(strength("denoise_high", "Denoise high frequencies",
                                "How strongly the " + fine + " is reduced, from 0 to 1" +
                                    std::string(frequencies_alone)),
                       combination(false, true)),
            in_denoise(strength("denoise_low", "Denoise low frequencies",
                                "How strongly the " + coarse + " is reduced, from 0 to 1" +
                                    std::string(frequencies_alone)),
                       combination(false, true)),
            in_denoise(strength("denoise_intensity_high", "Intensity, high frequencies",
                                "How strongly the " + fine +
                                    " of the intensity is reduced, from 0 to 1" +
                                    std::string(both)),
                       combination(true, true)),
            in_denoise(strength("denoise_intensity_low", "Intensity, low frequencies",
                                "How strongly the " + coarse +
                                    " of the intensity is reduced, from 0 to 1" +
                                    std::string(both)),
                       combination(true, true)),
            in_denoise(strength("denoise_colour_high", "Colour, high frequencies",
                                "How strongly the " + fine +
                                    " of the colour is reduced, from 0 to 1" + std::string(both) +
                                    std::string(mono)),
                       combination(true, true)),
            in_denoise(strength("denoise_colour_low", "Colour, low frequencies",
                                "How strongly the " + coarse +
                                    " of the colour is reduced, from 0 to 1" + std::string(both) +
                                    std::string(mono)),
                       combination(true, true)),
            in_denoise({.identifier = "frequency_scale",
                        .label = "Frequency scale",
                        .help =
                            "Where fine noise ends and coarse noise begins, as a scale in pixels; "
                            "used with frequency separation.",
                        .kind = RealParameter{.default_value = 5.0,
                                              .minimum = 1.0,
                                              .maximum = 100.0,
                                              .step = 0.5,
                                              .scale = ControlScale::logarithmic,
                                              .unit = "px",
                                              .decimals = 1}},
                       scale_used),
            in_group({.identifier = "iterations",
                      .label = "Iterations",
                      .help = "How many times NoiseXTerminator denoises the image in a row; more "
                              "iterations remove more noise.",
                      .kind = IntegerParameter{.default_value = 2,
                                               .minimum = 1,
                                               .maximum = 5,
                                               .step = 1,
                                               .scale = ControlScale::linear,
                                               .unit = ""}},
                     "Noise reduction"),
            model_version_parameter("nxt", "NoiseXTerminator"),
            overlap_parameter(),
            device_parameter(),
        };
        return declaration;
    }

    void add_options(const ParameterSet& parameters,
                     std::vector<std::string>& arguments) const override {
        arguments.insert(arguments.end(),
                         {"--overlap", detail::argument_text(parameters.real("overlap"))});
        const auto give = [&](const char* flag, const char* parameter) {
            arguments.insert(arguments.end(),
                             {flag, detail::argument_text(parameters.real(parameter))});
        };
        // Only the strengths of the chosen combination: they tell the program which it is.
        const bool colour = parameters.boolean("intensity_colour_separation");
        const bool frequencies = parameters.boolean("frequency_separation");
        if (colour && frequencies) {
            give("--dihf", "denoise_intensity_high");
            give("--dilf", "denoise_intensity_low");
            give("--dchf", "denoise_colour_high");
            give("--dclf", "denoise_colour_low");
        } else if (colour) {
            give("--di", "denoise_intensity");
            give("--dc", "denoise_colour");
        } else if (frequencies) {
            give("--dhf", "denoise_high");
            give("--dlf", "denoise_low");
        } else {
            give("--dn", "denoise");
        }
        if (frequencies) {
            give("--fs", "frequency_scale");
        }
        arguments.insert(arguments.end(),
                         {"--it", std::to_string(parameters.integer("iterations"))});
    }

    std::filesystem::path result_file(const ParameterSet& /*parameters*/,
                                      const ExchangeFolder& folder,
                                      const ToolRunState& /*state*/) const override {
        return folder.file("result.fits");
    }
};

class RcAstroDeconvolution final : public RcAstroBridge {
  public:
    RcAstroDeconvolution() : RcAstroBridge(make_declaration(), "bxt", "BlurXTerminator") {}

  private:
    static ProcessDeclaration make_declaration() {
        ProcessDeclaration declaration = rc_astro_declaration(
            "rc_astro_deconvolution", "Deconvolution (BlurXTerminator)",
            "Sharpens stars and details with RC-Astro's BlurXTerminator; it is a separate, "
            "commercial program that you install and license.",
            "BlurXTerminator of RC Astro, a separate program that is not part of Starbench, "
            "corrects star shapes and sharpens stars and other details with its AI model. It "
            "expects a linear image, before any stretch. \"Correct only\" fixes star shapes "
            "(such as from tracking or optics) without sharpening; the sharpening parameters "
            "are then not used. Lunar/planetary mode is for images without stars, such as the "
            "Moon or a planet: it sharpens details only, with the PSF diameter given by hand, "
            "since there are no stars to measure the blur from. The RC-Astro command line "
            "documents no exception from the linear image for it.");
        const ParameterCondition sharpening = is_on("correct_only", false);
        // Sharpening with stars: neither Correct only nor lunar/planetary mode.
        ParameterCondition with_stars = sharpening;
        with_stars.all = {is_on("lunar_planetary", false)};
        // The diameter: given by hand in lunar/planetary mode, or with Automatic PSF off.
        ParameterCondition by_hand = is_on("lunar_planetary");
        by_hand.any = {is_on("automatic_psf", false)};
        ParameterCondition diameter = sharpening;
        diameter.all = {by_hand};
        const std::string model_group = "Model, tiles and device";
        declaration.parameters = {
            {.identifier = "correct_only",
             .label = "Correct only",
             .help = "Only corrects star shapes, without sharpening; the other parameters "
                     "except the model version, tile overlap and device are then not used.",
             .kind = BooleanParameter{.default_value = false}},
            used_when({.identifier = "lunar_planetary",
                       .label = "Lunar/planetary mode",
                       .help = "For images without stars, such as the Moon or a planet: "
                               "BlurXTerminator then sharpens details only, by the PSF diameter "
                               "that you give (the FWHM in pixels that stars would have with the "
                               "same telescope, camera and processing), and Sharpen stars, "
                               "Adjust star halos and Automatic PSF are not used. Not used with "
                               "Correct only.",
                       .kind = BooleanParameter{.default_value = false}},
                      sharpening),
            used_when({.identifier = "sharpen_stars",
                       .label = "Sharpen stars",
                       .help = "How much stars are sharpened (made smaller), from 0 to 0.7. Not "
                               "used with Correct only or in lunar/planetary mode.",
                       .kind = RealParameter{.default_value = 0.5,
                                             .minimum = 0.0,
                                             .maximum = 0.7,
                                             .step = 0.05,
                                             .scale = ControlScale::linear,
                                             .unit = "",
                                             .decimals = 2}},
                      with_stars),
            used_when({.identifier = "adjust_halos",
                       .label = "Adjust star halos",
                       .help = "Makes star halos smaller (below 0) or larger (above 0). Not used "
                               "with Correct only or in lunar/planetary mode.",
                       .kind = RealParameter{.default_value = 0.0,
                                             .minimum = -0.5,
                                             .maximum = 0.5,
                                             .step = 0.05,
                                             .scale = ControlScale::linear,
                                             .unit = "",
                                             .decimals = 2}},
                      with_stars),
            used_when({.identifier = "sharpen_nonstellar",
                       .label = "Sharpen details",
                       .help = "How much everything but the stars is sharpened, from 0 to 1. Not "
                               "used with Correct only.",
                       .kind = RealParameter{.default_value = 0.5,
                                             .minimum = 0.0,
                                             .maximum = 1.0,
                                             .step = 0.05,
                                             .scale = ControlScale::linear,
                                             .unit = "",
                                             .decimals = 2}},
                      sharpening),
            used_when({.identifier = "automatic_psf",
                       .label = "Automatic PSF",
                       .help = "Lets BlurXTerminator measure the blur of details from the stars "
                               "of the image; off uses the PSF diameter below. Not used with "
                               "Correct only or in lunar/planetary mode, which always takes the "
                               "diameter.",
                       .kind = BooleanParameter{.default_value = true},
                       .advanced = true,
                       .group = "PSF"},
                      with_stars),
            used_when({.identifier = "psf_diameter",
                       .label = "PSF diameter",
                       .help = "The blur of details as a diameter in pixels (the FWHM of the "
                               "stars), used when Automatic PSF is off and in lunar/planetary "
                               "mode. In that mode it is the FWHM that stars would have with the "
                               "same telescope, camera and processing, above 0; outside it, it "
                               "must be 0 while Automatic PSF is on.",
                       .kind = RealParameter{.default_value = 0.0,
                                             .minimum = 0.0,
                                             .maximum = 8.0,
                                             .step = 0.1,
                                             .scale = ControlScale::linear,
                                             .unit = "px",
                                             .decimals = 1},
                       .advanced = true,
                       .group = "PSF"},
                      diameter),
            in_group(model_version_parameter("bxt", "BlurXTerminator"), model_group),
            in_group(overlap_parameter(), model_group),
            in_group(device_parameter(), model_group),
        };
        return declaration;
    }

    std::optional<std::string> check_options(const ParameterSet& parameters) const override {
        if (parameters.boolean("correct_only")) {
            return std::nullopt;
        }
        const double diameter = parameters.real("psf_diameter");
        if (parameters.boolean("lunar_planetary")) {
            // The program accepts 0 there, but then hardly sharpens (the message says so).
            if (diameter == 0.0) {
                return "psf_diameter: in lunar/planetary mode there are no stars to measure the "
                       "blur from, and BlurXTerminator sharpens details by the PSF diameter you "
                       "give: the FWHM in pixels that stars would have with the same telescope, "
                       "camera and processing. With 0 it leaves them nearly as they are.";
            }
            return std::nullopt;
        }
        if (parameters.boolean("automatic_psf") && diameter != 0.0) {
            return "psf_diameter: BlurXTerminator takes a PSF diameter only with Automatic PSF "
                   "off or in lunar/planetary mode; set it to 0 or switch Automatic PSF off.";
        }
        return std::nullopt;
    }

    void add_options(const ParameterSet& parameters,
                     std::vector<std::string>& arguments) const override {
        arguments.insert(arguments.end(),
                         {"--overlap", detail::argument_text(parameters.real("overlap"))});
        if (parameters.boolean("correct_only")) {
            // The mode pins the sharpening parameters; their flags must not be given with it.
            arguments.emplace_back("--correct-only");
            return;
        }
        if (parameters.boolean("lunar_planetary")) {
            // The mode disables the parameters of stars; their flags are left out.
            arguments.insert(arguments.end(),
                             {"--lp", "--nsd",
                              detail::argument_text(parameters.real("psf_diameter")), "--sn",
                              detail::argument_text(parameters.real("sharpen_nonstellar"))});
            return;
        }
        arguments.insert(arguments.end(),
                         {"--ss", detail::argument_text(parameters.real("sharpen_stars")), "--ash",
                          detail::argument_text(parameters.real("adjust_halos")), "--sn",
                          detail::argument_text(parameters.real("sharpen_nonstellar"))});
        if (!parameters.boolean("automatic_psf")) {
            arguments.insert(
                arguments.end(),
                {"--ansp=false", "--nsd", detail::argument_text(parameters.real("psf_diameter"))});
        }
    }

    std::filesystem::path result_file(const ParameterSet& /*parameters*/,
                                      const ExchangeFolder& folder,
                                      const ToolRunState& /*state*/) const override {
        return folder.file("result.fits");
    }
};

} // namespace

namespace processes {

std::unique_ptr<Process> make_rc_astro_deconvolution() {
    return std::make_unique<RcAstroDeconvolution>();
}

std::unique_ptr<Process> make_rc_astro_noise_reduction() {
    return std::make_unique<RcAstroNoiseReduction>();
}

std::unique_ptr<Process> make_rc_astro_star_removal() {
    return std::make_unique<RcAstroStarRemoval>();
}

} // namespace processes

} // namespace starbench
