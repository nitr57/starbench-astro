// SPDX-License-Identifier: GPL-3.0-or-later

// FIPS 180-4, section 6.2.2. Register order and instruction semantics from Intel,
// Intel SHA Extensions, figures 4 and 5 and table 3.
// https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sha-extensions.html

#include "external/sha256_blocks.h"

#include <immintrin.h>

namespace starbench::detail {

namespace {

__m128i load(const void* bytes) noexcept {
    return _mm_loadu_si128(static_cast<const __m128i*>(bytes));
}

__m128i reverse_words(__m128i words) noexcept {
    return _mm_shuffle_epi32(words, _MM_SHUFFLE(0, 1, 2, 3));
}

// The four registers hold W[t-16] through W[t-1]. MSG1 and MSG2 leave the addition
// of W[t-7] to us, starting one word into the third register.
__m128i next_words(__m128i first, __m128i second, __m128i third, __m128i fourth) noexcept {
    const auto partial = _mm_sha256msg1_epu32(first, second);
    const auto middle = _mm_alignr_epi8(fourth, third, 4);
    return _mm_sha256msg2_epu32(_mm_add_epi32(partial, middle), fourth);
}

} // namespace

void sha256_hardware(std::uint32_t* state, const std::uint8_t* blocks, std::size_t count) noexcept {
    // In register order from high to low, RNDS2 takes A B E F and C D G H.
    const auto abcd = load(state);
    const auto efgh = load(state + 4);
    auto abef = reverse_words(_mm_unpacklo_epi64(abcd, efgh));
    auto cdgh = reverse_words(_mm_unpackhi_epi64(abcd, efgh));
    const auto big_endian = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const auto rounds = [&](__m128i words, std::size_t t) {
        const auto sums = _mm_add_epi32(words, load(sha256_constants.data() + t));
        // After two rounds the old A B E F are the new C D G H.
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, sums);
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_srli_si128(sums, 8));
    };
    for (std::size_t i = 0; i < count; ++i, blocks += 64) {
        const auto start_abef = abef;
        const auto start_cdgh = cdgh;
        auto a = _mm_shuffle_epi8(load(blocks), big_endian);
        auto b = _mm_shuffle_epi8(load(blocks + 16), big_endian);
        auto c = _mm_shuffle_epi8(load(blocks + 32), big_endian);
        auto d = _mm_shuffle_epi8(load(blocks + 48), big_endian);
        rounds(a, 0);
        rounds(b, 4);
        rounds(c, 8);
        rounds(d, 12);
        for (std::size_t t = 16; t < 64; t += 16) {
            a = next_words(a, b, c, d);
            rounds(a, t);
            b = next_words(b, c, d, a);
            rounds(b, t + 4);
            c = next_words(c, d, a, b);
            rounds(c, t + 8);
            d = next_words(d, a, b, c);
            rounds(d, t + 12);
        }
        abef = _mm_add_epi32(start_abef, abef);
        cdgh = _mm_add_epi32(start_cdgh, cdgh);
    }
    const auto first = reverse_words(abef);
    const auto second = reverse_words(cdgh);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state), _mm_unpacklo_epi64(first, second));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(state + 4), _mm_unpackhi_epi64(first, second));
}

} // namespace starbench::detail
