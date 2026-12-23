// SPDX-License-Identifier: GPL-3.0-or-later

// XXH64, the 64-bit hash of the xxHash project, for the composite hash of project files
// (docs/formats/project.md). Written after the "xxHash fast digest algorithm" specification
// (Yann Collet, BSD-2-Clause, https://github.com/Cyan4973/xxHash/blob/dev/doc/xxhash_spec.md).
// Internal.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace starbench::detail {

/// XXH64 of the bytes with seed 0.
[[nodiscard]] std::uint64_t xxh64(std::span<const std::byte> data) noexcept;

} // namespace starbench::detail
