// SPDX-License-Identifier: GPL-3.0-or-later

// Imported curves kept with the parameters of a process (processes/kept_curves.h).

#include "processes/kept_curves.h"

#include "processes/camera_description.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail {

namespace {

constexpr std::string_view block_start = "# kept for:";
constexpr std::array<std::string_view, 3> channel_names{"red", "green", "blue"};

std::string_view trimmed(std::string_view text) {
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && blank(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && blank(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

/// Whether the text has the form of a curve's identifier: 1 to 64 characters of a-z, 0-9, '_',
/// '-' and '.' (CurveInfo).
bool identifier_form(std::string_view text) {
    if (text.empty() || text.size() > 64) {
        return false;
    }
    return std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

/// The words of a block's first line after "# kept for:".
std::vector<std::string_view> words_of(std::string_view text) {
    std::vector<std::string_view> words;
    text = trimmed(text);
    while (!text.empty()) {
        const std::size_t space = text.find_first_of(" \t");
        words.push_back(text.substr(0, space));
        if (space == std::string_view::npos) {
            break;
        }
        text = trimmed(text.substr(space));
    }
    return words;
}

std::string block_header(const KeptCurve& kept) {
    std::string line = std::string(block_start) + " " + kept.parameter + " " + kept.value;
    if (kept.channel) {
        line += " " + std::string(channel_names.at(*kept.channel));
    }
    return line + "\n";
}

bool same_place(const KeptCurve& kept, std::string_view parameter,
                std::optional<std::size_t> channel) {
    return kept.parameter == parameter && kept.channel == channel;
}

/// The text of the header keyword; nothing for a keyword the header lacks or that holds no text.
std::optional<std::string> keyword_text(const ImageMetadata& header, std::string_view keyword) {
    for (const HeaderKeyword& entry : header.keywords) {
        if (entry.name == keyword) {
            if (const auto* text = std::get_if<std::string>(&entry.value)) {
                return *text;
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

constexpr const char* not_imported_help =
    "This curve is not among the curves now. Settings that keep it (an adjustment layer or a "
    "step made with it) still use their copy of it; otherwise import it again or choose "
    "another.";

} // namespace

ParameterDeclaration kept_curves_parameter() {
    return ParameterDeclaration{
        .identifier = kept_curves_identifier,
        .label = "Kept curves",
        .help = "The imported curves these settings use, as they were when a step or an "
                "adjustment layer was made with them, so that it gives the same result whatever "
                "the folder of imported curves comes to hold. The program fills it in; empty, the "
                "curves are read from the folder.",
        .kind = TextParameter{.default_value = "",
                              .maximum_length = kept_curves_maximum_length,
                              .examples = {},
                              .settled = true},
        .advanced = true};
}

ChoiceParameter keepable_curve_choice(CurveList list, std::string default_value,
                                      std::optional<ChoiceOption> first) {
    ChoiceParameter choice = curve_choice(list, std::move(default_value), std::move(first));
    choice.unlisted_option = [](std::string_view identifier) -> std::optional<ChoiceOption> {
        // A curve available now is listed where its kind fits, and refused where it does not.
        if (!identifier_form(identifier) || find_curve(identifier)) {
            return std::nullopt;
        }
        return ChoiceOption{.identifier = std::string(identifier),
                            .label = std::string(identifier) + " (not among the curves now)",
                            .help = not_imported_help,
                            .offer = OptionOffer::hidden};
    };
    return choice;
}

ChoiceParameter keepable_colour_sensor_choice() {
    ChoiceParameter choice = colour_sensor_choice();
    choice.unlisted_option = [](std::string_view identifier) -> std::optional<ChoiceOption> {
        if (!identifier_form(identifier) || find_colour_sensor(identifier)) {
            return std::nullopt;
        }
        return ChoiceOption{.identifier = std::string(identifier),
                            .label = std::string(identifier) + " (not among the curves now)",
                            .help = not_imported_help,
                            .offer = OptionOffer::hidden};
    };
    return choice;
}

bool shipped_curve(std::string_view identifier) {
    const auto named = [&](const Curve& curve) { return curve.identifier() == identifier; };
    const auto& curves = collection_curves();
    return std::any_of(builtin_curves().begin(), builtin_curves().end(), named) ||
           std::any_of(curves.begin(), curves.end(), named);
}

std::vector<KeptCurve> read_kept_curves(std::string_view text) {
    std::vector<KeptCurve> curves;
    // The blocks: each from its line "# kept for: ..." to the next.
    struct Block {
        std::string_view header;
        std::size_t begin = 0;
        std::size_t end = 0;
    };
    std::vector<Block> blocks;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        end = end == std::string_view::npos ? text.size() : end + 1;
        const std::string_view line = trimmed(text.substr(start, end - start));
        if (line.starts_with(block_start)) {
            blocks.push_back(Block{.header = line.substr(block_start.size()), .begin = end});
        } else if (blocks.empty() && !line.empty()) {
            throw CurveError("the kept curves start with a line other than '# kept for: ...'");
        }
        if (!blocks.empty()) {
            blocks.back().end = end;
        }
        start = end;
    }
    for (const Block& block : blocks) {
        const std::string_view header = block.header;
        const std::string_view body = text.substr(block.begin, block.end - block.begin);
        const std::vector<std::string_view> words = words_of(header);
        if (words.size() < 2 || words.size() > 3) {
            throw CurveError("'# kept for:" + std::string(header) +
                             "' does not name a parameter and its value");
        }
        KeptCurve kept{.parameter = std::string(words[0]),
                       .value = std::string(words[1]),
                       .channel = std::nullopt,
                       .curve = {}};
        if (words.size() == 3) {
            const auto* found = std::find(channel_names.begin(), channel_names.end(), words[2]);
            if (found == channel_names.end()) {
                throw CurveError("'# kept for:" + std::string(header) +
                                 "' names a channel other than red, green and blue");
            }
            kept.channel = static_cast<std::size_t>(found - channel_names.begin());
        }
        kept.curve = read_stored_curve(body, "the kept curve of " + kept.parameter);
        curves.push_back(std::move(kept));
    }
    return curves;
}

std::string kept_curves_text(std::vector<KeptCurve> curves, const ProcessDeclaration& declaration) {
    const auto rank = [&](const KeptCurve& kept) {
        std::size_t index = declaration.parameters.size();
        for (std::size_t i = 0; i < declaration.parameters.size(); ++i) {
            if (declaration.parameters[i].identifier == kept.parameter) {
                index = i;
                break;
            }
        }
        return std::tuple{index, kept.parameter, kept.channel.value_or(0)};
    };
    std::stable_sort(curves.begin(), curves.end(),
                     [&](const KeptCurve& a, const KeptCurve& b) { return rank(a) < rank(b); });
    std::string text;
    for (std::size_t i = 0; i < curves.size(); ++i) {
        if (i > 0 && same_place(curves[i - 1], curves[i].parameter, curves[i].channel)) {
            continue;
        }
        text += block_header(curves[i]) + curve_text(curves[i].curve);
    }
    return text;
}

std::vector<KeptCurve> kept_curves_of(const ParameterSet& parameters) {
    try {
        return read_kept_curves(parameters.text(kept_curves_identifier));
    } catch (const CurveError& error) {
        throw ParameterError(kept_curves_identifier, error.what());
    }
}

CurveLookup::CurveLookup(const ParameterSet& parameters, const ImageMetadata* header)
    : parameters_(parameters), header_(header), kept_(kept_curves_of(parameters)) {}

const KeptCurve* CurveLookup::kept(std::string_view parameter,
                                   std::optional<std::size_t> channel) const {
    const std::string& value = parameters_.choice(parameter);
    for (const KeptCurve& curve : kept_) {
        if (same_place(curve, parameter, channel) && curve.value == value) {
            return &curve;
        }
    }
    return nullptr;
}

const KeptCurve* CurveLookup::kept_for_header(std::string_view keyword, std::string_view text,
                                              CurveKind kind) const {
    const std::string parameter = std::string(header_curve_prefix) + std::string(keyword);
    for (const KeptCurve& curve : kept_) {
        if (same_place(curve, parameter, std::nullopt) && curve.value == text &&
            curve.curve.kind() == kind) {
            return &curve;
        }
    }
    return nullptr;
}

bool CurveLookup::still_named(const KeptCurve& kept_curve) const {
    const std::string_view parameter = kept_curve.parameter;
    if (parameter.starts_with(header_curve_prefix)) {
        if (header_ == nullptr) {
            return false;
        }
        const auto text = keyword_text(*header_, parameter.substr(header_curve_prefix.size()));
        return text && *text == kept_curve.value;
    }
    return parameters_.declaration().find_parameter(parameter) != nullptr &&
           parameters_.choice(parameter) == kept_curve.value;
}

void CurveLookup::note(std::string_view parameter, std::optional<std::size_t> channel,
                       const Curve& curve) {
    note_value(parameter, channel, parameters_.choice(parameter), curve);
}

void CurveLookup::note_value(std::string_view parameter, std::optional<std::size_t> channel,
                             std::string_view value, const Curve& curve) {
    for (const KeptCurve& given : given_) {
        if (same_place(given, parameter, channel)) {
            return;
        }
    }
    given_.push_back(KeptCurve{.parameter = std::string(parameter),
                               .value = std::string(value),
                               .channel = channel,
                               .curve = curve});
}

Curve CurveLookup::curve(std::string_view parameter, CurveKind kind) {
    if (const KeptCurve* kept_curve = kept(parameter, std::nullopt);
        kept_curve != nullptr && kept_curve->curve.kind() == kind) {
        note(parameter, std::nullopt, kept_curve->curve);
        return kept_curve->curve;
    }
    Curve chosen = chosen_curve(parameters_, parameter, kind);
    if (!shipped_curve(chosen.identifier())) {
        note(parameter, std::nullopt, chosen);
    }
    return chosen;
}

std::optional<Curve> CurveLookup::optional_filter(std::string_view parameter) {
    if (parameters_.choice(parameter) == no_filter) {
        return std::nullopt;
    }
    return curve(parameter, CurveKind::filter);
}

std::array<Curve, 3> CurveLookup::colour_sensor(std::string_view parameter) {
    std::array<const KeptCurve*, 3> kept_channels{};
    for (std::size_t c = 0; c < 3; ++c) {
        kept_channels[c] = kept(parameter, c);
    }
    if (std::all_of(kept_channels.begin(), kept_channels.end(),
                    [](const KeptCurve* kept_curve) { return kept_curve != nullptr; })) {
        std::array<Curve, 3> curves;
        for (std::size_t c = 0; c < 3; ++c) {
            note(parameter, c, kept_channels[c]->curve);
            curves[c] = kept_channels[c]->curve;
        }
        return curves;
    }
    std::array<Curve, 3> curves = chosen_colour_sensor(parameters_, parameter);
    if (std::any_of(curves.begin(), curves.end(),
                    [](const Curve& curve) { return !shipped_curve(curve.identifier()); })) {
        for (std::size_t c = 0; c < 3; ++c) {
            note(parameter, c, curves[c]);
        }
    }
    return curves;
}

std::optional<Curve> CurveLookup::header_curve_if_any(std::string_view keyword,
                                                      std::string_view text, CurveKind kind) {
    const std::string parameter = std::string(header_curve_prefix) + std::string(keyword);
    if (const KeptCurve* kept_curve = kept_for_header(keyword, text, kind)) {
        note_value(parameter, std::nullopt, text, kept_curve->curve);
        return kept_curve->curve;
    }
    std::optional<Curve> curve;
    try {
        curve = curve_of_text(text, kind);
    } catch (const ProcessError&) {
        return std::nullopt;
    }
    // An imported curve by its identifier; a narrowband line the text describes is no file.
    if (find_curve(text) && !shipped_curve(text)) {
        note_value(parameter, std::nullopt, text, *curve);
    }
    return curve;
}

Curve CurveLookup::header_curve(std::string_view keyword, std::string_view text, CurveKind kind) {
    if (std::optional<Curve> curve = header_curve_if_any(keyword, text, kind)) {
        return std::move(*curve);
    }
    // Said as curve_of_text says it.
    return curve_of_text(text, kind);
}

ParameterSet CurveLookup::settled() const {
    std::vector<KeptCurve> curves = given_;
    // The kept curves of choices that still have their values, and of keywords the header still
    // names so, used now or not.
    for (const KeptCurve& kept_curve : kept_) {
        const bool given = std::any_of(curves.begin(), curves.end(), [&](const KeptCurve& curve) {
            return same_place(curve, kept_curve.parameter, kept_curve.channel);
        });
        if (!given && still_named(kept_curve)) {
            curves.push_back(kept_curve);
        }
    }
    std::string text = kept_curves_text(std::move(curves), parameters_.declaration());
    if (text.size() > kept_curves_maximum_length) {
        throw ProcessError("The imported curves of these settings take " +
                           std::to_string(text.size() / 1000) + " kB as text, more than the " +
                           std::to_string(kept_curves_maximum_length / 1000) +
                           " kB a step or an adjustment layer can keep with its settings: "
                           "import the curves with fewer points.");
    }
    ParameterSet settled = parameters_;
    settled.set(kept_curves_identifier, std::move(text));
    return settled;
}

namespace {

/// The first of the parameters whose value names neither a curve available now nor one that
/// keeps says is kept (for the parameter and, for a colour sensor, the channel).
template <typename Keeps>
std::optional<std::string>
first_missing_curve(const ParameterSet& parameters, std::span<const std::string_view> curves,
                    std::span<const std::string_view> sensors, const Keeps& keeps) {
    for (const std::string_view parameter : curves) {
        const std::string& value = parameters.choice(parameter);
        if (value == no_filter || keeps(parameter, std::nullopt) || find_curve(value)) {
            continue;
        }
        return "The curve '" + value + "' of " + std::string(parameter) + " is not available. " +
               missing_curve_help;
    }
    for (const std::string_view parameter : sensors) {
        const std::string& value = parameters.choice(parameter);
        if ((keeps(parameter, 0) && keeps(parameter, 1) && keeps(parameter, 2)) ||
            find_colour_sensor(value)) {
            continue;
        }
        return "The colour sensor '" + value + "' of " + std::string(parameter) +
               " is not available. " + colour_sensor_choice().unavailable_help;
    }
    return std::nullopt;
}

} // namespace

std::optional<std::string> missing_curve(const ParameterSet& parameters,
                                         std::span<const std::string_view> curves,
                                         std::span<const std::string_view> sensors) {
    std::vector<KeptCurve> kept;
    try {
        kept = kept_curves_of(parameters);
    } catch (const ParameterError& error) {
        return std::string(error.what());
    }
    return first_missing_curve(
        parameters, curves, sensors,
        [&](std::string_view parameter, std::optional<std::size_t> channel) {
            const std::string& value = parameters.choice(parameter);
            return std::any_of(kept.begin(), kept.end(), [&](const KeptCurve& curve) {
                return same_place(curve, parameter, channel) && curve.value == value;
            });
        });
}

std::optional<std::string> unavailable_curve(const ParameterSet& parameters,
                                             std::span<const std::string_view> curves,
                                             std::span<const std::string_view> sensors) {
    return first_missing_curve(parameters, curves, sensors,
                               [](std::string_view, std::optional<std::size_t>) { return false; });
}

} // namespace starbench::detail
