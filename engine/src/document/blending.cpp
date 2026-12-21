// SPDX-License-Identifier: GPL-3.0-or-later

// The blend modes of layers. Provenance: the formulas are those of the section "Blending" of the
// W3C specification "Compositing and Blending Level 1" (Candidate Recommendation of 13 January
// 2015, whose formulas the Candidate Recommendation Draft of 21 March 2024 keeps), implemented
// here from their mathematical statement in the specification, in our own words: multiply,
// screen, overlay, soft light, hard light, darken, lighten, colour dodge, colour burn, difference
// and exclusion as separable modes, hue, saturation, colour and luminosity as non-separable ones
// (the specification's "hue", "saturation", "color" and "luminosity", with its procedures for
// setting a saturation and a luminance and clipping a colour). We differ from it on purpose in
// four places, which starbench/layer.h and starbench/document.h describe: the luminance has the
// weights of ITU-R BT.709-6 that the engine uses everywhere, the clipping range is widened to the
// samples of the two pixels where they lie outside 0 to 1 (linear data is never clipped), colour
// dodge and colour burn are capped at the black and white of the sample below (min(0, b) and
// max(1, b)) instead of 0 and 1, and non-finite samples follow the engine's rules. Add, subtract
// and divide are the plain sum, difference and quotient.
//
// Linear burn, linear light, vivid light and pin light are not in the specification. They are
// compositions of its modes and of add, as the published documentation of another
// implementation describes them in words (burning and dodging by a layer above or below mid
// grey); their formulas were checked against the layer modes of GIMP (GPL-3.0-or-later,
// app/operations/layer-modes/gimpoperationlayermode-blend.c, https://gitlab.gnome.org/GNOME/gimp)
// and the composite functions of Krita (LGPL-2.1-or-later,
// libs/pigment/compositeops/KoCompositeOpFunctions.h, https://invent.kde.org/graphics/krita),
// which agree with each other up to clipping the result into 0 to 1 and dividing by 0; vivid
// light takes the burn for s <= 1/2 as GIMP does (both halves give b at 1/2). No code was taken
// from either. The rules beyond 0 to 1 and at the poles are ours.

#include "document/blending.h"

#include "process/float_result.h"
#include "process/parallel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace starbench::detail {

namespace {

/// Pixels per block of the parallel loop, as for mixing.
constexpr std::size_t pixels_per_block = std::size_t{1} << 15U;

/// A blended sample computed in double precision, rounded once. A NaN made here comes from
/// infinite samples (infinity minus infinity, zero times infinity): it becomes the same quiet NaN
/// on every platform.
float rounded(double value) noexcept {
    if (std::isnan(value)) {
        return std::numeric_limits<float>::quiet_NaN();
    }
    return float_result(value);
}

double screen(double b, double s) noexcept { return (b + s) - b * s; }

double hard_light(double b, double s) noexcept {
    return s <= 0.5 ? b * (2.0 * s) : screen(b, 2.0 * s - 1.0);
}

double soft_light(double b, double s) noexcept {
    if (s <= 0.5) {
        return b - (1.0 - 2.0 * s) * b * (1.0 - b);
    }
    const double d = b <= 0.25 ? ((16.0 * b - 12.0) * b + 4.0) * b : std::sqrt(b);
    return b + (2.0 * s - 1.0) * (d - b);
}

/// The value kept between low and high; NaN if any of the three is NaN.
double between(double value, double low, double high) noexcept {
    if (std::isnan(value) || std::isnan(low) || std::isnan(high)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return value < low ? low : (value > high ? high : value);
}

/// The black and the white of a sample below for the dodge and burn family: 0 and 1, widened to
/// the sample where it lies outside them.
double black_of(double b) noexcept { return b < 0.0 ? b : 0.0; }
double white_of(double b) noexcept { return b > 1.0 ? b : 1.0; }

double colour_dodge(double b, double s) noexcept {
    if (b == 0.0) {
        return b;
    }
    if (s >= 1.0) {
        // The limit of b / (1 - s) for s towards 1 from below.
        return b > 0.0 ? white_of(b) : b;
    }
    return between(b / (1.0 - s), black_of(b), white_of(b));
}

double colour_burn(double b, double s) noexcept {
    if (b == 1.0) {
        return b;
    }
    if (s <= 0.0) {
        // The limit of 1 - (1 - b) / s for s towards 0 from above.
        return b < 1.0 ? black_of(b) : b;
    }
    // 1 - (1 - b) / s, written so that s = 1 gives b exactly; an infinite s gives 1 as the
    // plain form does.
    const double burnt = std::isinf(s) ? 1.0 - (1.0 - b) / s : (b - (1.0 - s)) / s;
    return between(burnt, black_of(b), white_of(b));
}

/// b kept between black + d and white + d, d = (2 s - 1) (white - black): for b from 0 to 1
/// between 2 s - 1 and 2 s, and for s = 1/2 between black and white, which hold b.
double pin_light(double b, double s) noexcept {
    const double black = black_of(b);
    const double white = white_of(b);
    const double shift = (2.0 * s - 1.0) * (white - black);
    return between(b, black + shift, white + shift);
}

/// The blended sample of a mode for one channel: b below, s the layer.
template <BlendMode mode> float blended(float below, float layer) noexcept {
    if constexpr (mode == BlendMode::normal || mode == BlendMode::luminosity) {
        return layer;
    } else if constexpr (mode == BlendMode::colour || mode == BlendMode::hue ||
                         mode == BlendMode::saturation) {
        return below;
    } else {
        if (std::isnan(layer)) {
            return layer;
        }
        if (std::isnan(below)) {
            return below;
        }
        if constexpr (mode == BlendMode::darken) {
            return layer < below ? layer : below;
        } else if constexpr (mode == BlendMode::lighten) {
            return layer > below ? layer : below;
        } else {
            const double b = below;
            const double s = layer;
            if constexpr (mode == BlendMode::multiply) {
                return rounded(b * s);
            } else if constexpr (mode == BlendMode::screen) {
                return rounded(screen(b, s));
            } else if constexpr (mode == BlendMode::overlay) {
                return rounded(hard_light(s, b));
            } else if constexpr (mode == BlendMode::soft_light) {
                return rounded(soft_light(b, s));
            } else if constexpr (mode == BlendMode::hard_light) {
                return rounded(hard_light(b, s));
            } else if constexpr (mode == BlendMode::add) {
                return rounded(b + s);
            } else if constexpr (mode == BlendMode::subtract) {
                return rounded(b - s);
            } else if constexpr (mode == BlendMode::divide) {
                // IEEE 754 division: by +-0 an infinity of the sign of the quotient (0 / 0 is
                // NaN), by an infinity 0 of that sign (infinity / infinity is NaN).
                return rounded(b / s);
            } else if constexpr (mode == BlendMode::difference) {
                return rounded(std::abs(b - s));
            } else if constexpr (mode == BlendMode::exclusion) {
                return rounded((b + s) - 2.0 * b * s);
            } else if constexpr (mode == BlendMode::linear_burn) {
                return rounded(b + (s - 1.0));
            } else if constexpr (mode == BlendMode::linear_light) {
                return rounded(b + (2.0 * s - 1.0));
            } else if constexpr (mode == BlendMode::colour_dodge) {
                return rounded(colour_dodge(b, s));
            } else if constexpr (mode == BlendMode::colour_burn) {
                return rounded(colour_burn(b, s));
            } else if constexpr (mode == BlendMode::vivid_light) {
                return rounded(s <= 0.5 ? colour_burn(b, 2.0 * s) : colour_dodge(b, 2.0 * s - 1.0));
            } else {
                static_assert(mode == BlendMode::pin_light);
                return rounded(pin_light(b, s));
            }
        }
    }
}

template <BlendMode mode>
void blend_channels(const float* below, const float* above, float* out, std::size_t plane_size,
                    std::size_t channels, const MixWeights& weights,
                    const ExecutionContext& context) {
    parallel_for(plane_size, pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const std::size_t offset = channel * plane_size;
            for (std::size_t pixel = begin; pixel < end; ++pixel) {
                const std::size_t i = offset + pixel;
                const float lower = below == nullptr ? 0.0F : below[i];
                out[i] = mix(lower, blended<mode>(lower, above[i]), weights.at(pixel));
            }
        }
    });
}

double luminance(const std::array<double, 3>& pixel) noexcept {
    return 0.2126 * pixel[0] + 0.7152 * pixel[1] + 0.0722 * pixel[2];
}

std::array<double, 3> widened(const std::array<float, 3>& pixel) noexcept {
    return {static_cast<double>(pixel[0]), static_cast<double>(pixel[1]),
            static_cast<double>(pixel[2])};
}

/// The pixel with the same hue at a saturation (max - min) of saturation and a smallest channel
/// of 0: the channels keep their order and the middle one its place between the others. A grey
/// pixel, which has no hue, gives black.
std::array<double, 3> with_saturation(const std::array<double, 3>& pixel,
                                      double saturation) noexcept {
    const double darkest = std::min({pixel[0], pixel[1], pixel[2]});
    const double brightest = std::max({pixel[0], pixel[1], pixel[2]});
    std::array<double, 3> result{};
    if (!(brightest > darkest)) {
        return result;
    }
    for (std::size_t c = 0; c < 3; ++c) {
        if (pixel[c] == brightest) {
            result[c] = saturation;
        } else if (pixel[c] != darkest) {
            result[c] = (pixel[c] - darkest) * saturation / (brightest - darkest);
        }
    }
    return result;
}

/// The saturation of a pixel: its brightest channel minus its darkest.
double saturation_of(const std::array<double, 3>& pixel) noexcept {
    return std::max({pixel[0], pixel[1], pixel[2]}) - std::min({pixel[0], pixel[1], pixel[2]});
}

bool by_pixel(BlendMode mode) noexcept {
    return mode == BlendMode::colour || mode == BlendMode::luminosity || mode == BlendMode::hue ||
           mode == BlendMode::saturation;
}

void blend_colour_pixels(const float* below, const float* above, float* out, std::size_t plane_size,
                         BlendMode mode, const MixWeights& weights,
                         const ExecutionContext& context) {
    parallel_for(plane_size, pixels_per_block, context, [&](std::size_t begin, std::size_t end) {
        for (std::size_t pixel = begin; pixel < end; ++pixel) {
            std::array<float, 3> lower{};
            std::array<float, 3> upper{};
            for (std::size_t c = 0; c < 3; ++c) {
                lower[c] = below == nullptr ? 0.0F : below[c * plane_size + pixel];
                upper[c] = above[c * plane_size + pixel];
            }
            const std::array<float, 3> result = blend_colour_pixel(mode, lower, upper);
            const double weight = weights.at(pixel);
            for (std::size_t c = 0; c < 3; ++c) {
                out[c * plane_size + pixel] = mix(lower[c], result[c], weight);
            }
        }
    });
}

} // namespace

float blend_sample(BlendMode mode, float below, float layer) noexcept {
    switch (mode) {
    case BlendMode::normal:
        return blended<BlendMode::normal>(below, layer);
    case BlendMode::multiply:
        return blended<BlendMode::multiply>(below, layer);
    case BlendMode::screen:
        return blended<BlendMode::screen>(below, layer);
    case BlendMode::overlay:
        return blended<BlendMode::overlay>(below, layer);
    case BlendMode::soft_light:
        return blended<BlendMode::soft_light>(below, layer);
    case BlendMode::hard_light:
        return blended<BlendMode::hard_light>(below, layer);
    case BlendMode::darken:
        return blended<BlendMode::darken>(below, layer);
    case BlendMode::lighten:
        return blended<BlendMode::lighten>(below, layer);
    case BlendMode::add:
        return blended<BlendMode::add>(below, layer);
    case BlendMode::subtract:
        return blended<BlendMode::subtract>(below, layer);
    case BlendMode::divide:
        return blended<BlendMode::divide>(below, layer);
    case BlendMode::difference:
        return blended<BlendMode::difference>(below, layer);
    case BlendMode::colour:
        return blended<BlendMode::colour>(below, layer);
    case BlendMode::luminosity:
        return blended<BlendMode::luminosity>(below, layer);
    case BlendMode::colour_dodge:
        return blended<BlendMode::colour_dodge>(below, layer);
    case BlendMode::colour_burn:
        return blended<BlendMode::colour_burn>(below, layer);
    case BlendMode::linear_burn:
        return blended<BlendMode::linear_burn>(below, layer);
    case BlendMode::linear_light:
        return blended<BlendMode::linear_light>(below, layer);
    case BlendMode::vivid_light:
        return blended<BlendMode::vivid_light>(below, layer);
    case BlendMode::pin_light:
        return blended<BlendMode::pin_light>(below, layer);
    case BlendMode::exclusion:
        return blended<BlendMode::exclusion>(below, layer);
    case BlendMode::hue:
        return blended<BlendMode::hue>(below, layer);
    case BlendMode::saturation:
        return blended<BlendMode::saturation>(below, layer);
    }
    return layer;
}

std::array<float, 3> blend_colour_pixel(BlendMode mode, const std::array<float, 3>& below,
                                        const std::array<float, 3>& layer) noexcept {
    if (!by_pixel(mode)) {
        return {blend_sample(mode, below[0], layer[0]), blend_sample(mode, below[1], layer[1]),
                blend_sample(mode, below[2], layer[2])};
    }
    // The range the result is kept in: 0 to 1, widened to the samples of both pixels.
    double low = 0.0;
    double high = 1.0;
    for (std::size_t c = 0; c < 3; ++c) {
        if (!std::isfinite(below[c]) || !std::isfinite(layer[c])) {
            // No luminance: each channel as a grey image.
            return mode == BlendMode::luminosity ? layer : below;
        }
        low = std::min({low, static_cast<double>(below[c]), static_cast<double>(layer[c])});
        high = std::max({high, static_cast<double>(below[c]), static_cast<double>(layer[c])});
    }
    // The source gives the hue (and for colour and luminosity the saturation), shifted to the
    // target luminance below.
    const std::array<double, 3> lower = widened(below);
    const std::array<double, 3> upper = widened(layer);
    std::array<double, 3> source{};
    double target = luminance(lower);
    switch (mode) {
    case BlendMode::colour:
        source = upper;
        break;
    case BlendMode::luminosity:
        source = lower;
        target = luminance(upper);
        break;
    case BlendMode::hue:
        source = with_saturation(upper, saturation_of(lower));
        break;
    default:
        source = with_saturation(lower, saturation_of(upper));
        break;
    }
    const double shift = target - luminance(source);
    std::array<double, 3> result{};
    for (std::size_t c = 0; c < 3; ++c) {
        result[c] = source[c] + shift;
    }
    const double darkest = std::min({result[0], result[1], result[2]});
    const double brightest = std::max({result[0], result[1], result[2]});
    // A uniform shift takes the pixel out of the range on one side at most (the saturation that
    // hue and saturation set is that of one of the two pixels, so it fits the range). Towards
    // the grey of the target luminance just far enough: the luminance stays, the saturation
    // drops. Rounding may leave a channel a little outside the range; it is put on the limit.
    const auto towards_grey = [&](double factor) {
        for (double& value : result) {
            value = std::clamp(target + (value - target) * factor, low, high);
        }
    };
    if (darkest < low) {
        towards_grey(target > low ? (target - low) / (target - darkest) : 0.0);
    } else if (brightest > high) {
        towards_grey(target < high ? (high - target) / (brightest - target) : 0.0);
    }
    return {static_cast<float>(result[0]), static_cast<float>(result[1]),
            static_cast<float>(result[2])};
}

void blend_images(const float* below, const float* above, float* out, std::size_t plane_size,
                  std::size_t channels, BlendMode mode, const MixWeights& weights,
                  const ExecutionContext& context) {
    const auto run = [&](auto kernel) {
        kernel(below, above, out, plane_size, channels, weights, context);
    };
    switch (mode) {
    case BlendMode::normal:
        mix_images(below, above, out, plane_size, channels, weights, context);
        return;
    case BlendMode::multiply:
        run(blend_channels<BlendMode::multiply>);
        return;
    case BlendMode::screen:
        run(blend_channels<BlendMode::screen>);
        return;
    case BlendMode::overlay:
        run(blend_channels<BlendMode::overlay>);
        return;
    case BlendMode::soft_light:
        run(blend_channels<BlendMode::soft_light>);
        return;
    case BlendMode::hard_light:
        run(blend_channels<BlendMode::hard_light>);
        return;
    case BlendMode::darken:
        run(blend_channels<BlendMode::darken>);
        return;
    case BlendMode::lighten:
        run(blend_channels<BlendMode::lighten>);
        return;
    case BlendMode::add:
        run(blend_channels<BlendMode::add>);
        return;
    case BlendMode::subtract:
        run(blend_channels<BlendMode::subtract>);
        return;
    case BlendMode::divide:
        run(blend_channels<BlendMode::divide>);
        return;
    case BlendMode::difference:
        run(blend_channels<BlendMode::difference>);
        return;
    case BlendMode::colour_dodge:
        run(blend_channels<BlendMode::colour_dodge>);
        return;
    case BlendMode::colour_burn:
        run(blend_channels<BlendMode::colour_burn>);
        return;
    case BlendMode::linear_burn:
        run(blend_channels<BlendMode::linear_burn>);
        return;
    case BlendMode::linear_light:
        run(blend_channels<BlendMode::linear_light>);
        return;
    case BlendMode::vivid_light:
        run(blend_channels<BlendMode::vivid_light>);
        return;
    case BlendMode::pin_light:
        run(blend_channels<BlendMode::pin_light>);
        return;
    case BlendMode::exclusion:
        run(blend_channels<BlendMode::exclusion>);
        return;
    case BlendMode::colour:
    case BlendMode::hue:
    case BlendMode::saturation:
        // Grey channels keep what lies below them.
        if (channels == 3) {
            blend_colour_pixels(below, above, out, plane_size, mode, weights, context);
        } else {
            run(blend_channels<BlendMode::colour>);
        }
        return;
    case BlendMode::luminosity:
        if (channels == 3) {
            blend_colour_pixels(below, above, out, plane_size, mode, weights, context);
        } else {
            run(blend_channels<BlendMode::luminosity>);
        }
        return;
    }
    mix_images(below, above, out, plane_size, channels, weights, context);
}

} // namespace starbench::detail
