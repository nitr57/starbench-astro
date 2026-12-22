// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdlib>

namespace starbench::detail {

/// Test switches that depend on the presence of a variable, even if its value is empty.
inline bool test_variable_set(const char* name) {
#ifdef _MSC_VER
    std::size_t size = 0;
    return getenv_s(&size, nullptr, 0, name) == 0 && size != 0;
#else
    return std::getenv(name) != nullptr;
#endif
}

} // namespace starbench::detail
