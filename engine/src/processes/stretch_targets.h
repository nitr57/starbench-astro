// SPDX-License-Identifier: GPL-3.0-or-later

// The single colour channels of the stretches whose channels can be stretched apart
// (midtone_stretch, generalised_hyperbolic_stretch; starbench/stretch_curve.h, StretchTarget):
// the suffixes of their parameters and the declarations of those parameters, made from the
// declarations of the parameters of all channels.

#pragma once

#include <starbench/process.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::detail {

/// The suffixes of the parameters of the red, green and blue channel's own stretch.
inline constexpr std::array<std::string_view, 3> channel_suffixes{"_red", "_green", "_blue"};

/// The names of the channels in the labels of their parameters.
inline constexpr std::array<std::string_view, 3> channel_names{"red", "green", "blue"};

/// The declaration of a parameter of a single channel's stretch: the parameter of all channels
/// with the channel's suffix, its label followed by the channel's name, the help given, and its
/// condition (if any) on the parameter of the same channel where that parameter is one of the
/// targets' (target_parameters).
[[nodiscard]] inline ParameterDeclaration
channel_parameter(const ParameterDeclaration& all, std::size_t channel, std::string help,
                  const std::vector<std::string>& target_parameters) {
    ParameterDeclaration parameter = all;
    const std::string suffix(channel_suffixes.at(channel));
    parameter.identifier = all.identifier + suffix;
    parameter.label = all.label + " (" + std::string(channel_names.at(channel)) + " channel)";
    parameter.help = std::move(help);
    if (parameter.used_when) {
        for (const std::string& name : target_parameters) {
            if (parameter.used_when->parameter == name) {
                parameter.used_when->parameter = name + suffix;
            }
        }
    }
    return parameter;
}

} // namespace starbench::detail
