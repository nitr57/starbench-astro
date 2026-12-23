// SPDX-License-Identifier: GPL-3.0-or-later

// wavelet_sharpening: strengthens the small-scale details of an image, layer by layer of its
// multiscale decomposition, without strengthening the noise, and limits the dark rings that
// sharpening draws around stars.
//
// Method, for each plane that is treated (each channel, or the brightness plane I1 of
// multiscale/opponent_colour.h):
//
// 1. The plane is decomposed with the starlet transform (multiscale/starlet.h; J. L. Starck and
//    F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer 2006, chapter 2) into
//    the detail layers w_1 .. w_J, J = scales, and its noise sigma is estimated from its
//    multiresolution support (multiscale/noise_estimate.h), giving the noise of layer j as
//    sigma_j = sigma e_j.
//
// 2. Enhancement of the layers: a coefficient w of layer j gains
//        g_j sign(w) max(|w| - t_j, 0),   g_j = amount * falloff^(j-1),   t_j = k sigma_j,
//    with k the noise threshold. Only the part of a coefficient above the noise threshold grows,
//    so the noise (almost all of it below k sigma_j for k = 3) is not amplified, and the change
//    is continuous in w, so no edge appears where coefficients cross the threshold. The large
//    positive coefficients of a star's core grow while the faint negative ring around it, mostly
//    below the threshold, does not: sharpened stars gain light (in tests at the defaults about
//    1.5 times the flux within 8 pixels of stars of 20 to 100 noise widths). Amplifying
//    the detail layers of a multiscale decomposition is the classic multiscale sharpening (see
//    Starck, Murtagh and Bijaoui, "Image Processing and Data Analysis: The Multiscale Approach",
//    Cambridge University Press 1998, on enhancing wavelet coefficients); the noise threshold in
//    this form, and the rule below, are Starbench's own.
//
// 3. Deringing (Starbench's own rule): enhancing the layers around a star deepens the negative
//    ring that each layer has around a bright point, which shows as a dark ring in the
//    background. The sharpened value may not fall below a bound: the smaller of the original
//    value and floor + texture. The floor is the darkest value of the plane smoothed at the
//    second scale, c_2 (about 9 by 9 pixels; c_1 when only one layer is enhanced), within the
//    reach of the coarsest enhanced layer, 2 (2^J - 1) pixels (a local minimum, which is
//    piecewise constant), smoothed with the kernels of the first J scales so that it has no
//    steps. c_2 rather than c_1, because the minimum of a noisier plane lies further below the
//    background (in a real stacked image by about 2 noise widths for c_1, against 1.4 for
//    c_2), which allows a visible ring. The texture is the pixel's own
//    first-layer detail, original - c_1, limited to the noise threshold of that layer (+-t_1):
//    the part of the pixel-to-pixel texture that the noise threshold calls noise, so that a
//    pixel held at the bound keeps its grain instead of looking flat, while the structure of a
//    star (far above t_1) does not lower the bound. Where the sharpened value falls below the
//    bound, the shortfall is reduced by the factor deringing (1 removes it). So no pixel
//    becomes darker than the darkest smoothed level nearby, give or take the noise; a star on
//    an even background without noise gets no dark ring at all. The bright side, the higher
//    peaks of sharpened stars, is not limited; neither can a dark structure become darker than
//    the darkest smoothed level within reach, which limits the sharpening of dark lanes (lower
//    deringing allows it).
//
// The result is the input plus the change. In brightness mode with_brightness changes the
// mean I1 and keeps the channel ratios from six widths of the sky noise of I1 above black.
// Up to two widths it adds the change to each channel so that colour noise cannot grow, with
// a smooth transition between the two. A change to zero or below is always added. The guard
// uses brightness_noise as in Unsharp Mask and Multiscale Detail. The thresholds of the layers
// still use the noise from the multiresolution support.
//
// Memory, besides the input and the result: for the plane being treated, the two planes of the
// decomposition (multiscale/starlet.h) and, with deringing, c_1 and the floor; with special
// values also the mask and the sums of the weights. In tests on a mono image of 61 million
// samples the peak was 4.2 planes above reading and writing.
//
// Special values: samples that are NaN or infinite (in brightness mode: pixels with such a
// sample in any channel) take no part in the decomposition, the measurement or the floor, and
// keep their values. Nothing is clipped.

#include "multiscale/neighbour_noise.h"
#include "multiscale/noise_estimate.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/wavelet_fast.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration wavelet_sharpening_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "wavelet_sharpening";
    declaration.label = "Wavelet Sharpening";
    declaration.summary = "Brings out fine detail and makes stars smaller by strengthening the "
                          "small structures of the image, but not its noise.";
    declaration.description =
        "Sharpens an image: the fine structure of galaxies, nebulae and dust lanes becomes more "
        "distinct and stars become smaller and crisper. The image is split into layers of "
        "details of different sizes (1 to 2 pixels, 2 to 4, 4 to 8 and so on), and the "
        "smallest layers are strengthened. The noise is measured from the image itself, and "
        "only the part of each detail that stands out from the noise is strengthened, so the "
        "background does not get grainier.\n"
        "\n"
        "Use it after noise reduction, on the linear image or after stretching. Look at the "
        "result at 100 %: too much Amount makes stars look hard and structure look etched. "
        "Sharpening tends to draw dark rings around stars; the ring limit (Deringing) keeps the "
        "sharpened image from becoming darker around a star than the background nearby already "
        "was. Colour images are sharpened channel by channel by default, which keeps the colour "
        "of stars and their surroundings. Brightness only keeps the ratios of red, green and "
        "blue in bright pixels. Near black it adds the same amount to all three to avoid "
        "amplifying colour noise. The change is gradual, between two and six widths of the "
        "sky noise above black.\n"
        "\n"
        "Amount is how strongly the finest layer is strengthened (1 doubles the part of its "
        "details above the noise), Scales how many layers are strengthened, and Falloff how "
        "the strength changes from one layer to the next larger one.\n"
        "\n"
        "Sharpened stars become smaller but brighter: their cores gain light, so the process is "
        "not suited to images that are measured afterwards. Values are not clipped: sharpened "
        "stars can become brighter than white. Pixels without "
        "a value (NaN) or with an infinite value keep their value and do not affect their "
        "neighbours.";
    declaration.keeps_size = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // A reduced preview: it measures the noise at the finest scale of the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    // The fast variant for previews; see wavelet_fast.cpp.
    declaration.fast_gpu =
        FastGpuImplementation{.tolerance = detail::fast_wavelet_sharpening_tolerance,
                              .outlier_fraction = detail::fast_wavelet_sharpening_outliers,
                              .outweighs_copying = true};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How strongly details are strengthened: 0.5 is gentle, 1 (the default) "
                    "doubles the part of the finest details that stands out from the noise, 3 "
                    "and more is strong.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.05,
                                  .maximum = 5.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "scales",
            .label = "Scales",
            .help = "How many layers of detail are strengthened, from the finest: 1 sharpens "
                    "details of 1 to 2 pixels only, each further layer details twice as large. "
                    "2 or 3 suit most images; more brings out larger structure.",
            .kind = IntegerParameter{.default_value = 3,
                                     .minimum = 1,
                                     .maximum = 5,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "noise_threshold",
            .label = "Noise threshold",
            .help = "Details weaker than this many noise widths are left as they are, so that "
                    "the noise is not strengthened. Lower values sharpen fainter detail but also "
                    "make the background grainier.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 0.0,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "colour",
            .label = "Colour",
            .help = "How a colour image is sharpened. Each channel (the default) sharpens red, "
                    "green and blue on their own, so that the details keep their colour. "
                    "Brightness only keeps the ratios of the channels in bright pixels and "
                    "their differences near black to avoid amplifying colour noise. On a linear "
                    "image the faint rim of a coloured star therefore keeps the star's colour "
                    "where it should take that of the sky, wherever the rim lies six or more "
                    "widths of the sky noise above black and its sharpened brightness stays "
                    "above black. Mono images and images with other than three channels are "
                    "always sharpened channel by channel.",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = "each_channel",
                                                         .label = "Each channel",
                                                         .help = "Sharpens red, green and blue "
                                                                 "each on its own."},
                                            ChoiceOption{.identifier = "brightness",
                                                         .label = "Brightness only",
                                                         .help = "Changes red, green and blue by "
                                                                 "the same factor in bright pixels "
                                                                 "and by the same amount near "
                                                                 "black or when the result falls "
                                                                 "to black or below."},
                                        },
                                    .default_value = "each_channel"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "falloff",
            .label = "Falloff",
            .help = "Factor by which the strength changes from one layer to the next larger "
                    "one: below 1 the finest details are strengthened most, above 1 the larger "
                    "ones.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.25,
                                  .maximum = 2.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "deringing",
            .label = "Deringing",
            .help = "How much of a dark ring around stars and bright edges is prevented: where "
                    "sharpening would make the image darker than the darkest smoothed "
                    "background nearby, 1 (the default) stops it there and 0 lets it go.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
        },
    };
    return declaration;
}

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// Share of the progress range of each plane that goes to the work on the layers.
constexpr double layer_work_share = 0.25;

/// Shares of the progress range of each plane: the decomposition with the work on the layers,
/// then the floor of the deringing, then the final pass.
constexpr double decomposition_share = 0.8;
constexpr double floor_share = 0.15;

struct Settings {
    double amount = 0.0;
    std::size_t scales = 0;
    double noise_threshold = 0.0;
    double falloff = 0.0;
    double deringing = 0.0;
};

/// What the deringing rule (step 3 at the top of this file) needs for each sample of a plane.
struct Deringing {
    /// c_1, the plane smoothed at the first scale.
    detail::PlaneBuffer level;
    /// The smoothed local minimum of c_2, or of c_1 when only one layer is enhanced.
    detail::PlaneBuffer floor;
    /// The noise threshold of the first layer, t_1.
    double texture_limit = 0.0;
};

/// Sharpens one plane: writes the change into change (which may be the plane: the plane is read
/// only before the first visit), and fills deringing (left empty when settings.deringing is 0).
void sharpen_plane(std::span<const float> plane, detail::PlaneSize size,
                   std::span<const std::uint8_t> usable, const Settings& settings,
                   std::span<float> change, Deringing& deringing, std::optional<double>& cached,
                   const ExecutionContext& context) {
    std::vector<double> thresholds(settings.scales);
    deringing = Deringing{};
    detail::for_each_starlet_layer(
        plane, size, settings.scales, usable, context.part(0.0, decomposition_share),
        layer_work_share,
        [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
            const ExecutionContext& part) {
            if (layer == 0) {
                // finer is the plane itself.
                if (!cached) {
                    cached = detail::noise_sigma(finer, size, usable, part.part(0.0, 0.5));
                }
                const double sigma = *cached;
                for (std::size_t j = 0; j < settings.scales; ++j) {
                    thresholds[j] =
                        settings.noise_threshold * sigma * detail::starlet_noise_factor(j);
                }
                detail::fill_plane(change, 0.0F, part);
                if (settings.deringing > 0.0) {
                    deringing.level.resize(coarser.size());
                    detail::copy_plane(coarser, deringing.level, part);
                    deringing.texture_limit = thresholds[0];
                }
            }
            // The floor starts from c_2, or from c_1 when only one layer is enhanced.
            if (settings.deringing > 0.0 && (layer == 1 || settings.scales == 1)) {
                deringing.floor.resize(coarser.size());
                detail::copy_plane(coarser, deringing.floor, part);
            }
            const double threshold = thresholds[layer];
            const double gain =
                settings.amount * std::pow(settings.falloff, static_cast<double>(layer));
            detail::parallel_for(
                size.count(), samples_per_block, part.part(layer == 0 ? 0.5 : 0.0, 1.0),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (!usable.empty() && usable[i] == 0) {
                            continue;
                        }
                        const double w =
                            static_cast<double>(finer[i]) - static_cast<double>(coarser[i]);
                        const double excess = std::max(std::abs(w) - threshold, 0.0);
                        if (excess > 0.0) {
                            const double added = gain * (w < 0.0 ? -excess : excess);
                            change[i] =
                                detail::float_result(static_cast<double>(change[i]) + added);
                        }
                    }
                });
        });
    if (settings.deringing > 0.0) {
        const ExecutionContext part =
            context.part(decomposition_share, decomposition_share + floor_share);
        detail::PlaneBuffer& floor = deringing.floor;
        detail::local_minimum(floor, size, detail::starlet_reach(settings.scales), usable,
                              part.part(0.0, 0.4));
        std::vector<float> denominators;
        const double step = 0.6 / static_cast<double>(settings.scales);
        for (std::size_t j = 0; j < settings.scales; ++j) {
            detail::smooth_plane(floor, floor, size, detail::starlet_kernel(j), usable,
                                 denominators,
                                 part.part(0.4 + step * static_cast<double>(j),
                                           0.4 + step * static_cast<double>(j + 1)));
        }
    }
}

/// The sharpened value of sample i with the original value original and the change, with the
/// deringing rule (step 3 at the top of this file).
double sharpened(double original, double change, const Deringing& deringing, std::size_t i,
                 double factor) {
    const double value = original + change;
    if (deringing.floor.empty() || !(change < 0.0)) {
        return value;
    }
    const double limit = deringing.texture_limit;
    const double texture =
        std::clamp(original - static_cast<double>(deringing.level[i]), -limit, limit);
    const double bound = std::min(original, static_cast<double>(deringing.floor[i]) + texture);
    return value < bound ? value + factor * (bound - value) : value;
}

class WaveletSharpening final : public Process {
  public:
    WaveletSharpening() : Process(wavelet_sharpening_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Settings settings{
            .amount = parameters.real("amount"),
            .scales = static_cast<std::size_t>(parameters.integer("scales")),
            .noise_threshold = parameters.real("noise_threshold"),
            .falloff = parameters.real("falloff"),
            .deringing = parameters.real("deringing"),
        };
        const std::size_t channels = input.channels();
        const bool brightness = channels == 3 && parameters.choice("colour") == "brightness";
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const std::size_t count = size.count();
        const double factor = settings.deringing;

        detail::WaveletMeasurementRun measured(input, brightness, context);
        Image output = Image::uninitialized(input.width(), input.height(), channels);
        output.metadata() = input.metadata();
        Deringing deringing;

        if (brightness) {
            const auto r = input.plane(0);
            const auto g = input.plane(1);
            const auto b = input.plane(2);
            const std::array<std::span<const float>, 3> planes{r, g, b};
            const std::vector<std::uint8_t> usable = detail::finite_mask(planes, context);
            measured.values.masked = !usable.empty();
            const auto o0 = output.plane(0);
            const auto o1 = output.plane(1);
            const auto o2 = output.plane(2);
            // The brightness plane, held in output plane 0 until the decomposition has copied
            // it; that plane then collects the change.
            detail::parallel_for(count, samples_per_block, context.part(0.0, 0.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         o0[i] = detail::float_result(
                                             detail::to_opponent(r[i], g[i], b[i]).i1);
                                     }
                                 });
            if (!measured.values.guard_sigma) {
                measured.values.guard_sigma =
                    detail::brightness_noise(input, context.part(0.0, 0.02));
            }
            const detail::BrightnessGuard guard(*measured.values.guard_sigma);
            const ExecutionContext sharpening = context.part(0.02, 1.0);
            sharpen_plane(o0, size, usable, settings, o0, deringing, measured.values.sigma[0],
                          sharpening);
            detail::parallel_for(
                count, samples_per_block, sharpening.part(decomposition_share + floor_share, 1.0),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (!usable.empty() && usable[i] == 0) {
                            o0[i] = r[i];
                            o1[i] = g[i];
                            o2[i] = b[i];
                            continue;
                        }
                        const double i1 = detail::to_opponent(r[i], g[i], b[i]).i1;
                        const double result =
                            sharpened(i1, static_cast<double>(o0[i]), deringing, i, factor);
                        const detail::Rgb rgb =
                            detail::with_brightness(r[i], g[i], b[i], i1, result, guard);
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
            const ExecutionContext part = context.part(channel_share * static_cast<double>(c),
                                                       channel_share * static_cast<double>(c + 1));
            measured.values.masked |= !usable.empty();
            const bool any_usable =
                usable.empty() || std::find(usable.begin(), usable.end(), 1) != usable.end();
            if (any_usable) {
                sharpen_plane(plane, size, usable, settings, target, deringing,
                              measured.values.sigma[c], part);
            } else {
                std::fill(target.begin(), target.end(), 0.0F);
                deringing = Deringing{};
            }
            detail::parallel_for(
                count, samples_per_block, part.part(decomposition_share + floor_share, 1.0),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (!usable.empty() && usable[i] == 0) {
                            target[i] = plane[i];
                            continue;
                        }
                        target[i] = detail::float_result(sharpened(
                            plane[i], static_cast<double>(target[i]), deringing, i, factor));
                    }
                });
        }
        measured.store();
        return output;
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        const detail::FastSharpening settings{
            .amount = parameters.real("amount"),
            .scales = static_cast<std::size_t>(parameters.integer("scales")),
            .noise_threshold = parameters.real("noise_threshold"),
            .falloff = parameters.real("falloff"),
            .deringing = parameters.real("deringing"),
            .joint = input.channels() == 3 && parameters.choice("colour") == "brightness",
        };
        // Settings beyond the error bound of the variant: the reference computes them.
        if (!detail::fast_sharpening_covers(settings)) {
            context.report_processor();
            return compute(input, parameters, context);
        }
        return detail::fast_wavelet_sharpening_on_gpu(input, settings, context);
    }
};

} // namespace

std::unique_ptr<Process> make_wavelet_sharpening() { return std::make_unique<WaveletSharpening>(); }

} // namespace starbench::processes
