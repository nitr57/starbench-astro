// SPDX-License-Identifier: GPL-3.0-or-later

// Implemented from the FITS Standard, version 4.0 (IAU FITS Working Group, 2018 July 22). See
// header_text.h for the sections used.

#include "io/header_text.h"

#include <algorithm>
#include <array>

namespace starbench::detail {

namespace {

// Text after a value: the comment follows a '/' (4.1.2.3). Anything else is kept as comment too.
std::string comment_after(std::string_view rest) {
    const std::string_view text = trim(rest);
    if (!text.empty() && text.front() == '/') {
        return std::string(trim(text.substr(1)));
    }
    return std::string(text);
}

} // namespace

std::string_view trim_right(std::string_view text) {
    const auto end = text.find_last_not_of(' ');
    return end == std::string_view::npos ? std::string_view{} : text.substr(0, end + 1);
}

std::string_view trim(std::string_view text) {
    const auto begin = text.find_first_not_of(' ');
    return begin == std::string_view::npos ? std::string_view{} : trim_right(text.substr(begin));
}

std::string to_upper_ascii(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return result;
}

std::string sanitize_text(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c < ' ' || c > '~') {
            c = '?';
        }
    }
    return result;
}

// --- Value parsing (Standard 4.2; integers and reals are parsed in text/number_text.cpp) --------

ParsedValue parse_value_field(std::string_view field) {
    ParsedValue result;
    const auto start = field.find_first_not_of(' ');
    if (start == std::string_view::npos) {
        return result; // undefined value
    }
    if (field[start] == '\'') {
        std::string text;
        std::size_t i = start + 1;
        bool closed = false;
        while (i < field.size()) {
            if (field[i] == '\'') {
                if (i + 1 < field.size() && field[i + 1] == '\'') {
                    text.push_back('\'');
                    i += 2;
                    continue;
                }
                closed = true;
                ++i;
                break;
            }
            text.push_back(field[i]);
            ++i;
        }
        // Trailing spaces are not significant (4.2.1.1). An unclosed string is taken up to the end
        // of the record.
        result.value = std::string(trim_right(text));
        if (closed) {
            result.comment = comment_after(field.substr(i));
        }
        return result;
    }
    const auto slash = field.find('/', start);
    const std::string_view token =
        trim(field.substr(start, slash == std::string_view::npos ? field.npos : slash - start));
    if (slash != std::string_view::npos) {
        result.comment = std::string(trim(field.substr(slash + 1)));
    }
    if (token.empty()) {
        return result;
    }
    if (token == "T") {
        result.value = true;
    } else if (token == "F") {
        result.value = false;
    } else if (const auto integer = parse_integer(token)) {
        result.value = *integer;
    } else if (const auto real = parse_real(token)) {
        result.value = *real;
    } else {
        // Complex numbers and malformed values are kept as text.
        result.value = std::string(token);
    }
    return result;
}

// --- Value formatting -------------------------------------------------------------------------

std::string format_real(double value) {
    std::string text = shortest_real_text(value);
    if (text.find_first_of(".E") == std::string::npos) {
        text += ".0";
    }
    return text;
}

std::string quoted_string(std::string_view value) {
    std::string result = "'";
    for (const char c : sanitize_text(value)) {
        result += c == '\'' ? std::string_view("''") : std::string_view(&c, 1);
    }
    result += '\'';
    return result;
}

// --- Keyword names ----------------------------------------------------------------------------

bool is_commentary_name(std::string_view name) {
    return name.empty() || name == "COMMENT" || name == "HISTORY";
}

bool is_structural_name(std::string_view name) {
    static constexpr std::array<std::string_view, 17> names{
        "SIMPLE", "XTENSION", "BITPIX",  "NAXIS",    "EXTEND", "PCOUNT",
        "GCOUNT", "GROUPS",   "BSCALE",  "BZERO",    "BLANK",  "ROWORDER",
        "DATE",   "CHECKSUM", "DATASUM", "CONTINUE", "END"};
    if (std::find(names.begin(), names.end(), name) != names.end()) {
        return true;
    }
    if (name.size() > 5 && name.substr(0, 5) == "NAXIS") {
        const auto index = name.substr(5);
        return std::all_of(index.begin(), index.end(), is_digit);
    }
    return false;
}

std::optional<std::string> valid_name(std::string_view name) {
    std::string upper = to_upper_ascii(trim(name));
    if (upper.empty() || upper.size() > max_keyword_name_size) {
        return std::nullopt;
    }
    for (const char c : upper) {
        if (!((c >= 'A' && c <= 'Z') || is_digit(c) || c == '-' || c == '_')) {
            return std::nullopt;
        }
    }
    return upper;
}

} // namespace starbench::detail
