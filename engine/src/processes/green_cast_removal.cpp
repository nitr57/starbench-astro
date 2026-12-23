// SPDX-License-Identifier: GPL-3.0-or-later

// green_cast_removal, shown as SCNR (subtractive chromatic noise reduction): lowers one colour
// channel of every pixel, green by default, as far as its other two channels allow. The
// identifier is the one of the first version, which removed green only; process icons, history
// steps, scripts and the window places of the program store it.
//
// Sources. The four protection methods (average neutral, maximum neutral, additive mask, maximum
// mask), their formulas and the defaults (average neutral, amount 1, lightness preserved as CIE
// L*) are those of the Siril documentation: Free-Astro Team, Siril 1.4.4 documentation, "Other
// Color Tools", section "Remove Green Noise" and its command rmgreen (2025),
// https://siril.readthedocs.io/en/stable/processing/colors.html. There the amount applies to the
// mask methods only; here it blends the neutral methods as well (see Definition).
//
// The channel values alone cannot distinguish a cast from nebular emission or a deliberate
// narrowband colour mapping. The user chooses which channel to reduce and where to apply SCNR.
// The same calculation applies to red and blue by exchanging the roles of the channels.
//
// Definition. The removed channel is c (green, red or blue); a and b are the other two in the
// order of the image (for green: red and blue; for red: green and blue; for blue: red and green);
// k is the amount (0 to 1). The two neutral methods take a reference
//
//     average neutral:  m = (a + b) / 2,       computed as (a + b) * 0.5,
//     maximum neutral:  m = max(a, b),          computed as std::max(a, b) (a unless a < b),
//
// the excess e = c - m, and
//
//     c' = c - k max(0, e),     computed as d = k e, c' = c - d where e > 0.
//
// With k = 1 this is c' = min(c, m), the neutral level of the technique; with other amounts it is
// (1 - k) c + k min(c, m), the result blended with the original by the amount, which the first
// version computed in this form and which is kept for its results bit for bit. A pixel with
// c <= m is never changed.
//
// The two mask methods take a mask from the other two channels,
//
//     additive mask:  w = a + b,         maximum mask:  w = max(a, b)   (as above),
//
// limited to 0 to 1 (std::clamp(w, 0, 1)), and
//
//     c' = c (1 - k) (1 - w) + w c,   computed as ((c (1 - k)) (1 - w)) + (w c), d = c - c'.
//
// That is c (1 - k (1 - w)): every pixel's channel is scaled by a factor between 1 - k (where the
// other two are dark) and 1 (where they reach 1). The form of the Siril documentation (Sources)
// limits the additive mask at 1 only and the maximum mask not at all, assuming values from 0 to 1,
// where the limits change nothing. Outside that range a mask above 1 would make the factor exceed
// 1 and raise the channel, and one below 0 would lower it by more than the amount, even turn its
// sign; limited, the method removes at most the amount of the channel in every case. The samples
// themselves are not clipped. A pixel whose c' equals c is not changed.
//
// Lowering c lowers the luminance Y = (0.2126 R + 0.7152 G) + 0.0722 B (the weights of ITU-R
// Recommendation BT.709-6, item 3.2, as in saturation and curves; the image's primaries are taken
// to be those of BT.709, the program having no colour management yet) by w_c d, w_c the weight of
// the removed channel. Preserve lightness gives the brightness back, in one of three ways:
//
//     lightness:  the CIE L* of the pixel before the removal, with the a* and b* of the pixel
//                 after it. X, Y and Z are made from the linear samples with the matrix of
//                 channels/lightness.h (BT.709 primaries, D65, each row divided by its white, so
//                 that Y is the luminance above and a grey has X = Y = Z), f is the function of
//                 CIE L*a*b* (the cube root above (6/29)^3, a straight line below), and with
//                 (X0, Y0, Z0) from the pixel before and (Xc, Yc, Zc) after the removal
//
//                     X' = f^-1(f(Y0) + (f(Xc) - f(Yc))),  Y' = Y0,
//                     Z' = f^-1(f(Y0) + (f(Zc) - f(Yc))),
//
//                 L* = 116 f(Y) - 16 being that of the pixel before, a* = 500 (f(X) - f(Y)) and
//                 b* = 200 (f(Y) - f(Z)) those after; the pixel is (X', Y', Z') through the
//                 inverse matrix. Where f is the straight line (dark pixels) this adds the same
//                 grey to all three channels, as the shift below; above, the added lightness is
//                 spread so that the colour differences a* and b* stay. The cube root is computed
//                 here from the basic operations (cube_root below), within a few units in the
//                 last place of the exact one, so that the GPU repeats it bit for bit.
//     shift:      s = w_c d, and all three channels get + s. The added grey gives back exactly the
//                 lost luminance, since the weights add up to 1, and keeps the result neutral
//                 for the neutral methods: c' + s still does not exceed m + s, the level of the
//                 new pixel.
//     scale:      Y' = the luminance of the pixel after the removal, f = Y / Y', and all three
//                 channels are multiplied by f: the luminance Y and the ratios between the
//                 channels of the corrected pixel. Where Y' <= 0 no factor can restore it, and
//                 the shift is used.
//
// All keep the luminance up to the rounding of the result to float (and, for the lightness, of
// the inverse matrix). The shift desaturates a little, the scale brightens the other channels and
// can take them above 1, the lightness can take channels outside 0 to 1 in either direction.
//
// Linearity. With a neutral method and without Preserve lightness, or with the shift or the
// scale, the process is positively homogeneous: scaling a pixel by t > 0 scales its result by t.
// The mask methods and the lightness are not, since the mask and f depend on the level of the
// pixel; but none of them changes the brightness scale of the image: the masks only lower one
// channel by a factor between 1 - k and 1, and every way of preserving lightness keeps the
// luminance. A linear image still needs its stretch afterwards, so the process counts as keeping
// it linear.
//
// Special values. A pixel with a NaN or infinite channel stays as it is, all three channels bit
// for bit; so does every pixel that is not changed (see above, and amount 0). Values outside 0 to
// 1 are used as they are and nothing but the masks is limited; results too large for a float
// become infinite. A mono image and an image with two channels have no colour and are left as
// they are; in an image with more than three channels the channels after the third are left as
// they are.
//
// Earlier settings. The first version had Reference (now Protection method, with the same two
// options first) and Keep luminance with the options off, shift and scale. Settings stored by it
// name no colour, so green is removed, and keep_luminance "off" is read as Preserve lightness off
// (a former option of the choice, see FormerChoiceOption); "shift" and "scale" stay options, with
// Preserve lightness on by default. Such settings give the results of the first version bit for
// bit.
//
// Computation. In double precision from the float samples, rounded once to float. On a GPU device
// the kernel green_cast_removal.comp repeats the same operations in the same order with the
// 64-bit arithmetic of the prelude, so its results are the CPU's bit for bit (tolerance 0).

#include "channels/lightness.h"
#include "gpu/tiled_kernel.h"
#include "kernels/green_cast_removal.comp.h"
#include "process/credits.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/brightness.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration green_cast_removal_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "green_cast_removal";
    declaration.label = "SCNR";
    declaration.summary = "Subtractive chromatic noise reduction: removes a green cast, or a red "
                          "or blue one, by lowering that colour where the other two do not "
                          "support it.";
    declaration.description =
        "SCNR (subtractive chromatic noise reduction) uses two colour channels to decide how "
        "much to reduce the third. Green is the default. Use Colour to remove to choose red "
        "or blue instead.\n"
        "\n"
        "Skyglow or an uneven colour balance can give the background a green cast. Green can "
        "also come from oxygen emission in a nebula or from the colours you assigned to "
        "narrowband channels. Check the preview for lost detail or colour. If only the "
        "background needs correction, select it before applying SCNR.\n"
        "\n"
        "Use it after the colour balance, on the linear or the stretched image, when the "
        "background or faint parts still show the cast. Amount says how much is removed: 1 all "
        "of it, 0.5 half, 0 nothing.\n"
        "\n"
        "Protection method decides how much of the colour a pixel keeps. Average neutral lowers "
        "it to the mean of the other two colours where it is above that, and removes the given "
        "amount of the excess; it removes more, also the green of yellow and cyan tints. Maximum "
        "neutral lowers it only to the larger of the other two, so that yellow and cyan stay as "
        "they are; use it when an image of oxygen-rich nebulae or a narrowband blend should keep "
        "its cyan. With these two, a pixel with no more of the colour than that level is never "
        "changed. In a noisy background they change only the pixels whose noise gave them more "
        "of the colour, which tints the background a little towards the opposite colour "
        "(magenta, when green is removed); make the background neutral first, lower the "
        "amount, or leave the background out with a selection.\n"
        "\n"
        "The two mask methods lower the colour in every pixel, the more the darker the other "
        "two colours are: the colour is multiplied by 1 - amount x (1 - mask), with the mask "
        "the sum of the other two limited to 1 (Additive mask) or the larger of them (Maximum "
        "mask). Where the other two are bright the colour stays; where they are dark, 1 - amount "
        "of it remains. Use them for coloured noise in a dark background, which they remove "
        "strongly, while bright stars and nebulae keep most of their colour; the additive mask "
        "protects more than the maximum mask. They expect values from 0 to 1: a mask below 0 "
        "counts as 0 and one above 1 as 1, so that the colour never moves away from 0 and never "
        "loses more than the amount.\n"
        "\n"
        "Removing a colour makes a pixel darker. Preserve lightness gives the brightness back: "
        "the pixel gets back its CIE L* and keeps the colour it has after the removal (its a* "
        "and b*), with the samples taken as linear light in BT.709 primaries. In dark parts "
        "this adds the same grey to all three colours. How lightness is kept, under Fine tuning, "
        "offers two other ways that keep the luminance by the weights of ITU-R BT.709: adding "
        "the same grey to all three colours everywhere, which keeps a neutral result neutral "
        "and slightly lowers the saturation, or scaling the three together, which keeps the "
        "proportions of the corrected colour but can take the other two above 1. Turn Preserve "
        "lightness off to lower the colour alone.\n"
        "\n"
        "Values are not clipped; only the masks are limited as said. Pixels without a value or "
        "with infinite values stay as they are. A mono image has no colour and is left as it "
        "is; in an image with more than three channels, the channels after the third are left "
        "as they are.";
    declaration.credits = {detail::siril_credit(CreditKind::method, "Remove Green Noise")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every pixel is mapped on its own.
    declaration.pointwise = true;
    // The brightness scale stays (see "Linearity" above).
    declaration.keeps_linearity = true;
    // Bit-identical results; see green_cast_removal.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "colour",
            .label = "Colour to remove",
            .help = "The colour that is lowered; the other two set how far. With Preserve "
                    "lightness off they stay as they are.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "green",
                                         .label = "Green",
                                         .help = "Removes a green cast; red and blue set the "
                                                 "level."},
                            ChoiceOption{.identifier = "red",
                                         .label = "Red",
                                         .help = "Removes a red cast, such as one a narrowband "
                                                 "blend leaves; green and blue set the level."},
                            ChoiceOption{.identifier = "blue",
                                         .label = "Blue",
                                         .help = "Removes a blue cast; red and green set the "
                                                 "level."},
                        },
                    .default_value = "green"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How much of the colour cast is removed: 1 all of it, 0.5 half, 0 none.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "reference",
            .label = "Protection method",
            .help = "How much of the colour a pixel keeps, from its other two colours.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "average",
                                         .label = "Average neutral",
                                         .help = "The colour may reach the mean of the other "
                                                 "two. Removes more, also from yellow and cyan "
                                                 "tints."},
                            ChoiceOption{.identifier = "maximum",
                                         .label = "Maximum neutral",
                                         .help = "The colour may reach the larger of the other "
                                                 "two. Removes only what is above both, so "
                                                 "yellow and cyan stay."},
                            ChoiceOption{.identifier = "additive_mask",
                                         .label = "Additive mask",
                                         .help = "Lowers the colour everywhere, the less the "
                                                 "brighter the sum of the other two (up to 1). "
                                                 "Strong on a dark noisy background."},
                            ChoiceOption{.identifier = "maximum_mask",
                                         .label = "Maximum mask",
                                         .help = "Lowers the colour everywhere, the less the "
                                                 "brighter the larger of the other two. Removes "
                                                 "more than the additive mask."},
                        },
                    .default_value = "average"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "preserve_lightness",
            .label = "Preserve lightness",
            .help = "Gives each corrected pixel back the brightness that the removed colour took "
                    "with it.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "keep_luminance",
            .label = "How lightness is kept",
            .help = "How Preserve lightness gives the brightness back; used only while it is "
                    "on.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "lightness",
                                         .label = "CIE lightness",
                                         .help = "The pixel gets back its CIE L* and keeps the "
                                                 "colour it has after the removal."},
                            ChoiceOption{.identifier = "shift",
                                         .label = "Add grey",
                                         .help = "The same amount is added to all three "
                                                 "colours: the luminance is kept and a neutral "
                                                 "result stays neutral, a little less "
                                                 "saturated."},
                            ChoiceOption{.identifier = "scale",
                                         .label = "Scale channels",
                                         .help = "The three colours are multiplied by one "
                                                 "factor: the luminance and the corrected "
                                                 "colour are kept, but the other two may go "
                                                 "above 1."},
                        },
                    .default_value = "lightness",
                    // Keep luminance "off" of the first version.
                    .former_options = {FormerChoiceOption{
                        .identifier = "off",
                        .read_as = "lightness",
                        .also_sets = {{"preserve_lightness", ParameterValue(false)}}}}},
            .advanced = true,
        },
    };
    return declaration;
}

/// Pixels per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 15U;

// The numbers of the methods and modes are those of the kernel.
enum class Method : std::uint32_t {
    average_neutral = 0,
    maximum_neutral = 1,
    additive_mask = 2,
    maximum_mask = 3
};
enum class KeepLuminance : std::uint32_t { off = 0, scale = 1, shift = 2, lightness = 3 };

struct Settings {
    double amount = 1.0;
    /// The removed channel: 0 red, 1 green, 2 blue.
    std::uint32_t colour = 1;
    Method method = Method::average_neutral;
    KeepLuminance keep = KeepLuminance::lightness;
};

Settings settings_for(const ParameterSet& parameters) {
    Settings settings;
    settings.amount = parameters.real("amount");
    const std::string& colour = parameters.choice("colour");
    settings.colour = colour == "red" ? 0U : colour == "blue" ? 2U : 1U;
    const std::string& method = parameters.choice("reference");
    settings.method = method == "maximum"         ? Method::maximum_neutral
                      : method == "additive_mask" ? Method::additive_mask
                      : method == "maximum_mask"  ? Method::maximum_mask
                                                  : Method::average_neutral;
    const std::string& keep = parameters.choice("keep_luminance");
    settings.keep = !parameters.boolean("preserve_lightness") ? KeepLuminance::off
                    : keep == "scale"                         ? KeepLuminance::scale
                    : keep == "shift"                         ? KeepLuminance::shift
                                                              : KeepLuminance::lightness;
    return settings;
}

/// The luminance weight of each channel.
constexpr std::array<double, 3> luminance_weights{detail::luminance_red, detail::luminance_green,
                                                  detail::luminance_blue};

/// The constants of f of CIE L*a*b*, as in channels/lightness.h: its threshold (6/29)^3, the
/// divisor 3 (6/29)^2 of its straight part t / (3 (6/29)^2) + 4/29, and the offset 4/29.
constexpr double lab_threshold = detail::lab_delta * detail::lab_delta * detail::lab_delta;
constexpr double lab_divisor = 3.0 * detail::lab_delta * detail::lab_delta;
constexpr double lab_offset = 4.0 / 29.0;

/// Newton steps of cube_root: from a start within 11 % of the root, the error squares with each
/// step, and five steps bring it down to the rounding of the steps themselves (at most 4 units
/// in the last place from std::cbrt in a comparison over millions of values); the sixth is a
/// margin.
constexpr int cube_root_steps = 6;

/// The cube root of t > (6/29)^3 (finite, so normal), from the basic operations alone, so that
/// the kernel repeats it. t = s 2^(3q) with s from 1 to 8 (the exponent split by integer
/// arithmetic), the root of s by Newton's method from the straight line through (1, 1) and
/// (8, 2), times 2^q, which is exact.
double cube_root(double t) {
    const auto bits = std::bit_cast<std::uint64_t>(t);
    const auto biased = static_cast<std::uint32_t>(bits >> 52U);
    // With e = biased - 1023 = 3 q + r, 0 <= r < 3: biased + 1020 = 3 (q + 681) + r, a positive
    // number, so that the division needs no rule for negative numbers.
    const std::uint32_t shifted = biased + 1020U;
    const std::uint32_t r = shifted % 3U;
    const std::uint32_t root_biased = shifted / 3U + 342U;
    const auto s = std::bit_cast<double>((bits & 0x000F'FFFF'FFFF'FFFFU) |
                                         (static_cast<std::uint64_t>(1023U + r) << 52U));
    double y = 1.0 + (s - 1.0) / 7.0;
    for (int step = 0; step < cube_root_steps; ++step) {
        const double square = y * y;
        y = y - (square * y - s) / (3.0 * square);
    }
    return y * std::bit_cast<double>(static_cast<std::uint64_t>(root_biased) << 52U);
}

/// f of CIE L*a*b* and its inverse.
double lab_f(double t) { return t > lab_threshold ? cube_root(t) : t / lab_divisor + lab_offset; }
double lab_f_inverse(double f) {
    return f > detail::lab_delta ? f * f * f : lab_divisor * (f - lab_offset);
}

/// X, Y and Z of linear samples, each divided by its white.
std::array<double, 3> xyz_of(const std::array<double, 3>& p) {
    return {detail::through_green(detail::srgb_to_xyz[0], p[0], p[1], p[2]),
            detail::through_green(detail::srgb_to_xyz[1], p[0], p[1], p[2]),
            detail::through_green(detail::srgb_to_xyz[2], p[0], p[1], p[2])};
}

/// The corrected pixel with the CIE L* of the original (see the top of this file).
std::array<double, 3> with_lightness(const std::array<double, 3>& original,
                                     const std::array<double, 3>& corrected) {
    const std::array<double, 3> before = xyz_of(original);
    const std::array<double, 3> after = xyz_of(corrected);
    const double fy = lab_f(before[1]);
    const double fy_after = lab_f(after[1]);
    const double x = lab_f_inverse(fy + (lab_f(after[0]) - fy_after));
    const double y = before[1];
    const double z = lab_f_inverse(fy + (lab_f(after[2]) - fy_after));
    return {detail::through_y(detail::srgb_from_xyz[0], x, y, z),
            detail::through_y(detail::srgb_from_xyz[1], x, y, z),
            detail::through_y(detail::srgb_from_xyz[2], x, y, z)};
}

double luminance(const std::array<double, 3>& p) {
    return luminance_weights[0] * p[0] + luminance_weights[1] * p[1] + luminance_weights[2] * p[2];
}

/// The pixel after the process, or nothing if it stays as it is (see the top of this file).
std::optional<std::array<double, 3>> corrected(const Settings& settings,
                                               const std::array<double, 3>& pixel) {
    if (!std::isfinite(pixel[0]) || !std::isfinite(pixel[1]) || !std::isfinite(pixel[2])) {
        return std::nullopt;
    }
    const std::uint32_t c = settings.colour;
    const double a = pixel[c == 0 ? 1 : 0];
    const double b = pixel[c == 2 ? 1 : 2];
    const double value = pixel[c];
    double d = 0.0;
    double lowered = 0.0;
    if (settings.method == Method::average_neutral || settings.method == Method::maximum_neutral) {
        const double m =
            settings.method == Method::average_neutral ? (a + b) * 0.5 : std::max(a, b);
        const double excess = value - m;
        if (!(excess > 0.0)) {
            return std::nullopt;
        }
        d = settings.amount * excess;
        if (d == 0.0) {
            return std::nullopt;
        }
        lowered = value - d;
    } else {
        const double mask =
            std::clamp(settings.method == Method::additive_mask ? a + b : std::max(a, b), 0.0, 1.0);
        lowered = value * (1.0 - settings.amount) * (1.0 - mask) + mask * value;
        if (lowered == value) {
            return std::nullopt;
        }
        d = value - lowered;
    }
    std::array<double, 3> result = pixel;
    result[c] = lowered;
    switch (settings.keep) {
    case KeepLuminance::off:
        return result;
    case KeepLuminance::lightness:
        return with_lightness(pixel, result);
    case KeepLuminance::scale: {
        const double before = luminance(pixel);
        const double after = luminance(result);
        if (after > 0.0) {
            const double factor = before / after;
            return std::array<double, 3>{result[0] * factor, result[1] * factor,
                                         result[2] * factor};
        }
        break;
    }
    case KeepLuminance::shift:
        break;
    }
    const double shift = luminance_weights[c] * d;
    return std::array<double, 3>{result[0] + shift, result[1] + shift, result[2] + shift};
}

class GreenCastRemoval final : public Process {
  public:
    GreenCastRemoval() : Process(green_cast_removal_declaration()) {}

  protected:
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
        if (input.channels() < 3 || settings.amount == 0.0) {
            detail::parallel_for(source.size(), block_size, context, copy);
            return output;
        }
        const std::size_t channels = input.channels();
        detail::parallel_for(plane, block_size, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const auto result =
                    corrected(settings, {static_cast<double>(source[i]),
                                         static_cast<double>(source[plane + i]),
                                         static_cast<double>(source[2 * plane + i])});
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
        // The kernel's own parameters, member for member as in green_cast_removal.comp.
        struct KernelParameters {
            std::uint32_t form;
            std::uint32_t colour;
            std::uint32_t method;
            std::uint32_t keep_luminance;
            detail::Float64Words amount;
            detail::Float64Words weight_red;
            detail::Float64Words weight_green;
            detail::Float64Words weight_blue;
            std::uint32_t root_steps;
        };
        const KernelParameters kernel_parameters{
            .form = input.channels() >= 3 && settings.amount != 0.0 ? 1U : 0U,
            .colour = settings.colour,
            .method = static_cast<std::uint32_t>(settings.method),
            .keep_luminance = static_cast<std::uint32_t>(settings.keep),
            .amount = detail::float64_words(settings.amount),
            .weight_red = detail::float64_words(detail::luminance_red),
            .weight_green = detail::float64_words(detail::luminance_green),
            .weight_blue = detail::float64_words(detail::luminance_blue),
            .root_steps = cube_root_steps};
        // The doubles of CIE L*a*b* at the word offsets of green_cast_removal.comp: f's
        // constants, then the red and blue weights of the rows of the matrix to XYZ and of its
        // inverse (through_green and through_y use only those).
        std::vector<std::uint32_t> constants;
        std::vector<double> values{lab_threshold, lab_divisor, lab_offset, detail::lab_delta};
        for (const auto* rows : {&detail::srgb_to_xyz, &detail::srgb_from_xyz}) {
            for (const detail::ColourRow& row : *rows) {
                values.push_back(row.red);
                values.push_back(row.blue);
            }
        }
        for (const double value : values) {
            const detail::Float64Words words = detail::float64_words(value);
            constants.push_back(words.low);
            constants.push_back(words.high);
        }
        const std::vector<std::vector<std::byte>> blocks{
            detail::tile_parameters(kernel_parameters)};
        // Compile the colour correction, the four independent evaluations of f and the inverse
        // transform separately. No compiler sees four copies of the Newton loop and its exact
        // division. The simpler modes need neither the loop nor the intermediate buffer.
        constexpr std::array passes{detail::TilePass{"#define SCNR_XYZ\n"},
                                    detail::TilePass{"#define SCNR_LAB\n", 4},
                                    detail::TilePass{"#define SCNR_RGB\n", 1}};
        const bool cie = kernel_parameters.form != 0 && settings.keep == KeepLuminance::lightness;
        const detail::TileKernel kernel{.name = "green_cast_removal",
                                        .source = kernels::green_cast_removal,
                                        .margin = 0,
                                        .passes = cie ? passes.size() : 1,
                                        .scratch_planes = cie ? 4U : 0U,
                                        .constants = constants,
                                        .variants =
                                            std::span(passes).first(cie ? passes.size() : 0)};
        ExecutionContext tiled = context;
        // Four scratch planes per channel leave the three passes 12 words per RGB pixel.
        // Limit all six planes together to the ordinary tile's two planes.
        constexpr auto limit = detail::preferred_tile_pixels / 3;
        if (cie && (tiled.gpu.max_tile_pixels == 0 || tiled.gpu.max_tile_pixels > limit)) {
            tiled.gpu.max_tile_pixels = limit;
        }
        return detail::run_tile_kernel(input, kernel, blocks, tiled, {.trace_label = "SCNR"});
    }
};

} // namespace

std::unique_ptr<Process> make_green_cast_removal() { return std::make_unique<GreenCastRemoval>(); }

} // namespace starbench::processes
