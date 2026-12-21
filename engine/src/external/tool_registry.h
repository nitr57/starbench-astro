// SPDX-License-Identifier: GPL-3.0-or-later

// What the bridges need of the registry of external tools beyond starbench/external_tools.h.

#pragma once

#include <starbench/external_tools.h>

#include <optional>
#include <string>
#include <string_view>

namespace starbench::detail {

/// The description of a tool that must exist (a programming error otherwise).
[[nodiscard]] const ExternalToolDescription& tool_description(std::string_view identifier);

/// A fact that the last probe of the tool's current program learnt, such as
/// "license_valid:sxt" for the RC-Astro command line, or "ml_versions:nxt", the model versions
/// the licence covers, newest first, separated by commas ("3.1,2"); nothing if the program was
/// not probed since it last changed, or the probe did not learn it.
[[nodiscard]] std::optional<std::string> probed_fact(std::string_view identifier,
                                                     std::string_view key);

/// Only availability previews may reuse the hash of a manually licensed program.
enum class LicenceCheck { verify, preview };

/// Why the tool must not run for want of an accepted licence agreement, with how to accept it
/// (ExternalToolLicence::problem); nothing if it may run, needs no acceptance, or its program is
/// not found (which has its own message).
[[nodiscard]] std::optional<std::string> licence_problem(std::string_view identifier,
                                                         LicenceCheck check = LicenceCheck::verify);

} // namespace starbench::detail
