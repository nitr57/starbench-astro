// SPDX-License-Identifier: GPL-3.0-or-later

// A small writer of JSON for the files of preprocessing (the arrangement, the report): objects
// and arrays indented by two spaces, strings escaped, numbers in the C locale with the fewest
// digits that read back as the same double (non-finite numbers as null).

#pragma once

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace starbench::preprocessing::detail {

/// The text as a JSON string, with its quotes.
inline std::string json_string(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20U) {
                constexpr std::string_view digits = "0123456789abcdef";
                out += "\\u00";
                out += digits[(static_cast<unsigned char>(c) >> 4U) & 0xfU];
                out += digits[static_cast<unsigned char>(c) & 0xfU];
            } else {
                out += c;
            }
        }
    }
    out += '"';
    return out;
}

/// A number as JSON: the fewest digits that read back as the same double; null where it is not
/// finite.
inline std::string json_number(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return error == std::errc() ? std::string(buffer.data(), end) : std::string("null");
}

class JsonWriter {
  public:
    void begin_object() { open('{'); }
    void end_object() { close('}'); }
    void begin_array() { open('['); }
    void end_array() { close(']'); }

    /// The name of the next member of the object being written.
    void key(std::string_view name) {
        separate();
        out_ += json_string(name);
        out_ += ": ";
        after_key_ = true;
    }

    void value(std::string_view text) { raw(json_string(text)); }
    void value(const char* text) { raw(json_string(text)); }
    void value(const std::string& text) { raw(json_string(text)); }
    void value(double number) { raw(json_number(number)); }
    void value(bool flag) { raw(flag ? "true" : "false"); }
    void value(std::int64_t number) { raw(std::to_string(number)); }
    void value(std::uint64_t number) { raw(std::to_string(number)); }
    void null() { raw("null"); }

    /// A member with a value.
    template <typename Value> void member(std::string_view name, const Value& value) {
        key(name);
        this->value(value);
    }

    [[nodiscard]] std::string text() const { return out_ + "\n"; }

  private:
    void separate() {
        if (after_key_) {
            after_key_ = false;
            return;
        }
        if (!counts_.empty()) {
            if (counts_.back() > 0) {
                out_ += ',';
            }
            ++counts_.back();
            out_ += '\n';
            out_.append(2 * counts_.size(), ' ');
        }
    }

    void raw(std::string_view text) {
        separate();
        out_ += text;
    }

    void open(char bracket) {
        separate();
        out_ += bracket;
        counts_.push_back(0);
    }

    void close(char bracket) {
        const bool empty = counts_.back() == 0;
        counts_.pop_back();
        if (!empty) {
            out_ += '\n';
            out_.append(2 * counts_.size(), ' ');
        }
        out_ += bracket;
    }

    std::string out_;
    std::vector<std::size_t> counts_;
    bool after_key_ = false;
};

/// Writes text to a file under a temporary name beside it and renames it when complete. Throws
/// std::runtime_error with a sentence where it cannot be written.
void write_complete_file(const std::filesystem::path& path, std::string_view text);

} // namespace starbench::preprocessing::detail
