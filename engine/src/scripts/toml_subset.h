// SPDX-License-Identifier: GPL-3.0-or-later

// A reader of the part of TOML (version 1.0, https://toml.io/en/v1.0.0) that the header of a
// script uses: tables ([a.b]), arrays of tables ([[a.b]], also nested under the last element of
// an array of tables), keys (bare, quoted, dotted), strings (basic with the escapes \" \\ \b \f
// \n \r \t \uXXXX \UXXXXXXXX, and literal), integers and floats in decimal (with '_' between
// digits, an optional sign, exponent, inf and nan), booleans, arrays (also over several lines)
// and inline tables. Dates and times, multi-line strings and integers in other bases are refused
// with the line where they are. A key defined twice is refused, as TOML requires.

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail {

/// The text is not of the accepted form. line() is the line of the text, counted from 1.
class TomlError : public std::runtime_error {
  public:
    TomlError(std::size_t line, const std::string& problem)
        : std::runtime_error(problem), line_(line) {}
    [[nodiscard]] std::size_t line() const noexcept { return line_; }

  private:
    std::size_t line_;
};

struct TomlValue;

/// A table: its keys in the order they were defined.
using TomlTable = std::vector<std::pair<std::string, TomlValue>>;
using TomlArray = std::vector<TomlValue>;

struct TomlValue {
    std::variant<bool, std::int64_t, double, std::string, TomlArray, TomlTable> value;
    /// The line where the value was defined.
    std::size_t line = 0;
    /// For an array: whether it is an array of tables ([[...]]).
    bool table_array = false;

    [[nodiscard]] const TomlTable* table() const { return std::get_if<TomlTable>(&value); }
    [[nodiscard]] const TomlArray* array() const { return std::get_if<TomlArray>(&value); }
    [[nodiscard]] const std::string* string() const { return std::get_if<std::string>(&value); }
};

/// The member of a table with the key, or nullptr.
[[nodiscard]] const TomlValue* toml_member(const TomlTable& table, std::string_view key);

/// Reads a document. Throws TomlError.
[[nodiscard]] TomlTable parse_toml(std::string_view text);

/// The name of the kind of a value for messages: "a string", "a number", "a boolean", "an
/// array", "a table".
[[nodiscard]] std::string toml_kind_name(const TomlValue& value);

} // namespace starbench::detail
