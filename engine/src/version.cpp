// SPDX-License-Identifier: GPL-3.0-or-later

#include "starbench/version.h"

#include "version_config.h"

namespace starbench {

std::string_view version() noexcept { return build_config::version; }

int version_major() noexcept { return build_config::version_major; }

int version_minor() noexcept { return build_config::version_minor; }

int version_patch() noexcept { return build_config::version_patch; }

} // namespace starbench
