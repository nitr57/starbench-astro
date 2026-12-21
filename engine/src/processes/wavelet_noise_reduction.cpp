// SPDX-License-Identifier: GPL-3.0-or-later

// wavelet_noise_reduction: lowers the noise of an image by shrinking the small coefficients of
// its multiscale decomposition, layer by layer, with thresholds measured in units of the noise.
//
// Method, for each plane that is treated (each channel, or the brightness and colour planes of
// the transform in multiscale/opponent_colour.h):
//
// 1. The plane is decomposed into detail layers w_1 .. w_J and a residual with the starlet
//    transform (multiscale/starlet.h; J. L. Starck and F. Murtagh, "Astronomical Image and Data
//    Analysis", 2nd ed., Springer 2006, chapter 2), J = scales.
//
// 2. The noise of the plane, sigma, is estimated from its multiresolution support
//    (multiscale/noise_estimate.h; J.-L. Starck and F. Murtagh, PASP 110 (1998) 193-199): the
//    standard deviation of w_1 where no layer holds significant structure. The noise in layer j
//    is then sigma_j = sigma e_j, with e_j the factor by which the transform carries white noise
//    into layer j (starlet_noise_factor; Starck and Murtagh 2006, chapter 2, tabulate the same
//    factors).
//
// 3. Each coefficient of layer j is shrunk with the threshold t_j = k_j sigma_j, where
//    k_j = strength * falloff^(j-1): soft thresholding, w -> sign(w) max(|w| - t, 0) (D. L.
//    Donoho, "De-noising by soft-thresholding", IEEE Transactions on Information Theory 41
//    (1995), 613-627), or hard thresholding, w -> w if |w| > t, else 0 (Donoho and Johnstone
//    1994). Of the part a threshold takes away, the fraction amount is removed. For the two
//    colour planes the thresholds are multiplied by colour_strength. At 1 and above it divides
//    the part left, 1 - amount. Below 1 it multiplies amount (Starbench's own choice).
//
// 4. Structure is kept with its surroundings (Starbench's own rule on the multiresolution
//    support of J.-L. Starck, F. Murtagh and A. Bijaoui, "Multiresolution support applied to
//    image filtering and restoration", Graphical Models and Image Processing 57 (1995),
//    420-431, which marks the coefficients above k sigma_j as significant). Every detail layer
//    represents a star as a positive core with a negative ring around it, and the ring of a
//    faint star or of the outer layers lies within the noise: thresholding alone would remove
//    the ring and keep the core, which adds a halo of light around every star (in tests about
//    8 percent of the flux of stars of 20 to 60 noise widths, within 8 pixels). So a coefficient
//    of layer j is significant if |w| exceeds max(t_j, 4 sigma_j) (white noise does so at 6 in
//    100000 coefficients); the significant coefficients are dilated to a square of 4 * 2^(j-1)
//    pixels on each side, a little beyond the reach of the layer's ring, and the result (1
//    there, 0 elsewhere) is smoothed with the layer's own kernel. Where this weight is 1 nothing
//    is removed; elsewhere the removed part is scaled by 1 minus the weight. Stars and edges keep
//    their cores and rings, and with them their peaks and nearly all their flux (in tests the
//    flux within 8 pixels rises by at most 1.6 percent); the noise right next to them stays (in
//    tests the defaults lower it to 0.57 of its width at 6 to 12 pixels from a star, against
//    0.35 far from stars). A dilation of 3 * 2^(j-1) pixels leaves 3.5 percent of halo flux, one
//    of 5 * 2^(j-1) pixels lowers the noise next to stars only to 0.66.
//
// 5. Protection of bright areas (Starbench's own rule): where the plane smoothed at the first
//    scale, c_1, is brighter than the background (the median of the plane) by more than
//    protection noise widths, nothing is removed; below half of that the full amount is
//    removed; in between the removed part fades out with the smooth step 3 u^2 - 2 u^3. In
//    colour mode the brightness plane decides the protection for all three planes.
//
// The result is the input minus the removed parts of all layers, so that the input is changed
// only by what was removed. The plane is never rebuilt from its layers.
//
// Memory, besides the input and the result: for the plane being treated, the two planes of the
// decomposition (multiscale/starlet.h) and the support weights; with protection also the
// protection weights, and with special values the mask and the sums of the weights. In tests
// on a mono image of 61 million samples the peak was 3.7 planes above reading and writing.
//
// Special values: samples that are NaN or infinite (in colour mode: pixels with such a sample in
// any channel) take no part in the decomposition or the measurement (normalised convolution,
// multiscale/plane_filters.h) and keep their values. Nothing is clipped.

#include "multiscale/noise_estimate.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/wavelet_fast.h"
#include "statistics_range.h"
#include "text/number_text.h"

#include <starbench/process.h>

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
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration wavelet_noise_reduction_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "wavelet_noise_reduction";
    declaration.label = "Wavelet Noise Reduction";
    declaration.summary = "Smooths the noise in the sky background and faint areas while it keeps "
                          "stars and real structure sharp.";
    declaration.description =
        "Lowers the noise of an image: the grain of single pixels and the larger blotches of "
        "noise that stretching makes visible in the background. The image is split into layers "
        "of details of different sizes (1 to 2 pixels, 2 to 4, 4 to 8 and so on). In each "
        "layer, the noise is measured from the image itself, and details that are no stronger "
        "than the noise are reduced, while details that stand out clearly, such as stars, the "
        "edges of dust lanes and the structure of galaxies, stay. Close around such details "
        "the noise is reduced less, so that stars keep their shape and brightness.\n"
        "\n"
        "Use it on the linear image after gradient removal and colour calibration, before "
        "stretching; it also works on a stretched image. It measures the noise of the image "
        "itself, so its settings mean the same on both. Look at the result stretched and at "
        "100 %: if faint stars or fine faint structure fade, lower Strength or Amount; if the "
        "background looks smeared or blotchy, use fewer Scales.\n"
        "\n"
        "Strength is the threshold for the finest layer, in units of the noise: details weaker "
        "than this are taken for noise. Each larger layer uses Falloff times the threshold of "
        "the layer before, because large structures stand out from the noise more easily. "
        "Amount says how much of the noise found is removed: less than all of it keeps a natural "
        "look. For colour images, the default treats brightness and colour separately and "
        "reduces colour noise more strongly, which removes coloured speckles without blurring "
        "detail.\n"
        "\n"
        "The noise is assumed to be the same all over the image and independent from pixel to "
        "pixel, as in a stacked image; brighter areas carry more noise in a linear image and keep "
        "a little more of it. An image whose sky is clipped to black over more than half of the "
        "frame shows no noise to measure and stays unchanged. Values are not clipped. Pixels "
        "without a value (NaN) or with an infinite value keep their value and do not affect "
        "their neighbours.";
    declaration.keeps_size = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // A preview on a reduced copy (ReducedPreview): it judges the noise of single pixels.
    declaration.reduced_preview = ReducedPreview::full;
    // The fast variant for previews; see wavelet_fast.cpp.
    declaration.fast_gpu =
        FastGpuImplementation{.tolerance = detail::fast_wavelet_noise_reduction_tolerance,
                              .outlier_fraction = detail::fast_wavelet_noise_reduction_outliers,
                              .outweighs_copying = true};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "strength",
            .label = "Strength",
            .help = "Threshold for the finest details, in noise widths: details weaker than "
                    "this are taken for noise. 1.5 removes little, 2.5 (the default) most of "
                    "the grain, 4 and more also weak real detail such as the faintest stars.",
            .kind = RealParameter{.default_value = 2.5,
                                  .minimum = 0.5,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "scales",
            .label = "Scales",
            .help = "How many layers of detail are treated, from the finest: 1 treats details "
                    "of 1 to 2 pixels only, each further layer details twice as large. 4 (the "
                    "default) reaches details of about 16 pixels, which covers the blotches of "
                    "a typical stacked image.",
            .kind = IntegerParameter{.default_value = 4,
                                     .minimum = 1,
                                     .maximum = 6,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How much of the noise found is removed. 1 removes all of it, which can look "
                    "plastic. Less, such as 0.7 (the default), leaves some fine grain for a "
                    "natural look. Colour strength adjusts this amount for colour noise.",
            .kind = RealParameter{.default_value = 0.7,
                                  .minimum = 0.05,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "colour",
            .label = "Colour",
            .help = "How a colour image is treated. Brightness and colour (the default) reduces "
                    "the noise of the brightness and of the colour separately, by default more "
                    "strongly for colour. Each channel treats red, green and blue alike. Mono "
                    "images and images with other than three channels are always treated "
                    "channel by channel.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "brightness_and_colour",
                                         .label = "Brightness and colour",
                                         .help = "Treats brightness and colour separately. Colour "
                                                 "strength sets how strongly colour noise is "
                                                 "reduced."},
                            ChoiceOption{.identifier = "each_channel",
                                         .label = "Each channel",
                                         .help = "Treats red, green and blue alike, each on its "
                                                 "own."},
                        },
                    .default_value = "brightness_and_colour"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "falloff",
            .label = "Falloff",
            .help = "Factor by which the threshold changes from one layer to the next larger "
                    "one. Below 1, larger details are kept more readily, which protects faint "
                    "extended structure; 1 treats all layers alike. The default 0.6 leaves "
                    "the thresholds of the larger layers below the noise width, so that they "
                    "smooth the blotches a little without eating faint nebulosity.",
            .kind = RealParameter{.default_value = 0.6,
                                  .minimum = 0.3,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "colour_strength",
            .label = "Colour strength",
            .help = "With Brightness and colour, this factor multiplies the thresholds for colour "
                    "noise. Below 1 it also multiplies Amount for colour. Above 1 it divides the "
                    "share of colour noise left over.",
            .kind = RealParameter{.default_value = 1.5,
                                  .minimum = 0.5,
                                  .maximum = 4.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 1},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "shrinkage",
            .label = "Shrinkage",
            .help = "How details at the threshold are treated. Soft (the default) gives smooth "
                    "results; Hard keeps strong details at their full value, so stars keep their "
                    "peaks exactly, but the remaining noise can look speckled.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = "soft",
                                                         .label = "Soft",
                                                         .help = "Reduces every detail by up to "
                                                                 "the threshold: smooth "
                                                                 "transitions."},
                                            ChoiceOption{.identifier = "hard",
                                                         .label = "Hard",
                                                         .help = "Removes details below the "
                                                                 "threshold and keeps the others "
                                                                 "unchanged."},
                                        },
                                    .default_value = "soft"},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "protection",
            .label = "Protect bright areas",
            .help = "Leaves areas alone that are brighter than the background by more than this "
                    "many noise widths, such as star cores and the cores of galaxies, and treats "
                    "areas below half of it fully. 0 (the default) switches the protection off; "
                    "otherwise it must be at least 10.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 10000.0,
                                  .step = 10.0,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 0},
            .advanced = true,
        },
    };
    return declaration;
}

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// Share of the progress range of each plane that goes to the work on the layers (the rest is
/// the smoothing).
constexpr double layer_work_share = 0.5;

/// Share of the whole progress range taken by the final pass.
constexpr double final_share = 0.05;

/// Smallest protection that is not 0, in noise widths.
constexpr double smallest_protection = 10.0;

/// Coefficients above this many noise widths of their layer (or above the layer's threshold, if
/// that is higher) are significant (step 4 at the top of this file).
constexpr double significance = 4.0;

struct Settings {
    double strength = 0.0;
    std::size_t scales = 0;
    double amount = 0.0;
    double falloff = 0.0;
    double colour_strength = 0.0;
    bool hard = false;
    double protection = 0.0;
};

/// The part of a coefficient that the threshold takes away.
double removed_part(double w, double threshold, bool hard) {
    if (hard) {
        return std::abs(w) > threshold ? 0.0 : w;
    }
    return std::clamp(w, -threshold, threshold);
}

/// 3 u^2 - 2 u^3 for u clamped to 0 .. 1.
double smooth_step(double u) {
    const double v = std::clamp(u, 0.0, 1.0);
    return v * v * (3.0 - 2.0 * v);
}

/// Removes noise from one plane: accumulates the removed part into removed (which must not be
/// the plane). factor multiplies the thresholds and adjusts the amount (wavelet_amount).
/// keep receives, or (if compute_keep is false) holds, the fraction of the removed part that
/// may go at each sample; empty when there is no protection.
void reduce_plane(std::span<const float> plane, detail::PlaneSize size,
                  std::span<const std::uint8_t> usable, const Settings& settings, double factor,
                  bool compute_keep, detail::WaveletMeasurements& measured, std::size_t channel,
                  detail::PlaneBuffer& keep, std::span<float> removed,
                  const ExecutionContext& context) {
    std::vector<double> thresholds(settings.scales);
    std::vector<double> noise_widths(settings.scales);
    // Written in full on every layer before it is read.
    detail::PlaneBuffer near(size.count());
    std::vector<float> denominators;
    detail::for_each_starlet_layer(
        plane, size, settings.scales, usable, context, layer_work_share,
        [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
            const ExecutionContext& part) {
            if (layer == 0) {
                auto& median = measured.background[channel];
                if (compute_keep && !median) {
                    // The plane's unusable samples are NaN or infinite, which the bounds
                    // leave out.
                    const detail::RangeStatistics statistics = detail::range_statistics(
                        finer, -std::numeric_limits<float>::max(),
                        std::numeric_limits<float>::max(), part.part(0.0, 0.15));
                    median = statistics.count == 0 ? 0.0 : statistics.median;
                }
                // finer is the plane itself.
                const double background = median.value_or(0.0);
                auto& cached = measured.sigma[channel];
                if (!cached) {
                    cached = detail::noise_sigma(finer, size, usable, part.part(0.15, 0.3));
                }
                const double sigma = *cached;
                for (std::size_t j = 0; j < settings.scales; ++j) {
                    noise_widths[j] = sigma * detail::starlet_noise_factor(j);
                    thresholds[j] = factor * settings.strength *
                                    std::pow(settings.falloff, static_cast<double>(j)) *
                                    noise_widths[j];
                }
                if (compute_keep) {
                    keep.resize(size.count());
                    const double full = settings.protection * sigma;
                    detail::parallel_for(size.count(), samples_per_block, part.part(0.3, 0.5),
                                         [&](std::size_t begin, std::size_t end) {
                                             for (std::size_t i = begin; i < end; ++i) {
                                                 // With no noise, every structure stands out
                                                 // infinitely.
                                                 const double excess =
                                                     static_cast<double>(coarser[i]) - background;
                                                 const double u = full > 0.0
                                                                      ? 2.0 * excess / full - 1.0
                                                                      : (excess > 0.0 ? 1.0 : 0.0);
                                                 keep[i] = static_cast<float>(1.0 - smooth_step(u));
                                             }
                                         });
                }
                detail::fill_plane(removed, 0.0F, part);
            }
            const double threshold = thresholds[layer];
            if (!(threshold > 0.0)) {
                return; // no noise measured: nothing to remove
            }
            const ExecutionContext work = part.part(layer == 0 ? 0.5 : 0.0, 1.0);

            // The surroundings of the significant coefficients (step 4 at the top of this
            // file): near is 1 there and falls to 0 outside. It is built negated, -1 for
            // significant, so that the local minimum dilates it.
            const double level = std::max(threshold, significance * noise_widths[layer]);
            detail::parallel_for(size.count(), samples_per_block, work.part(0.0, 0.1),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         const double w = static_cast<double>(finer[i]) -
                                                          static_cast<double>(coarser[i]);
                                         near[i] = std::abs(w) > level ? -1.0F : 0.0F;
                                     }
                                 });
            detail::local_minimum(near, size, std::size_t{4} << layer, usable, work.part(0.1, 0.4));
            detail::parallel_for(size.count(), samples_per_block, work.part(0.4, 0.45),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         // +infinity where no usable sample is in reach.
                                         near[i] = near[i] < 0.0F ? 1.0F : 0.0F;
                                     }
                                 });
            detail::smooth_plane(near, near, size, detail::starlet_kernel(layer), usable,
                                 denominators, work.part(0.45, 0.8));

            const bool hard = settings.hard;
            const double amount = detail::wavelet_amount(settings.amount, factor);
            detail::parallel_for(
                size.count(), samples_per_block, work.part(0.8, 1.0),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (!usable.empty() && usable[i] == 0) {
                            continue;
                        }
                        const double w =
                            static_cast<double>(finer[i]) - static_cast<double>(coarser[i]);
                        double part_removed = amount * removed_part(w, threshold, hard) *
                                              (1.0 - static_cast<double>(near[i]));
                        if (!keep.empty()) {
                            part_removed *= static_cast<double>(keep[i]);
                        }
                        removed[i] =
                            detail::float_result(static_cast<double>(removed[i]) + part_removed);
                    }
                });
        });
}

class WaveletNoiseReduction final : public Process {
  public:
    WaveletNoiseReduction() : Process(wavelet_noise_reduction_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const double protection = parameters.real("protection");
        if (protection > 0.0 && protection < smallest_protection) {
            return "Protect bright areas must be 0 (off) or at least " +
                   detail::shortest_real_text(smallest_protection) + " noise widths (it is " +
                   detail::shortest_real_text(protection) +
                   "); a lower value would protect the noise itself.";
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Settings settings{
            .strength = parameters.real("strength"),
            .scales = static_cast<std::size_t>(parameters.integer("scales")),
            .amount = parameters.real("amount"),
            .falloff = parameters.real("falloff"),
            .colour_strength = parameters.real("colour_strength"),
            .hard = parameters.choice("shrinkage") == "hard",
            .protection = parameters.real("protection"),
        };
        const std::size_t channels = input.channels();
        const bool opponent =
            channels == 3 && parameters.choice("colour") == "brightness_and_colour";
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const std::size_t count = size.count();

        detail::WaveletMeasurementRun measured(input, opponent, context);
        Image output = Image::uninitialized(input.width(), input.height(), channels);
        output.metadata() = input.metadata();
        const double plane_share = (1.0 - final_share) / static_cast<double>(channels);
        detail::PlaneBuffer keep;

        if (opponent) {
            // Pixels with a NaN or infinite sample in any channel take no part.
            const auto r = input.plane(0);
            const auto g = input.plane(1);
            const auto b = input.plane(2);
            const std::array<std::span<const float>, 3> planes{r, g, b};
            const std::vector<std::uint8_t> usable = detail::finite_mask(planes, context);
            measured.values.masked = !usable.empty();
            for (std::size_t k = 0; k < 3; ++k) {
                // The plane I_k, held in output plane k until the decomposition has copied it;
                // that plane then collects the removed part.
                const auto plane = output.plane(k);
                const double first = plane_share * static_cast<double>(k);
                const double last = plane_share * static_cast<double>(k + 1);
                const double converted = first + final_share * (last - first);
                detail::parallel_for(count, samples_per_block, context.part(first, converted),
                                     [&](std::size_t begin, std::size_t end) {
                                         for (std::size_t i = begin; i < end; ++i) {
                                             const detail::Opponent o =
                                                 detail::to_opponent(r[i], g[i], b[i]);
                                             const double value =
                                                 k == 0 ? o.i1 : (k == 1 ? o.i2 : o.i3);
                                             plane[i] = detail::float_result(value);
                                         }
                                     });
                reduce_plane(plane, size, usable, settings, k == 0 ? 1.0 : settings.colour_strength,
                             k == 0 && settings.protection > 0.0, measured.values, k, keep, plane,
                             context.part(converted, last));
            }
            keep = {};
            detail::parallel_for(count, samples_per_block, context.part(1.0 - final_share, 1.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     const auto o0 = output.plane(0);
                                     const auto o1 = output.plane(1);
                                     const auto o2 = output.plane(2);
                                     for (std::size_t i = begin; i < end; ++i) {
                                         if (!usable.empty() && usable[i] == 0) {
                                             o0[i] = r[i];
                                             o1[i] = g[i];
                                             o2[i] = b[i];
                                             continue;
                                         }
                                         detail::Opponent o = detail::to_opponent(r[i], g[i], b[i]);
                                         o.i1 -= static_cast<double>(o0[i]);
                                         o.i2 -= static_cast<double>(o1[i]);
                                         o.i3 -= static_cast<double>(o2[i]);
                                         const detail::Rgb rgb = detail::from_opponent(o);
                                         o0[i] = detail::float_result(rgb.r);
                                         o1[i] = detail::float_result(rgb.g);
                                         o2[i] = detail::float_result(rgb.b);
                                     }
                                 });
            measured.store();
            return output;
        }

        const double channel_share = 1.0 / static_cast<double>(channels);
        for (std::size_t c = 0; c < channels; ++c) {
            const auto plane = input.plane(c);
            const auto target = output.plane(c);
            const std::vector<std::uint8_t> usable =
                detail::finite_mask(std::span<const std::span<const float>>(&plane, 1), context);
            measured.values.masked |= !usable.empty();
            const bool any_usable =
                usable.empty() || std::find(usable.begin(), usable.end(), 1) != usable.end();
            const ExecutionContext part = context.part(channel_share * static_cast<double>(c),
                                                       channel_share * static_cast<double>(c + 1));
            if (any_usable) {
                reduce_plane(plane, size, usable, settings, 1.0, settings.protection > 0.0,
                             measured.values, c, keep, target, part.part(0.0, 1.0 - final_share));
            } else {
                std::fill(target.begin(), target.end(), 0.0F);
            }
            detail::parallel_for(count, samples_per_block, part.part(1.0 - final_share, 1.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         target[i] = !usable.empty() && usable[i] == 0
                                                         ? plane[i]
                                                         : detail::float_result(
                                                               static_cast<double>(plane[i]) -
                                                               static_cast<double>(target[i]));
                                     }
                                 });
        }
        measured.store();
        return output;
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        const detail::FastNoiseReduction settings{
            .strength = parameters.real("strength"),
            .scales = static_cast<std::size_t>(parameters.integer("scales")),
            .amount = parameters.real("amount"),
            .falloff = parameters.real("falloff"),
            .colour_strength = parameters.real("colour_strength"),
            .hard = parameters.choice("shrinkage") == "hard",
            .protection = parameters.real("protection"),
            .joint =
                input.channels() == 3 && parameters.choice("colour") == "brightness_and_colour",
        };
        return detail::fast_wavelet_noise_reduction_on_gpu(input, settings, context);
    }
};

} // namespace

std::unique_ptr<Process> make_wavelet_noise_reduction() {
    return std::make_unique<WaveletNoiseReduction>();
}

} // namespace starbench::processes
