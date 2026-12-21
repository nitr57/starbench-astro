// SPDX-License-Identifier: GPL-3.0-or-later

// A reader of comma-separated values as RFC 4180 defines them (fields in double quotes may hold
// commas, line ends and doubled quotes), for the CSV answers of the Gaia archive. Lines may end
// with CR LF or LF; an empty last line is no record.

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

using CsvRecord = std::vector<std::string>;

/// The records of the text; nothing if a quoted field does not end or a quote stands inside an
/// unquoted field.
[[nodiscard]] std::optional<std::vector<CsvRecord>> parse_csv(std::string_view text);

} // namespace starbench::detail
