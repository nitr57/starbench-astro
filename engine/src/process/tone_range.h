// SPDX-License-Identifier: GPL-3.0-or-later

// The limit by tone (starbench/tone_range.h) as the processes compute it: the value of a pixel
// the limits apply to, the weight of that value, and the mix of a result with its input by the
// weight. Range Selection (brightness_selection) takes the value and the weight from here, Curves
// all three; any other pointwise process can take them as well. tone_range.glsl, part of the
// prelude of every tile kernel (gpu/tiled_kernel.h), repeats the value, the weight and the mix
// operation for operation with the 64-bit arithmetic of gpu/float64.glsl, so that a kernel gives
// these bits exactly; only the lightness, which needs the sRGB transfer function and the cube
// root, has no counterpart there.
//
// 1. The value v of a pixel, by the source chosen. For a pixel of three or more channels, of its
//    first three as red, green and blue (r, g, b):
//    - luminance: 0.2126 r + 0.7152 g + 0.0722 b, the weights of Recommendation ITU-R BT.709-6
//      (2015), item 3.2 (processes/brightness.h), summed from the left;
//    - lightness: CIE 1976 L* / 100 of the pixel taken as sRGB-encoded samples, as the colour
//      space lab of split_channels gives it (channels/lightness.h);
//    - red, green, blue: that sample;
//    - maximum, minimum: the largest or smallest of r, g, b (the first of equal ones);
//    - saturation: the saturation of the hexcone model, (max - min) / max, 0 where max <= 0, as
//      the colour space hsv of split_channels gives it (channels/colour_spaces.h).
//    A pixel of one or two channels has one value, its first sample: every source takes that
//    sample, except lightness, which takes the L* / 100 of a grey of that sample, and saturation,
//    which is 0 (a grey has none). A NaN in a sample the source uses gives NaN, and so does any
//    sample that is not finite for the lightness and, in a pixel of three or more channels, for
//    the saturation. The value is computed in double precision and rounded once to a float.
//
// 2. The weight: v limited to 0..1 (b), 1 for lower <= b <= upper, else along the smooth step
//    3 u^2 - 2 u^3 (the cubic Hermite step with zero slope at both ends, which leaves no visible
//    edge: D. S. Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2), u =
//    max(0, 1 - (lower - b) / softness) below the lower limit and max(0, 1 - (b - upper) /
//    softness) above the upper one; softness 0 gives a hard edge. A NaN value gives 0. Range
//    Selection may multiply the weight by b here (Scale by value). Both processes may blur the
//    weights, then limit them to 0..1 and invert if requested. Brush edits apply last.
//
// 3. The mix of a sample x of the input with the sample r of the result by the mixing rule of
//    layers and the selection (starbench/document.h, detail::mix): r where the weight is 1, x
//    where it is 0; in between, for finite samples x + (r - x) w in double precision, rounded
//    once to a float, and NaN and infinities decided without arithmetic. A selection or a layer
//    mask on top mixes the mixed result once more by the same rule, so that the weights multiply.

#pragma once

#include "channels/colour_spaces.h"
#include "channels/lightness.h"
#include "document/mixing.h"
#include "process/float_result.h"
#include "processes/brightness.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>
#include <starbench/tone_range.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::detail {

/// The value the limits apply to; the numbers are those of tone_range.glsl.
enum class RangeSource : std::uint32_t {
    luminance = 0,
    lightness = 1,
    red = 2,
    green = 3,
    blue = 4,
    maximum = 5,
    minimum = 6,
    saturation = 7
};

/// The identifiers of the options of a choice of the source, with their sources.
inline constexpr std::array<std::pair<std::string_view, RangeSource>, 8> range_source_names{{
    {"luminance", RangeSource::luminance},
    {"lightness", RangeSource::lightness},
    {"red", RangeSource::red},
    {"green", RangeSource::green},
    {"blue", RangeSource::blue},
    {"maximum", RangeSource::maximum},
    {"minimum", RangeSource::minimum},
    {"saturation", RangeSource::saturation},
}};

/// The source of an option's identifier; the luminance for an unknown one.
[[nodiscard]] inline RangeSource range_source_named(std::string_view name) noexcept {
    for (const auto& [identifier, source] : range_source_names) {
        if (identifier == name) {
            return source;
        }
    }
    return RangeSource::luminance;
}

/// The options of a choice of the source, in the order of range_source_names, as Range Selection
/// and Curves offer them.
[[nodiscard]] std::vector<ChoiceOption> range_source_options();

/// L* / 100 of a pixel of sRGB-encoded samples, as the colour space lab gives it; NaN for a
/// sample that is not finite.
[[nodiscard]] inline double range_lightness(double red, double green, double blue) {
    if (!std::isfinite(red) || !std::isfinite(green) || !std::isfinite(blue)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return (116.0 * lab_f(pixel_luminance(red, green, blue)) - 16.0) / 100.0;
}

/// The value of a pixel (step 1 above) from its samples, one or the first three of a colour
/// image, before it is rounded to a float.
[[nodiscard]] inline double range_value(RangeSource source, std::span<const double> samples) {
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();
    if (samples.size() < 3) {
        const double sample = samples[0];
        switch (source) {
        case RangeSource::lightness:
            return range_lightness(sample, sample, sample);
        case RangeSource::saturation:
            return std::isnan(sample) ? nan : 0.0;
        default:
            return sample;
        }
    }
    const double r = samples[0];
    const double g = samples[1];
    const double b = samples[2];
    const bool has_nan = std::isnan(r) || std::isnan(g) || std::isnan(b);
    switch (source) {
    case RangeSource::luminance:
        return luminance_red * r + luminance_green * g + luminance_blue * b;
    case RangeSource::lightness:
        return range_lightness(r, g, b);
    case RangeSource::red:
        return r;
    case RangeSource::green:
        return g;
    case RangeSource::blue:
        return b;
    case RangeSource::maximum:
        return has_nan ? nan : std::max({r, g, b});
    case RangeSource::minimum:
        return has_nan ? nan : std::min({r, g, b});
    case RangeSource::saturation:
        if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
            return nan;
        }
        return hsv_from_rgb(r, g, b)[1];
    }
    return nan;
}

/// The value of pixel i of an image, rounded to a float: of its first sample for an image of one
/// or two channels, of its first three otherwise.
[[nodiscard]] inline float range_value_at(RangeSource source, const Image& image, std::size_t i) {
    const std::size_t channels = image.channels() >= 3 ? 3 : 1;
    std::array<double, 3> samples{};
    for (std::size_t c = 0; c < channels; ++c) {
        samples[c] = static_cast<double>(image.plane(c)[i]);
    }
    return float_result(range_value(source, {samples.data(), channels}));
}

/// 3 u^2 - 2 u^3 for u in 0..1.
[[nodiscard]] inline double smooth_step(double u) { return u * u * (3.0 - 2.0 * u); }

/// The weight of a value before the blur of Range Selection (step 2 above, without Invert),
/// rounded to a float; with screening multiplied by the value limited to 0..1.
struct ToneBand {
    double lower = 0.0;
    double upper = 1.0;
    double softness = 0.0;
    bool screening = false;

    [[nodiscard]] float operator()(double value) const {
        double weight = 0.0;
        if (!std::isnan(value)) {
            const double b = std::clamp(value, 0.0, 1.0);
            if (b >= lower && b <= upper) {
                weight = 1.0;
            } else if (softness > 0.0 && b < lower) {
                weight = smooth_step(std::max(0.0, 1.0 - (lower - b) / softness));
            } else if (softness > 0.0) {
                weight = smooth_step(std::max(0.0, 1.0 - (b - upper) / softness));
            }
            if (screening) {
                weight *= b;
            }
        }
        return static_cast<float>(weight);
    }
};

/// A weight limited to 0..1 and, with invert, inverted (1 - w): the last step before
/// brush strokes.
[[nodiscard]] inline float finished_weight(float sample, bool invert) {
    const float weight = std::clamp(sample, 0.0F, 1.0F);
    return invert ? static_cast<float>(1.0 - static_cast<double>(weight)) : weight;
}

/// The weight of a value in a range (steps 2 and 3 above): that of Range Selection without
/// Scale by value and blur.
[[nodiscard]] inline float range_weight(const ToneRange& range, double value) {
    const ToneBand band{
        .lower = range.lower, .upper = range.upper, .softness = range.softness, .screening = false};
    return finished_weight(band(value), range.invert);
}

/// A sample of the input mixed with that of the result by the weight (step 3 above).
[[nodiscard]] inline float range_mix(float input, float result, float weight) {
    return mix(input, result, static_cast<double>(weight));
}

/// Blur automatic weights in image space before inversion and manual corrections.
void finish_range_mask(Image& mask, double blur, bool invert, const ExecutionContext& context);

/// Mixes every sample of the result of a pointwise process with the same sample of its input by
/// the weight of the input's pixel in the range, in place. The two images have one size and the
/// same channels. With no limits, strokes edit an all-white mask.
void apply_tone_range(const Image& input, Image& result, RangeSource source, const ToneRange& range,
                      const ExecutionContext& context, std::string_view strokes = {});

} // namespace starbench::detail
