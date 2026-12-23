// SPDX-License-Identifier: GPL-3.0-or-later

// saturation: makes the colours of an RGB image stronger or weaker without changing the
// brightness of any pixel, optionally only for a range of hues and only for a range of
// brightness.
//
// Brightness. Every pixel keeps its luminance with the weights of ITU-R Recommendation BT.709-6,
// "Parameter values for the HDTV standards for production and international programme
// exchange" (2015), item 3.2:
//
//     Y = (0.2126 R + 0.7152 G) + 0.0722 B,
//
// the weights curves and the brightness of the selections use as well. The program has no colour
// management yet, so the primaries of the image are taken to be those of BT.709 (and sRGB). On a
// linear image Y is then the relative luminance; on a stretched image it is the luma of the same
// recommendation, which is what the eye judges as the brightness of the shown pixel closely enough
// for this purpose. Either way a grey pixel R = G = B = v has Y = v, and the weights are positive
// with the sum 1, so Y lies between the smallest and the largest channel of any pixel.
//
// Saturation. A pixel p = (R, G, B) becomes
//
//     p' = Y + k (p - Y)        (each channel: c' = Y + k (c - Y))
//
// the extrapolation away from (k > 1), or the interpolation towards (k < 1), the grey of the same
// luminance, as described by P. Haeberli and D. Voorhies, "Image processing by linear
// interpolation and extrapolation", IRIS Universe 28 (Silicon Graphics, 1994). Because the
// weights add up to 1, Y(p') = Y + k (Y - Y) = Y: the luminance stays (up to the rounding of the
// result to float, below 2^-24 of the largest channel of the result). k = 1 changes nothing, k = 0
// gives the grey (Y, Y, Y), and every other k scales the distance from that grey by k.
//
// Hue. The chroma plane is the plane through the grey axis's normal: with
//
//     a = R - (G + B) / 2,    b = (sqrt(3) / 2) (G - B),
//
// (a, b) is the projection of the pixel onto the plane perpendicular to the grey axis R = G = B,
// its length C = sqrt(a^2 + b^2) the chroma and its angle H = atan2(b, a) the hue. This is the hue
// of the HSI model in R. C. Gonzalez and R. E. Woods, "Digital Image Processing", 3rd ed.,
// Pearson 2008, section 6.2.3, equation 6.2-2: cos H = ((R - G) + (R - B)) / 2 / sqrt((R - G)^2 +
// (R - B)(G - B)) = a / C, with H on the far side (360 - H) where B > G, that is where b < 0. Red
// lies at 0 degrees, yellow at 60, green at 120, cyan at 180, blue at 240 and magenta at 300, the
// hue circle of A. R. Smith, "Color gamut transform pairs", Computer Graphics 12(3) (Proceedings
// of SIGGRAPH 78), 12-19, whose hexcone hue agrees with H at these six colours. Since a and b
// are linear and vanish on greys, p' has the chroma vector k (a, b): the process keeps the hue of
// every pixel (k > 0) and multiplies its chroma by k.
//
// Choosing hues. With the centre hue h0 (unit vector u = (cos h0, sin h0)), the width W and the
// falloff F (degrees), the hue weight is 1 for hues within W / 2 of h0, 0 beyond W / 2 + F (at
// most 180), and falls smoothly between. To stay exact and cheap the weight is computed without
// an angle: with s = a cos h0 + b sin h0 = C cos(H - h0) the quantity
//
//     q = s |s| / C^2 = cos(H - h0) |cos(H - h0)|
//
// (no square root needed) decreases strictly from 1 to -1 as |H - h0| goes from 0 to 180 degrees,
// so the weight is the smoothstep ramp of q from q_out = cos(W/2 + F) |cos(W/2 + F)| up to q_in =
// cos(W/2) |cos(W/2)|; it is a smooth function of the hue and falls monotonically with the
// distance from h0. A width of 360 selects every hue, greys included. Otherwise a grey (C = 0)
// has no hue and gets the weight 0; as the change of a pixel is (k - 1) times its distance from
// grey, a nearly grey pixel whose hue the noise decides changes only by a fraction of its chroma
// either way.
//
// Brightness. The amount A acts fully only between two ranges of luminance:
//
//     shadows:     1 for Y >= L + F_s, else 0 for Y <= L, the smoothstep between;
//     highlights:  (if on) 1 for Y <= H - F_h, else 0 for Y >= H, the smoothstep between
//                  (without a fade a pixel at the limit changes),
//
// which keeps the colour noise of the sky background (where the colour is mostly noise) and the
// cores of stars as they are. The smoothstep is t^2 (3 - 2 t), the cubic Hermite step of D. S.
// Ebert et al., "Texturing and Modeling: A Procedural Approach", chapter 2. The product w of the
// hue weight and the brightness weights gives
//
//     k = 1 + (A - 1) w.
//
// A from 0 to 4: 0 removes all colour, 1 changes nothing, 2 doubles every distance from grey.
// Beyond 4 even faint colour noise becomes garish.
//
// Range. Raising the saturation pushes the strongest channel of a colourful pixel up and the
// weakest down, below 0 for strong colours. Values are not clipped. With "keep within 0 to 1",
// k is lowered for each pixel just as far as needed for no channel to leave the range from
// lo = min(0, R, G, B) to hi = max(1, R, G, B) (the pixel's own values outside 0 to 1 stay
// possible): k <- min(k, (hi - Y) / (c - Y)) for every channel c > Y and min(k, (lo - Y) / (c -
// Y)) for every c < Y, and the results are limited to lo..hi, which only removes the rounding
// error of a channel that reaches its limit. The pixel then keeps its luminance and its hue and
// only gets less saturation than asked for; k < 1 never leaves the range.
//
// Special values. A pixel with a NaN or infinite channel has no luminance and stays as it is,
// all three channels bit for bit; so does a grey pixel (R = G = B, which has no colour to change,
// signed zeros included) and every pixel whose k is exactly 1 (outside the chosen hues or
// brightness, or with amount 1). Results too large for a float become infinite. A mono
// image and an image with two channels have no colour and are left as they are; in an image with
// more than three channels the channels after the third are left as they are.
//
// Computation. Everything is computed in double precision from the float samples and rounded
// once to float. On a GPU device the kernel saturation.comp repeats the same operations in the
// same order with the 64-bit arithmetic of the prelude on the same doubles (the settings
// below, passed bit for bit), so its results are the CPU's bit for bit (tolerance 0). The
// cosines and sines of the hue settings are computed once on the host with std::cos and
// std::sin and passed to both.

#include "gpu/tiled_kernel.h"
#include "kernels/saturation.comp.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "text/number_text.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration saturation_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "saturation";
    declaration.label = "Saturation";
    declaration.summary = "Makes colours stronger or weaker without changing the brightness of "
                          "any pixel, for all hues or a range of them.";
    declaration.description =
        "Moves every pixel away from the grey of the same brightness, or towards it. Amount "
        "says how far: 1 leaves the image as it is, 1.5 makes every colour half as strong "
        "again, 0 turns the image grey. The brightness of each pixel (its luminance by the "
        "weights of ITU-R BT.709) and its hue stay as they are; only the strength of the colour "
        "changes.\n"
        "\n"
        "Use it on the stretched image, after the colour balance and the background are right, "
        "to bring out the colour of nebulae, galaxies and stars. Amounts between 1.2 and 2 are "
        "typical; where the colour becomes blotchy, a little colour noise reduction "
        "afterwards helps.\n"
        "\n"
        "Hue and Hue range limit the change to some colours: a range of 60 degrees around 0 "
        "(red) strengthens the red of hydrogen clouds and leaves blue and green as they are. "
        "Hues are measured on the colour circle, with red at 0 degrees, yellow at 60, green at "
        "120, cyan at 180, blue at 240 and magenta at 300. The effect fades out over Hue falloff "
        "beyond the range. A range of 360 degrees takes every hue.\n"
        "\n"
        "The dark background holds mostly colour noise, which stronger colours would make "
        "blotchy. Pixels darker than Protect shadows below are therefore left as they are, and "
        "the effect grows to its full strength over Shadow fade above it. The default suits a "
        "background at about 0.25, as Auto Stretch leaves it; set the limit to about the "
        "brightness of your background. Protect highlights does the same for the brightest "
        "parts, such as the white cores of stars.\n"
        "\n"
        "Stronger colours can push a channel above 1 or below 0. With Keep within 0 to 1 on, "
        "each such pixel gets only as much more colour as fits, keeping its brightness and hue; "
        "off, the values are kept as they come and are clipped only when the image is shown or "
        "saved as integers. Pixels without a value or with infinite values stay as they are. A "
        "mono image has no colour and is left as it is; in an image with more than three "
        "channels, the channels after the third are left as they are.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every pixel is mapped on its own.
    declaration.pointwise = true;
    // Not a stretch: the luminance of every pixel stays, so the brightness of a linear image
    // stays linear (its colour planes are not scaled by one factor each, however).
    declaration.keeps_linearity = true;
    // Bit-identical results; see saturation.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How strong the colours become: 1 leaves them as they are, above 1 makes "
                    "them stronger (2 doubles every pixel's distance from grey), below 1 weaker, "
                    "0 makes the image grey.",
            .kind = RealParameter{.default_value = 1.5,
                                  .minimum = 0.0,
                                  .maximum = 4.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "hue_centre",
            .label = "Hue",
            .help = "The colour in the middle of the hue range, on the colour circle: 0 red, 60 "
                    "yellow, 120 green, 180 cyan, 240 blue, 300 magenta. Has no effect while "
                    "the hue range is 360.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 360.0,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "degrees",
                                  .decimals = 0},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "hue_width",
            .label = "Hue range",
            .help = "How wide the range of hues around Hue is that changes fully. 360 changes "
                    "every hue; less leaves the other hues as they are. Pure grey has no hue and "
                    "never changes.",
            .kind = RealParameter{.default_value = 360.0,
                                  .minimum = 0.0,
                                  .maximum = 360.0,
                                  .step = 5.0,
                                  .scale = ControlScale::linear,
                                  .unit = "degrees",
                                  .decimals = 0},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "hue_falloff",
            .label = "Hue falloff",
            .help = "Over how many degrees beyond either end of the hue range the effect fades "
                    "out smoothly. 0 gives a sharp edge, which can show as a seam where the hue "
                    "of a nebula passes the end of the range.",
            .kind = RealParameter{.default_value = 30.0,
                                  .minimum = 0.0,
                                  .maximum = 180.0,
                                  .step = 5.0,
                                  .scale = ControlScale::linear,
                                  .unit = "degrees",
                                  .decimals = 0},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "shadow_limit",
            .label = "Protect shadows below",
            .help = "Pixels with a luminance below this stay as they are, so that the "
                    "colour noise of the background does not grow. Set it to about the "
                    "brightness of the background; 0 changes everything brighter than black.",
            .kind = RealParameter{.default_value = 0.25,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "shadow_fade",
            .label = "Shadow fade",
            .help = "Over how wide a range of luminance above the shadow limit the effect grows "
                    "smoothly to its full strength. 0 gives a sharp step.",
            .kind = RealParameter{.default_value = 0.25,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "protect_highlights",
            .label = "Protect highlights",
            .help = "On: the brightest pixels, such as the cores of stars, keep their colour; "
                    "the effect fades out towards the highlight limit. Off: they change like "
                    "the rest.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "highlight_limit",
            .label = "Protect highlights above",
            .help = "With Protect highlights on, pixels with a luminance above this stay "
                    "as they are.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "highlight_fade",
            .label = "Highlight fade",
            .help = "Over how wide a range of luminance below the highlight limit the effect "
                    "fades out smoothly. 0 gives a sharp step.",
            .kind = RealParameter{.default_value = 0.2,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "keep_in_range",
            .label = "Keep within 0 to 1",
            .help = "On: a pixel whose stronger colour would take a channel above 1 or below 0 "
                    "gets only as much more colour as fits, with its brightness and hue kept. "
                    "Off: such values are kept as they come.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
        },
    };
    return declaration;
}

/// Pixels per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 15U;

/// sqrt(3) / 2, rounded to the nearest double: the factor of b in the chroma plane.
constexpr double half_root_three = 0.8660254037844386;

/// The settings of one run, from the parameters, as the CPU and the kernel use them.
struct Settings {
    /// Whether anything changes at all: amount 1 changes no pixel.
    bool changes = false;
    /// A - 1.
    double amount_less_one = 0.0;
    /// Whether the hue weight applies (a hue range below 360 degrees).
    bool hue_selective = false;
    /// cos h0 and sin h0 of the centre hue.
    double hue_cos = 1.0;
    double hue_sin = 0.0;
    /// q at the end of the hue range and at the end of the falloff (see the top of this file).
    double hue_inner = 1.0;
    double hue_outer = -1.0;
    /// The ramp of Y for the shadows: from L to L + F_s.
    double shadow_low = 0.0;
    double shadow_high = 0.0;
    bool protect_highlights = false;
    /// The ramp of -Y for the highlights: from -H to -(H - F_h).
    double highlight_low = 0.0;
    double highlight_high = 0.0;
    bool keep_in_range = true;
};

Settings settings_for(const ParameterSet& parameters) {
    constexpr double degree = std::numbers::pi / 180.0;
    Settings settings;
    const double amount = parameters.real("amount");
    settings.changes = amount != 1.0;
    settings.amount_less_one = amount - 1.0;
    const double width = parameters.real("hue_width");
    settings.hue_selective = width < 360.0;
    const double centre = parameters.real("hue_centre");
    settings.hue_cos = std::cos(centre * degree);
    settings.hue_sin = std::sin(centre * degree);
    const double inner = width / 2.0;
    const double outer = std::min(inner + parameters.real("hue_falloff"), 180.0);
    const double cos_inner = std::cos(inner * degree);
    const double cos_outer = std::cos(outer * degree);
    settings.hue_inner = cos_inner * std::abs(cos_inner);
    settings.hue_outer = cos_outer * std::abs(cos_outer);
    const double shadow = parameters.real("shadow_limit");
    settings.shadow_low = shadow;
    settings.shadow_high = shadow + parameters.real("shadow_fade");
    settings.protect_highlights = parameters.boolean("protect_highlights");
    const double highlight = parameters.real("highlight_limit");
    settings.highlight_low = -highlight;
    settings.highlight_high = -(highlight - parameters.real("highlight_fade"));
    settings.keep_in_range = parameters.boolean("keep_in_range");
    return settings;
}

/// 1 at or above high, else 0 at or below low (so 1 at low = high), and the smoothstep
/// t^2 (3 - 2 t) of t = (v - low) / (high - low) between.
double ramp(double v, double low, double high) {
    if (v >= high) {
        return 1.0;
    }
    if (v <= low) {
        return 0.0;
    }
    const double t = (v - low) / (high - low);
    return t * t * (3.0 - 2.0 * t);
}

/// The hue weight of a pixel with finite channels (see the top of this file).
double hue_weight(const Settings& settings, double r, double g, double b) {
    const double a = r - 0.5 * (g + b);
    const double c = half_root_three * (g - b);
    const double chroma_squared = a * a + c * c;
    if (!(chroma_squared > 0.0)) {
        // Grey: no hue.
        return 0.0;
    }
    const double along = a * settings.hue_cos + c * settings.hue_sin;
    const double q = along * std::abs(along) / chroma_squared;
    return ramp(q, settings.hue_outer, settings.hue_inner);
}

/// The pixel after the process, or nothing if it stays as it is.
std::optional<std::array<double, 3>> saturated(const Settings& settings, double r, double g,
                                               double b) {
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) || (r == g && g == b)) {
        return std::nullopt;
    }
    const double y =
        detail::luminance_red * r + detail::luminance_green * g + detail::luminance_blue * b;
    double weight = ramp(y, settings.shadow_low, settings.shadow_high);
    if (settings.protect_highlights) {
        weight = weight * ramp(-y, settings.highlight_low, settings.highlight_high);
    }
    if (weight == 0.0) {
        return std::nullopt;
    }
    if (settings.hue_selective) {
        weight = weight * hue_weight(settings, r, g, b);
        if (weight == 0.0) {
            return std::nullopt;
        }
    }
    double k = 1.0 + settings.amount_less_one * weight;
    const bool limited = settings.keep_in_range && k > 1.0;
    double low = 0.0;
    double high = 1.0;
    if (limited) {
        low = std::min({0.0, r, g, b});
        high = std::max({1.0, r, g, b});
        for (const double channel : {r, g, b}) {
            const double d = channel - y;
            if (d > 0.0) {
                k = std::min(k, (high - y) / d);
            } else if (d < 0.0) {
                k = std::min(k, (low - y) / d);
            }
        }
    }
    if (k == 1.0) {
        return std::nullopt;
    }
    std::array<double, 3> result{y + k * (r - y), y + k * (g - y), y + k * (b - y)};
    if (limited) {
        // Only the rounding can take a channel beyond its limit, by a few units in the last
        // place; such a channel gets the limit itself (0 rather than -1e-17).
        for (double& channel : result) {
            channel = std::clamp(channel, low, high);
        }
    }
    return result;
}

class Saturation final : public Process {
  public:
    Saturation() : Process(saturation_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const double shadow = parameters.real("shadow_limit");
        const double highlight = parameters.real("highlight_limit");
        if (parameters.boolean("protect_highlights") && !(shadow < highlight)) {
            return "The shadow limit (" + detail::shortest_real_text(shadow) +
                   ") must be below the highlight limit (" + detail::shortest_real_text(highlight) +
                   "), otherwise no pixel changes. Lower the shadow limit, raise the highlight "
                   "limit or switch Protect highlights off.";
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Settings settings = settings_for(parameters);
        // Every sample is written by the loops below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane = input.plane_size();
        const auto copy = [&](std::size_t begin, std::size_t end) {
            // Copied, so that every bit stays (the payload of NaN included).
            std::copy(source.begin() + static_cast<std::ptrdiff_t>(begin),
                      source.begin() + static_cast<std::ptrdiff_t>(end),
                      target.begin() + static_cast<std::ptrdiff_t>(begin));
        };
        if (input.channels() < 3 || !settings.changes) {
            detail::parallel_for(source.size(), block_size, context, copy);
            return output;
        }
        const std::size_t channels = input.channels();
        detail::parallel_for(plane, block_size, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const auto result = saturated(settings, static_cast<double>(source[i]),
                                              static_cast<double>(source[plane + i]),
                                              static_cast<double>(source[2 * plane + i]));
                for (std::size_t c = 0; c < 3; ++c) {
                    target[c * plane + i] =
                        result ? detail::float_result((*result)[c]) : source[c * plane + i];
                }
            }
            // The channels after the third stay as they are.
            for (std::size_t c = 3; c < channels; ++c) {
                copy(c * plane + begin, c * plane + end);
            }
        });
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const Settings settings = settings_for(parameters);
        // The kernel's own parameters, member for member as in saturation.comp.
        struct KernelParameters {
            std::uint32_t form;
            std::uint32_t hue_selective;
            std::uint32_t protect_highlights;
            std::uint32_t keep_in_range;
        };
        const KernelParameters kernel_parameters{
            .form = input.channels() >= 3 && settings.changes ? 1U : 0U,
            .hue_selective = settings.hue_selective ? 1U : 0U,
            .protect_highlights = settings.protect_highlights ? 1U : 0U,
            .keep_in_range = settings.keep_in_range ? 1U : 0U};
        // The doubles at the word offsets of saturation.comp.
        std::vector<std::uint32_t> constants;
        for (const double value :
             {detail::luminance_red, detail::luminance_green, detail::luminance_blue,
              settings.amount_less_one, settings.hue_cos, settings.hue_sin, settings.hue_inner,
              settings.hue_outer, settings.shadow_low, settings.shadow_high, settings.highlight_low,
              settings.highlight_high, half_root_three}) {
            const detail::Float64Words words = detail::float64_words(value);
            constants.push_back(words.low);
            constants.push_back(words.high);
        }
        const std::vector<std::vector<std::byte>> blocks{
            detail::tile_parameters(kernel_parameters)};
        const detail::TileKernel kernel{.name = "saturation",
                                        .source = kernels::saturation,
                                        .margin = 0,
                                        .passes = 1,
                                        .scratch_planes = 0,
                                        .constants = constants};
        return detail::run_tile_kernel(input, kernel, blocks, context);
    }
};

} // namespace

std::unique_ptr<Process> make_saturation() { return std::make_unique<Saturation>(); }

} // namespace starbench::processes
