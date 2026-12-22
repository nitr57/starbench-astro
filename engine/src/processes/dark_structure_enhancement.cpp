// SPDX-License-Identifier: GPL-3.0-or-later

// dark_structure_enhancement: makes the dark structures of middle sizes of a stretched image
// darker (the dust lanes of a galaxy, dark nebulae, the dark bays and rims at the edges of an
// emission nebula) and brightens nothing.
//
// Method, on one plane P (the luminance of a colour image, or each channel of an image of one,
// two or more than three channels):
//
// 1. Layers. P is taken apart into detail layers w_i = c_i - c_{i+1}, c_0 = P, by one of two
//    transforms (the parameter Layers; multiscale/median_wavelet.h computes both); the sum of the
//    layers and the last c is P again.
//
//    Median: the multiscale median transform. c_{i+1} is scale i of the transform of c_i, the
//    mean of the medians of two discs of radius 2^i (multiscale/median_transform.h). A median
//    ignores what covers less than half of its disc, so a layer holds what its disc removes: in
//    tests on Gaussian profiles, the layer of radius r holds most of a spot about r pixels
//    across (FWHM) and of a lane about r / 2 pixels wide; its scale is r. What it does not hold
//    matters here: a bright star whose profile falls off from its centre has no negative
//    coefficient in any layer, since fewer than half of the samples of any disc about a sample
//    of the profile lie closer to the centre (and are brighter) than that sample, so its median
//    is never above it. Neither does a straight edge or a slope, whose median is the sample
//    itself: only what is darker than most of its surroundings (a lane or spot that is a local
//    minimum) gives negative coefficients. A shallow lane on a steep slope, such as a dust lane
//    on the flank of a galaxy, is no local minimum, and this transform misses most of it.
//
//    Median-wavelet (the default): a transform that merges the starlet and the median transform,
//    in the manner of those of Starck, Murtagh and Fadili (2010, chapter 6): at scale i the median
//    residual m_i = c_i - M_i(c_i), M_i the median of the discs of radius 2^(i+1) (the reach of the
//    smoothing below), marks what is brighter or darker than most of its surroundings; its
//    significant part, |m_i| > 3 n'_i with n'_i the noise of m_i (measured as in step 3), is
//    kept out of the smoothing:
//        c_{i+1} = h_i * (c_i - m_i [|m_i| > 3 n'_i]),
//    h_i the B3-spline kernel of the starlet transform at scale i (multiscale/starlet.h,
//    taps 2^i apart). The layer is that of the starlet transform, structures of 2^i to 2^(i+1)
//    pixels, scale 2^(i+1), where the plane is smooth; but a star or a bright core that the median
//    takes out at a scale is not spread by the smoothing into its surroundings, so the starlet's
//    negative ring around it does not form, and a dark lane or spot taken out is not filled in.
//    Lanes on a slope and the dark side of a bright edge (a convex foot of the profile) still give
//    negative coefficients, as in the starlet: the transform deepens the rims of emission nebulae
//    too. Where the median leaves part of a star's wing in the smoothing (a star larger than the
//    disc), the wing would still get a small negative coefficient; so a sample whose residual is
//    significantly positive, m_i > 3 n'_i, a sample brighter than most of its surroundings at that
//    scale, takes no darkening from layer i. That rule took the deepest ring of the made-up star
//    field of the study from 0.42 to 0.019 noise widths.
//
// 2. The band of layers: the layers of scale s_i from Smallest scale to Largest scale (s_min,
//    s_max, in pixels) take part, with the weight
//        a_i = clamp(log2 s_i - log2 s_min + 1, 0, 1) * clamp(log2 s_max - log2 s_i + 1, 0, 1),
//    1 for a power of two within the band and a share for a size between two of them, so that the
//    result changes smoothly with the sizes.
//
// 3. Noise: in the sky the negative part of a layer is noise. Each layer's noise n_i is measured
//    from the layer itself: 1.4826 times the MAD of its coefficients, clipped at 3 widths about
//    their median until the set holds still, the median moves by at most a thousandth of the
//    width, or after ten rounds (statistics_range.h, clipped_background; the
//    k-sigma clipping in the wavelet domain of J.-L. Starck and F. Murtagh, "Astronomical Image
//    and Data Analysis", 2nd ed., Springer 2006, chapter 2), so that it holds for noise that is
//    correlated from pixel to pixel (after noise reduction or resampling) as well. A coefficient
//    is shrunk with the non-negative garrote of L. Breiman, "Better subset regression using the
//    nonnegative garrote", Technometrics 37 (1995), 373-384, in the form of H.-Y. Gao, "Wavelet
//    shrinkage denoising using the non-negative garrote", Journal of Computational and Graphical
//    Statistics 7 (1998), 469-488: with the threshold t_i = k n_i (k the Noise threshold),
//        g_i = w_i + t_i^2 / |w_i|   for w_i < -t_i,   else 0,
//    which is 0 at the threshold and approaches w_i far above it, so that the darkening sets in
//    without a step and a strong structure keeps nearly all its depth. On white noise the
//    coefficients of the median layers are heavier in their tails than a normal distribution
//    (0.3 % beyond -3 widths against 0.13 %), and the garrote keeps a little of those; the tests
//    bound what reaches a flat noisy field. Positive coefficients take no part.
//
// 4. The darkening: D = -amount * sum over the band of a_i g_i, at least 0, at every usable
//    sample. It is added to P with a protection of the shadows that lets it fade towards the
//    black point 0:
//        P' = P (P + b) / (P + b + D)    for P > 0,   else P' = P,
//    b the Shadow protection. For a small D this is P - D P / (P + b): the darkening is halved
//    where P = b and fades to nothing at black; for any D, P' lies between 0 and P, so the
//    process never makes a sample brighter and never takes one below 0. A sample above 1 (the
//    plane value, or with three channels any channel of the pixel) stays as it is: P' / P could
//    take it below 1, and darkening is meant for what lies between black and white. Above 1 the
//    samples still take part in the layers and the noise, and nothing is clipped.
//
// 5. Colour: with three channels P is the luminance Y = 0.2126 R + 0.7152 G + 0.0722 B (ITU-R
//    BT.709-6, item 3.2) of the samples as they are, and each channel is multiplied by the ratio
//    P' / P (from 0 to 1), which keeps the pixel's colour; a sample below 0 stays as it is, as a
//    factor below 1 would raise it, and a pixel with a sample above 1 stays as it is whole, so
//    that its colour is kept too. Images of one channel, two channels or more than three are
//    treated channel by channel.
//
// Result Structure mask gives 1 - P' / P in every channel: the share of the lightness the process
// takes at each pixel, 0 where it takes nothing (black), as a picture of what is darkened.
//
// Samples that are NaN or infinite (with three channels, a pixel with such a sample in any
// channel) take no part in the medians, the smoothing (normalised convolution, plane_filters.h)
// or the noise measurement and keep their values; their mask value is 0. At the borders the
// medians reflect the plane with the edge sample repeated (median_transform.h), the smoothing
// mirrors it (plane_filters.h).
//
// Linear data: the method is meant for a stretched image, where the black point is near 0, the
// sky lies at about 0.1 to 0.2 and a dust lane is a visible dip. On a linear image (the sky near
// 0.01) the shadow protection (default 0.1) holds the darkening of the faint parts to a tenth or
// less, and only the bright parts (cores, bright nebulae) change much. Where the median luminance
// lies below 0.02 the process gives a caution, with the threshold of Annotation.
//
// The reduced preview (ReducedPreview::scaled): a preview may show first the process applied to the
// means of the blocks of k x k pixels of the image, with Smallest scale and Largest scale divided
// by k (PixelScaling::length, rounded to whole pixels, at least 1), and then the exact result. The
// layers of the copy are dyadic in its own pixels, so layer i stands for structures of k 2^i pixels
// of the image; for k a power of two these are layers of the image, with the same weights a_i, and
// for another k (a view at a third of the size, say) the copy's layers lie between those of the
// image and take the weights of step 2 for their own sizes, a share of the band as for a size
// between two powers of two. The layers of the image finer than the copy's finest (a scale below 2
// k pixels with Median-wavelet, below k with Median) have no counterpart: they hold what covers at
// most a pixel or two of the view, and are left out; what they hold is in the block means and
// reaches the copy's finest layer as far as it stands out there. With a Smallest scale below 4
// pixels the band holds layers of one or two pixels, which judge single pixels (noise, the cores of
// stars) and are lost on any copy: the preview is then full (previewed_full_with). The noise of
// each layer is measured on the copy, as on the image: the block means hold noise lower by k, and a
// layer of the copy of s / k of its pixels holds, for white noise, about the noise of the image's
// layer of s pixels, so that a threshold in noise widths of each layer means about the same on the
// copy. Measured on white noise at strides 2, 4 and 8 (the study of
// tests/dark_structure_enhancement_test.cpp): with Median-wavelet within 3 % from the copy's third
// layer on, 16 to 19 % more on its second and 2.2 to 2.7 times as much on its finest; with Median
// 1.1 to 1.6 times as much on the finest and 0.6 to 0.9 times on the others (the medians of block
// means are smoother), so that there the copy deepens lanes up to a fifth more. No correction is
// made: lowering the threshold of the copy's finest layer to the image's would darken the copy's
// own noise pixel by pixel of the view, where the exact result's darkened noise averages out in the
// blocks, and the factors hold for white noise only, not for the correlated noise of a processed
// image. Amount, Noise threshold, Shadow protection, Layers and Result act sample by sample or per
// layer and stay as they are; the structure mask is a ratio per sample and scales with the
// darkening. The medians of block means are not the block means of medians: the quick result is
// about what the exact one looks like at that size. On the made-up scenes of the study (lanes, dark
// spots, stars, a flat noisy field; 1024 x 1024, noise 0.01) at strides 2, 3, 4 and 8 with the
// defaults, it differs from the block means of the exact result by at most 0.32 levels of 255 in
// root mean square and 7 levels at a single pixel of the view, and deepens lanes and spots by 0.96
// to 1.01 times as much in all; at the border, where the edge cuts a star, a pixel may differ by up
// to 24 levels (Median, stride 2). The structure mask, a share of the lightness, magnifies the
// speckle of darkened noise: 1 level in root mean square, up to 37 at single pixels of the view. A
// Largest scale below the stride is clamped to 1 pixel of the copy: with Median the copy then
// deepens structures of k pixels that the exact result leaves.
//
// Cost: a median of radius r costs about 8 r + 4 count updates per sample (median_transform.h),
// so the largest scale sets the time, each doubling of it about doubling the work; the
// median-wavelet transform takes medians of twice the radius of the median transform for the
// same scale and adds a smoothing per layer. Memory, besides the input and the result: for the
// plane treated, c_i and c_{i+1} in double precision (16 bytes per pixel), the layer and the
// darkening as floats (8), with Median-wavelet the plane to be smoothed (4) and the marks of the
// bright samples (1); the working memory of the medians, 16 bytes per pixel or where that is
// less, enough for every thread to work on a block of its own (median_scratch_bytes in
// multiscale/median_transform.h); with three channels the luminance (4); with special
// values the mask (1) and the sums of the weights of the smoothing (4). On a GPU device the medians
// of radius 8 to 64 run there, bit for bit (multiscale/median_device.h), with 16 bytes of its
// memory per pixel and up to 64 MiB, or less where they go there in strips; the rest stays on the
// CPU.
//
// Sources: J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The
// Multiscale Approach", Cambridge University Press (1998), chapter 1 (the multiscale median
// transform); J.-L. Starck, F. Murtagh and J. M. Fadili, "Sparse Image and Signal Processing",
// Cambridge University Press (2010), chapter 6 (multiscale transforms built on medians, which
// keep bright isolated structures out of the coarser scales, and the median-wavelet transform);
// Starck and Murtagh (2006), chapter 2 (the starlet transform; thresholds per scale from the
// noise); Breiman (1995) and Gao (1998) above (the garrote). Deepening the negative part of a
// band of scales is a general idea of image processing; this form of it (the transforms as
// written here, the rule for bright samples, the garrote with a noise measured per layer, the
// protection of the shadows, the colour by ratio) is Starbench's own, and no code was taken
// from anywhere.

#include "multiscale/median_device.h"
#include "multiscale/median_wavelet.h"
#include "multiscale/plane_filters.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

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

namespace options {
constexpr const char* enhanced = "enhanced";
constexpr const char* structure_mask = "structure_mask";
} // namespace options

/// The largest radius of the transform, and so the largest scale.
constexpr std::int64_t largest_radius = 256;
static_assert(largest_radius == detail::largest_median_layer_radius);

/// The least Smallest scale with which a reduced preview is offered (see the top of this file).
constexpr std::int64_t least_reduced_scale = 4;

ProcessDeclaration dark_structure_enhancement_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "dark_structure_enhancement";
    declaration.label = "Dark Structure Enhancement";
    declaration.summary = "Makes dark structures of middle sizes darker, such as dust lanes and "
                          "dark nebulae, without darkening the sky around stars or brightening "
                          "anything.";
    declaration.description =
        "Brings out the dark structure of a stretched image: the dust lanes of a galaxy, dark "
        "nebulae and the dark bays and rims at the edges of an emission nebula become darker, "
        "while bright parts stay as they are. The lightness is split into layers of structures "
        "of different sizes; medians keep stars and bright cores out of the layers, so that, "
        "unlike with the usual layers of details, no dark ring is dug around them. In the "
        "layers from Smallest scale to Largest scale only what lies below its surroundings is "
        "kept, deepened by Amount and taken off the image. Colours stay: red, green and blue "
        "of a pixel are darkened by the same factor.\n"
        "\n"
        "The noise of each layer is measured from the image, and what lies within Noise "
        "threshold noise widths of the surroundings is left alone, so that the grain of the sky "
        "does not deepen. Shadow protection keeps what is already dark from going black: the "
        "darkening is halved where the lightness equals it and fades to nothing at black. "
        "Nothing becomes brighter, nothing goes below 0, and a value above 1 (in a colour "
        "image, a pixel with a value above 1) stays as it is.\n"
        "\n"
        "Use it on a stretched image, after noise reduction. A scale of s pixels holds dark "
        "structures up to about s pixels across; larger scales take longer. On a linear image "
        "the shadow protection leaves the faint parts nearly as they are. Result Structure mask "
        "shows what would be darkened, as a share of the lightness. Pixels without a value "
        "(NaN) or with an infinite value keep their value and do not affect their neighbours.";
    declaration.keeps_size = true;
    // The darkening depends on the brightness nonlinearly.
    declaration.keeps_linearity = false;
    declaration.keeps_flux_scale = false;
    // The shadow protection is in units of a stretched image, from 0 to 1.
    declaration.assumes_unit_range = true;
    // The medians of radius 8 to 64 run on the device, bit for bit (multiscale/median_device.h).
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // See the top of this file.
    declaration.reduced_preview = ReducedPreview::scaled;
    declaration.previewed_full_with = [](const ParameterSet& parameters) {
        return parameters.integer("smallest_scale") < least_reduced_scale;
    };

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How much the dark structure is deepened: the part of each layer that lies "
                    "below its surroundings beyond the noise is taken off again this many times. "
                    "1 (the default) is clear, 0.5 gentle, 3 and more strong.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 5.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
        },
        ParameterDeclaration{
            .identifier = "smallest_scale",
            .label = "Smallest scale",
            .help = "The smallest structures that are deepened, in pixels: a scale of s pixels "
                    "holds dark structures up to about s pixels across. Scales double from 1 (2 "
                    "with Median-wavelet) to 256; at a size between two of them the smaller one "
                    "counts in part and the larger one in full.",
            .kind = IntegerParameter{.default_value = 4,
                                     .minimum = 1,
                                     .maximum = largest_radius,
                                     .step = 1,
                                     .scale = ControlScale::logarithmic,
                                     .unit = "px"},
            .scaling = PixelScaling::length,
        },
        ParameterDeclaration{
            .identifier = "largest_scale",
            .label = "Largest scale",
            .help = "The largest structures that are deepened, in pixels; at least Smallest scale. "
                    "At a size between two scales the larger one counts in part and the smaller "
                    "one in full. With Median-wavelet 1 changes nothing, since its scales start at "
                    "2. Each doubling about doubles the time.",
            .kind = IntegerParameter{.default_value = 64,
                                     .minimum = 1,
                                     .maximum = largest_radius,
                                     .step = 1,
                                     .scale = ControlScale::logarithmic,
                                     .unit = "px"},
            .scaling = PixelScaling::length,
        },
        ParameterDeclaration{
            .identifier = "noise_threshold",
            .label = "Noise threshold",
            .help = "How many noise widths of each layer a dark structure must lie below its "
                    "surroundings before it is deepened; the noise is measured from the image. "
                    "Lower values deepen fainter structure but also the grain of the sky.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 0.0,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
        },
        ParameterDeclaration{
            .identifier = "shadow_protection",
            .label = "Shadow protection",
            .help = "The lightness at which the darkening is halved; it fades to nothing "
                    "towards black, so that what is already dark does not go black. 0 lets the "
                    "darkening act fully down to black, which it still never passes.",
            .kind = RealParameter{.default_value = 0.1,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
        },
        ParameterDeclaration{
            .identifier = "layers",
            .label = "Layers",
            .help = "How the lightness is split into layers. Median-wavelet also finds lanes on "
                    "a slope, such as a dust lane on the flank of a galaxy, and darkens the dark "
                    "side of bright edges; Median finds only what is darker than most of its "
                    "surroundings and leaves edges and slopes alone. Neither darkens the sky "
                    "around stars.",
            .kind = ChoiceParameter{.options = {ChoiceOption{.identifier = "median_wavelet",
                                                             .label = "Median-wavelet",
                                                             .help = "Medians keep bright stars "
                                                                     "and cores out of smooth "
                                                                     "wavelet layers."},
                                                ChoiceOption{.identifier = "median",
                                                             .label = "Median",
                                                             .help = "Layers of medians alone."}},
                                    .default_value = "median_wavelet"},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "The enhanced image (the default), or the structure mask: what would be "
                    "darkened, as the share of the lightness taken at each pixel.",
            .kind =
                ChoiceParameter{
                    .options = {ChoiceOption{.identifier = options::enhanced,
                                             .label = "Enhanced image",
                                             .help = "The image with its dark structure "
                                                     "deepened."},
                                ChoiceOption{.identifier = options::structure_mask,
                                             .label = "Structure mask",
                                             .help = "In every channel the share of the "
                                                     "lightness that is taken, from 0 (black: "
                                                     "nothing) towards 1."}},
                    .default_value = options::enhanced},
            .advanced = true,
        },
    };
    return declaration;
}

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// Width of the clipping of the noise measurement, in noise widths.
constexpr double clip_widths = 3.0;

/// Median luminance below which an image looks linear (as Annotation judges it).
constexpr double linear_median = 0.02;

struct Settings {
    double amount = 0.0;
    double smallest = 1.0;
    double largest = 1.0;
    double noise_threshold = 0.0;
    double shadow_protection = 0.0;
    bool hybrid = false;
    bool mask = false;
};

/// The scale of layer i (0-based) in pixels: the radius of its median, 2^i, for the median
/// transform; 2^(i+1), the largest structures of starlet layer i, for the median-wavelet one.
double layer_scale(std::size_t i, const Settings& settings) {
    return static_cast<double>(std::size_t{1} << (settings.hybrid ? i + 1 : i));
}

/// The weight a_i of the layer of the scale (step 2 at the top of this file).
double layer_weight(double scale, const Settings& settings) {
    const double size = std::log2(scale);
    const double from_below = std::clamp(size - std::log2(settings.smallest) + 1.0, 0.0, 1.0);
    const double from_above = std::clamp(std::log2(settings.largest) - size + 1.0, 0.0, 1.0);
    return from_below * from_above;
}

/// The number of layers up to the last that has a weight.
std::size_t layer_count(const Settings& settings) {
    std::size_t count = 0;
    for (std::size_t i = 0; layer_scale(i, settings) <= static_cast<double>(largest_radius); ++i) {
        if (layer_weight(layer_scale(i, settings), settings) > 0.0) {
            count = i + 1;
        }
    }
    return count;
}

detail::MedianDecomposition decomposition_of(const Settings& settings) {
    return settings.hybrid ? detail::MedianDecomposition::median_wavelet
                           : detail::MedianDecomposition::median;
}

/// The darkening D (step 4) of one plane into darkening, at least 0, 0 at unusable samples.
/// plane holds P with its unusable samples as they are (NaN or infinite). device computes the
/// medians it takes; null leaves them all to the CPU.
void darkening_of_plane(std::span<const float> plane, detail::PlaneSize size,
                        std::span<const std::uint8_t> usable, const Settings& settings,
                        std::span<float> darkening, detail::DeviceMedian* device,
                        const ExecutionContext& context) {
    const std::size_t count = size.count();
    detail::fill_plane(darkening, 0.0F, context);
    const std::size_t layers = layer_count(settings);
    if (layers == 0 || settings.amount == 0.0) {
        return;
    }
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    detail::for_each_median_layer(
        plane, size, decomposition_of(settings), layers, usable, context, 0.2,
        [&](const detail::MedianLayer& layer, const ExecutionContext& part) {
            const double weight = layer_weight(layer_scale(layer.layer, settings), settings);
            if (!(weight > 0.0)) {
                return;
            }
            const std::span<const double> finer = layer.finer;
            const std::span<const double> coarser = layer.coarser;
            const std::span<const std::uint8_t> bright = layer.bright;
            const std::span<float> details = layer.scratch;
            detail::parallel_for(count, samples_per_block, part.part(0.0, 0.1),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t s = begin; s < end; ++s) {
                                         // NaN at unusable samples, which the measurement skips.
                                         details[s] = detail::float_result(finer[s] - coarser[s]);
                                     }
                                 });
            const std::optional<detail::ClippedBackground> measured = detail::clipped_background(
                details, clip_widths, std::numeric_limits<float>::max(), part.part(0.1, 0.75));
            const double threshold = measured ? settings.noise_threshold * measured->noise : 0.0;
            const double squared = threshold * threshold;
            const double gain = settings.amount * weight;
            detail::parallel_for(count, samples_per_block, part.part(0.75, 1.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t s = begin; s < end; ++s) {
                                         if (!taken(s) || (!bright.empty() && bright[s] != 0)) {
                                             continue;
                                         }
                                         const double w = finer[s] - coarser[s];
                                         if (w < -threshold) {
                                             // The garrote: w + t^2 / |w|, at most 0.
                                             const double shrunk = std::min(w - squared / w, 0.0);
                                             darkening[s] = detail::float_result(
                                                 static_cast<double>(darkening[s]) - gain * shrunk);
                                         }
                                     }
                                 });
        },
        detail::MedianDiscs::two_mean, device);
}

/// The ratio P' / P of step 4 for the plane value value and the darkening darkening; 1 for a
/// value above 1, which stays as it is.
double ratio_of(double value, double darkening, double protection) {
    if (!(value > 0.0) || !(darkening > 0.0) || value > 1.0) {
        return 1.0;
    }
    const double kept = value + protection;
    return kept / (kept + darkening);
}

/// The median of the finite samples of a plane, or 1 where there are none (not linear).
double median_of(std::span<const float> plane, const ExecutionContext& context) {
    const detail::RangeStatistics statistics =
        detail::range_median(plane, -static_cast<double>(std::numeric_limits<float>::max()),
                             static_cast<double>(std::numeric_limits<float>::max()), context);
    return statistics.count == 0 ? 1.0 : statistics.median;
}

Settings settings_of(const ParameterSet& parameters) {
    return Settings{
        .amount = parameters.real("amount"),
        .smallest = static_cast<double>(parameters.integer("smallest_scale")),
        .largest = static_cast<double>(parameters.integer("largest_scale")),
        .noise_threshold = parameters.real("noise_threshold"),
        .shadow_protection = parameters.real("shadow_protection"),
        .hybrid = parameters.choice("layers") == "median_wavelet",
        .mask = parameters.choice("result") == options::structure_mask,
    };
}

class DarkStructureEnhancement final : public Process {
  public:
    DarkStructureEnhancement() : Process(dark_structure_enhancement_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (parameters.integer("smallest_scale") > parameters.integer("largest_scale")) {
            return "The smallest scale (" + std::to_string(parameters.integer("smallest_scale")) +
                   " px) must not be above the largest scale (" +
                   std::to_string(parameters.integer("largest_scale")) + " px).";
        }
        return std::nullopt;
    }

    // Below radius 8 the medians stay on the CPU.
    [[nodiscard]] bool on_gpu_with(const ParameterSet& parameters) const override {
        const Settings settings = settings_of(parameters);
        return settings.amount != 0.0 && detail::device_takes_median_layers(
                                             decomposition_of(settings), layer_count(settings));
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        return enhanced(input, settings_of(parameters), nullptr, context);
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        if (!on_gpu_with(parameters)) {
            context.report_processor();
            return compute(input, parameters, context);
        }
        detail::DeviceMedian device(context, {.width = input.width(), .height = input.height()});
        if (!device.refusal().empty()) {
            context.report_caution("Dark Structure Enhancement ran on the processor: " +
                                   device.refusal());
            context.report_processor();
            return compute(input, parameters, context);
        }
        return enhanced(input, settings_of(parameters), &device, context);
    }

  private:
    /// The result, the medians on the device where there is one.
    [[nodiscard]] static Image enhanced(const Image& input, const Settings& settings,
                                        detail::DeviceMedian* device,
                                        const ExecutionContext& context) {
        const std::size_t channels = input.channels();
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const std::size_t count = size.count();
        Image output = Image::uninitialized(input.width(), input.height(), channels);
        output.metadata() = input.metadata();

        const auto write = [&](std::span<const float> source, std::span<float> target,
                               std::span<const std::uint8_t> usable,
                               std::span<const float> darkening, const ExecutionContext& part) {
            detail::parallel_for(
                count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        const bool taken = usable.empty() || usable[i] != 0;
                        const double value = source[i];
                        const double ratio =
                            taken ? ratio_of(value, darkening[i], settings.shadow_protection) : 1.0;
                        if (settings.mask) {
                            target[i] = static_cast<float>(1.0 - ratio);
                        } else if (ratio < 1.0) {
                            target[i] = static_cast<float>(value * ratio);
                        } else {
                            target[i] = source[i];
                        }
                    }
                });
        };

        bool looks_linear = false;
        if (channels == 3) {
            const auto r = input.plane(0);
            const auto g = input.plane(1);
            const auto b = input.plane(2);
            const std::array<std::span<const float>, 3> planes{r, g, b};
            const std::vector<std::uint8_t> usable = detail::finite_mask(planes, context);
            detail::PlaneBuffer luminance(count);
            detail::parallel_for(count, samples_per_block, context.part(0.0, 0.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         luminance[i] = detail::float_result(
                                             0.2126 * static_cast<double>(r[i]) +
                                             0.7152 * static_cast<double>(g[i]) +
                                             0.0722 * static_cast<double>(b[i]));
                                     }
                                 });
            looks_linear = median_of(luminance, context.part(0.0, 0.0)) < linear_median;
            detail::PlaneBuffer darkening(count);
            darkening_of_plane(luminance, size, usable, settings, darkening, device,
                               context.part(0.0, 0.95));
            const auto o0 = output.plane(0);
            const auto o1 = output.plane(1);
            const auto o2 = output.plane(2);
            detail::parallel_for(
                count, samples_per_block, context.part(0.95, 1.0),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        // A pixel with a sample above 1 stays whole (step 5).
                        const bool taken = (usable.empty() || usable[i] != 0) && r[i] <= 1.0F &&
                                           g[i] <= 1.0F && b[i] <= 1.0F;
                        const double ratio =
                            taken ? ratio_of(luminance[i], darkening[i], settings.shadow_protection)
                                  : 1.0;
                        if (settings.mask) {
                            const auto share = static_cast<float>(1.0 - ratio);
                            o0[i] = share;
                            o1[i] = share;
                            o2[i] = share;
                            continue;
                        }
                        // A sample below 0 stays: a factor below 1 would raise it.
                        o0[i] = r[i] > 0.0F ? static_cast<float>(r[i] * ratio) : r[i];
                        o1[i] = g[i] > 0.0F ? static_cast<float>(g[i] * ratio) : g[i];
                        o2[i] = b[i] > 0.0F ? static_cast<float>(b[i] * ratio) : b[i];
                    }
                });
        } else {
            const double share = 1.0 / static_cast<double>(channels);
            detail::PlaneBuffer darkening(count);
            for (std::size_t c = 0; c < channels; ++c) {
                const auto plane = input.plane(c);
                const ExecutionContext part = context.part(share * static_cast<double>(c),
                                                           share * static_cast<double>(c + 1));
                const std::vector<std::uint8_t> usable =
                    detail::finite_mask(std::span<const std::span<const float>>(&plane, 1), part);
                if (c == 0) {
                    looks_linear = median_of(plane, part.part(0.0, 0.0)) < linear_median;
                }
                darkening_of_plane(plane, size, usable, settings, darkening, device,
                                   part.part(0.0, 0.95));
                write(plane, output.plane(c), usable, darkening, part.part(0.95, 1.0));
            }
        }
        if (looks_linear) {
            context.report_caution(
                "Dark Structure Enhancement: the image looks linear (its median is near black). "
                "The process is meant for a stretched image; here the shadow protection leaves "
                "the faint parts nearly as they are. Stretch the image first.");
        }
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_dark_structure_enhancement() {
    return std::make_unique<DarkStructureEnhancement>();
}

} // namespace starbench::processes
