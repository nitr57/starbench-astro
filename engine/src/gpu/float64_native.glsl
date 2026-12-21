// SPDX-License-Identifier: GPL-3.0-or-later

// 64-bit floating point (IEEE 754 binary64, "double") computed with the device's own 64-bit
// floating point: the native way of the exact kernels, the functions of gpu/float64.glsl under
// the same names with the same results (see engine/src/gpu/tiled_kernel.h for when a kernel takes
// which). gpu/float64_bits.glsl comes before it.
//
// What makes it exact. A device takes this way only where it offers 64-bit floats in kernels and
// lets them ask for the execution modes DenormPreserve, SignedZeroInfNanPreserve and
// RoundingModeRTE for 32 and for 64 bits, and only after a self-test against the CPU at the first
// use of an exact kernel (gpu/float64_way.h). The host sets those modes for every kernel compiled
// with this prelude and decorates every floating-point conversion and arithmetic instruction
// NoContraction (gpu/vulkan/spirv_float_controls.h): a sum, difference or product is then the
// correctly rounded one, ties to even, with subnormal numbers, signed zeros, infinities and NaN
// as IEEE 754 defines them, and nothing is fused or reordered. Conversions between float and
// double are exact or correctly rounded likewise; the NoContraction on them keeps a driver from
// folding a double -> float -> double round trip away.
//
// Division. Vulkan allows a device's quotient to be off by more than half a unit in the last
// place, so f64_div corrects it: with q the device's quotient of x / y, the remainder
// r = x - q y is exact when formed with one rounding (a real fused multiply-add, OpFmaKHR of
// SPV_KHR_fma, which the device must offer for 64 bits: GLSL's fma() need not be fused), and of q
// and its neighbour on the side of the exact quotient the one with the smaller remainder is the
// correctly rounded quotient. This holds where operands, quotient and neighbour are normal and
// the remainder cannot fall below the smallest subnormal number (f64_division_ordinary). Zero,
// infinite and NaN operands are decided on their bits, and the other rare cases (subnormal
// operands, quotients that overflow or are subnormal) scale both operands into [1, 2), divide
// there, and scale back, rounding a subnormal result once. Nothing falls back to the emulation.
//
// Without division. The host defines F64_DIVISION as 1 or 0 before this text. With 0, f64_div
// and f64_div_by_three are declared without a body and OpFmaKHR is not used: a kernel that
// divides does not compile then, and the device needs no fused multiply-add. Kernels declare
// whether they divide (float64_arithmetic in gpu/tiled_kernel.h).
//
// Comparisons are those of the device, which with the modes above are IEEE 754's: false if
// either is NaN, -0 equals +0. f64_min, f64_max and f64_clamp select an operand's bits as
// std::min, std::max and std::clamp decide, as in gpu/float64.glsl (GLSL's min, max and clamp
// may treat NaN and signed zeros otherwise). NaN results are a NaN; their payload and sign may
// differ from those of the emulation and of the CPU, which the comparison of results ignores.

#ifndef F64_DIVISION
#error "F64_DIVISION must be defined before gpu/float64_native.glsl"
#endif

double f64_d(uvec2 a) { return packDouble2x32(a); }

uvec2 f64_u(double d) { return unpackDouble2x32(d); }

uint f64_exponent_field(uvec2 a) { return (a.y >> 20u) & 0x7FFu; }

// Every operation is `precise` (and decorated NoContraction by the host as well).
uvec2 f64_add(uvec2 a, uvec2 b) {
    precise double r = f64_d(a) + f64_d(b);
    return f64_u(r);
}

uvec2 f64_sub(uvec2 a, uvec2 b) {
    precise double r = f64_d(a) - f64_d(b);
    return f64_u(r);
}

uvec2 f64_mul(uvec2 a, uvec2 b) {
    precise double r = f64_d(a) * f64_d(b);
    return f64_u(r);
}

uvec2 f64_from_float(uint bits) {
    precise double r = double(uintBitsToFloat(bits));
    return f64_u(r);
}

uint f64_to_float(uvec2 a) {
    precise float r = float(f64_d(a));
    return floatBitsToUint(r);
}

uvec2 f64_add_floats(uint a, uint b) { return f64_add(f64_from_float(a), f64_from_float(b)); }

bool f64_less(uvec2 a, uvec2 b) { return f64_d(a) < f64_d(b); }

bool f64_less_equal(uvec2 a, uvec2 b) { return f64_d(a) <= f64_d(b); }

bool f64_equal(uvec2 a, uvec2 b) { return f64_d(a) == f64_d(b); }

uvec2 f64_min(uvec2 a, uvec2 b) { return f64_less(b, a) ? b : a; }

uvec2 f64_max(uvec2 a, uvec2 b) { return f64_less(a, b) ? b : a; }

uvec2 f64_clamp(uvec2 v, uvec2 low, uvec2 high) { return f64_min(f64_max(v, low), high); }

#if F64_DIVISION

#extension GL_EXT_spirv_intrinsics : require

// OpFmaKHR (4427) of SPV_KHR_fma with its capability FMAKHR (6030): a * b + c rounded once.
spirv_instruction(extensions = ["SPV_KHR_fma"], capabilities = [6030], id = 4427)
double f64_fused(double a, double b, double c);

// The neighbour of q one unit in the last place away from zero (up) or towards zero.
uvec2 f64_step(uvec2 q, bool up) {
    return up ? u64_add(q, uvec2(1u, 0u)) : u64_subtract(q, uvec2(1u, 0u));
}

// x / y rounded to nearest from a guess q within one unit in the last place, for operands and
// quotients for which f64_division_ordinary holds: the remainder r = x - q y (exact: a multiple
// of half of ulp(q) ulp(y), which the guard keeps at 2^-1074 or above, with fewer significant
// bits than a double holds), the neighbour of q on the side of the quotient and its remainder,
// and of the two the one with the smaller remainder. A quotient of two doubles never lies exactly
// halfway between two normal doubles, so there is no tie to break.
double f64_correct_quotient(double x, double y, double q) {
    precise double r = f64_fused(-q, y, x);
    // r / y > 0: the quotient lies above q, which is away from zero if q > 0.
    bool above = (r < 0.0lf) == (y < 0.0lf);
    bool away = above == (q > 0.0lf);
    double n = f64_d(f64_step(f64_u(q), away));
    precise double rn = f64_fused(-n, y, x);
    return (r != 0.0lf && abs(rn) < abs(r)) ? n : q;
}

// Whether a guess may be corrected by f64_correct_quotient, from the exponent fields of x, y and
// the guess q: x and y normal (fields 1 to 2046), q and its neighbours normal and finite (2 to
// 2045), and ulp(q) ulp(y) / 2 at least 2^-1074 (fields of q and y adding to at least 1078).
bool f64_division_ordinary(uint ex, uint ey, uint eq) {
    return ex - 1u < 0x7FEu && ey - 1u < 0x7FEu && eq - 2u < 0x7FCu && eq + ey >= 1078u;
}

// x / y for finite nonzero x and y outside the ordinary range: both scaled by powers of two into
// [1, 2) (subnormal ones first by 2^64), exactly; the quotient corrected there and scaled back by
// adding to its exponent field, exact for a normal result, infinity where it overflows; a
// subnormal result rounded once by a product with 2^-1022. Where that product lies exactly
// halfway between two subnormal numbers while the exact quotient does not, the sign of the
// remainder tells on which side the quotient lies.
uvec2 f64_div_scaled(uvec2 a, uvec2 b) {
    uint sign = (a.y ^ b.y) & f64_sign_bit;
    uvec2 ma = f64_abs(a);
    uvec2 mb = f64_abs(b);
    int shift = 0;
    if (f64_exponent_field(ma) == 0u) {
        precise double s = f64_d(ma) * f64_d(uvec2(0u, 0x43F00000u)); // 2^64, exact
        ma = f64_u(s);
        shift -= 64;
    }
    if (f64_exponent_field(mb) == 0u) {
        precise double s = f64_d(mb) * f64_d(uvec2(0u, 0x43F00000u));
        mb = f64_u(s);
        shift += 64;
    }
    shift += int(f64_exponent_field(ma)) - int(f64_exponent_field(mb));
    double x = f64_d(uvec2(ma.x, (ma.y & 0x000FFFFFu) | 0x3FF00000u));
    double y = f64_d(uvec2(mb.x, (mb.y & 0x000FFFFFu) | 0x3FF00000u));
    precise double guess = x / y;
    double q = f64_correct_quotient(x, y, guess);
    uvec2 qb = f64_u(q);
    int e = int(f64_exponent_field(qb)) + shift; // the biased exponent of the result
    if (e >= 2047) {
        return f64_infinity(sign);
    }
    if (e >= 1) {
        return uvec2(qb.x, sign | (uint(e) << 20u) | (qb.y & 0x000FFFFFu));
    }
    if (e < -53) {
        return f64_zero(sign); // below 2^-1076, less than half the smallest subnormal number
    }
    // t = q 2^(e - field of q), a normal double; the result is t 2^-1022 rounded once.
    double t = f64_d(uvec2(qb.x, (uint(e + 1022) << 20u) | (qb.y & 0x000FFFFFu)));
    precise double rounded = t * f64_d(uvec2(0u, 0x00100000u));   // 2^-1022
    precise double back = rounded * f64_d(uvec2(0u, 0x7FD00000u)); // 2^1022, exact
    precise double difference = t - back;                          // exact
    uvec2 bits = f64_u(rounded);
    if (abs(difference) == f64_d(uvec2(0u, 0x3CA00000u))) { // 2^-53: t lies halfway
        precise double r = f64_fused(-q, y, x);
        if (r != 0.0lf) {
            // The exact quotient lies above t (r > 0) or below it; take the neighbour there.
            bool want_up = r > 0.0lf;
            bool is_up = back > t;
            if (want_up != is_up) {
                bits = want_up ? u64_add(bits, uvec2(1u, 0u)) : u64_subtract(bits, uvec2(1u, 0u));
            }
        }
    }
    return uvec2(bits.x, bits.y | sign);
}

uvec2 f64_div(uvec2 a, uvec2 b) {
    double x = f64_d(a);
    double y = f64_d(b);
    precise double q = x / y;
    uint ex = f64_exponent_field(a);
    uint ey = f64_exponent_field(b);
    if (f64_division_ordinary(ex, ey, f64_exponent_field(f64_u(q)))) {
        return f64_u(f64_correct_quotient(x, y, q));
    }
    // Zero, infinite and NaN operands as IEEE 754 defines them; a device's own quotient need not
    // follow it there.
    bool zero_a = f64_is_zero(a);
    bool zero_b = f64_is_zero(b);
    if (zero_a || zero_b || ex == 0x7FFu || ey == 0x7FFu) {
        if (f64_is_nan(a) || f64_is_nan(b)) {
            return f64_quiet_nan;
        }
        uint sign = (a.y ^ b.y) & f64_sign_bit;
        bool infinite_a = ex == 0x7FFu;
        bool infinite_b = ey == 0x7FFu;
        if (infinite_a ? infinite_b : zero_a && zero_b) {
            return f64_quiet_nan;
        }
        return infinite_a || zero_b ? f64_infinity(sign) : f64_zero(sign);
    }
    return f64_div_scaled(a, b);
}

// f64_div(k, 3) from a guess of the quotient, such as f64_mul(k, f64_third), which lies within a
// unit in the last place: the guess corrected by f64_correct_quotient to c, which is the nearest
// double if its remainder rc = k - 3 c satisfies 2 |rc| < 3 s, with s the spacing of the doubles
// next to c on the side of the quotient (half of ulp(c) below a power of two). A guess further
// off, and other operands, take f64_div.
uvec2 f64_div_by_three(uvec2 k, uvec2 guess) {
    uint ek = f64_exponent_field(k);
    uint eq = f64_exponent_field(guess);
    if (f64_division_ordinary(ek, 0x400u, eq) && ((k.y ^ guess.y) & f64_sign_bit) == 0u) {
        double x = f64_d(k);
        double c = f64_correct_quotient(x, 3.0lf, f64_d(guess));
        precise double rc = f64_fused(-c, 3.0lf, x);
        uvec2 cb = f64_u(c);
        uint ec = f64_exponent_field(cb);
        // The quotient lies closer to zero than c where rc and c differ in sign.
        bool towards_zero = (rc < 0.0lf) != (c < 0.0lf);
        bool power_of_two = cb.x == 0u && (cb.y & 0x000FFFFFu) == 0u;
        uint spacing_field = ec - (towards_zero && power_of_two ? 53u : 52u);
        precise double limit = 3.0lf * f64_d(uvec2(0u, spacing_field << 20u));
        precise double twice = 2.0lf * abs(rc);
        if (ec - 2u < 0x7FCu && twice < limit) {
            return cb;
        }
    }
    return f64_div(k, uvec2(0u, 0x40080000u));
}

#else

// Declared without a body: a kernel that divides does not compile with the division-free way.
uvec2 f64_div(uvec2 a, uvec2 b);
uvec2 f64_div_by_three(uvec2 k, uvec2 guess);

#endif
