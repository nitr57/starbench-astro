// SPDX-License-Identifier: GPL-3.0-or-later

// Reading the block of a script: the inline script metadata of PEP 723
// (https://packaging.python.org/en/latest/specifications/inline-script-metadata/) and the table
// [tool.starbench] in it, into a process declaration (see starbench/scripts.h).

#include "scripts/script_internal.h"
#include "scripts/toml_subset.h"
#include "text/number_text.h"

#include <starbench/scripts.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace starbench {

namespace {

using detail::shortest_real_text;
using detail::TomlTable;
using detail::TomlValue;

/// A problem at a line of the file.
[[noreturn]] void refuse(std::string_view file_name, std::size_t line, const std::string& problem) {
    throw ScriptError(std::string(file_name) + (line > 0 ? ", line " + std::to_string(line) : "") +
                      ": " + problem);
}

bool snake_case(std::string_view text) {
    if (text.empty() || text.front() < 'a' || text.front() > 'z' || text.back() == '_') {
        return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!allowed || (c == '_' && i > 0 && text[i - 1] == '_')) {
            return false;
        }
    }
    return true;
}

/// The block's text with the comment markers taken off, and the line of the file where its first
/// line is; nothing if there is no block.
struct Block {
    std::string toml;
    std::size_t first_line = 0;
};

std::optional<Block> find_block(std::string_view text, std::string_view file_name) {
    std::optional<Block> found;
    std::size_t line_number = 0;
    std::size_t position = 0;
    bool inside = false;
    Block block;
    // The lines of the text; a line feed at its end begins no further line.
    while (position < text.size()) {
        const std::size_t end = std::min(text.find('\n', position), text.size());
        std::string_view line = text.substr(position, end - position);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        ++line_number;
        if (!inside) {
            if (line == "# /// script") {
                if (found) {
                    refuse(file_name, line_number,
                           "a second block \"# /// script\"; a script has one");
                }
                inside = true;
                block = Block{{}, line_number + 1};
            }
        } else if (line == "# ///") {
            inside = false;
            found = block;
        } else if (line == "#") {
            block.toml += '\n';
        } else if (line.size() >= 2 && line[0] == '#' && line[1] == ' ') {
            block.toml += line.substr(2);
            block.toml += '\n';
        } else {
            refuse(file_name, line_number,
                   "the block \"# /// script\" ends without \"# ///\": each of its lines begins "
                   "with \"# \"");
        }
        position = end + 1;
    }
    if (inside) {
        refuse(file_name, block.first_line - 1, "the block \"# /// script\" has no end \"# ///\"");
    }
    return found;
}

/// Whether the script imports Siril's Python module.
bool imports_sirilpy(std::string_view text) {
    std::size_t position = 0;
    while (position < text.size()) {
        const std::size_t end = std::min(text.find('\n', position), text.size());
        std::string_view line = text.substr(position, end - position);
        const std::size_t start = line.find_first_not_of(" \t");
        if (start != line.npos) {
            line.remove_prefix(start);
            const auto starts = [&](std::string_view prefix) {
                return line.substr(0, prefix.size()) == prefix &&
                       (line.size() == prefix.size() || line[prefix.size()] == ' ' ||
                        line[prefix.size()] == '.' || line[prefix.size()] == ',' ||
                        line[prefix.size()] == '\r');
            };
            if (starts("import sirilpy") || starts("from sirilpy")) {
                return true;
            }
        }
        position = end + 1;
    }
    return false;
}

/// Reads the members of one table of the block, with the line numbers of the file.
class TableReader {
  public:
    TableReader(const TomlTable& table, std::string_view file_name, std::size_t offset,
                std::string where)
        : table_(table), file_name_(file_name), offset_(offset), where_(std::move(where)) {}

    [[noreturn]] void refuse_at(const TomlValue* value, const std::string& problem) const {
        refuse(file_name_, value != nullptr ? value->line + offset_ : 0, where_ + problem);
    }

    const TomlValue* member(std::string_view key) const { return detail::toml_member(table_, key); }

    std::optional<std::string> text(std::string_view key, std::size_t most_bytes) const {
        const TomlValue* value = member(key);
        if (value == nullptr) {
            return std::nullopt;
        }
        const std::string* text = value->string();
        if (text == nullptr) {
            refuse_at(value, std::string(key) + " must be a text in quotes, not " +
                                 detail::toml_kind_name(*value));
        }
        if (text->size() > most_bytes) {
            refuse_at(value, std::string(key) + " is longer than " + std::to_string(most_bytes) +
                                 " bytes");
        }
        return *text;
    }

    std::string required_text(std::string_view key, std::size_t most_bytes) const {
        auto value = text(key, most_bytes);
        if (!value || value->empty()) {
            refuse_at(nullptr, std::string(key) + " is missing: it is required");
        }
        return *value;
    }

    std::optional<double> number(std::string_view key) const {
        const TomlValue* value = member(key);
        if (value == nullptr) {
            return std::nullopt;
        }
        if (const auto* whole = std::get_if<std::int64_t>(&value->value)) {
            return static_cast<double>(*whole);
        }
        if (const auto* real = std::get_if<double>(&value->value)) {
            if (!std::isfinite(*real)) {
                refuse_at(value, std::string(key) + " must be a finite number");
            }
            return *real;
        }
        refuse_at(value,
                  std::string(key) + " must be a number, not " + detail::toml_kind_name(*value));
    }

    std::optional<std::int64_t> whole(std::string_view key) const {
        const TomlValue* value = member(key);
        if (value == nullptr) {
            return std::nullopt;
        }
        const auto* number = std::get_if<std::int64_t>(&value->value);
        if (number == nullptr) {
            refuse_at(value, std::string(key) + " must be a whole number, not " +
                                 (std::holds_alternative<double>(value->value)
                                      ? std::string("a decimal")
                                      : detail::toml_kind_name(*value)));
        }
        return *number;
    }

    std::optional<bool> boolean(std::string_view key) const {
        const TomlValue* value = member(key);
        if (value == nullptr) {
            return std::nullopt;
        }
        const auto* flag = std::get_if<bool>(&value->value);
        if (flag == nullptr) {
            refuse_at(value, std::string(key) + " must be true or false, not " +
                                 detail::toml_kind_name(*value));
        }
        return *flag;
    }

    void only(std::initializer_list<std::string_view> keys) const {
        for (const auto& [name, value] : table_) {
            if (std::find(keys.begin(), keys.end(), name) == keys.end()) {
                refuse_at(&value, "unknown key " + name);
            }
        }
    }

    const std::string& where() const { return where_; }

  private:
    const TomlTable& table_;
    std::string_view file_name_;
    std::size_t offset_;
    std::string where_;
};

ParameterDeclaration read_parameter(const TableReader& reader) {
    ParameterDeclaration parameter;
    parameter.identifier = reader.required_text("identifier", 64);
    if (!snake_case(parameter.identifier)) {
        reader.refuse_at(reader.member("identifier"),
                         "identifier \"" + parameter.identifier +
                             "\" must be snake_case: lower-case letters, digits and single "
                             "underscores, starting with a letter");
    }
    parameter.label = reader.required_text("label", 80);
    parameter.help = reader.text("help", 2000).value_or("");
    parameter.advanced = reader.boolean("advanced").value_or(false);
    parameter.group = reader.text("group", 80).value_or("");
    const std::string kind = reader.required_text("kind", 20);
    const TomlValue* default_value = reader.member("default");
    if (kind == "boolean") {
        reader.only({"identifier", "label", "help", "kind", "default", "advanced", "group"});
        parameter.kind =
            BooleanParameter{.default_value = reader.boolean("default").value_or(false)};
    } else if (kind == "integer") {
        reader.only({"identifier", "label", "help", "kind", "default", "minimum", "maximum", "step",
                     "scale", "unit", "advanced", "group"});
        IntegerParameter integer;
        const auto minimum = reader.whole("minimum");
        const auto maximum = reader.whole("maximum");
        if (!minimum || !maximum) {
            reader.refuse_at(nullptr, "an integer needs a minimum and a maximum");
        }
        integer.minimum = *minimum;
        integer.maximum = *maximum;
        integer.default_value = reader.whole("default").value_or(integer.minimum);
        integer.step = reader.whole("step").value_or(1);
        integer.unit = reader.text("unit", 20).value_or("");
        if (integer.maximum < integer.minimum) {
            reader.refuse_at(reader.member("maximum"),
                             "maximum: " + std::to_string(integer.maximum) +
                                 " is below the minimum " + std::to_string(integer.minimum));
        }
        if (integer.default_value < integer.minimum || integer.default_value > integer.maximum) {
            reader.refuse_at(default_value, "default: " + std::to_string(integer.default_value) +
                                                " is outside the range " +
                                                std::to_string(integer.minimum) + " to " +
                                                std::to_string(integer.maximum));
        }
        if (integer.step < 1) {
            reader.refuse_at(reader.member("step"), "step must be at least 1");
        }
        if (const auto scale = reader.text("scale", 20)) {
            if (*scale == "logarithmic") {
                integer.scale = ControlScale::logarithmic;
                if (integer.minimum <= 0) {
                    reader.refuse_at(reader.member("scale"),
                                     "a logarithmic scale needs a minimum above 0");
                }
            } else if (*scale != "linear") {
                reader.refuse_at(reader.member("scale"),
                                 "scale must be \"linear\" or \"logarithmic\"");
            }
        }
        parameter.kind = integer;
    } else if (kind == "real") {
        reader.only({"identifier", "label", "help", "kind", "default", "minimum", "maximum", "step",
                     "scale", "unit", "decimals", "advanced", "group"});
        RealParameter real;
        const auto minimum = reader.number("minimum");
        const auto maximum = reader.number("maximum");
        if (!minimum || !maximum) {
            reader.refuse_at(nullptr, "a real needs a minimum and a maximum");
        }
        real.minimum = *minimum;
        real.maximum = *maximum;
        real.default_value = reader.number("default").value_or(real.minimum);
        real.unit = reader.text("unit", 20).value_or("");
        if (real.maximum < real.minimum) {
            reader.refuse_at(reader.member("maximum"),
                             "maximum: " + shortest_real_text(real.maximum) +
                                 " is below the minimum " + shortest_real_text(real.minimum));
        }
        if (real.default_value < real.minimum || real.default_value > real.maximum) {
            reader.refuse_at(default_value, "default: " + shortest_real_text(real.default_value) +
                                                " is outside the range " +
                                                shortest_real_text(real.minimum) + " to " +
                                                shortest_real_text(real.maximum));
        }
        // Without a step: about a hundredth of the range, rounded to a power of ten.
        const double span = real.maximum - real.minimum;
        real.step = reader.number("step").value_or(
            span > 0.0 ? std::pow(10.0, std::floor(std::log10(span / 100.0))) : 0.01);
        if (!(real.step > 0.0)) {
            reader.refuse_at(reader.member("step"), "step must be above 0");
        }
        const auto decimals = reader.whole("decimals");
        real.decimals =
            decimals ? static_cast<int>(std::clamp<std::int64_t>(*decimals, -1, 99))
                     : std::clamp(static_cast<int>(-std::floor(std::log10(real.step))), 0, 6);
        if (real.decimals < 0 || real.decimals > 10) {
            reader.refuse_at(reader.member("decimals"), "decimals must be from 0 to 10");
        }
        if (const auto scale = reader.text("scale", 20)) {
            if (*scale == "logarithmic") {
                real.scale = ControlScale::logarithmic;
                if (!(real.minimum > 0.0)) {
                    reader.refuse_at(reader.member("scale"),
                                     "a logarithmic scale needs a minimum above 0");
                }
            } else if (*scale != "linear") {
                reader.refuse_at(reader.member("scale"),
                                 "scale must be \"linear\" or \"logarithmic\"");
            }
        }
        parameter.kind = real;
    } else if (kind == "choice") {
        reader.only(
            {"identifier", "label", "help", "kind", "default", "options", "advanced", "group"});
        ChoiceParameter choice;
        const TomlValue* options = reader.member("options");
        const detail::TomlArray* list = options != nullptr ? options->array() : nullptr;
        if (list == nullptr || list->empty()) {
            reader.refuse_at(options, "a choice needs options: a [[...options]] table for each");
        }
        std::set<std::string> seen;
        for (std::size_t i = 0; i < list->size(); ++i) {
            const TomlValue& entry = (*list)[i];
            const TomlTable* table = entry.table();
            if (table == nullptr) {
                reader.refuse_at(&entry, "each option is a table with identifier, label and help");
            }
            const auto option_text = [&](std::string_view key, std::size_t most, bool required) {
                const TomlValue* value = detail::toml_member(*table, key);
                if (value == nullptr) {
                    if (required) {
                        reader.refuse_at(&entry, "option " + std::to_string(i + 1) + ": " +
                                                     std::string(key) + " is missing");
                    }
                    return std::string();
                }
                if (value->string() == nullptr || value->string()->size() > most) {
                    reader.refuse_at(value, "option " + std::to_string(i + 1) + ": " +
                                                std::string(key) +
                                                " must be a text in quotes "
                                                "of at most " +
                                                std::to_string(most) + " bytes");
                }
                return *value->string();
            };
            for (const auto& [name, value] : *table) {
                if (name != "identifier" && name != "label" && name != "help") {
                    reader.refuse_at(&value,
                                     "option " + std::to_string(i + 1) + ": unknown key " + name);
                }
            }
            ChoiceOption choice_option{.identifier = option_text("identifier", 64, true),
                                       .label = option_text("label", 80, true),
                                       .help = option_text("help", 2000, false)};
            if (!snake_case(choice_option.identifier)) {
                reader.refuse_at(&entry, "option " + std::to_string(i + 1) + ": identifier \"" +
                                             choice_option.identifier + "\" must be snake_case");
            }
            if (!seen.insert(choice_option.identifier).second) {
                reader.refuse_at(&entry,
                                 "option \"" + choice_option.identifier + "\" is declared twice");
            }
            choice.options.push_back(std::move(choice_option));
        }
        choice.default_value =
            reader.text("default", 64).value_or(choice.options.front().identifier);
        if (seen.count(choice.default_value) == 0) {
            reader.refuse_at(default_value,
                             "default: \"" + choice.default_value + "\" is none of the options");
        }
        parameter.kind = std::move(choice);
    } else if (kind == "text") {
        reader.only({"identifier", "label", "help", "kind", "default", "maximum_length", "advanced",
                     "group"});
        TextParameter text;
        text.maximum_length = static_cast<std::size_t>(
            std::clamp<std::int64_t>(reader.whole("maximum_length").value_or(1000), 0, 100000));
        if (text.maximum_length < 1) {
            reader.refuse_at(reader.member("maximum_length"),
                             "maximum_length must be from 1 to 100000");
        }
        text.default_value = reader.text("default", text.maximum_length).value_or("");
        parameter.kind = std::move(text);
    } else {
        reader.refuse_at(reader.member("kind"),
                         "kind \"" + kind +
                             "\" is not one of boolean, integer, real, choice and text");
    }
    return parameter;
}

/// The label of a script without a block: its file name without the extension, with spaces for
/// underscores and hyphens.
std::string label_from_file_name(std::string_view file_name) {
    std::string stem(file_name);
    if (const auto dot = stem.rfind('.'); dot != stem.npos && dot > 0) {
        stem.resize(dot);
    }
    std::replace(stem.begin(), stem.end(), '_', ' ');
    std::replace(stem.begin(), stem.end(), '-', ' ');
    return stem;
}

} // namespace

std::optional<std::string> script_identifier(std::string_view file_name) {
    std::string_view stem = file_name;
    if (const auto dot = stem.rfind('.'); dot != stem.npos && dot > 0) {
        stem = stem.substr(0, dot);
    }
    std::string identifier = "script_";
    bool gap = false;
    bool any = false;
    for (const char c : stem) {
        const char lower = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9')) {
            if (gap && any) {
                identifier += '_';
            }
            identifier += lower;
            any = true;
            gap = false;
        } else {
            gap = true;
        }
    }
    if (!any) {
        return std::nullopt;
    }
    return identifier;
}

ScriptHeader read_script_header(std::string_view text, std::string_view file_name) {
    const auto identifier = script_identifier(file_name);
    if (!identifier) {
        refuse(file_name, 0, "the file name has no letter or digit to name the process by");
    }
    ScriptHeader header;
    header.kind = imports_sirilpy(text) ? ScriptKind::siril : ScriptKind::starbench;
    const std::optional<Block> block = find_block(text, file_name);
    const TomlTable* starbench = nullptr;
    TomlTable document;
    std::size_t offset = 0;
    if (block) {
        offset = block->first_line - 1;
        try {
            document = detail::parse_toml(block->toml);
        } catch (const detail::TomlError& error) {
            refuse(file_name, error.line() + offset, error.what());
        }
        if (const TomlValue* dependencies = detail::toml_member(document, "dependencies")) {
            const detail::TomlArray* list = dependencies->array();
            if (list == nullptr) {
                refuse(file_name, dependencies->line + offset,
                       "dependencies must be an array of texts");
            }
            for (const TomlValue& entry : *list) {
                if (entry.string() == nullptr) {
                    refuse(file_name, entry.line + offset,
                           "dependencies must be an array of texts");
                }
                header.dependencies.push_back(*entry.string());
            }
        }
        if (const TomlValue* tool = detail::toml_member(document, "tool");
            tool != nullptr && tool->table() != nullptr) {
            if (const TomlValue* table = detail::toml_member(*tool->table(), "starbench")) {
                starbench = table->table();
                if (starbench == nullptr) {
                    refuse(file_name, table->line + offset, "tool.starbench must be a table");
                }
            }
        }
    }

    ProcessDeclaration& declaration = header.declaration;
    declaration.identifier = *identifier;
    declaration.repeatable = false;
    declaration.keeps_size = true;
    // A script may do anything: its preview is of the full image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    if (starbench == nullptr) {
        if (header.kind != ScriptKind::siril) {
            refuse(file_name, 0,
                   "declares no process. A script for Starbench begins with a block "
                   "\"# /// script\" with a table [tool.starbench] that gives at least api = 1, "
                   "a label and a summary; see the example in the documentation");
        }
        declaration.label = label_from_file_name(file_name);
        declaration.summary =
            "A script written for Siril: Starbench gives it the image's pixels and header and "
            "takes the pixels it sets.";
        declaration.description = declaration.summary;
        return header;
    }

    const TableReader top(*starbench, file_name, offset, "");
    top.only(
        {"api", "label", "summary", "description", "keeps_linearity", "pointwise", "parameters"});
    const auto api = top.whole("api");
    if (!api) {
        top.refuse_at(nullptr, "api is missing: write api = 1 for this version of the interface");
    }
    if (*api < 1 || *api > script_interface_version) {
        top.refuse_at(
            top.member("api"),
            "api = " + std::to_string(*api) +
                " is a version of the script interface "
                "that this Starbench does not offer; it offers version " +
                std::to_string(script_interface_version) +
                (*api > script_interface_version ? ". A newer Starbench may run it" : ""));
    }
    declaration.label = top.required_text("label", 80);
    declaration.summary = top.required_text("summary", 300);
    declaration.description = top.text("description", 20000).value_or("");
    declaration.keeps_linearity = top.boolean("keeps_linearity").value_or(false);
    declaration.pointwise = top.boolean("pointwise").value_or(false);
    if (const TomlValue* parameters = top.member("parameters")) {
        const detail::TomlArray* list = parameters->array();
        if (list == nullptr) {
            top.refuse_at(parameters, "parameters are written as [[tool.starbench.parameters]] "
                                      "tables, one for each");
        }
        std::set<std::string> seen;
        for (std::size_t i = 0; i < list->size(); ++i) {
            const TomlValue& entry = (*list)[i];
            const TomlTable* table = entry.table();
            if (table == nullptr) {
                top.refuse_at(&entry, "each parameter is a [[tool.starbench.parameters]] table");
            }
            const TableReader reader(*table, file_name, offset,
                                     "parameter " + std::to_string(i + 1) + ": ");
            ParameterDeclaration parameter = read_parameter(reader);
            if (!seen.insert(parameter.identifier).second) {
                reader.refuse_at(reader.member("identifier"),
                                 "the identifier " + parameter.identifier + " is used twice");
            }
            declaration.parameters.push_back(std::move(parameter));
        }
        // The parameters of a group follow each other and are all advanced or none.
        for (std::size_t i = 0; i < declaration.parameters.size(); ++i) {
            const ParameterDeclaration& parameter = declaration.parameters[i];
            if (parameter.group.empty()) {
                continue;
            }
            for (std::size_t j = i + 1; j < declaration.parameters.size(); ++j) {
                const ParameterDeclaration& other = declaration.parameters[j];
                if (other.group != parameter.group) {
                    continue;
                }
                if (other.advanced != parameter.advanced) {
                    top.refuse_at(&(*list)[j], "the parameters of the group " + parameter.group +
                                                   " must all be advanced or none");
                }
                if (j > i + 1 && declaration.parameters[j - 1].group != parameter.group) {
                    top.refuse_at(&(*list)[j], "the parameters of the group " + parameter.group +
                                                   " must follow each other");
                }
            }
        }
    }
    return header;
}

} // namespace starbench
