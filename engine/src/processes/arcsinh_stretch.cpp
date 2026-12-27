// SPDX-License-Identifier: GPL-3.0-or-later

// arcsinh_stretch: black point and an inverse hyperbolic sine stretch that can keep the colour of
// every pixel, with settings that it can find from the image, a choice of the brightness, bright
// colours that can turn white and a mix with the stretch of each channel on its own.
//
// Sources:
// - The stretch: R. Lupton et al., "Preparing Red-Green-Blue Images from CCD Data", PASP 116
//   (2004) 133; what is used from it is described at the class Stretch below.
// - The strength found for a background target (bisection), the black point from the sky, the
//   highlights that turn white (the colour ratios mixed towards grey with the weight L^p of the
//   stretched brightness L) and the mix of the colour-keeping result with the stretch of each
//   channel (with the weight amount * L^falloff): method after VeraLux HyperMetric Stretch 1.5.2
//   by Riccardo Paterniti (GPL-3.0-or-later), https://gitlab.com/free-astro/siril-scripts. It is
//   written here from the description of that method, not translated from the script, and it
//   differs from it: the black point is the median of the sky less a number of noise widths
//   measured on the darker half of the sky's samples (the script takes the left flank of the
//   histogram's peak), it is the lowest of the channels' own black points, the strength is the s of
//   Lupton's curve without the script's offset, and the overflow rule of Lupton et al. below stays
//   in force after the highlights turn white. The default of the number of noise widths, 2.8, is
//   the default Auto Stretch has for the same setting; auto_stretch.cpp names the documentation
//   that one is taken from.
// - Measuring the noise on the darker half: after Statistical Stretch of Seti Astro Suite Pro by
//   Franklin Marek (GPL-3.0), https://github.com/setiastro/setiastrosuitepro; the noise width
//   itself is Starbench's own (sky_measure.h). No code was taken.
// - The weights of the luminance: ITU-R Recommendation BT.709, the coefficients of Y.

#include "gpu/tiled_kernel.h"
#include "kernels/arcsinh_stretch.comp.h"
#include "process/credits.h"
#include "process/parallel.h"
#include "statistics_range.h"
#include "text/number_text.h"

#include <starbench/gpu.h>
#include <starbench/process.h>
#include <starbench/statistics.h>
#include <starbench/stretch_curve.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

constexpr const char* colour_group = "Colour";

/// Largest difference between a sample of the CPU result and of the GPU result; derived in
/// arcsinh_stretch.comp.
constexpr double gpu_tolerance = 1.2e-7;

ProcessDeclaration arcsinh_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "arcsinh_stretch";
    declaration.label = "Arcsinh Stretch";
    declaration.summary = "Brightens faint signal strongly and compresses bright parts with an "
                          "inverse hyperbolic sine curve, while keeping the colour of stars and "
                          "nebulae.";
    declaration.description =
        "Makes a linear image, as it comes from stacking, visible in two steps. First the black "
        "point is subtracted: values at or below it become black, and the values above it are "
        "spread so that white stays white. Then an inverse hyperbolic sine (arcsinh) curve "
        "brightens the image. The curve is nearly a straight line for the faintest values, so "
        "faint signal is lifted by a constant factor and keeps its shape, and it bends into a "
        "logarithm for brighter values, so bright parts such as galaxy cores and stars are "
        "compressed instead of burnt out. Black stays black and white stays white.\n"
        "\n"
        "In a colour image the curve is normally applied to the brightness of each pixel, the "
        "mean of its channels, and all channels of the pixel are multiplied by the same factor. "
        "The ratios between the channels, and with them the colour, stay as they were, so stars "
        "keep their colour instead of turning white. Where that would make a channel brighter "
        "than white, the whole pixel is darkened until its brightest channel is white, which "
        "again keeps the colour. Switch off \"Keep colour\" to stretch every channel on its own "
        "instead; this saturates bright parts towards white, as most stretches do. Images with "
        "any number of channels are handled the same way; with one channel both modes give the "
        "same result.\n"
        "\n"
        "The process can find its own settings. With Strength from \"Background target\" it "
        "chooses the strength whose curve takes the median brightness of the image, after the "
        "black point, to the target; with Black point from \"Sky background\" it puts the black "
        "point "
        "a few noise widths (Shadow clipping) below the sky. Both measure the whole image "
        "before the stretch, round what they find to the decimals of Strength and Black point "
        "and say what they found. In the program the buttons \"Black point\" and \"Strength\" "
        "below the histogram fill in the same values, so that they can be seen and changed.\n"
        "\n"
        "Under Colour: the brightness can be the luminance of BT.709 instead of the mean; "
        "the brightest parts can turn white instead of keeping a colour that would clip "
        "(Highlights); and the colour-keeping result can be mixed with the stretch of each "
        "channel on its own (Colour keeping), more so in the shadows with Shadow falloff, which "
        "calms colour noise in the background. Their defaults give the result the process has "
        "always given.\n"
        "\n"
        "The method is the one of Lupton et al. (2004), \"Preparing Red-Green-Blue Images from "
        "CCD Data\"; the automatic settings, the white highlights and the mix follow the method "
        "of VeraLux HyperMetric Stretch by Riccardo Paterniti. Pixels without a value stay "
        "without a value.";
    declaration.credits = {
        detail::veralux_credit(CreditKind::method, "VeraLux HyperMetric Stretch",
                               "automatic settings, white highlights and mix"),
        detail::seti_astro_suite_pro_credit(CreditKind::idea, "Statistical Stretch",
                                            "noise of the sky from the darker half")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every pixel is mapped on its own, unless a setting is found from the image.
    declaration.pointwise = true;
    declaration.measures_image_when = {
        ParameterCondition{.parameter = "strength_from", .options = {"background"}},
        ParameterCondition{.parameter = "black_point_from", .options = {"sky"}},
    };
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    declaration.assumes_unit_range = true;
    // The settings are found on the CPU; the device applies the stretch.
    declaration.gpu = GpuImplementation{.tolerance = gpu_tolerance};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "strength_from",
            .label = "Strength from",
            .help = "Given value: Strength is used as it is. Background target: the strength is "
                    "found from the image, so that the curve takes its median brightness after "
                    "the black point to Background target; the value found is reported. The "
                    "median of the result can lie beside the target in a colour image: below it "
                    "where strong colours are darkened at white, and on either side where the "
                    "channels are stretched on their own.",
            .kind = ChoiceParameter{.options = {{.identifier = "given",
                                                 .label = "Given value",
                                                 .help = "Strength is used as it is."},
                                                {.identifier = "background",
                                                 .label = "Background target",
                                                 .help = "The strength whose curve takes the "
                                                         "median brightness to Background "
                                                         "target."}},
                                    .default_value = "given"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "background_target",
            .label = "Background target",
            .help = "Brightness the background should have after the stretch, from 0 (black) to "
                    "1 (white): the median brightness after the black point, leaving out pixels "
                    "at 0 or below (empty borders). For Strength from Background target and the "
                    "button Strength below the histogram. 0.15 leaves room for curves.",
            .kind = RealParameter{.default_value = 0.15,
                                  .minimum = 0.01,
                                  .maximum = 0.5,
                                  .step = 0.005,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            // Used with a given strength too: by the button Strength of the program.
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "strength",
            .label = "Strength",
            .help = "How strongly faint parts are brightened. The faintest values become about "
                    "19 times brighter at 100, 130 times at 1000 and 1000 times at 10000, while "
                    "bright parts are compressed so that white stays white. A linear image "
                    "straight from stacking typically needs between about 50 and 5000; the "
                    "darker its background, the more. Small values change little; at the "
                    "minimum the curve is a straight line and only the black point and the "
                    "clipping at white change the image.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.001,
                                  .maximum = 100000.0,
                                  .step = 0.001,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
            .used_when = ParameterCondition{.parameter = "strength_from", .options = {"given"}},
        },
        ParameterDeclaration{
            .identifier = "black_point_from",
            .label = "Black point from",
            .help = "Given value: Black point is used as it is. Sky background: the black point "
                    "is found from the image, Shadow clipping noise widths below the sky "
                    "background of the darkest channel; the value found is reported.",
            .kind = ChoiceParameter{.options = {{.identifier = "given",
                                                 .label = "Given value",
                                                 .help = "Black point is used as it is."},
                                                {.identifier = "sky",
                                                 .label = "Sky background",
                                                 .help = "A few noise widths below the sky "
                                                         "background."}},
                                    .default_value = "given"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "shadow_clipping",
            .label = "Shadow clipping",
            .help = "How many noise widths below the sky background the black point found from "
                    "the image lies. The noise width is measured on the darker half of the sky's "
                    "samples, which stars and nebulae hardly change; the lowest channel decides. "
                    "Smaller values clip more of the dark noise, larger ones leave a greyer "
                    "background.",
            .kind = RealParameter{.default_value = 2.8,
                                  .minimum = 0.5,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "black_point",
            .label = "Black point",
            .help = "Brightness that becomes pure black, subtracted before the stretch. "
                    "Everything at or below it is clipped to black. Set it just below the "
                    "darkest part of the sky background, not into it, or faint detail is lost; "
                    "a black point slightly too low leaves a grey background that the stretch "
                    "brightens too. 0 keeps all dark values.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 0.99,
                                  .step = 0.0001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 7},
            .advanced = false,
            .used_when = ParameterCondition{.parameter = "black_point_from", .options = {"given"}},
        },
        ParameterDeclaration{
            .identifier = "keep_colour",
            .label = "Keep colour",
            .help = "On: every channel of a pixel is brightened by the same factor, taken from "
                    "its brightness, so colours stay as they are and stars keep their "
                    "colour. Off: every channel is stretched on its own, which turns bright, "
                    "colourful parts paler and saturated stars white; of the other settings under "
                    "Colour only Brightness then has an effect, on what Background target "
                    "measures. Has no effect on images with one channel.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
            .group = colour_group,
        },
        ParameterDeclaration{
            .identifier = "brightness",
            .label = "Brightness",
            .help = "The brightness of a pixel that the curve stretches and that Background "
                    "target measures. Mean: the mean of the channels. Luminance: the weighted "
                    "sum 0.2126 red + 0.7152 green + 0.0722 blue of BT.709, which follows the "
                    "eye; blue stars then become brighter than with the mean. Images with other "
                    "than three channels always use the mean.",
            .kind = ChoiceParameter{.options = {{.identifier = "mean",
                                                 .label = "Mean of the channels",
                                                 .help = "Every channel counts the same."},
                                                {.identifier = "luminance",
                                                 .label = "Luminance (BT.709)",
                                                 .help = "Red, green and blue weighted as the "
                                                         "eye sees them."}},
                                    .default_value = "mean"},
            .advanced = true,
            .group = colour_group,
        },
        ParameterDeclaration{
            .identifier = "highlights",
            .label = "Highlights",
            .help = "Keep colour: bright parts keep their colour up to white, and a pixel whose "
                    "brightest channel would pass white is darkened as a whole. Turn white: as "
                    "the stretched brightness L approaches 1, the colour fades towards a grey of "
                    "the same brightness, by the share L to the power Whitening power, so that "
                    "the cores of bright stars end white instead of in a strong, clipped colour.",
            .kind = ChoiceParameter{.options = {{.identifier = "keep_colour",
                                                 .label = "Keep colour",
                                                 .help = "The colour is kept up to white."},
                                                {.identifier = "white",
                                                 .label = "Turn white",
                                                 .help = "The brightest parts fade to white."}},
                                    .default_value = "keep_colour"},
            .advanced = true,
            .group = colour_group,
        },
        ParameterDeclaration{
            .identifier = "whitening_power",
            .label = "Whitening power",
            .help = "How close to white the colour starts to fade, with Highlights Turn white: "
                    "the share of grey is the stretched brightness to this power. At 5 a pixel "
                    "of brightness 0.5 loses 3 % of its colour, one of 0.9 more than half; "
                    "larger values keep the colour closer to white.",
            .kind = RealParameter{.default_value = 5.0,
                                  .minimum = 1.0,
                                  .maximum = 20.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = true,
            .used_when = ParameterCondition{.parameter = "highlights", .options = {"white"}},
            .group = colour_group,
        },
        ParameterDeclaration{
            .identifier = "colour_keeping",
            .label = "Colour keeping",
            .help = "Mixes the colour-keeping result with the stretch of each channel on its "
                    "own: 1 keeps the colour fully, 0 gives the stretch of each channel, as with "
                    "Keep colour off. Values in between soften strong colours.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
            .group = colour_group,
        },
        ParameterDeclaration{
            .identifier = "shadow_falloff",
            .label = "Shadow falloff",
            .help = "Weakens Colour keeping in the dark parts: its share is Colour keeping times "
                    "the stretched brightness to this power, so that the background moves "
                    "towards the stretch of each channel, which calms its colour noise. 0 keeps "
                    "the same share everywhere.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 3.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
            .group = colour_group,
        },
    };
    return declaration;
}

/// Samples (per channel) or pixels (colour mode) per block of the parallel loop: large enough
/// that handing out blocks costs nothing measurable, small enough for frequent progress reports
/// and a quick reaction to cancellation.
constexpr std::size_t block_size = std::size_t{1} << 16U;

/// The weights of BT.709 luminance (ITU-R BT.709-6, item 3.2, the coefficients of E'Y), for
/// images with three channels.
constexpr std::array<double, 3> luminance_weights{0.2126, 0.7152, 0.0722};

/// Share of the progress range taken by finding the settings, where they are found.
constexpr double settings_share = 0.5;

/// The stretch of Lupton et al. (2004) with its parameters, in double precision.
///
/// Source: R. Lupton, M. R. Blanton, G. Fekete, D. W. Hogg, W. O'Mullane, A. Szalay, N. Wherry,
/// "Preparing Red-Green-Blue Images from CCD Data", PASP 116:133-137 (2004), arXiv
/// astro-ph/0312483. Used from it:
///
/// - Equation 1, the usual mapping of one channel, f(x) = F(x - m) / F(M - m) between the
///   minimum m and the maximum M shown, with the arcsinh form of F given after equation 2,
///   F(x) = asinh(x / beta) (beta, the softening parameter, sets where the curve changes from
///   linear to logarithmic). Here m is the black point, M = 1, and the strength is
///   s = (M - m) / beta, so that with x = (v - m) / (1 - m)
///
///       f(x) = asinh(s x) / asinh(s),      f(0) = 0, f(1) = 1.
///
///   For s -> 0 this tends to x (asinh(t) = t - t^3/6 + ...; the largest deviation on 0..1 is
///   about s^2 / (9 sqrt(3)), below 1e-7 for s <= 0.001, the minimum of the parameter, so the
///   stretch reaches the identity continuously, to float precision).
///
/// - Equation 2, the colour-preserving mapping: with the intensity I = (r + g + b) / 3,
///   R = r f(I) / I, G = g f(I) / I, B = b f(I) / I. Every channel is multiplied by the same
///   factor k = f(I) / I, so the ratios between the channels are kept. A footnote allows another
///   measure of I; with n channels the mean of the n channels is used here, which is the paper's
///   I for n = 3, or the luminance of BT.709 for three channels.
///
/// - The rule after equation 2 for values beyond the display range: if max(R, G, B) > 1, R, G
///   and B are divided by that maximum; if I = 0, R = G = B = 0. In the paper's words, "the
///   intensity is clipped at unity, but the color is correct". This rule is used unchanged; it
///   is what keeps the colour of star cores, which the per-channel clipping of equation 1 turns
///   white.
///
/// arcsinh_stretch.comp repeats these operations on a GPU device; its asinh agrees with the one
/// here to a unit in the last place of a double.
class Stretch {
  public:
    Stretch(double strength, double black_point)
        : strength_(strength), black_(black_point), range_(1.0 - black_point),
          // The same function as for the samples, so that f(1) = 1 exactly.
          asinh_strength_(asinh(strength)) {}

    /// The sample after the black point is subtracted and the result rescaled so that 1 stays 1:
    /// x = (v - m) / (1 - m). Negative results become 0; NaN stays NaN. Values above 1 are kept;
    /// infinity becomes the largest float, so that the colour mode can still compute ratios.
    [[nodiscard]] double normalised(float value) const {
        // The division (not a multiplication by the reciprocal) gives exactly 1 for v = 1.
        double x = (static_cast<double>(value) - black_) / range_;
        // NaN fails both comparisons and stays NaN.
        x = x < 0.0 ? 0.0 : x;
        x = x > largest ? largest : x;
        return x;
    }

    /// f(x) for 0 <= x <= 1.
    [[nodiscard]] double curve(double x) const {
        // The division (not a multiplication by the reciprocal) gives exactly 1 for x = 1.
        return asinh(strength_ * x) / asinh_strength_;
    }

    /// k = f(I) / I for an intensity I > 0 (I may exceed 1).
    [[nodiscard]] double factor(double intensity) const {
        return asinh(strength_ * intensity) / (intensity * asinh_strength_);
    }

    [[nodiscard]] double strength() const noexcept { return strength_; }
    [[nodiscard]] double black() const noexcept { return black_; }
    [[nodiscard]] double range() const noexcept { return range_; }
    [[nodiscard]] double asinh_strength() const noexcept { return asinh_strength_; }

    /// asinh(t) for t >= 0.
    ///
    /// For t >= 1/16 the definition asinh(t) = ln(t + sqrt(t^2 + 1)) is used: it costs a third of
    /// std::asinh here, and its rounding error (a few units of 1e-16 absolute, so below 1e-14
    /// relative for t >= 1/16) is far below the precision of the float result. t^2 stays finite
    /// because t <= 1e5 * 3.4e38. For smaller t the logarithm of a number close to 1 would lose
    /// relative precision, and std::asinh, accurate for all t, is used. NaN takes the second
    /// branch and stays NaN.
    [[nodiscard]] static double asinh(double t) {
        if (t >= 0.0625) {
            return std::log(t + std::sqrt(t * t + 1.0));
        }
        return std::asinh(t);
    }

  private:
    /// Inputs of the colour mode are clipped to this, so that the products below stay finite.
    static constexpr double largest = std::numeric_limits<float>::max();

    double strength_;
    double black_;
    double range_;
    double asinh_strength_;
};

/// How the colour mode treats a pixel, beyond the stretch: the weights of the brightness, the
/// highlights that turn white and the mix with the stretch of each channel.
///
/// With the stretched brightness L = f(I) = k I of a pixel (k the factor of equation 2), its
/// colour-keeping channels c_i = k x_i, and w = min(L, 1)^p (p the whitening power; w = 0 with
/// Highlights Keep colour), the channels become (1 - w) c_i + w L: the colour moves towards the
/// grey of the same brightness, entirely at L = 1. Lupton's rule then divides the pixel by its
/// brightest channel if that is above 1. With g = amount * min(L, 1)^falloff the result is
/// g (that) + (1 - g) f(min(x_i, 1)), the stretch of each channel on its own; g = 1 and g = 0 give
/// the two results exactly.
struct ColourTreatment {
    /// The weight of each channel in the brightness; empty for the mean of the channels.
    std::vector<double> weights;
    /// The whitening power p; nothing for highlights that keep their colour.
    std::optional<double> whitening;
    double amount = 1.0;
    double falloff = 0.0;

    [[nodiscard]] bool mixes() const noexcept { return amount < 1.0 || falloff > 0.0; }
};

ColourTreatment colour_treatment(const ParameterSet& parameters, std::size_t channels) {
    ColourTreatment treatment;
    if (parameters.choice("brightness") == "luminance" && channels == luminance_weights.size()) {
        treatment.weights.assign(luminance_weights.begin(), luminance_weights.end());
    }
    if (parameters.choice("highlights") == "white") {
        treatment.whitening = parameters.real("whitening_power");
    }
    treatment.amount = parameters.real("colour_keeping");
    treatment.falloff = parameters.real("shadow_falloff");
    return treatment;
}

/// The brightness of a pixel from its values: the mean of the values that are not NaN, or their
/// weighted sum divided by the sum of their weights; 0 if every value is NaN. The mean is
/// computed as the first version of the process computed it.
double brightness(std::span<const double> values, std::span<const double> weights) {
    double sum = 0.0;
    double total = 0.0;
    std::size_t count = 0;
    for (std::size_t c = 0; c < values.size(); ++c) {
        if (std::isnan(values[c])) {
            continue;
        }
        if (weights.empty()) {
            sum += values[c];
        } else {
            sum += weights[c] * values[c];
            total += weights[c];
        }
        ++count;
    }
    if (count == 0) {
        return 0.0;
    }
    return weights.empty() ? sum / static_cast<double>(count) : sum / total;
}

/// The median of the finite samples of a plane, as image_statistics takes it: the middle value,
/// or the mean of the two middle values; NaN without any.
double finite_median(std::span<const float> samples, const ExecutionContext& context) {
    // Each pass over the samples reports its own part of the progress.
    const std::size_t count = detail::finite_count(samples, context.part(0.0, 1.0 / 3.0));
    if (count == 0) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const double upper = detail::finite_sample_at_rank(samples, count, count / 2,
                                                       context.part(1.0 / 3.0, 2.0 / 3.0));
    if (count % 2 == 1) {
        return upper;
    }
    return (detail::finite_sample_at_rank(samples, count, count / 2 - 1,
                                          context.part(2.0 / 3.0, 1.0)) +
            upper) /
           2.0;
}

/// The value rounded to the given number of decimals.
double rounded_to(double value, int decimals) {
    const double scale = std::pow(10.0, decimals);
    return std::round(value * scale) / scale;
}

int decimals_of(const ParameterSet& parameters, std::string_view identifier) {
    return std::get<RealParameter>(parameters.declaration().find_parameter(identifier)->kind)
        .decimals;
}

/// "red channel", "channel 2" and so on, for messages.
std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 3) {
        constexpr std::array<const char*, 3> names{"red", "green", "blue"};
        return std::string(names[channel]) + " channel";
    }
    return "channel " + std::to_string(channel + 1);
}

/// The black point from the sky: for each channel, its median m over the finite samples above 0
/// and the median q of those at or below m; the noise width 1.4826 (m - q) (the MAD of the darker
/// half, which for normally distributed noise is the MAD of all); the black point m - k times
/// that, or 0 where the noise width is 0 (a constant channel, or coarse steps), as m itself would
/// make half of the sky black. The lowest over the channels, at least 0, rounded to the decimals
/// of the parameter.
double sky_black_point(const Image& input, const ParameterSet& parameters,
                       std::vector<std::string>& notes, const ExecutionContext& context) {
    const double clipping = parameters.real("shadow_clipping");
    const std::size_t channels = input.channels();
    std::vector<float> samples(input.plane_size());
    std::optional<double> lowest;
    for (std::size_t c = 0; c < channels; ++c) {
        const auto share = static_cast<double>(channels);
        const ExecutionContext part =
            context.part(static_cast<double>(c) / share, static_cast<double>(c + 1) / share);
        const auto plane = input.plane(c);
        constexpr float nan = std::numeric_limits<float>::quiet_NaN();
        std::transform(plane.begin(), plane.end(), samples.begin(),
                       [](float v) { return v > 0.0F ? v : nan; });
        const double median = finite_median(samples, part.part(0.0, 0.5));
        if (std::isnan(median)) {
            continue;
        }
        std::transform(samples.begin(), samples.end(), samples.begin(),
                       [median](float v) { return static_cast<double>(v) <= median ? v : nan; });
        const double darker = finite_median(samples, part.part(0.5, 1.0));
        const double width = mad_to_standard_deviation * (median - darker);
        const double black = width > 0.0 ? median - clipping * width : 0.0;
        if (channels > 1) {
            notes.push_back("Arcsinh Stretch: the sky of the " + channel_name(c, channels) +
                            " is " + detail::shortest_real_text(median) +
                            " with a noise width of " + detail::shortest_real_text(width) + ".");
        }
        lowest = lowest ? std::min(*lowest, black) : black;
    }
    context.report_progress(1.0);
    if (!lowest) {
        notes.push_back("Arcsinh Stretch: the image has no sample above 0, so the black point "
                        "found from the sky is 0.");
        return 0.0;
    }
    const double maximum =
        std::get<RealParameter>(parameters.declaration().find_parameter("black_point")->kind)
            .maximum;
    const double black = std::clamp(
        rounded_to(std::max(0.0, *lowest), decimals_of(parameters, "black_point")), 0.0, maximum);
    notes.push_back("Arcsinh Stretch: black point " + detail::shortest_real_text(black) +
                    ", found from the sky background.");
    return black;
}

/// The strength for which f(m) = target, by bisection on its logarithm within the range of the
/// parameter, rounded to the decimals of the parameter. f(m) = asinh(s m) / asinh(s) rises with s
/// for 0 < m < 1, from m at s -> 0 to 1.
double strength_for(double median, double target, const ParameterSet& parameters,
                    std::vector<std::string>& notes) {
    const auto& range =
        std::get<RealParameter>(parameters.declaration().find_parameter("strength")->kind);
    const auto reached = [median](double s) {
        return Stretch::asinh(s * median) / Stretch::asinh(s);
    };
    if (reached(range.minimum) >= target) {
        notes.push_back("Arcsinh Stretch: the background (" + detail::shortest_real_text(median) +
                        " after the black point) is already at or above the target, so the "
                        "smallest strength is used.");
        return range.minimum;
    }
    if (reached(range.maximum) < target) {
        notes.push_back("Arcsinh Stretch: even the largest strength brings the background only "
                        "to " +
                        detail::shortest_real_text(reached(range.maximum)) + "; it is used.");
        return range.maximum;
    }
    double low = std::log(range.minimum);
    double high = std::log(range.maximum);
    for (int i = 0; i < 200; ++i) {
        const double middle = (low + high) / 2.0;
        if (middle <= low || middle >= high) {
            break;
        }
        (reached(std::exp(middle)) < target ? low : high) = middle;
    }
    const double strength =
        std::clamp(rounded_to(std::exp(high), decimals_of(parameters, "strength")), range.minimum,
                   range.maximum);
    notes.push_back("Arcsinh Stretch: strength " + detail::shortest_real_text(strength) +
                    ", whose curve takes the background to " +
                    detail::shortest_real_text(reached(strength)) + ".");
    return strength;
}

/// The median brightness after the black point of the pixels whose brightness before it is
/// above 0, with the weights of the colour mode.
double median_brightness(const Image& input, double black, std::span<const double> weights,
                         const ExecutionContext& context) {
    const std::size_t channels = input.channels();
    const Stretch normalising(1.0, black);
    std::vector<std::span<const float>> sources;
    for (std::size_t c = 0; c < channels; ++c) {
        sources.push_back(input.plane(c));
    }
    std::vector<float> values(input.plane_size());
    detail::parallel_for(values.size(), block_size, context.part(0.0, 0.5),
                         [&](std::size_t begin, std::size_t end) {
                             std::vector<double> raw(channels);
                             std::vector<double> x(channels);
                             for (std::size_t i = begin; i < end; ++i) {
                                 for (std::size_t c = 0; c < channels; ++c) {
                                     raw[c] = static_cast<double>(sources[c][i]);
                                     x[c] = normalising.normalised(sources[c][i]);
                                 }
                                 const bool counted = brightness(raw, weights) > 0.0;
                                 values[i] = counted ? static_cast<float>(brightness(x, weights))
                                                     : std::numeric_limits<float>::quiet_NaN();
                             }
                         });
    return finite_median(values, context.part(0.5, 1.0));
}

/// The black point and strength the process uses for the image: the given ones, or those found
/// from it.
ArcsinhSettings settings_for(const Image& input, const ParameterSet& parameters,
                             const ExecutionContext& context) {
    ArcsinhSettings settings;
    const bool find_black = parameters.choice("black_point_from") == "sky";
    const bool find_strength = parameters.choice("strength_from") == "background";
    const double black_share = find_black && find_strength ? 0.5 : 1.0;
    settings.black_point = find_black ? sky_black_point(input, parameters, settings.notes,
                                                        context.part(0.0, black_share))
                                      : parameters.real("black_point");
    if (!find_strength) {
        settings.strength = parameters.real("strength");
        return settings;
    }
    const ColourTreatment treatment = colour_treatment(parameters, input.channels());
    const double median = median_brightness(input, settings.black_point, treatment.weights,
                                            context.part(find_black ? black_share : 0.0, 1.0));
    if (std::isnan(median)) {
        throw ProcessError("Arcsinh Stretch: no pixel of the image is brighter than 0, so there "
                           "is no background to bring to the target.");
    }
    if (!(median > 0.0)) {
        throw ProcessError("Arcsinh Stretch: the median brightness of the image is at or below "
                           "the black point (" +
                           detail::shortest_real_text(settings.black_point) +
                           "), so no strength can bring it to the target. " +
                           (find_black
                                ? "Choose \"Given value\" for \"Black point from\" and set a "
                                  "lower black point."
                                : "Lower the black point, or take it from the sky background."));
    }
    settings.strength =
        strength_for(median, parameters.real("background_target"), parameters, settings.notes);
    return settings;
}

class ArcsinhStretch final : public Process {
  public:
    ArcsinhStretch() : Process(arcsinh_stretch_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const auto [stretch, rest] = found_stretch(input, parameters, context);
        // Every sample is written by one of the loops below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();

        // With one channel, equation 2 reduces to equation 1 followed by clipping at 1; the
        // per-channel loop computes exactly that.
        if (!parameters.boolean("keep_colour") || input.channels() == 1) {
            stretch_channels(input, output, stretch, rest);
        } else {
            stretch_keeping_colour(input, output, stretch,
                                   colour_treatment(parameters, input.channels()), rest);
        }
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const GpuDeviceInfo& info = context.gpu.device->info();
        if (!info.float64) {
            context.report_caution("Arcsinh Stretch ran on the processor: the GPU device " +
                                   info.name +
                                   " has no 64-bit floating point with rounding to nearest in "
                                   "its kernels, which the process needs.");
            context.report_processor();
            return compute(input, parameters, context);
        }
        if (input.channels() > gpu_channels) {
            context.report_caution("Arcsinh Stretch: the GPU device computes images of at most " +
                                   std::to_string(gpu_channels) + " channels; this one has " +
                                   std::to_string(input.channels()) +
                                   ", so it runs on the processor.");
            context.report_processor();
            return compute(input, parameters, context);
        }
        const auto [stretch, rest] = found_stretch(input, parameters, context);
        const bool colour = parameters.boolean("keep_colour") && input.channels() > 1;
        const ColourTreatment treatment = colour_treatment(parameters, input.channels());

        // The doubles of the constant buffer, member for member as in arcsinh_stretch.comp.
        std::vector<double> doubles{stretch.strength(),
                                    stretch.black(),
                                    stretch.range(),
                                    stretch.asinh_strength(),
                                    treatment.whitening.value_or(0.0),
                                    treatment.amount,
                                    treatment.falloff};
        for (std::size_t c = 0; c < gpu_channels; ++c) {
            doubles.push_back(c < treatment.weights.size() ? treatment.weights[c] : 0.0);
        }
        std::vector<std::uint32_t> constants;
        for (const double value : doubles) {
            const detail::Float64Words words = detail::float64_words(value);
            constants.push_back(words.low);
            constants.push_back(words.high);
        }
        // The kernel is compiled for the settings, so that it holds only what they need, and has
        // no parameters of its own beside the header.
        const auto define = [](const char* name, bool on) {
            return std::string("#define ") + name + (on ? " 1\n" : " 0\n");
        };
        const std::string defines =
            define("ARCSINH_COLOUR", colour) +
            define("ARCSINH_WEIGHTED", !treatment.weights.empty()) +
            define("ARCSINH_WHITENING", treatment.whitening.has_value()) +
            define("ARCSINH_MIXES", treatment.mixes()) +
            define("ARCSINH_FALLOFF", treatment.falloff > 0.0);
        const std::array variants{detail::TilePass{.defines = defines}};
        const std::vector<std::vector<std::byte>> blocks(1);
        const detail::TileKernel kernel{.name = "arcsinh_stretch",
                                        .source = kernels::arcsinh_stretch,
                                        .margin = 0,
                                        .passes = 1,
                                        .scratch_planes = 0,
                                        .constants = constants,
                                        .variants = variants};
        return detail::run_tile_kernel(input, kernel, blocks, rest);
    }

  private:
    /// Most channels the kernel computes; images with more run on the CPU.
    static constexpr std::size_t gpu_channels = 4;

    /// The stretch with the settings for the image, found from it where the parameters say so
    /// (their messages reported), and the context for the rest of the work.
    static std::pair<Stretch, ExecutionContext> found_stretch(const Image& input,
                                                              const ParameterSet& parameters,
                                                              const ExecutionContext& context) {
        const bool finds = parameters.choice("black_point_from") == "sky" ||
                           parameters.choice("strength_from") == "background";
        const ArcsinhSettings settings =
            settings_for(input, parameters, context.part(0.0, finds ? settings_share : 0.0));
        for (const std::string& note : settings.notes) {
            context.report_message(note);
        }
        return {Stretch(settings.strength, settings.black_point),
                finds ? context.part(settings_share, 1.0) : context};
    }

    /// Equation 1 on every sample on its own. Values above 1 are clipped to 1 first, so the
    /// result stays within 0..1.
    static void stretch_channels(const Image& input, Image& output, const Stretch& stretch,
                                 const ExecutionContext& context) {
        const auto source = input.samples();
        const auto target = output.samples();
        detail::parallel_for(source.size(), block_size, context,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     double x = stretch.normalised(source[i]);
                                     x = x > 1.0 ? 1.0 : x;
                                     target[i] = static_cast<float>(stretch.curve(x));
                                 }
                             });
    }

    /// Equation 2 with the clipping rule that follows it, for any number of channels, with the
    /// treatment of ColourTreatment. Channels without a value (NaN) stay NaN and are left out of
    /// the intensity and of the maximum, so that the other channels of the pixel keep defined
    /// values.
    static void stretch_keeping_colour(const Image& input, Image& output, const Stretch& stretch,
                                       const ColourTreatment& treatment,
                                       const ExecutionContext& context) {
        const std::size_t channels = input.channels();
        std::vector<std::span<const float>> sources;
        std::vector<std::span<float>> targets;
        for (std::size_t c = 0; c < channels; ++c) {
            sources.push_back(input.plane(c));
            targets.push_back(output.plane(c));
        }

        detail::parallel_for(
            input.plane_size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                // Normalised values of one pixel and their results; reused for every pixel of
                // the block.
                std::vector<double> x(channels);
                std::vector<double> y(channels);
                for (std::size_t i = begin; i < end; ++i) {
                    for (std::size_t c = 0; c < channels; ++c) {
                        x[c] = stretch.normalised(sources[c][i]);
                    }
                    const double intensity = brightness(x, treatment.weights);
                    // I = 0 means that every channel with a value is 0; the paper sets the
                    // result to 0, which the factor 0 does (and avoids 0/0).
                    const double k = intensity > 0.0 ? stretch.factor(intensity) : 0.0;
                    // The stretched brightness f(I); above 1 where I is.
                    const double stretched = k * intensity;
                    double white = 0.0;
                    if (treatment.whitening) {
                        white = stretched >= 1.0 ? 1.0 : std::pow(stretched, *treatment.whitening);
                    }
                    double largest = 0.0;
                    for (std::size_t c = 0; c < channels; ++c) {
                        y[c] = x[c] * k;
                        if (white > 0.0) {
                            y[c] = (1.0 - white) * y[c] + white * stretched;
                        }
                        // NaN fails the comparison.
                        largest = y[c] > largest ? y[c] : largest;
                    }
                    if (largest > 1.0) {
                        // The brightest channel becomes exactly 1 (largest / largest).
                        for (std::size_t c = 0; c < channels; ++c) {
                            y[c] = y[c] / largest;
                        }
                    }
                    if (treatment.mixes()) {
                        const double share =
                            treatment.falloff > 0.0
                                ? treatment.amount *
                                      std::pow(std::min(stretched, 1.0), treatment.falloff)
                                : treatment.amount;
                        if (share < 1.0) {
                            for (std::size_t c = 0; c < channels; ++c) {
                                const double alone = stretch.curve(x[c] > 1.0 ? 1.0 : x[c]);
                                y[c] = share > 0.0 ? share * y[c] + (1.0 - share) * alone : alone;
                            }
                        }
                    }
                    for (std::size_t c = 0; c < channels; ++c) {
                        targets[c][i] = static_cast<float>(y[c]);
                    }
                }
            });
    }
};

} // namespace

std::unique_ptr<Process> make_arcsinh_stretch() { return std::make_unique<ArcsinhStretch>(); }

} // namespace starbench::processes

namespace starbench {

ArcsinhSettings arcsinh_stretch_settings(const Image& image, const ParameterSet& parameters,
                                         const ExecutionContext& context) {
    if (parameters.declaration().identifier != "arcsinh_stretch") {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to arcsinh_stretch");
    }
    if (image.empty()) {
        throw ProcessError("Arcsinh Stretch: there is no image to process");
    }
    ArcsinhSettings settings = processes::settings_for(image, parameters, context);
    context.report_progress(1.0);
    return settings;
}

std::vector<double> arcsinh_stretch_values(const ParameterSet& parameters,
                                           std::span<const double> xs) {
    return arcsinh_stretch_values(parameters, xs, parameters.real("strength"),
                                  parameters.real("black_point"));
}

std::vector<double> arcsinh_stretch_values(const ParameterSet& parameters,
                                           std::span<const double> xs, double strength,
                                           double black_point) {
    if (parameters.declaration().identifier != "arcsinh_stretch") {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to arcsinh_stretch");
    }
    const processes::Stretch stretch(strength, black_point);
    std::vector<double> values;
    values.reserve(xs.size());
    for (const double x : xs) {
        double normalised = stretch.normalised(static_cast<float>(x));
        normalised = normalised > 1.0 ? 1.0 : normalised;
        values.push_back(static_cast<double>(static_cast<float>(stretch.curve(normalised))));
    }
    return values;
}

} // namespace starbench
