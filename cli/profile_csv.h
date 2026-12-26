// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/line_profile.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench::cli {

/// In order, for the table and the CSV file.
[[nodiscard]] std::vector<std::string> profile_columns(std::size_t channels, bool angular);

struct ProfileCsv {
    std::filesystem::path destination;
    std::span<const ProfilePoint> path;
    const LineProfile& profile;
};

/// Check all destinations, then write the profiles under temporary names before publishing them.
void write_profile_csv(const std::filesystem::path& input, std::span<const ProfileCsv> files,
                       double width, std::optional<double> scale, bool overwrite);

} // namespace starbench::cli
