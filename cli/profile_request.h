// SPDX-License-Identifier: GPL-3.0-or-later

// The command line and Python take the same arguments as McpTools::line_profile, without the
// selection. Keep the extra limits and defaults here so neither interface needs the program.

#pragma once

#include <starbench/line_profile.h>
#include <starbench/process.h>

#include <array>
#include <optional>
#include <span>

namespace starbench {

struct ProfileResult {
    LineProfile along;
    std::array<ProfilePoint, 2> cross_points{};
    std::optional<LineProfile> cross;
};

struct ProfileRequest {
    LineProfileOptions options{.most_samples = 500};
    std::optional<double> cross_at;
    std::optional<double> cross_length;

    void check() const {
        if (!(options.width >= 0.01 && options.width <= profile_width_maximum)) {
            throw ParameterError("width", "use a width from 0.01 to 200 pixels");
        }
        if (!(options.spacing >= 0.01 && options.spacing <= 1e6)) {
            throw ParameterError("spacing", "use a spacing from 0.01 to 1000000 pixels");
        }
        if (options.most_samples < 2 || options.most_samples > profile_samples_maximum) {
            throw ParameterError("most_samples", "use a sample limit from 2 to 10000");
        }
        if (cross_at && !(*cross_at >= 0.0 && *cross_at <= 1e9)) {
            throw ParameterError("cross_at", "use a distance from 0 to 1000000000 pixels");
        }
        if (cross_length && !cross_at) {
            throw ParameterError("cross_length", "give the distance along the path too");
        }
        if (cross_length && !(*cross_length >= 0.01 && *cross_length <= 1e6)) {
            throw ParameterError("cross_length", "use a length from 0.01 to 1000000 pixels");
        }
    }

    [[nodiscard]] ProfileResult read(const Image& image, std::span<const ProfilePoint> path) const {
        ProfileResult result;
        try {
            result.along = line_profile(image, path, options);
        } catch (const ParameterError& error) {
            if (error.parameter() == "path") {
                throw ParameterError("points", error.problem());
            }
            throw;
        }
        if (cross_at) {
            if (*cross_at > result.along.length) {
                throw ParameterError("cross_at", "the distance lies beyond the end of the path");
            }
            result.cross_points = cross_line(path, *cross_at, cross_length.value_or(40.0));
            result.cross = line_profile(image, result.cross_points, options);
        }
        return result;
    }
};

} // namespace starbench
