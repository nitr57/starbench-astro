// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/spectral_curves.h>

namespace starbench::detail {

/// Returns a stable, immutable snapshot. The empty snapshot can be superseded after consent.
const std::vector<Curve>& spcc_curves(std::string* problem = nullptr);

} // namespace starbench::detail
