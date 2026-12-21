// SPDX-License-Identifier: GPL-3.0-or-later

// Conversion between header keyword values and their text form, shared by the formats that store
// FITS keywords: FITS stores them in 80-character records, XISF in FITSKeyword elements whose value
// attribute holds the same text as the value field of a FITS record. The rules follow the FITS
// Standard 4.0; the section numbers below refer to it.

#pragma once

#include "text/number_text.h"

#include <starbench/image.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace starbench::detail {

/// Maximum length of a keyword name (4.1.2.1).
inline constexpr std::size_t max_keyword_name_size = 8;

/// The text without trailing spaces.
[[nodiscard]] std::string_view trim_right(std::string_view text);

/// The text without leading and trailing spaces.
[[nodiscard]] std::string_view trim(std::string_view text);

[[nodiscard]] std::string to_upper_ascii(std::string_view text);

/// Replaces every character outside ASCII 32 to 126, which header text may not contain (3.2,
/// 4.1.2.3), with '?'.
[[nodiscard]] std::string sanitize_text(std::string_view text);

// Integer values (4.2.3) and real values (4.2.4) are parsed with parse_integer and parse_real
// from text/number_text.h, whose syntax is that of the Standard.

struct ParsedValue {
    HeaderValue value;
    std::string comment;
};

/// Parses the value field of a record with value indicator (bytes 11 to 80): a string in quotes,
/// T or F, an integer, a real number, or nothing (undefined value). Text after the value is
/// returned as comment. Other values, such as complex numbers, are kept as text.
[[nodiscard]] ParsedValue parse_value_field(std::string_view field);

/// Shortest text of a real value that reads back as the same double (see shortest_real_text);
/// always contains '.' or 'E', so that a reader takes it as a real and not as an integer.
[[nodiscard]] std::string format_real(double value);

/// A string value in quotes, with quotes inside doubled (4.2.1.1) and characters outside ASCII 32
/// to 126 replaced. No padding and no length limit.
[[nodiscard]] std::string quoted_string(std::string_view value);

/// COMMENT, HISTORY and the blank name (4.4.2.4).
[[nodiscard]] bool is_commentary_name(std::string_view name);

/// Keywords that describe how the data are stored in a FITS file, and those that describe the
/// file rather than the image: its checksums and DATE, the time it was written (4.4.2.1). They
/// are not kept in the image metadata and are never written from it.
[[nodiscard]] bool is_structural_name(std::string_view name);

/// The keyword name converted to upper case if it is a valid name (4.1.2.1), otherwise nothing.
[[nodiscard]] std::optional<std::string> valid_name(std::string_view name);

} // namespace starbench::detail
