// SPDX-License-Identifier: GPL-3.0-or-later

#include "declaration_blocks.h"

#include <starbench/process.h>

#include <algorithm>
#include <cstddef>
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

std::string with_unit(std::string text, const std::string& unit) {
    return unit.empty() ? text : text + " " + cell_text(unit);
}

/// "real number from 0.3 to 50 px" and the like.
std::string type_text(const ParameterKind& kind) {
    return std::visit(
        [](const auto& details) -> std::string {
            using Kind = std::decay_t<decltype(details)>;
            if constexpr (std::is_same_v<Kind, BooleanParameter>) {
                return "`true` or `false`";
            } else if constexpr (std::is_same_v<Kind, ChoiceParameter>) {
                if (details.current_options) {
                    return "one of the choices the program finds when it runs; they depend on "
                           "what is installed";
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
                    text += " that the program writes, not the user";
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

/// The help of the parameter and, on lines of their own, the options of a fixed list.
std::string meaning_text(const ParameterDeclaration& parameter) {
    std::string text = cell_text(parameter.help);
    const auto* choice = std::get_if<ChoiceParameter>(&parameter.kind);
    if (choice == nullptr || choice->current_options) {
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

struct ConditionPart {
    std::string text;
    /// Whether the text joins several tests, so that it needs brackets inside another one.
    bool joined = false;
};

std::string bracketed(const ConditionPart& part) {
    return part.joined ? "(" + part.text + ")" : part.text;
}

ConditionPart condition_part(const ParameterCondition& condition) {
    ConditionPart part{cell_code(condition.parameter) + " is ", false};
    if (condition.options.empty()) {
        part.text += condition.when_on ? "`true`" : "`false`";
    }
    for (std::size_t i = 0; i < condition.options.size(); ++i) {
        part.text += (i == 0                                 ? ""
                      : i + 1 == condition.options.size() ? " or "
                                                            : ", ") +
                     cell_code(condition.options[i]);
    }
    for (const auto& [conditions, word] :
         {std::pair(&condition.any, ", or "), std::pair(&condition.all, ", and ")}) {
        for (std::size_t i = 0; i < conditions->size(); ++i) {
            part.text = (i == 0 ? bracketed(part) : part.text) + word +
                        bracketed(condition_part((*conditions)[i]));
            part.joined = i + 1 == conditions->size();
        }
    }
    return part;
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

std::string condition_text(const ParameterCondition& condition) {
    return condition_part(condition).text;
}

std::string parameters_block(const ProcessDeclaration& declaration) {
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
    std::string text = line("Parameter", "Identifier", "Section", "Type and values", "Default",
                            "Used when", "Meaning");
    text += "|";
    for (std::size_t i = 0; i < 5U + (sections ? 1U : 0U) + (conditions ? 1U : 0U); ++i) {
        text += "---|";
    }
    text += "\n";
    for (const ParameterDeclaration& parameter : declaration.parameters) {
        text += line(cell_text(parameter.label), cell_code(parameter.identifier),
                     section_text(parameter), type_text(parameter.kind), default_text(parameter),
                     parameter.used_when ? condition_text(*parameter.used_when) : "",
                     meaning_text(parameter));
    }
    return text;
}

std::string gpu_block(const ProcessDeclaration& declaration) {
    std::string text;
    if (!declaration.gpu) {
        text = declaration.fast_gpu
                   ? "The reference result is computed on the CPU only.\n"
                   : "The process runs on the CPU only.\n";
    } else if (declaration.gpu->tolerance == 0.0) {
        text = "On a GPU device the result equals the CPU result bit for bit; every NaN counts "
               "as equal to every other NaN.\n";
    } else {
        text = "On a GPU device every finite sample of the result differs from the CPU result by "
               "at most " +
               value_text(declaration.gpu->tolerance) +
               ". NaN and infinities stand at the same samples in both.\n";
    }
    if (declaration.fast_gpu) {
        const FastGpuImplementation& fast = *declaration.fast_gpu;
        text += "\nThere is a fast variant for a GPU device, in 32-bit floating point. For input "
                "samples from 0 to 1, every finite sample of its result differs from the CPU "
                "result by at most " +
                value_text(fast.tolerance);
        text += fast.outlier_fraction > 0.0
                    ? ", except near values that lie within rounding of a threshold and may be "
                      "decided the other way; the tests allow this for a fraction of " +
                          value_text(fast.outlier_fraction) + " of the samples of their images."
                    : ".";
        text += " Input samples outside that range may give larger differences, in proportion to "
                "their size.";
        text += fast.may_be_kept
                    ? " The program may use it for the steps it keeps as well as for previews.\n"
                    : " The program uses it for previews, not for the steps it keeps.\n";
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
