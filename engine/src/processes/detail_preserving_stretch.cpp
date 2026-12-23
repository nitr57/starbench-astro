// SPDX-License-Identifier: GPL-3.0-or-later

// detail_preserving_stretch: takes a linear image to finished tones in one step. The sky sets the
// black point and the curve of the faint end; at every pixel the curve then adapts to the
// brightness of the pixel's surroundings, found by a multiscale analysis that stops at the scale
// where a much brighter or much darker structure begins, so that bright cores and stars are
// compressed into the range without burning out, faint structure keeps the contrast of the
// plain stretch, and no dark ring forms around a star.
//
// The curve. The midtone transfer function of Histogram Stretch (processes/midtone_transfer.h)
// with midtone m is, with sigma = m / (1 - 2 m),
//
//     F(x; sigma) = x (1 + sigma) / (x + sigma),
//
// the response of K. I. Naka and W. A. H. Rushton (J. Physiol. 185, 1966) with semi-saturation
// sigma, scaled so that 1 stays 1. A global stretch gives every pixel one sigma. Here sigma
// follows the brightness A of the pixel's surroundings,
//
//     sigma(A) = sigma_0 + h A^2 / (A + a),
//
// as E. Reinhard and K. Devlin, "Dynamic range reduction inspired by photoreceptor physiology",
// IEEE Transactions on Visualization and Computer Graphics 11 (2005), 13-24, let the
// semi-saturation follow a mix of the global and the local light: where the surroundings are
// bright the curve moves up with them, so that a core keeps the contrast of its own range instead
// of being pressed against white; F at x = A has the slope sigma (1 + sigma) / (A + sigma)^2,
// which for sigma ~ h A is about 1 / ((1 + h)^2 A) / h against sigma_0 / A^2 of the global curve.
// h is Highlight protection (0 gives the global curve, a plain midtone stretch). The knee a is
// Starbench's: below it A^2 / (A + a) is small and the large-scale contrast stays that of the
// global curve, above it the adaptation takes over (Contrast recovery r sets a = r sigma_min / h,
// below).
//
// Steps:
// 1. Neutral background (two channels or more, on by default): per channel the sky m_k, the median
//    of its finite samples above 0; each channel is lowered by o_k = m_k - min m_k, which removes
//    an additive colour cast of the sky and keeps linearity. Off, o_k = 0.
// 2. The brightness Y of each pixel from the samples v_k - o_k: the sample (one channel), the
//    BT.709 luminance (three), the mean (others), in double precision rounded to float.
// 3. The sky of Y (processes/sky_measure.h): its median m, its noise width w from the darker half,
//    the black point b = max(darkest sample, m - k w) with k Shadow clipping for positive w,
//    or b = 0 if w is not positive. After the black point
//    x = (Y - b) / (1 - b); the sky lies at x_s = (m - b) / (1 - b) and the noise at
//    s_n = w / (1 - b). A sky at or above 1 is refused (the image is not scaled to 0..1); a sky
//    after the black point at or above Background target t leaves the image as it is, with a
//    caution: it looks stretched already (so the process as an adjustment layer above a stretch,
//    or applied twice, does no harm).
// 4. The curve of the sky: sigma_sky = x_s (1 - t) / (t - x_s), so that F(x_s; sigma_sky) = t
//    (the midtone midtone_for(x_s, t)). With sigma_min = sigma_sky - h x_s, the knee is
//    a = r sigma_min / h (0 for h = 0), and sigma_0 = sigma_sky - h x_s^2 / (x_s + a), so that a
//    pixel whose surroundings are the sky (A = x_s) takes sigma_sky: the sky lands on the target.
//    sigma_min > 0 for t < 1/2 and h <= 1, so sigma_0 > 0.
// 5. The surroundings A, by scale selection over the starlet transform of x (multiscale/
//    starlet.h: c_0 = x, c_{j+1} = c_j smoothed with the B3 spline (1, 4, 6, 4, 1) / 16 at spacing
//    2^j; J. L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer
//    2006, chapter 2), for j = 0 .. L-1 with L Scale separation:
//
//        d_j    = max(0, |c_j - c_{j+1}| - 3 s_n e_j)          e_j: starlet_noise_factor(j)
//        r_j    = d_j / (max(0, min(c_j, c_{j+1})) + x_s)
//        rho_j  = exp(-(r_j / g)^2),  g = 0.05 where c_{j+1} > c_j, else 0.5
//        A     += pi_j (1 - rho_j) c_j,    pi_{j+1} = pi_j rho_j,  pi_0 = 1
//
//    and A = max(0, A + pi_L c_L). rho_j is the chance that the surroundings go on to the next
//    scale: near 1 where c_{j+1} differs from c_j by no more than the noise of layer j or a small
//    share of the darker of the two, near 0 where the next scale takes in a much brighter or
//    darker structure. This is the scale selection of E. Reinhard, M. Stark, P. Shirley and
//    J. Ferwerda, "Photographic tone reproduction for digital images", ACM Transactions on
//    Graphics 21 (2002), 267-276 (the largest scale around a pixel without a strong contrast in
//    it, there with a threshold on a centre-surround difference of Gaussians), made continuous by
//    the soft gate and measured against the noise of each layer, so that noise does not stop it.
//    A step to brighter surroundings stops at a tenth of the relative difference that a step to
//    darker ones needs: a pixel of the sky beside a star does not take in the star (that would be
//    the dark ring, the halo, of local operators), while a pixel inside a bright structure (a
//    star, a core) takes its own level and is compressed with it. On the sky far from any
//    structure the gate never stops and A is the sky smoothed L times. What is left: the first
//    layers let through, as noise, the wing of a star a few pixels away, so that the sky 4 to 7
//    pixels from a star stops at a level about a third of x_s above the sky. With the default
//    knee that darkens the ring by less than the noise of the plain stretch averaged over 36
//    stars (tests/detail_preserving_stretch_test.cpp); with a high Background target or no
//    Contrast recovery, where the curve at the sky is steeper in sigma, by up to 0.01.
// 6. Each pixel: x^ = x limited to 0..1, sigma = sigma(A), y = F(x^; sigma) (0 at x^ = 0).
//    Pointwise y rises with x for every A. On a smooth area (A = x) y rises with x as well: dy/dx
//    has the sign of sigma (1 + sigma) - x (1 - x) sigma', and with sigma' = h (1 - a^2 / (x +
//    a)^2) <= h and sigma >= sigma_0 + h x^2 / (x + a), what is left is at least
//    sigma_0 - h a x^2 / (x + a)^2 >= sigma_0 - h a >= sigma_0 - r sigma_min >= 0. So the knee is
//    as high as it can be without the curve of smooth areas falling anywhere.
// 7. Colour (two channels or more): every channel after the offsets and the black point,
//    u_k = (v_k - o_k - b) / (1 - b), is multiplied by the factor y / x^ of the brightness
//    (u_k below 0 becomes 0), which keeps the ratios of the channels of the linear image and so
//    the hue and the saturation of the light (R. Lupton et al., PASP 116 (2004), 133). With L the
//    brightness of the result, Colour saturation s moves every channel to L + s (u - L). A
//    channel that would leave 0..1 is brought back by moving the whole pixel towards the grey of
//    L just as far as needed (L + lambda (u - L)), which keeps L and the hue: highlights turn
//    white rather than changing colour. A pixel with x^ = 0 is black.
//
// Special values. A pixel whose brightness is not finite (a NaN or infinite sample) takes no
// part in the measurements nor in the smoothings (normalised convolution, as in
// multiscale/plane_filters.h); A is still found there from its neighbours, and each of its finite
// samples goes through F after the black point on its own; NaN stays NaN, +infinity becomes 1 and
// -infinity 0. Samples above 1 are white, below the black point black.
//
// Tiles. The result of a pixel depends on the pixels within 2 (2^L - 1) of it (the reach of the
// smoothings). The image is computed in tiles with that margin: within a tile every smoothing
// works on the whole padded rectangle, mirrored at the borders of the image (mirror_index of
// plane_filters.h) and clamped at the edges of the rectangle inside the image; the values the
// clamping spoils spread inwards by the reach of each further smoothing and never reach the core.
// The result is therefore the same for every tile size and number of threads, bit for bit. A
// tile's core has at least 256 pixels and twice the margin on a side. The working memory is per
// thread: five planes of floats of a padded tile (six with special values, and a byte per
// pixel), for five layers (380 x 380 pixels) 3 MB, for seven (1016 x 1016) 21 MB; besides, the
// image and the result, and for the measurements one brightness plane of floats.
//
// Precision. The planes c_j, A and pi are stored as floats, every operation on them is in double
// precision and rounded once when stored; the result is rounded once. On a GPU device
// (detail_preserving_stretch.comp) the same tiles and operations run in 32-bit floats with the
// statistics of the CPU. Each smoothing there differs from the CPU's by a few units in the last
// place of the largest sample within its reach, which moves r_j by about 2^-22 c / (min c + x_s):
// where the gate is steep (r_j near g) the two c lie within g of each other, so the change of
// rho_j stays near 10 2^-22 and that of A is its product with |c_j - c_{j+1}|, below 10^-6 of the
// level; where the two differ by much, rho_j is 0 or 1 on both. sigma and F then add a few units
// in the last place. Measured on the synthetic fields of the tests (stars from faint to
// saturated, a core spanning three orders of magnitude, noise), at most 3.3e-6 apart; the
// declared tolerance is 2e-5. Images with samples that are not finite run on the CPU.
//
// Read as well, nothing taken: J. Conejero, "MultiscaleAdaptiveStretch Released", PixInsight
// Development (Pleiades Astrophoto), 30 December 2025,
// https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-released.7/;
// V. Peris, "The MultiscaleAdaptiveStretch Tool", same site, 30 December 2025,
// https://pixinsight.net/dev/index.php?articles/the-multiscaleadaptivestretch-tool.6/; and
// V. Peris, "MultiscaleAdaptiveStretch Version 1.1 Released", same site, 27 January 2026,
// https://pixinsight.net/dev/index.php?articles/multiscaleadaptivestretch-version-1-1-released.11/.
// The measurement of the sky is that of Statistical Stretch; sky_measure.h names its origin. Also
// compared, nothing else taken: WaveScale HDR and Statistical Stretch of Seti Astro Suite Pro
// (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro). The literature on
// local tone mapping weighed and not followed: the base and detail of F. Durand and J. Dorsey, ACM
// Transactions on Graphics 21 (2002), 257-266, and the multiscale retinex of D. J. Jobson, Z.
// Rahman and G. A. Woodell, IEEE Transactions on Image Processing 6 (1997), 965-976, keep the
// detail at its ratio to its surroundings, which turns a star a thousand times brighter than the
// sky white and darkens the sky around it; the local Laplacian filters of S. Paris, S. W. Hasinoff
// and J. Kautz, ACM Transactions on Graphics 30 (2011), 68, are free of halos but remap the image
// once per level of brightness; exposure fusion (T. Mertens, J. Kautz and F. Van Reeth, Computer
// Graphics Forum 28 (2009), 161-171) blends several stretches by weights whose seams follow the
// image.

#include "processes/detail_preserving_stretch.h"

#include "gpu/tiled_kernel.h"
#include "kernels/detail_preserving_stretch.comp.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "process/credits.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "processes/midtone_transfer.h"
#include "processes/sky_measure.h"
#include "tiling/tile_plan.h"

#include <starbench/data_numbers.h>
#include <starbench/gpu.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

constexpr const char* label = "Detail-Preserving Stretch";

ProcessDeclaration detail_preserving_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(detail_preserving_stretch_identifier);
    declaration.label = label;
    declaration.summary = "Takes a linear image to finished tones in one step: the sky to a chosen "
                          "brightness, bright cores and stars into the range without burning "
                          "out, adapting the curve to the surroundings of every pixel.";
    declaration.description =
        "Makes a linear image, as it comes from stacking, into a finished picture in one step. "
        "It measures the sky and its noise, puts the black point a few noise widths below the "
        "sky, and brings the sky to Background target with the midtone curve of Histogram "
        "Stretch. Where the surroundings of a pixel are brighter than the sky, the curve moves "
        "up with them: the core of a galaxy, a bright nebula and the stars are pressed into the "
        "range instead of burning out to white, and the structure inside them stays visible. "
        "The surroundings are found at several scales, up to Scale separation, and stop where a "
        "much brighter structure begins, so that the sky next to a star or a core keeps its "
        "brightness and no dark ring forms around them. Faint structure keeps the contrast the "
        "plain stretch gives it, and the noise of the sky is not lifted more than by that "
        "stretch.\n"
        "\n"
        "Highlight protection says how far bright areas are adapted: 0 gives the plain midtone "
        "stretch of the whole image to the target, 1 the strongest compression. Contrast "
        "recovery keeps the contrast between large areas of medium brightness, such as the arms "
        "and the disc of a galaxy against the sky, closer to that of the plain stretch, and "
        "leaves the adaptation to the brightest parts.\n"
        "\n"
        "Colour images: the brightness of each pixel is stretched and every channel is "
        "multiplied by the same factor, so the colours of the linear image are kept, also in "
        "the stars; Colour saturation weakens or strengthens them. A colour that would go beyond "
        "white turns towards white. Neutral background first lowers each channel so that the "
        "sky is grey; calibrate the colours beforehand, since a colour cast of the stars and "
        "the objects stays.\n"
        "\n"
        "Use it on the linear image after gradient removal and colour calibration. An image "
        "whose sky is already at or above the target, such as one stretched before, is left as "
        "it is, with a message. It reports what it measured. Pixels without a value stay "
        "without a value; values above 1 become white. It stops with a message, and leaves the "
        "image unchanged, if no sample is above 0 or if the sky is at or above 1. As an adjustment "
        "layer it leaves the picture below as it is where that picture's sky is at or above 1, and "
        "says so.";
    declaration.credits = {detail::seti_astro_suite_pro_credit(
        CreditKind::idea, "Statistical Stretch", "noise of the sky and the black point")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    declaration.assumes_unit_range = true;
    // It reads neighbours and measures the whole image.
    declaration.pointwise = false;
    declaration.gpu = GpuImplementation{.tolerance = detail::adaptive_stretch_gpu_tolerance};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "background_target",
            .label = "Background target",
            .help = "Brightness the sky should have after the stretch, from 0 (black) to 1 "
                    "(white). Around 0.15 gives a dark sky with the faint parts visible; higher "
                    "values bring out the faintest parts together with their noise.",
            .kind = RealParameter{.default_value = 0.15,
                                  .minimum = 0.02,
                                  .maximum = 0.45,
                                  .step = 0.005,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "shadow_clipping",
            .label = "Shadow clipping",
            .help = "How far below the sky the black point lies, in noise widths of the sky. "
                    "Smaller values make the stretch stronger: the faint parts just above the sky "
                    "rise further and the background turns darker and harder, with more of its "
                    "noise clipped to black. Larger values give a softer stretch.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 0.5,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "highlight_protection",
            .label = "Highlight protection",
            .help = "How far the curve follows bright surroundings, so that bright cores and "
                    "stars stay below white and keep their structure. 0 stretches every pixel with "
                    "the same curve, one of Histogram Stretch; in a colour image it acts on the "
                    "brightness of the pixel, and all channels get the same factor. Higher values "
                    "compress bright areas more and bring out more inside them, at the cost of "
                    "their brightness against the sky.",
            .kind = RealParameter{.default_value = 0.6,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "contrast_recovery",
            .label = "Contrast recovery",
            .help = "How much of the contrast of the plain stretch areas of medium brightness "
                    "keep. 0 adapts them as much as the brightest; 1 leaves them closer to the "
                    "plain stretch and adapts mainly the brightest parts, which gives more "
                    "contrast between a galaxy's disc and the sky. Has no effect without "
                    "Highlight protection.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "scale_separation",
            .label = "Scale separation",
            .help = "The largest scale at which the surroundings of a pixel are measured, in "
                    "layers: layer n reaches structures of about 2^n pixels (5: 32 pixels). "
                    "Larger values let wider areas share one curve, which keeps their contrast "
                    "within them; smaller values adapt smaller areas on their own.",
            .kind = IntegerParameter{.default_value = 5,
                                     .minimum = 3,
                                     .maximum = 7,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = "layers"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "colour_saturation",
            .label = "Colour saturation",
            .help = "For colour images: 1 keeps the colours of the linear image, which the "
                    "stretch carries over unchanged; lower values move every pixel towards grey, "
                    "higher values away from it. Mono images are not affected.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 2.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
            .group = "Colour",
        },
        ParameterDeclaration{
            .identifier = "neutral_background",
            .label = "Neutral background",
            .help = "For colour images: lowers each channel by what its sky has more than the "
                    "darkest channel's, so that the sky turns grey. Off keeps the colour of the "
                    "sky. Mono images are not affected.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = false,
            .group = "Colour",
        },
    };
    return declaration;
}

/// A number for a message: six significant digits are enough to recognise a value.
std::string message_number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// "red", "channel 4", for messages.
std::string channel_word(std::size_t channel, std::size_t channels) {
    if (channels == 3) {
        constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
        return colours[channel];
    }
    return "channel " + std::to_string(channel + 1);
}

/// Share of the progress range taken by the measurements.
constexpr double measuring_share = 0.25;

} // namespace

} // namespace starbench::processes

namespace starbench::detail {

namespace {

using processes::label;

/// The brightness of a pixel from samples already lowered by their offsets.
template <typename Sample>
double brightness_of(StretchBrightness kind, std::span<const Sample> samples) {
    switch (kind) {
    case StretchBrightness::sample:
        return static_cast<double>(samples[0]);
    case StretchBrightness::luminance:
        return (luminance_red * static_cast<double>(samples[0]) +
                luminance_green * static_cast<double>(samples[1])) +
               luminance_blue * static_cast<double>(samples[2]);
    case StretchBrightness::mean:
        break;
    }
    double sum = 0.0;
    for (const Sample sample : samples) {
        sum += static_cast<double>(sample);
    }
    return sum / static_cast<double>(samples.size());
}

/// Pixels per block of the measuring loops.
constexpr std::size_t block_size = std::size_t{1} << 15U;

/// The brightness plane of step 2.
std::vector<float> offset_brightness_plane(const Image& image, StretchBrightness kind,
                                           std::span<const double> offsets,
                                           const ExecutionContext& context) {
    const std::size_t channels = image.channels();
    std::vector<float> plane(image.plane_size());
    parallel_for(plane.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
        std::vector<double> samples(channels);
        for (std::size_t i = begin; i < end; ++i) {
            for (std::size_t c = 0; c < channels; ++c) {
                samples[c] = static_cast<double>(image.plane(c)[i]) - offsets[c];
            }
            plane[i] = float_result(brightness_of<double>(kind, samples));
        }
    });
    return plane;
}

StretchBrightness brightness_kind(std::size_t channels) {
    if (channels == 1) {
        return StretchBrightness::sample;
    }
    return channels == 3 ? StretchBrightness::luminance : StretchBrightness::mean;
}

} // namespace

AdaptiveStretchPlan adaptive_stretch_plan(const Image& image, const ParameterSet& parameters,
                                          const ExecutionContext& context) {
    const double target = parameters.real("background_target");
    const double clipping = parameters.real("shadow_clipping");
    const double protection = parameters.real("highlight_protection");
    const double recovery = parameters.real("contrast_recovery");
    const std::size_t channels = image.channels();

    AdaptiveStretchPlan plan;
    plan.brightness = brightness_kind(channels);
    plan.saturation = parameters.real("colour_saturation");
    plan.layers = static_cast<std::size_t>(parameters.integer("scale_separation"));
    plan.protection = protection;
    DetailPreservingSettings& settings = plan.settings;
    const auto note = [&](const std::string& sentence) {
        settings.notes.push_back(sentence);
        context.report_message(sentence);
    };

    // 1. Neutral background.
    settings.offsets.assign(channels, 0.0);
    if (channels > 1 && parameters.boolean("neutral_background")) {
        std::vector<std::optional<SkyMeasure>> skies;
        double darkest = std::numeric_limits<double>::infinity();
        for (std::size_t c = 0; c < channels; ++c) {
            const auto share = static_cast<double>(channels);
            skies.push_back(measure_sky(image.plane(c),
                                        context.part(0.3 * static_cast<double>(c) / share,
                                                     0.3 * static_cast<double>(c + 1) / share)));
            if (skies.back()) {
                darkest = std::min(darkest, skies.back()->median);
            }
        }
        std::string lowered;
        for (std::size_t c = 0; c < channels; ++c) {
            if (skies[c] && skies[c]->median < 1.0) {
                settings.offsets[c] = skies[c]->median - darkest;
                if (settings.offsets[c] > 0.0) {
                    lowered += std::string(lowered.empty() ? "" : ", ") +
                               processes::channel_word(c, channels) + " by " +
                               processes::message_number(settings.offsets[c]);
                }
            }
        }
        if (!lowered.empty()) {
            note(std::string(label) + ": for a neutral sky, lowered " + lowered + ".");
        }
    }

    // 2 and 3. The brightness and its sky.
    const std::vector<float> plane =
        offset_brightness_plane(image, plan.brightness, settings.offsets, context.part(0.3, 0.4));
    plan.masked = !all_finite(std::span<const float>(plane), context);
    const std::optional<SkyMeasure> sky = measure_sky(plane, context.part(0.4, 1.0));
    if (!sky) {
        throw ProcessError(std::string(label) +
                           ": the image has no sample above 0, so there is no sky to measure.");
    }
    if (sky->median >= 1.0 && context.composite) {
        // The composite below an adjustment layer is taken as it is: a sky at white is a
        // stretched image.
        settings.sky = sky->median;
        settings.unchanged = true;
        const std::string sentence = std::string(label) +
                                     ": the sky is at or above white, so the image is left as "
                                     "it is.";
        settings.notes.push_back(sentence);
        context.report_caution(sentence);
        return plan;
    }
    if (sky->median >= 1.0) {
        throw ProcessError(unit_range_refusal(
            label, channels == 1 ? "the sky" : "the sky of the brightness", sky->median));
    }
    const double black = sky_black_point(*sky, clipping);
    settings.sky = sky->median;
    settings.noise = sky->noise_width;
    settings.black_point = black;
    plan.scale = 1.0 / (1.0 - black);
    const double background = (sky->median - black) * plan.scale;
    settings.background = background;
    plan.noise = sky->noise_width * plan.scale;
    if (background >= target) {
        settings.unchanged = true;
        const std::string sentence = std::string(label) + ": the sky after the black point (" +
                                     processes::message_number(background) +
                                     ") is at or above Background target (" +
                                     processes::message_number(target) +
                                     "): the image looks stretched already and is left as it is.";
        settings.notes.push_back(sentence);
        context.report_caution(sentence);
        return plan;
    }

    // 4. The curve of the sky and the knee.
    const double sigma_sky = background * (1.0 - target) / (target - background);
    const double sigma_min = sigma_sky - protection * background;
    plan.knee = protection > 0.0 ? recovery * sigma_min / protection : 0.0;
    plan.sigma_zero = sigma_sky - protection * background * background / (background + plan.knee);
    settings.midtone = midtone_for(background, target);
    settings.knee = protection > 0.0 ? plan.knee : 0.0;
    note(std::string(label) + ": sky " + processes::message_number(sky->median) + ", noise " +
         processes::message_number(sky->noise_width) + ", black point " +
         processes::message_number(black) + "; the sky after it, " +
         processes::message_number(background) + ", goes to " + processes::message_number(target) +
         " (midtone " + processes::message_number(settings.midtone) + ")" +
         (protection > 0.0 ? "; bright surroundings adapt the curve, by half of the full amount "
                             "at " +
                                 processes::message_number(plan.knee) + ", more above."
                           : "; every pixel takes that curve."));
    return plan;
}

std::size_t adaptive_stretch_margin(std::size_t layers) { return starlet_reach(layers); }

namespace {

/// The noise thresholds 3 s_n e_j of the layers.
std::vector<double> thresholds_of(const AdaptiveStretchPlan& plan) {
    std::vector<double> thresholds;
    for (std::size_t j = 0; j < plan.layers; ++j) {
        thresholds.push_back(gate_significance * plan.noise * starlet_noise_factor(j));
    }
    return thresholds;
}

/// The response F(x; sigma) for x in 0..1.
double response(double x, double sigma) { return x > 0.0 ? x * (1.0 + sigma) / (x + sigma) : 0.0; }

/// sigma(A) of step 6.
double semi_saturation(const AdaptiveStretchPlan& plan, double level) {
    if (!(level > 0.0)) {
        return plan.sigma_zero;
    }
    return plan.sigma_zero + plan.protection * level * level / (level + plan.knee);
}

/// A sample that is not finite as the result takes it: NaN stays, +infinity is white, -infinity
/// black.
float special_result(float sample) {
    if (std::isnan(sample)) {
        return sample;
    }
    return sample > 0.0F ? 1.0F : 0.0F;
}

/// The working planes of one tile.
struct TileWork {
    std::vector<float> current;
    std::vector<float> next;
    std::vector<float> row_sums;
    std::vector<float> row_weights;
    std::vector<float> level;
    std::vector<float> chance;
    std::vector<std::uint8_t> usable;
};

/// The positions of the five taps of the smoothing at spacing 2^j for every position of a line of
/// the padded rectangle: mirrored at the image's border, clamped to the rectangle.
std::vector<std::size_t> tap_positions(std::size_t origin, std::size_t length, std::size_t image,
                                       std::size_t spacing) {
    std::vector<std::size_t> taps(5 * length);
    for (std::size_t p = 0; p < length; ++p) {
        for (std::size_t k = 0; k < 5; ++k) {
            const std::ptrdiff_t offset =
                (static_cast<std::ptrdiff_t>(k) - 2) * static_cast<std::ptrdiff_t>(spacing);
            const std::size_t mirrored =
                mirror_index(static_cast<std::ptrdiff_t>(origin + p) + offset, image);
            const std::size_t clamped = std::clamp(mirrored, origin, origin + length - 1);
            taps[5 * p + k] = clamped - origin;
        }
    }
    return taps;
}

/// The B3 weights of the taps.
constexpr std::array<double, 5> b3{0.0625, 0.25, 0.375, 0.25, 0.0625};

/// c_{j+1} from c_j on the padded rectangle (rows, then columns), normalised over the usable
/// samples where some are not.
void smooth_tile(TileWork& work, const TileRect& padded, std::size_t width, std::size_t height,
                 std::size_t j, bool masked) {
    const std::size_t spacing = std::size_t{1} << j;
    const std::size_t w = padded.width;
    const std::size_t h = padded.height;
    const std::vector<std::size_t> columns = tap_positions(padded.x, w, width, spacing);
    const std::vector<std::size_t> rows = tap_positions(padded.y, h, height, spacing);
    for (std::size_t y = 0; y < h; ++y) {
        const float* line = work.current.data() + y * w;
        const std::uint8_t* usable = masked ? work.usable.data() + y * w : nullptr;
        for (std::size_t x = 0; x < w; ++x) {
            double sum = 0.0;
            double weight = 0.0;
            for (std::size_t k = 0; k < 5; ++k) {
                const std::size_t at = columns[5 * x + k];
                if (usable == nullptr || usable[at] != 0) {
                    sum += b3[k] * static_cast<double>(line[at]);
                    weight += b3[k];
                }
            }
            work.row_sums[y * w + x] = static_cast<float>(sum);
            if (masked) {
                work.row_weights[y * w + x] = static_cast<float>(weight);
            }
        }
    }
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            double sum = 0.0;
            double weight = 0.0;
            for (std::size_t k = 0; k < 5; ++k) {
                const std::size_t at = rows[5 * y + k] * w + x;
                sum += b3[k] * static_cast<double>(work.row_sums[at]);
                if (masked) {
                    weight += b3[k] * static_cast<double>(work.row_weights[at]);
                }
            }
            if (masked) {
                sum = weight > 0.0 ? sum / weight : 0.0;
            }
            work.next[y * w + x] = static_cast<float>(sum);
        }
    }
}

/// One step of the scale selection (step 5) over the padded rectangle.
void select_scale(TileWork& work, double threshold, double background) {
    const std::size_t count = work.current.size();
    for (std::size_t i = 0; i < count; ++i) {
        const double finer = work.current[i];
        const double coarser = work.next[i];
        const double difference = finer - coarser;
        const double significant = std::max(0.0, std::abs(difference) - threshold);
        if (!(significant > 0.0)) {
            continue; // rho = 1: A and pi stay
        }
        const double ratio = significant / (std::max(0.0, std::min(finer, coarser)) + background);
        const double width = difference < 0.0 ? gate_to_brighter : gate_to_darker;
        const double q = ratio / width;
        const double rho = std::exp(-q * q);
        const double chance = work.chance[i];
        work.level[i] =
            static_cast<float>(static_cast<double>(work.level[i]) + chance * (1.0 - rho) * finer);
        work.chance[i] = static_cast<float>(chance * rho);
    }
}

/// Step 6 and 7 for the pixels of the core.
void finish_tile(const Image& input, Image& output, const AdaptiveStretchPlan& plan,
                 const TileWork& work, const Tile& tile) {
    const std::size_t channels = input.channels();
    const std::size_t width = input.width();
    const double black = plan.settings.black_point;
    const std::span<const double> offsets = plan.settings.offsets;
    std::vector<double> stretched(channels);
    for (std::size_t y = tile.core.y; y < tile.core.y + tile.core.height; ++y) {
        for (std::size_t x = tile.core.x; x < tile.core.x + tile.core.width; ++x) {
            const std::size_t i = y * width + x;
            const std::size_t t = (y - tile.padded.y) * tile.padded.width + (x - tile.padded.x);
            const double level = std::max(0.0, static_cast<double>(work.level[t]) +
                                                   static_cast<double>(work.chance[t]) *
                                                       static_cast<double>(work.current[t]));
            const double sigma = semi_saturation(plan, level);
            bool finite = true;
            for (std::size_t c = 0; c < channels; ++c) {
                const double v = static_cast<double>(input.plane(c)[i]) - offsets[c];
                stretched[c] = (v - black) * plan.scale;
                finite = finite && std::isfinite(input.plane(c)[i]);
            }
            const double brightness = (brightness_of<double>(plan.brightness, stretched));
            if (!finite || !std::isfinite(brightness)) {
                // Each finite sample on its own (see Special values above).
                for (std::size_t c = 0; c < channels; ++c) {
                    const float sample = input.plane(c)[i];
                    output.plane(c)[i] = std::isfinite(sample)
                                             ? static_cast<float>(response(
                                                   std::clamp(stretched[c], 0.0, 1.0), sigma))
                                             : special_result(sample);
                }
                continue;
            }
            const double clipped = std::clamp(brightness, 0.0, 1.0);
            const double y_value = response(clipped, sigma);
            if (channels == 1) {
                output.plane(0)[i] = static_cast<float>(y_value);
                continue;
            }
            if (!(clipped > 0.0)) {
                for (std::size_t c = 0; c < channels; ++c) {
                    output.plane(c)[i] = 0.0F;
                }
                continue;
            }
            const double factor = y_value / clipped;
            for (double& value : stretched) {
                value = std::max(0.0, factor * value);
            }
            const double grey = brightness_of<double>(plan.brightness, stretched);
            double highest = -std::numeric_limits<double>::infinity();
            double lowest = std::numeric_limits<double>::infinity();
            for (double& value : stretched) {
                value = grey + plan.saturation * (value - grey);
                highest = std::max(highest, value);
                lowest = std::min(lowest, value);
            }
            double lambda = 1.0;
            if (highest > 1.0) {
                lambda = std::min(lambda, (1.0 - grey) / (highest - grey));
            }
            if (lowest < 0.0) {
                lambda = std::min(lambda, grey / (grey - lowest));
            }
            lambda = std::clamp(lambda, 0.0, 1.0);
            for (std::size_t c = 0; c < channels; ++c) {
                output.plane(c)[i] =
                    static_cast<float>(std::clamp(grey + lambda * (stretched[c] - grey), 0.0, 1.0));
            }
        }
    }
}

/// Fills c_0 = x, A = 0, pi = 1 and the usable samples of the padded rectangle.
void start_tile(const Image& input, const AdaptiveStretchPlan& plan, TileWork& work,
                const TileRect& padded) {
    const std::size_t channels = input.channels();
    const std::size_t width = input.width();
    std::vector<double> samples(channels);
    for (std::size_t y = 0; y < padded.height; ++y) {
        for (std::size_t x = 0; x < padded.width; ++x) {
            const std::size_t i = (padded.y + y) * width + padded.x + x;
            for (std::size_t c = 0; c < channels; ++c) {
                samples[c] = static_cast<double>(input.plane(c)[i]) - plan.settings.offsets[c];
            }
            // Rounded to float as the measured plane was, then spread.
            const float brightness = float_result(brightness_of<double>(plan.brightness, samples));
            const std::size_t t = y * padded.width + x;
            const bool usable = std::isfinite(brightness);
            work.current[t] = usable ? static_cast<float>((static_cast<double>(brightness) -
                                                           plan.settings.black_point) *
                                                          plan.scale)
                                     : 0.0F;
            if (plan.masked) {
                work.usable[t] = usable ? 1 : 0;
            }
        }
    }
    std::fill(work.level.begin(), work.level.end(), 0.0F);
    std::fill(work.chance.begin(), work.chance.end(), 1.0F);
}

/// The padded size of a tile for the CPU: a core of at least 256 pixels and twice the margin.
std::size_t cpu_padded_pixels(std::size_t layers) {
    const std::size_t margin = adaptive_stretch_margin(layers);
    const std::size_t side = std::max<std::size_t>(256, 2 * margin) + 2 * margin;
    return side * side;
}

} // namespace

Image adaptive_stretch_on_cpu(const Image& input, const AdaptiveStretchPlan& plan,
                              const ExecutionContext& context, std::size_t max_padded_pixels) {
    const std::size_t width = input.width();
    const std::size_t height = input.height();
    const std::size_t margin = adaptive_stretch_margin(plan.layers);
    const TilePlan tiles = plan_tiles(TilePlanRequest{
        .width = width,
        .height = height,
        .margin = margin,
        .max_padded_pixels =
            max_padded_pixels > 0 ? max_padded_pixels : cpu_padded_pixels(plan.layers)});
    const std::vector<double> thresholds = thresholds_of(plan);
    const double background = plan.settings.background;
    // Every sample is written by finish_tile.
    Image output = Image::uninitialized(width, height, input.channels());
    output.metadata() = input.metadata();
    parallel_for(tiles.size(), 1, context, [&](std::size_t begin, std::size_t end) {
        TileWork work;
        for (std::size_t index = begin; index < end; ++index) {
            const Tile tile = tiles.tile(index);
            const std::size_t count = tile.padded.pixel_count();
            for (std::vector<float>* plane :
                 {&work.current, &work.next, &work.row_sums, &work.level, &work.chance}) {
                plane->resize(count);
            }
            if (plan.masked) {
                work.row_weights.resize(count);
                work.usable.resize(count);
            }
            start_tile(input, plan, work, tile.padded);
            for (std::size_t j = 0; j < plan.layers; ++j) {
                smooth_tile(work, tile.padded, width, height, j, plan.masked);
                select_scale(work, thresholds[j], background);
                work.current.swap(work.next);
            }
            finish_tile(input, output, plan, work, tile);
        }
    });
    return output;
}

namespace {

/// The kernel's own parameters (detail_preserving_stretch.comp); 64 bytes at most.
struct KernelParameters {
    float black = 0.0F;
    float scale = 1.0F;
    float background = 0.0F;
    float sigma_zero = 0.0F;
    float protection = 0.0F;
    float knee = 0.0F;
    float saturation = 1.0F;
    std::uint32_t brightness = 0;
    std::uint32_t layers = 0;
    std::uint32_t channels = 0;
    float black_rest = 0.0F;
};
static_assert(sizeof(KernelParameters) <= max_tile_parameter_size);

} // namespace

Image adaptive_stretch_on_gpu(const Image& input, const AdaptiveStretchPlan& plan,
                              const ExecutionContext& context) {
    const std::size_t channels = input.channels();
    KernelParameters parameters;
    // The black point in two floats: the sky can lie closer to it than a float tells apart.
    parameters.black = static_cast<float>(plan.settings.black_point);
    parameters.black_rest =
        static_cast<float>(plan.settings.black_point - static_cast<double>(parameters.black));
    parameters.scale = static_cast<float>(plan.scale);
    parameters.background = static_cast<float>(plan.settings.background);
    parameters.sigma_zero = static_cast<float>(plan.sigma_zero);
    parameters.protection = static_cast<float>(plan.protection);
    parameters.knee = static_cast<float>(plan.knee);
    parameters.saturation = static_cast<float>(plan.saturation);
    parameters.brightness = static_cast<std::uint32_t>(plan.brightness);
    parameters.layers = static_cast<std::uint32_t>(plan.layers);
    parameters.channels = static_cast<std::uint32_t>(channels);
    // The thresholds of the layers, then the offsets of the channels, as floats.
    std::vector<std::uint32_t> constants;
    for (const double threshold : thresholds_of(plan)) {
        constants.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(threshold)));
    }
    for (const double offset : plan.settings.offsets) {
        constants.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(offset)));
    }
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(parameters)};
    // Five working planes: c_j, c_{j+1}, the row sums, A and pi; the scratch buffer holds
    // scratch_planes planes per channel.
    const std::size_t planes = (5 + channels - 1) / channels;
    const TileKernel kernel{.name = "detail_preserving_stretch",
                            .source = kernels::detail_preserving_stretch,
                            .margin = adaptive_stretch_margin(plan.layers),
                            .passes = 2 + 2 * plan.layers,
                            .scratch_planes = planes,
                            .constants = constants};
    return run_tile_kernel(input, kernel, blocks, context);
}

} // namespace starbench::detail

namespace starbench::processes {

namespace {

class DetailPreservingStretch final : public Process {
  public:
    DetailPreservingStretch() : Process(detail_preserving_stretch_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const detail::AdaptiveStretchPlan plan = planned(input, parameters, context);
        if (plan.settings.unchanged) {
            return input;
        }
        return detail::adaptive_stretch_on_cpu(input, plan, context.part(measuring_share, 1.0));
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        // A device that cannot be used fails here, also where the CPU computes the result.
        (void)context.gpu.device->info();
        const detail::AdaptiveStretchPlan plan = planned(input, parameters, context);
        if (plan.settings.unchanged) {
            return input;
        }
        if (plan.masked) {
            // On the CPU (see Precision above).
            context.report_processor();
            return detail::adaptive_stretch_on_cpu(input, plan, context.part(measuring_share, 1.0));
        }
        return detail::adaptive_stretch_on_gpu(input, plan, context.part(measuring_share, 1.0));
    }

  private:
    static detail::AdaptiveStretchPlan planned(const Image& input, const ParameterSet& parameters,
                                               const ExecutionContext& context) {
        detail::AdaptiveStretchPlan plan =
            detail::adaptive_stretch_plan(input, parameters, context.part(0.0, measuring_share));
        context.report_findings(std::make_shared<const DetailPreservingSettings>(plan.settings));
        return plan;
    }
};

} // namespace

std::unique_ptr<Process> make_detail_preserving_stretch() {
    return std::make_unique<DetailPreservingStretch>();
}

} // namespace starbench::processes

namespace starbench {

DetailPreservingSettings detail_preserving_stretch_settings(const Image& image,
                                                            const ParameterSet& parameters,
                                                            const ExecutionContext& context) {
    if (parameters.declaration().identifier != detail_preserving_stretch_identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + std::string(detail_preserving_stretch_identifier));
    }
    if (image.empty()) {
        throw ProcessError(std::string(processes::label) + ": there is no image to process");
    }
    DetailPreservingSettings settings =
        detail::adaptive_stretch_plan(image, parameters, context).settings;
    context.report_progress(1.0);
    return settings;
}

} // namespace starbench
