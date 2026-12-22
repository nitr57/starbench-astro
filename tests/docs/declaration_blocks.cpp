// SPDX-License-Identifier: GPL-3.0-or-later

#include "declaration_blocks.h"

#include <starbench/process.h>

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::docs {

namespace {

bool is_word(char c) {
    // Bytes of UTF-8 beyond ASCII count as letters.
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           static_cast<unsigned char>(c) >= 0x80;
}

std::string value_text(const ParameterValue& value) { return parameter_value_text(value); }

/// "a, b or c".
std::string list_text(const std::vector<std::string>& items) {
    std::string text;
    for (std::size_t i = 0; i < items.size(); ++i) {
        text += (i == 0 ? "" : i + 1 == items.size() ? " or " : ", ") + items[i];
    }
    return text;
}

std::string with_unit(std::string text, const std::string& unit) {
    return unit.empty() ? text : text + " " + cell_text(unit);
}

/// The command that lists the parameters of the declaration with the options there are now.
std::string listing_command(const ProcessDeclaration& declaration, PageOf page) {
    return cell_code((page == PageOf::frame_command ? "starbench-cli preprocess --parameters "
                                                    : "starbench-cli describe ") +
                     declaration.identifier);
}

/// "real number from 0.3 to 50 px" and the like.
std::string type_text(const ParameterKind& kind, const std::string& listing) {
    return std::visit(
        [&](const auto& details) -> std::string {
            using Kind = std::decay_t<decltype(details)>;
            if constexpr (std::is_same_v<Kind, BooleanParameter>) {
                return "`true` or `false`";
            } else if constexpr (std::is_same_v<Kind, ChoiceParameter>) {
                if (details.current_options) {
                    return "one of a list that the program puts together when it runs; " + listing +
                           " prints it";
                }
                std::string text = "one of";
                for (const ChoiceOption& option : details.options) {
                    if (option_offered(option)) {
                        text += (text == "one of" ? " " : ", ") + cell_code(option.identifier);
                    }
                }
                return text;
            } else if constexpr (std::is_same_v<Kind, PointListParameter>) {
                return std::to_string(details.minimum_count) + " to " +
                       std::to_string(details.maximum_count) + " points `x,y`, x from " +
                       value_text(details.x_minimum) + " to " + value_text(details.x_maximum) +
                       " and increasing, y from " + value_text(details.y_minimum) + " to " +
                       value_text(details.y_maximum);
            } else if constexpr (std::is_same_v<Kind, TextParameter>) {
                std::string text = "text of at most " + std::to_string(details.maximum_length) +
                                   " bytes";
                if (details.names_images) {
                    text += ": the names of images, one per line";
                } else if (details.names_image) {
                    text += ": the name of an image";
                    text += details.image_optional ? ", or empty for none" : "";
                } else if (details.holds_matrix) {
                    text += ": a matrix, one row per line, its numbers separated by spaces";
                } else if (details.settled) {
                    text += " that the program fills in; the window has no field for it";
                }
                return text;
            } else if constexpr (std::is_same_v<Kind, IntegerParameter>) {
                return with_unit("whole number from " + value_text(details.minimum) + " to " +
                                     value_text(details.maximum),
                                 details.unit);
            } else {
                static_assert(std::is_same_v<Kind, RealParameter>);
                const std::string to = " to " + value_text(details.maximum);
                return with_unit(details.minimum_positive > 0.0
                                     ? "0, or a real number from " +
                                           value_text(details.minimum_positive) + to
                                     : "real number from " + value_text(details.minimum) + to,
                                 details.unit);
            }
        },
        kind);
}

std::string default_text(const ParameterDeclaration& parameter) {
    const std::string value = value_text(parameter.default_value());
    if (value.empty()) {
        return "empty";
    }
    std::string text = cell_code(value);
    std::visit(
        [&](const auto& details) {
            if constexpr (requires { details.unit; }) {
                text = with_unit(std::move(text), details.unit);
            }
        },
        parameter.kind);
    return text;
}

/// " Examples: `a`; `b`." for a text whose examples are of one line each. The others, such as
/// matrices, would make the row longer than a table can show; `starbench-cli describe` has them.
std::string examples_text(const TextParameter& details) {
    std::string text;
    for (const std::string& example : details.examples) {
        if (example.find('\n') != std::string::npos) {
            return "";
        }
        text += (text.empty() ? "" : "; ") + cell_code(example);
    }
    return text.empty() ? "" : "<br>Examples: " + text;
}

/// The options that other parameters stand for while the choice is not given
/// (ChoiceParameter::implied_by), as far as the declaration has those parameters.
std::string implied_text(const ProcessDeclaration& declaration, const ChoiceParameter& choice) {
    std::string text;
    for (const ImpliedOption& implied : choice.implied_by) {
        std::vector<std::string> by;
        for (const std::string& identifier : implied.by) {
            if (declaration.find_parameter(identifier) != nullptr) {
                by.push_back(cell_code(identifier));
            }
        }
        if (!by.empty()) {
            text += " Set to " + cell_code(implied.option) + " by giving " + list_text(by) +
                    ", unless given.";
        }
    }
    return text;
}

/// The help of the parameter, what other parameters make of it and, on lines of their own, the
/// options of a fixed list or the examples of a text.
std::string meaning_text(const ProcessDeclaration& declaration,
                         const ParameterDeclaration& parameter) {
    std::string text = cell_text(parameter.help);
    if (const auto* details = std::get_if<TextParameter>(&parameter.kind)) {
        return text + examples_text(*details);
    }
    const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind);
    if (choice == nullptr) {
        return text;
    }
    text += implied_text(declaration, *choice);
    if (choice->current_options) {
        return text;
    }
    for (const ChoiceOption& option : choice->options) {
        if (!option_offered(option)) {
            continue;
        }
        const std::string label =
            option.group.empty() ? option.label : option.group + ": " + option.label;
        text += "<br>" + cell_code(option.identifier) + " (" + cell_text(label) + ")";
        text += option.help.empty() ? "" : ": " + cell_text(option.help);
        std::string sets;
        for (const auto& [identifier, value] : option.also_sets) {
            sets += (sets.empty() ? "" : ", ") + cell_code(identifier) + " to " +
                    (value_text(value).empty() ? "empty" : cell_code(value_text(value)));
        }
        text += sets.empty() ? "" : " Sets " + sets + " unless given.";
    }
    return text;
}

/// The section of the window that holds the parameter (ParameterDeclaration::group, advanced).
std::string section_text(const ParameterDeclaration& parameter) {
    if (parameter.group.empty()) {
        return parameter.advanced ? "Fine tuning" : "";
    }
    return cell_text(parameter.group);
}

std::string row(const std::vector<std::string>& cells) {
    std::string text = "|";
    for (const std::string& cell : cells) {
        text += cell.empty() ? " |" : " " + cell + " |";
    }
    return text + "\n";
}

/// When a parameter is used, as tests of other parameters joined by "and" and "or".
struct Usage {
    enum class Kind { test, all, any };
    Kind kind = Kind::all; ///< all without parts: always
    std::string parameter = {};
    std::vector<std::string> values = {};
    std::vector<Usage> parts = {};

    [[nodiscard]] bool always() const { return kind == Kind::all && parts.empty(); }
    bool operator==(const Usage&) const = default;
};

/// The parts of a usage joined by kind; a usage of another kind is its only part.
std::vector<Usage> parts_of(const Usage& usage, Usage::Kind kind) {
    return usage.kind == kind ? usage.parts : std::vector<Usage>{usage};
}

/// The parts joined by kind (all or any), without a join around a single part or within one of
/// its own kind.
Usage joined(Usage::Kind kind, const std::vector<Usage>& parts) {
    Usage usage{.kind = kind};
    for (const Usage& part : parts) {
        for (const Usage& each : parts_of(part, kind)) {
            if (std::find(usage.parts.begin(), usage.parts.end(), each) == usage.parts.end()) {
                usage.parts.push_back(each);
            }
        }
    }
    return usage.parts.size() == 1 ? Usage(usage.parts.front()) : usage;
}

/// The condition with those of the parameters it names, as met_at_depth and used_at_depth in
/// engine/src/process/parameter_set.cpp follow them: a test counts only while the parameter it
/// asks for is used itself.
Usage whole_condition(const ProcessDeclaration& declaration, const ParameterCondition& condition,
                      std::size_t depth) {
    if (depth > declaration.parameters.size()) {
        return {};
    }
    const ParameterDeclaration* governing = declaration.find_parameter(condition.parameter);
    if (governing == nullptr) {
        throw std::invalid_argument(declaration.identifier + ": a condition names " +
                                    condition.parameter + ", which is no parameter");
    }
    Usage usage{.kind = Usage::Kind::test,
                .parameter = condition.parameter,
                .values = condition.options};
    if (governing->type() == ParameterType::boolean) {
        usage.values = {condition.when_on ? "true" : "false"};
    }
    if (governing->used_when) {
        usage = joined(Usage::Kind::all,
                       {usage, whole_condition(declaration, *governing->used_when, depth + 1)});
    }
    for (const auto& [conditions, kind] : {std::pair(&condition.any, Usage::Kind::any),
                                           std::pair(&condition.all, Usage::Kind::all)}) {
        std::vector<Usage> parts{usage};
        for (const ParameterCondition& each : *conditions) {
            parts.push_back(whole_condition(declaration, each, depth + 1));
        }
        usage = joined(kind, parts);
    }
    return usage;
}

/// Whether the test holds wherever the known one does.
bool follows(const Usage& test, const Usage& known) {
    return test.kind == Usage::Kind::test && known.kind == Usage::Kind::test &&
           test.parameter == known.parameter &&
           std::all_of(known.values.begin(), known.values.end(), [&](const std::string& value) {
               return std::find(test.values.begin(), test.values.end(), value) !=
                      test.values.end();
           });
}

/// The usage without what is said twice: tests that follow from the known ones or from others
/// beside them, the opposite of a switch that an "or" asks for in another part, and what every
/// part of an "or" repeats, which moves in front of it.
Usage simplified(const Usage& usage, const std::vector<Usage>& known) {
    if (usage.kind == Usage::Kind::test) {
        const bool said = std::any_of(known.begin(), known.end(),
                                      [&](const Usage& each) { return follows(usage, each); });
        return said ? Usage{} : usage;
    }
    if (usage.kind == Usage::Kind::all) {
        std::vector<Usage> parts = usage.parts;
        for (std::size_t i = 0; i < parts.size();) {
            std::vector<Usage> others = known;
            for (std::size_t k = 0; k < parts.size(); ++k) {
                if (k != i) {
                    others.push_back(parts[k]);
                }
            }
            const Usage part = simplified(parts[i], others);
            if (part == parts[i]) {
                ++i;
                continue;
            }
            // What is left may make others superfluous: start again.
            const std::vector<Usage> rest = parts_of(part, Usage::Kind::all);
            const auto place = parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(i));
            parts.insert(place, rest.begin(), rest.end());
            i = 0;
        }
        return joined(Usage::Kind::all, parts);
    }
    std::vector<Usage> parts;
    for (std::size_t i = 0; i < usage.parts.size(); ++i) {
        // A part matters only where the others do not hold.
        std::vector<Usage> others = known;
        for (std::size_t k = 0; k < usage.parts.size(); ++k) {
            const Usage& other = usage.parts[k];
            if (k != i && other.values == std::vector<std::string>{"true"}) {
                others.push_back({Usage::Kind::test, other.parameter, {"false"}});
            } else if (k != i && other.values == std::vector<std::string>{"false"}) {
                others.push_back({Usage::Kind::test, other.parameter, {"true"}});
            }
        }
        parts.push_back(simplified(usage.parts[i], others));
    }
    const Usage any = joined(Usage::Kind::any, parts);
    if (any.kind != Usage::Kind::any) {
        return any;
    }
    std::vector<Usage> common;
    for (const Usage& each : parts_of(any.parts.front(), Usage::Kind::all)) {
        if (std::all_of(any.parts.begin(), any.parts.end(), [&](const Usage& part) {
                const std::vector<Usage> tests = parts_of(part, Usage::Kind::all);
                return std::find(tests.begin(), tests.end(), each) != tests.end();
            })) {
            common.push_back(each);
        }
    }
    std::vector<Usage> rests;
    for (const Usage& part : any.parts) {
        std::vector<Usage> rest = parts_of(part, Usage::Kind::all);
        std::erase_if(rest, [&](const Usage& each) {
            return std::find(common.begin(), common.end(), each) != common.end();
        });
        rests.push_back(joined(Usage::Kind::all, rest));
    }
    if (std::none_of(rests.begin(), rests.end(),
                     [](const Usage& rest) { return rest.always(); })) {
        common.push_back(joined(Usage::Kind::any, rests));
    }
    return joined(Usage::Kind::all, common);
}

std::string usage_text(const Usage& usage) {
    if (usage.kind == Usage::Kind::test) {
        std::vector<std::string> values;
        for (const std::string& value : usage.values) {
            values.push_back(cell_code(value));
        }
        return cell_code(usage.parameter) + " is " + list_text(values);
    }
    std::string text;
    for (const Usage& part : usage.parts) {
        text += text.empty() ? "" : usage.kind == Usage::Kind::all ? ", and " : ", or ";
        text += part.kind == Usage::Kind::test ? usage_text(part) : "(" + usage_text(part) + ")";
    }
    return text;
}

} // namespace

std::string cell_text(std::string_view text) {
    std::string cell;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const bool inside_word =
            i > 0 && i + 1 < text.size() && is_word(text[i - 1]) && is_word(text[i + 1]);
        switch (c) {
        case '\r':
            break;
        case '\n':
            cell += "<br>";
            break;
        case '&':
            cell += "&amp;";
            break;
        case '<':
            cell += "&lt;";
            break;
        case '>':
            cell += "&gt;";
            break;
        case '_':
            cell += inside_word ? "_" : "\\_";
            break;
        case '\\':
        case '|':
        case '*':
        case '`':
        case '[':
        case ']':
        case '$':
        case '~':
            cell += '\\';
            cell += c;
            break;
        default:
            cell += c;
        }
    }
    return cell;
}

std::string cell_code(std::string_view value) {
    std::string cell;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t end = std::min(value.find('\n', start), value.size());
        const std::string_view line = value.substr(start, end - start);
        cell += start == 0 ? "" : "<br>";
        if (!line.empty()) {
            const bool ticks = line.find('`') != std::string_view::npos;
            cell += ticks ? "`` " : "`";
            for (const char c : line) {
                // A table splits its cells before it looks for code.
                cell += c == '|' ? "\\|" : std::string(1, c);
            }
            cell += ticks ? " ``" : "`";
        }
        start = end + 1;
    }
    return cell;
}

std::string used_when_text(const ProcessDeclaration& declaration,
                           const ParameterDeclaration& parameter) {
    return parameter.used_when
               ? usage_text(simplified(whole_condition(declaration, *parameter.used_when, 0), {}))
               : "";
}

std::string parameters_block(const ProcessDeclaration& declaration, PageOf page) {
    if (declaration.parameters.empty()) {
        return "This process has no parameters.\n";
    }
    const auto any = [&](auto test) {
        return std::any_of(declaration.parameters.begin(), declaration.parameters.end(), test);
    };
    const bool sections =
        any([](const ParameterDeclaration& p) { return !section_text(p).empty(); });
    const bool conditions =
        any([](const ParameterDeclaration& p) { return p.used_when.has_value(); });
    const auto line = [&](std::string parameter, std::string identifier, std::string section,
                          std::string type, std::string value, std::string used,
                          std::string meaning) {
        std::vector<std::string> cells{std::move(parameter), std::move(identifier)};
        if (sections) {
            cells.push_back(std::move(section));
        }
        cells.push_back(std::move(type));
        cells.push_back(std::move(value));
        if (conditions) {
            cells.push_back(std::move(used));
        }
        cells.push_back(std::move(meaning));
        return row(cells);
    };
    std::string text;
    if (page == PageOf::frame_command) {
        text += "`starbench-cli preprocess --set " + declaration.identifier +
                ".<identifier>=<value>` takes these identifiers and values. The defaults are "
                "those of the settings themselves: a window, the presets of Preprocessing and the "
                "command of its own on the command line can start from others, and that command "
                "can name its options differently.\n\n";
    }
    text += line("Parameter", "Identifier", "Section", "Type and values", "Default",
                 "Used when", "Meaning");
    text += "|";
    for (std::size_t i = 0; i < 5U + (sections ? 1U : 0U) + (conditions ? 1U : 0U); ++i) {
        text += "---|";
    }
    text += "\n";
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        text += line(cell_text(parameter.label), cell_code(parameter.identifier),
                     section_text(parameter),
                     type_text(parameter.kind, listing_command(declaration, page)),
                     default_text(parameter), used_when_text(declaration, parameter),
                     meaning_text(declaration, parameter));
    }
    return text;
}

std::string gpu_block(const ProcessDeclaration& declaration) {
    std::string text;
    if (!declaration.gpu) {
        text = declaration.fast_gpu
                   ? "The reference result is computed on the CPU only.\n"
                   : "The process runs on the CPU only.\n";
    } else {
        text = "The process has a reference path for a GPU device. Its result ";
        text += declaration.gpu->tolerance == 0.0
                    ? "equals the CPU result bit for bit; every NaN counts as equal to every "
                      "other NaN.\n"
                    : "differs from the CPU result by at most " +
                          value_text(declaration.gpu->tolerance) +
                          " in every finite sample. NaN and infinities stand at the same samples "
                          "in both.\n";
    }
    if (declaration.fast_gpu) {
        const FastGpuImplementation& fast = *declaration.fast_gpu;
        text += "\nThe process has a fast variant for a GPU device, which computes in 32-bit "
                "floating point. For input samples from 0 to 1, its result differs from the CPU "
                "result by at most " +
                value_text(fast.tolerance) + " in every finite sample";
        text += fast.outlier_fraction > 0.0
                    ? ", except near values that lie within rounding of a threshold and may be "
                      "decided the other way; the tests allow this for a fraction of " +
                          value_text(fast.outlier_fraction) + " of the samples of their images."
                    : ".";
        text += " Input samples outside that range may give larger differences, in proportion to "
                "their size. NaN and infinities stand at the same samples in both.\n";
    }
    return text;
}

std::string preprocessing_block(std::span<const preprocessing::SettingInRun> settings) {
    std::string text =
        "Preprocessing takes these settings otherwise. Where one has no effect and is "
        "not at its default,\nthe check of the run warns.\n\n"
        "| Identifier | In Preprocessing |\n|---|---|\n";
    for (const preprocessing::SettingInRun& setting : settings) {
        text += "| " + cell_code(setting.parameter) + " | " + std::string(setting.effect) + " |\n";
    }
    return text;
}

std::string begin_marker(std::string_view block, std::string_view identifier) {
    return "<!-- BEGIN GENERATED " + std::string(block) + " " + std::string(identifier) + " -->";
}

std::string end_marker(std::string_view block, std::string_view identifier) {
    return "<!-- END GENERATED " + std::string(block) + " " + std::string(identifier) + " -->";
}

std::optional<std::string> with_block(std::string_view page, std::string_view block,
                                      std::string_view identifier, std::string_view text) {
    const auto place = [&](const std::string& marker) -> std::optional<std::size_t> {
        const std::string line = "\n" + marker + "\n";
        const std::size_t found = page.find(line);
        if (found == std::string_view::npos ||
            page.find(marker, found + line.size() - 1) != std::string_view::npos ||
            page.find(marker) != found + 1) {
            return std::nullopt;
        }
        return found + 1;
    };
    const std::string begin = begin_marker(block, identifier);
    const std::optional<std::size_t> first = place(begin);
    const std::optional<std::size_t> last = place(end_marker(block, identifier));
    if (!first || !last || *last < *first) {
        return std::nullopt;
    }
    return std::string(page.substr(0, *first + begin.size() + 1)) + "\n" + std::string(text) +
           "\n" + std::string(page.substr(*last));
}

} // namespace starbench::docs
