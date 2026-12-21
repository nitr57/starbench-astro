// SPDX-License-Identifier: GPL-3.0-or-later

// FIPS 180-4, section 6.2.2. SHA256H, SHA256H2, SHA256SU0 and SHA256SU1 from the
// Arm Neon Intrinsics Reference, SHA256.
// https://arm-software.github.io/acle/neon_intrinsics/advsimd.html

#include "external/sha256_blocks.h"

#if defined(_MSC_VER) && !defined(__clang__)
#include <arm64_neon.h>
#else
#include <arm_neon.h>
#endif

#include <bit>

namespace starbench::detail {

namespace {

uint32x4_t load_words(const std::uint8_t* bytes) noexcept {
    auto words = vld1q_u8(bytes);
    if constexpr (std::endian::native == std::endian::little) {
        words = vrev32q_u8(words);
    }
    return vreinterpretq_u32_u8(words);
}

} // namespace

void sha256_hardware(std::uint32_t* state, const std::uint8_t* blocks, std::size_t count) noexcept {
    auto abcd = vld1q_u32(state);
    auto efgh = vld1q_u32(state + 4);
    for (std::size_t i = 0; i < count; ++i, blocks += 64) {
        const auto start_abcd = abcd;
        const auto start_efgh = efgh;
        auto a = load_words(blocks);
        auto b = load_words(blocks + 16);
        auto c = load_words(blocks + 32);
        auto d = load_words(blocks + 48);
        for (std::size_t t = 0; t < 64; t += 4) {
            // Both halves of the four rounds use the same incoming state.
            const auto sums = vaddq_u32(a, vld1q_u32(sha256_constants.data() + t));
            const auto previous = abcd;
            abcd = vsha256hq_u32(abcd, efgh, sums);
            efgh = vsha256h2q_u32(efgh, previous, sums);

            // Advance the sixteen-word window, computing W[t+16] through W[t+19].
            const auto next = t < 48 ? vsha256su1q_u32(vsha256su0q_u32(a, b), c, d) : a;
            a = b;
            b = c;
            c = d;
            d = next;
        }
        abcd = vaddq_u32(start_abcd, abcd);
        efgh = vaddq_u32(start_efgh, efgh);
    }
    vst1q_u32(state, abcd);
    vst1q_u32(state + 4, efgh);
}

} // namespace starbench::detail
