// SPDX-License-Identifier: GPL-3.0-or-later

// 64-bit floating point (IEEE 754 binary64, "double") computed in 32-bit integer arithmetic, part
// of the prelude of every tile kernel (see engine/src/gpu/tiled_kernel.h): the emulation, one of
// the two ways of the exact kernels, which every device can take. gpu/float64_bits.glsl comes
// before it; gpu/float64_native.glsl defines the same functions in the device's own 64-bit
// floating point, the other way.
//
// Why. The CPU implementations of the processes compute in double precision and round each
// result once to float. A kernel that repeats exactly the same operations on the same doubles in
// the same order, each rounded as IEEE 754 prescribes, gives the same floats, bit for bit, so the
// GPU result equals the CPU result for every sample: the tolerance is 0, whatever the size of the
// values, and NaN, infinities, signed zeros and subnormal numbers behave as on the CPU. Vulkan
// gives no such guarantee for floating-point instructions: 64-bit floats are an optional feature,
// the rounding mode and the flushing of subnormal numbers are the implementation's choice unless
// a shader declares optional execution modes, division may be off by several units in the last
// place, and a driver may assume that no value is NaN or infinite. Integer arithmetic is exact on
// every device. The operations here follow the definitions of IEEE 754-2019 (clause 4.3.1,
// roundTiesToEven; clause 5.4.1 for the arithmetic operations; clause 6 for infinities, NaN and
// signed zeros; clause 5.11 for comparisons), each computing the exact result and rounding it
// once; nothing depends on a floating-point instruction of the device.
//
// A double is held as uvec2(low word, high word) of its bits; the host passes doubles that way
// (two 32-bit words, low word first). The functions:
//
//     uvec2 f64_from_float(uint bits)    exact conversion of the bits of a float
//     uint  f64_to_float(uvec2 a)        rounding to the nearest float, ties to even, as a CPU
//                                        converts (too large: infinity; NaN stays NaN, quieted)
//     uvec2 f64_add, f64_sub, f64_mul, f64_div (uvec2 a, uvec2 b)
//                                        the correctly rounded result, ties to even
//     uvec2 f64_div_by_three(uvec2 k, uvec2 guess)
//                                        f64_div(k, 3) from a guess of it, such as
//                                        f64_mul(k, f64_third), faster
//     uvec2 f64_add_floats(uint a, uint b)
//                                        f64_add of two floats given by their bits, faster
//     bool  f64_less, f64_less_equal, f64_equal (uvec2 a, uvec2 b)
//                                        false if either is NaN; -0 equals +0
//     uvec2 f64_min, f64_max (uvec2 a, uvec2 b), f64_clamp (uvec2 v, uvec2 low, uvec2 high)
//                                        as std::min, std::max and std::clamp of C++ decide:
//                                        min(a, b) = b < a ? b : a, max(a, b) = a < b ? b : a,
//                                        clamp(v, lo, hi) = min(max(v, lo), hi)
//
// and those on the bits of gpu/float64_bits.glsl (f64_is_nan, f64_abs and others).
//
// NaN results are the quiet NaN with all payload bits but the quiet bit clear; the bits of NaN
// are not compared between CPU and GPU results. tests/float64_gpu_test.cpp compares every
// operation with the CPU's on special values, boundaries of the exponent range, ties and random
// operands.
//
// Method. A finite nonzero operand is unpacked into its sign, an exponent e and a 64-bit
// significand m with its highest bit set, so that its value is m * 2^(e - 63). Sums and
// differences align the smaller operand with a right shift that ORs the bits shifted out into
// the lowest bit (a sticky bit), which keeps enough information for correct rounding because
// the significands keep 9 bits below their 53 significant bits; products are formed exactly in
// 128 bits; quotients by long division, one bit per step, with the remainder as the sticky bit.
// f64_round_pack then rounds the exact result (or its 64 leading bits and the sticky bit) to 53
// bits, or fewer for subnormal results, and handles overflow to infinity.

// --- doubles --------------------------------------------------------------------------------

// A finite nonzero double: value = (-1)^sign * significand * 2^(exponent - 63), with bit 63 of
// the significand set. sign is 0 or f64_sign_bit.
struct F64Parts {
    uint sign;
    int exponent;
    uvec2 significand;
};

F64Parts f64_unpack(uvec2 a) {
    F64Parts parts;
    parts.sign = a.y & f64_sign_bit;
    int biased = int((a.y >> 20u) & 0x7FFu);
    uvec2 fraction = uvec2(a.x, a.y & 0x000FFFFFu);
    if (biased == 0) {
        // Subnormal: fraction * 2^-1074.
        uint zeros = u64_leading_zeros(fraction);
        parts.significand = u64_shift_left(fraction, zeros);
        parts.exponent = -1011 - int(zeros);
    } else {
        parts.significand = u64_shift_left(uvec2(fraction.x, fraction.y | 0x00100000u), 11u);
        parts.exponent = biased - 1023;
    }
    return parts;
}

// f64_unpack for a normal double (exponent field 1 to 2046).
F64Parts f64_unpack_normal(uvec2 a) {
    F64Parts parts;
    parts.sign = a.y & f64_sign_bit;
    parts.exponent = int((a.y >> 20u) & 0x7FFu) - 1023;
    uint high = (a.y & 0x000FFFFFu) | 0x00100000u;
    parts.significand = uvec2(a.x << 11u, (high << 11u) | (a.x >> 21u));
    return parts;
}

// Whether both doubles are normal: neither zero, subnormal, infinite nor NaN. The exponent fields
// 1 to 2046 are those of normal numbers; 0 and 2047 wrap to 2046 and above.
bool f64_both_normal(uvec2 a, uvec2 b) {
    return ((a.y >> 20u) & 0x7FFu) - 1u < 0x7FEu && ((b.y >> 20u) & 0x7FFu) - 1u < 0x7FEu;
}

// Whether a significand cut to kept = floor(m / 2^shift) rounds up, ties to even; sticky says
// that the exact value lies above m (by less than one unit of bit 0). shift is 1 to 64.
bool f64_round_up(uvec2 m, uint shift, bool sticky, uvec2 kept) {
    uvec2 dropped = shift == 64u ? m : u64_subtract(m, u64_shift_left(kept, shift));
    uvec2 half_unit = u64_shift_left(uvec2(1u, 0u), shift - 1u);
    if (dropped != half_unit) {
        return u64_less(half_unit, dropped);
    }
    return sticky || (kept.x & 1u) != 0u;
}

// The double nearest to (-1)^sign * (m + s) * 2^(exponent - 63), ties to even, where bit 63 of m
// is set and s is 0 if sticky is false, else a number between 0 and 1. Too large: infinity.
uvec2 f64_round_pack(uint sign, int exponent, uvec2 m, bool sticky) {
    int biased = exponent + 1023;
    if (biased >= 0x7FF) {
        return f64_infinity(sign);
    }
    if (biased >= 1) {
        // A normal result, the usual case, with the 11 bits below its 53 in constant places:
        // the same rounding as below in fewer operations.
        uint dropped = m.x & 0x7FFu;
        uvec2 normal = uvec2((m.x >> 11u) | (m.y << 21u), m.y >> 11u);
        bool up = dropped > 0x400u || (dropped == 0x400u && (sticky || (normal.x & 1u) != 0u));
        normal.y += uint(biased - 1) << 20u;
        if (up) {
            normal = u64_add(normal, uvec2(1u, 0u));
        }
        normal.y |= sign;
        return normal;
    }
    // 53 bits are kept for a normal result, fewer for a subnormal one.
    int shift = biased >= 1 ? 11 : 12 - biased;
    if (shift > 64) {
        // Below half of the smallest subnormal number.
        return f64_zero(sign);
    }
    uvec2 kept = shift == 64 ? uvec2(0u) : u64_shift_right(m, uint(shift));
    uvec2 bits = kept;
    if (biased >= 1) {
        // kept holds the implicit bit, which adds 1 to the exponent field.
        bits.y += uint(biased - 1) << 20u;
    }
    if (f64_round_up(m, uint(shift), sticky, kept)) {
        // A carry out of the fraction raises the exponent, also from subnormal to normal and
        // from the largest finite number to infinity.
        bits = u64_add(bits, uvec2(1u, 0u));
    }
    bits.y |= sign;
    return bits;
}

uvec2 f64_from_float(uint bits) {
    uint sign = bits & f64_sign_bit;
    uint exponent = (bits >> 23u) & 0xFFu;
    uint fraction = bits & 0x007FFFFFu;
    if (exponent == 0xFFu) {
        if (fraction == 0u) {
            return f64_infinity(sign);
        }
        // NaN: quiet, with the payload in the leading fraction bits, as a CPU converts it.
        return uvec2(fraction << 29u, sign | 0x7FF80000u | (fraction >> 3u));
    }
    if (exponent == 0u) {
        if (fraction == 0u) {
            return f64_zero(sign);
        }
        // Subnormal: fraction * 2^-149 = 1.f * 2^(top - 149), a normal double.
        int top = findMSB(fraction);
        uint normalised = (fraction << uint(23 - top)) & 0x007FFFFFu;
        return uvec2(normalised << 29u, sign | (uint(top + 874) << 20u) | (normalised >> 3u));
    }
    return uvec2(fraction << 29u, sign | ((exponent + 896u) << 20u) | (fraction >> 3u));
}

uint f64_to_float(uvec2 a) {
    uint sign = a.y & f64_sign_bit;
    if (f64_is_nan(a)) {
        return sign | 0x7FC00000u | ((a.y & 0x000FFFFFu) << 3u) | (a.x >> 29u);
    }
    if (f64_is_infinite(a)) {
        return sign | 0x7F800000u;
    }
    if (f64_is_zero(a)) {
        return sign;
    }
    F64Parts parts = f64_unpack(a);
    int biased = parts.exponent + 127;
    if (biased >= 0xFF) {
        return sign | 0x7F800000u;
    }
    // 24 bits are kept for a normal result, fewer for a subnormal one.
    int shift = biased >= 1 ? 40 : 41 - biased;
    if (shift > 64) {
        return sign;
    }
    uvec2 kept = shift == 64 ? uvec2(0u) : u64_shift_right(parts.significand, uint(shift));
    uint result = kept.x;
    if (biased >= 1) {
        result += uint(biased - 1) << 23u;
    }
    if (f64_round_up(parts.significand, uint(shift), false, kept)) {
        result += 1u;
    }
    return sign | result;
}

// The sum of two finite nonzero doubles, unpacked.
uvec2 f64_add_parts(F64Parts x, F64Parts y);

uvec2 f64_add(uvec2 a, uvec2 b) {
    if (f64_both_normal(a, b)) {
        // The usual case, without the checks for special values below.
        return f64_add_parts(f64_unpack_normal(a), f64_unpack_normal(b));
    }
    if (f64_is_nan(a) || f64_is_nan(b)) {
        return f64_quiet_nan;
    }
    bool infinite_a = f64_is_infinite(a);
    bool infinite_b = f64_is_infinite(b);
    if (infinite_a || infinite_b) {
        if (infinite_a && infinite_b && ((a.y ^ b.y) & f64_sign_bit) != 0u) {
            return f64_quiet_nan;
        }
        return infinite_a ? a : b;
    }
    bool zero_a = f64_is_zero(a);
    bool zero_b = f64_is_zero(b);
    if (zero_a || zero_b) {
        // -0 + -0 is -0, every other sum of zeros +0.
        return zero_a && zero_b ? f64_zero(a.y & b.y & f64_sign_bit) : (zero_a ? b : a);
    }
    return f64_add_parts(f64_unpack(a), f64_unpack(b));
}

uvec2 f64_add_parts(F64Parts x, F64Parts y) {
    if (y.exponent > x.exponent ||
        (y.exponent == x.exponent && u64_less(x.significand, y.significand))) {
        F64Parts larger = y;
        y = x;
        x = larger;
    }
    // Two bits of room above the significands, which have their lowest 11 bits clear, so the
    // shift is exact.
    uvec2 mx = u64_shift_right(x.significand, 2u);
    uvec2 my = u64_shift_right_sticky(u64_shift_right(y.significand, 2u),
                                      uint(min(x.exponent - y.exponent, 64)));
    uvec2 sum;
    if (x.sign == y.sign) {
        sum = u64_add(mx, my);
    } else {
        sum = u64_subtract(mx, my);
        if (u64_is_zero(sum)) {
            // Exact cancellation gives +0 when rounding to nearest.
            return f64_zero(0u);
        }
    }
    uint zeros = u64_leading_zeros(sum);
    return f64_round_pack(x.sign, x.exponent + 2 - int(zeros), u64_shift_left(sum, zeros), false);
}

// f64_add(f64_from_float(a), f64_from_float(b)) for the bits of two floats, in far fewer
// operations where both are normal and their exponents differ by at most 29: in units of the
// last bit of the smaller one, each has an integer significand below 2^24, the larger one is that
// times 2^29 at most, and their exact sum or difference is an integer below
// (2^24 - 1) 2^29 + 2^24 < 2^53. It is therefore a normal double itself, and the correctly
// rounded sum is the exact sum, +0 if it is 0 (the sum of x and -x rounds to +0). Other operands
// take f64_add.
uvec2 f64_add_floats(uint a, uint b) {
    uint exponent_a = (a >> 23u) & 0xFFu;
    uint exponent_b = (b >> 23u) & 0xFFu;
    // Exponent fields 1 to 254 are normal numbers; 0 and 255 wrap to 255 and above.
    if (exponent_a - 1u >= 254u || exponent_b - 1u >= 254u ||
        max(exponent_a, exponent_b) - min(exponent_a, exponent_b) > 29u) {
        return f64_add(f64_from_float(a), f64_from_float(b));
    }
    if (exponent_a < exponent_b) {
        uint swapped = a;
        a = b;
        b = swapped;
        uint swapped_exponent = exponent_a;
        exponent_a = exponent_b;
        exponent_b = swapped_exponent;
    }
    // In units of the smaller operand's last bit, 2^(exponent_b - 150).
    uvec2 x = u64_shift_left(uvec2((a & 0x007FFFFFu) | 0x00800000u, 0u), exponent_a - exponent_b);
    uvec2 y = uvec2((b & 0x007FFFFFu) | 0x00800000u, 0u);
    uint sign = a & f64_sign_bit;
    uvec2 sum;
    if (((a ^ b) & f64_sign_bit) == 0u) {
        sum = u64_add(x, y);
    } else if (u64_less(x, y)) {
        sum = u64_subtract(y, x);
        sign = b & f64_sign_bit;
    } else {
        sum = u64_subtract(x, y);
    }
    if (u64_is_zero(sum)) {
        return f64_zero(0u);
    }
    // Bit 52 of the shifted sum becomes the implicit bit; the value is sum * 2^(exponent_b - 150),
    // which is 2^(exponent_b - 150 + 52 - shift) times the significand in [1, 2), a biased double
    // exponent of exponent_b + 925 - shift (between 874 and 1151).
    uint shift = u64_leading_zeros(sum) - 11u;
    sum = u64_shift_left(sum, shift);
    return uvec2(sum.x, sign | ((exponent_b + 925u - shift) << 20u) | (sum.y & 0x000FFFFFu));
}

uvec2 f64_sub(uvec2 a, uvec2 b) {
    if (f64_is_nan(b)) {
        return f64_quiet_nan;
    }
    return f64_add(a, f64_negate(b));
}

// The product of two finite nonzero doubles, unpacked.
uvec2 f64_mul_parts(F64Parts x, F64Parts y);

uvec2 f64_mul(uvec2 a, uvec2 b) {
    if (f64_both_normal(a, b)) {
        // The usual case, without the checks for special values below.
        return f64_mul_parts(f64_unpack_normal(a), f64_unpack_normal(b));
    }
    if (f64_is_nan(a) || f64_is_nan(b)) {
        return f64_quiet_nan;
    }
    uint sign = (a.y ^ b.y) & f64_sign_bit;
    bool zero = f64_is_zero(a) || f64_is_zero(b);
    if (f64_is_infinite(a) || f64_is_infinite(b)) {
        return zero ? f64_quiet_nan : f64_infinity(sign);
    }
    if (zero) {
        return f64_zero(sign);
    }
    return f64_mul_parts(f64_unpack(a), f64_unpack(b));
}

uvec2 f64_mul_parts(F64Parts x, F64Parts y) {
    uint sign = x.sign ^ y.sign;
    // The product of the significands lies in [2^126, 2^128).
    uvec4 product = u64_multiply(x.significand, y.significand);
    int exponent = x.exponent + y.exponent;
    uvec2 m;
    bool sticky;
    if ((product.w & 0x80000000u) != 0u) {
        m = product.zw;
        sticky = (product.x | product.y) != 0u;
        exponent += 1;
    } else {
        m = uvec2((product.z << 1u) | (product.y >> 31u), (product.w << 1u) | (product.z >> 31u));
        sticky = (product.x | (product.y << 1u)) != 0u;
    }
    return f64_round_pack(sign, exponent, m, sticky);
}

uvec2 f64_div(uvec2 a, uvec2 b) {
    if (f64_is_nan(a) || f64_is_nan(b)) {
        return f64_quiet_nan;
    }
    uint sign = (a.y ^ b.y) & f64_sign_bit;
    bool infinite_a = f64_is_infinite(a);
    bool infinite_b = f64_is_infinite(b);
    bool zero_a = f64_is_zero(a);
    bool zero_b = f64_is_zero(b);
    if (infinite_a) {
        return infinite_b ? f64_quiet_nan : f64_infinity(sign);
    }
    if (infinite_b) {
        return f64_zero(sign);
    }
    if (zero_b) {
        return zero_a ? f64_quiet_nan : f64_infinity(sign);
    }
    if (zero_a) {
        return f64_zero(sign);
    }
    F64Parts x = f64_unpack(a);
    F64Parts y = f64_unpack(b);
    int exponent = x.exponent - y.exponent;
    // The remainder is carry * 2^64 + r and stays below twice the divisor.
    uvec2 r = x.significand;
    bool carry = false;
    if (u64_less(r, y.significand)) {
        // The quotient of the significands is below 1: start from twice the dividend.
        exponent -= 1;
        carry = true;
        r = u64_shift_left(r, 1u);
    }
    uvec2 q = uvec2(0u);
    for (int i = 0; i < 64; ++i) {
        bool bit = carry || !u64_less(r, y.significand);
        if (bit) {
            // Modulo 2^64; the true difference is below the divisor, so it fits.
            r = u64_subtract(r, y.significand);
        }
        q = u64_shift_left(q, 1u);
        q.x |= bit ? 1u : 0u;
        carry = (r.y & 0x80000000u) != 0u;
        r = u64_shift_left(r, 1u);
    }
    return f64_round_pack(sign, exponent, q, carry || !u64_is_zero(r));
}

// f64_div(k, 3) from a guess of the quotient, in far fewer operations when the guess lies within
// a few units in the last place: f64_mul(k, f64_third) lies within one. For normal k and a normal
// guess q = Q 2^(e - 52) of the same sign, with K the significand of k and j = e_k - e (1 or 2
// for such a guess), k / 3 in units of the last place of q is (K 2^j) / 3 = Q + E / 3 with
// E = K 2^j - 3 Q, an exact integer. q is the nearest double if |E| < 3/2, or < 3/4 below
// Q = 2^52, where the doubles below lie half as far apart (3 is odd, so no tie arises); otherwise
// Q moves by one towards the quotient and E with it: by 3, and across a power of two, where the
// exponent changes by one, to 2E + 3 going down (Q = 2^53 - 1) and to half of E - 3 going up
// (Q = 2^52; E - 3 is even). A guess that two moves do not settle, and every other case, take
// f64_div.
uvec2 f64_div_by_three(uvec2 k, uvec2 guess) {
    uint ek = (k.y >> 20u) & 0x7FFu;
    uint eq = (guess.y >> 20u) & 0x7FFu;
    int j = int(ek) - int(eq);
    // Exponent fields 1 to 2046 are normal numbers; 0 and 2047 wrap to 2046 and above.
    if (ek - 1u < 0x7FEu && eq - 2u < 0x7FDu && ((k.y ^ guess.y) & f64_sign_bit) == 0u && j >= 1 &&
        j <= 2) {
        uvec2 mq = uvec2(guess.x, (guess.y & 0x000FFFFFu) | 0x00100000u);
        uvec2 scaled = u64_shift_left(uvec2(k.x, (k.y & 0x000FFFFFu) | 0x00100000u), uint(j));
        // Modulo 2^64: E is close to 0 for a close guess, and then its high word extends the
        // sign of its low word.
        uvec2 difference = u64_subtract(scaled, u64_add(mq, u64_shift_left(mq, 1u)));
        int e = int(difference.x);
        bool close = difference.y == (e < 0 ? 0xFFFFFFFFu : 0u) && abs(e) < 0x10000000;
        for (int round = 0; round < 3 && close; ++round) {
            bool power_of_two = mq.x == 0u && mq.y == 0x00100000u;
            // Below a power of two even |E| = 1 is beyond 3/4.
            if (abs(e) <= 1 && !(e < 0 && power_of_two)) {
                return uvec2(mq.x, (k.y & f64_sign_bit) | (eq << 20u) | (mq.y & 0x000FFFFFu));
            }
            if (e < 0) {
                if (power_of_two) {
                    mq = uvec2(0xFFFFFFFFu, 0x001FFFFFu);
                    eq -= 1u;
                    e = 2 * e + 3;
                } else {
                    mq = u64_subtract(mq, uvec2(1u, 0u));
                    e += 3;
                }
            } else {
                mq = u64_add(mq, uvec2(1u, 0u));
                e -= 3;
                if (mq.y == 0x00200000u) {
                    mq = uvec2(0u, 0x00100000u);
                    eq += 1u;
                    e /= 2;
                }
            }
            close = eq - 2u < 0x7FDu;
        }
    }
    return f64_div(k, uvec2(0u, 0x40080000u));
}

// -1, 0 or 1 as a is below, equal to or above b; neither may be NaN.
int f64_compare(uvec2 a, uvec2 b) {
    uvec2 magnitude_a = f64_abs(a);
    uvec2 magnitude_b = f64_abs(b);
    bool negative_a = (a.y & f64_sign_bit) != 0u && !u64_is_zero(magnitude_a);
    bool negative_b = (b.y & f64_sign_bit) != 0u && !u64_is_zero(magnitude_b);
    if (negative_a != negative_b) {
        return negative_a ? -1 : 1;
    }
    if (magnitude_a == magnitude_b) {
        return 0;
    }
    return u64_less(magnitude_a, magnitude_b) != negative_a ? -1 : 1;
}

bool f64_less(uvec2 a, uvec2 b) {
    return !f64_is_nan(a) && !f64_is_nan(b) && f64_compare(a, b) < 0;
}

bool f64_less_equal(uvec2 a, uvec2 b) {
    return !f64_is_nan(a) && !f64_is_nan(b) && f64_compare(a, b) <= 0;
}

bool f64_equal(uvec2 a, uvec2 b) {
    return !f64_is_nan(a) && !f64_is_nan(b) && f64_compare(a, b) == 0;
}

uvec2 f64_min(uvec2 a, uvec2 b) { return f64_less(b, a) ? b : a; }

uvec2 f64_max(uvec2 a, uvec2 b) { return f64_less(a, b) ? b : a; }

uvec2 f64_clamp(uvec2 v, uvec2 low, uvec2 high) { return f64_min(f64_max(v, low), high); }
