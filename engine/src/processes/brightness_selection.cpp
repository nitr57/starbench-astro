// SPDX-License-Identifier: GPL-3.0-or-later

// brightness_selection (shown as Range Selection): selects the pixels whose value lies between a
// lower and an upper limit, with soft transitions at the limits. The value is the luminance, the
// lightness, a channel, the brightest or darkest channel or the saturation of the pixel.
//
// Method (Starbench's own, a soft band-pass on the value). The value of step 1 on the samples,
// the weight of step 2 and Invert are computed by process/tone_range.h, which the Range of Curves
// shares, so that the same numbers give the same weights there:
//
// 1. The value v of each pixel, by the source chosen. For an image with three or more channels,
//    of its first three as red, green and blue (r, g, b):
//    - luminance: 0.2126 r + 0.7152 g + 0.0722 b, the weights of Recommendation ITU-R BT.709-6
//      (2015), item 3.2 (processes/brightness.h);
//    - lightness: CIE 1976 L* / 100 of the pixel taken as sRGB-encoded samples, as the colour
//      space lab of split_channels gives it (channels/lightness.h: decoded with the sRGB transfer
//      function, Y of the BT.709 weights, L* = 116 f(Y) - 16);
//    - red, green, blue: that sample;
//    - maximum, minimum: the largest or smallest of r, g, b;
//    - saturation: the saturation of the hexcone model, (max - min) / max, 0 where max <= 0, as
//      the colour space hsv of split_channels gives it (channels/colour_spaces.h).
//    An image with one or two channels has one value per pixel, its first sample: every source
//    takes that sample, except lightness, which takes the L* / 100 of a grey of that sample, and
//    saturation, which is 0 (a grey has none). The value is computed in double precision and
//    rounded once to a float. With "stretched" brightness, each channel first goes through the
//    display stretch that the engine suggests for the image (starbench/display.h,
//    suggest_display_transfers, the rule of auto_stretch with linked channels), so that the limits
//    refer to the image as it shows on the screen with the display stretch on; an image that is
//    stretched already gets no transfer from that rule and is measured as it is. v is then
//    limited to 0..1: higher values count as 1, lower ones as 0.
//
// 2. The weight is 1 for lower <= v <= upper and falls to 0 over the softness below the lower
//    and above the upper limit, along the smooth step 3 u^2 - 2 u^3 (the cubic Hermite step with
//    zero slope at both ends, which leaves no visible edge in the weights), u running from 1 at
//    the limit to 0 at the softness beyond it. Softness 0 gives a hard edge. A lower limit of 0
//    or an upper limit of 1 has no transition on that side, since no value lies beyond it.
//
// 3. Optionally the weight is multiplied by v ("Scale by value"), so that within the range the
//    selection follows the values of the image.
//
// 4. Optionally the weights are blurred with a Gaussian (multiscale/plane_filters.h,
//    gaussian_kernel, mirror rule at the borders), which softens the edges in space as the
//    softness does in value; then limited to 0..1 against the rounding of the blur and
//    optionally inverted (1 - w).
//
// 5. Brush strokes painted on the mask change the weights last (starbench/mask_brush.h).
//
// Special values: a pixel whose value is NaN gets the weight 0 (it is not selected; with Invert,
// 1). A NaN in a channel the source uses gives NaN, and so does any sample that is not finite for
// the lightness and, in a colour image, for the saturation, which leave it undefined. Other
// infinite values count as 0 or 1 like any value beyond the range. A display stretch that changes
// something ("stretched" brightness) has turned infinite samples into 0 or 1 before. The result is
// a single-channel image of weights from 0 to 1.

#include "process/float_result.h"
#include "process/parallel.h"
#include "process/tone_range.h"
#include "processes/brightness.h"
#include "processes/midtone_transfer.h"
#include "text/number_text.h"

#include <starbench/display.h>
#include <starbench/mask_brush.h>
#include <starbench/process.h>
#include <starbench/selection_curve.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

/// Smallest blur that is not 0, in pixels: the smallest radius of a Gaussian blur.
constexpr double smallest_blur = 0.3;

ProcessDeclaration brightness_selection_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "brightness_selection";
    declaration.label = "Range Selection";
    declaration.summary = "Selects the pixels whose brightness, colour channel or saturation lies "
                          "between two limits, with soft edges.";
    declaration.description =
        "Makes a selection from a range of values of the image: pixels whose value lies between "
        "Lower limit and Upper limit are selected fully, pixels just outside them partly, along a "
        "soft transition as wide as Softness, and all others not at all. Use it to protect the "
        "dark background while you sharpen or brighten the object (select from about the "
        "background level upwards), or to protect bright cores and stars while you stretch or "
        "reduce noise (select the background and faint parts, or select the bright parts and "
        "invert).\n"
        "\n"
        "Select by chooses the value: the luminance (the default), the lightness, one colour "
        "channel, the brightest or the darkest channel, or the saturation, which selects the "
        "coloured parts of a colour image and leaves the grey ones. With Measured on set to As "
        "shown stretched (the default), the value is measured as the image looks with the "
        "display stretch, so the limits mean the same on a linear and on a stretched image: 0 is "
        "black on the screen, 1 white. With Sample values, the limits apply to the samples as "
        "they are, which in a linear image are mostly close to 0.\n"
        "\n"
        "Scale by value multiplies the selection by the value, so that within the range brighter "
        "(or more saturated) pixels are selected more. Blur softens the edges of the selection in "
        "space, Invert selects the opposite. Applied as a plain process (on the command line or "
        "in Python), the result is the selection itself as a grey image: white is selected, "
        "black is not.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it makes a selection.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    declaration.makes_selection = true;
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "source",
            .label = "Select by",
            .help = "The value of each pixel that the limits apply to. A grey image has one value "
                    "per pixel, which every choice takes, except Saturation (0 for grey).",
            .kind = ChoiceParameter{.options = detail::range_source_options(),
                                    .default_value = "luminance"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "lower",
            .label = "Lower limit",
            .help = "Pixels with at least this value are selected (0 is black, 1 white). Raise it "
                    "above the background to select only the object and the stars.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "upper",
            .label = "Upper limit",
            .help = "Pixels with at most this value are selected. Lower it to leave out the "
                    "brightest parts, such as star cores.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "softness",
            .label = "Softness",
            .help = "Width of the soft transition beyond each limit, in the same units as the "
                    "limits: pixels this much below the lower limit (or above the upper) are no "
                    "longer selected. 0 gives a hard edge.",
            .kind = RealParameter{.default_value = 0.1,
                                  .minimum = 0.0,
                                  .maximum = 0.5,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "screening",
            .label = "Scale by value",
            .help = "Multiplies the selection by the value of each pixel, so that within the "
                    "range brighter pixels are selected more and the selection follows the "
                    "image's own shading.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "blur",
            .label = "Blur",
            .help = "Blurs the selection with a Gaussian of this radius in pixels, which "
                    "softens its edges in the image. 0 (the default) does not blur; otherwise "
                    "it must be at least 0.3.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 50.0,
                                  .step = 0.5,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 1,
                                  .minimum_positive = smallest_blur},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "invert",
            .label = "Invert",
            .help = "Selects everything except the pixels between the limits.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "brightness",
            .label = "Measured on",
            .help = "Whether the value is measured on the image as it looks with the display "
                    "stretch or on its samples as they are.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = "stretched",
                                                         .label = "As shown stretched",
                                                         .help = "As the image looks with the "
                                                                 "display stretch: the same for "
                                                                 "linear and stretched images."},
                                            ChoiceOption{.identifier = "samples",
                                                         .label = "Sample values",
                                                         .help = "The samples as they are."},
                                        },
                                    .default_value = "stretched"},
            .advanced = true,
        },
        mask_strokes_parameter(),
    };
    return declaration;
}

/// Samples per block of the loops over the plane.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// The settings of the weights, before the blur (process/tone_range.h).
detail::ToneBand band_of(const ParameterSet& parameters) {
    return detail::ToneBand{.lower = parameters.real("lower"),
                            .upper = parameters.real("upper"),
                            .softness = parameters.real("softness"),
                            .screening = parameters.boolean("screening")};
}

/// The values of step 1, before they are limited to 0..1. Of the progress of the context, the
/// statistics of the display stretch take the first 0.3 (if measured as stretched) and the values
/// the share of the rest.
std::vector<float> measured_values(const Image& input, const ParameterSet& parameters,
                                   const ExecutionContext& context, double share) {
    const bool stretched = parameters.choice("brightness") == "stretched";
    const detail::RangeSource source = detail::range_source_named(parameters.choice("source"));

    // The display stretch of the image, if any, which measures the channels shown alone.
    std::vector<detail::MidtoneTransfer> transfers;
    if (stretched) {
        const auto statistics = image_statistics(input, context.part(0.0, 0.3));
        for (const DisplayTransfer& transfer : suggest_display_transfers(statistics)) {
            transfers.emplace_back(transfer.black, transfer.midtone, transfer.white);
        }
    }
    const bool transferred =
        std::any_of(transfers.begin(), transfers.end(), [](const auto& transfer) {
            return !(transfer == detail::MidtoneTransfer(0.0, 0.5, 1.0));
        });
    const ExecutionContext rest = context.part(stretched ? 0.3 : 0.0, 1.0).part(0.0, share);
    const auto transfer = [&](std::size_t channel, float sample) {
        // An image with two channels has one transfer.
        return transfers[std::min(channel, transfers.size() - 1)](sample);
    };
    if (source == detail::RangeSource::luminance) {
        // The brightness of processes/brightness.h, as before there were other sources.
        return transferred ? detail::brightness_plane(input, rest, transfer)
                           : detail::brightness_plane(input, rest);
    }
    const std::size_t count = input.plane_size();
    const std::size_t channels = input.channels() >= 3 ? 3 : 1;
    std::vector<float> plane(count);
    detail::parallel_for(count, samples_per_block, rest, [&](std::size_t begin, std::size_t end) {
        std::array<double, 3> samples{};
        for (std::size_t i = begin; i < end; ++i) {
            for (std::size_t c = 0; c < channels; ++c) {
                const float sample = input.plane(c)[i];
                samples[c] = static_cast<double>(transferred ? transfer(c, sample) : sample);
            }
            plane[i] =
                detail::float_result(detail::range_value(source, {samples.data(), channels}));
        }
    });
    return plane;
}

class BrightnessSelection final : public Process {
  public:
    BrightnessSelection() : Process(brightness_selection_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const double lower = parameters.real("lower");
        const double upper = parameters.real("upper");
        if (lower > upper) {
            return "Lower limit (" + detail::shortest_real_text(lower) +
                   ") must not be above Upper limit (" + detail::shortest_real_text(upper) + ").";
        }
        return mask_strokes_problem(parameters.text(mask_strokes_key));
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const double blur = parameters.real("blur");
        const bool invert = parameters.boolean("invert");
        const bool stretched = parameters.choice("brightness") == "stretched";
        const detail::ToneBand band = band_of(parameters);

        const auto& strokes = parameters.text(mask_strokes_key);
        const auto automatic = context.part(0.0, strokes.empty() ? 1.0 : 0.85);
        std::vector<float> values = measured_values(input, parameters, automatic, 0.3);
        const ExecutionContext rest = automatic.part(stretched ? 0.3 : 0.0, 1.0);

        Image output = Image::uninitialized(input.width(), input.height(), 1);
        output.metadata() = input.metadata();
        const auto target = output.plane(0);
        detail::parallel_for(target.size(), samples_per_block, rest.part(0.3, 0.5),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     target[i] = band(static_cast<double>(values[i]));
                                 }
                             });
        values = {};
        detail::finish_range_mask(output, blur, invert, rest.part(0.5, 1.0));
        if (!strokes.empty()) {
            paint_mask_strokes(output, read_mask_strokes(strokes), context.part(0.85, 1.0));
        }
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_brightness_selection() {
    return std::make_unique<BrightnessSelection>();
}

} // namespace starbench::processes

namespace starbench {

Image range_selection_values(const Image& image, const ParameterSet& parameters,
                             const ExecutionContext& context) {
    // Reading the parameters fails first for a set of another process.
    (void)parameters.choice("source");
    (void)parameters.choice("brightness");
    std::vector<float> values = processes::measured_values(image, parameters, context, 1.0);
    Image result = Image::uninitialized(image.width(), image.height(), 1);
    result.metadata() = image.metadata();
    std::copy(values.begin(), values.end(), result.plane(0).begin());
    return result;
}

std::vector<double> range_selection_weights(const ParameterSet& parameters,
                                            std::span<const double> values) {
    const detail::ToneBand band = processes::band_of(parameters);
    const bool invert = parameters.boolean("invert");
    std::vector<double> weights;
    weights.reserve(values.size());
    for (const double value : values) {
        weights.push_back(static_cast<double>(detail::finished_weight(band(value), invert)));
    }
    return weights;
}

} // namespace starbench
