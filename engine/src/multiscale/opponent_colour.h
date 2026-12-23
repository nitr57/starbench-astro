// SPDX-License-Identifier: GPL-3.0-or-later

// A linear colour transform that separates the brightness of an RGB image from its colour, for
// processes that treat the two differently (noise reduction, sharpening).
//
// The transform is the one of Y. Ohta, T. Kanade and T. Sakai, "Color information for region
// segmentation", Computer Graphics and Image Processing 13 (1980), 222-241:
//
//     I1 = (R + G + B) / 3       brightness
//     I2 = (R - B) / 2           red against blue
//     I3 = (2G - R - B) / 4      green against magenta
//
// and its exact inverse
//
//     R = I1 + I2 - 2/3 I3,   G = I1 + 4/3 I3,   B = I1 - I2 - 2/3 I3.
//
// It weights the three channels equally, which suits the linear data of astronomical cameras,
// whose channels have no fixed relation to a display's primaries, and it is linear, so it can be
// applied to linear and stretched data alike. A change of I1 alone changes R, G and B by the same
// amount. The noise of I1 is that of one channel divided by the root of 3 for independent channel
// noise; the noise of I2 and I3 is measured from the image like that of every channel.

#pragma once

namespace starbench::detail {

struct Opponent {
    double i1 = 0.0;
    double i2 = 0.0;
    double i3 = 0.0;
};

struct Rgb {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

[[nodiscard]] inline Opponent to_opponent(double r, double g, double b) noexcept {
    return Opponent{.i1 = (r + g + b) / 3.0, .i2 = (r - b) / 2.0, .i3 = (2.0 * g - r - b) / 4.0};
}

[[nodiscard]] inline Rgb from_opponent(const Opponent& o) noexcept {
    return Rgb{.r = o.i1 + o.i2 - 2.0 / 3.0 * o.i3,
               .g = o.i1 + 4.0 / 3.0 * o.i3,
               .b = o.i1 - o.i2 - 2.0 / 3.0 * o.i3};
}

/// Limits for sharpening I1 alone, in units of its sky noise. The host passes the same limits
/// to every tile. With no measurable noise both are 0 and every positive I1 takes the ratio.
struct BrightnessGuard {
    explicit BrightnessGuard(double sigma) : low(2.0 * sigma), high(6.0 * sigma) {}

    double low;
    double high;
};

/// The share of the ratio in a change of the brightness i1: 0 up to the lower limit, where the
/// change is added to every channel, 1 from the upper one on, a smooth step between them.
[[nodiscard]] inline double ratio_share(double i1, BrightnessGuard guard) noexcept {
    if (!(i1 > guard.low)) {
        return 0.0;
    }
    if (!(i1 < guard.high)) {
        return 1.0;
    }
    const double t = (i1 - guard.low) / (guard.high - guard.low);
    return (t * t) * (3.0 - 2.0 * t);
}

/// Change the mean to changed. In a bright pixel the ratio preserves the colour. Near black
/// dividing by a chance positive I1 can magnify colour noise without limit, so add the change
/// to each channel instead, preserving their differences. Between the limits a smooth step
/// blends the two changes. Multiscale Detail also checks for zero on the plane it decomposed.
[[nodiscard]] inline Rgb with_brightness(double r, double g, double b, double i1, double changed,
                                         BrightnessGuard guard,
                                         bool positive_plane = true) noexcept {
    const double change = changed - i1;
    if (positive_plane && i1 > guard.low && changed > 0.0) {
        const double q = ratio_share(i1, guard);
        if (q < 1.0) {
            const auto channel = [&](double c) { return c + change * ((1.0 - q) + q * c / i1); };
            return Rgb{.r = channel(r), .g = channel(g), .b = channel(b)};
        }
        const double ratio = changed / i1;
        return Rgb{.r = r * ratio, .g = g * ratio, .b = b * ratio};
    }
    return Rgb{.r = r + change, .g = g + change, .b = b + change};
}

} // namespace starbench::detail
