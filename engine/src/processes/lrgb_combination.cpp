// SPDX-License-Identifier: GPL-3.0-or-later

// lrgb_combination: gives a colour image the lightness of a luminance image (L) and the colour of
// red, green and blue images (R, G, B) or its own, with transfer curves for the lightness and the
// saturation and a chrominance noise reduction, in CIE L*a*b* (starbench/lrgb_combine.h).
//
// Colour space. Samples are taken as sRGB-encoded (stretched) values with the primaries, the D65
// white and the transfer function of IEC 61966-2-1 (1999), which the program assumes everywhere
// (BT.709 luminance weights): CIE XYZ through the matrix of channels/lightness.h, normalised to
// the white, and CIE 1976 L*a*b* of it as CIE 15:2004, "Colorimetry", 3rd edition, section 8.2.1
// (ISO/CIE 11664-4) defines it, L* = 116 f(Y/Yn) - 16, a* = 500 (f(X/Xn) - f(Y/Yn)),
// b* = 200 (f(Y/Yn) - f(Z/Zn)). The lightness of a one-channel sample l is that of the grey
// (l, l, l), as replace_lightness and extract_luminance take it (starbench/channels.h).
//
// Two methods. CIE L*a*b* (the default) is the one for stretched images, for each pixel
// (channels/lrgb.h, lrgb_pixel):
//
// 1. The colour. Each of R, G, B that is given replaces its channel of the image, multiplied by
//    its weight; with "uniform RGB ranges" the three weights are first divided by the largest of
//    them, so that the strongest keeps its full range. Channels without an image are the image's
//    own, as they stand.
// 2. The lightness. Its f(Y/Yn) moves the fraction w_L (the luminance weight) of the way to that
//    of the luminance sample: with w_L = 1 the pixel gets the luminance image's L*. Without a
//    luminance image it is the colour's own. Then the lightness transfer: L*/100 goes through the
//    midtones balance curve with the balance m_L.
// 3. The chrominance. a* and b* of the colour stay (the chroma C* stays when the lightness
//    changes, as in a replacement of L* in CIE L*a*b*), smoothed first by the chrominance noise
//    reduction if it is on. Then the saturation transfer: C*/200, the c of CIE L*c*h* as
//    split_channels writes it, goes through the midtones balance curve with the balance m_S, and
//    a* and b* are scaled by the same factor, so that the hue angle h stays exactly.
// 4. Back to RGB through XYZ, encoded. With "keep within 0 to 1" a colour that leaves the range 0
//    to 1 (widened to the colour's own samples and to the new luminance, so that neither is cut)
//    moves in linear RGB towards the grey of its new luminance just far enough: L* and the hue
//    (dominant wavelength) stay, the saturation drops. Without it nothing is limited.
//
// The luminance ratio is the method for linear images (lrgb_ratio_pixel): the colour of step 1
// is multiplied by Y'/Y, Y its luminance with the BT.709 weights of the samples as they are and Y'
// that luminance moved the fraction w_L of the way to the luminance sample, so that the pixel gets
// the luminance Y' and the ratios of its channels, hue and saturation in linear light, stay; the
// range as in step 4, on the samples. The transfers and the noise reduction belong to CIE L*a*b*
// and are not used. A dark pixel whose Y is near 0 takes a large factor, so the colour noise of a
// dark background grows with it; a pixel with Y <= 0 becomes the grey Y'.
//
// Matching the luminance (both methods, with a luminance image): the luminance samples are
// multiplied by the ratio of two medians, that of the colour's own lightness (the lightness
// sample of step 2, or Y) over that of the luminance image, before anything else, so that the two
// have the same brightness in the middle; when either median is not above 1e-8 nothing is matched
// and the messages say why.
//
// The midtones balance curve is f(x) = (m - 1) x / ((2m - 1) x - m), the midtone transfer
// function of the stretches (processes/midtone_transfer.h), continued beyond 0 and 1 along its
// tangents; m = 1/2 is the identity bit for bit, lower values raise the lightness or the
// saturation, higher ones lower it.
//
// Chrominance noise reduction, on whole planes before step 3's transfer: a* and b* of every pixel
// (step 1's colour) are planes of floats; each is decomposed with the starlet transform
// (multiscale/starlet.h) into the smoothed layers S plus the rest. Its noise sigma is estimated
// from its multiresolution support (multiscale/noise_estimate.h), sigma_j = sigma e_j in layer j
// (starlet_noise_factor).
// The S finest layers are taken away, except that in the P finest of them (the protected layers)
// coefficients exceeding 3 sigma_j retain local chromatic detail. The output plane is the
// input minus what is taken away, never rebuilt from its layers. The lightness is not touched.
//
// Sources. Replacing the lightness in CIE L*a*b* is as Siril's documentation of RGB composition
// describes it, https://siril.readthedocs.io/en/latest/processing/rgbcomp.html. The luminance
// weight as a share of the lightness, the controls of lightness and saturation as midtones balances
// with 0.5 as the neutral value, the noise reduction of the chrominance, the option of uniform
// ranges, and the defaults of lightness 0.5, weights of 1 and uniform ranges switched on follow the
// forum replies by J. Conejero that docs/processes/lrgb_combination.md cites. The luminance ratio
// for linear images and the matching of the luminance by the ratio of medians are as in Seti Astro
// Suite Pro (Franklin Marek, GPL-3.0, https://github.com/setiastro/setiastrosuitepro), its
// documentation of luminance recombination. No code of these programs is used. See also U.-L. Pen
// (1999), https://arxiv.org/abs/astro-ph/9904170, for three noise widths as a wavelet threshold.
// The scales of the transfer curves (L*/100 and C*/200), the order of noise reduction and
// saturation, the division by the largest weight, the wavelet (the starlet), the noise estimate and
// the range rule are Starbench's own, kept in the small functions of channels/lrgb.h so that they
// can be changed after measurements.
//
// Linear images. CIE L*a*b* and the sRGB encoding are meant for stretched samples. On linear
// samples the process runs, but the lightness and colour it computes are not those a viewer sees;
// the description says so. The engine cannot tell a linear image from a stretched one, so it does
// not warn.
//
// Special values: a pixel with a sample that is not finite, in the image or in an input that takes
// part, is NaN in all three channels; with the noise reduction it takes no part in the smoothing
// (normalised convolution, multiscale/plane_filters.h). Results do not depend on the number of
// threads: every pixel is computed from its own samples (and the planes of the noise reduction,
// which do not depend on it either) in double precision, rounded once to float.
//
// The process runs on the CPU. The pixel needs the sRGB transfer function (a power of 2.4), the
// cube root of L*a*b* and the hypotenuse of a* and b*, which a kernel reproduces only through the
// double-double functions of dynamic_range_compression_image.comp, within a tolerance; the noise
// reduction needs the starlet transform and the median of the noise estimate on whole planes,
// which have no GPU path of their own; and the process is not one that previews run often (it
// reads other images, so it cannot be an adjustment layer). See docs/processes/lrgb_combination.md.
//
// The other images. Parameters name them (TextParameter::names_image), each optional; the process
// reads them through ExecutionContext::images when it runs and checks them (check_images: one
// channel, the width and height of the colour image). Its result depends on them throughout, so
// it does not settle them into other parameters (ProcessDeclaration::settles_images): a document
// keeps the result of its step, and the step's parameters keep the names.

#include "channels/lrgb.h"
#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "process/credits.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"
#include "text/number_text.h"

#include <starbench/lrgb_combine.h>
#include <starbench/process.h>
#include <starbench/result_metadata.h>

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
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::processes {

namespace {

namespace options {
constexpr const char* off = "off";
constexpr const char* on = "on";
constexpr const char* lab = "lab";
constexpr const char* ratio = "luminance_ratio";
} // namespace options

/// Medians at or below this are taken for no brightness when the luminance is matched.
constexpr double least_median = 1e-8;

/// Coefficients of a protected layer above this many noise widths stay.
constexpr double significance = 3.0;

/// Pixels per block of the parallel loops.
constexpr std::size_t pixels_per_block = std::size_t{1} << 14U;

/// Shares of the progress taken by the matching of the luminance and by the noise reduction,
/// when they are on.
constexpr double match_share = 0.15;
constexpr double noise_share = 0.6;

ProcessDeclaration lrgb_combination_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(lrgb_process_identifier);
    declaration.label = "LRGB Combination";
    declaration.summary = "Combines the detail of a luminance image with the colour of red, green "
                          "and blue images or of the colour image itself, with curves for "
                          "lightness and saturation.";
    declaration.description =
        "Colour data are often shorter or noisier than a luminance (L) image taken through a clear "
        "filter, which carries most of the detail. This process gives each pixel of a colour image "
        "the lightness of the luminance image and keeps its hue and saturation, which come from "
        "red, green and blue images (R, G, B) or from the colour image's own channels.\n"
        "\n"
        "The default method works in CIE L*a*b*. Every pixel's colour is converted, its lightness "
        "L* moves the share Luminance of the way to the lightness of the luminance image (all the "
        "way at 1), a* and b* stay, and the pixel is converted back to RGB. Two midtones balances "
        "then act: Lightness on L*, Saturation on the strength of the colour, the chroma; at 0.5 "
        "they change nothing, below 0.5 the image gets brighter or more colourful, above it darker "
        "or paler, and the hue of every pixel stays. Noise reduction, when on, removes the finest "
        "scales of a* and b*, where colour noise is, and leaves the lightness alone.\n"
        "\n"
        "Apply the process to the colour image and name the images for L, R, G and B: open images "
        "by their names in the program, files on the command line. Each is optional. A channel "
        "without its image keeps the colour image's own; without a luminance image the lightness "
        "stays as it is, and only Saturation and Noise reduction act. The images must have one "
        "channel and the colour image's width and height, and be registered onto each other, since "
        "nothing is resampled. The window can also make a new image from R, G and B. The images "
        "are read once, when the process is applied; the history keeps the result, so undo and "
        "redo do not need them, and a process icon keeps their names and reads whatever images are "
        "open under those names. Because it reads other images, the process cannot be an "
        "adjustment layer.\n"
        "\n"
        "CIE L*a*b* describes colour as the eye sees it, so it belongs to stretched images: on "
        "linear samples the process runs, but the lightness and colour it works with are not those "
        "of the picture. Stretch the luminance and the colour image first, to about the same "
        "brightness: a luminance much brighter than the colour's own lightness pales the colour. "
        "Extract Luminance shows that lightness for comparison, and Match the luminance scales the "
        "luminance image to it by their medians. For linear images choose Luminance ratio: each "
        "pixel is multiplied by its new luminance over its old one, which keeps the proportions of "
        "its channels, and the image is stretched afterwards. That method raises the colour noise "
        "of a dark sky together with the pixels, and it has no curves and no noise reduction. "
        "With it a linear image stays linear; with CIE L*a*b* the result counts as a stretched "
        "image.\n"
        "\n"
        "A pixel with a missing (NaN) or infinite value in any image that takes part ends without "
        "a value. A one-channel image has no colour, and the process leaves it as it is.";
    declaration.credits = {
        detail::seti_astro_suite_pro_credit(CreditKind::idea, "luminance recombination",
                                            "luminance ratio and matching by the medians"),
        detail::siril_credit(CreditKind::idea, "RGB composition",
                             "lightness replaced in CIE L*a*b*")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it reads other images.
    declaration.reduced_preview = ReducedPreview::full;
    // The luminance ratio multiplies each pixel by a factor. CIE L*a*b* replaces the lightness and
    // has two curves: its result counts as stretched.
    declaration.keeps_linearity = true;
    declaration.changes_linearity_with = [](const ParameterSet& parameters) {
        return parameters.choice("method") != options::ratio;
    };
    // The noise reduction reads neighbours.
    declaration.pointwise = false;

    declaration.uses_images = true;
    // The result depends on the other images throughout: nothing to settle them into.
    declaration.settles_images = false;

    const std::string weights = "Channels";
    const std::string noise = "Colour Noise Reduction";
    const ParameterCondition when_lab{.parameter = "method", .options = {options::lab}};
    const ParameterCondition when_noise{.parameter = "chrominance_noise_reduction",
                                        .options = {options::on}};
    auto weight = [&](const char* identifier, const char* label, std::string help) {
        return ParameterDeclaration{
            .identifier = identifier,
            .label = label,
            .help = std::move(help),
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
            .group = weights,
        };
    };
    auto image = [](std::string_view identifier, const char* label, std::string help,
                    const char* example) {
        return ParameterDeclaration{
            .identifier = std::string(identifier),
            .label = label,
            .help = std::move(help),
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {example},
                                  .names_image = true,
                                  .image_optional = true},
            .of_image = true,
        };
    };
    declaration.parameters = {
        image(lrgb_luminance_parameter, "Luminance image",
              "Supplies the lightness: a one-channel image such as the clear-filter stack, chosen "
              "by name among the open images in the program, or as a file path on the command "
              "line. Empty: the colour image keeps its own lightness.",
              "M42_L"),
        image(lrgb_red_parameter, "Red image",
              "Supplies the red of the colour: a one-channel image, chosen like the luminance "
              "image. Empty: the colour image's own red is used.",
              "M42_R"),
        image(lrgb_green_parameter, "Green image",
              "Supplies the green of the colour: a one-channel image, chosen like the luminance "
              "image. Empty: the colour image's own green is used.",
              "M42_G"),
        image(lrgb_blue_parameter, "Blue image",
              "Supplies the blue of the colour: a one-channel image, chosen like the luminance "
              "image. Empty: the colour image's own blue is used.",
              "M42_B"),
        ParameterDeclaration{
            .identifier = "method",
            .label = "Method",
            .help = "CIE L*a*b* (the default) exchanges the lightness of stretched images; "
                    "Luminance ratio scales the pixels of linear images.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            {.identifier = options::lab,
                             .label = "CIE L*a*b* (stretched)",
                             .help = "For stretched images: L* is exchanged, a* and b* are kept. "
                                     "Only this method has the curves and the noise reduction."},
                            {.identifier = options::ratio,
                             .label = "Luminance ratio (linear)",
                             .help = "For linear images: every pixel is scaled by its new "
                                     "luminance over its old one, which keeps the proportions of "
                                     "its channels; stretch afterwards. No curves, no noise "
                                     "reduction."},
                        },
                    .default_value = options::lab,
                },
        },
        ParameterDeclaration{
            .identifier = "lightness",
            .label = "Lightness",
            .help = "Midtones balance of the new lightness, from 0.001 to 0.999. At 0.5, the "
                    "default, it changes nothing; under 0.5 the image gets brighter, over it "
                    "darker, with black and white fixed. CIE L*a*b* method only.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.001,
                                  .maximum = 0.999,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .used_when = when_lab,
        },
        ParameterDeclaration{
            .identifier = "saturation",
            .label = "Saturation",
            .help = "Midtones balance of the chroma, the strength of the colour, from 0.001 to "
                    "0.999. At 0.5, the default, it changes nothing; under 0.5 colours get "
                    "stronger, over it weaker. Hues are kept and greys stay grey. A value a little "
                    "under 0.5 gives back the colour that a brighter luminance has paled. CIE "
                    "L*a*b* method only.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.001,
                                  .maximum = 0.999,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .used_when = when_lab,
        },
        weight("luminance_weight", "Luminance",
               "How far the lightness moves from the colour's own towards that of the luminance "
               "image, from 0 to 1: at 1, the default, all the way; at 0.5 halfway; at 0 not at "
               "all. No effect without a luminance image."),
        ParameterDeclaration{
            .identifier = "match_luminance",
            .label = "Match the luminance",
            .help = "Before the combination, multiplies the luminance image by the median of the "
                    "colour's own lightness (of its luminance with Luminance ratio) over the "
                    "luminance image's median, so that the two agree in the middle tones and the "
                    "colour is neither paled nor darkened. Off by default; stretching both images "
                    "to a similar level does the same.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
            .group = weights,
        },
        weight("red_weight", "Red",
               "Multiplies the red image named above, from 0 to 1 (1 by default); with Uniform RGB "
               "ranges after the three weights are divided by the largest. It does not act on the "
               "colour image's own red."),
        weight("green_weight", "Green",
               "Multiplies the green image named above, from 0 to 1 (1 by default); with Uniform "
               "RGB ranges after the three weights are divided by the largest. It does not act on "
               "the colour image's own green."),
        weight("blue_weight", "Blue",
               "Multiplies the blue image named above, from 0 to 1 (1 by default); with Uniform "
               "RGB ranges after the three weights are divided by the largest. It does not act on "
               "the colour image's own blue."),
        ParameterDeclaration{
            .identifier = "uniform_rgb",
            .label = "Uniform RGB ranges",
            .help = "On (the default), the three weights are divided by the largest one, so that "
                    "the strongest channel is used at full scale and the ratios between them stay. "
                    "With all weights at 1 it changes nothing.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
            .group = weights,
        },
        ParameterDeclaration{
            .identifier = "chrominance_noise_reduction",
            .label = "Noise reduction",
            .help = "Smooths a* and b* of CIE L*a*b* in their finest scales, where colour noise "
                    "is; the lightness is not touched. Off by default; CIE L*a*b* method only.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            {.identifier = options::off,
                             .label = "Off",
                             .help = "The colour is used unchanged."},
                            {.identifier = options::on,
                             .label = "On",
                             .help = "The finest scales of a* and b* are removed."},
                        },
                    .default_value = options::off,
                },
            .advanced = true,
            .used_when = when_lab,
            .group = noise,
        },
        ParameterDeclaration{
            .identifier = "smoothed_layers",
            .label = "Smoothed layers",
            .help = "Number of fine scales removed from a* and b*, from 1 to 6. Each scale is "
                    "twice the size of the one before (1 to 2 pixels, 2 to 4, and so on), so the "
                    "default 4 acts up to about 16 pixels. Only with Noise reduction on.",
            .kind = IntegerParameter{.default_value = 4,
                                     .minimum = 1,
                                     .maximum = 6,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = true,
            .used_when = when_noise,
            .group = noise,
        },
        ParameterDeclaration{
            .identifier = "protected_layers",
            .label = "Protected layers",
            .help = "In this many of the finest removed scales, from 0 to 5 and at most Smoothed "
                    "layers (2 by default), coefficients more than 3 noise widths strong are kept, "
                    "so that small stars and sharp edges keep their colour. Only with Noise "
                    "reduction on.",
            .kind = IntegerParameter{.default_value = 2,
                                     .minimum = 0,
                                     .maximum = 5,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = true,
            .used_when = when_noise,
            .group = noise,
        },
        ParameterDeclaration{
            .identifier = "keep_in_range",
            .label = "Keep within 0 to 1",
            .help = "On (the default), a colour that the new lightness or saturation pushes "
                    "outside 0 to 1 moves towards the grey of the same lightness until it fits: "
                    "lightness and hue stay, saturation drops. Off, nothing is limited.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
        },
    };
    return declaration;
}

/// The weights of R, G and B as they multiply their images.
std::array<double, 3> rgb_weights(const ParameterSet& parameters) {
    std::array<double, 3> weights{parameters.real("red_weight"), parameters.real("green_weight"),
                                  parameters.real("blue_weight")};
    if (parameters.boolean("uniform_rgb")) {
        const double largest = std::max({weights[0], weights[1], weights[2]});
        if (largest > 0.0) {
            for (double& weight : weights) {
                weight /= largest;
            }
        }
    }
    return weights;
}

/// The colour of the pixels: each channel the image's own or a given image times its weight.
struct ColourSource {
    std::array<const float*, 3> planes{};
    std::array<double, 3> factors{1.0, 1.0, 1.0};
    std::array<bool, 3> replaced{};

    [[nodiscard]] double sample(std::size_t channel, std::size_t i) const noexcept {
        const auto value = static_cast<double>(planes[channel][i]);
        return replaced[channel] ? factors[channel] * value : value;
    }
};

/// The other images a run reads, held while it runs, in the order luminance, red, green, blue;
/// null where the parameters name none.
struct ReadImages {
    std::array<std::shared_ptr<const Image>, 4> images;
    std::array<std::string, 4> names;
};

constexpr std::array<std::string_view, 4> image_parameters{
    lrgb_luminance_parameter, lrgb_red_parameter, lrgb_green_parameter, lrgb_blue_parameter};

/// The names the parameters give, in the order of image_parameters; empty for none.
std::array<std::string, 4> image_names(const ParameterSet& parameters) {
    std::array<std::string, 4> names;
    for (std::size_t i = 0; i < names.size(); ++i) {
        names[i] = parameters.text(image_parameters[i]);
    }
    return names;
}

ColourSource colour_source(const Image& image, const ParameterSet& parameters,
                           const ReadImages& read) {
    const std::array<double, 3> weights = rgb_weights(parameters);
    ColourSource source;
    for (std::size_t c = 0; c < 3; ++c) {
        if (const auto& given = read.images[c + 1]) {
            source.planes[c] = given->plane(0).data();
            source.factors[c] = weights[c];
            source.replaced[c] = true;
        } else {
            source.planes[c] = image.plane(c).data();
        }
    }
    return source;
}

/// The chrominance noise reduction of one plane (a* or b*), in place: the header comment at the
/// top of this file.
void reduce_chrominance(std::vector<float>& plane, detail::PlaneSize size,
                        std::span<const std::uint8_t> usable, std::size_t smoothed,
                        std::size_t protected_layers, const ExecutionContext& context) {
    detail::PlaneBuffer removed(size.count());
    std::vector<double> noise_widths(smoothed, 0.0);
    detail::for_each_starlet_layer(
        plane, size, smoothed, usable, context.part(0.0, 0.8), 0.5,
        [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
            const ExecutionContext& part) {
            ExecutionContext work = part;
            if (layer == 0) {
                // finer is the plane itself.
                const double sigma = detail::noise_sigma(finer, size, usable, part.part(0.0, 0.5));
                for (std::size_t j = 0; j < smoothed; ++j) {
                    noise_widths[j] = sigma * detail::starlet_noise_factor(j);
                }
                detail::fill_plane(removed, 0.0F, part);
                work = part.part(0.5, 1.0);
            }
            const bool guarded = layer < protected_layers;
            const double level = significance * noise_widths[layer];
            detail::parallel_for(
                size.count(), pixels_per_block, work, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (!usable.empty() && usable[i] == 0) {
                            continue;
                        }
                        const double w =
                            static_cast<double>(finer[i]) - static_cast<double>(coarser[i]);
                        if (guarded && std::abs(w) > level) {
                            continue;
                        }
                        removed[i] = detail::float_result(static_cast<double>(removed[i]) + w);
                    }
                });
        });
    detail::parallel_for(size.count(), pixels_per_block, context.part(0.8, 1.0),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 if (usable.empty() || usable[i] != 0) {
                                     plane[i] =
                                         detail::float_result(static_cast<double>(plane[i]) -
                                                              static_cast<double>(removed[i]));
                                 }
                             }
                         });
}

/// The factor that matches the luminance image to the colour's own lightness (the lightness
/// sample with lab, the luminance otherwise): the ratio of their medians, or 1 with a message
/// when either is not above least_median.
double matching_factor(const ColourSource& colour, const Image& luminance, const std::string& name,
                       bool lab, const ExecutionContext& context) {
    const std::size_t count = luminance.plane_size();
    detail::PlaneBuffer own(count);
    detail::parallel_for(
        count, pixels_per_block, context.part(0.0, 0.3), [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const double r = colour.sample(0, i);
                const double g = colour.sample(1, i);
                const double b = colour.sample(2, i);
                own[i] = detail::float_result(lab ? detail::pixel_lightness(r, g, b)
                                                  : detail::linear_luminance(r, g, b));
            }
        });
    const double lowest = -std::numeric_limits<float>::max();
    const double highest = std::numeric_limits<float>::max();
    const double own_median =
        detail::range_statistics(own, lowest, highest, context.part(0.3, 0.65)).median;
    const double given_median =
        detail::range_statistics(luminance.plane(0), lowest, highest, context.part(0.65, 1.0))
            .median;
    const std::string own_name = lab ? "the colour's lightness" : "the colour's luminance";
    if (!(own_median > least_median) || !(given_median > least_median)) {
        context.report_caution(
            "LRGB Combination did not match the luminance '" + name + "': the median of " +
            (!(given_median > least_median) ? "the luminance image" : own_name) + " is not above " +
            detail::shortest_real_text(least_median) + ", so the luminance is taken as it is.");
        return 1.0;
    }
    const double factor = own_median / given_median;
    context.report_message("LRGB Combination matched the luminance '" + name + "' to " + own_name +
                           ": its samples were multiplied by " +
                           detail::shortest_real_text(factor) + ".");
    return factor;
}

class LrgbCombination final : public Process {
  public:
    LrgbCombination() : Process(lrgb_combination_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (parameters.choice("chrominance_noise_reduction") == options::on &&
            parameters.integer("protected_layers") > parameters.integer("smoothed_layers")) {
            return "Protected layers (" + std::to_string(parameters.integer("protected_layers")) +
                   ") must not exceed Smoothed layers (" +
                   std::to_string(parameters.integer("smoothed_layers")) +
                   "): only smoothed layers can be protected.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        if (size.channels != 1 && size.channels != 3) {
            return "LRGB Combination acts on a colour image of three channels, and this image "
                   "has " +
                   std::to_string(size.channels) + ".";
        }
        if (size.channels == 1 && needs_images(parameters)) {
            // A one-channel image has no colour. Images to combine need a colour image.
            return "LRGB Combination combines images into a colour image, and this image has one "
                   "channel. Apply it to a colour image, or make a new image from red, green and "
                   "blue.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string>
    check_read_image(const ParameterSet& /*parameters*/, const NamedImageSize& image,
                     const ImageSize& /*size*/) const override {
        if (image.size.channels != 1) {
            return "LRGB Combination: the image " + image.name + " has " +
                   std::to_string(image.size.channels) +
                   " channels; the luminance, red, green and blue images each need one.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        std::vector<std::string> names;
        for (std::string& name : image_names(parameters)) {
            if (!name.empty()) {
                names.push_back(std::move(name));
            }
        }
        return names;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        if (input.channels() == 1) {
            // A one-channel image has no colour, and no images are named (check_size).
            Image output = input;
            return output;
        }
        const ReadImages read = read_images(input, parameters, context);
        const ColourSource colour = colour_source(input, parameters, read);
        const Image* luminance = read.images[0].get();
        const float* light = luminance != nullptr ? luminance->plane(0).data() : nullptr;
        const bool lab = parameters.choice("method") == options::lab;
        const detail::LrgbPixelSettings settings{
            .luminance_weight = parameters.real("luminance_weight"),
            .lightness = parameters.real("lightness"),
            .saturation = parameters.real("saturation"),
            .keep_in_range = parameters.boolean("keep_in_range"),
        };
        const std::size_t count = input.plane_size();
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const bool reduce = lab && parameters.choice("chrominance_noise_reduction") == options::on;
        const bool match = light != nullptr && parameters.boolean("match_luminance");
        const double match_end = match ? match_share : 0.0;
        const double noise_end = reduce ? match_end + noise_share : match_end;

        // The factor of the luminance samples.
        double factor = 1.0;
        if (match) {
            factor = matching_factor(colour, *luminance, read.names[0], lab,
                                     context.part(0.0, match_end));
        }

        // The smoothed a* and b* of the colour, when the noise reduction is on.
        std::vector<float> opponent_a;
        std::vector<float> opponent_b;
        if (reduce) {
            const ExecutionContext part = context.part(match_end, noise_end);
            opponent_a.resize(count);
            opponent_b.resize(count);
            std::vector<std::uint8_t> usable(count, 1);
            detail::parallel_for(count, pixels_per_block, part.part(0.0, 0.1),
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t i = begin; i < end; ++i) {
                                         const auto [a, b] = opponents(colour, i);
                                         const bool finite = std::isfinite(a) && std::isfinite(b);
                                         usable[i] = finite ? 1 : 0;
                                         opponent_a[i] = finite ? a : 0.0F;
                                         opponent_b[i] = finite ? b : 0.0F;
                                     }
                                 });
            if (std::find(usable.begin(), usable.end(), 0) == usable.end()) {
                usable.clear();
            }
            const auto smoothed = static_cast<std::size_t>(parameters.integer("smoothed_layers"));
            const auto guarded = static_cast<std::size_t>(parameters.integer("protected_layers"));
            reduce_chrominance(opponent_a, size, usable, smoothed, guarded, part.part(0.1, 0.55));
            reduce_chrominance(opponent_b, size, usable, smoothed, guarded, part.part(0.55, 1.0));
        }

        // Every sample is written by the loop below.
        Image output = Image::uninitialized(input.width(), input.height(), 3);
        output.metadata() = input.metadata();
        std::array<float*, 3> target{output.plane(0).data(), output.plane(1).data(),
                                     output.plane(2).data()};
        const bool smoothed = !opponent_a.empty();
        detail::parallel_for(
            count, pixels_per_block, context.part(noise_end, 1.0),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    const double l =
                        light != nullptr ? factor * static_cast<double>(light[i]) : 0.0;
                    std::array<float, 3> pixel{};
                    if (lab) {
                        const std::array<float, 2> opponent{smoothed ? opponent_a[i] : 0.0F,
                                                            smoothed ? opponent_b[i] : 0.0F};
                        pixel = detail::lrgb_pixel(colour.sample(0, i), colour.sample(1, i),
                                                   colour.sample(2, i), l, light != nullptr,
                                                   smoothed ? opponent.data() : nullptr, settings);
                    } else {
                        pixel = detail::lrgb_ratio_pixel(colour.sample(0, i), colour.sample(1, i),
                                                         colour.sample(2, i), l, light != nullptr,
                                                         settings);
                    }
                    target[0][i] = pixel[0];
                    target[1][i] = pixel[1];
                    target[2][i] = pixel[2];
                }
            });
        return output;
    }

  private:
    /// Reads the images the parameters name through the context and checks them for the image.
    [[nodiscard]] ReadImages read_images(const Image& input, const ParameterSet& parameters,
                                         const ExecutionContext& context) const {
        ReadImages read;
        read.names = image_names(parameters);
        std::vector<NamedImageSize> sizes;
        for (std::size_t i = 0; i < read.names.size(); ++i) {
            const std::string& name = read.names[i];
            if (name.empty()) {
                continue;
            }
            read.images[i] = context.images(name);
            if (read.images[i] == nullptr) {
                throw ProcessError("LRGB Combination: there is no image " + name + " to read.");
            }
            const Image& image = *read.images[i];
            sizes.push_back(NamedImageSize{
                .name = name, .size = {image.width(), image.height(), image.channels()}});
        }
        if (auto problem = check_images(
                parameters, ImageSize{input.width(), input.height(), input.channels()}, sizes)) {
            throw ProcessError(*problem);
        }
        return read;
    }

    /// a* and b* of the colour of pixel i, rounded to float; NaN where a sample is not finite.
    static std::array<float, 2> opponents(const ColourSource& colour, std::size_t i) {
        const double r = colour.sample(0, i);
        const double g = colour.sample(1, i);
        const double b = colour.sample(2, i);
        if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
            constexpr float nan = std::numeric_limits<float>::quiet_NaN();
            return {nan, nan};
        }
        const double red = detail::srgb_decode(r);
        const double green = detail::srgb_decode(g);
        const double blue = detail::srgb_decode(b);
        const double fx =
            detail::lab_f(detail::through_green(detail::srgb_to_xyz[0], red, green, blue));
        const double fy =
            detail::lab_f(detail::through_green(detail::srgb_to_xyz[1], red, green, blue));
        const double fz =
            detail::lab_f(detail::through_green(detail::srgb_to_xyz[2], red, green, blue));
        return {detail::float_result(500.0 * (fx - fy)), detail::float_result(200.0 * (fy - fz))};
    }
};

} // namespace

std::unique_ptr<Process> make_lrgb_combination() { return std::make_unique<LrgbCombination>(); }

} // namespace starbench::processes

namespace starbench {

std::string lrgb_new_image_problem(const ParameterSet& parameters,
                                   std::span<const NamedImageSize> images) {
    const Process& process = *find_process(lrgb_process_identifier);
    if (parameters.declaration().identifier != lrgb_process_identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to " + std::string(lrgb_process_identifier));
    }
    for (const std::string_view identifier :
         {lrgb_red_parameter, lrgb_green_parameter, lrgb_blue_parameter}) {
        if (parameters.text(identifier).empty()) {
            return "A new image needs a " + std::string(identifier) +
                   " image; choose red, green and blue.";
        }
    }
    const std::string& red = parameters.text(lrgb_red_parameter);
    const auto found = std::find_if(images.begin(), images.end(),
                                    [&](const NamedImageSize& image) { return image.name == red; });
    if (found == images.end()) {
        return {};
    }
    if (found->size.width == 0 || found->size.height == 0) {
        return "LRGB Combination: the red image " + red + " is empty.";
    }
    const ImageSize size{found->size.width, found->size.height, 3};
    return process.check_images(parameters, size, images).value_or(std::string());
}

Image lrgb_combine(const ParameterSet& parameters, const ExecutionContext& context,
                   const HeaderSource& headers) {
    const Process& process = *find_process(lrgb_process_identifier);
    if (parameters.declaration().identifier != lrgb_process_identifier) {
        throw ParameterError("These parameters belong to " + parameters.declaration().label +
                             ", not to LRGB Combination.");
    }
    if (const auto problem = process.check(parameters)) {
        throw ParameterError(*problem);
    }
    if (std::string problem = lrgb_new_image_problem(parameters, {}); !problem.empty()) {
        throw ProcessError(problem);
    }
    if (!context.images) {
        throw ProcessError("LRGB Combination: no images were given to read the red, green and "
                           "blue images from.");
    }
    // Each image is read once, here; the process reads them again from these.
    using Read = std::vector<std::pair<std::string, std::shared_ptr<const Image>>>;
    auto read = std::make_shared<Read>();
    std::vector<NamedImageSize> sizes;
    std::vector<MetadataSource> sources;
    for (const std::string_view identifier : processes::image_parameters) {
        const std::string& name = parameters.text(identifier);
        if (name.empty()) {
            continue;
        }
        std::shared_ptr<const Image> image = context.images(name);
        if (image == nullptr) {
            throw ProcessError("LRGB Combination: there is no image " + name + " to read.");
        }
        sizes.push_back(NamedImageSize{
            .name = name, .size = {image->width(), image->height(), image->channels()}});
        const ImageMetadata* header = headers ? headers(name) : nullptr;
        sources.push_back({header != nullptr ? header : &image->metadata(), name, image->width(),
                           image->height()});
        read->emplace_back(name, std::move(image));
    }
    if (std::string problem = lrgb_new_image_problem(parameters, sizes); !problem.empty()) {
        throw ProcessError(problem);
    }
    const std::string& red = parameters.text(lrgb_red_parameter);
    const auto front = std::find_if(read->begin(), read->end(),
                                    [&](const auto& entry) { return entry.first == red; });
    const std::size_t width = front->second->width();
    const std::size_t height = front->second->height();
    // The red, green and blue images replace every channel, so the image they replace holds
    // zeros; it gets the header of the sources.
    Image image(width, height, 3);
    ResultMetadata made = result_metadata(sources, width, height, true);
    for (const std::string& note : made.notes) {
        context.report_message(note);
    }
    image.metadata() = std::move(made.metadata);
    std::string entry = "Starbench lrgb_combination:";
    for (const MetadataSource& source : sources) {
        entry += " " + source.name;
    }
    entry += ", lightness " + detail::shortest_real_text(parameters.real("lightness")) +
             ", saturation " + detail::shortest_real_text(parameters.real("saturation"));
    image.metadata().keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    ExecutionContext combining = context;
    combining.images = [read](std::string_view name) -> std::shared_ptr<const Image> {
        for (const auto& [each, held] : *read) {
            if (each == name) {
                return held;
            }
        }
        return nullptr;
    };
    process.apply(image, parameters, combining);
    return image;
}

} // namespace starbench
