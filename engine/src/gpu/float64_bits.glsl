// SPDX-License-Identifier: GPL-3.0-or-later

// 64-bit unsigned integers and the bits of doubles: the part of the 64-bit arithmetic of the
// prelude that both ways share (see engine/src/gpu/tiled_kernel.h). It comes before
// gpu/float64.glsl (the arithmetic in 32-bit integers) or gpu/float64_native.glsl (the device's
// own 64-bit floating point), which define the operations on doubles; everything here is integer
// arithmetic on the bits and gives the same result on every device.
//
// A double is held as uvec2(low word, high word) of its bits; the host passes doubles that way
// (two 32-bit words, low word first). The functions on doubles here:
//
//     bool  f64_is_nan, f64_is_infinite, f64_is_finite, f64_is_zero (uvec2 a)
//     uvec2 f64_abs, f64_negate (uvec2 a)
//     uvec2 f64_infinity(uint sign), f64_zero(uint sign)
//                                        sign is 0 or f64_sign_bit
//     f64_quiet_nan                      the quiet NaN with all payload bits but the quiet bit
//                                        clear
//     f64_third                          the double nearest to 1/3, for f64_div_by_three

// --- 64-bit unsigned integers, uvec2(low word, high word) ------------------------------------

uvec2 u64_add(uvec2 a, uvec2 b) {
    uint carry;
    uint low = uaddCarry(a.x, b.x, carry);
    return uvec2(low, a.y + b.y + carry);
}

// a - b for a >= b.
uvec2 u64_subtract(uvec2 a, uvec2 b) {
    uint borrow;
    uint low = usubBorrow(a.x, b.x, borrow);
    return uvec2(low, a.y - b.y - borrow);
}

bool u64_less(uvec2 a, uvec2 b) { return a.y < b.y || (a.y == b.y && a.x < b.x); }

bool u64_is_zero(uvec2 a) { return (a.x | a.y) == 0u; }

// a * 2^n for n < 64; bits beyond 64 are dropped.
uvec2 u64_shift_left(uvec2 a, uint n) {
    if (n == 0u) {
        return a;
    }
    if (n >= 32u) {
        return uvec2(0u, a.x << (n - 32u));
    }
    return uvec2(a.x << n, (a.y << n) | (a.x >> (32u - n)));
}

// floor(a / 2^n) for n < 64.
uvec2 u64_shift_right(uvec2 a, uint n) {
    if (n == 0u) {
        return a;
    }
    if (n >= 32u) {
        return uvec2(a.y >> (n - 32u), 0u);
    }
    return uvec2((a.x >> n) | (a.y << (32u - n)), a.y >> n);
}

// floor(a / 2^n) for any n, with bit 0 set if any bit was shifted out.
uvec2 u64_shift_right_sticky(uvec2 a, uint n) {
    if (n == 0u) {
        return a;
    }
    if (n >= 64u) {
        return uvec2(u64_is_zero(a) ? 0u : 1u, 0u);
    }
    uvec2 result = u64_shift_right(a, n);
    bool lost = n < 32u ? (a.x & ((1u << n) - 1u)) != 0u
                        : (a.x | (a.y & ((1u << (n - 32u)) - 1u))) != 0u;
    if (lost) {
        result.x |= 1u;
    }
    return result;
}

// The number of leading zero bits; 64 for 0.
uint u64_leading_zeros(uvec2 a) {
    if (a.y != 0u) {
        return uint(31 - findMSB(a.y));
    }
    if (a.x != 0u) {
        return uint(63 - findMSB(a.x));
    }
    return 64u;
}

// The exact product as uvec4(bits 0-31, 32-63, 64-95, 96-127).
uvec4 u64_multiply(uvec2 a, uvec2 b) {
    uint high00, low00, high01, low01, high10, low10, high11, low11;
    umulExtended(a.x, b.x, high00, low00);
    umulExtended(a.x, b.y, high01, low01);
    umulExtended(a.y, b.x, high10, low10);
    umulExtended(a.y, b.y, high11, low11);
    uint carry_a, carry_b, carry_c, carry_d, carry_e;
    uint word1 = uaddCarry(high00, low01, carry_a);
    word1 = uaddCarry(word1, low10, carry_b);
    uint word2 = uaddCarry(high01, high10, carry_c);
    word2 = uaddCarry(word2, low11, carry_d);
    word2 = uaddCarry(word2, carry_a + carry_b, carry_e);
    return uvec4(low00, word1, word2, high11 + carry_c + carry_d + carry_e);
}

// --- the bits of doubles ------------------------------------------------------------------------

const uint f64_sign_bit = 0x80000000u;
const uvec2 f64_quiet_nan = uvec2(0u, 0x7FF80000u);
const uvec2 f64_third = uvec2(0x55555555u, 0x3FD55555u); // the double nearest to 1/3

bool f64_is_nan(uvec2 a) {
    uint high = a.y & 0x7FFFFFFFu;
    return high > 0x7FF00000u || (high == 0x7FF00000u && a.x != 0u);
}

bool f64_is_infinite(uvec2 a) { return (a.y & 0x7FFFFFFFu) == 0x7FF00000u && a.x == 0u; }

bool f64_is_finite(uvec2 a) { return (a.y & 0x7FF00000u) != 0x7FF00000u; }

bool f64_is_zero(uvec2 a) { return ((a.y & 0x7FFFFFFFu) | a.x) == 0u; }

uvec2 f64_infinity(uint sign) { return uvec2(0u, sign | 0x7FF00000u); }

uvec2 f64_zero(uint sign) { return uvec2(0u, sign); }

uvec2 f64_abs(uvec2 a) { return uvec2(a.x, a.y & 0x7FFFFFFFu); }

uvec2 f64_negate(uvec2 a) { return uvec2(a.x, a.y ^ f64_sign_bit); }
