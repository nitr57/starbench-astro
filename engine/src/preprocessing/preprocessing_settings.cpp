// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/preprocessing_settings.h>

#include <starbench/frame_commands.h>
#include <starbench/frame_review_rules.h>

#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace starbench::preprocessing {

namespace {

struct ProcessName {
    ProcessId process;
    std::string_view identifier;
};

constexpr std::array<ProcessName, process_count> process_names{{
    {ProcessId::masters, "masters"},
    {ProcessId::calibration, "calibration"},
    {ProcessId::cosmetic_correction, "cosmetic_correction"},
    {ProcessId::debayer, "debayer"},
    {ProcessId::star_alignment, "star_alignment"},
    {ProcessId::frame_review, "frame_review"},
    {ProcessId::local_normalisation, "local_normalisation"},
    {ProcessId::integration, "integration"},
    {ProcessId::drizzle_integration, "drizzle_integration"},
    {ProcessId::combine_channels, "combine_channels"},
    {ProcessId::plate_solve, "plate_solve"},
}};

constexpr std::array<std::pair<ScopeKind, std::string_view>, 5> scope_names{{
    {ScopeKind::all, "all"},
    {ScopeKind::kind, "kind"},
    {ScopeKind::group, "group"},
    {ScopeKind::target, "target"},
    {ScopeKind::stack, "stack"},
}};

constexpr std::array<std::pair<Preset, std::string_view>, 3> preset_names{{
    {Preset::quick, "quick"},
    {Preset::balanced, "balanced"},
    {Preset::thorough, "thorough"},
}};

constexpr std::string_view format_of_run =
    "{1}: the setting {2} has no effect in Preprocessing; the file format of the run decides.";
constexpr std::string_view existing_of_run =
    "{1}: the setting {2} has no effect in Preprocessing; the run's choice for existing results "
    "decides.";
constexpr std::string_view failure_in_run =
    "{1}: the setting {2} has no effect in Preprocessing; a frame that fails never stops the "
    "others.";
constexpr std::string_view float_samples =
    "{1}: the setting {2} has no effect in Preprocessing; calibrated lights are always 32-bit "
    "floating point.";
constexpr std::string_view cosmetic_decides =
    "{1}: the setting {2} has no effect while Cosmetic Correction is on, whose settings decide.";

constexpr std::string_view format_effect =
    "no effect; the file format of the run decides (`--format`)";
constexpr std::string_view existing_effect =
    "no effect; the run's choice for existing results decides (`--existing`)";
constexpr std::string_view failure_effect = "no effect; a frame that fails never stops the others";

constexpr std::array<SettingInRun, 6> calibration_in_run{{
    {"file_format", format_effect, format_of_run},
    {"sample_format", "no effect; calibrated lights are always 32-bit floating point",
     float_samples},
    {"overwrite", existing_effect, existing_of_run},
    {"stop_on_error", failure_effect, failure_in_run},
    {"cosmetic_correction", "no effect while Cosmetic Correction is on, whose settings decide",
     cosmetic_decides, true},
    {"detect_defects", "no effect while Cosmetic Correction is on, whose settings decide",
     cosmetic_decides, true},
}};

constexpr std::array<SettingInRun, 4> debayer_in_run{{
    {"output",
     "the debayered lights are always colour images; `channels` and `both` say which stacks are "
     "written",
     ""},
    {"file_format", format_effect, format_of_run},
    {"overwrite", existing_effect, existing_of_run},
    {"stop_on_error", failure_effect, failure_in_run},
}};

/// The rules of Frame Review a run starts with: FWHM above 1.5 times the median, stars below half
/// the median.
std::string default_rules() {
    review::Rule sharpness;
    sharpness.measure = review::Measure::fwhm;
    sharpness.side = review::Side::above;
    sharpness.kind = review::LimitKind::factor;
    sharpness.amount = 1.5;
    review::Rule stars;
    stars.measure = review::Measure::stars;
    stars.side = review::Side::below;
    stars.kind = review::LimitKind::factor;
    stars.amount = 0.5;
    return review::rules_text({sharpness, stars});
}

ProcessDeclaration make_frame_review_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "frame_review";
    declaration.label = "Frame Review";
    declaration.summary = "Leaves out of each stack the registered lights that rules on their "
                          "measures reject.";
    const std::string group = "Rules";
    TextParameter formula;
    formula.maximum_length = 512;
    formula.examples = {"stars / max(fwhm, 0.1)", "psf_signal * (1 - eccentricity)"};
    declaration.parameters.push_back(ParameterDeclaration{
        "weight_formula", "Weight formula",
        "Leave blank for the usual weight. Rules on weight use this formula relative to the "
        "largest value in the stack. Use fwhm, stars (detected candidates), eccentricity, "
        "background, noise, "
        "exposure (seconds), psf_signal and snr (from the header).",
        std::move(formula), false, std::nullopt, group});
    TextParameter rules;
    rules.default_value = default_rules();
    rules.maximum_length = 4000;
    declaration.parameters.push_back(ParameterDeclaration{
        "rules", "Rules",
        "The rules, each as measure, above or below, value, factor, sigmas or worst, the amount, "
        "and on or off (\"fwhm above factor 1.5 on\"), separated by semicolons. A light is left "
        "out where any rule that is on rejects it. The measure stars counts detected candidates. "
        "When a resumed stack lacks candidate counts for any light, stars counts fitted stars "
        "throughout that stack.",
        std::move(rules), false, std::nullopt, group});
    declaration.parameters.push_back(ParameterDeclaration{
        "per_filter", "Per filter",
        "Takes the median and the spread of a measure over the lights of each filter; off, over "
        "all lights of the stack.",
        BooleanParameter{true}, false, std::nullopt, group});
    declaration.parameters.push_back(ParameterDeclaration{
        "least_lights", "Fewest lights",
        "A stack of fewer lights keeps all of them: the median and the spread of so few say "
        "little.",
        IntegerParameter{3, 1, 1000, 1, ControlScale::linear, ""}, false, std::nullopt, group});
    declaration.parameters.push_back(ParameterDeclaration{
        "review", "Review before integrating",
        "Stops a run of the Preprocessing window once every target is registered and measured, "
        "before local normalisation and integration, so that the lights of each stack can be "
        "looked through in Frame Review and left out by hand; Continue then goes on. The "
        "command line, Python and assistants do not stop: they integrate the lights the rules "
        "keep.",
        BooleanParameter{false}, false, std::nullopt, "Review"});
    return declaration;
}

/// The rejections that Automatic by count chooses.
constexpr std::array<std::string_view, 3> automatic_choices{
    "percentile_clipping", "robust_sigma_clipping", "winsorised_sigma_clipping"};

/// Adds "automatic" to a condition on the rejection that holds for a method Automatic by count
/// may choose, and to the conditions within it.
void add_automatic(ParameterCondition& condition) {
    if (condition.parameter == "rejection") {
        const bool chosen = std::any_of(
            condition.options.begin(), condition.options.end(), [](const std::string& option) {
                return std::find(automatic_choices.begin(), automatic_choices.end(), option) !=
                       automatic_choices.end();
            });
        if (chosen) {
            condition.options.emplace_back("automatic");
        }
    }
    for (ParameterCondition& each : condition.all) {
        add_automatic(each);
    }
    for (ParameterCondition& each : condition.any) {
        add_automatic(each);
    }
}

ProcessDeclaration make_run_integration_declaration() {
    ProcessDeclaration declaration = integration_declaration();
    declaration.parameters.push_back(ParameterDeclaration{
        "weights_csv", "Save weights as CSV",
        "Write the weights per light and channel beside the stack, including the inclusion flag.",
        BooleanParameter{false}, false, std::nullopt, "Weights"});
    declaration.parameters.push_back(ParameterDeclaration{
        "weighted_copies", "Save weighted copies",
        "Save a copy of each included registered light with its channel weights under weighted. "
        "Allow room for a second set of lights.",
        BooleanParameter{false}, false, std::nullopt, "Weights"});
    for (ParameterDeclaration& parameter : declaration.parameters) {
        if (parameter.identifier == "rejection") {
            auto& choice = std::get<ChoiceParameter>(parameter.kind);
            choice.options.insert(
                choice.options.begin(),
                ChoiceOption{"automatic", "Automatic by count",
                             "chosen by the number of lights of the stack: none for 1 or 2, "
                             "percentile clipping for 3 to 5, robust sigma clipping for 6 to 9, "
                             "winsorised sigma clipping from 10."});
            choice.default_value = "automatic";
        }
        if (parameter.used_when) {
            add_automatic(*parameter.used_when);
        }
    }
    return declaration;
}

ProcessDeclaration make_combine_channels_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "combine_channels";
    declaration.label = "Combine Channels";
    declaration.summary = "Combines the stacks of a target's filters into colour images.";
    const std::string group = "Colour Images";
    std::vector<ChoiceOption> palettes{
        ChoiceOption{"automatic", "Automatic",
                     "red, green and blue where the target has those stacks, with the lightness "
                     "of a luminance stack as a second image; S II, H-alpha and O III to red, "
                     "green and blue where it has those, else H-alpha to red and O III to green "
                     "and blue."}};
    for (const ChannelPreset& preset : channel_presets()) {
        palettes.push_back(
            ChoiceOption{std::string(preset.identifier), std::string(preset.label), {}});
    }
    declaration.parameters.push_back(ParameterDeclaration{
        "palette", "Palette", "Which stacks make the red, green and blue of a colour image.",
        ChoiceParameter{std::move(palettes), "automatic"}, false, std::nullopt, group});
    declaration.parameters.push_back(ParameterDeclaration{
        "lightness", "Luminance as lightness",
        "A stack of a luminance filter gives an image of red, green and blue its lightness, as a "
        "second image beside it (LRGB).",
        BooleanParameter{true}, false, std::nullopt, group});
    TextParameter filters;
    filters.maximum_length = 2000;
    filters.examples = {"Rot=R; Gruen=G; Blau=B; Klar=L"};
    declaration.parameters.push_back(ParameterDeclaration{
        "filters", "Filter names",
        "Names of filters that are not recognised, each with the filter it stands for (R, G, B, "
        "L, Ha, OIII, SII), as name=filter, separated by semicolons. R, Red, L, Lum, Ha, OIII, "
        "SII and the like are recognised without it.",
        std::move(filters), true, std::nullopt, group});
    return declaration;
}

/// The name of a filter as the settings compare it: lower case, without spaces.
std::string filter_key(std::string_view name) {
    std::string key;
    for (const char c : name) {
        if (c == ' ' || c == '\t') {
            continue;
        }
        key += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return key;
}

std::string_view trimmed(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

/// Sets a value of the preset; the identifiers are the declarations' own.
void put(Settings& settings, ProcessId process, std::string_view parameter,
         std::string_view value) {
    settings.of(process).all.set_from_text(parameter, value);
}

} // namespace

std::array<ProcessId, process_count> all_process_ids() noexcept {
    std::array<ProcessId, process_count> ids{};
    for (std::size_t i = 0; i < process_count; ++i) {
        ids[i] = process_names[i].process;
    }
    return ids;
}

std::string_view process_identifier(ProcessId process) noexcept {
    for (const ProcessName& name : process_names) {
        if (name.process == process) {
            return name.identifier;
        }
    }
    return {};
}

std::optional<ProcessId> process_from_identifier(std::string_view identifier) {
    for (const ProcessName& name : process_names) {
        if (name.identifier == identifier) {
            return name.process;
        }
    }
    return std::nullopt;
}

std::span<const SettingInRun> settings_in_run(ProcessId process) noexcept {
    switch (process) {
    case ProcessId::calibration:
        return calibration_in_run;
    case ProcessId::debayer:
        return debayer_in_run;
    default:
        return {};
    }
}

const ProcessDeclaration& frame_review_declaration() {
    static const ProcessDeclaration declaration = make_frame_review_declaration();
    return declaration;
}

const ProcessDeclaration& combine_channels_declaration() {
    static const ProcessDeclaration declaration = make_combine_channels_declaration();
    return declaration;
}

const ProcessDeclaration& run_integration_declaration() {
    static const ProcessDeclaration declaration = make_run_integration_declaration();
    return declaration;
}

IntegrationRejection automatic_integration_rejection(std::size_t lights) noexcept {
    if (lights < 3) {
        return IntegrationRejection::none;
    }
    if (lights < 6) {
        return IntegrationRejection::percentile_clipping;
    }
    if (lights < 10) {
        return IntegrationRejection::robust_sigma_clipping;
    }
    return IntegrationRejection::winsorised_sigma_clipping;
}

ColourImageSettings colour_image_settings(const ParameterSet& parameters) {
    ColourImageSettings settings;
    const std::string& palette = parameters.choice("palette");
    settings.palette = palette == "automatic" ? std::string() : palette;
    settings.lightness = parameters.boolean("lightness");
    const std::string& text = parameters.text("filters");
    for (std::size_t start = 0; start <= text.size();) {
        const std::size_t end = std::min(text.find(';', start), text.size());
        const std::string_view entry = trimmed(std::string_view(text).substr(start, end - start));
        start = end + 1;
        if (entry.empty()) {
            continue;
        }
        const std::size_t equals = entry.find('=');
        const std::string_view name = equals == std::string_view::npos
                                          ? std::string_view()
                                          : trimmed(entry.substr(0, equals));
        const std::optional<ChannelFilter> filter =
            equals == std::string_view::npos ? std::nullopt
                                             : recognise_channel_filter(entry.substr(equals + 1));
        if (name.empty() || !filter) {
            throw ParameterError("filters", "\"" + std::string(entry) +
                                                "\" is not a filter name with the filter it "
                                                "stands for, such as Rot=R");
        }
        settings.filters[filter_key(name)] = *filter;
    }
    return settings;
}

ChannelFilter colour_filter_of(const ColourImageSettings& settings, std::string_view filter) {
    if (const auto given = settings.filters.find(filter_key(filter));
        given != settings.filters.end()) {
        return given->second;
    }
    return recognise_channel_filter(filter).value_or(ChannelFilter::other);
}

const ProcessDeclaration& process_declaration(ProcessId process) {
    switch (process) {
    case ProcessId::masters:
        return masters_declaration();
    case ProcessId::calibration:
        return calibration_declaration();
    case ProcessId::cosmetic_correction:
        return cosmetic_correction_declaration();
    case ProcessId::debayer:
        return debayer_declaration();
    case ProcessId::star_alignment:
        return star_alignment_declaration();
    case ProcessId::frame_review:
        return frame_review_declaration();
    case ProcessId::local_normalisation:
        return local_normalisation_declaration();
    case ProcessId::integration:
        return run_integration_declaration();
    case ProcessId::drizzle_integration:
        return drizzle_integration_declaration();
    case ProcessId::combine_channels:
        return combine_channels_declaration();
    case ProcessId::plate_solve:
        return plate_solve_declaration();
    }
    throw std::logic_error("unknown process");
}

std::string_view scope_kind_identifier(ScopeKind kind) noexcept {
    for (const auto& [each, name] : scope_names) {
        if (each == kind) {
            return name;
        }
    }
    return {};
}

std::optional<ScopeKind> scope_kind_from_identifier(std::string_view identifier) {
    for (const auto& [each, name] : scope_names) {
        if (name == identifier) {
            return each;
        }
    }
    return std::nullopt;
}

std::vector<ScopeKind> scope_kinds_of(ProcessId process) {
    switch (process) {
    case ProcessId::masters:
        return {ScopeKind::kind, ScopeKind::group};
    case ProcessId::calibration:
    case ProcessId::cosmetic_correction:
    case ProcessId::debayer:
        return {ScopeKind::group};
    case ProcessId::star_alignment:
    case ProcessId::combine_channels:
    case ProcessId::plate_solve:
        return {ScopeKind::target};
    case ProcessId::frame_review:
    case ProcessId::local_normalisation:
    case ProcessId::integration:
    case ProcessId::drizzle_integration:
        return {ScopeKind::stack};
    }
    return {};
}

ProcessSettings::ProcessSettings(ProcessId id) : process(id), all(process_declaration(id)) {}

OwnSettings& ProcessSettings::own_settings(const Scope& scope) {
    for (OwnSettings& each : own) {
        if (each.scope == scope) {
            return each;
        }
    }
    own.push_back(OwnSettings{scope, std::nullopt, {}});
    return own.back();
}

const OwnSettings* ProcessSettings::find_own(const Scope& scope) const {
    for (const OwnSettings& each : own) {
        if (each.scope == scope) {
            return &each;
        }
    }
    return nullptr;
}

bool operator==(const ProcessSettings& a, const ProcessSettings& b) {
    return a.process == b.process && a.on == b.on && a.all == b.all && a.own == b.own;
}

ParameterSet effective(const ProcessSettings& settings, const std::vector<Scope>& scopes) {
    ParameterSet result = settings.all;
    for (const Scope& scope : scopes) {
        if (const OwnSettings* own = settings.find_own(scope)) {
            for (const auto& [parameter, value] : own->values) {
                result.set_from_text(parameter, value);
            }
        }
    }
    return result;
}

bool effective_on(const ProcessSettings& settings, const std::vector<Scope>& scopes) {
    bool on = settings.on;
    for (const Scope& scope : scopes) {
        if (const OwnSettings* own = settings.find_own(scope); own != nullptr && own->on) {
            on = *own->on;
        }
    }
    return on;
}

std::string_view preset_identifier(Preset preset) noexcept {
    for (const auto& [each, name] : preset_names) {
        if (each == preset) {
            return name;
        }
    }
    return {};
}

std::optional<Preset> preset_from_identifier(std::string_view identifier) {
    for (const auto& [each, name] : preset_names) {
        if (name == identifier) {
            return each;
        }
    }
    return std::nullopt;
}

Settings::Settings() {
    for (const ProcessId process : all_process_ids()) {
        processes.emplace_back(process);
    }
    apply_preset(*this, Preset::balanced);
}

ProcessSettings& Settings::of(ProcessId process) {
    return processes.at(static_cast<std::size_t>(process));
}

const ProcessSettings& Settings::of(ProcessId process) const {
    return processes.at(static_cast<std::size_t>(process));
}

Settings preset_settings(Preset preset) {
    Settings settings;
    apply_preset(settings, preset);
    return settings;
}

void apply_preset(Settings& settings, Preset preset) {
    for (ProcessSettings& process : settings.processes) {
        process.all = ParameterSet(process_declaration(process.process));
        process.on = true;
    }
    settings.preset = preset;
    const bool quick = preset == Preset::quick;
    const bool thorough = preset == Preset::thorough;
    // Calibration: the dark fitted where it does not fit its lights, the pedestal chosen per
    // light. The cosmetic correction is the process of its own below.
    put(settings, ProcessId::masters, "large_scale_flats", thorough ? "true" : "false");
    put(settings, ProcessId::calibration, "dark_optimisation", "automatic");
    put(settings, ProcessId::calibration, "output_pedestal_mode", "automatic");
    put(settings, ProcessId::calibration, "cosmetic_correction", "false");
    put(settings, ProcessId::calibration, "detect_defects", "false");
    put(settings, ProcessId::cosmetic_correction, "detect", quick ? "false" : "true");
    put(settings, ProcessId::cosmetic_correction, "series", quick ? "false" : "true");
    put(settings, ProcessId::debayer, "method", quick ? "bilinear" : "rcd");
    put(settings, ProcessId::debayer, "output", "colour");
    put(settings, ProcessId::star_alignment, "model", quick ? "affine" : "projective");
    put(settings, ProcessId::star_alignment, "distortion", thorough ? "true" : "false");
    put(settings, ProcessId::star_alignment, "output", "images_and_record");
    put(settings, ProcessId::integration, "weights", "psf_signal");
    put(settings, ProcessId::integration, "rejection", "automatic");
    put(settings, ProcessId::integration, "large_scale", thorough ? "high" : "none");
    put(settings, ProcessId::integration, "rejection_maps", thorough ? "true" : "false");
    put(settings, ProcessId::integration, "crop_to_common_area", "false");
    settings.of(ProcessId::local_normalisation).on = !quick;
    settings.of(ProcessId::drizzle_integration).on = false;
    settings.of(ProcessId::combine_channels).on = false;
    settings.of(ProcessId::plate_solve).on = false;
}

std::vector<std::pair<ProcessId, std::string>> preset_differences(const Settings& settings,
                                                                  Preset preset) {
    const Settings reference = preset_settings(preset);
    std::vector<std::pair<ProcessId, std::string>> differences;
    for (const ProcessSettings& process : settings.processes) {
        const ProcessSettings& wanted = reference.of(process.process);
        if (process.on != wanted.on) {
            differences.emplace_back(process.process, "on");
        }
        for (const ParameterDeclaration& parameter : process.all.declaration().parameters) {
            if (process.all.value(parameter.identifier) != wanted.all.value(parameter.identifier)) {
                differences.emplace_back(process.process, parameter.identifier);
            }
        }
    }
    return differences;
}

} // namespace starbench::preprocessing
