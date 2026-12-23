// SPDX-License-Identifier: GPL-3.0-or-later

// The curves of midtone_stretch and generalised_hyperbolic_stretch for drawing them, per target
// (starbench/stretch_curve.h), computed by the code of the processes.

#include "processes/hyperbolic_mapping.h"
#include "processes/midtone_transfer.h"
#include "processes/stretch_targets.h"

#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <stdexcept>
#include <string>
#include <string_view>

namespace starbench {

namespace {

constexpr std::string_view midtone_identifier = "midtone_stretch";
constexpr std::string_view hyperbolic_identifier = "generalised_hyperbolic_stretch";

/// Throws std::invalid_argument with the process's message if the parameters are no valid
/// combination for an image of so many channels.
void require_valid(std::string_view identifier, const ParameterSet& parameters,
                   std::size_t channels) {
    const Process* process = find_process(identifier);
    if (process == nullptr) {
        throw std::invalid_argument("There is no process " + std::string(identifier) + ".");
    }
    if (const auto problem = process->check_for(parameters, ImageSize{1, 1, channels})) {
        throw std::invalid_argument(*problem);
    }
}

} // namespace

std::string_view stretch_target_suffix(StretchTarget target) noexcept {
    switch (target) {
    case StretchTarget::red:
        return detail::channel_suffixes[0];
    case StretchTarget::green:
        return detail::channel_suffixes[1];
    case StretchTarget::blue:
        return detail::channel_suffixes[2];
    case StretchTarget::all:
        break;
    }
    return "";
}

std::vector<std::string> stretch_target_parameters(std::string_view process) {
    if (process == midtone_identifier) {
        return {"black_point", "midtone", "white_point"};
    }
    if (process == hyperbolic_identifier) {
        return {"curve",          "stretch_factor",    "local_intensity",
                "symmetry_point", "shadow_protection", "highlight_protection",
                "black_point"};
    }
    return {};
}

bool stretch_target_applied(const ParameterSet& parameters, StretchTarget target,
                            std::size_t channels) {
    const std::string& process = parameters.declaration().identifier;
    if (process != midtone_identifier && process != hyperbolic_identifier) {
        throw ParameterError("Only Histogram Stretch and Generalised Hyperbolic Stretch have "
                             "stretches per channel.");
    }
    const std::string suffix(stretch_target_suffix(target));
    if (target != StretchTarget::all && channels < 3) {
        return false;
    }
    if (process == midtone_identifier) {
        if (target == StretchTarget::all) {
            return true;
        }
        return !parameters.boolean("channels_apart") &&
               (parameters.real("black_point" + suffix) != 0.0 ||
                parameters.real("midtone" + suffix) != 0.5 ||
                parameters.real("white_point" + suffix) != 1.0);
    }
    return !detail::HyperbolicMapping(parameters, suffix).identity();
}

bool stretch_all_channels_first(const ParameterSet& parameters) {
    return parameters.declaration().identifier == hyperbolic_identifier &&
           parameters.boolean("inverse");
}

std::vector<double> midtone_stretch_values(const ParameterSet& parameters,
                                           std::span<const double> xs) {
    return midtone_stretch_values(parameters, xs, StretchTarget::all);
}

std::vector<double> midtone_stretch_values(const ParameterSet& parameters,
                                           std::span<const double> xs, StretchTarget target) {
    const std::string suffix(stretch_target_suffix(target));
    const double black = parameters.real("black_point" + suffix);
    const double midtone = parameters.real("midtone" + suffix);
    const double white = parameters.real("white_point" + suffix);
    // The points of a single channel are checked for an image that has it.
    require_valid(midtone_identifier, parameters, target == StretchTarget::all ? 1 : 3);
    const detail::MidtoneTransfer transfer(black, midtone, white);
    std::vector<double> values;
    values.reserve(xs.size());
    for (const double x : xs) {
        values.push_back(static_cast<double>(transfer(static_cast<float>(x))));
    }
    return values;
}

std::vector<double> hyperbolic_stretch_values(const ParameterSet& parameters,
                                              std::span<const double> xs) {
    return hyperbolic_stretch_values(parameters, xs, StretchTarget::all);
}

std::vector<double> hyperbolic_stretch_values(const ParameterSet& parameters,
                                              std::span<const double> xs, StretchTarget target) {
    // Reading the parameters fails first for a set of another process.
    const detail::HyperbolicMapping mapping(parameters, stretch_target_suffix(target));
    require_valid(hyperbolic_identifier, parameters, target == StretchTarget::all ? 1 : 3);
    std::vector<double> values;
    values.reserve(xs.size());
    for (const double x : xs) {
        values.push_back(mapping(x));
    }
    return values;
}

} // namespace starbench
