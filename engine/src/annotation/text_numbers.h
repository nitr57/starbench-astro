// SPDX-License-Identifier: GPL-3.0-or-later

// Small text helpers of Annotation: numbers with a fixed number of decimals in the C locale, and
// the characters of UTF-8 text.

#pragma once

#include <cstddef>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// The value with the decimals, in the C locale whatever the program's locale: "3.14".
[[nodiscard]] inline std::string fixed_text(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << value;
    std::string text = stream.str();
    if (text.size() > 1 && text.front() == '-' &&
        text.find_first_not_of("-0.") == std::string::npos) {
        text.erase(0, 1); // no "-0.0"
    }
    return text;
}

/// A number from 0 to 99 with two digits: "05".
[[nodiscard]] inline std::string two_digits(long long value) {
    std::string text = std::to_string(value < 0 ? -value : value);
    return text.size() < 2 ? "0" + text : text;
}

/// The text without spaces at either end.
[[nodiscard]] inline std::string_view trimmed_text(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

/// The code points of UTF-8 text; a byte that starts no valid sequence gives U+FFFD.
[[nodiscard]] inline std::vector<char32_t> code_points(std::string_view text) {
    std::vector<char32_t> points;
    std::size_t i = 0;
    while (i < text.size()) {
        const auto byte = static_cast<unsigned char>(text[i]);
        std::size_t length = 1;
        char32_t code = byte;
        if (byte >= 0xF0 && byte < 0xF8) {
            length = 4;
            code = byte & 0x07U;
        } else if (byte >= 0xE0) {
            length = 3;
            code = byte & 0x0FU;
        } else if (byte >= 0xC0) {
            length = 2;
            code = byte & 0x1FU;
        } else if (byte >= 0x80) {
            points.push_back(0xFFFD);
            ++i;
            continue;
        }
        if (i + length > text.size()) {
            points.push_back(0xFFFD);
            break;
        }
        bool valid = true;
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            valid = valid && (next & 0xC0U) == 0x80U;
            code = (code << 6U) | (next & 0x3FU);
        }
        points.push_back(valid ? code : char32_t{0xFFFD});
        i += valid ? length : 1;
    }
    return points;
}

/// UTF-8 of a code point.
[[nodiscard]] inline std::string utf8(char32_t code) {
    std::string text;
    if (code < 0x80) {
        text += static_cast<char>(code);
    } else if (code < 0x800) {
        text += static_cast<char>(0xC0 | (code >> 6));
        text += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        text += static_cast<char>(0xE0 | (code >> 12));
        text += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        text += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        text += static_cast<char>(0xF0 | (code >> 18));
        text += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        text += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        text += static_cast<char>(0x80 | (code & 0x3F));
    }
    return text;
}

} // namespace starbench::detail
