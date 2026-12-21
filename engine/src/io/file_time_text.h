// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <string>

namespace starbench::detail {

/// The file clock can count in a type wider than long long. Divide signed values directly
/// so even the most negative count needs no positive counterpart.
template <typename Rep> std::string file_time_text(Rep count) {
    std::string result;
    const bool negative = count < 0;
    do {
        const auto digit = static_cast<int>(count % 10);
        result += static_cast<char>('0' + (negative ? -digit : digit));
        count /= 10;
    } while (count != 0);
    if (negative) {
        result += '-';
    }
    std::reverse(result.begin(), result.end());
    return result;
}

} // namespace starbench::detail
