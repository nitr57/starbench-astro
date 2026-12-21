// SPDX-License-Identifier: GPL-3.0-or-later

// A small reader of JSON (RFC 8259), for the machine-readable output of external tools: lines of
// JSON events and short documents. Numbers become doubles; strings are kept as UTF-8, with
// escapes decoded. Nesting deeper than 64 levels is refused, so that hostile input cannot
// exhaust the stack.

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail {

class JsonValue {
  public:
    using Array = std::vector<JsonValue>;
    using Object = std::vector<std::pair<std::string, JsonValue>>;
    using Value = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

    JsonValue() = default;
    explicit JsonValue(Value value) : value_(std::move(value)) {}

    [[nodiscard]] const Value& value() const noexcept { return value_; }

    /// The member of an object with this name (the first, if there are several); nullptr if this
    /// is not an object or has no such member.
    [[nodiscard]] const JsonValue* member(std::string_view name) const;

    [[nodiscard]] std::optional<double> number() const;
    [[nodiscard]] std::optional<bool> boolean() const;
    [[nodiscard]] const std::string* string() const;
    [[nodiscard]] const Array* array() const;
    [[nodiscard]] const Object* object() const;

  private:
    Value value_;
};

/// Reads one JSON value, with white space around it; nothing if the text is not valid JSON.
[[nodiscard]] std::optional<JsonValue> parse_json(std::string_view text);

} // namespace starbench::detail
