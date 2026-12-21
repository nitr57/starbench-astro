// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string_view>

namespace starbench {

/// Version of the Starbench engine as "major.minor.patch".
std::string_view version() noexcept;

/// Major component of the engine version.
int version_major() noexcept;

/// Minor component of the engine version.
int version_minor() noexcept;

/// Patch component of the engine version.
int version_patch() noexcept;

} // namespace starbench
