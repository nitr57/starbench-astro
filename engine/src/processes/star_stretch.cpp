// SPDX-License-Identifier: GPL-3.0-or-later

// star_stretch: a strong curve for an image of stars alone, set by an amount, with the hardness of
// the stars' profiles and the share of their colour that is kept.
//
// The curve. With the amount a and k = 3^a, every sample x of 0..1 becomes
//
//     g(x) = k x / ((k - 1) x + 1),
//
// which keeps 0 and 1, rises from black with the slope k and from white with the slope 1 / k,
// and brings x = 1 / (k + 1) to 1/2. It is the midtone transfer function of midtone_transfer.h
// with the midtone m = 1 / (k + 1) and the black and white points 0 and 1: with m - 1 = -k / (k +
// 1) and 2m - 1 = (1 - k) / (k + 1), f(x) = ((m - 1) x) / ((2m - 1) x - m) = -k x / ((1 - k) x -
// 1) = g(x). With the defaults of the other parameters the process therefore computes g as
// MidtoneTransfer(0, 1 / (k + 1), 1), on the CPU and with the same kernel on a GPU device: samples
// below 0 become 0, samples above 1 become 1, NaN stays NaN, everything in double precision
// rounded once. The amounts 0 to 8 give midtones from 1/2 (the identity on 0..1) down to
// 1 / 6562, well within the range where the GPU kernel's error bound holds.
//
// The hardness. In terms of r = k x / (1 - x), the curve is g = r / (1 + r). With the hardness h
// it becomes
//
//     g(x) = r^h / (1 + r^h),
//
// which still keeps 0, 1 and the point x = 1 / (k + 1) that becomes 1/2 (r = 1 there), rises
// for every h > 0, and has h times the slope at that point. So the outline of a star at half
// brightness stays where it is, while its flank there becomes steeper (h > 1: the wings darker,
// the core brighter) or gentler (h < 1). A factor on r instead of the power would be another
// amount and no setting of its own: t in r / t is the amount less log3(t).
//
// The colour. With Colour keeping c > 0 and several channels, a pixel with the samples x_i,
// limited to 0..1, has the brightness I, their mean, and L = g(I). The channels y_i = x_i L / I
// keep their ratios. If their maximum M exceeds 1, dividing by M would flatten a star of
// constant colour to a disc and imprint changes of colour in its core as changes of brightness.
// Instead, keep the mean L and the hue, moving towards grey just enough to fit:
//
//     z_i = L + (y_i - L) (1 - L) / (M - L)    for M > 1, otherwise y_i.
//
// The result is s z_i + (1 - s) g(x_i),    s = c L^p,
//
// with the Shadow falloff p. Samples that are NaN stay NaN and are left out of I and the largest.
//
// Sources.
// - The curve, its amount as the exponent of 3, the range 0 to 8 and the default 5 are those of
//   Star Stretch in Seti Astro Suite Pro by Franklin Marek (GPL-3.0,
//   https://github.com/setiastro/setiastrosuitepro, star_stretch.py and the pixel function it
//   calls, applyPixelMath_numba in legacy/numba_utils.py, read in version 2.2.3). No code was
//   taken: the formula is written here as the midtone transfer function above. That tool clips
//   its result to 0..1 after the curve; for samples below -1 / (k - 1) its formula has passed its
//   pole and gives white, here every sample below 0 gives black. Its optional colour boost and
//   green removal after the stretch are left to the processes Saturation and SCNR
//   (green_cast_removal), which do the same jobs.
// - The mix of a colour-keeping result with the stretch of each channel, and its weakening by a
//   power of the stretched brightness, are the Color Grip and the Shadow Convergence of VeraLux
//   StarComposer by Riccardo Paterniti (GPL-3.0-or-later,
//   https://gitlab.com/free-astro/siril-scripts, VeraLux/VeraLux_StarComposer.py, read in version
//   2.1.2). No code was taken. It differs: that script clips each channel of the colour-keeping
//   result at 1, weights the brightness by sensor, blurs the stars slightly and subtracts a
//   background first. Its Profile Hardness is the factor t described above, so it changes the
//   amount only; the power used here is Starbench's own.

#include "gpu/tiled_kernel.h"
#include "kernels/star_stretch.comp.h"
#include "process/credits.h"
#include "process/parallel.h"
#include "processes/midtone_transfer.h"

#include <starbench/gpu.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

constexpr const char* colour_group = "Colour";

ProcessDeclaration star_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "star_stretch";
    declaration.label = "Star Stretch";
    declaration.summary = "Stretches an image of stars alone, as star removal leaves it, with one "
                          "strong curve that lifts faint stars and keeps bright cores below "
                          "white.";
    declaration.description =
        "Brightens the stars that a star removal took out of a linear image, before they are "
        "put back onto the stretched image without stars (screen blending). One curve does it: "
        "it rises steeply from black, which lifts faint stars and the faint wings of bright "
        "ones, and flattens towards white, so that the cores of bright stars are compressed "
        "rather than clipped. Amount sets how steep it starts, Profile hardness how sharply the "
        "stars fall off towards the sky.\n"
        "\n"
        "With Profile hardness at 1 the curve is the midtone curve of Histogram Stretch with the "
        "black point at 0 and the white point at 1; no black point is set, because the "
        "background of an image of stars alone is black already. Automatic preview applies the "
        "curve to individual pixels from 50 % zoom upwards and to block means below that. "
        "Values below 0 become black, values above 1 white, and pixels without a value stay "
        "without a value.\n"
        "\n"
        "Every colour channel gets the same curve, which turns bright stars paler. Colour "
        "keeping mixes in a result that stretches the brightness of each pixel and keeps the "
        "ratios between its channels. Where a channel would exceed white, the colour fades "
        "just enough to keep the core bright. Shadow falloff weakens Colour keeping in the "
        "dark parts, where it would strengthen colour noise. At their "
        "defaults the colour settings change nothing.\n"
        "\n"
        "For still stronger colours in the stars, follow with Saturation; for a green cast, with "
        "SCNR. The curve follows Star Stretch of Seti Astro Suite Pro by Franklin Marek "
        "(GPL-3.0). The colour settings follow VeraLux StarComposer by Riccardo Paterniti.";
    declaration.credits = {
        detail::seti_astro_suite_pro_credit(CreditKind::method, "Star Stretch"),
        detail::veralux_credit(CreditKind::method, "VeraLux StarComposer", "colour settings")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every pixel is mapped on its own.
    declaration.pointwise = true;
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    declaration.assumes_unit_range = true;
    // The bound of star_stretch.comp is smaller.
    declaration.gpu = GpuImplementation{.tolerance = detail::midtone_transfer_gpu_tolerance};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How strongly faint stars are lifted. The curve starts from black 3 to the "
                    "power of the amount times as steep as the image (at 5, 243 times) and "
                    "flattens towards white. 0 leaves the image as it is; 4 to 6 suits most "
                    "images of stars from a linear image.",
            .kind = RealParameter{.default_value = 5.0,
                                  .minimum = 0.0,
                                  .maximum = 8.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "profile_hardness",
            .label = "Profile hardness",
            .help = "How sharply stars fall off towards the sky. Above 1 the faint wings become "
                    "darker and the cores brighter, which gives crisp, compact stars; below 1 "
                    "the wings become brighter and the stars softer. The outline of a star at "
                    "half brightness stays where it is, so this does not replace Amount. 1 "
                    "leaves the curve as it is.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.5,
                                  .maximum = 2.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "colour_keeping",
            .label = "Colour keeping",
            .help = "How much of the stars' colour is kept. 0 stretches every channel on its "
                    "own, which turns bright stars paler; 1 stretches the brightness and keeps "
                    "the ratios between the channels until one reaches white. Brighter cores "
                    "gradually lose saturation while keeping their hue. "
                    "About 0.5 gives coloured stars with bright cores. Has no effect on images "
                    "with one channel.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
            .group = colour_group,
        },
        ParameterDeclaration{
            .identifier = "shadow_falloff",
            .label = "Shadow falloff",
            .help = "Weakens Colour keeping in the dark parts: its share is Colour keeping times "
                    "the stretched brightness to this power, which calms colour noise around "
                    "the stars and in their wings. 0 keeps the same share everywhere. Has no "
                    "effect while Colour keeping is 0.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 3.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
            .group = colour_group,
        },
    };
    return declaration;
}

/// The curve with a hardness and the colour settings; star_stretch.comp repeats its operations.
struct StarCurve {
    /// k = 3^amount.
    double slope = 1.0;
    /// h.
    double hardness = 1.0;
    /// c; 0 where every channel is stretched on its own.
    double keeping = 0.0;
    /// p.
    double falloff = 0.0;

    /// The sample limited to 0..1; NaN stays NaN.
    [[nodiscard]] static double limited(float sample) {
        const auto x = static_cast<double>(sample);
        // NaN fails both comparisons.
        return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x);
    }

    /// g(x) for 0 <= x <= 1.
    [[nodiscard]] double operator()(double x) const {
        if (x <= 0.0) {
            return 0.0;
        }
        if (x >= 1.0) {
            return 1.0;
        }
        const double above = slope * x;
        const double below = 1.0 - x;
        if (hardness == 1.0) {
            return above / (above + below);
        }
        // Finite and above 0: x is at least the smallest float divided by the number of
        // channels, 1 - x at least 2^-53, the slope at most 3^8 and the hardness at most 2.
        const double power = std::pow(above / below, hardness);
        return power / (power + 1.0);
    }
};

StarCurve curve_for(const ParameterSet& parameters, std::size_t channels) {
    return StarCurve{.slope = std::pow(3.0, parameters.real("amount")),
                     .hardness = parameters.real("profile_hardness"),
                     .keeping = channels > 1 ? parameters.real("colour_keeping") : 0.0,
                     .falloff = parameters.real("shadow_falloff")};
}

/// Whether the curve is the midtone transfer alone, on each channel.
bool is_midtone_transfer(const StarCurve& curve) {
    return curve.hardness == 1.0 && curve.keeping == 0.0;
}

/// Samples (channels apart) or pixels (colour kept) per block of the parallel loop.
constexpr std::size_t block_size = std::size_t{1} << 16U;

/// The curve on every sample on its own.
void stretch_channels(const Image& input, Image& output, const StarCurve& curve,
                      const ExecutionContext& context) {
    const auto source = input.samples();
    const auto target = output.samples();
    detail::parallel_for(
        source.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const double x = StarCurve::limited(source[i]);
                target[i] = std::isnan(x) ? static_cast<float>(x) : static_cast<float>(curve(x));
            }
        });
}

/// The mix of the colour-keeping result with the curve on each channel.
void stretch_keeping_colour(const Image& input, Image& output, const StarCurve& curve,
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
            // The limited samples of one pixel and their results, reused for every pixel.
            std::vector<double> x(channels);
            std::vector<double> y(channels);
            for (std::size_t i = begin; i < end; ++i) {
                double sum = 0.0;
                std::size_t count = 0;
                for (std::size_t c = 0; c < channels; ++c) {
                    x[c] = StarCurve::limited(sources[c][i]);
                    if (!std::isnan(x[c])) {
                        sum += x[c];
                        ++count;
                    }
                }
                const double intensity = count > 0 ? sum / static_cast<double>(count) : 0.0;
                const double stretched = curve(intensity);
                // A black pixel stays black.
                const double factor = intensity > 0.0 ? stretched / intensity : 0.0;
                double largest = 0.0;
                for (std::size_t c = 0; c < channels; ++c) {
                    y[c] = x[c] * factor;
                    // NaN fails the comparison.
                    largest = y[c] > largest ? y[c] : largest;
                }
                if (largest > 1.0) {
                    // Scale the distances from grey together until the brightest channel is 1.
                    const double chroma = (1.0 - stretched) / (largest - stretched);
                    for (std::size_t c = 0; c < channels; ++c) {
                        y[c] = stretched + (y[c] - stretched) * chroma;
                    }
                }
                const double share = curve.falloff > 0.0
                                         ? curve.keeping * std::pow(stretched, curve.falloff)
                                         : curve.keeping;
                for (std::size_t c = 0; c < channels; ++c) {
                    if (share < 1.0 && !std::isnan(x[c])) {
                        y[c] = share * y[c] + (1.0 - share) * curve(x[c]);
                    }
                    targets[c][i] = static_cast<float>(y[c]);
                }
            }
        });
}

class StarStretch final : public Process {
  public:
    StarStretch() : Process(star_stretch_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const StarCurve curve = curve_for(parameters, input.channels());
        // Every sample is written by one of the loops below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        if (is_midtone_transfer(curve)) {
            detail::apply_transfers(input, transfers_for(input, curve), output, context);
        } else if (curve.keeping == 0.0) {
            stretch_channels(input, output, curve, context);
        } else {
            stretch_keeping_colour(input, output, curve, context);
        }
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const StarCurve curve = curve_for(parameters, input.channels());
        if (is_midtone_transfer(curve)) {
            return detail::apply_transfers_on_gpu(input, transfers_for(input, curve), context);
        }
        const GpuDeviceInfo& info = context.gpu.device->info();
        if (!info.float64) {
            context.report_caution("Star Stretch ran on the processor: the GPU device " +
                                   info.name +
                                   " has no 64-bit floating point with rounding to nearest in "
                                   "its kernels, which Profile hardness and Colour keeping need.");
            context.report_processor();
            return compute(input, parameters, context);
        }
        if (curve.keeping > 0.0 && input.channels() > gpu_channels) {
            context.report_caution("Star Stretch: with Colour keeping the GPU device computes "
                                   "images of at most " +
                                   std::to_string(gpu_channels) + " channels; this one has " +
                                   std::to_string(input.channels()) +
                                   ", so it runs on the processor.");
            context.report_processor();
            return compute(input, parameters, context);
        }
        // The doubles of the constant buffer, in the order of star_stretch.comp.
        std::vector<std::uint32_t> constants;
        for (const double value : {curve.slope, curve.hardness, curve.keeping, curve.falloff}) {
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
            define("STAR_COLOUR", curve.keeping > 0.0) +
            define("STAR_HARDNESS", curve.hardness != 1.0) +
            define("STAR_FALLOFF", curve.falloff > 0.0) +
            define("STAR_MIXES", curve.keeping < 1.0 || curve.falloff > 0.0);
        const std::array variants{detail::TilePass{.defines = defines}};
        const std::vector<std::vector<std::byte>> blocks(1);
        const detail::TileKernel kernel{.name = "star_stretch",
                                        .source = kernels::star_stretch,
                                        .margin = 0,
                                        .passes = 1,
                                        .scratch_planes = 0,
                                        .constants = constants,
                                        .variants = variants};
        return detail::run_tile_kernel(input, kernel, blocks, context);
    }

  private:
    /// Most channels the kernel computes together; images with more run on the CPU.
    static constexpr std::size_t gpu_channels = 4;

    /// The midtone 1 / (k + 1) with the black point 0 and the white point 1, the same for every
    /// channel.
    static std::vector<detail::MidtoneTransfer> transfers_for(const Image& input,
                                                              const StarCurve& curve) {
        return std::vector<detail::MidtoneTransfer>(
            input.channels(), detail::MidtoneTransfer(0.0, 1.0 / (curve.slope + 1.0), 1.0));
    }
};

} // namespace

std::unique_ptr<Process> make_star_stretch() { return std::make_unique<StarStretch>(); }

} // namespace starbench::processes
