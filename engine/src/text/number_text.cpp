// SPDX-License-Identifier: GPL-3.0-or-later

// The syntax follows the FITS Standard, version 4.0 (IAU FITS Working Group, 2018 July 22),
// sections 4.2.3 and 4.2.4.
//
// Floating-point text goes through streams with the classic locale rather than std::from_chars and
// std::to_chars, whose floating-point overloads are missing from some standard libraries this
// project is built with.

#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <ios>
#include <locale>
#include <sstream>
#include <system_error>

namespace starbench::detail {

bool is_digit(char c) { return c >= '0' && c <= '9'; }

std::optional<std::int64_t> parse_integer(std::string_view text) {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1); // not accepted by std::from_chars
        if (!text.empty() && text.front() == '-') {
            return std::nullopt;
        }
    }
    const std::string_view digits = !text.empty() && text.front() == '-' ? text.substr(1) : text;
    if (digits.empty() || !std::all_of(digits.begin(), digits.end(), is_digit)) {
        return std::nullopt;
    }
    std::int64_t value = 0;
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) {
        return std::nullopt; // out of range
    }
    return value;
}

std::optional<double> parse_real(std::string_view text) {
    std::string normalized;
    normalized.reserve(text.size());
    std::size_t i = 0;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
        normalized.push_back(text[i++]);
    }
    std::size_t mantissa_digits = 0;
    while (i < text.size() && is_digit(text[i])) {
        normalized.push_back(text[i++]);
        ++mantissa_digits;
    }
    if (i < text.size() && text[i] == '.') {
        normalized.push_back(text[i++]);
        while (i < text.size() && is_digit(text[i])) {
            normalized.push_back(text[i++]);
            ++mantissa_digits;
        }
    }
    if (mantissa_digits == 0) {
        return std::nullopt;
    }
    if (i < text.size() && (text[i] == 'E' || text[i] == 'D' || text[i] == 'e' || text[i] == 'd')) {
        normalized.push_back('E');
        ++i;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) {
            normalized.push_back(text[i++]);
        }
        std::size_t exponent_digits = 0;
        while (i < text.size() && is_digit(text[i])) {
            normalized.push_back(text[i++]);
            ++exponent_digits;
        }
        if (exponent_digits == 0) {
            return std::nullopt;
        }
    }
    if (i != text.size()) {
        return std::nullopt;
    }
    // A stream with the classic locale does not depend on the locale of the program.
    std::istringstream stream(normalized);
    stream.imbue(std::locale::classic());
    double value = 0.0;
    stream >> value;
    if (stream.fail() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

std::string shortest_real_text(double value) {
    // 17 significant digits always identify a double; fewer are tried first for shorter text.
    std::string text;
    for (const int precision : {15, 16, 17}) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::uppercase << std::setprecision(precision) << value;
        text = stream.str();
        if (parse_real(text) == value) {
            break;
        }
    }
    return text;
}

std::string integer_text(std::int64_t value) {
    std::array<char, 24> digits{};
    const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    return std::string(digits.data(), result.ptr);
}

} // namespace starbench::detail
