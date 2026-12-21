// SPDX-License-Identifier: GPL-3.0-or-later

#include "external/json.h"

#include "text/number_text.h"

#include <cstdint>

namespace starbench::detail {

const JsonValue* JsonValue::member(std::string_view name) const {
    if (const auto* members = std::get_if<Object>(&value_)) {
        for (const auto& [key, member] : *members) {
            if (key == name) {
                return &member;
            }
        }
    }
    return nullptr;
}

std::optional<double> JsonValue::number() const {
    if (const auto* number = std::get_if<double>(&value_)) {
        return *number;
    }
    return std::nullopt;
}

std::optional<bool> JsonValue::boolean() const {
    if (const auto* flag = std::get_if<bool>(&value_)) {
        return *flag;
    }
    return std::nullopt;
}

const std::string* JsonValue::string() const { return std::get_if<std::string>(&value_); }

const JsonValue::Array* JsonValue::array() const { return std::get_if<Array>(&value_); }

const JsonValue::Object* JsonValue::object() const { return std::get_if<Object>(&value_); }

namespace {

constexpr int maximum_depth = 64;

class Parser {
  public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<JsonValue> document() {
        auto value = parse_value(0);
        skip_space();
        if (!value || position_ != text_.size()) {
            return std::nullopt;
        }
        return value;
    }

  private:
    void skip_space() {
        while (position_ < text_.size() && (text_[position_] == ' ' || text_[position_] == '\t' ||
                                            text_[position_] == '\n' || text_[position_] == '\r')) {
            ++position_;
        }
    }

    bool take(char c) {
        skip_space();
        if (position_ < text_.size() && text_[position_] == c) {
            ++position_;
            return true;
        }
        return false;
    }

    bool take_word(std::string_view word) {
        if (text_.substr(position_, word.size()) == word) {
            position_ += word.size();
            return true;
        }
        return false;
    }

    std::optional<JsonValue> parse_value(int depth) {
        if (depth > maximum_depth) {
            return std::nullopt;
        }
        skip_space();
        if (position_ >= text_.size()) {
            return std::nullopt;
        }
        const char c = text_[position_];
        if (c == '{') {
            return parse_object(depth);
        }
        if (c == '[') {
            return parse_array(depth);
        }
        if (c == '"') {
            auto text = parse_string();
            if (!text) {
                return std::nullopt;
            }
            return JsonValue(std::move(*text));
        }
        if (take_word("true")) {
            return JsonValue(true);
        }
        if (take_word("false")) {
            return JsonValue(false);
        }
        if (take_word("null")) {
            return JsonValue(nullptr);
        }
        return parse_number();
    }

    std::optional<JsonValue> parse_object(int depth) {
        ++position_; // {
        JsonValue::Object members;
        if (take('}')) {
            return JsonValue(std::move(members));
        }
        while (true) {
            skip_space();
            auto key = parse_string();
            if (!key || !take(':')) {
                return std::nullopt;
            }
            auto value = parse_value(depth + 1);
            if (!value) {
                return std::nullopt;
            }
            members.emplace_back(std::move(*key), std::move(*value));
            if (take('}')) {
                return JsonValue(std::move(members));
            }
            if (!take(',')) {
                return std::nullopt;
            }
        }
    }

    std::optional<JsonValue> parse_array(int depth) {
        ++position_; // [
        JsonValue::Array elements;
        if (take(']')) {
            return JsonValue(std::move(elements));
        }
        while (true) {
            auto value = parse_value(depth + 1);
            if (!value) {
                return std::nullopt;
            }
            elements.push_back(std::move(*value));
            if (take(']')) {
                return JsonValue(std::move(elements));
            }
            if (!take(',')) {
                return std::nullopt;
            }
        }
    }

    std::optional<JsonValue> parse_number() {
        // The grammar of RFC 8259: -? (0 | [1-9][0-9]*) (.[0-9]+)? ([eE][+-]?[0-9]+)?
        const std::size_t start = position_;
        const auto in = [&](std::string_view set) {
            return position_ < text_.size() && set.find(text_[position_]) != set.npos;
        };
        const auto digits = [&] {
            const std::size_t first = position_;
            while (in("0123456789")) {
                ++position_;
            }
            return position_ - first;
        };
        if (in("-")) {
            ++position_;
        }
        if (in("0")) {
            ++position_;
        } else if (!in("123456789") || digits() == 0) {
            return std::nullopt;
        }
        if (in(".")) {
            ++position_;
            if (digits() == 0) {
                return std::nullopt;
            }
        }
        if (in("eE")) {
            ++position_;
            if (in("+-")) {
                ++position_;
            }
            if (digits() == 0) {
                return std::nullopt;
            }
        }
        const std::string_view number = text_.substr(start, position_ - start);
        if (const auto value = parse_real(number)) {
            return JsonValue(*value);
        }
        return std::nullopt;
    }

    static void append_utf8(std::string& out, std::uint32_t code) {
        if (code < 0x80U) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800U) {
            out.push_back(static_cast<char>(0xC0U | (code >> 6U)));
            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
        } else if (code < 0x10000U) {
            out.push_back(static_cast<char>(0xE0U | (code >> 12U)));
            out.push_back(static_cast<char>(0x80U | ((code >> 6U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
        } else {
            out.push_back(static_cast<char>(0xF0U | (code >> 18U)));
            out.push_back(static_cast<char>(0x80U | ((code >> 12U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | ((code >> 6U) & 0x3FU)));
            out.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
        }
    }

    std::optional<std::uint32_t> parse_hex4() {
        if (position_ + 4 > text_.size()) {
            return std::nullopt;
        }
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[position_++];
            value <<= 4U;
            if (c >= '0' && c <= '9') {
                value |= static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<std::uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<std::uint32_t>(c - 'A' + 10);
            } else {
                return std::nullopt;
            }
        }
        return value;
    }

    std::optional<std::string> parse_string() {
        if (position_ >= text_.size() || text_[position_] != '"') {
            return std::nullopt;
        }
        ++position_;
        std::string out;
        while (position_ < text_.size()) {
            const char c = text_[position_++];
            if (c == '"') {
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20U) {
                return std::nullopt;
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (position_ >= text_.size()) {
                return std::nullopt;
            }
            const char escape = text_[position_++];
            switch (escape) {
            case '"':
            case '\\':
            case '/':
                out.push_back(escape);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                auto code = parse_hex4();
                if (!code) {
                    return std::nullopt;
                }
                if (*code >= 0xD800U && *code < 0xDC00U && take_word("\\u")) {
                    const auto low = parse_hex4();
                    if (!low || *low < 0xDC00U || *low >= 0xE000U) {
                        return std::nullopt;
                    }
                    *code = 0x10000U + ((*code - 0xD800U) << 10U) + (*low - 0xDC00U);
                }
                append_utf8(out, *code);
                break;
            }
            default:
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

} // namespace

std::optional<JsonValue> parse_json(std::string_view text) { return Parser(text).document(); }

} // namespace starbench::detail
