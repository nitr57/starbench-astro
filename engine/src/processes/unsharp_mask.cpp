// SPDX-License-Identifier: GPL-3.0-or-later

// unsharp_mask: sharpens by adding the difference between the image and a blurred copy of it.
//
// Method: unsharp masking, as in R. C. Gonzalez and R. E. Woods, "Digital Image Processing",
// 3rd ed., Pearson (2008), section 3.6.3 (unsharp masking and highboost filtering): the mask is
// the image minus its blurred copy, d = f - G * f, and the result is f + amount d. The blur is the
// Gaussian of gaussian_blur (multiscale/plane_filters.h: standard deviation radius, truncated at
// ceil(4 radius) pixels and scaled to a sum of 1, mirror rule at the borders). The threshold acts
// softly (Starbench's choice): the mask is shrunk towards 0 by the threshold,
// sign(d) max(|d| - threshold, 0), so differences within the threshold (noise) are not
// sharpened and the change grows continuously above it, without the edge a hard cut would draw.
//
// Colour. By default each channel is sharpened on its own. With Brightness only (three channels)
// the plane sharpened is the brightness I1 = (R + G + B) / 3 of multiscale/opponent_colour.h,
// and with_brightness there keeps the ratios of R, G and B from six widths of the sky noise
// of I1 above black. Up to two widths it adds the change to all three so that colour noise
// cannot grow, with a smooth transition between the two. A change to zero or below is always
// added. The guard uses brightness_noise of multiscale/neighbour_noise.h on the image treated:
// the whole image for the result, and for a preview on a reduced copy the copy, whose block
// means have noise of their own, smaller than the image's by up to the reduction (by less where
// neighbouring pixels share their noise). Measured on a sky at 0, 1, 3 and 10 widths of the
// noise of I1 with coloured stars (radius 8, amount 1, reductions 2, 4 and 8), the preview lies
// as close to the full result reduced alike with the noise of the copy as with the whole
// image's noise divided by the reduction (within 2 % for independent pixel noise), and closer
// with noise shared by neighbours (0.06 instead of 0.14 noise widths of the copy at reduction 2
// on a sky at 0); so the reduced preview scales as with Each channel.
//
// Deringing (Starbench's own rule). Around a bright, compact object such as a star the blurred
// copy lies above the image, so the mask is negative there and sharpening draws a dark ring.
// The rule takes the bright, compact part out of the image and limits the undershoot that this
// part alone would cause. For each plane f treated, with amount a and the Gaussian G:
//
//     c = f smoothed with the first starlet kernel (1, 4, 6, 4, 1) / 16 (multiscale/starlet.h)
//     o = the opening of c with a square of half width h = ceil(2 radius): its local minimum,
//         then the local maximum of that (plane_filters.h)
//     s = max(f - o, 0)                  the bright, compact part
//     e = max(a (G * s) - (1 + a) s, 0)  how far that part alone would pull the result below o
//     v = f + a sign(d) max(|d| - threshold, 0), as above
//     where v < f:  v = min(f, v + deringing e)
//
// The opening removes every bright structure into which the square does not fit and keeps the
// larger ones (the background, the nebula, broad dark lanes beside them), and f minus its
// opening, the white top-hat, holds the small bright objects. Both are standard grey-level
// morphology, described in R. Fisher, S. Perkins, A. Walker and E. Wolfart, "Hypermedia Image
// Processing Reference" (HIPR2), University of Edinburgh (2003), "Morphology - Opening",
// https://homepages.inf.ed.ac.uk/rbf/HIPR2/open.htm (grey-level opening as an erosion followed
// by a dilation), and the article "Top-hat transform" of the English Wikipedia,
// https://en.wikipedia.org/wiki/Top-hat_transform (read 2026-12-20). Smoothing before the
// opening keeps single noisy pixels from lowering it, and taking s from f rather than c keeps
// the star's own core in it. The link to the undershoot, e from s, is Starbench's own rule:
// a (G * s) - (1 + a) s is what sharpening s alone would add below 0, with the sign turned,
// wherever the blur spreads the part thinner than it is there (beside the star). Where the
// ring of f has its own reason, a dark structure beyond the blur's reach of every bright compact
// object, s and G * s are 0 and the rule does nothing, so dark lanes keep most of their
// deepening. Within that reach G * s is above 0 also where s is 0, and a dark structure there
// loses part of its deepening, up to all of it right beside a bright star or pixel.
// Deringing itself is local. On a reduced copy h follows the reduced radius. The result never rises
// above f where the rule acts (min(f, ...)), so a darkening is lessened, never turned into a
// brightening, and nothing changes where sharpening brightens: the peaks of stars rise as much as
// without it. Measured on synthetic stars of 1.7 and 4 pixels on sky and nebula (noise widths
// sigma, amount 1, deringing 1, radius 1.5 to 20): the ring of the brightest star falls from up to
// 12 sigma to about 1 sigma (2.2 on the nebula at radius 20); a dark lane away from the stars keeps
// 0.83 to 0.93 of its deepening from radius 3 on (0.58 at radius 1.5); empty sky becomes 0.20 to
// 0.26 sigma brighter on average, its noise 1.7 instead of 2.0 times the input's, as its darker
// grains are lifted.
//
// With a threshold above 0 the rule is the same: e does not depend on the threshold, which only
// shrinks the darkening the rule limits, so the rule takes a larger share of what remains, up to
// all of it (then v = f). Measured as above with a threshold of 1 and 2.5 noise widths: the
// rings fall below 0.5 sigma (1.4 on the nebula at radius 20), the sky brightens by 0.07 sigma
// and 0 sigma, but the dark lanes keep less of their deepening: 0.65 and 0.37 at radius 3, 0.9
// and 0.8 at radius 8.
//
// Star protection (Starbench's own rule). Sharpening raises the core of a star by amount times
// its difference to the blurred copy, by a factor of 1.2 at the defaults and up to 2, and makes
// the white disc of a bright star grow. The rule takes the star's own part out of the mask, so
// that the star stays as it is while the detail beside and below it is sharpened. For each plane
// f treated, with the strength P (Star protection) and c and h as above:
//
//     hp = max(h, 8)
//     op = the opening of c with a square of half width hp
//     sp = max(f - op, 0)                         the bright, compact part, as s above
//     q  = sp / max(f, sp) where sp > 0, else 0   its share of the value, 0 to 1
//     qd = the local maximum of q over 9 x 9 samples
//     W  = min(max((qd - 0.3) / 0.3, 0), 1)       0 up to a share of 0.3, 1 from 0.6
//     p  = (P W) sp                               the protected part
//     d  = (f - G * f) - (p - G * p)              the mask without the protected part's own
//     v  = f + a sign(d) max(|d| - threshold, 0), then the deringing with its own s and e
//
// The share decides, not the size: a star makes up most of the value of its core (0.75 to 0.9 on
// sky 0.1), faint nebula detail little (below 0.3 for 0.08 on a nebula of 0.25). Where P = 1, and
// W = 1 as far as the blur reaches, the star's own part of the mask, sp - G * sp, is gone: its peak
// does not rise, its own dark ring goes, and its flux stays, since p - G * p sums to 0. Only the
// sharpening of what lies under it remains. The floor of 8 pixels lets the square pass over the
// white core of a saturated star of up to about 7 pixels' radius, and the spread over 9 x 9 makes W
// constant over the core, so that no ring of the star's flank is sharpened alone. Taking p out
// before the threshold leaves the threshold to act on the rest. The opening and the top-hat are the
// standard morphology cited above; the weight by share and the removal of the protected part's own
// mask are Starbench's own rule, chosen in a study on synthetic scenes among rules that limit the
// result to a local maximum, hold the compact part without a weight, or blend instead of removing.
// Measured on synthetic stars of width 1.7 and 4 on sky 0.1 and on a nebula of 0.25 +- 0.08
// (amount 0.5 and 1, threshold 0 and 0.01, deringing 0 and 1, radius 1.5 to 20, P = 1), for
// stars that make up at least 0.7 of their core: the peak rises by a factor 0.99 to 1.00, no
// pixel turns white that was not (without the rule up to 68 per star), the width at half maximum
// stays within 1.5 percent and the flux within 7, the rings stay within 2 noise widths (6.5
// bright around saturated stars) and the rim within 5. Two cases lie outside the limits set for
// the study: at radius 20 the opening of half width 40 leaves part of a bright nebula in the
// compact part and holds it as well, so a wide saturated star on brighter nebula keeps up to 10
// percent more flux, and with threshold 0 wide stars of amplitude 0.8 and 0.85 on the nebula
// keep 0.85 of their area at 0.9 of the peak. Faint nebula detail (share below 0.3) keeps its
// gain, at least three
// quarters of it 8 pixels beside a star; close pairs keep their peaks and the saddle between
// them; empty sky at 0.1 and 0.25 is unchanged bit for bit.
//
// What it costs. Whatever makes up 0.3 or more of its pixels' value is held like a star: a knot
// of 0.2 on a nebula of 0.25 keeps about half of its gain, knots and filaments of 0.1 on sky 0.1
// a third and those of 0.3 none (bright filamentary nebulae on dark sky, small planetary
// nebulae). Galaxy cores are held too, and from radius 8 on they come out 4 to 7.5 noise widths
// darker than the input with a faint bright ring around them. Faint stars on bright nebula
// (share 0.3 to 0.6) are held in part. A saturated star whose white core is wider than the
// square (above about 8 pixels' radius) gets no help below radius 4. On a linear image with the
// background near 0 every grain of noise has a high share, so the noise and the faintest stars
// near black are sharpened less. The share does not change when the image is multiplied by a
// factor, but it does with the pedestal below it.
//
// Colour. With three channels and Each channel the channels share one weight W, computed as
// above from the brightness I1 (with a mask of the pixels whose three samples are usable): a
// weight of its own per channel would hold a faint coloured star in one channel and sharpen it
// in another, which changes its colour (by a quarter for a star of 0.25/0.15/0.1 on sky 0.1;
// not at all with the joint weight). Each channel takes sp from its own opening. Mono images and
// images with two or more than three channels give each channel a weight of its own. With
// Brightness only the rule works on I1.
//
// The rule has two lengths of its own, the floor of 8 pixels and the spread over 9 x 9, that do
// not follow the radius; on a reduced copy they would hold different things, so with the star
// protection the preview is computed on the whole image (ProcessDeclaration::previewed_full_with).
// With P = 0 every step of the rule is left out and the results are those without it, bit for
// bit.
//
// Special values: samples that are NaN or infinite (with Brightness only, and in the joint weight
// of the star protection: pixels with such a sample in any channel) take no part in the blur, the
// openings, the spreads of s, q and p (normalised convolution, plane_filters.h), get p = 0 and
// keep their values. Where f is 0 or below and sp above 0 (an opening below 0) the share is 1, as
// it is where sp is infinite; p is 0 where it lies beyond the float range. Nothing is clipped.
//
// Memory, besides the input and the result: the mask of usable samples (a byte per pixel) and,
// with special values, the sums of the weights (a plane); with deringing two planes more (s and
// G * s; with Brightness only one, as the result holds the others while it is computed). The
// star protection adds two planes (op, sp and then G * p in one, q and then p in the other; with
// Brightness only one), four with deringing, and with three channels and Each channel one more
// for the joint share. In tests on 60 megapixels RGB the peak above the input was 2.0 times the
// image with deringing, 1.5 times with Brightness only and deringing, and 1.15 times without
// deringing (the result and the working memory of the blur); with the star protection 2.4 times
// (3.1 with deringing), and 1.6 times (2.1) with Brightness only. Its work, two openings and a
// blur more per plane, is several times that of the sharpening alone at a small radius and
// about the same again as that of the deringing.
//
// Results do not depend on the number of threads.
//
// On a GPU device every setting gives the CPU's results bit for bit (tolerance 0), special
// values included: the kernels repeat the same operations in the same order in the prelude's
// 64-bit arithmetic, tile by tile. Without the rules (Deringing and Star protection at 0, Each
// channel, or Brightness only on other than three channels, which is the same computation)
// gaussian_smoothing.comp computes the blur and the step after it with a margin of the reach of
// the Gaussian. With a rule or Brightness only, unsharp_mask.comp runs the steps above as a
// program of passes (unsharp_mask_gpu.cpp), the openings, the share and the joint weight
// included, with a margin of the whole chain: ceil(4 radius) + 2 h + 2 for the deringing,
// ceil(4 radius) + 4 + 2 hp + 2 for the star protection. The fast variants for previews are
// gaussian_smoothing_fast.comp and unsharp_mask_fast.comp, which derive their bounds; where the
// bound of the latter passes the declared tolerance, the exact kernel computes the preview.

#include "multiscale/neighbour_noise.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/gaussian_smoothing.h"
#include "processes/unsharp_mask_gpu.h"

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

/// The smallest radius whose preview is computed on a reduced copy while the threshold is above
/// 0. The means of the blocks of a reduced copy carry less noise than the image, so the soft
/// threshold passes less of the difference there, whatever the radius on the copy: with noise
/// and a threshold of 0.01 the copy showed 0.70 to 0.89 of the sharpening for radii below this
/// at views from 1:2 to 1:8, and 0.86 or more from this radius on, where the difference is
/// large against the noise.
constexpr double least_reduced_radius_with_threshold = 5.0;

ProcessDeclaration unsharp_mask_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "unsharp_mask";
    declaration.label = "Unsharp Mask";
    declaration.summary =
        "Sharpens edges by adding the difference between the image and a blurred copy of it.";
    declaration.description =
        "The classic sharpening of the darkroom: a blurred copy of the image is subtracted from "
        "the image, which leaves its edges and fine detail, and that is added back, multiplied "
        "by Amount. Radius, the standard deviation of the blur in pixels, sets the size of the "
        "detail that is sharpened: about the radius and smaller.\n"
        "\n"
        "Use it on the stretched image, for a final touch of crispness; on a linear image it "
        "draws dark rings around stars at once. It sharpens noise as well as detail by "
        "default, so keep Amount moderate and the radius "
        "small. Threshold leaves differences smaller than it alone, which keeps fine noise from "
        "being sharpened; it is in the units of the image (0 to 1), so a few times the noise of "
        "the background is a good value.\n"
        "\n"
        "Sharpening draws dark rings around stars and other small bright objects. Deringing "
        "limits them: it prevents the part of the darkening that the bright object itself "
        "causes, so dark lanes and the edges of larger structures are still sharpened, unless "
        "they lie right beside such an object. It is off by default; 1 removes most of a ring, "
        "and the empty sky becomes very slightly brighter.\n"
        "\n"
        "Sharpening also brightens the cores of stars, and bright stars grow into white discs. "
        "Star protection keeps them nearly as they are: what is small and makes up most of the "
        "value of its pixels is not sharpened, while fainter detail beside and below it still "
        "is. It "
        "is off by default. It judges brightness against the surroundings, not shape, so bright "
        "compact nebula detail (bright knots and filaments on dark sky, small planetary nebulae) "
        "and the cores of galaxies are held like stars, and on a linear image with the "
        "background near black some of the noise and of the faintest detail is held as well. "
        "With it, previews are computed on the whole image.\n"
        "\n"
        "Colour images are sharpened channel by channel by default. Brightness only keeps the "
        "ratios of red, green and blue in bright pixels. Near black it adds the same amount to "
        "all three to avoid amplifying colour noise. The change is gradual, between two and "
        "six widths of the sky noise above black. At the borders the image is "
        "mirrored. Values are not clipped: edges can overshoot below black and above white. "
        "Pixels without a value (NaN) or with an infinite value keep their value and are left "
        "out of the blur. With a Threshold above 0 and a Radius below 5 pixels, previews are "
        "computed on the whole image: a reduced copy has less noise, so the threshold would let "
        "less of the sharpening through there than on the image.";
    declaration.keeps_size = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // A preview on a reduced copy (ReducedPreview): its radius scales with the pixels. The star
    // protection has two lengths of its own that do not (top of this file), so with it the
    // preview is computed on the whole image. So it is with a threshold above 0 and a radius
    // below least_reduced_radius_with_threshold. Brightness only measures the sky noise of the
    // copy it treats (top of this file) and scales.
    declaration.reduced_preview = ReducedPreview::scaled;
    declaration.previewed_full_with = [](const ParameterSet& parameters) {
        return parameters.real("star_protection") > 0.0 ||
               (parameters.real("threshold") > 0.0 &&
                parameters.real("radius") < least_reduced_radius_with_threshold);
    };
    // Bit-identical results; see gaussian_smoothing.comp and unsharp_mask.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // 32-bit floating point for previews; see gaussian_smoothing_fast.comp and
    // unsharp_mask_fast.comp. With Brightness only a sample whose sharpened brightness lies
    // within the bound of 0 can be scaled where the CPU shifts it, or the other way.
    declaration.fast_gpu =
        FastGpuImplementation{.tolerance = detail::fast_unsharp_mask_tolerance,
                              .outlier_fraction = detail::fast_unsharp_mask_outliers,
                              .outweighs_copying = true};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "radius",
            .label = "Radius",
            .help = "The standard deviation (sigma) of the blur, in pixels: details of about this "
                    "size and smaller are sharpened.",
            .kind = RealParameter{.default_value = 1.5,
                                  .minimum = 0.3,
                                  .maximum = 50.0,
                                  .step = 0.1,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = false,
            .scaling = PixelScaling::length,
            // A sampled Gaussian narrower than this hardly reaches the neighbouring pixels: on
            // block means the sharpening showed 0.29 of its effect at radius 1.5 and blocks of 4,
            // and 0.97 or more wherever the radius on the copy was at least this.
            // With a threshold above 0 the means, with less noise, pass less of it: 0.83 at
            // radius 1.5 and blocks of 2 with a threshold of the noise's width.
            .shortest_reduced = 0.75,
        },
        ParameterDeclaration{
            .identifier = "amount",
            .label = "Amount",
            .help = "How much of the difference to the blurred copy is added: 0.5 (the default) "
                    "is moderate, 1 doubles the fine detail.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.05,
                                  .maximum = 5.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "threshold",
            .label = "Threshold",
            .help = "Differences smaller than this, in the units of the image (0 to 1), are not "
                    "sharpened, and larger ones only by what exceeds it. 0 (the default) "
                    "sharpens everything, noise included.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 0.5,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 4},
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
            .identifier = "deringing",
            .label = "Deringing",
            .help = "How much of the dark ring around stars and other small bright objects is "
                    "prevented: the part of the darkening that the bright object itself causes. "
                    "1 prevents it, 0 (the default) lets it go. Dark lanes and the edges of "
                    "larger structures are sharpened either way, except right beside a bright "
                    "object.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "star_protection",
            .label = "Star protection",
            .help = "How much stars are kept as they are: bright compact objects that make up "
                    "most of their pixels' value are left unsharpened, so their cores do not "
                    "brighten or grow, while fainter detail is sharpened as before. 0 (the "
                    "default) sharpens stars as well; 1 holds them almost unchanged: in tests, the "
                    "peaks of stars that make up most of their pixels' value did not rise and no "
                    "pixel turned white, though at large radii a wide star on bright nebula can "
                    "still gain up to a tenth in flux or lose some of its core. Bright compact "
                    "nebula detail, such as bright knots and filaments on dark sky, and the cores "
                    "of galaxies are held like stars.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
    };
    return declaration;
}

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// The least half width of the square of the star protection's opening, in pixels.
constexpr std::size_t least_protection_half_width = 8;
/// The half width of the square over which the star protection spreads the share (9 x 9).
constexpr std::size_t share_spread = 4;
/// The share from which the star protection begins, and the span over which it grows to full.
constexpr double share_start = 0.3;
constexpr double share_span = 0.3;

/// The settings of a run; the GPU kernels take the same (unsharp_mask_gpu.h).
using Settings = detail::UnsharpRules;

/// The sharpened value of a sample with the value original and the difference difference to
/// the blurred copy, softly thresholded (top of this file).
double with_difference(double original, double difference, const Settings& settings) {
    const double excess = std::max(std::abs(difference) - settings.threshold, 0.0);
    const double added = settings.amount * (difference < 0.0 ? -excess : excess);
    return original + added;
}

/// The sharpened value of a sample with the value original and the blurred value blurred,
/// without the deringing (top of this file).
double sharpened(double original, double blurred, const Settings& settings) {
    return with_difference(original, original - blurred, settings);
}

/// sharpened with the star protection: the mask of the protected part, p - G * p (held and
/// held_spread), is taken out of the difference before the threshold.
double sharpened(double original, double blurred, float held, float held_spread,
                 const Settings& settings) {
    return with_difference(original,
                           (original - blurred) -
                               (static_cast<double>(held) - static_cast<double>(held_spread)),
                           settings);
}

/// The sharpened value value of a sample with the value original after the deringing rule, with
/// s (compact) and G * s (spread) at the sample.
double deringed(double original, double value, float compact, float spread,
                const Settings& settings) {
    if (!(value < original)) {
        return value;
    }
    // Below 0 (or NaN, from samples beyond the float range) it is +0, whatever the sign of a
    // zero, so that the sign of a zero in the opening never reaches the result.
    const double shortfall = settings.amount * static_cast<double>(spread) -
                             (1.0 + settings.amount) * static_cast<double>(compact);
    const double undershoot = shortfall > 0.0 ? shortfall : 0.0;
    return std::min(original, value + settings.deringing * undershoot);
}

/// The plane c that the openings start from (top of this file): the plane smoothed with the
/// first starlet kernel, into smoothed. The deringing and the star protection share it.
/// denominators is working memory for smooth_plane.
void smoothed_for_opening(std::span<const float> plane, detail::PlaneSize size,
                          std::span<const std::uint8_t> usable, std::span<float> smoothed,
                          std::vector<float>& denominators, const ExecutionContext& context) {
    detail::smooth_plane(plane, smoothed, size, detail::starlet_kernel(0), usable, denominators,
                         context);
}

/// The bright, compact part max(f - o, 0) of a plane f into compact (top of this file), which
/// holds the smoothed plane c (smoothed_for_opening) on entry: c opened with a square of half
/// width half_width and subtracted from the plane; 0 at unusable samples. The one step that
/// makes the bright, compact part, so that every rule that works on it (s of the deringing, sp
/// of the star protection) starts from the same computation.
void bright_compact_part(std::span<const float> plane, detail::PlaneSize size,
                         std::span<const std::uint8_t> usable, std::size_t half_width,
                         std::span<float> compact, const ExecutionContext& context) {
    detail::local_minimum(compact, size, half_width, usable, context.part(0.0, 0.45));
    detail::local_maximum(compact, size, half_width, usable, context.part(0.45, 0.9));
    detail::parallel_for(plane.size(), samples_per_block, context.part(0.9, 1.0),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 if (!usable.empty() && usable[i] == 0) {
                                     compact[i] = 0.0F;
                                     continue;
                                 }
                                 const double part = static_cast<double>(plane[i]) -
                                                     static_cast<double>(compact[i]);
                                 // +0 where not above 0, whatever the sign of a zero in the
                                 // opening.
                                 compact[i] = detail::float_result(part > 0.0 ? part : 0.0);
                             }
                         });
}

/// The share q = sp / max(f, sp) of the bright, compact part sp (compact) in the value of each
/// sample of the plane f, 0 where sp is 0 and at unusable samples, rounded to float and spread to
/// the largest share within the square of half width share_spread: qd (top of this file), into
/// share. share may be the same span as plane (the share then replaces the plane).
void spread_share(std::span<const float> plane, detail::PlaneSize size,
                  std::span<const std::uint8_t> usable, std::span<const float> compact,
                  std::span<float> share, const ExecutionContext& context) {
    detail::parallel_for(plane.size(), samples_per_block, context.part(0.0, 0.2),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t i = begin; i < end; ++i) {
                                 const auto part = static_cast<double>(compact[i]);
                                 if ((!usable.empty() && usable[i] == 0) || !(part > 0.0)) {
                                     share[i] = 0.0F;
                                     continue;
                                 }
                                 // Where f is 0 or below (an opening below 0) the share is 1,
                                 // and where sp is infinite (an opening beyond the float range)
                                 // as well.
                                 const double whole = std::max(static_cast<double>(plane[i]), part);
                                 const double ratio = part / whole;
                                 share[i] = detail::float_result(std::isnan(ratio) ? 1.0 : ratio);
                             }
                         });
    detail::local_maximum(share, size, share_spread, usable, context.part(0.2, 1.0));
}

/// The weight W of the star protection at a sample with the spread share qd: 0 up to a share of
/// share_start, 1 from share_start + share_span, linear between. 0 where the square of the spread
/// held no usable sample (qd is then -infinity).
double protection_weight(float spread_share) {
    const double ramp = (static_cast<double>(spread_share) - share_start) / share_span;
    return std::min(std::max(ramp, 0.0), 1.0);
}

/// The protected part p = (P W) sp into held, with sp from compact and W from the spread share
/// share (which may be the same span as held); 0 at unusable samples and where it is not finite.
void protected_part(std::span<const float> compact, std::span<const float> share,
                    std::span<const std::uint8_t> usable, const Settings& settings,
                    std::span<float> held, const ExecutionContext& context) {
    detail::parallel_for(
        held.size(), samples_per_block, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                if (!usable.empty() && usable[i] == 0) {
                    held[i] = 0.0F;
                    continue;
                }
                const double part = (settings.protection * protection_weight(share[i])) *
                                    static_cast<double>(compact[i]);
                // 0 where it is beyond the float range (sp infinite, from an opening beyond it),
                // so that no infinity spreads through G * p.
                const float rounded = detail::float_result(part);
                held[i] = std::isfinite(rounded) ? rounded : 0.0F;
            }
        });
}

/// The planes that the rules need for one plane f (top of this file); a span is empty while its
/// rule is off.
struct RulePlanes {
    /// s of the deringing.
    std::span<float> compact;
    /// G * s.
    std::span<float> spread;
    /// c for the star protection's opening, then sp, then G * p; empty where the two openings
    /// agree (deringing on and max(h, 8) = h) and sp is s.
    std::span<float> opened;
    /// p of the star protection; it holds the spread share first when the plane has its own.
    std::span<float> held;
    /// G * p: opened, or a plane of its own where opened is empty.
    std::span<float> held_spread;
};

/// Planes of count samples for the rules of the settings: spare, if not empty, for the first
/// (s with the deringing, else c of the star protection), the others from owned.
RulePlanes rule_planes_for(const Settings& settings, std::size_t count, std::span<float> spare,
                           std::vector<detail::PlaneBuffer>& owned) {
    owned.reserve(5);
    const auto next = [&]() -> std::span<float> {
        if (!spare.empty()) {
            const std::span<float> plane = spare;
            spare = {};
            return plane;
        }
        owned.emplace_back(count);
        return owned.back();
    };
    RulePlanes planes;
    const bool deringing = settings.deringing > 0.0;
    if (deringing) {
        planes.compact = next();
        planes.spread = next();
    }
    if (settings.protection > 0.0) {
        const bool shared = deringing && settings.protection_half_width == settings.half_width;
        if (!shared) {
            planes.opened = next();
        }
        planes.held = next();
        planes.held_spread = shared ? next() : planes.opened;
    }
    return planes;
}

/// What the rules need of the plane f, into planes (top of this file): s and G * s for the
/// deringing, p and G * p for the star protection. joint_share is the spread share of the
/// brightness for the joint weight of Each channel, or empty for the plane's own weight.
void compute_rule_planes(std::span<const float> plane, detail::PlaneSize size,
                         std::span<const std::uint8_t> usable,
                         const detail::SymmetricKernel& kernel, const Settings& settings,
                         std::span<const float> joint_share, const RulePlanes& planes,
                         std::vector<float>& denominators, const ExecutionContext& context) {
    const bool deringing = settings.deringing > 0.0;
    const bool protecting = settings.protection > 0.0;
    const bool shared = planes.opened.empty();
    // Shares of the progress, roughly by the work of each step.
    double total = 1.0 + (deringing ? 3.0 : 0.0);
    if (protecting) {
        total += (shared ? 0.0 : 1.0) + 0.3 + 2.0 + (joint_share.empty() ? 1.0 : 0.0);
    }
    double done = 0.0;
    const auto step = [&](double work) {
        const ExecutionContext part = context.part(done / total, (done + work) / total);
        done += work;
        return part;
    };
    // c, shared by both rules.
    smoothed_for_opening(plane, size, usable, deringing ? planes.compact : planes.opened,
                         denominators, step(1.0));
    if (deringing && protecting && !shared) {
        detail::copy_plane(planes.compact, planes.opened, context);
    }
    if (deringing) {
        bright_compact_part(plane, size, usable, settings.half_width, planes.compact, step(1.0));
    }
    if (protecting) {
        if (!shared) {
            bright_compact_part(plane, size, usable, settings.protection_half_width, planes.opened,
                                step(1.0));
        }
        const std::span<const float> compact = shared ? planes.compact : planes.opened;
        std::span<const float> share = joint_share;
        if (joint_share.empty()) {
            spread_share(plane, size, usable, compact, planes.held, step(1.0));
            share = planes.held;
        }
        protected_part(compact, share, usable, settings, planes.held, step(0.3));
        detail::smooth_plane(planes.held, planes.held_spread, size, kernel, usable, denominators,
                             step(2.0));
    }
    if (deringing) {
        detail::smooth_plane(planes.compact, planes.spread, size, kernel, usable, denominators,
                             step(2.0));
    }
}

class UnsharpMask final : public Process {
  public:
    UnsharpMask() : Process(unsharp_mask_declaration()) {}

  protected:
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const double radius = parameters.real("radius");
        const detail::SymmetricKernel kernel = detail::gaussian_kernel(radius);
        const Settings settings = settings_of(parameters);
        if (input.channels() == 3 && settings.brightness) {
            return brightness_only(input, kernel, settings, context);
        }
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const bool deringing = settings.deringing > 0.0;
        const bool protecting = settings.protection > 0.0;
        // Three channels share one weight of the star protection, from their brightness.
        const bool joint = protecting && input.channels() == 3;
        std::vector<float> denominators;
        std::vector<detail::PlaneBuffer> owned;
        const RulePlanes planes = rule_planes_for(settings, size.count(), {}, owned);
        detail::PlaneBuffer joint_share;
        const double weight_end = joint ? 0.15 : 0.0;
        if (joint) {
            joint_share.resize(size.count());
            joint_spread_share(input, size, settings, joint_share, planes.held, denominators,
                               context.part(0.0, weight_end));
        }
        const double share = (1.0 - weight_end) / static_cast<double>(input.channels());
        // Without the rules the blur takes 0.9 of each channel's progress, with deringing 0.4
        // and the compact part 0.5, with the star protection 0.25 and the rules 0.65.
        const double blur_share = protecting ? 0.25 : deringing ? 0.4 : 0.9;
        for (std::size_t c = 0; c < input.channels(); ++c) {
            const auto plane = input.plane(c);
            const auto target = output.plane(c);
            const std::vector<std::uint8_t> usable =
                detail::finite_mask(std::span<const std::span<const float>>(&plane, 1), context);
            const ExecutionContext part =
                context.part(weight_end + share * static_cast<double>(c),
                             weight_end + share * static_cast<double>(c + 1));
            // The blurred copy goes into the output plane first.
            detail::smooth_plane(plane, target, size, kernel, usable, denominators,
                                 part.part(0.0, blur_share));
            if (deringing || protecting) {
                compute_rule_planes(plane, size, usable, kernel, settings,
                                    joint ? std::span<const float>(joint_share)
                                          : std::span<const float>(),
                                    planes, denominators, part.part(blur_share, 0.9));
            }
            detail::parallel_for(
                plane.size(), samples_per_block, part.part(0.9, 1.0),
                [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        if (!usable.empty() && usable[i] == 0) {
                            target[i] = plane[i];
                            continue;
                        }
                        const auto original = static_cast<double>(plane[i]);
                        const auto blurred = static_cast<double>(target[i]);
                        const double value = protecting
                                                 ? sharpened(original, blurred, planes.held[i],
                                                             planes.held_spread[i], settings)
                                                 : sharpened(original, blurred, settings);
                        target[i] = detail::float_result(
                            deringing ? deringed(original, value, planes.compact[i],
                                                 planes.spread[i], settings)
                                      : value);
                    }
                });
        }
        return output;
    }

    // Without the rules each channel is the Gaussian's step (gaussian_smoothing.comp), as before;
    // with Deringing, Star protection or Brightness only on three channels the kernel of the
    // rules (unsharp_mask.comp). Brightness only on another number of channels is computed
    // channel by channel, bit for bit as Each channel (compute).
    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const detail::SymmetricKernel kernel = detail::gaussian_kernel(parameters.real("radius"));
        const Settings settings = settings_of(parameters);
        if (with_rules(settings, input.channels())) {
            return detail::unsharp_mask_on_gpu(input, kernel, settings, context);
        }
        return detail::gaussian_smoothing_on_gpu(
            input, kernel,
            detail::UnsharpSettings{.amount = settings.amount, .threshold = settings.threshold},
            context);
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        const detail::SymmetricKernel kernel = detail::gaussian_kernel(parameters.real("radius"));
        const Settings settings = settings_of(parameters);
        if (with_rules(settings, input.channels())) {
            return detail::fast_unsharp_mask_on_gpu(input, kernel, settings, context);
        }
        return detail::fast_gaussian_smoothing_on_gpu(
            input, kernel,
            detail::UnsharpSettings{.amount = settings.amount, .threshold = settings.threshold},
            context);
    }

  private:
    /// The settings of the parameters.
    static Settings settings_of(const ParameterSet& parameters) {
        const double radius = parameters.real("radius");
        const auto half_width = static_cast<std::size_t>(std::ceil(2.0 * radius));
        return Settings{
            .amount = parameters.real("amount"),
            .threshold = parameters.real("threshold"),
            .deringing = parameters.real("deringing"),
            .half_width = half_width,
            .protection = parameters.real("star_protection"),
            .protection_half_width = std::max(half_width, least_protection_half_width),
            .brightness = parameters.choice("colour") == "brightness",
        };
    }

    /// Whether the settings ask for more than the Gaussian's step on an image of that many
    /// channels: a rule, or Brightness only on three channels.
    static bool with_rules(const Settings& settings, std::size_t channels) {
        return settings.deringing > 0.0 || settings.protection > 0.0 ||
               (settings.brightness && channels == 3);
    }

    /// compute for Brightness only on three channels (top of this file).
    static Image brightness_only(const Image& input, const detail::SymmetricKernel& kernel,
                                 const Settings& settings, const ExecutionContext& context) {
        const detail::PlaneSize size{.width = input.width(), .height = input.height()};
        const std::size_t count = size.count();
        const bool deringing = settings.deringing > 0.0;
        const bool protecting = settings.protection > 0.0;
        const auto r = input.plane(0);
        const auto g = input.plane(1);
        const auto b = input.plane(2);
        const std::array<std::span<const float>, 3> planes{r, g, b};
        const std::vector<std::uint8_t> usable = detail::finite_mask(planes, context);
        Image output = Image::uninitialized(input.width(), input.height(), 3);
        output.metadata() = input.metadata();
        // While the result is computed, output plane 0 holds the brightness plane I1, plane 1
        // its blurred copy and plane 2 the first plane of the rules (s with deringing, else c of
        // the star protection); the other planes of the rules have their own memory.
        const auto o0 = output.plane(0);
        const auto o1 = output.plane(1);
        const auto o2 = output.plane(2);
        detail::parallel_for(count, samples_per_block, context.part(0.0, 0.05),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     o0[i] = detail::float_result(
                                         detail::to_opponent(r[i], g[i], b[i]).i1);
                                 }
                             });
        std::vector<float> denominators;
        const detail::BrightnessGuard guard(
            detail::brightness_noise(input, context.part(0.05, 0.08)));
        const double blur_end = protecting ? 0.25 : deringing ? 0.45 : 0.9;
        detail::smooth_plane(o0, o1, size, kernel, usable, denominators,
                             context.part(0.08, blur_end));
        std::vector<detail::PlaneBuffer> owned;
        const RulePlanes rules = rule_planes_for(settings, count, o2, owned);
        if (deringing || protecting) {
            compute_rule_planes(o0, size, usable, kernel, settings, {}, rules, denominators,
                                context.part(blur_end, 0.9));
        }
        detail::parallel_for(
            count, samples_per_block, context.part(0.9, 1.0),
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    if (!usable.empty() && usable[i] == 0) {
                        o0[i] = r[i];
                        o1[i] = g[i];
                        o2[i] = b[i];
                        continue;
                    }
                    const double i1 = detail::to_opponent(r[i], g[i], b[i]).i1;
                    const auto blurred = static_cast<double>(o1[i]);
                    // Every plane of the rules is read at i before o0 to o2 are written there.
                    double value = protecting ? sharpened(i1, blurred, rules.held[i],
                                                          rules.held_spread[i], settings)
                                              : sharpened(i1, blurred, settings);
                    if (deringing) {
                        value = deringed(i1, value, rules.compact[i], rules.spread[i], settings);
                    }
                    const detail::Rgb rgb =
                        detail::with_brightness(r[i], g[i], b[i], i1, value, guard);
                    o0[i] = detail::float_result(rgb.r);
                    o1[i] = detail::float_result(rgb.g);
                    o2[i] = detail::float_result(rgb.b);
                }
            });
        return output;
    }

    /// The spread share qd of the brightness I1 of the three planes of input, for the one weight
    /// of the star protection that the channels share in Each channel (top of this file), into
    /// share; working is a plane of working memory.
    static void joint_spread_share(const Image& input, detail::PlaneSize size,
                                   const Settings& settings, std::span<float> share,
                                   std::span<float> working, std::vector<float>& denominators,
                                   const ExecutionContext& context) {
        const auto r = input.plane(0);
        const auto g = input.plane(1);
        const auto b = input.plane(2);
        const std::array<std::span<const float>, 3> planes{r, g, b};
        const std::vector<std::uint8_t> usable = detail::finite_mask(planes, context);
        detail::parallel_for(share.size(), samples_per_block, context.part(0.0, 0.05),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     share[i] = detail::float_result(
                                         detail::to_opponent(r[i], g[i], b[i]).i1);
                                 }
                             });
        smoothed_for_opening(share, size, usable, working, denominators, context.part(0.05, 0.3));
        bright_compact_part(share, size, usable, settings.protection_half_width, working,
                            context.part(0.3, 0.75));
        spread_share(share, size, usable, working, share, context.part(0.75, 1.0));
    }
};

} // namespace

std::unique_ptr<Process> make_unsharp_mask() { return std::make_unique<UnsharpMask>(); }

} // namespace starbench::processes
