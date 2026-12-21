// SPDX-License-Identifier: GPL-3.0-or-later

// Numbers as text, independent of the locale of the program. Used for header keyword values and
// for process parameter values given on the command line or stored in files.
//
// The syntax is that of integer and real values in the FITS Standard 4.0 (4.2.3, 4.2.4), which is
// also the usual way to write numbers in programs: an optional sign, digits, an optional
// fraction and an optional exponent.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace starbench::detail {

[[nodiscard]] bool is_digit(char c);

/// An integer: an optional sign followed by one or more digits. Nothing if the text is not of that
/// form or out of range.
[[nodiscard]] std::optional<std::int64_t> parse_integer(std::string_view text);

/// A real number: [sign] digits [. digits] [E|D [sign] digits], with at least one digit in the
/// mantissa; the exponent letter may be lower case. Nothing if the text is not of that form or not
/// finite. No spaces, no "inf" or "nan", no hexadecimal form.
[[nodiscard]] std::optional<double> parse_real(std::string_view text);

/// Shortest text of a real value that parse_real reads back as the same double, such as "0.1",
/// "2", "1E-07" or "-3.0000000000000004". Infinity and NaN give text that parse_real rejects.
[[nodiscard]] std::string shortest_real_text(double value);

/// Text of an integer in decimal digits, with '-' for negative values.
[[nodiscard]] std::string integer_text(std::int64_t value);

} // namespace starbench::detail
