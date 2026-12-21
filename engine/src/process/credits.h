// SPDX-License-Identifier: GPL-3.0-or-later

// The programs that processes and commands credit (starbench/credit.h), with their authors,
// licences and addresses in one place. Which process credits which work, and why, says the
// Sources comment of the process and docs/provenance.md.

#pragma once

#include <starbench/credit.h>

#include <string>

namespace starbench::detail {

/// A tool of Seti Astro Suite Pro by Franklin Marek (GPL-3.0).
[[nodiscard]] Credit seti_astro_suite_pro_credit(CreditKind kind, std::string work,
                                                 std::string part = {});

/// A script of the VeraLux collection for Siril by Riccardo Paterniti (GPL-3.0-or-later), named
/// as the script is, such as "VeraLux Curves".
[[nodiscard]] Credit veralux_credit(CreditKind kind, std::string work, std::string part = {});

/// A tool or command of Siril by Team free-astro (GPL-3.0-or-later).
[[nodiscard]] Credit siril_credit(CreditKind kind, std::string work, std::string part = {});

} // namespace starbench::detail
