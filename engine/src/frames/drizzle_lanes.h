// SPDX-License-Identifier: GPL-3.0-or-later

// The judging of drizzle samples (BlotSamples, drizzle_vector.h) for STARBENCH_BLOT_LANES samples
// side by side, in the vector extensions of GCC and Clang (vector_size): included by exactly one
// file (drizzle_lanes2.cpp), which defines STARBENCH_BLOT_LANES. Everything here has internal
// linkage and calls no function of the standard library, for the reason
// processes/masked_steps_lanes.h gives.
//
// Each lane computes what reject_outliers (drizzle.cpp) computes for one sample whose 16 taps lie
// inside the first result and are finite, up to its early decision: the same operations of IEEE
// 754 on the same doubles in the same order, each rounded to nearest; the vector instructions
// round as the scalar ones, and the engine is compiled without fusing a product and a sum
// (cmake/StarbenchFloatingPoint.cmake). In detail:
//
// - Keys' kernel (keys, drizzle_rejection.h) at |d - t| for d = -1 ... 2: both of its cubics in
//   every lane, and the one the scalar code takes selected bit for bit (0 from 2 on).
// - The 16 taps in the order dy, dx, each weight the product of its two axes' weights, added to
//   the sum and the sum of the weights one after the other from 0; the lowest and the highest of
//   the central taps (of all in a mosaic) in that order as std::min and std::max keep them (the
//   earlier of equal ones). The sum of the weights' magnitudes, which reject_outliers also tests
//   against least_weight, is never below the sum of the weights (rounding to nearest is
//   monotonic, and each magnitude is at least its weight), so that test is the weights' alone.
// - The rest of the early decision as reject_outliers writes it, both sides computed and the
//   sample's side selected; the share rounded to float as static_cast rounds it.
//
// A lane depends on nothing but its sample, so groups may hold any samples; a lane with a tap that
// is not finite is left undecided.

#include "frames/drizzle_vector.h"

#include <cstddef>
#include <cstdint>

#ifndef STARBENCH_BLOT_LANES
#error "define STARBENCH_BLOT_LANES before including drizzle_lanes.h"
#endif

namespace starbench::detail {
namespace {

constexpr std::size_t lanes = STARBENCH_BLOT_LANES;

using Doubles = double __attribute__((vector_size(lanes * sizeof(double))));
using Floats = float __attribute__((vector_size(lanes * sizeof(float))));
/// The result of comparing Doubles: every bit of a lane set where true.
using Mask = decltype(Doubles{} < Doubles{});
using FloatMask = decltype(Floats{} < Floats{});

Doubles broadcast(double value) {
    Doubles result;
    for (std::size_t i = 0; i < lanes; ++i) {
        result[i] = value;
    }
    return result;
}

Floats broadcast_float(float value) {
    Floats result;
    for (std::size_t i = 0; i < lanes; ++i) {
        result[i] = value;
    }
    return result;
}

Mask broadcast_mask(bool value) {
    Mask result;
    for (std::size_t i = 0; i < lanes; ++i) {
        result[i] = value ? -1 : 0;
    }
    return result;
}

/// a where the mask is set, b elsewhere, bit for bit.
Doubles select(Mask mask, Doubles a, Doubles b) {
    return reinterpret_cast<Doubles>((mask & reinterpret_cast<Mask>(a)) |
                                     (~mask & reinterpret_cast<Mask>(b)));
}

Floats select(FloatMask mask, Floats a, Floats b) {
    return reinterpret_cast<Floats>((mask & reinterpret_cast<FloatMask>(a)) |
                                    (~mask & reinterpret_cast<FloatMask>(b)));
}

/// |value| (std::abs): the sign bit cleared.
Doubles magnitude(Doubles value) {
    const Mask sign = reinterpret_cast<Mask>(broadcast(-0.0));
    return reinterpret_cast<Doubles>(reinterpret_cast<Mask>(value) & ~sign);
}

Floats magnitude(Floats value) {
    const FloatMask sign = reinterpret_cast<FloatMask>(broadcast_float(-0.0F));
    return reinterpret_cast<Floats>(reinterpret_cast<FloatMask>(value) & ~sign);
}

/// Where the value is finite (std::isfinite): its magnitude below infinity.
Mask finite(Doubles value) { return magnitude(value) < broadcast(__builtin_inf()); }

/// detail::keys at |t| below 1, and from 1 to 2: its two cubics.
Doubles keys_near(Doubles t) {
    t = magnitude(t);
    return (broadcast(1.5) * t - broadcast(2.5)) * t * t + broadcast(1.0);
}

Doubles keys_far(Doubles t) {
    t = magnitude(t);
    return ((broadcast(-0.5) * t + broadcast(2.5)) * t - broadcast(4.0)) * t + broadcast(2.0);
}

/// detail::keys at d - u for d = -1 ... 2 and 0 <= u < 1, u the place of a point at least 1
/// between two taps (fx - floor(fx) with fx at least 1, which has no bits below 2^-52, so that
/// u is exact and below 1 - 2^-53): |d - u| is 1 + u from 1 to below 2 for d = -1 (the far
/// cubic), u below 1 (near), 1 - u from above 0 to 1 (near, which is 0 at 1 as the far one
/// that keys takes there), and 2 - u from above 1 to 2 (far, which is 0 at 2 as keys is).
void keys_of(Doubles u, Doubles* weights) {
    weights[0] = keys_far(broadcast(-1.0) - u);
    weights[1] = keys_near(broadcast(0.0) - u);
    weights[2] = keys_near(broadcast(1.0) - u);
    weights[3] = keys_far(broadcast(2.0) - u);
}

// Flattened: GCC would call the helpers above with their vectors in memory.
__attribute__((flatten)) void judge_blots_lanes(const BlotSamples& samples) {
    const Doubles least_weight = broadcast(samples.least_weight);
    const Doubles tolerance = broadcast(samples.tolerance);
    const Doubles sigma_low = broadcast(samples.sigma_low);
    const Doubles sigma_high = broadcast(samples.sigma_high);
    const Doubles zero = broadcast(0.0);
    const Floats grow = broadcast_float(samples.grow);
    const Floats float_zero = broadcast_float(0.0F);
    const Mask clip_low = broadcast_mask(samples.clip_low);
    const Mask clip_high = broadcast_mask(samples.clip_high);
    const std::size_t width = samples.width;
    for (std::size_t i = 0; i + lanes <= samples.count; i += lanes) {
        const BlotChannel* channel[lanes];
        Doubles tx;
        Doubles ty;
        Doubles sample;
        for (std::size_t j = 0; j < lanes; ++j) {
            channel[j] = samples.channels + samples.channel[i + j];
            tx[j] = samples.tx[i + j];
            ty[j] = samples.ty[i + j];
            sample[j] = static_cast<double>(samples.sample[i + j]);
        }
        Doubles kx[4];
        Doubles ky[4];
        keys_of(tx, kx);
        keys_of(ty, ky);
        const float* corner[lanes];
        for (std::size_t j = 0; j < lanes; ++j) {
            corner[j] = channel[j]->model + samples.corner[i + j];
        }
        Doubles sum = zero;
        Doubles weights = zero;
        Doubles lowest = broadcast(__builtin_inf());
        Doubles highest = broadcast(-__builtin_inf());
        Mask all = broadcast_mask(true);
#pragma GCC unroll 16
        for (std::size_t n = 0; n < 16; ++n) {
            const std::size_t offset = (n >> 2U) * width + (n & 3U);
            Doubles tap;
            for (std::size_t j = 0; j < lanes; ++j) {
                tap[j] = static_cast<double>(corner[j][offset]);
            }
            all &= finite(tap);
            const Doubles w = kx[n & 3U] * ky[n >> 2U];
            sum = sum + w * tap;
            weights = weights + w;
            const bool central = (n & 3U) - 1U < 2U && (n >> 2U) - 1U < 2U;
            if (samples.mosaic || central) {
                lowest = select(tap < lowest, tap, lowest);
                highest = select(highest < tap, tap, highest);
            }
        }
        Doubles output_reference;
        Doubles output_scale;
        Doubles output_offset;
        Doubles rejection_offset;
        Doubles rejection_scale;
        Doubles rejection_reference;
        Doubles sigma;
        for (std::size_t j = 0; j < lanes; ++j) {
            output_reference[j] = channel[j]->output_reference;
            output_scale[j] = channel[j]->output_scale;
            output_offset[j] = channel[j]->output_offset;
            rejection_offset[j] = channel[j]->rejection_offset;
            rejection_scale[j] = channel[j]->rejection_scale;
            rejection_reference[j] = channel[j]->rejection_reference;
            sigma[j] = channel[j]->sigma;
        }
        const Mask light = weights < least_weight;
        const Doubles expected = sum / weights;
        const Doubles own = (sample - output_reference) / output_scale + output_offset;
        const Doubles value = (own - rejection_offset) * rejection_scale + rejection_reference;
        const Doubles deviation = value - expected;
        const Mask high_side = deviation > zero;
        const Doubles narrowest =
            select(high_side, sigma_high * sigma + tolerance * (highest - lowest),
                   sigma_low * sigma + tolerance * (highest - lowest));
        const Floats share = __builtin_convertvector(deviation / narrowest, Floats);
        const Mask within =
            (narrowest > zero) & __builtin_convertvector(magnitude(share) <= grow, Mask);
        const FloatMask clipped =
            __builtin_convertvector((high_side & clip_high) | (~high_side & clip_low), FloatMask);
        const FloatMask counted = __builtin_convertvector(~light, FloatMask) & clipped;
        const Floats excess = select(counted, share, float_zero);
        const Mask decided = all & (light | within);
        for (std::size_t j = 0; j < lanes; ++j) {
            samples.decided[i + j] = decided[j] != 0 ? std::uint8_t{1} : std::uint8_t{0};
            samples.excess[i + j] = excess[j];
        }
    }
}

} // namespace
} // namespace starbench::detail
