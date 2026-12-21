// SPDX-License-Identifier: GPL-3.0-or-later

// The limit by tone of process/tone_range.h on the GPU, part of the prelude of every tile kernel
// after the 64-bit arithmetic of gpu/float64.glsl (see gpu/tiled_kernel.h): the value of a pixel,
// its weight in a range and the mix of a result with its input by that weight, operation for
// operation as tone_range.h computes them, each rounded to the nearest double by the arithmetic of
// the prelude, so that a kernel that uses them gives the CPU's bits. The sources are numbered as
// RangeSource there; the lightness, which needs the sRGB transfer function and the cube root, is
// not computed here (tone_range_value gives NaN for it), and a process that offers it mixes on the
// CPU for it.

const uint tone_range_luminance = 0u;
const uint tone_range_lightness = 1u;
const uint tone_range_red = 2u;
const uint tone_range_green = 3u;
const uint tone_range_blue = 4u;
const uint tone_range_maximum = 5u;
const uint tone_range_minimum = 6u;
const uint tone_range_saturation = 7u;

// The luminance weights of BT.709 as doubles: 0.2126, 0.7152, 0.0722.
const uvec2 tone_range_weight_red = uvec2(0x0F9096BCu, 0x3FCB367Au);
const uvec2 tone_range_weight_green = uvec2(0x1C432CA5u, 0x3FE6E2EBu);
const uvec2 tone_range_weight_blue = uvec2(0xFEC56D5Du, 0x3FB27BB2u);

// range_value of tone_range.h, rounded to a float (range_value_at), for a pixel of the samples
// r, g, b (as floats' bits) of an image of three or more channels (colour), or of the one sample
// r of an image of one or two channels.
uint tone_range_value(uint source, uint r_bits, uint g_bits, uint b_bits, bool colour) {
    uvec2 r = f64_from_float(r_bits);
    if (source == tone_range_lightness) {
        return f64_to_float(f64_quiet_nan);
    }
    if (!colour) {
        if (source == tone_range_saturation) {
            return f64_is_nan(r) ? f64_to_float(f64_quiet_nan) : 0u;
        }
        return f64_to_float(r);
    }
    uvec2 g = f64_from_float(g_bits);
    uvec2 b = f64_from_float(b_bits);
    bool has_nan = f64_is_nan(r) || f64_is_nan(g) || f64_is_nan(b);
    if (source == tone_range_luminance) {
        return f64_to_float(f64_add(f64_add(f64_mul(tone_range_weight_red, r),
                                            f64_mul(tone_range_weight_green, g)),
                                    f64_mul(tone_range_weight_blue, b)));
    }
    if (source == tone_range_red) {
        return f64_to_float(r);
    }
    if (source == tone_range_green) {
        return f64_to_float(g);
    }
    if (source == tone_range_blue) {
        return f64_to_float(b);
    }
    // std::max({r, g, b}) and std::min({r, g, b}): the first of equal ones.
    uvec2 largest = f64_max(f64_max(r, g), b);
    uvec2 smallest = f64_min(f64_min(r, g), b);
    if (source == tone_range_maximum) {
        return has_nan ? f64_to_float(f64_quiet_nan) : f64_to_float(largest);
    }
    if (source == tone_range_minimum) {
        return has_nan ? f64_to_float(f64_quiet_nan) : f64_to_float(smallest);
    }
    // The saturation of hsv_from_rgb.
    if (!f64_is_finite(r) || !f64_is_finite(g) || !f64_is_finite(b)) {
        return f64_to_float(f64_quiet_nan);
    }
    uvec2 chroma = f64_sub(largest, smallest);
    return f64_less(uvec2(0u), largest) ? f64_to_float(f64_div(chroma, largest)) : 0u;
}

// smooth_step of tone_range.h: u u (3 - 2 u).
uvec2 tone_range_smooth_step(uvec2 u) {
    const uvec2 two = uvec2(0u, 0x40000000u);
    const uvec2 three = uvec2(0u, 0x40080000u);
    return f64_mul(f64_mul(u, u), f64_sub(three, f64_mul(two, u)));
}

// range_weight of tone_range.h for the value (a float's bits): ToneBand without screening, then
// finished_weight. Returns the weight as a double (of a float).
uvec2 tone_range_weight(uint value_bits, uvec2 lower, uvec2 upper, uvec2 softness, bool invert) {
    const uvec2 zero = uvec2(0u);
    const uvec2 one = uvec2(0u, 0x3FF00000u);
    uvec2 value = f64_from_float(value_bits);
    uvec2 weight = zero;
    if (!f64_is_nan(value)) {
        // std::clamp(value, 0.0, 1.0).
        uvec2 b = f64_less(value, zero) ? zero : (f64_less(one, value) ? one : value);
        bool positive = f64_less(zero, softness);
        if (f64_less_equal(lower, b) && f64_less_equal(b, upper)) {
            weight = one;
        } else if (positive && f64_less(b, lower)) {
            weight = tone_range_smooth_step(
                f64_max(zero, f64_sub(one, f64_div(f64_sub(lower, b), softness))));
        } else if (positive) {
            weight = tone_range_smooth_step(
                f64_max(zero, f64_sub(one, f64_div(f64_sub(b, upper), softness))));
        }
    }
    // Rounded to a float, limited to 0..1 and, with invert, inverted (1 - w), rounded again.
    weight = f64_from_float(f64_to_float(weight));
    weight = f64_less(weight, zero) ? zero : (f64_less(one, weight) ? one : weight);
    if (invert) {
        weight = f64_from_float(f64_to_float(f64_sub(one, weight)));
    }
    return weight;
}

// range_mix of tone_range.h (detail::mix of document/mixing.h): a sample of the input and of the
// result (floats' bits) mixed by the weight (a double of a float); the bits of the float.
uint tone_range_mix(uint input_bits, uint result_bits, uvec2 weight) {
    if (f64_equal(weight, uvec2(0u, 0x3FF00000u))) {
        return result_bits;
    }
    if (f64_equal(weight, uvec2(0u))) {
        return input_bits;
    }
    uint input_magnitude = input_bits & 0x7FFFFFFFu;
    uint result_magnitude = result_bits & 0x7FFFFFFFu;
    if (input_magnitude < 0x7F800000u && result_magnitude < 0x7F800000u) {
        uvec2 x = f64_from_float(input_bits);
        return f64_to_float(f64_add(x, f64_mul(f64_sub(f64_from_float(result_bits), x), weight)));
    }
    if (result_magnitude > 0x7F800000u) {
        return result_bits;
    }
    if (input_magnitude > 0x7F800000u) {
        return input_bits;
    }
    if (input_magnitude == 0x7F800000u && result_magnitude == 0x7F800000u) {
        return input_bits == result_bits ? result_bits : 0x7FC00000u;
    }
    return result_magnitude == 0x7F800000u ? result_bits : input_bits;
}
