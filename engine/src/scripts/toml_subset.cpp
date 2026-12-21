// SPDX-License-Identifier: GPL-3.0-or-later

#include "scripts/toml_subset.h"

#include "text/number_text.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <system_error>

namespace starbench::detail {

namespace {

bool is_bare_key_character(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-';
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }

void append_utf8(std::string& out, std::uint32_t code, std::size_t line) {
    if (code > 0x10FFFFU || (code >= 0xD800U && code <= 0xDFFFU)) {
        throw TomlError(line, "the escape names no Unicode character");
    }
    if (code < 0x80U) {
        out += static_cast<char>(code);
    } else if (code < 0x800U) {
        out += static_cast<char>(0xC0U | (code >> 6U));
        out += static_cast<char>(0x80U | (code & 0x3FU));
    } else if (code < 0x10000U) {
        out += static_cast<char>(0xE0U | (code >> 12U));
        out += static_cast<char>(0x80U | ((code >> 6U) & 0x3FU));
        out += static_cast<char>(0x80U | (code & 0x3FU));
    } else {
        out += static_cast<char>(0xF0U | (code >> 18U));
        out += static_cast<char>(0x80U | ((code >> 12U) & 0x3FU));
        out += static_cast<char>(0x80U | ((code >> 6U) & 0x3FU));
        out += static_cast<char>(0x80U | (code & 0x3FU));
    }
}

class Parser {
  public:
    explicit Parser(std::string_view text) : text_(text) {}

    TomlTable parse() {
        TomlTable root;
        std::vector<std::string> current_path;
        TomlTable* current = &root;
        // Tables defined by a header or by keys, by their path, which TOML allows once.
        std::set<std::vector<std::string>> defined;
        while (true) {
            skip_blank_lines();
            if (at_end()) {
                break;
            }
            if (peek() == '[') {
                const std::size_t header_line = line_;
                ++position_;
                const bool array = !at_end() && peek() == '[';
                if (array) {
                    ++position_;
                }
                skip_spaces();
                std::vector<std::string> path = parse_key();
                skip_spaces();
                expect(']', "a table header ends with ]");
                if (array) {
                    expect(']', "an array of tables ends with ]]");
                }
                end_of_line();
                current = array ? &open_table_array(root, path, header_line)
                                : &open_table(root, path, header_line, defined);
                current_path = std::move(path);
                continue;
            }
            const std::size_t key_line = line_;
            std::vector<std::string> key = parse_key();
            skip_spaces();
            expect('=', "a key is followed by = and its value");
            skip_spaces();
            TomlValue value = parse_value();
            end_of_line();
            assign(*current, key, std::move(value), key_line);
        }
        return root;
    }

  private:
    [[nodiscard]] bool at_end() const { return position_ >= text_.size(); }
    [[nodiscard]] char peek() const { return text_[position_]; }

    void skip_spaces() {
        while (!at_end() && (peek() == ' ' || peek() == '\t')) {
            ++position_;
        }
    }

    void skip_comment() {
        if (!at_end() && peek() == '#') {
            while (!at_end() && peek() != '\n') {
                ++position_;
            }
        }
    }

    /// Skips spaces, comments and line ends.
    void skip_blank_lines() {
        while (true) {
            skip_spaces();
            skip_comment();
            if (at_end()) {
                return;
            }
            if (peek() == '\r' && position_ + 1 < text_.size() && text_[position_ + 1] == '\n') {
                ++position_;
            }
            if (peek() != '\n') {
                return;
            }
            ++position_;
            ++line_;
        }
    }

    void end_of_line() {
        skip_spaces();
        skip_comment();
        if (at_end()) {
            return;
        }
        if (peek() == '\r' && position_ + 1 < text_.size() && text_[position_ + 1] == '\n') {
            ++position_;
        }
        if (peek() != '\n') {
            throw TomlError(line_, "unexpected text after the value");
        }
        ++position_;
        ++line_;
    }

    void expect(char c, const char* problem) {
        if (at_end() || peek() != c) {
            throw TomlError(line_, problem);
        }
        ++position_;
    }

    std::vector<std::string> parse_key() {
        std::vector<std::string> parts;
        while (true) {
            skip_spaces();
            if (at_end()) {
                throw TomlError(line_, "a key is missing");
            }
            if (peek() == '"') {
                parts.push_back(parse_basic_string());
            } else if (peek() == '\'') {
                parts.push_back(parse_literal_string());
            } else {
                const std::size_t start = position_;
                while (!at_end() && is_bare_key_character(peek())) {
                    ++position_;
                }
                if (position_ == start) {
                    throw TomlError(line_, "a key is missing");
                }
                parts.emplace_back(text_.substr(start, position_ - start));
            }
            skip_spaces();
            if (at_end() || peek() != '.') {
                return parts;
            }
            ++position_;
        }
    }

    std::string parse_basic_string() {
        ++position_; // the opening quote
        if (position_ + 1 < text_.size() && peek() == '"' && text_[position_ + 1] == '"') {
            throw TomlError(line_, "multi-line strings are not supported here");
        }
        std::string out;
        while (true) {
            if (at_end() || peek() == '\n') {
                throw TomlError(line_, "a string is not closed with \"");
            }
            const char c = peek();
            ++position_;
            if (c == '"') {
                return out;
            }
            if (c != '\\') {
                if (static_cast<unsigned char>(c) < 0x20 && c != '\t') {
                    throw TomlError(line_, "a string holds a control character");
                }
                out += c;
                continue;
            }
            if (at_end()) {
                throw TomlError(line_, "a string is not closed with \"");
            }
            const char escape = peek();
            ++position_;
            switch (escape) {
            case '"':
                out += '"';
                break;
            case '\\':
                out += '\\';
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u':
            case 'U': {
                const std::size_t digits = escape == 'u' ? 4 : 8;
                if (position_ + digits > text_.size()) {
                    throw TomlError(line_, "an escape \\u needs four hexadecimal digits");
                }
                std::uint32_t code = 0;
                const auto* first = text_.data() + position_;
                const auto result = std::from_chars(first, first + digits, code, 16);
                if (result.ec != std::errc() || result.ptr != first + digits) {
                    throw TomlError(line_, "an escape \\u needs hexadecimal digits");
                }
                position_ += digits;
                append_utf8(out, code, line_);
                break;
            }
            default:
                throw TomlError(line_, std::string("unknown escape \\") + escape + " in a string");
            }
        }
    }

    std::string parse_literal_string() {
        ++position_;
        if (position_ + 1 < text_.size() && peek() == '\'' && text_[position_ + 1] == '\'') {
            throw TomlError(line_, "multi-line strings are not supported here");
        }
        const std::size_t start = position_;
        while (!at_end() && peek() != '\'' && peek() != '\n') {
            ++position_;
        }
        if (at_end() || peek() != '\'') {
            throw TomlError(line_, "a string is not closed with '");
        }
        std::string out(text_.substr(start, position_ - start));
        ++position_;
        return out;
    }

    TomlValue parse_value() {
        if (at_end() || peek() == '\n' || peek() == '\r' || peek() == '#') {
            throw TomlError(line_, "a value is missing after =");
        }
        TomlValue value;
        value.line = line_;
        const char c = peek();
        if (c == '"') {
            value.value = parse_basic_string();
        } else if (c == '\'') {
            value.value = parse_literal_string();
        } else if (c == '[') {
            value.value = parse_array();
        } else if (c == '{') {
            value.value = parse_inline_table();
        } else if (text_.substr(position_, 4) == "true" &&
                   (position_ + 4 == text_.size() ||
                    !is_bare_key_character(text_[position_ + 4]))) {
            position_ += 4;
            value.value = true;
        } else if (text_.substr(position_, 5) == "false" &&
                   (position_ + 5 == text_.size() ||
                    !is_bare_key_character(text_[position_ + 5]))) {
            position_ += 5;
            value.value = false;
        } else {
            parse_number(value);
        }
        return value;
    }

    void parse_number(TomlValue& value) {
        const std::size_t start = position_;
        while (!at_end() &&
               (is_bare_key_character(peek()) || peek() == '+' || peek() == '.' || peek() == ':')) {
            ++position_;
        }
        const std::string_view word = text_.substr(start, position_ - start);
        if (word.empty()) {
            throw TomlError(line_, "a value must be a string, a number, true, false, an array "
                                   "or a table");
        }
        if (word.find(':') != word.npos ||
            (word.size() >= 5 && is_digit(word[0]) && word[4] == '-')) {
            throw TomlError(line_, "dates and times are not supported here");
        }
        std::string_view body = word;
        std::string sign;
        if (body.front() == '+' || body.front() == '-') {
            sign = body.front() == '-' ? "-" : "";
            body.remove_prefix(1);
        }
        if (body == "inf" || body == "nan") {
            value.value = body == "inf" ? (sign.empty() ? std::numeric_limits<double>::infinity()
                                                        : -std::numeric_limits<double>::infinity())
                                        : std::numeric_limits<double>::quiet_NaN();
            return;
        }
        if (body.size() > 1 && body[0] == '0' &&
            (body[1] == 'x' || body[1] == 'o' || body[1] == 'b')) {
            throw TomlError(line_, "numbers in other bases than ten are not supported here");
        }
        std::string digits = sign;
        for (std::size_t i = 0; i < body.size(); ++i) {
            const char c = body[i];
            if (c == '_') {
                if (i == 0 || i + 1 == body.size() || !is_digit(body[i - 1]) ||
                    !is_digit(body[i + 1])) {
                    throw TomlError(line_, "'_' in a number must stand between digits");
                }
                continue;
            }
            if (!is_digit(c) && c != '.' && c != 'e' && c != 'E' && c != '+' && c != '-') {
                throw TomlError(line_, "\"" + std::string(word) +
                                           "\" is not a value: a text is "
                                           "written in quotes");
            }
            digits += c;
        }
        const bool real = digits.find_first_of(".eE") != digits.npos;
        const char* first = digits.data();
        const char* last = digits.data() + digits.size();
        if (real) {
            if (body.front() == '.' || body.find(".e") != body.npos ||
                body.find(".E") != body.npos || body.back() == '.') {
                throw TomlError(line_, "a decimal point needs digits on both sides");
            }
            // parse_real, not std::from_chars: its floating-point overloads are missing from
            // some standard libraries (libc++). The digits checked above are a subset of its
            // syntax.
            const std::optional<double> number = parse_real(digits);
            if (!number) {
                throw TomlError(line_, "\"" + std::string(word) + "\" is not a number");
            }
            value.value = *number;
            return;
        }
        if (body.size() > 1 && body[0] == '0') {
            throw TomlError(line_, "a whole number does not start with 0");
        }
        std::int64_t number = 0;
        const auto result = std::from_chars(first, last, number);
        if (result.ec == std::errc::result_out_of_range) {
            throw TomlError(line_, "the number " + std::string(word) + " is too large");
        }
        if (result.ec != std::errc() || result.ptr != last) {
            throw TomlError(line_, "\"" + std::string(word) + "\" is not a number");
        }
        value.value = number;
    }

    TomlArray parse_array() {
        ++position_; // [
        TomlArray items;
        while (true) {
            skip_blank_lines();
            if (at_end()) {
                throw TomlError(line_, "an array is not closed with ]");
            }
            if (peek() == ']') {
                ++position_;
                return items;
            }
            items.push_back(parse_value());
            skip_blank_lines();
            if (at_end()) {
                throw TomlError(line_, "an array is not closed with ]");
            }
            if (peek() == ',') {
                ++position_;
                continue;
            }
            if (peek() != ']') {
                throw TomlError(line_, "the values of an array are separated by commas");
            }
        }
    }

    TomlTable parse_inline_table() {
        ++position_; // {
        TomlTable table;
        skip_spaces();
        if (!at_end() && peek() == '}') {
            ++position_;
            return table;
        }
        while (true) {
            skip_spaces();
            const std::size_t key_line = line_;
            std::vector<std::string> key = parse_key();
            skip_spaces();
            expect('=', "a key is followed by = and its value");
            skip_spaces();
            TomlValue value = parse_value();
            assign(table, key, std::move(value), key_line);
            skip_spaces();
            if (at_end()) {
                throw TomlError(line_, "an inline table is not closed with }");
            }
            if (peek() == ',') {
                ++position_;
                continue;
            }
            if (peek() == '}') {
                ++position_;
                return table;
            }
            throw TomlError(line_, "the entries of an inline table are separated by commas");
        }
    }

    static std::string dotted(const std::vector<std::string>& path, std::size_t count) {
        std::string out;
        for (std::size_t i = 0; i < count && i < path.size(); ++i) {
            if (i > 0) {
                out += '.';
            }
            out += path[i];
        }
        return out;
    }

    /// The table at the part of a path: a table, or the last table of an array of tables.
    static TomlTable* descend(TomlValue& value) {
        if (auto* table = std::get_if<TomlTable>(&value.value)) {
            return table;
        }
        if (auto* array = std::get_if<TomlArray>(&value.value);
            array != nullptr && value.table_array && !array->empty()) {
            return std::get_if<TomlTable>(&array->back().value);
        }
        return nullptr;
    }

    static TomlValue* find(TomlTable& table, std::string_view key) {
        for (auto& [name, value] : table) {
            if (name == key) {
                return &value;
            }
        }
        return nullptr;
    }

    TomlTable& walk(TomlTable& root, const std::vector<std::string>& path, std::size_t count,
                    std::size_t line) {
        TomlTable* table = &root;
        for (std::size_t i = 0; i < count; ++i) {
            TomlValue* member = find(*table, path[i]);
            if (member == nullptr) {
                table->emplace_back(path[i], TomlValue{TomlTable{}, line, false});
                member = &table->back().second;
            }
            table = descend(*member);
            if (table == nullptr) {
                throw TomlError(line, dotted(path, i + 1) + " is not a table");
            }
        }
        return *table;
    }

    TomlTable& open_table(TomlTable& root, const std::vector<std::string>& path, std::size_t line,
                          std::set<std::vector<std::string>>& defined) {
        if (!defined.insert(path).second) {
            throw TomlError(line, "the table [" + dotted(path, path.size()) + "] is defined twice");
        }
        return walk(root, path, path.size(), line);
    }

    TomlTable& open_table_array(TomlTable& root, const std::vector<std::string>& path,
                                std::size_t line) {
        TomlTable& parent = walk(root, path, path.size() - 1, line);
        TomlValue* member = find(parent, path.back());
        if (member == nullptr) {
            parent.emplace_back(path.back(), TomlValue{TomlArray{}, line, true});
            member = &parent.back().second;
        }
        auto* array = std::get_if<TomlArray>(&member->value);
        if (array == nullptr || !member->table_array) {
            throw TomlError(line, dotted(path, path.size()) + " is not an array of tables");
        }
        array->push_back(TomlValue{TomlTable{}, line, false});
        return std::get<TomlTable>(array->back().value);
    }

    void assign(TomlTable& table, const std::vector<std::string>& key, TomlValue value,
                std::size_t line) {
        TomlTable* target = &table;
        for (std::size_t i = 0; i + 1 < key.size(); ++i) {
            TomlValue* member = find(*target, key[i]);
            if (member == nullptr) {
                target->emplace_back(key[i], TomlValue{TomlTable{}, line, false});
                member = &target->back().second;
            }
            target = std::get_if<TomlTable>(&member->value);
            if (target == nullptr) {
                throw TomlError(line, dotted(key, i + 1) + " is not a table");
            }
        }
        if (find(*target, key.back()) != nullptr) {
            throw TomlError(line, "the key " + dotted(key, key.size()) + " is defined twice");
        }
        target->emplace_back(key.back(), std::move(value));
    }

    std::string_view text_;
    std::size_t position_ = 0;
    std::size_t line_ = 1;
};

} // namespace

const TomlValue* toml_member(const TomlTable& table, std::string_view key) {
    for (const auto& [name, value] : table) {
        if (name == key) {
            return &value;
        }
    }
    return nullptr;
}

TomlTable parse_toml(std::string_view text) { return Parser(text).parse(); }

std::string toml_kind_name(const TomlValue& value) {
    switch (value.value.index()) {
    case 0:
        return "a boolean";
    case 1:
    case 2:
        return "a number";
    case 3:
        return "a text";
    case 4:
        return "an array";
    default:
        return "a table";
    }
}

} // namespace starbench::detail
