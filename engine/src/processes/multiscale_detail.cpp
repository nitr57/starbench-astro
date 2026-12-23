// SPDX-License-Identifier: GPL-3.0-or-later

// multiscale_detail: changes an image scale by scale, at 1, 2, 4, ..., 128 pixels: strengthens or
// weakens the structure of each scale, removes it, and reduces its noise.
//
// Method, for each plane x that is treated (each channel, the brightness I1, or the colour planes
// I2 and I3 of multiscale/opponent_colour.h):
//
// 1. Layers. x is taken apart into the layers w_s of the scales s = 1, 2, 4, ..., 128 pixels
//    (layer i of scale 2^i holds structures of 2^i to 2^(i+1) pixels) and a residual, whose sum is
//    x again. Median-wavelet (the default) is the median-wavelet transform of
//    multiscale/median_wavelet.h: the layers of the starlet transform, from which medians keep the
//    stars and bright cores out of the smoothing, so that a boosted layer draws far weaker dark
//    rings around stars than wavelet layers, and a dark lane beside one keeps its depth (a flat,
//    saturated area wider than the discs stays in the smoothing, and beside it the ring is nearly
//    that of the starlet). Each of its medians is that of one disc, dx^2 + dy^2 <= r^2 + r / 2
//    (MedianDiscs::one of multiscale/median_transform.h), not the mean of the medians of two
//    discs that Dark Structure Enhancement takes: a mean of two medians is
//    no median, and beside a bright star, where the discs hold different shares of its wing, it
//    overshoots the sky more, so that a boost of the scales of 1 and 2 pixels dug a ring around
//    the brightest star about twice as deep. Wavelet is the starlet transform
//    (multiscale/starlet.h): linear, faster, but a boost of its small layers digs a dark ring
//    around every bright star. Only the layers up to the largest scale whose settings change the
//    image are computed.
//
// 2. Noise of each scale. The noise of one sample, sigma, and the width b of the blur that makes
//    it correlated (registration and stacking do) come from differences of neighbours
//    (multiscale/neighbour_noise.h); the noise of the layer of scale s is
//    sigma_s = sigma e_s(b), e_s(b) the factor of the starlet transform for noise blurred so, which
//    the median-wavelet layers share (on noise they follow the starlet's within about 1 %). No
//    layer's noise is measured on the layer itself, where a nebula would read as noise.
//
// 3. Noise that grows with the light. A boost is judged against the noise of the sky: its
//    threshold at scale s is
//        t_s = threshold_s sigma_s.
//    The noise reduction uses
//        u_s = t_s f,
//    f >= 1 the factor of the noise-level function fitted from the plane
//    (multiscale/noise_level.h): in linear data the photon noise of a bright nebula or galaxy core
//    is larger than that of the sky, and a reduction with t_s would take its noise for structure
//    and leave it. The boost keeps t_s, so that a detail of the nebula as strong as one on the sky
//    is boosted as much; with f in its threshold too, the gain of a nebula would need a larger
//    amount, which deepens the rings around stars and raises the noise of the sky. On stretched
//    data the fit finds little or no rise, and f stays near 1. f is fitted only where a Noise
//    reduction (or Protect stars and a boost) needs the model of step 4.
//
// 4. Compact sources, only where a Noise reduction is set (or Protect stars and a boost): the
//    model S of the stars and compact knots of x and the core weight kappa
//    (multiscale/compact_sources.h, whose thresholds all carry f; its detection is reckoned in
//    sigma_s of step 2, its profile floor and blend in sigma, the noise of one sample as measured,
//    also where the noise is correlated). On the colour planes I2 and I3, where a star of another
//    colour than its surroundings stands above or below them, S is the model of the plane minus
//    that of its negative and kappa the larger of their two core weights; on every other plane S
//    holds the sources above their surroundings. The noise is taken from the layers w^R_s of the
//    rest R = x - S (the same transform): its noise part
//    n_s = clamp(w^R_s, -u_s, u_s) and the part removed,
//        r_s = reduction_s n_s (1 - kappa),
//    so that thresholds take nothing of a star (its light is in S) and leave no halo around it,
//    and the noise at a star's centre (kappa, 0.7 pixels) stays. Without a reduction nothing of
//    this is computed and r_s = 0.
//
// 5. The change of scale s, with its signal part s_s = w_s - clamp(w_s, -t_s, t_s), the part of
//    each coefficient beyond the boost's threshold (all of it at threshold 0):
//        amount_s >= 0:  change_s = amount_s s_s - r_s
//        amount_s <  0:  change_s = (1 + amount_s) (w_s - r_s) - w_s
//    A boost strengthens only what stands out of the noise, continuously in w (no edge where a
//    coefficient crosses the threshold); amount -1 removes the scale, -0.5 halves it, and its noise
//    reduction is then halved with it. Each part is continuous in its coefficient on its own, so
//    their sum is too; where f > 1 a coefficient between t_s and u_s is both strengthened beyond
//    t_s and, within u_s, partly removed as noise. With Protect stars a boost acts on the rest
//    alone, s_s = w^R_s - clamp(w^R_s, -t_s, t_s), and S keeps its height: a star's flux stays
//    while the nebula around it is boosted. Weakening (amount below 0) always acts on the image.
//
// 6. The result is x + sum_s change_s; Result Details gives the result minus x, around 0. With
//    Blend Hard light the boosts, the terms amount_s s_s of the amounts above 0, are summed on
//    their own as d and laid over y, x with all other changes, as Hard light lays a layer of
//    1/2 + d/2 over it (hard_light in document/blending.cpp), d limited to -1 to 1:
//        d < 0:  y + d y,        d >= 0:  y + d (1 - y).
//    A boost then fades out towards white where it brightens and towards black where it darkens,
//    and a sample within 0 to 1 stays there. y counts as 0 below 0 and as 1 above 1 in the
//    factors, so that a sample outside keeps its value or moves towards the range. Weakening and
//    noise reduction are added as with Blend Add: through Hard light the removed noise of a dark
//    sky would come back brighter than it went, since its two signs would weigh differently.
//    With Protect stars, apply this change to y - S and add S back, limiting a brightening
//    to the room left in y. Otherwise a dark lane would darken the star in it by 1 + d too.
//    In an image of three channels Hard light acts on the brightness alone (see below).
//    No ring limit acts on the boosts. Median-wavelet layers draw far weaker dark rings than
//    wavelet layers: on the made-up star fields of the tests within about one sigma of the sky
//    noise at a contrast gain of 1.5, deeper for stronger boosts and beside saturated areas, where
//    the medians keep the flat top in the smoothing.
//
// Side effects of the method. Boosting the layers of 1 and 2 pixels with median-wavelet layers
// raises the flux of bright stars (on made-up star fields by 1.4 to 3 times within 8 pixels for a
// contrast gain of 1.5), since a median keeps the star's core in those layers; Protect stars
// keeps it. Removing 1 and 2 pixels takes most of a bright star's flux with them (about three
// quarters within 8 pixels) for the same reason; with Wavelet it takes little but leaves a bright
// halo. With Wavelet a boost of the small scales draws dark rings around bright stars.
//
// Colour. Each channel (the default) treats red, green and blue, and every channel of an image of
// another count, on their own, each with its own noise. Brightness treats I1 = (R + G + B) / 3 and
// preserves channel ratios from six widths of the sky noise of I1 above black. Up to two
// widths the change is added to each channel to keep colour noise from growing, with a smooth
// transition between the two (with_brightness in multiscale/opponent_colour.h). A change to
// zero or below is always added. As before, zero is judged on the float plane decomposed and
// its change, so rounding I1 cannot leave a tiny positive remainder to multiply by. On an image
// of one channel I1 is the channel. Colour treats the colour planes I2 and I3 and
// keeps I1, for colour noise; on an image of one channel it changes nothing and says so. Images of
// two or more than three channels are treated channel by channel. Result Details gives the result
// minus the input in every channel.
//
// Hard light on an image of three channels. Laid over each channel with that channel's own details,
// Hard light gives the channels different factors, which turned the colour of stars (on a finished
// image of a nebula one red star became green). d therefore comes from I1 also with Each channel,
// where weakening and noise reduction stay those of each channel and give y; with Brightness all
// of it comes from I1. The channels c of y, I1 their mean and m the largest of them, change so:
//     d < 0:  by d c, Hard light with one d for all;
//     d >= 0: by Delta s(c), s(c) = (1 - q) + q c / I1, Delta = d (1 - m) / s(m),
// q the share of the ratio of with_brightness (ratio_share). Both keep the hue where q = 1; the
// largest channel gets exactly what Hard light gives it, d (1 - m). With Protect stars the model
// is of I1, so set aside the same fraction of each channel, S / I1, limited to 1, when computing
// the change of m. Near black a brightening adds the same to every channel. A darkening
// needs no such guard, since its factor 1 + d is at most 1. On grey both are Hard light itself. A
// channel below 0 counts as 0 in both; where m is above 1 the darkening is d c / m, and nothing is
// brightened. Colour changes no brightness, and Blend does nothing there.
//
// Neutral settings (every amount and reduction 0) return the image bit for bit and compute
// nothing. Samples that are NaN or infinite (with Brightness and Colour, a pixel with such a
// sample in any channel, which with Hard light and Each channel is not strengthened) take no part
// in the layers, the noise, the fit or the model and keep
// their values, also in the details. Nothing is clipped. The changes are summed as floats: where
// a layer, a change of a scale or the sum of the changes leaves the range of a float (samples
// within a few times of the largest float, about 3.4e38), the sample becomes infinite, also where
// the exact result would be finite. The result does not depend on the number of threads.
//
// Memory, besides the input and the result, for the plane treated: with a reduction or Protect
// stars the factor f (4 bytes per pixel) and the model while it is made (compact_sources.h: up to
// about 40 bytes per pixel with the working memory of the medians; on the colour planes the
// model of the plane, 8, and its negative, 4, while that of the negative is made), then kappa
// and the rest (8), f and kappa until the layers of the rest are done;
// the transform of one plane at a time, the starlet 8 bytes per pixel (12 with unusable samples),
// the median-wavelet 25 and the working memory of its medians, 16 bytes per pixel or where that
// is less enough for each thread (multiscale/median_wavelet.h); with Brightness or Colour the
// plane treated (4), and with Hard light the sum of the boosts (4) and, with Protect stars, the
// model S until the final blend (4). Each layer is processed as the transform hands it over,
// the layers of the rest first, then those of the image.
// Measured peak on an image of 6000 x 4000 x 3 with six threads, above the
// input and the result, per pixel of one plane: 8 bytes with Wavelet and only boosts, 33 with a
// reduction; 25 to 31 bytes with median-wavelet layers and only boosts up to 16 to 128 pixels, 37
// to 44 with a reduction; with Colour and a reduction or Protect stars, 45 up to 16 pixels. On a
// GPU device the medians of radius 8 to 64, those of the layers and the last of the model, run
// there, bit for bit (multiscale/ median_device.h), with 16 bytes of its memory per pixel and up to
// 64 MiB, or less where they go there in strips.
//
// Sources: J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The
// Multiscale Approach", Cambridge University Press (1998), chapter 1 (the a trous algorithm,
// multiscale median transform, changing the layers of a multiscale decomposition);
// J.-L. Starck, F. Murtagh and J. M. Fadili, "Sparse Image and Signal Processing", Cambridge
// University Press (2010), chapter 6 (the median-wavelet transform); J.-L. Starck and F. Murtagh,
// "Astronomical Image and Data Analysis", 2nd ed., Springer (2006), chapters 2 and 6 (the starlet
// transform, thresholds per scale from the noise, iterative filtering with the support); and the
// sources of the building blocks named above. The rule of steps 4 to 6 (the noise part from the
// rest without the compact sources, the core weight, the signal part beyond the threshold,
// weakening and reduction together, the boost of the rest), and the choice of its constants, are
// Starbench's own construction, and no code was taken from anywhere. The formula of Hard light is
// that of the W3C, Compositing and Blending Level 1; that the largest channel sets
// the change of a colour pixel is Starbench's own choice too.

#include "multiscale/compact_sources.h"
#include "multiscale/median_device.h"
#include "multiscale/median_wavelet.h"
#include "multiscale/neighbour_noise.h"
#include "multiscale/noise_level.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "multiscale/support_estimate.h"
#include "process/float_result.h"
#include "process/parallel.h"

#include <starbench/multiscale_detail.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

std::string multiscale_detail_parameter(std::size_t index, std::string_view setting) {
    std::string identifier = "scale_" + std::to_string(multiscale_detail_scale(index)) + "_";
    identifier += setting;
    return identifier;
}

bool multiscale_detail_scale_changed(const ParameterSet& parameters, std::size_t index) {
    return parameters.real(multiscale_detail_parameter(index, multiscale_detail_amount)) != 0.0 ||
           parameters.real(multiscale_detail_parameter(index, multiscale_detail_threshold)) !=
               0.0 ||
           parameters.real(multiscale_detail_parameter(index, multiscale_detail_reduction)) != 0.0;
}

namespace processes {

namespace {

namespace options {
constexpr const char* image = "image";
constexpr const char* details = "details";
constexpr const char* median_wavelet = "median_wavelet";
constexpr const char* wavelet = "wavelet";
constexpr const char* each_channel = "each_channel";
constexpr const char* brightness = "brightness";
constexpr const char* colour = "colour";
constexpr const char* add = "add";
constexpr const char* hard_light = "hard_light";
} // namespace options

constexpr std::size_t scale_count = multiscale_detail_scale_count;
static_assert(scale_count <=
              detail::max_median_layers(detail::MedianDecomposition::median_wavelet));
static_assert(scale_count <= detail::max_starlet_layers);
static_assert(detail::support_estimate_layers <= scale_count);

/// The label of a scale: "<s> px".
std::string scale_label(std::size_t index) {
    return std::to_string(multiscale_detail_scale(index)) + " px";
}

ParameterDeclaration amount_parameter(std::size_t index) {
    return ParameterDeclaration{
        .identifier = multiscale_detail_parameter(index, multiscale_detail_amount),
        .label = scale_label(index),
        .help = "How the structure of this scale changes: above 0 the part of each detail that "
                "stands out of the noise threshold is strengthened (1 doubles it), below 0 the "
                "scale is weakened (-0.5 halves it, -1 removes it). 0, the default, leaves it.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = -1.0,
                              .maximum = 5.0,
                              .step = 0.05,
                              .scale = ControlScale::linear,
                              .unit = "",
                              .decimals = 2},
        .group = "Amount",
    };
}

ParameterDeclaration threshold_parameter(std::size_t index) {
    return ParameterDeclaration{
        .identifier = multiscale_detail_parameter(index, multiscale_detail_threshold),
        .label = scale_label(index),
        .help = "The noise threshold of this scale, in noise widths of the scale, measured from "
                "the image: what lies within it counts as noise. A boost strengthens only what "
                "lies beyond it, against the noise of the sky, and a noise reduction removes "
                "what lies within it, raised where the light of a bright nebula makes more "
                "noise. 3 keeps almost all noise below; 0, the default, counts nothing as noise.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = 0.0,
                              .maximum = 10.0,
                              .step = 0.1,
                              .scale = ControlScale::linear,
                              .unit = "sigma",
                              .decimals = 1},
        .group = "Noise threshold",
    };
}

ParameterDeclaration reduction_parameter(std::size_t index) {
    return ParameterDeclaration{
        .identifier = multiscale_detail_parameter(index, multiscale_detail_reduction),
        .label = scale_label(index),
        .help = "How much of the noise of this scale is removed: the share of what lies within "
                "the noise threshold, 1 all of it. Stars are kept out of it, so that they keep "
                "their light. Needs a noise threshold above 0; 0, the default, removes nothing.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = 0.0,
                              .maximum = 1.0,
                              .step = 0.05,
                              .scale = ControlScale::linear,
                              .unit = "",
                              .decimals = 2},
        .group = "Noise reduction",
    };
}

/// Whether the parameters lay a boost over the image with Hard light. Blend says nothing for
/// Colour, which leaves the brightness, and without a boost.
bool lays_hard_light(const ParameterSet& parameters) {
    if (parameters.choice("blend") != options::hard_light ||
        parameters.choice("colour") == options::colour) {
        return false;
    }
    for (std::size_t i = 0; i < scale_count; ++i) {
        if (parameters.real(multiscale_detail_parameter(i, multiscale_detail_amount)) > 0.0) {
            return true;
        }
    }
    return false;
}

ProcessDeclaration multiscale_detail_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(multiscale_detail_identifier);
    declaration.label = "Multiscale Detail";
    declaration.summary = "Strengthens, weakens or removes the structure of each scale of the "
                          "image, from 1 to 128 pixels, and reduces its noise scale by scale.";
    declaration.description =
        "Splits the image into scales of structures of different sizes: 1 pixel (details of 1 to "
        "2 pixels across, the noise and the cores of stars), 2, 4 and so on up to 128 pixels "
        "(the large shapes of a nebula), each twice the one before. Each scale has three "
        "settings, and a scale whose settings are all 0 stays as it is; with all at 0 the image "
        "stays as it is.\n"
        "\n"
        "Amount strengthens or weakens the structure of a scale. Above 0 the part of each detail "
        "that stands out of the noise threshold is strengthened, 1 doubling it, so that the "
        "noise is not; below 0 the whole scale is weakened, -1 removing it. Noise threshold "
        "says, in noise widths of the scale, what counts as noise; the noise of every scale is "
        "measured from the image, also where neighbouring pixels share their noise after "
        "registration and stacking. A boost measures it against the noise of the sky. Noise "
        "reduction removes that share of the noise of a scale; in linear images its threshold "
        "rises with the light of a bright nebula, whose noise is larger. Stars are kept out of "
        "the noise reduction, so that it takes no light from them and leaves no halo.\n"
        "\n"
        "Layers chooses how the image is split. Median-wavelet, the default, keeps stars out of "
        "the larger scales, so that a boost draws far weaker dark rings around them than "
        "Wavelet. Wavelet is faster, but strengthening its small scales draws dark rings around "
        "bright stars. Colour images "
        "are treated channel by channel by default. Brightness keeps the ratios of red, green "
        "and blue in bright pixels. Near black it adds the same amount to all three to avoid "
        "amplifying colour noise. The change is gradual, between two and six widths of the "
        "sky noise above black. Colour treats only the colour, for colour noise.\n"
        "\n"
        "Blend chooses how the strengthening is laid over the image. Add, the default, suits "
        "every image. Hard light is for a stretched image: a detail is strengthened less the "
        "closer the pixel is to white or black. It needs larger amounts than Add. A strong "
        "boost can still reach black or white. In a colour image it acts on the brightness "
        "alone and keeps the colours. Weakening and noise reduction are not affected.\n"
        "\n"
        "Strengthening the scales of 1 and 2 pixels with Median-wavelet also makes bright stars "
        "brighter, since their cores lie in those scales; Protect stars strengthens everything "
        "but the stars and keeps their light. Removing the scales of 1 and 2 pixels takes most "
        "of the light of bright stars with it.\n"
        "\n"
        "Result Details shows what the settings change, the sum of the changes of all scales, "
        "around 0: brighter where the image gains, darker where it loses. Larger scales take "
        "longer; only the scales up to the largest that is set are computed. Values are not "
        "clipped, and with Hard light a strengthening does not leave 0 to 1. Pixels without a "
        "value (NaN) or with an infinite value keep their value and "
        "do not affect their neighbours.";
    declaration.keeps_size = true;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // Hard light weighs a boost by the brightness of the sample: a tone curve of its own.
    declaration.changes_linearity_with = [](const ParameterSet& parameters) {
        return lays_hard_light(parameters);
    };
    declaration.changes_flux_scale_with = declaration.changes_linearity_with;
    // The medians of radius 8 to 64 run on the device, bit for bit (multiscale/median_device.h).
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // The noise is measured from the whole image, and the small scales judge single pixels.
    declaration.reduced_preview = ReducedPreview::full;

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "The changed image (the default), or the details: what the settings change, "
                    "around 0.",
            .kind = ChoiceParameter{.options = {ChoiceOption{.identifier = options::image,
                                                             .label = "Image",
                                                             .help = "The image with its scales "
                                                                     "changed."},
                                                ChoiceOption{.identifier = options::details,
                                                             .label = "Details",
                                                             .help = "The sum of the changes of "
                                                                     "all scales, around 0, in "
                                                                     "every channel."}},
                                    .default_value = options::image},
        },
        ParameterDeclaration{
            .identifier = "layers",
            .label = "Layers",
            .help = "How the image is split into scales. Median-wavelet keeps stars and bright "
                    "cores out of the larger scales, so that a boost draws far weaker dark rings "
                    "around them than Wavelet; Wavelet is faster, but strengthening its small "
                    "scales draws dark rings around bright stars.",
            .kind = ChoiceParameter{.options = {ChoiceOption{.identifier = options::median_wavelet,
                                                             .label = "Median-wavelet",
                                                             .help = "Medians keep bright stars "
                                                                     "and cores out of smooth "
                                                                     "wavelet layers."},
                                                ChoiceOption{.identifier = options::wavelet,
                                                             .label = "Wavelet",
                                                             .help = "Smooth wavelet layers "
                                                                     "alone: faster, and linear."}},
                                    .default_value = options::median_wavelet},
        },
        ParameterDeclaration{
            .identifier = "colour",
            .label = "Colour",
            .help = "How a colour image is treated. Each channel (the default) treats red, green "
                    "and blue on their own. Brightness keeps their ratios in bright pixels and "
                    "their differences near black. Colour "
                    "changes only the colour, for colour noise, and leaves an image of one "
                    "channel as it is. Images of two or more than three channels are treated "
                    "channel by channel.",
            .kind =
                ChoiceParameter{.options = {ChoiceOption{.identifier = options::each_channel,
                                                         .label = "Each channel",
                                                         .help = "Treats red, green and blue "
                                                                 "each on its own."},
                                            ChoiceOption{.identifier = options::brightness,
                                                         .label = "Brightness",
                                                         .help = "Changes red, green and blue "
                                                                 "by the same factor in bright "
                                                                 "pixels and by the same amount "
                                                                 "near black or when the result "
                                                                 "falls to black or below."},
                                            ChoiceOption{.identifier = options::colour,
                                                         .label = "Colour",
                                                         .help = "Treats the colour and keeps "
                                                                 "the brightness of every "
                                                                 "pixel."}},
                                .default_value = options::each_channel},
        },
        ParameterDeclaration{
            .identifier = "protect_stars",
            .label = "Protect stars",
            .help = "Strengthens everything but the stars, which keep their light: without it, "
                    "strengthening the scales of 1 and 2 pixels makes bright stars brighter. Off "
                    "by default.",
            .kind = BooleanParameter{.default_value = false},
        },
        ParameterDeclaration{
            .identifier = "blend",
            .label = "Blend",
            .help = "How the strengthening is laid over the image. Add (the default) suits every "
                    "image. Hard light is for a stretched image: it strengthens less towards white "
                    "and black and keeps values within 0 to 1. In a colour image it changes the "
                    "brightness alone, also with Each channel. It needs larger amounts. It does "
                    "nothing with Colour set to Colour.",
            .kind = ChoiceParameter{.options = {ChoiceOption{.identifier = options::add,
                                                             .label = "Add",
                                                             .help = "Adds the strengthened "
                                                                     "details to the image."},
                                                ChoiceOption{.identifier = options::hard_light,
                                                             .label = "Hard light",
                                                             .help = "Strengthens less towards "
                                                                     "white and black, for a "
                                                                     "stretched image."}},
                                    .default_value = options::add},
            .used_when =
                ParameterCondition{.parameter = "colour",
                                   .options = {options::each_channel, options::brightness}},
        },
    };
    for (std::size_t index = 0; index < scale_count; ++index) {
        declaration.parameters.push_back(amount_parameter(index));
    }
    for (std::size_t index = 0; index < scale_count; ++index) {
        declaration.parameters.push_back(threshold_parameter(index));
    }
    for (std::size_t index = 0; index < scale_count; ++index) {
        declaration.parameters.push_back(reduction_parameter(index));
    }
    return declaration;
}

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// The settings of a scale.
struct Scale {
    double amount = 0.0;
    double threshold = 0.0;
    double reduction = 0.0;
};

struct Settings {
    std::array<Scale, scale_count> scales{};
    bool wavelet = false;
    bool protect_stars = false;
    /// Whether the boosts are laid over the image with Hard light (lays_hard_light).
    bool hard_light = false;
};

Settings settings_of(const ParameterSet& parameters) {
    Settings settings;
    for (std::size_t i = 0; i < scale_count; ++i) {
        settings.scales.at(i) = Scale{
            .amount = parameters.real(multiscale_detail_parameter(i, multiscale_detail_amount)),
            .threshold =
                parameters.real(multiscale_detail_parameter(i, multiscale_detail_threshold)),
            .reduction =
                parameters.real(multiscale_detail_parameter(i, multiscale_detail_reduction)),
        };
    }
    settings.wavelet = parameters.choice("layers") == options::wavelet;
    settings.protect_stars = parameters.boolean("protect_stars");
    settings.hard_light = lays_hard_light(parameters);
    return settings;
}

/// Whether the scale's noise reduction removes anything: a reduction and a threshold above 0, and
/// a scale that is not removed whole (amount -1 removes its noise with it).
bool reduces(const Scale& scale) {
    return scale.reduction > 0.0 && scale.threshold > 0.0 && scale.amount > -1.0;
}

/// Whether the boost of the scale acts on the rest without the compact sources.
bool boosts_rest(const Scale& scale, const Settings& settings) {
    return settings.protect_stars && scale.amount > 0.0;
}

/// Whether the change of the scale needs its layer of the image.
bool from_image(const Scale& scale, const Settings& settings) {
    return scale.amount < 0.0 || (scale.amount > 0.0 && !settings.protect_stars);
}

/// What the settings need of each plane.
struct Needs {
    /// Layers of the image and of the rest, from the finest.
    std::size_t image_layers = 0;
    std::size_t rest_layers = 0;
    /// The model of the compact sources and the factor f, which only it and the noise reduction
    /// use; the noise of each scale.
    bool model = false;
    bool noise = false;

    [[nodiscard]] std::size_t layers() const { return std::max(image_layers, rest_layers); }
};

Needs needs_of(const Settings& settings) {
    Needs needs;
    for (std::size_t i = 0; i < scale_count; ++i) {
        const Scale& scale = settings.scales.at(i);
        if (from_image(scale, settings)) {
            needs.image_layers = i + 1;
        }
        if (reduces(scale) || boosts_rest(scale, settings)) {
            needs.rest_layers = i + 1;
            needs.model = true;
        }
        if (scale.threshold > 0.0 && (scale.amount > 0.0 || reduces(scale))) {
            needs.noise = true;
        }
    }
    needs.noise = needs.noise || needs.model;
    return needs;
}

/// The cost of the steps, in about the time of one smoothing of the plane, for the shares of the
/// progress.
constexpr double noise_cost = 2.0;
constexpr double level_cost = 6.0;
constexpr double model_cost = 45.0;

double transform_cost(std::size_t layers, bool wavelet) {
    double cost = 0.0;
    for (std::size_t i = 0; i < layers; ++i) {
        // A median of radius r costs about 8 r + 4 count updates per sample.
        cost += wavelet ? 1.5
                        : 2.5 + 0.8 * static_cast<double>(detail::median_layer_radius(
                                          detail::MedianDecomposition::median_wavelet, i));
    }
    return cost;
}

/// Calls work(layer, finer, coarser, part) for the layers of the plane up to layers, with the
/// chosen transform; finer - coarser are the details. device computes the medians it takes; null,
/// here and below, leaves them all to the CPU.
template <typename Work>
void for_each_layer(std::span<const float> plane, detail::PlaneSize size, std::size_t layers,
                    std::span<const std::uint8_t> usable, bool wavelet,
                    detail::DeviceMedian* device, const ExecutionContext& context,
                    const Work& work) {
    constexpr double visitor_share = 0.15;
    if (wavelet) {
        detail::for_each_starlet_layer(
            plane, size, layers, usable, context, visitor_share,
            [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
                const ExecutionContext& part) { work(layer, finer, coarser, part); });
    } else {
        detail::for_each_median_layer(
            plane, size, detail::MedianDecomposition::median_wavelet, layers, usable, context,
            visitor_share,
            [&](const detail::MedianLayer& layer, const ExecutionContext& part) {
                work(layer.layer, layer.finer, layer.coarser, part);
            },
            detail::MedianDiscs::one, device);
    }
}

/// The model of the compact sources of a plane whose sources may stand above or below their
/// surroundings (the colour planes I2 and I3): the model of the plane minus that of its negative,
/// and the larger of the two core weights.
detail::CompactSourceModel signed_source_model(std::span<const float> plane, detail::PlaneSize size,
                                               std::span<const std::uint8_t> usable,
                                               std::span<const double> noise, double sigma,
                                               std::span<const float> factors,
                                               detail::DeviceMedian* device,
                                               const ExecutionContext& context) {
    const std::size_t count = size.count();
    detail::CompactSourceModel above = detail::compact_source_model(
        plane, size, usable, noise, sigma, factors, context.part(0.0, 0.5), device);
    detail::CompactSourceModel below;
    {
        // The samples that take no part are left out of the model; they keep their values.
        detail::PlaneBuffer negative(count);
        detail::parallel_for(count, samples_per_block, context.part(0.5, 0.5),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t s = begin; s < end; ++s) {
                                     negative[s] = -plane[s];
                                 }
                             });
        below = detail::compact_source_model(negative, size, usable, noise, sigma, factors,
                                             context.part(0.5, 1.0), device);
    }
    detail::parallel_for(
        count, samples_per_block, context.part(1.0, 1.0), [&](std::size_t begin, std::size_t end) {
            for (std::size_t s = begin; s < end; ++s) {
                above.model[s] = detail::float_result(static_cast<double>(above.model[s]) -
                                                      static_cast<double>(below.model[s]));
                above.core[s] = std::max(above.core[s], below.core[s]);
            }
        });
    above.sources += below.sources;
    return above;
}

/// Hard light of a sample x and a detail d, given as what it adds to x (step 6 at the top of this
/// file). The background sets the change, the full sample limits the room towards white.
double hard_light_change(double x, double d, double star) {
    const double rest = std::clamp(x - star, 0.0, 1.0);
    return d < 0.0 ? d * rest : std::min(d * (1.0 - rest), std::max(0.0, 1.0 - x));
}

/// Hard light of a detail d of the brightness of a colour pixel (the top of this file).
detail::Rgb hard_light_brightness(const detail::Rgb& rgb, double d, detail::BrightnessGuard guard,
                                  double star) {
    const double largest = std::max({rgb.r, rgb.g, rgb.b});
    const double i1 = detail::to_opponent(rgb.r, rgb.g, rgb.b).i1;
    // The model gives a brightness. Keep the channel ratios when
    // separating the star, even if its model exceeds the brightness after weakening.
    const double protected_share = star > 0.0 && i1 > 0.0 ? std::min(star / i1, 1.0) : 0.0;
    if (d < 0.0) {
        const double rest = 1.0 - protected_share;
        const double factor = d * rest / std::max(largest * rest, 1.0);
        const auto darkened = [&](double c) { return c + factor * std::max(c, 0.0); };
        return detail::Rgb{.r = darkened(rgb.r), .g = darkened(rgb.g), .b = darkened(rgb.b)};
    }
    const double q = detail::ratio_share(i1, guard);
    const auto share = [&](double c) {
        return q > 0.0 ? (1.0 - q) + q * std::max(c, 0.0) / i1 : 1.0;
    };
    // The largest channel is not below the mean, so its share is at least 1.
    const double change = hard_light_change(largest, d, largest * protected_share) / share(largest);
    return detail::Rgb{.r = rgb.r + change * share(rgb.r),
                       .g = rgb.g + change * share(rgb.g),
                       .b = rgb.b + change * share(rgb.b)};
}

/// The change of one plane (step 5 at the top of this file, summed over the scales) into change;
/// with a plane for them the boosts go into boosts instead, limited to -1 to 1 (d of step 6);
/// plane holds x with its unusable samples as they are. With signed_sources the model of the
/// compact sources takes those below their surroundings too. For a protected Hard light blend
/// keep the model in stars until the caller has put the details back.
void change_of_plane(std::span<const float> plane, detail::PlaneSize size,
                     std::span<const std::uint8_t> usable, const Settings& settings,
                     const Needs& needs, bool signed_sources, std::span<float> change,
                     std::span<float> boosts, detail::DeviceMedian* device,
                     const ExecutionContext& context, detail::PlaneBuffer* stars = nullptr) {
    const std::size_t count = size.count();
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    detail::fill_plane(change, 0.0F, context.part(0.0, 0.0));
    if (!boosts.empty()) {
        detail::fill_plane(boosts, 0.0F, context.part(0.0, 0.0));
    }
    const std::span<float> boosted = boosts.empty() ? change : boosts;
    const auto add_to = [](float& sum, double delta) {
        sum = detail::float_result(static_cast<double>(sum) + delta);
    };

    // The shares of the progress.
    const double noise_part = (needs.noise ? noise_cost : 0.0) + (needs.model ? level_cost : 0.0);
    const double model_part = needs.model ? (signed_sources ? 2.0 : 1.0) * model_cost : 0.0;
    const double rest_part = transform_cost(needs.rest_layers, settings.wavelet);
    const double image_part = transform_cost(needs.image_layers, settings.wavelet);
    const double total = noise_part + model_part + rest_part + image_part;
    double done = 0.0;
    const auto next_part = [&](double cost) {
        const ExecutionContext part = context.part(done / total, (done + cost) / total);
        done += cost;
        return part;
    };

    // The noise of each scale and, for the noise reduction and the compact sources, the factor f
    // (steps 2 and 3).
    std::array<double, scale_count> noise{};
    double sigma = 0.0;
    detail::PlaneBuffer factor;
    if (needs.noise) {
        const ExecutionContext part = next_part(noise_part);
        const double measured_share = needs.model ? noise_cost / noise_part : 1.0;
        const detail::NeighbourNoise measured =
            detail::neighbour_noise(plane, size, usable, part.part(0.0, measured_share));
        sigma = measured.sigma;
        for (std::size_t i = 0; i < scale_count; ++i) {
            noise.at(i) = measured.layer_noise(i);
        }
        if (needs.model) {
            factor.resize(count);
            const detail::NoiseLevel level = detail::measure_noise_level(
                plane, size, usable, factor, part.part(measured_share, 1.0));
            detail::noise_level_factors(level, factor, part.part(1.0, 1.0));
        }
    }
    std::span<const float> factors = factor;

    // The compact sources and the rest (step 4).
    detail::PlaneBuffer core;
    detail::PlaneBuffer rest;
    if (needs.model) {
        const ExecutionContext part = next_part(model_part);
        detail::CompactSourceModel model =
            signed_sources
                ? signed_source_model(plane, size, usable, noise, sigma, factors, device, part)
                : detail::compact_source_model(plane, size, usable, noise, sigma, factors, part,
                                               device);
        rest.resize(count);
        detail::parallel_for(
            count, samples_per_block, part.part(1.0, 1.0), [&](std::size_t begin, std::size_t end) {
                for (std::size_t s = begin; s < end; ++s) {
                    rest[s] = taken(s) ? detail::float_result(static_cast<double>(plane[s]) -
                                                              static_cast<double>(model.model[s]))
                                       : plane[s];
                }
            });
        core = std::move(model.core);
        if (stars && settings.hard_light && settings.protect_stars) {
            *stars = std::move(model.model);
        }
    }

    // The threshold of a boost, against the noise of the sky, and that of the noise reduction,
    // against the noise at the sample (the factor f there).
    const auto signal_threshold = [&](std::size_t layer) {
        return settings.scales.at(layer).threshold * noise.at(layer);
    };
    const auto noise_threshold = [&](std::size_t layer, std::size_t s) {
        const double t = signal_threshold(layer);
        return factors.empty() ? t : t * static_cast<double>(factors[s]);
    };

    // The layers of the rest: the noise parts removed and, with Protect stars, the boosts.
    if (needs.rest_layers > 0) {
        for_each_layer(
            rest, size, needs.rest_layers, usable, settings.wavelet, device, next_part(rest_part),
            [&](std::size_t layer, auto finer, auto coarser, const ExecutionContext& part) {
                const Scale& scale = settings.scales.at(layer);
                const bool reduce = reduces(scale);
                const bool boost = boosts_rest(scale, settings);
                if (!reduce && !boost) {
                    return;
                }
                // (1 + amount) (w - r) - w = amount w - (1 + amount) r for amount below 0.
                const double kept = scale.amount < 0.0 ? 1.0 + scale.amount : 1.0;
                const double t_signal = signal_threshold(layer);
                detail::parallel_for(
                    count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
                        for (std::size_t s = begin; s < end; ++s) {
                            if (!taken(s)) {
                                continue;
                            }
                            const double w =
                                static_cast<double>(finer[s]) - static_cast<double>(coarser[s]);
                            double delta = 0.0;
                            if (reduce) {
                                const double t = noise_threshold(layer, s);
                                delta -= kept * scale.reduction * std::clamp(w, -t, t) *
                                         (1.0 - static_cast<double>(core[s]));
                            }
                            if (boost) {
                                const double raised =
                                    scale.amount * (w - std::clamp(w, -t_signal, t_signal));
                                if (boosts.empty()) {
                                    delta += raised;
                                } else {
                                    add_to(boosts[s], raised);
                                }
                            }
                            add_to(change[s], delta);
                        }
                    });
            });
        rest = detail::PlaneBuffer();
    }
    // Nothing reads the factor and the core weight any more: the layers of the image need neither.
    factors = {};
    factor = detail::PlaneBuffer();
    core = detail::PlaneBuffer();

    // The layers of the image: the boosts and the weakening.
    if (needs.image_layers > 0) {
        for_each_layer(
            plane, size, needs.image_layers, usable, settings.wavelet, device,
            next_part(image_part),
            [&](std::size_t layer, auto finer, auto coarser, const ExecutionContext& part) {
                const Scale& scale = settings.scales.at(layer);
                if (!from_image(scale, settings)) {
                    return;
                }
                const double t = signal_threshold(layer);
                detail::parallel_for(
                    count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
                        for (std::size_t s = begin; s < end; ++s) {
                            if (!taken(s)) {
                                continue;
                            }
                            const double w =
                                static_cast<double>(finer[s]) - static_cast<double>(coarser[s]);
                            if (scale.amount < 0.0) {
                                add_to(change[s], scale.amount * w);
                            } else {
                                add_to(boosted[s], scale.amount * (w - std::clamp(w, -t, t)));
                            }
                        }
                    });
            });
    }
    if (!boosts.empty()) {
        detail::parallel_for(count, samples_per_block, context.part(1.0, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t s = begin; s < end; ++s) {
                                     boosts[s] = std::clamp(boosts[s], -1.0F, 1.0F);
                                 }
                             });
    }
    context.report_progress(1.0);
}

class MultiscaleDetail : public Process {
  public:
    explicit MultiscaleDetail(ProcessDeclaration declaration = multiscale_detail_declaration())
        : Process(std::move(declaration)) {}

  protected:
    // Below radius 8 the medians stay on the CPU, and Wavelet has medians only in the model of the
    // compact sources.
    [[nodiscard]] bool on_gpu_with(const ParameterSet& parameters) const override {
        const Settings settings = settings_of(parameters);
        const Needs needs = needs_of(settings);
        return needs.model ||
               (!settings.wavelet &&
                detail::device_takes_median_layers(detail::MedianDecomposition::median_wavelet,
                                                   needs.layers()));
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        return changed(input, parameters, nullptr, context);
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        // Colour finds nothing to change in one channel.
        if (!on_gpu_with(parameters) ||
            (input.channels() == 1 && parameters.choice("colour") == options::colour)) {
            context.report_processor();
            return changed(input, parameters, nullptr, context);
        }
        detail::DeviceMedian device(context, {.width = input.width(), .height = input.height()});
        if (!device.refusal().empty()) {
            context.report_caution("Multiscale Detail ran on the processor: " + device.refusal());
            context.report_processor();
            return changed(input, parameters, nullptr, context);
        }
        return changed(input, parameters, &device, context);
    }

  private:
    /// The result with Each channel on three channels and a boost laid over them with Hard light:
    /// weakening and noise reduction of every channel on its own, then the boosts of I1.
    [[nodiscard]] static Image each_channel_with_hard_light(const Image& input,
                                                            const Settings& settings, bool details,
                                                            detail::DeviceMedian* device,
                                                            Image output,
                                                            const ExecutionContext& context) {
        Settings others = settings;
        Settings boosting = settings;
        for (std::size_t s = 0; s < scale_count; ++s) {
            others.scales.at(s).amount = std::min(others.scales.at(s).amount, 0.0);
            boosting.scales.at(s).amount = std::max(boosting.scales.at(s).amount, 0.0);
            boosting.scales.at(s).reduction = 0.0;
        }
        const Needs needs = needs_of(others);
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const std::size_t count = size.count();
        const double others_share = needs.layers() > 0 ? 0.75 : 0.0;
        for (std::size_t c = 0; c < 3; ++c) {
            const auto plane = input.plane(c);
            const auto target = output.plane(c);
            const ExecutionContext part =
                context.part(others_share * static_cast<double>(c) / 3.0,
                             others_share * static_cast<double>(c + 1) / 3.0);
            if (needs.layers() == 0) {
                detail::parallel_for(count, samples_per_block, part,
                                     [&](std::size_t begin, std::size_t end) {
                                         for (std::size_t i = begin; i < end; ++i) {
                                             target[i] = plane[i];
                                         }
                                     });
                continue;
            }
            const std::vector<std::uint8_t> usable = detail::finite_mask(
                std::span<const std::span<const float>>(&plane, 1), part.part(0.0, 0.0));
            change_of_plane(plane, size, usable, others, needs, false, target, {}, device,
                            part.part(0.0, 0.98));
            detail::parallel_for(count, samples_per_block, part.part(0.98, 1.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         target[i] = !usable.empty() && usable[i] == 0
                                                         ? plane[i]
                                                         : detail::float_result(
                                                               static_cast<double>(plane[i]) +
                                                               static_cast<double>(target[i]));
                                     }
                                 });
        }

        const ExecutionContext part = context.part(others_share, 1.0);
        const std::array<std::span<const float>, 3> from{input.plane(0), input.plane(1),
                                                         input.plane(2)};
        const std::array<std::span<float>, 3> to{output.plane(0), output.plane(1), output.plane(2)};
        const std::vector<std::uint8_t> usable = detail::finite_mask(from, part.part(0.0, 0.0));
        detail::PlaneBuffer brightness(count);
        detail::parallel_for(
            count, samples_per_block, part.part(0.0, 0.0), [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    brightness[i] = detail::float_result(
                        detail::to_opponent(from[0][i], from[1][i], from[2][i]).i1);
                }
            });
        const detail::BrightnessGuard guard(detail::brightness_noise(input, part.part(0.0, 0.02)));
        // The boosts are all that changes here.
        detail::PlaneBuffer boosts(count);
        detail::PlaneBuffer stars;
        change_of_plane(brightness, size, usable, boosting, needs_of(boosting), false, boosts, {},
                        device, part.part(0.02, 0.98), &stars);
        detail::parallel_for(
            count, samples_per_block, part.part(0.98, 1.0),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    if (usable.empty() || usable[i] != 0) {
                        const detail::Rgb laid = hard_light_brightness(
                            detail::Rgb{.r = to[0][i], .g = to[1][i], .b = to[2][i]},
                            std::clamp(static_cast<double>(boosts[i]), -1.0, 1.0), guard,
                            stars.empty() ? 0.0 : stars[i]);
                        to[0][i] = detail::float_result(laid.r);
                        to[1][i] = detail::float_result(laid.g);
                        to[2][i] = detail::float_result(laid.b);
                    }
                    for (std::size_t c = 0; details && c < 3; ++c) {
                        if (std::isfinite(from.at(c)[i])) {
                            to.at(c)[i] = detail::float_result(static_cast<double>(to.at(c)[i]) -
                                                               static_cast<double>(from.at(c)[i]));
                        }
                    }
                }
            });
        return output;
    }

    /// The result, the medians on the device where there is one.
    [[nodiscard]] static Image changed(const Image& input, const ParameterSet& parameters,
                                       detail::DeviceMedian* device,
                                       const ExecutionContext& context) {
        const Settings settings = settings_of(parameters);
        const Needs needs = needs_of(settings);
        const bool details = parameters.choice("result") == options::details;
        const std::string& colour = parameters.choice("colour");
        const std::size_t channels = input.channels();
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const std::size_t count = size.count();
        Image output = Image::uninitialized(input.width(), input.height(), channels);
        output.metadata() = input.metadata();

        const bool joint = channels == 3 && colour != options::each_channel;
        const bool nothing_to_change = channels == 1 && colour == options::colour;
        if (nothing_to_change && needs.layers() > 0) {
            context.report_caution(
                "Multiscale Detail: the image has one channel and so no colour; Colour leaves it "
                "as it is. Choose Each channel or Brightness.");
        }

        if (needs.layers() == 0 || nothing_to_change) {
            // Nothing changes: the image itself, or details of 0.
            for (std::size_t c = 0; c < channels; ++c) {
                const auto plane = input.plane(c);
                const auto target = output.plane(c);
                detail::parallel_for(count, samples_per_block, context.part(0.0, 0.0),
                                     [&](std::size_t begin, std::size_t end) {
                                         for (std::size_t i = begin; i < end; ++i) {
                                             target[i] = details && std::isfinite(plane[i])
                                                             ? 0.0F
                                                             : plane[i];
                                         }
                                     });
            }
            context.report_progress(1.0);
            return output;
        }

        if (channels == 3 && !joint && settings.hard_light) {
            return each_channel_with_hard_light(input, settings, details, device, std::move(output),
                                                context);
        }

        // The sum of the boosts, on its own for Hard light only.
        detail::PlaneBuffer boosts;
        if (settings.hard_light) {
            boosts.resize(count);
        }

        if (!joint) {
            const double share = 1.0 / static_cast<double>(channels);
            for (std::size_t c = 0; c < channels; ++c) {
                const auto plane = input.plane(c);
                const auto target = output.plane(c);
                const ExecutionContext part = context.part(share * static_cast<double>(c),
                                                           share * static_cast<double>(c + 1));
                const std::vector<std::uint8_t> usable = detail::finite_mask(
                    std::span<const std::span<const float>>(&plane, 1), part.part(0.0, 0.0));
                detail::PlaneBuffer stars;
                change_of_plane(plane, size, usable, settings, needs, false, target, boosts, device,
                                part.part(0.0, 0.98), &stars);
                detail::parallel_for(
                    count, samples_per_block, part.part(0.98, 1.0),
                    [&](std::size_t begin, std::size_t end) {
                        for (std::size_t i = begin; i < end; ++i) {
                            if (!usable.empty() && usable[i] == 0) {
                                target[i] = plane[i];
                                continue;
                            }
                            if (settings.hard_light) {
                                const auto x = static_cast<double>(plane[i]);
                                const auto change = static_cast<double>(target[i]);
                                const double star = stars.empty() ? 0.0 : stars[i];
                                target[i] = detail::float_result(
                                    change + hard_light_change(x + change, boosts[i], star));
                            }
                            if (!details) {
                                target[i] = detail::float_result(static_cast<double>(plane[i]) +
                                                                 static_cast<double>(target[i]));
                            }
                        }
                    });
            }
            return output;
        }

        const auto r = input.plane(0);
        const auto g = input.plane(1);
        const auto b = input.plane(2);
        const std::array<std::span<const float>, 3> planes{r, g, b};
        const std::vector<std::uint8_t> usable =
            detail::finite_mask(planes, context.part(0.0, 0.0));
        const auto o0 = output.plane(0);
        const auto o1 = output.plane(1);
        const auto o2 = output.plane(2);
        detail::PlaneBuffer treated(count);
        const auto opponent = [&](std::size_t i) { return detail::to_opponent(r[i], g[i], b[i]); };
        // A pixel that takes no part keeps its samples; its details are 0 where a sample is
        // finite.
        const auto kept = [&](float value) {
            return details && std::isfinite(value) ? 0.0F : value;
        };
        const auto keep = [&](std::size_t i) {
            o0[i] = kept(r[i]);
            o1[i] = kept(g[i]);
            o2[i] = kept(b[i]);
        };
        const auto write = [&](std::size_t i, const detail::Rgb& rgb) {
            if (details) {
                o0[i] = detail::float_result(rgb.r - static_cast<double>(r[i]));
                o1[i] = detail::float_result(rgb.g - static_cast<double>(g[i]));
                o2[i] = detail::float_result(rgb.b - static_cast<double>(b[i]));
            } else {
                o0[i] = detail::float_result(rgb.r);
                o1[i] = detail::float_result(rgb.g);
                o2[i] = detail::float_result(rgb.b);
            }
        };

        if (colour == options::brightness) {
            detail::parallel_for(count, samples_per_block, context.part(0.0, 0.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         treated[i] = detail::float_result(opponent(i).i1);
                                     }
                                 });
            const detail::BrightnessGuard guard(
                detail::brightness_noise(input, context.part(0.0, 0.02)));
            detail::PlaneBuffer stars;
            change_of_plane(treated, size, usable, settings, needs, false, o0, boosts, device,
                            context.part(0.02, 0.98), &stars);
            detail::parallel_for(
                count, samples_per_block, context.part(0.98, 1.0),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (!usable.empty() && usable[i] == 0) {
                            keep(i);
                            continue;
                        }
                        const double change = o0[i];
                        const auto decomposed = static_cast<double>(treated[i]);
                        const double i1 = opponent(i).i1;
                        const detail::Rgb changed =
                            detail::with_brightness(r[i], g[i], b[i], i1, i1 + change, guard,
                                                    decomposed > 0.0 && decomposed + change > 0.0);
                        const double star = stars.empty() ? 0.0 : stars[i];
                        write(i, settings.hard_light
                                     ? hard_light_brightness(changed, boosts[i], guard, star)
                                     : changed);
                    }
                });
            return output;
        }

        // Colour: I2 into the change of plane 1, then I3 into that of plane 2.
        for (std::size_t k = 0; k < 2; ++k) {
            const ExecutionContext part =
                context.part(0.49 * static_cast<double>(k), 0.49 * static_cast<double>(k + 1));
            detail::parallel_for(count, samples_per_block, part.part(0.0, 0.0),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         const detail::Opponent o = opponent(i);
                                         treated[i] = detail::float_result(k == 0 ? o.i2 : o.i3);
                                     }
                                 });
            change_of_plane(treated, size, usable, settings, needs, true, k == 0 ? o1 : o2, {},
                            device, part);
        }
        detail::parallel_for(count, samples_per_block, context.part(0.98, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (!usable.empty() && usable[i] == 0) {
                                         keep(i);
                                         continue;
                                     }
                                     detail::Opponent o = opponent(i);
                                     o.i2 += static_cast<double>(o1[i]);
                                     o.i3 += static_cast<double>(o2[i]);
                                     write(i, detail::from_opponent(o));
                                 }
                             });
        return output;
    }
};

/// The isolated layer has signed values around zero, often far below the sky level of
/// the image. Map both signs into view without touching the image's display settings.
/// Reuse the layer buffer and keep the work on the preview thread.
class ScalePreview final : public MultiscaleDetail {
  public:
    ScalePreview() : MultiscaleDetail(preview_declaration()) {}

  private:
    static ProcessDeclaration preview_declaration() {
        auto declaration = multiscale_detail_declaration();
        declaration.identifier = "multiscale_detail_preview";
        declaration.keeps_linearity = false;
        declaration.keeps_flux_scale = false;
        declaration.stretches = true;
        return declaration;
    }

    Image compute(const Image& input, const ParameterSet& parameters,
                  const ExecutionContext& context) const override {
        return in_view(MultiscaleDetail::compute(input, parameters, context.part(0.0, 0.96)),
                       context);
    }

    Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                         const ExecutionContext& context) const override {
        return in_view(MultiscaleDetail::compute_on_gpu(input, parameters, context.part(0.0, 0.96)),
                       context);
    }

    /// The layer around mid grey.
    static Image in_view(Image layer, const ExecutionContext& context) {
        const auto samples = layer.samples();
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (i % samples_per_block == 0 && context.cancel_requested()) {
                throw ProcessCancelled();
            }
            if (std::isfinite(samples[i])) {
                sum += std::abs(samples[i]);
                ++count;
            }
        }
        // Three mean absolute deviations from zero reach quarter or three-quarter grey.
        // Bright outliers approach black and white smoothly. A flat layer stays grey.
        const double knee = count ? 3.0 * sum / static_cast<double>(count) : 0.0;
        detail::parallel_for(
            samples.size(), samples_per_block, context.part(0.96, 1.0),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    const double x = samples[i];
                    if (std::isfinite(x)) {
                        samples[i] = x == 0
                                         ? 0.5F
                                         : static_cast<float>(0.5 + 0.5 * x / (std::abs(x) + knee));
                    }
                }
            });
        return layer;
    }
};

} // namespace

std::unique_ptr<Process> make_multiscale_detail() { return std::make_unique<MultiscaleDetail>(); }

} // namespace processes

const Process& multiscale_detail_preview() {
    static const processes::ScalePreview preview;
    return preview;
}

std::size_t multiscale_detail_scales_used(const ParameterSet& parameters) {
    return processes::needs_of(processes::settings_of(parameters)).layers();
}

} // namespace starbench
