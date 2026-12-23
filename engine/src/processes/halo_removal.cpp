// SPDX-License-Identifier: GPL-3.0-or-later

// halo_removal: measures the round halos of one or several bright stars (at most halo_most_stars)
// in a linear image from robust statistics in rings about each, and subtracts a model of them, so
// that the structure beneath and the stars' cores stay.
//
// The steps for one star, all on the CPU with the engine's threads (the work is a few passes over
// the pixels within 1.25 times the reach and the measurement of one profile; a GPU path would not
// shorten it noticeably). The position must be given (it is not set by default) and lie inside the
// image; the process refuses otherwise.
//
//  1. The star. The brightest pixel within 16 pixels of the given position that a neighbour
//     supports (each pixel counts with the lower of its own value and its brightest
//     neighbour's, so that a hot pixel never wins over a star's top), against the median and
//     noise of an annulus about it; a star stands there when its peak is at least 5 noise
//     widths above that. Its top is flat (clipped) by the rule of starbench/star_measurement.h
//     (5 pixels within 2 % of its height of the peak, more for a broad star by
//     detail::flat_top_pixels, and a height of 50 noise widths). The thresholds are those of
//     Star Measurement; what they are applied to differs: the noise here is that of the annulus
//     about the star, not of the whole image as the star detection measures it, and the pixels
//     near the top are those connected to the peak, not those of the detected region within a
//     window about it. A star near its limits can therefore count as clipped in one and not in
//     the other. For a clipped star the centre is that of the plateau and its radius the radius
//     at which fewer than half of a ring's pixels with a value lie on it. The centre is refined
//     to a fraction of a pixel as the point of best point symmetry of the brightness (the mean
//     absolute difference of opposite pixels, on a grid of 1/4 then 1/32 pixel). The core, left
//     as it is: 5/3 times the plateau's radius for a clipped star, 2 widths at half height for
//     another, at least 4 pixels. The model rises from 0 at the core to its full value at 1.5
//     times it, where the rings begin.
//  2. The reach (Reach 0). Rings of the brightness out to the farthest corner (every pixel
//     within 512 pixels, one in k * k beyond, k = radius / 256 rounded down), their half-sample
//     mode fitted with the power law of step 6; the reach is the first radius, at least 3 inner
//     radii and 16 pixels, where the fitted halo falls by less than 0.05 noise widths over a
//     doubling of the radius, at most the farthest corner over 1.25 (the background ring must fit).
//  3. The masks: pixels without a value in any channel; compact sources (the star detection of
//     starbench, stars/star_detection.h, on the box about the reach; each source's region and a
//     disc that grows with its area and with the logarithm of its peak); clipped pixels (in each
//     channel with a range, the samples at most 2 % of its range in the box below its top where
//     at least 5 lie there, grown by 2 pixels; the clipped samples themselves are never
//     changed); and spokes: angle bins (720) whose median, after the running median across 9
//     bins is taken out, lies more than 6 widths of their scatter above it, widened by 2 bins.
//     The findings give them for an overlay: the sources as discs, the spokes as angles, the
//     clipped pixels and every pixel the masks left out as runs along the rows.
//  4. With Free halo centre: the centre within Centre bound of the star that makes the rings
//     roundest (the least scatter of the medians of 16 sectors per ring), on a grid that narrows
//     from a sixth of the bound to 1/8 pixel. It warns when the centre ends at the bound. The
//     trials run on the engine's threads, as many at once as 256 MB of working memory allows.
//  5. The background beyond the reach, per channel: a plane fitted with Tukey's biweight to the
//     measured pixels from the reach to 1.25 times it, its noise (from the difference to the
//     3 x 3 mean, 1.4826 / sqrt(8/9) times its MAD), its width (noise and structure, 1.4826
//     times the MAD of the residuals) and its lower envelope (the 10 % quantile of the residuals
//     plus 1.2816 noise widths).
//     Every measurement takes every pixel within 512 pixels of its centre and one in k * k
//     beyond, k the radius over 256 rounded down, chosen by a hash of the position (no grid that a
//     periodic pattern of the image could fall on), so that a ring keeps a few thousand pixels
//     however far out it lies and the statistics need little memory for any reach.
//  5b. With Reflection disc (off by default): the round, flat-topped image of the pupil that a
//     reflection off a filter or the sensor's window casts about a bright star, often with the
//     dark hole of a central obstruction. Its model is the disc's shape
//     P(q) = (1 - tanh((q - outer) / w)) / 2, less the same with the inner radius where there is a
//     hole, q the distance from its centre, w the edge's softness, times an amplitude per channel;
//     the geometry is shared by the channels. The disc is sought within Disc bound of its given
//     position (Disc x and Disc y), or of the halo's centre: on the pixels to the reach (thinned
//     by a hash of the position, at most 150 000), each channel less its background plane over
//     the noise of its ring, summed over the channels, less a preliminary power law fitted to the
//     half-sample modes of the rings; per trial centre (a grid of an eighth of the bound, then a
//     quarter of that about the best) the medians of rings of one pixel, a step filter
//     1.5 (I1 - O1) - 0.5 (I2 - O2) over windows of 3 and 6 rings, each step over its error and
//     judged against those about it; the centre and radius whose step stands out most. Then the
//     wing and the disc are fitted jointly on the measured pixels about the disc (at most 30 000):
//     A W(r) + D P(q) + k per channel, the amplitudes and constants solved for each geometry
//     (variable projection), the geometry (centre, radii, softness, r0, alpha) by
//     Levenberg-Marquardt with a soft L1 loss. A hole is tried where an edge stepping down inside
//     stands out in what the fit leaves and lowers the loss. The edge must stand out all round:
//     in 8 sectors the median just inside it less that just outside, over its error; the lower
//     quartile of these, shrunk where the heights differ by more than half, must reach 5 for the
//     sum of the channels, and a channel's amplitude counts where its own reaches 3 and it is
//     positive. A centre at its bound or an outer radius at the largest the reach allows is a
//     guess. Where no channel counts, nothing is subtracted for the disc, and the process says
//     so. The
//     rings of step 6 are measured on the frame with the disc's model taken out; the disc's model
//     has a cap of its own (step 7) and is added to the halo's model before step 8.
//  6. Rings from 1.5 times the core to the reach, 1 pixel wide out to 50 pixels and 2 % of their
//     radius beyond; per ring and channel, after the background plane and the trend of the profile
//     across the ring (interpolated between the ring medians) are taken out: the median, the
//     half-sample mode (Bickel and Fruehwirth 2006), the 10 % quantile, the scatter (1.4826
//     times the MAD) and the noise. The smooth fit is the power-law aureole
//     A (1 + (r / r0)^2)^(-alpha / 2) + b (Racine 1996; Moffat 1969 for the form) fitted to the
//     modes with a soft L1 loss, weighted by the inverse scatter of each ring, from 3 starting
//     radii; the profile is fitted to the modes because the structure beneath lifts the median
//     but hardly the mode of a ring. The model is free near the star and smooth beyond: per
//     ring, the median where it stands at least 5 times its ring's scatter above the
//     background, the fit where it stands below 2 times it (the ratio as the median over 5
//     rings), a smooth step between, and the share of the free statistic never grows outward.
//     The fit is taken as it stands less its value at the reach, so that the model meets the
//     background there.
//     With Shared channels the shape is that of the sum of the channels, and each channel's
//     amplitude the weighted median of the ratios of its ring medians to the shape, weighted by
//     the pixels and the squared shape over the squared scatter.
//  7. The cap per ring (Cap per ring, on by default): the model stays at or below the ring's lower
//     envelope (the 10 % quantile plus 1.2816 noise widths, the mean of Gaussian noise from its
//     10 % quantile) less that of the background, at the ring's radius and at every pixel of the
//     ring (between the radii of two rings as well; across the ring the cap moves with the
//     trend of the profile that the ring's quantile was measured without, the ring medians of the
//     first pass, and never below 0), so that it takes no more than the darkest part of the ring
//     rises above the darkest part of the sky. The model is never below 0: it never adds light.
//     Measured on the study's synthetic scenes, the cap of a plain quantile without the noise term
//     under-subtracts by about one noise width; with it, the cap lowers the model only where
//     structure is darker than the sky beyond. The disc's model has the same cap in rings of one
//     pixel about the disc's centre: there the halo's model and the disc's together stay at or
//     below the ring's lower envelope less that of the background, the disc's part lowered first.
//  8. The correction: the model of the pixel's distance, interpolated between the rings, with the
//     disc's model where one was found, times the core's ramp, the taper (a smooth step over the
//     outer 15 % of the reach) and Strength,
//     subtracted from each channel; clipped samples stay. With Pixel clamp the model at a pixel
//     stays at or below the pixel itself and the 5 x 5 median about it, each less the background
//     plane, so that no pixel is taken below the plane; it reports the share of pixels lowered.
//     It warns when the share of the pixels between the core's ramp and the reach that end more
//     than 2 widths below the plane exceeds the share beyond the reach by 8 %: the width of the
//     background (noise and structure), within the reach the noise of the pixel's ring where that
//     is larger, as the photon noise of a bright halo makes it.
//
// Several stars (More stars): steps 1 to 7 run for each star on the frame less the latest models
// of the others, the brightest first, in at most halo_most_passes passes, until the models hardly
// change; step 8 then subtracts the models of all stars, each with its own core and taper.
// Positions that find the same star are measured once. With Wing shape: Shared, one r0 and alpha
// (per channel with Independent channels) are fitted to the rings of all stars together and each
// star's amplitude to its inner rings; a star that this shape fits clearly worse than its own keeps
// its own.
//
// The process is deterministic for every number of threads: the masks, the rings and their
// statistics are gathered in a fixed order, the parallel passes write disjoint rows, the trial
// centres of the disc's search are scored independently, and its fit runs on one thread.
//
// The method follows the proposal of a study made for Starbench on synthetic and real frames
// (synthetic scenes of a power-law halo over nebulae and a plane, neighbour stars, spikes and a
// clipped core); its measured errors per zone are given in docs/developer/recorded-figures.md.
//
// Sources:
// - R. Infante-Sainz, I. Trujillo, J. Roman 2020, MNRAS 491, 5317, "The Sloan Digital Sky Survey
//   extended point spread functions" (arXiv:1911.01430): a star's extended profile measured in
//   rings with other sources masked, scaled to the star and subtracted.
// - D. R. Bickel, R. Fruehwirth 2006, Computational Statistics & Data Analysis 50, 3500, "On a
//   fast, robust estimator of the mode" (arXiv:math/0505419): the half-sample mode.
// - R. Racine 1996, PASP 108, 699, "The telescope point spread function" (DOI
//   10.1086/133788): the power-law aureole of a star's profile.
// - A. F. J. Moffat 1969, Astronomy and Astrophysics 3, 455: the form (1 + (r / r0)^2)^-beta.
// - I. R. King 1971, PASP 83, 199, "The profile of a star image" (DOI 10.1086/129100): the
//   profile follows a power law far from the core.
// - C. T. Slater, P. Harding, J. C. Mihos 2009, PASP 121, 1267 (arXiv:0909.3320), "Removing
//   Internal Reflections from Deep Imaging Datasets": a halo model scaled to each star and
//   subtracted, and that reflections off the axis lie off the star.
// - G. H. Golub, V. Pereyra 1973, SIAM Journal on Numerical Analysis 10, 413, "The
//   differentiation of pseudo-inverses and nonlinear least squares problems whose variables
//   separate" (DOI 10.1137/0710036): variable projection, used for the joint fit of the disc.
// - L. Kaufman 1975, BIT 15, 49, "A variable projection method for solving separable nonlinear
//   least squares problems" (DOI 10.1007/BF01932995): the Jacobian of the joint fit.
// - J. W. Tukey's biweight, as in F. Mosteller, J. W. Tukey 1977, "Data Analysis and Regression":
//   the background plane.

#include "document/blending.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "stars/linear_solve.h"
#include "stars/star_detection.h"
#include "stars/star_fit.h"
#include "text/number_text.h"

#include <starbench/halo_findings.h>
#include <starbench/halo_stars.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration halo_removal_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(halo_removal_identifier);
    declaration.label = "Halo Removal";
    declaration.summary = "Removes the round halos of light around bright stars from a linear "
                          "image, keeping the structure beneath them and the stars' cores.";
    declaration.description =
        "A bright star scatters its light far beyond its core: in the atmosphere, in the optics "
        "and on the sensor, a faint glow that fades with the distance from the star and covers "
        "the nebula or galaxy around it. This process measures that glow in rings around the "
        "star and subtracts it, so that the structure beneath keeps its brightness and the core "
        "of the star stays as it is.\n"
        "\n"
        "Use it on the linear image, after Gradient Removal and before stretching: on linear data "
        "the halo adds to the light beneath it, so subtracting it gives that light back. On a "
        "stretched image the process warns, and the structure beneath keeps less of its "
        "contrast. Give the star's position in image pixels (Star x and Star y, from the top "
        "left corner; the process asks for it until it is given); the process finds the star's "
        "centre near it to a fraction of a pixel, also for a star whose top is clipped.\n"
        "\n"
        "How it works: neighbouring stars, the spikes and bleeding columns of the bright star, "
        "clipped pixels and pixels without a value are left out of the measurement. In rings "
        "that widen with the distance, the typical brightness of each ring and its noise are "
        "measured; a flat or tilted background is fitted beyond the reach. Near the star, where "
        "the halo is much brighter than the structure, the model follows the rings freely, so "
        "that a ring of light around the star goes with the halo; farther out it is a smooth "
        "curve that falls with the distance, so that the nebula's own variations stay. The "
        "model goes smoothly to nothing at the reach, and it rises from nothing just outside the "
        "core, which it leaves untouched. With several stars, the halo of another star is taken "
        "off the core as well.\n"
        "\n"
        "Reach is how far the halo goes: 0 (the default) finds it from the profile, where the "
        "halo has faded well below the noise. Channels: Shared measures one shape from all "
        "channels and scales it for each, which is steadier; Independent measures each channel "
        "on its own, for a halo whose shape changes with the colour, as a lens can give. "
        "Strength scales what is subtracted. Result: Halo model shows what would be subtracted "
        "instead of the corrected image.\n"
        "\n"
        "Safety: with Cap per ring (on by default) the model never rises above what the darkest "
        "pixels of a ring allow, so that dark lanes are not dug deeper. Pixel clamp also keeps "
        "each pixel at or above its surrounding background; it is off by default, since it "
        "leaves an imprint of the noise and the structure, and the process says how many pixels "
        "it lowered. After the step the process warns when many pixels end below the "
        "background, when the reach crosses the edge of the frame, and when no star stands at "
        "the position (the halo is then measured about the position as given).\n"
        "\n"
        "Several stars: More stars lists further stars, as x, y in pixels separated by "
        "semicolons; all are removed in one step. Each star is measured with the models of the "
        "others taken out, the brightest first, and the measurement repeats until the models "
        "no longer change, so that halos that overlap are not taken twice. Wing shape: Each "
        "star measures every star's wing on its own; Shared measures one wing shape from all "
        "the stars together and gives each star its own brightness from its inner rings, which "
        "is steadier where the structure beneath confuses a single star's rings; far from the "
        "stars both are alike. A star whose halo differs from the others', or whose rings are too "
        "few, keeps its own shape, and the process says so. A reach given applies to every star; "
        "Disc x and Disc y to the first.\n"
        "\n"
        "Reflection disc (off by default): a reflection in the optics can throw an evenly lit "
        "disc with a sharp edge about a bright star, often with a dark hole in its middle and "
        "often coloured, on the star or beside it; a round halo cannot take it away. With the "
        "option the process looks for the disc's edge within Disc bound of Disc x and Disc y "
        "(of the star where they are not set), fits the disc together with the halo, with one "
        "centre, radii and softness of the edge for all channels and a brightness for each, and "
        "subtracts it under the same cap. Where no edge stands out, or the disc's brightness "
        "lies within the noise, nothing of it is subtracted, and the process says so. On bright "
        "nebula a disc is hard to tell from the structure: give its centre near where it lies, "
        "and compare Result: Halo model with the image.\n"
        "\n"
        "What it cannot do: tell the halo from structure that is just as round around the star; "
        "remove spikes, rays or a halo that is not round; tell a reflection disc from bright "
        "structure beneath it; or restore a clipped core. Pixels without a value stay without a "
        "value.";
    declaration.keeps_size = true;
    // The star's position has no default.
    declaration.defaults_incomplete = true;
    // Previewed at full size (ReducedPreview): a reduced copy would move the star's position, in
    // pixels of the image, and change the core, the masks and the rings.
    declaration.reduced_preview = ReducedPreview::full;
    // A smooth correction: the light that remains still grows with the light that came in.
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;

    const ParameterCondition when_free{.parameter = "free_centre"};
    const ParameterCondition when_disc{.parameter = "disc"};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "x",
            .label = "Star x",
            .help = "The star's position across the image, in pixels from the left edge; -1 "
                    "(the default) is not set, and the process asks for it. The process finds "
                    "the centre near it (within 16 pixels).",
            .kind = RealParameter{.default_value = -1.0,
                                  .minimum = -1.0,
                                  .maximum = 1.0e6,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = false,
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "y",
            .label = "Star y",
            .help = "The star's position down the image, in pixels from the top edge; -1 (the "
                    "default) is not set.",
            .kind = RealParameter{.default_value = -1.0,
                                  .minimum = -1.0,
                                  .maximum = 1.0e6,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = false,
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "more_stars",
            .label = "More stars",
            .help = "The positions of further stars whose halos are removed in the same step, "
                    "each as x, y in pixels, separated by semicolons (\"812.4, 300; 1520, "
                    "988.5\"); empty (the default) for the one star of Star x and Star y. Each "
                    "star is measured with the models of the others taken out, so that halos "
                    "that overlap are not taken twice. At most " +
                    std::to_string(halo_most_stars - 1) + " positions.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1000,
                                  .examples = {"812.4, 300; 1520, 988.5"}},
            .advanced = false,
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "star_shape",
            .label = "Wing shape",
            .help = "Each star (the default): the wing of every star measured on its own. "
                    "Shared: one wing shape measured from all the stars together, each star with "
                    "its own brightness from its inner rings, which is steadier where structure "
                    "beneath confuses the rings of a single star; far from the stars both are "
                    "alike; a star whose halo differs, or whose rings are too few, keeps its own. "
                    "Only with More stars.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "each",
                                         .label = "Each star",
                                         .help = "The wing of every star measured on its own."},
                            ChoiceOption{.identifier = "shared",
                                         .label = "Shared",
                                         .help = "One wing shape from all the stars, with a "
                                                 "brightness for each star."},
                        },
                    .default_value = "each"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "reach",
            .label = "Reach",
            .help = "How far from the star the halo is removed, in pixels. 0 (the default) finds "
                    "it from the profile, where the halo has faded well below the noise. A "
                    "smaller reach leaves the faint outer halo; a larger one measures the "
                    "background farther out.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 20000.0,
                                  .step = 10.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 0},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "channels",
            .label = "Channels",
            .help = "Shared (the default): one halo shape from all channels, scaled for each. "
                    "Independent: each channel measured on its own, for a halo whose shape "
                    "changes with the colour.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "shared",
                                         .label = "Shared",
                                         .help = "One shape measured from all channels together, "
                                                 "with a brightness for each channel."},
                            ChoiceOption{.identifier = "independent",
                                         .label = "Independent",
                                         .help = "Each channel measured and modelled on its "
                                                 "own."},
                        },
                    .default_value = "shared"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "strength",
            .label = "Strength",
            .help = "How much of the measured halo is subtracted, from 0 (nothing) to 1 (all, "
                    "the default).",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "result",
            .label = "Result",
            .help = "Corrected image (the default), or the halo model: what is subtracted, in "
                    "place of the image.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "corrected",
                                         .label = "Corrected image",
                                         .help = "The image with the halo subtracted."},
                            ChoiceOption{.identifier = "model",
                                         .label = "Halo model",
                                         .help = "The modelled halo of every channel, in place "
                                                 "of the image: what is subtracted, 0 beyond the "
                                                 "reach."},
                        },
                    .default_value = "corrected"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "free_centre",
            .label = "Free halo centre",
            .help = "Off (the default): the halo is centred on the star. On: its centre is "
                    "searched within Centre bound of the star, for a halo that optics tilted or "
                    "placed off the axis have shifted aside, which leaves a dark crescent on one "
                    "side otherwise.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "centre_bound",
            .label = "Centre bound",
            .help = "How far from the star the halo centre may lie, in pixels. Only with Free "
                    "halo centre.",
            .kind = RealParameter{.default_value = 12.0,
                                  .minimum = 1.0,
                                  .maximum = 64.0,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 0},
            .advanced = true,
            .used_when = when_free,
        },
        ParameterDeclaration{
            .identifier = "ring_cap",
            .label = "Cap per ring",
            .help = "On (the default): in each ring the model never rises above the darkest "
                    "pixels of the ring, with their noise, so that the halo is never taken "
                    "deeper than the ring allows. Off only to see what the model alone gives.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "pixel_clamp",
            .label = "Pixel clamp",
            .help = "On: also keeps each pixel at or above its surrounding background (a 5 x 5 "
                    "median), so that nothing ends darker than the sky. Off by default: it "
                    "leaves an imprint of the noise and of the structure. The process says how "
                    "many pixels it lowered.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "disc",
            .label = "Reflection disc",
            .help = "On: also finds and subtracts the reflection disc of the star, an evenly lit "
                    "disc with a sharp edge, often with a dark hole in its middle and often "
                    "coloured, that a reflection in the optics throws about it, on the star or "
                    "beside it. Off (the default): the round halo alone. Where no disc stands "
                    "out, none is subtracted, and the process says so.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
            .group = "Reflection Disc",
        },
        ParameterDeclaration{
            .identifier = "disc_x",
            .label = "Disc x",
            .help = "Near where the disc's centre lies across the image, in pixels from the left "
                    "edge; -1 (the default) looks for it about the star. Only with Reflection "
                    "disc.",
            .kind = RealParameter{.default_value = -1.0,
                                  .minimum = -1.0,
                                  .maximum = 1.0e6,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = true,
            .used_when = when_disc,
            .group = "Reflection Disc",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "disc_y",
            .label = "Disc y",
            .help = "Near where the disc's centre lies down the image, in pixels from the top "
                    "edge; -1 (the default) looks for it about the star. Only with Reflection "
                    "disc.",
            .kind = RealParameter{.default_value = -1.0,
                                  .minimum = -1.0,
                                  .maximum = 1.0e6,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 1},
            .advanced = true,
            .used_when = when_disc,
            .group = "Reflection Disc",
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "disc_bound",
            .label = "Disc bound",
            .help = "How far from Disc x and Disc y (or from the star) the disc's centre may lie, "
                    "in pixels. Only with Reflection disc.",
            .kind = RealParameter{.default_value = 32.0,
                                  .minimum = 1.0,
                                  .maximum = 256.0,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 0},
            .advanced = true,
            .used_when = when_disc,
            .group = "Reflection Disc",
        },
    };
    return declaration;
}

// --- Constants of the method (see the top of this file) ---------------------------------------

/// How far from the given position the star is looked for, in pixels.
constexpr double search_radius = halo_search_radius;
/// A star stands at least this many noise widths above its surroundings.
constexpr double star_noise_widths = 5.0;
/// A star's top is flat (clipped) when at least plateau_pixels pixels, and for a broad star at
/// least detail::flat_top_pixels, lie within plateau_share of its height of its peak, and it
/// stands at least saturated_snr noise widths high: the rule of measure_stars
/// (stars/star_measurement.cpp), as star_photometry.cpp keeps it too.
constexpr double plateau_share = 0.02;
constexpr std::size_t plateau_pixels = 5;
constexpr double saturated_snr = 50.0;
/// The core about the star's centre, left as it is: at least this many pixels, otherwise this
/// many times the radius of the flat top of a clipped star, or times the width at half height of
/// another.
constexpr double least_core = 4.0;
constexpr double core_per_plateau = 5.0 / 3.0;
constexpr double core_per_width = 2.0;
/// The rings are measured from this many times the core on; the model rises from 0 at the core
/// to its full value there.
constexpr double core_ramp = 1.5;
/// The taper: the model goes to 0 over the outer share of the reach.
constexpr double taper_share = 0.15;
/// The background plane is fitted from the reach to this many times it.
constexpr double background_ring = 1.25;
/// The rings widen with the radius: each is this share of its inner radius wide, at least one
/// pixel.
constexpr double ring_growth = 0.02;
/// The fewest pixels of a ring for its statistics, and for its quantile (the cap).
constexpr std::size_t least_ring_pixels = 8;
constexpr std::size_t least_cap_pixels = 20;
/// The quantile of the lower envelope of a ring and the noise widths added back to it: the 10 %
/// quantile of Gaussian noise lies 1.2816 widths below its mean.
constexpr double cap_quantile = 0.1;
constexpr double cap_noise_widths = 1.2816;
/// The free ring statistic is used where the ring median stands at least blend_high times the
/// scatter of the ring above the background (as the median over 5 rings), the fit where it
/// stands below blend_low times it.
constexpr double blend_low = 2.0;
constexpr double blend_high = 5.0;
/// The automatic reach: where the fitted halo falls by less than reach_noise_share noise widths
/// over the next doubling of the radius; at least least_reach pixels and reach_per_core cores.
constexpr double reach_noise_share = 0.05;
constexpr double least_reach = 16.0;
constexpr double reach_per_core = 3.0;
/// The measurements (the automatic reach, the spokes, the free halo centre, the background and
/// the rings) take one pixel in k * k, k the radius over this one, rounded down and at
/// least 1 (sampled), so every pixel within 512 pixels of their centre and one in 4 from there: a
/// ring 2 % of its radius wide then keeps about 8000 pixels however far out it lies.
constexpr double full_radius = 256.0;
/// The working memory of the trials of the free halo centre that run at once, in bytes, as
/// estimated from the pixels each trial sorts into its sectors: fewer run at once where more
/// would take more. Each trial's buckets and their spare capacity come on top.
constexpr std::size_t trial_memory = std::size_t{256} << 20U;
/// The most entries of each list of the masks for an overlay (neighbours, clipped runs, masked
/// runs) that the findings keep, so that they stay small for a mask in many pieces (a clipped
/// pattern of columns, say: 24 bytes a run); HaloRemovalFindings::overlay_complete says whether
/// all were kept. The measurement leaves out every masked pixel either way.
constexpr std::size_t overlay_entries = 100000;
/// Spokes: angle bins, the running median across them, the level in widths of their scatter and
/// the bins added on each side of a spoke.
constexpr std::size_t angle_bins = 720;
constexpr std::size_t angle_window = 9;
constexpr double spoke_level = 6.0;
constexpr std::size_t spoke_widening = 2;
/// The free halo centre: sectors per ring and the steps of the search.
constexpr std::size_t sectors = 16;
/// A share of pixels more than below_noise_widths below the background.
constexpr double below_noise_widths = 2.0;
/// Rows per block of the loops over rows.
constexpr std::size_t rows_per_block = 8;
/// The noise of one pixel from its difference to the mean of its 3 x 3 neighbourhood: for white
/// noise that difference has 8/9 of the variance of a pixel; 1.4826 times the MAD is the width.
const double fine_noise_factor = 1.4826 / std::sqrt(8.0 / 9.0);

// --- Helpers -----------------------------------------------------------------------------------

/// "the image" for one channel, "the red channel" and so on for RGB, otherwise "channel <n>".
std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return "the image";
    }
    if (channels == 3) {
        constexpr const char* colours[] = {"red", "green", "blue"};
        return std::string("the ") + colours[channel] + " channel";
    }
    return "channel " + std::to_string(channel + 1);
}

/// A number with the given decimals, in the C locale.
std::string fixed(double value, int decimals) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(decimals) << value;
    return text.str();
}

/// A number with two significant digits, in the C locale.
std::string figure(double value) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(2) << value;
    return text.str();
}

void check_cancel(const ExecutionContext& context) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
}

/// 3u^2 - 2u^3 for u clamped to 0..1.
double smoothstep(double u) {
    const double t = std::clamp(u, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/// The median of values (reordered); NaN for none. The mean of the two middle values for an even
/// count.
double median_of(std::vector<double>& values) {
    const std::size_t n = values.size();
    if (n == 0) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (n % 2 == 1) {
        return upper;
    }
    return 0.5 * (*std::max_element(values.begin(), middle) + upper);
}

/// The quantile q of sorted values, linearly interpolated between order statistics (the value at
/// position q (n - 1)).
double sorted_quantile(const std::vector<double>& sorted, double q) {
    const double position = q * static_cast<double>(sorted.size() - 1);
    const auto lower = static_cast<std::size_t>(std::floor(position));
    const std::size_t upper = std::min(lower + 1, sorted.size() - 1);
    const double fraction = position - static_cast<double>(lower);
    return sorted[lower] + fraction * (sorted[upper] - sorted[lower]);
}

/// The share of the values below the limit.
double share_below(const std::vector<double>& values, double limit) {
    if (values.empty()) {
        return 0.0;
    }
    const auto count =
        std::count_if(values.begin(), values.end(), [limit](double v) { return v < limit; });
    return static_cast<double>(count) / static_cast<double>(values.size());
}

/// The half-sample mode of sorted values (D. R. Bickel and R. Fruehwirth 2006): the shortest
/// interval that holds half of them, repeatedly, down to three values or fewer.
double half_sample_mode(const std::vector<double>& sorted) {
    std::size_t low = 0;
    std::size_t n = sorted.size();
    while (n > 3) {
        const std::size_t half = (n + 1) / 2;
        std::size_t best = low;
        double width = std::numeric_limits<double>::infinity();
        for (std::size_t i = low; i + half <= low + n; ++i) {
            const double w = sorted[i + half - 1] - sorted[i];
            if (w < width) {
                width = w;
                best = i;
            }
        }
        low = best;
        n = half;
    }
    if (n == 3) {
        const double a = sorted[low + 1] - sorted[low];
        const double b = sorted[low + 2] - sorted[low + 1];
        if (a < b) {
            return 0.5 * (sorted[low] + sorted[low + 1]);
        }
        if (b < a) {
            return 0.5 * (sorted[low + 1] + sorted[low + 2]);
        }
        return sorted[low + 1];
    }
    if (n == 2) {
        return 0.5 * (sorted[low] + sorted[low + 1]);
    }
    return sorted[low];
}

/// The reflection disc (step 5b): the shape 0.5 (1 - tanh((q - outer) / softness)) less, with a
/// hole, 0.5 (1 - tanh((q - inner) / softness)), q the distance from its centre, times an
/// amplitude per channel.
struct Disc {
    double x = 0.0;
    double y = 0.0;
    double outer = 0.0;
    /// 0 for no hole.
    double inner = 0.0;
    double softness = 1.0;
    std::vector<double> amplitude;

    [[nodiscard]] double shape(double q) const {
        double p = 0.5 * (1.0 - std::tanh((q - outer) / softness));
        if (inner > 0.0) {
            p -= 0.5 * (1.0 - std::tanh((q - inner) / softness));
        }
        return p;
    }
    /// The distance beyond which the shape is below 1e-7 of its amplitude.
    [[nodiscard]] double extent() const { return outer + 8.5 * softness; }
};

/// The shape of a disc at the centre of each pixel of an image of a given width: tabulated every
/// 1/16 pixel out to its extent and interpolated between; 0 without a disc.
class DiscTable {
  public:
    void set(const Disc& disc, std::size_t width) {
        disc_ = disc;
        width_ = width;
        constexpr double per_pixel = 16.0;
        table_.resize(static_cast<std::size_t>(std::ceil(disc.extent() * per_pixel)) + 2);
        for (std::size_t k = 0; k < table_.size(); ++k) {
            table_[k] = disc.shape(static_cast<double>(k) / per_pixel);
        }
    }

    [[nodiscard]] bool empty() const noexcept { return table_.empty(); }
    [[nodiscard]] const Disc& disc() const noexcept { return disc_; }

    /// The shape at the centre of pixel i (0 without a disc).
    [[nodiscard]] double shape(std::size_t i) const {
        if (table_.empty()) {
            return 0.0;
        }
        const double q = std::hypot(static_cast<double>(i % width_) + 0.5 - disc_.x,
                                    static_cast<double>(i / width_) + 0.5 - disc_.y) *
                         16.0;
        const auto k = static_cast<std::size_t>(q);
        if (k + 1 >= table_.size()) {
            return 0.0;
        }
        const double t = q - static_cast<double>(k);
        return table_[k] + t * (table_[k + 1] - table_[k]);
    }

  private:
    Disc disc_;
    std::size_t width_ = 1;
    std::vector<double> table_;
};

/// The image as the measurement reads it: as it is, or with the models of other stars taken out
/// (others: per channel and pixel, channel after channel, as Image keeps its planes), and with a
/// disc's model taken out (set_disc).
class Frame {
  public:
    explicit Frame(const Image& image, const std::vector<float>* others = nullptr)
        : image_(image), width_(image.width()), height_(image.height()),
          channels_(image.channels()), others_(others) {}

    [[nodiscard]] std::size_t width() const noexcept { return width_; }
    [[nodiscard]] std::size_t height() const noexcept { return height_; }
    [[nodiscard]] std::size_t channels() const noexcept { return channels_; }
    [[nodiscard]] const Image& image() const noexcept { return image_; }

    /// The sample of the image as it is.
    [[nodiscard]] float sample(std::size_t channel, std::size_t i) const {
        return image_.plane(channel)[i];
    }

    /// Reads the image with the disc's model taken out from here on.
    void set_disc(const Disc& disc) { disc_.set(disc, width_); }
    [[nodiscard]] const DiscTable& disc_table() const noexcept { return disc_; }

    /// The shape of the disc set at the centre of pixel i (0 without one).
    [[nodiscard]] double disc_shape(std::size_t i) const { return disc_.shape(i); }

    /// The value of a channel: the sample less the models of the other stars and less the disc's
    /// model, where they are set.
    [[nodiscard]] double value(std::size_t channel, std::size_t i) const {
        double v = image_.plane(channel)[i];
        if (others_ != nullptr) {
            v -= static_cast<double>((*others_)[channel * width_ * height_ + i]);
        }
        if (disc_.empty() || disc_.disc().amplitude[channel] == 0.0) {
            return v;
        }
        return v - disc_.disc().amplitude[channel] * disc_shape(i);
    }

    /// Whether every channel of the pixel has a finite value.
    [[nodiscard]] bool usable(std::size_t i) const {
        for (std::size_t c = 0; c < channels_; ++c) {
            if (!std::isfinite(image_.plane(c)[i])) {
                return false;
            }
        }
        return true;
    }

    /// The brightness of a pixel (processes/brightness.h): the sample of one channel, the first
    /// of two, the luminance of the first three of more.
    [[nodiscard]] double brightness(std::size_t i) const {
        if (channels_ >= 3) {
            return detail::luminance_red * value(0, i) + detail::luminance_green * value(1, i) +
                   detail::luminance_blue * value(2, i);
        }
        return value(0, i);
    }

    /// The difference of a channel's sample (channel = channels() for the brightness, and
    /// channels() + 1 for the sum of the channels) to the mean of its 3 x 3 neighbourhood; NaN
    /// where a neighbour lies outside the image or has no value.
    [[nodiscard]] double fine(std::size_t channel, std::size_t x, std::size_t y) const {
        if (x == 0 || y == 0 || x + 1 >= width_ || y + 1 >= height_) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        double sum = 0.0;
        double centre = 0.0;
        for (std::size_t dy = 0; dy < 3; ++dy) {
            for (std::size_t dx = 0; dx < 3; ++dx) {
                const std::size_t i = (y + dy - 1) * width_ + (x + dx - 1);
                const double value = value_of(channel, i);
                if (!std::isfinite(value)) {
                    return std::numeric_limits<double>::quiet_NaN();
                }
                sum += value;
                if (dx == 1 && dy == 1) {
                    centre = value;
                }
            }
        }
        return centre - sum / 9.0;
    }

    /// The value of a channel, of the brightness (channels()) or of the sum (channels() + 1).
    [[nodiscard]] double value_of(std::size_t channel, std::size_t i) const {
        if (channel < channels_) {
            return value(channel, i);
        }
        if (channel == channels_) {
            return brightness(i);
        }
        double sum = 0.0;
        for (std::size_t c = 0; c < channels_; ++c) {
            sum += value(c, i);
        }
        return sum;
    }

  private:
    const Image& image_;
    std::size_t width_;
    std::size_t height_;
    std::size_t channels_;
    const std::vector<float>* others_;
    DiscTable disc_;
};

/// The distance of the centre of pixel (x, y) from a point.
double distance(std::size_t x, std::size_t y, double cx, double cy) {
    return std::hypot(static_cast<double>(x) + 0.5 - cx, static_cast<double>(y) + 0.5 - cy);
}

/// Whether a measurement about a centre takes pixel (x, y) at distance r from it (full_radius):
/// one in k * k, k the radius over full_radius, rounded down and at least 1, so every pixel within
/// twice full_radius. Which
/// one is chosen by a hash of the pixel's position, not on a grid: a periodic pattern of the
/// image (a mask, a defect of the sensor, a pattern of the debayering) is then never taken by
/// all the pixels chosen or left by all of them. The choice depends on the position alone, so the
/// result is the same for every number of threads.
bool sampled(std::size_t x, std::size_t y, double r) {
    const auto k = static_cast<std::uint64_t>(std::max(1.0, std::floor(r / full_radius)));
    if (k == 1) {
        return true;
    }
    // The finaliser (Steele, Lea and Flood 2014) of splitmix64 (S. Vigna, public domain,
    // https://prng.di.unimi.it/splitmix64.c) of the position.
    std::uint64_t h = (static_cast<std::uint64_t>(x) << 32U) ^ static_cast<std::uint64_t>(y);
    h = (h ^ (h >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 27U)) * 0x94d049bb133111ebULL;
    h ^= h >> 31U;
    return h % (k * k) == 0;
}

/// A rectangle of pixels: columns x0 .. x1 - 1, rows y0 .. y1 - 1.
struct Box {
    std::size_t x0 = 0;
    std::size_t y0 = 0;
    std::size_t x1 = 0;
    std::size_t y1 = 0;

    [[nodiscard]] std::size_t width() const noexcept { return x1 - x0; }
    [[nodiscard]] std::size_t height() const noexcept { return y1 - y0; }
    [[nodiscard]] std::size_t count() const noexcept { return width() * height(); }
};

/// The pixels within radius of a point, clipped to the frame.
Box box_about(double cx, double cy, double radius, std::size_t width, std::size_t height) {
    const auto low = [](double v, std::size_t n) {
        return static_cast<std::size_t>(std::clamp(std::floor(v), 0.0, static_cast<double>(n)));
    };
    const auto high = [](double v, std::size_t n) {
        return static_cast<std::size_t>(std::clamp(std::ceil(v), 0.0, static_cast<double>(n)));
    };
    return Box{.x0 = low(cx - radius, width),
               .y0 = low(cy - radius, height),
               .x1 = high(cx + radius, width),
               .y1 = high(cy + radius, height)};
}

// --- Step 1: the star ---------------------------------------------------------------------------

struct Star {
    bool found = false;
    bool saturated = false;
    double x = 0.0;
    double y = 0.0;
    /// The brightness of its peak and the height above its surroundings.
    double peak = 0.0;
    double height = 0.0;
    double plateau_radius = 0.0;
    double fwhm = 0.0;
    double core = least_core;
};

/// The pixels a measurement leaves out, in a box: every pixel outside it, and those marked.
struct Excluded {
    Box box;
    std::vector<std::uint8_t> marks;

    [[nodiscard]] bool at(std::size_t x, std::size_t y) const {
        if (x < box.x0 || y < box.y0 || x >= box.x1 || y >= box.y1) {
            return true;
        }
        return marks[(y - box.y0) * box.width() + (x - box.x0)] != 0;
    }
};

/// Bilinear interpolation of the brightness at a point (pixel centres at half-integers); NaN
/// where one of the four pixels lies outside the image, has no value or is excluded.
double bilinear(const Frame& frame, const Excluded& excluded, double px, double py) {
    const double u = px - 0.5;
    const double v = py - 0.5;
    const double fu = std::floor(u);
    const double fv = std::floor(v);
    if (fu < 0.0 || fv < 0.0 || fu + 1.0 >= static_cast<double>(frame.width()) ||
        fv + 1.0 >= static_cast<double>(frame.height())) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto x = static_cast<std::size_t>(fu);
    const auto y = static_cast<std::size_t>(fv);
    const double a = u - fu;
    const double b = v - fv;
    const std::size_t w = frame.width();
    const std::array<std::size_t, 4> at{y * w + x, y * w + x + 1, (y + 1) * w + x,
                                        (y + 1) * w + x + 1};
    std::array<double, 4> value{};
    for (std::size_t k = 0; k < 4; ++k) {
        if (excluded.at(at[k] % w, at[k] / w)) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        value[k] = frame.brightness(at[k]);
        if (!std::isfinite(value[k])) {
            return std::numeric_limits<double>::quiet_NaN();
        }
    }
    return (1.0 - b) * ((1.0 - a) * value[0] + a * value[1]) +
           b * ((1.0 - a) * value[2] + a * value[3]);
}

/// The centre of radial symmetry of the brightness about start (step 1): the point c that
/// minimises the mean of |b(c + d) - b(c - d)| over the offsets d of the pixel grid with
/// inner <= |d| <= outer, by a search on a grid of quarter pixels within 2 pixels and then of
/// 1/32 pixel within a quarter.
std::pair<double, double> symmetry_centre(const Frame& frame, const Excluded& excluded,
                                          double start_x, double start_y, double inner,
                                          double outer, const ExecutionContext& context) {
    std::vector<std::pair<double, double>> offsets;
    const auto reach = static_cast<int>(std::ceil(outer));
    for (int dy = 0; dy <= reach; ++dy) {
        for (int dx = -reach; dx <= reach; ++dx) {
            if (dy == 0 && dx <= 0) {
                continue;
            }
            const double r = std::hypot(dx, dy);
            if (r >= inner && r <= outer) {
                offsets.emplace_back(dx, dy);
            }
        }
    }
    if (offsets.empty()) {
        return {start_x, start_y};
    }
    const auto asymmetry = [&](double cx, double cy) {
        double sum = 0.0;
        std::size_t pairs = 0;
        for (const auto& [dx, dy] : offsets) {
            const double a = bilinear(frame, excluded, cx + dx, cy + dy);
            const double b = bilinear(frame, excluded, cx - dx, cy - dy);
            if (std::isfinite(a) && std::isfinite(b)) {
                sum += std::abs(a - b);
                ++pairs;
            }
        }
        // A centre that sees too few pairs is not judged.
        return 2 * pairs < offsets.size() ? std::numeric_limits<double>::infinity()
                                          : sum / static_cast<double>(pairs);
    };
    double best_x = start_x;
    double best_y = start_y;
    // The trials poll for cancellation each, and report progress row by row: about a large
    // plateau a trial compares hundreds of thousands of pairs.
    double pass = 0.0;
    for (const auto& [span, step] : {std::pair{2.0, 0.25}, std::pair{0.25, 1.0 / 32.0}}) {
        const double base_x = best_x;
        const double base_y = best_y;
        double best = std::numeric_limits<double>::infinity();
        const auto steps = static_cast<int>(std::lround(span / step));
        for (int j = -steps; j <= steps; ++j) {
            context.report_progress(
                0.5 * (pass + static_cast<double>(j + steps) / static_cast<double>(2 * steps + 1)));
            for (int i = -steps; i <= steps; ++i) {
                check_cancel(context);
                const double cx = base_x + i * step;
                const double cy = base_y + j * step;
                const double value = asymmetry(cx, cy);
                if (value < best) {
                    best = value;
                    best_x = cx;
                    best_y = cy;
                }
            }
        }
        if (!std::isfinite(best)) {
            return {start_x, start_y};
        }
        pass += 1.0;
    }
    return {best_x, best_y};
}

/// Step 1: the star near the given position, its centre, whether its top is flat, and the core.
Star find_star(const Frame& frame, double given_x, double given_y,
               const ExecutionContext& context) {
    Star star;
    star.x = given_x;
    star.y = given_y;
    const std::size_t width = frame.width();
    const std::size_t height = frame.height();
    // The peak: the brightest pixel with a value within the search radius that a neighbour
    // supports. A pixel counts with the lower of its own brightness and that of its brightest
    // neighbour (8 neighbours with a value), and among equals the brighter wins: a single pixel
    // far above its neighbours (a hot pixel, a cosmic ray hit) counts with the level about it,
    // and so never wins over a star's top, which a star of any width shares with a neighbour.
    const Box window = box_about(given_x, given_y, search_radius + 1.0, width, height);
    const auto supported = [&](std::size_t x, std::size_t y) {
        double brightest = -std::numeric_limits<double>::infinity();
        for (std::size_t ny = y > 0 ? y - 1 : 0; ny <= std::min(y + 1, height - 1); ++ny) {
            for (std::size_t nx = x > 0 ? x - 1 : 0; nx <= std::min(x + 1, width - 1); ++nx) {
                const std::size_t n = ny * width + nx;
                if ((nx != x || ny != y) && frame.usable(n)) {
                    brightest = std::max(brightest, frame.brightness(n));
                }
            }
        }
        return std::min(frame.brightness(y * width + x), brightest);
    };
    std::optional<std::size_t> peak_index;
    double peak = -std::numeric_limits<double>::infinity();
    double peak_support = -std::numeric_limits<double>::infinity();
    for (std::size_t y = window.y0; y < window.y1; ++y) {
        for (std::size_t x = window.x0; x < window.x1; ++x) {
            const std::size_t i = y * width + x;
            if (distance(x, y, given_x, given_y) > search_radius || !frame.usable(i)) {
                continue;
            }
            const double support = supported(x, y);
            if (support > peak_support || (support == peak_support && frame.brightness(i) > peak)) {
                peak = frame.brightness(i);
                peak_support = support;
                peak_index = i;
            }
        }
    }
    if (!peak_index) {
        return star;
    }
    const std::size_t px = *peak_index % width;
    const std::size_t py = *peak_index / width;
    const double peak_x = static_cast<double>(px) + 0.5;
    const double peak_y = static_cast<double>(py) + 0.5;

    // The surroundings: the median brightness and the noise in an annulus 16 pixels wide, moved
    // out while a tenth of it lies within the flat-top share of the peak's height above the
    // annulus's median (a large clipped top that fills the annulus); a sky of any level beneath
    // the star leaves it in place.
    double surroundings = std::numeric_limits<double>::quiet_NaN();
    double noise = 0.0;
    double annulus = 24.0;
    for (int attempt = 0; attempt < 5; ++attempt, annulus *= 2.0) {
        std::vector<double> levels;
        std::vector<double> fines;
        const Box ring = box_about(peak_x, peak_y, annulus + 16.0, width, height);
        for (std::size_t y = ring.y0; y < ring.y1; ++y) {
            for (std::size_t x = ring.x0; x < ring.x1; ++x) {
                const double r = distance(x, y, peak_x, peak_y);
                const std::size_t i = y * width + x;
                if (r < annulus || r > annulus + 16.0 || !frame.usable(i)) {
                    continue;
                }
                levels.push_back(frame.brightness(i));
                const double f = frame.fine(frame.channels(), x, y);
                if (std::isfinite(f)) {
                    fines.push_back(std::abs(f));
                }
            }
        }
        if (levels.empty()) {
            break;
        }
        std::vector<double> sorted = levels;
        const double level = median_of(sorted);
        const double top = peak - plateau_share * (peak - level);
        const auto near_top = static_cast<std::size_t>(
            std::count_if(levels.begin(), levels.end(), [top](double b) { return b >= top; }));
        if (10 * near_top > levels.size() && attempt < 4) {
            continue;
        }
        surroundings = level;
        noise = fines.empty() ? 0.0 : fine_noise_factor * median_of(fines);
        break;
    }
    if (!std::isfinite(surroundings)) {
        return star;
    }
    star.peak = peak;
    star.height = peak - surroundings;
    star.found = star.height > 0.0 && star.height >= star_noise_widths * noise;
    if (!star.found) {
        return star;
    }

    // The flat top and the area above half the height, by flooding from the peak (8
    // neighbours) within 4 annuli of it.
    const Box flood_box = box_about(peak_x, peak_y, 4.0 * annulus, width, height);
    const auto flood = [&](double level) {
        std::vector<std::uint8_t> inside(flood_box.count(), 0);
        std::vector<std::size_t> stack{(py - flood_box.y0) * flood_box.width() +
                                       (px - flood_box.x0)};
        inside[stack.front()] = 1;
        std::vector<std::size_t> members;
        while (!stack.empty()) {
            const std::size_t k = stack.back();
            stack.pop_back();
            members.push_back(k);
            const std::size_t kx = k % flood_box.width();
            const std::size_t ky = k / flood_box.width();
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const auto nx = static_cast<std::ptrdiff_t>(kx) + dx;
                    const auto ny = static_cast<std::ptrdiff_t>(ky) + dy;
                    if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(flood_box.width()) ||
                        ny >= static_cast<std::ptrdiff_t>(flood_box.height())) {
                        continue;
                    }
                    const std::size_t n = static_cast<std::size_t>(ny) * flood_box.width() +
                                          static_cast<std::size_t>(nx);
                    const std::size_t i = (static_cast<std::size_t>(ny) + flood_box.y0) * width +
                                          static_cast<std::size_t>(nx) + flood_box.x0;
                    if (inside[n] == 0 && frame.usable(i) && frame.brightness(i) >= level) {
                        inside[n] = 1;
                        stack.push_back(n);
                    }
                }
            }
        }
        std::sort(members.begin(), members.end());
        return std::pair{std::move(inside), std::move(members)};
    };
    const auto [top, top_members] = flood(peak - plateau_share * star.height);
    const auto half_members = flood(surroundings + 0.5 * star.height).second;
    star.fwhm =
        std::max(1.0, 2.0 * std::sqrt(static_cast<double>(half_members.size()) / std::numbers::pi));
    const double signal_to_noise =
        noise > 0.0 ? star.height / noise : std::numeric_limits<double>::infinity();
    star.saturated = top_members.size() >= plateau_pixels &&
                     static_cast<double>(top_members.size()) >=
                         detail::flat_top_pixels(star.fwhm, plateau_share) &&
                     signal_to_noise >= saturated_snr;

    // Pixels excluded from the symmetry: those of a flat top (and of the columns a clipped star
    // bleeds into), as near the peak as the flat top.
    Excluded excluded{.box = flood_box, .marks = std::vector<std::uint8_t>(flood_box.count(), 0)};
    double start_x = peak_x;
    double start_y = peak_y;
    double inner = 0.0;
    double outer = std::max(2.5, 1.5 * star.fwhm);
    if (star.saturated) {
        for (std::size_t y = flood_box.y0; y < flood_box.y1; ++y) {
            for (std::size_t x = flood_box.x0; x < flood_box.x1; ++x) {
                const std::size_t i = y * width + x;
                if (frame.usable(i) && frame.brightness(i) >= peak - plateau_share * star.height) {
                    excluded.marks[(y - flood_box.y0) * flood_box.width() + (x - flood_box.x0)] = 1;
                }
            }
        }
        // The start: the median column and row of the flat top, then the centroid of its pixels
        // within the radius at which it no longer fills half of a ring.
        std::vector<double> xs;
        std::vector<double> ys;
        for (const std::size_t k : top_members) {
            xs.push_back(static_cast<double>(k % flood_box.width() + flood_box.x0) + 0.5);
            ys.push_back(static_cast<double>(k / flood_box.width() + flood_box.y0) + 0.5);
        }
        start_x = median_of(xs);
        start_y = median_of(ys);
        const auto rings = static_cast<std::size_t>(std::ceil(4.0 * annulus));
        std::vector<std::size_t> in_ring(rings, 0);
        std::vector<std::size_t> on_top(rings, 0);
        for (std::size_t k = 0; k < top.size(); ++k) {
            const std::size_t x = k % flood_box.width() + flood_box.x0;
            const std::size_t y = k / flood_box.width() + flood_box.y0;
            const auto ring = static_cast<std::size_t>(distance(x, y, start_x, start_y));
            if (ring < rings && frame.usable(y * width + x)) {
                ++in_ring[ring];
                on_top[ring] += top[k];
            }
        }
        // A ring without a pixel that has a value (a missing sample at the centre) says nothing
        // about where the top ends, and is passed over; the rings end with the last that has one.
        std::size_t last = 0;
        for (std::size_t k = 0; k < rings; ++k) {
            last = in_ring[k] > 0 ? k + 1 : last;
        }
        std::size_t radius = 0;
        while (radius < last && 2 * on_top[radius] >= in_ring[radius]) {
            ++radius;
        }
        star.plateau_radius = std::max(1.0, static_cast<double>(radius));
        double sx = 0.0;
        double sy = 0.0;
        double count = 0.0;
        for (const std::size_t k : top_members) {
            const double x = static_cast<double>(k % flood_box.width() + flood_box.x0) + 0.5;
            const double y = static_cast<double>(k / flood_box.width() + flood_box.y0) + 0.5;
            if (std::hypot(x - start_x, y - start_y) <= star.plateau_radius + 1.0) {
                sx += x;
                sy += y;
                count += 1.0;
            }
        }
        if (count > 0.0) {
            start_x = sx / count;
            start_y = sy / count;
        }
        inner = star.plateau_radius + 1.5;
        outer = inner + std::max(6.0, 1.5 * star.plateau_radius);
        star.core = std::max(least_core, core_per_plateau * star.plateau_radius);
    } else {
        star.core = std::max(least_core, core_per_width * star.fwhm);
    }
    const auto [cx, cy] = symmetry_centre(frame, excluded, start_x, start_y, inner, outer, context);
    star.x = cx;
    star.y = cy;
    return star;
}

// --- Rings --------------------------------------------------------------------------------------

/// The edges of rings from inner to outer, each ring_growth of its inner radius wide and at least
/// one pixel; the last edge is outer.
std::vector<double> ring_edges(double inner, double outer) {
    std::vector<double> edges{inner};
    while (edges.back() < outer) {
        const double next = edges.back() + std::max(1.0, ring_growth * edges.back());
        edges.push_back(next);
    }
    if (edges.size() >= 2) {
        edges.back() = outer;
    }
    if (edges.size() >= 3 && edges.back() - edges[edges.size() - 2] < 0.5) {
        edges.erase(edges.end() - 2);
    }
    return edges;
}

/// The ring of a radius: k for edges[k] <= r < edges[k + 1], or none.
std::optional<std::size_t> ring_of(const std::vector<double>& edges, double r) {
    if (edges.size() < 2 || r < edges.front() || r >= edges.back()) {
        return std::nullopt;
    }
    const auto it = std::upper_bound(edges.begin(), edges.end(), r);
    return static_cast<std::size_t>(it - edges.begin()) - 1;
}

/// The pixels of each ring about a centre, in the order of the image's rows.
struct Rings {
    double cx = 0.0;
    double cy = 0.0;
    std::vector<double> edges;
    std::vector<std::size_t> offsets; // per ring into pixels; one more than rings
    std::vector<std::size_t> pixels;  // image indices

    [[nodiscard]] std::size_t count() const noexcept { return edges.size() - 1; }
    [[nodiscard]] std::span<const std::size_t> ring(std::size_t k) const {
        return std::span(pixels).subspan(offsets[k], offsets[k + 1] - offsets[k]);
    }
};

/// Gathers the pixels of the box for which take(x, y) holds into the rings about (cx, cy): every
/// pixel within twice full_radius, one in k * k beyond (sampled).
template <class Take>
Rings gather_rings(const Frame& frame, const Box& box, double cx, double cy,
                   std::vector<double> edges, const Take& take, const ExecutionContext& context) {
    Rings rings;
    rings.cx = cx;
    rings.cy = cy;
    rings.edges = std::move(edges);
    if (rings.edges.size() < 2) {
        rings.edges = {0.0, 0.0};
        rings.offsets = {0, 0};
        return rings;
    }
    // Two passes, the first to count, the second to place, without an index of the box: the
    // memory is that of the pixels taken.
    const std::size_t count = rings.count();
    const auto each = [&](const auto& visit) {
        for (std::size_t y = box.y0; y < box.y1; ++y) {
            if ((y & 63U) == 0) {
                check_cancel(context);
            }
            for (std::size_t x = box.x0; x < box.x1; ++x) {
                const double r = distance(x, y, cx, cy);
                if (!sampled(x, y, r)) {
                    continue;
                }
                if (const std::optional<std::size_t> k = ring_of(rings.edges, r); k && take(x, y)) {
                    visit(*k, y * frame.width() + x);
                }
            }
        }
    };
    std::vector<std::size_t> sizes(count, 0);
    each([&](std::size_t k, std::size_t /*i*/) { ++sizes[k]; });
    rings.offsets.assign(count + 1, 0);
    for (std::size_t k = 0; k < count; ++k) {
        rings.offsets[k + 1] = rings.offsets[k] + sizes[k];
    }
    rings.pixels.resize(rings.offsets.back());
    std::vector<std::size_t> next(rings.offsets.begin(), rings.offsets.end() - 1);
    each([&](std::size_t k, std::size_t i) { rings.pixels[next[k]++] = i; });
    return rings;
}

/// The statistics of one ring of one plane (step 6).
struct RingStatistics {
    std::size_t pixels = 0;
    double radius = std::numeric_limits<double>::quiet_NaN();
    double median = std::numeric_limits<double>::quiet_NaN();
    double mode = std::numeric_limits<double>::quiet_NaN();
    double quantile = std::numeric_limits<double>::quiet_NaN();
    double scatter = std::numeric_limits<double>::quiet_NaN();
    double noise = std::numeric_limits<double>::quiet_NaN();
    /// The median of pass 1: the trend of the profile at the ring's radius, which pass 2 takes
    /// out of each pixel.
    double trend = std::numeric_limits<double>::quiet_NaN();

    [[nodiscard]] bool measured() const noexcept { return std::isfinite(median); }
};

/// Linear interpolation of values at radii (both of the measured rings, rising radii); the first
/// and last value beyond them.
double interpolate(const std::vector<double>& radii, const std::vector<double>& values, double r) {
    if (radii.empty()) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (r <= radii.front()) {
        return values.front();
    }
    if (r >= radii.back()) {
        return values.back();
    }
    const auto it = std::upper_bound(radii.begin(), radii.end(), r);
    const auto k = static_cast<std::size_t>(it - radii.begin());
    const double t = (r - radii[k - 1]) / (radii[k] - radii[k - 1]);
    return values[k - 1] + t * (values[k] - values[k - 1]);
}

/// A plane the rings are measured on: a channel (or the brightness, or the sum) less a
/// background plane a + b u + c v, u and v the offsets from the centre over the scale.
struct Plane {
    std::size_t channel = 0;
    std::array<double, 3> background{};
    double cx = 0.0;
    double cy = 0.0;
    double scale = 1.0;

    [[nodiscard]] double background_at(double px, double py) const {
        return background[0] + background[1] * (px - cx) / scale +
               background[2] * (py - cy) / scale;
    }
};

/// The statistics of every ring of a plane: pass 1 the median of each ring, from which the trend
/// of the profile across a ring is interpolated; pass 2, with that trend taken out of each pixel
/// (its value less the trend at its radius plus the trend at the ring's mean radius), the median,
/// the half-sample mode, the cap quantile and the scatter (1.4826 times the MAD), and the noise
/// of a pixel from its difference to the mean of its 3 x 3 neighbourhood.
std::vector<RingStatistics> ring_statistics(const Frame& frame, const Rings& rings,
                                            const Plane& plane, bool full,
                                            const ExecutionContext& context) {
    const std::size_t count = rings.count();
    std::vector<RingStatistics> stats(count);
    const std::size_t width = frame.width();
    const auto value_at = [&](std::size_t i) {
        const double px = static_cast<double>(i % width) + 0.5;
        const double py = static_cast<double>(i / width) + 0.5;
        return frame.value_of(plane.channel, i) - plane.background_at(px, py);
    };
    const auto radius_at = [&](std::size_t i) {
        return distance(i % width, i / width, rings.cx, rings.cy);
    };
    detail::parallel_for(count, 1, context.part(0.0, 0.5), [&](std::size_t begin, std::size_t end) {
        std::vector<double> values;
        for (std::size_t k = begin; k < end; ++k) {
            const auto ring = rings.ring(k);
            if (ring.size() < least_ring_pixels) {
                continue;
            }
            values.clear();
            double radius_sum = 0.0;
            for (const std::size_t i : ring) {
                values.push_back(value_at(i));
                radius_sum += radius_at(i);
            }
            stats[k].pixels = ring.size();
            stats[k].radius = radius_sum / static_cast<double>(ring.size());
            stats[k].median = median_of(values);
        }
    });
    std::vector<double> radii;
    std::vector<double> medians;
    for (const RingStatistics& s : stats) {
        if (s.measured()) {
            radii.push_back(s.radius);
            medians.push_back(s.median);
        }
    }
    if (!full) {
        // The noise alone.
        detail::parallel_for(
            count, 1, context.part(0.5, 1.0), [&](std::size_t begin, std::size_t end) {
                std::vector<double> fines;
                for (std::size_t k = begin; k < end; ++k) {
                    if (!stats[k].measured()) {
                        continue;
                    }
                    fines.clear();
                    for (const std::size_t i : rings.ring(k)) {
                        const double f = frame.fine(plane.channel, i % width, i / width);
                        if (std::isfinite(f)) {
                            fines.push_back(std::abs(f));
                        }
                    }
                    stats[k].noise = fines.empty() ? 0.0 : fine_noise_factor * median_of(fines);
                }
            });
        return stats;
    }
    detail::parallel_for(count, 1, context.part(0.5, 1.0), [&](std::size_t begin, std::size_t end) {
        std::vector<double> values;
        std::vector<double> deviations;
        std::vector<double> fines;
        for (std::size_t k = begin; k < end; ++k) {
            RingStatistics& s = stats[k];
            if (!s.measured()) {
                continue;
            }
            const double at_ring = interpolate(radii, medians, s.radius);
            s.trend = at_ring;
            values.clear();
            fines.clear();
            for (const std::size_t i : rings.ring(k)) {
                values.push_back(value_at(i) - interpolate(radii, medians, radius_at(i)) + at_ring);
                const double f = frame.fine(plane.channel, i % width, i / width);
                if (std::isfinite(f)) {
                    fines.push_back(std::abs(f));
                }
            }
            std::sort(values.begin(), values.end());
            s.median = sorted_quantile(values, 0.5);
            s.mode = half_sample_mode(values);
            s.quantile = values.size() >= least_cap_pixels
                             ? sorted_quantile(values, cap_quantile)
                             : std::numeric_limits<double>::quiet_NaN();
            deviations.clear();
            for (const double v : values) {
                deviations.push_back(std::abs(v - s.median));
            }
            s.scatter = 1.4826 * median_of(deviations);
            s.noise = fines.empty() ? 0.0 : fine_noise_factor * median_of(fines);
        }
    });
    return stats;
}

// --- Step 6: the smooth fit ----------------------------------------------------------------------

/// The power law A (1 + (r / r0)^2)^(-alpha / 2) plus a constant b.
struct PowerLaw {
    bool ok = false;
    double amplitude = 0.0;
    double r0 = 1.0;
    double alpha = 0.0;
    double constant = 0.0;

    [[nodiscard]] double wing(double r) const {
        return amplitude * std::pow(1.0 + (r / r0) * (r / r0), -0.5 * alpha);
    }
};

/// Fits the power law plus a constant to a profile (radii, values, weights the square roots
/// of the ring's pixel counts for the automatic reach, the inverse scatter of the ring elsewhere)
/// by Levenberg-Marquardt on ln A, ln r0, alpha and b, with the soft L1 loss by iteratively
/// reweighted least squares, from three starts of r0; the residuals are scaled by the robust
/// scatter of the profile's steps.
PowerLaw fit_power_law(const std::vector<double>& radii, const std::vector<double>& values,
                       const std::vector<double>& weights, double reach) {
    const std::size_t n = radii.size();
    PowerLaw result;
    if (n < 5) {
        return result;
    }
    // The scale: 1.4826 times the median of the weighted steps over the square root of 2.
    std::vector<double> steps;
    for (std::size_t i = 0; i + 1 < n; ++i) {
        steps.push_back(std::abs(values[i + 1] - values[i]) * std::min(weights[i], weights[i + 1]));
    }
    double scale = 1.4826 * median_of(steps) / std::sqrt(2.0);
    double magnitude = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        magnitude = std::max(magnitude, std::abs(values[i]) * weights[i]);
    }
    scale = std::max(scale, 1e-9 * magnitude);
    if (!(scale > 0.0)) {
        return result;
    }
    std::vector<double> tail;
    for (std::size_t i = n - std::max<std::size_t>(1, n / 5); i < n; ++i) {
        tail.push_back(values[i]);
    }
    const double b0 = median_of(tail);
    std::vector<double> head(values.begin(), values.begin() + 3);
    const double inner_value = median_of(head) - b0;
    const double inner = radii.front();

    using Parameters = std::array<double, 4>; // ln A, ln r0, alpha, b
    const double least_log_r0 = std::log(0.3);
    const double most_log_r0 = std::log(std::max(4.0 * reach, 1.0));
    const auto clamp_parameters = [&](Parameters& p) {
        p[0] = std::clamp(p[0], -200.0, 200.0);
        p[1] = std::clamp(p[1], least_log_r0, most_log_r0);
        p[2] = std::clamp(p[2], 0.3, 8.0);
    };
    const auto model = [&](const Parameters& p, double r, std::array<double, 4>* derivative) {
        const double r0 = std::exp(p[1]);
        const double q = (r / r0) * (r / r0);
        const double g = 1.0 + q;
        const double w = std::exp(p[0] - 0.5 * p[2] * std::log(g));
        if (derivative != nullptr) {
            (*derivative)[0] = w;
            (*derivative)[1] = w * p[2] * q / g;
            (*derivative)[2] = -0.5 * w * std::log(g);
            (*derivative)[3] = 1.0;
        }
        return w + p[3];
    };
    const auto residual = [&](const Parameters& p, std::size_t i,
                              std::array<double, 4>* derivative) {
        const double e = weights[i] * (model(p, radii[i], derivative) - values[i]) / scale;
        if (derivative != nullptr) {
            for (double& d : *derivative) {
                d *= weights[i] / scale;
            }
        }
        return e;
    };
    // The soft L1 loss rho(z) = 2 (sqrt(1 + z) - 1) of z = e^2.
    const auto robust_cost = [&](const Parameters& p) {
        double cost = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double e = residual(p, i, nullptr);
            cost += 2.0 * (std::sqrt(1.0 + e * e) - 1.0);
        }
        return cost;
    };
    std::optional<Parameters> best;
    double best_cost = std::numeric_limits<double>::infinity();
    for (const double start_r0 : {0.25 * inner, inner, 4.0 * inner}) {
        Parameters p{};
        const double r0 = std::max(start_r0, 0.5);
        const double alpha = 2.5;
        const double a0 = std::max(inner_value, 1e-6 * scale) *
                          std::pow(1.0 + (inner / r0) * (inner / r0), 0.5 * alpha);
        p = {std::log(a0), std::log(r0), alpha, b0};
        clamp_parameters(p);
        std::vector<double> robust(n, 1.0);
        for (int round = 0; round < 10; ++round) {
            for (std::size_t i = 0; i < n; ++i) {
                const double e = residual(p, i, nullptr);
                robust[i] = 1.0 / std::sqrt(1.0 + e * e);
            }
            const auto cost_of = [&](const Parameters& q) {
                double cost = 0.0;
                for (std::size_t i = 0; i < n; ++i) {
                    const double e = residual(q, i, nullptr);
                    cost += robust[i] * e * e;
                }
                return cost;
            };
            double cost = cost_of(p);
            double lambda = 1e-3;
            for (int iteration = 0; iteration < 100; ++iteration) {
                std::array<double, 16> normal{};
                std::array<double, 4> gradient{};
                for (std::size_t i = 0; i < n; ++i) {
                    std::array<double, 4> d{};
                    const double e = residual(p, i, &d);
                    for (std::size_t r = 0; r < 4; ++r) {
                        gradient[r] += robust[i] * d[r] * e;
                        for (std::size_t c = 0; c < 4; ++c) {
                            normal[r * 4 + c] += robust[i] * d[r] * d[c];
                        }
                    }
                }
                bool improved = false;
                for (int attempt = 0; attempt < 12; ++attempt) {
                    std::array<double, 16> damped = normal;
                    for (std::size_t r = 0; r < 4; ++r) {
                        damped[r * 4 + r] += lambda * std::max(normal[r * 4 + r], 1e-12);
                    }
                    std::array<double, 4> step = gradient;
                    if (!detail::solve_linear<4>(damped, step)) {
                        lambda *= 10.0;
                        continue;
                    }
                    Parameters trial = p;
                    for (std::size_t r = 0; r < 4; ++r) {
                        trial[r] -= step[r];
                    }
                    clamp_parameters(trial);
                    const double trial_cost = cost_of(trial);
                    if (trial_cost < cost) {
                        const double gain = cost - trial_cost;
                        p = trial;
                        cost = trial_cost;
                        lambda = std::max(lambda / 3.0, 1e-12);
                        improved = gain > 1e-12 * (1.0 + cost);
                        break;
                    }
                    lambda *= 4.0;
                }
                if (!improved) {
                    break;
                }
            }
        }
        const double cost = robust_cost(p);
        if (std::isfinite(cost) && cost < best_cost) {
            best_cost = cost;
            best = p;
        }
    }
    if (!best) {
        return result;
    }
    result.ok = true;
    result.amplitude = std::exp((*best)[0]);
    result.r0 = std::exp((*best)[1]);
    result.alpha = (*best)[2];
    result.constant = (*best)[3];
    return result;
}

// --- Step 2: the automatic reach -----------------------------------------------------------------

/// The profile of the brightness about a star (step 2): the reach found from it, and the level of
/// the halo at twice the radius where the rings begin, over the noise there (for the proposal of
/// stars, starbench/halo_stars.h).
struct ReachProfile {
    double reach = 0.0;
    double level = 0.0;
};

/// Step 2: the reach found from the profile of the brightness about the star, the rings taken out
/// to the farthest corner of the frame, or to limit where that is nearer.
ReachProfile reach_profile(const Frame& frame, const Star& star, const ExecutionContext& context,
                           double limit = std::numeric_limits<double>::infinity()) {
    ReachProfile profile;
    const auto w = static_cast<double>(frame.width());
    const auto h = static_cast<double>(frame.height());
    const double farthest = std::min(
        limit,
        std::max(std::max(std::hypot(star.x, star.y), std::hypot(w - star.x, star.y)),
                 std::max(std::hypot(star.x, h - star.y), std::hypot(w - star.x, h - star.y))));
    const double least = std::max(least_reach, reach_per_core * core_ramp * star.core);
    const double most = std::max(least, farthest / background_ring);
    profile.reach = least;
    if (farthest <= core_ramp * star.core + 2.0) {
        return profile;
    }
    const Box box = box_about(star.x, star.y, farthest, frame.width(), frame.height());
    const double clipped = star.saturated ? star.peak - plateau_share * star.height
                                          : std::numeric_limits<double>::infinity();
    const Rings rings = gather_rings(
        frame, box, star.x, star.y, ring_edges(core_ramp * star.core, farthest),
        [&](std::size_t x, std::size_t y) {
            const std::size_t i = y * frame.width() + x;
            return frame.usable(i) && frame.brightness(i) < clipped;
        },
        context.part(0.0, 0.3));
    const Plane plane{
        .channel = frame.channels(), .background = {}, .cx = 0.0, .cy = 0.0, .scale = 1.0};
    const std::vector<RingStatistics> stats =
        ring_statistics(frame, rings, plane, true, context.part(0.3, 1.0));
    std::vector<double> radii;
    std::vector<double> modes;
    std::vector<double> weights;
    std::vector<double> noises;
    for (const RingStatistics& s : stats) {
        if (s.measured()) {
            radii.push_back(s.radius);
            modes.push_back(s.mode);
            weights.push_back(std::sqrt(static_cast<double>(s.pixels)));
            noises.push_back(s.noise);
        }
    }
    const PowerLaw fit = fit_power_law(radii, modes, weights, farthest);
    if (!fit.ok || !(fit.amplitude > 0.0)) {
        return profile;
    }
    const double test = 2.0 * core_ramp * star.core;
    const double test_noise = interpolate(radii, noises, test);
    if (test_noise > 0.0) {
        profile.level = fit.wing(test) / test_noise;
    }
    for (double r = least; r < most; r *= 1.01) {
        const double noise = interpolate(radii, noises, r);
        if (fit.wing(r) - fit.wing(2.0 * r) <= reach_noise_share * noise) {
            profile.reach = r;
            return profile;
        }
    }
    profile.reach = most;
    return profile;
}

/// Step 2: the reach found from the profile of the brightness about the star.
double automatic_reach(const Frame& frame, const Star& star, const ExecutionContext& context) {
    return reach_profile(frame, star, context).reach;
}

// --- Step 3: the masks ---------------------------------------------------------------------------

/// What a pixel of the box is, as bits.
namespace Flag {
constexpr std::uint8_t no_value = 1U;
constexpr std::uint8_t compact = 2U;
constexpr std::uint8_t clipped = 4U;
constexpr std::uint8_t spoke = 8U;
constexpr std::uint8_t in_core = 16U;
/// A clipped sample itself, in some channel: left as it is.
constexpr std::uint8_t clipped_sample = 32U;
} // namespace Flag

/// Sets a bit of a pixel's flags.
void mark(std::uint8_t& flags, std::uint8_t bit) { flags = static_cast<std::uint8_t>(flags | bit); }

/// The masks of the box, and what of them the findings give for an overlay.
struct Masks {
    Box box;
    std::vector<std::uint8_t> flags;
    std::vector<HaloNeighbour> neighbours;
    std::vector<HaloSpoke> spokes;
    std::vector<HaloRun> clipped;
    /// Whether a list for the overlay reached overlay_entries and was cut there.
    bool overlay_cut = false;

    /// Keeps an entry for the overlay, while the list holds fewer than overlay_entries.
    template <class Entry> void keep(std::vector<Entry>& list, const Entry& entry) {
        if (list.size() < overlay_entries) {
            list.push_back(entry);
        } else {
            overlay_cut = true;
        }
    }

    [[nodiscard]] std::uint8_t at(std::size_t x, std::size_t y) const {
        return flags[(y - box.y0) * box.width() + (x - box.x0)];
    }
    /// Whether a pixel is measured: it has a value and is not masked.
    [[nodiscard]] bool measured(std::size_t x, std::size_t y) const { return at(x, y) == 0; }
};

/// The compact sources of the box (step 3): the stars and compact spots that
/// find_star_candidates finds in a copy of the box, but the star itself, each with its region
/// and a disc about it whose radius grows with its size and height.
void mask_compact_sources(const Frame& frame, const Star& star, Masks& masks,
                          const ExecutionContext& context) {
    const Box& box = masks.box;
    if (box.width() < 8 || box.height() < 8) {
        context.report_progress(1.0);
        return;
    }
    // The detection reads the brightness alone (detail::brightness_plane): the crop holds it, as
    // that function rounds it, in one channel, with the models of the other stars taken out for
    // every number of channels.
    Image crop = Image::uninitialized(box.width(), box.height(), 1);
    const auto target = crop.plane(0);
    for (std::size_t y = box.y0; y < box.y1; ++y) {
        if ((y & 63U) == 0) {
            check_cancel(context);
        }
        for (std::size_t x = box.x0; x < box.x1; ++x) {
            const std::size_t i = y * frame.width() + x;
            target[(y - box.y0) * box.width() + (x - box.x0)] =
                detail::float_result(frame.brightness(i));
        }
    }
    const detail::StarCandidates found =
        detail::find_star_candidates(crop, detail::StarDetectionSettings{}, context);
    // The region of the star itself: the one that holds the pixel at its centre.
    const auto own_x =
        static_cast<std::ptrdiff_t>(std::floor(star.x)) - static_cast<std::ptrdiff_t>(box.x0);
    const auto own_y =
        static_cast<std::ptrdiff_t>(std::floor(star.y)) - static_cast<std::ptrdiff_t>(box.y0);
    std::uint32_t own = 0;
    if (own_x >= 0 && own_y >= 0 && own_x < static_cast<std::ptrdiff_t>(box.width()) &&
        own_y < static_cast<std::ptrdiff_t>(box.height())) {
        own = found.labels[static_cast<std::size_t>(own_y) * box.width() +
                           static_cast<std::size_t>(own_x)];
    }
    std::vector<std::uint8_t> taken(found.parts.size(), 0);
    for (std::size_t k = 1; k < found.parts.size(); ++k) {
        const detail::StarCandidate& part = found.parts[k];
        if (k == own || !(part.star || part.compact || part.spike || part.attached)) {
            continue;
        }
        const double px = part.shape.x / part.shape.n + 0.5 + static_cast<double>(box.x0);
        const double py = part.shape.y / part.shape.n + 0.5 + static_cast<double>(box.y0);
        if (std::hypot(px - star.x, py - star.y) < star.core) {
            continue;
        }
        taken[k] = 1;
    }
    for (std::size_t i = 0; i < found.labels.size(); ++i) {
        if (taken[found.labels[i]] != 0) {
            mark(masks.flags[i], Flag::compact);
        }
    }
    for (std::size_t k = 1; k < found.parts.size(); ++k) {
        if (taken[k] == 0) {
            continue;
        }
        const detail::StarCandidate& part = found.parts[k];
        const double px = part.shape.x / part.shape.n + 0.5;
        const double py = part.shape.y / part.shape.n + 0.5;
        const double height = std::isfinite(part.peak) ? part.peak : star_noise_widths;
        const double radius =
            std::clamp(std::sqrt(static_cast<double>(part.area) / std::numbers::pi) +
                           1.5 * std::log2(std::max(1.0, height / star_noise_widths)) + 1.0,
                       2.5, 32.0);
        masks.keep(masks.neighbours, HaloNeighbour{.x = px + static_cast<double>(box.x0),
                                                   .y = py + static_cast<double>(box.y0),
                                                   .radius = radius});
        const Box disc = box_about(px, py, radius + 1.0, box.width(), box.height());
        for (std::size_t y = disc.y0; y < disc.y1; ++y) {
            for (std::size_t x = disc.x0; x < disc.x1; ++x) {
                if (distance(x, y, px, py) <= radius) {
                    mark(masks.flags[y * box.width() + x], Flag::compact);
                }
            }
        }
    }
}

/// The clipped pixels of the box (step 3): in each channel the samples within the flat-top share
/// of a top above the channel's median, where at least plateau_pixels samples lie there (a flat
/// top: a star's clipped core, its bleeding columns, clipped neighbours); a channel without a
/// range (all its samples alike) has none. The top is the channel's highest sample in the box
/// and, for a saturated star, the highest of the star's plateau, whichever gives the lower level
/// that holds enough samples: a single brighter sample elsewhere (a hot pixel) then leaves the
/// star's clipped samples found. They are marked themselves (Flag::clipped_sample, never changed)
/// and, grown by 2 pixels, left out of the measurement (Flag::clipped); their runs along the rows
/// go to the findings.
void mask_clipped(const Frame& frame, const Star& star, Masks& masks,
                  const ExecutionContext& context) {
    const Box& box = masks.box;
    std::vector<std::uint8_t> hit(box.count(), 0);
    // The median from at most about a million samples, on a grid.
    const auto step = static_cast<std::size_t>(
        std::max(1.0, std::floor(std::sqrt(static_cast<double>(box.count()) / 1048576.0))));
    const auto each = [&](const auto& visit) {
        for (std::size_t y = box.y0; y < box.y1; ++y) {
            if ((y & 63U) == 0) {
                check_cancel(context);
            }
            for (std::size_t x = box.x0; x < box.x1; ++x) {
                visit(x, y);
            }
        }
    };
    std::vector<double> values;
    for (std::size_t c = 0; c < frame.channels(); ++c) {
        values.clear();
        double top = -std::numeric_limits<double>::infinity();
        each([&](std::size_t x, std::size_t y) {
            const float v = frame.sample(c, y * frame.width() + x);
            if (std::isfinite(v)) {
                top = std::max(top, static_cast<double>(v));
                if (x % step == 0 && y % step == 0) {
                    values.push_back(v);
                }
            }
        });
        const double median = median_of(values);
        std::vector<double> tops{top};
        if (star.found && star.saturated) {
            // The highest sample of the star's plateau (and a pixel around it).
            const double radius = star.plateau_radius + 1.5;
            double plateau_top = -std::numeric_limits<double>::infinity();
            const auto from = [](double v) {
                return static_cast<std::size_t>(std::max(0.0, std::floor(v)));
            };
            for (std::size_t y = std::max(box.y0, from(star.y - radius));
                 y < std::min(box.y1, from(star.y + radius) + 1); ++y) {
                for (std::size_t x = std::max(box.x0, from(star.x - radius));
                     x < std::min(box.x1, from(star.x + radius) + 1); ++x) {
                    const float v = frame.sample(c, y * frame.width() + x);
                    if (std::isfinite(v) && distance(x, y, star.x, star.y) <= radius) {
                        plateau_top = std::max(plateau_top, static_cast<double>(v));
                    }
                }
            }
            tops.push_back(plateau_top);
        }
        double level = std::numeric_limits<double>::infinity();
        for (const double t : tops) {
            if (!(t > median)) {
                continue;
            }
            const double candidate = t - plateau_share * (t - median);
            if (!(candidate < level)) {
                continue;
            }
            std::size_t at_top = 0;
            each([&](std::size_t x, std::size_t y) {
                at_top += frame.sample(c, y * frame.width() + x) >= candidate ? 1U : 0U;
            });
            if (at_top >= plateau_pixels) {
                level = candidate;
            }
        }
        if (!std::isfinite(level)) {
            continue;
        }
        each([&](std::size_t x, std::size_t y) {
            if (frame.sample(c, y * frame.width() + x) >= level) {
                hit[(y - box.y0) * box.width() + (x - box.x0)] = 1;
            }
        });
    }
    for (std::size_t y = 0; y < box.height(); ++y) {
        if ((y & 63U) == 0) {
            check_cancel(context);
        }
        for (std::size_t x = 0; x < box.width(); ++x) {
            if (hit[y * box.width() + x] == 0) {
                continue;
            }
            mark(masks.flags[y * box.width() + x], Flag::clipped_sample);
            if (x == 0 || hit[y * box.width() + x - 1] == 0) {
                std::size_t end = x + 1;
                while (end < box.width() && hit[y * box.width() + end] != 0) {
                    ++end;
                }
                masks.keep(masks.clipped,
                           HaloRun{.y = box.y0 + y, .x_begin = box.x0 + x, .x_end = box.x0 + end});
            }
            for (std::size_t yy = y >= 2 ? y - 2 : 0; yy <= std::min(y + 2, box.height() - 1);
                 ++yy) {
                for (std::size_t xx = x >= 2 ? x - 2 : 0; xx <= std::min(x + 2, box.width() - 1);
                     ++xx) {
                    mark(masks.flags[yy * box.width() + xx], Flag::clipped);
                }
            }
        }
    }
}

/// The spokes about the star (step 3): spikes and bleeding columns, as angle bins whose median
/// difference to the radial profile, in noise widths, stands out from the bins around.
void mask_spokes(const Frame& frame, const Star& star, double reach, Masks& masks,
                 const ExecutionContext& context) {
    const Box& box = masks.box;
    const Rings rings = gather_rings(
        frame, box, star.x, star.y, ring_edges(core_ramp * star.core, reach),
        [&](std::size_t x, std::size_t y) { return masks.measured(x, y); }, context);
    const Plane plane{
        .channel = frame.channels(), .background = {}, .cx = 0.0, .cy = 0.0, .scale = 1.0};
    const std::vector<RingStatistics> stats =
        ring_statistics(frame, rings, plane, false, context.part(0.0, 0.8));
    std::vector<double> radii;
    std::vector<double> medians;
    std::vector<double> noises;
    for (const RingStatistics& s : stats) {
        if (s.measured() && s.noise > 0.0) {
            radii.push_back(s.radius);
            medians.push_back(s.median);
            noises.push_back(s.noise);
        }
    }
    if (radii.size() < 2) {
        return;
    }
    const auto bin_of = [](double dx, double dy) {
        double angle = std::atan2(dy, dx) / (2.0 * std::numbers::pi);
        if (angle < 0.0) {
            angle += 1.0;
        }
        return std::min(static_cast<std::size_t>(angle * static_cast<double>(angle_bins)),
                        angle_bins - 1);
    };
    std::vector<std::vector<double>> bins(angle_bins);
    for (std::size_t k = 0; k < rings.count(); ++k) {
        for (const std::size_t i : rings.ring(k)) {
            const std::size_t x = i % frame.width();
            const std::size_t y = i / frame.width();
            const double dx = static_cast<double>(x) + 0.5 - star.x;
            const double dy = static_cast<double>(y) + 0.5 - star.y;
            const double r = std::hypot(dx, dy);
            const double z = (frame.brightness(i) - interpolate(radii, medians, r)) /
                             interpolate(radii, noises, r);
            bins[bin_of(dx, dy)].push_back(z);
        }
    }
    check_cancel(context);
    std::vector<double> level(angle_bins, std::numeric_limits<double>::quiet_NaN());
    for (std::size_t b = 0; b < angle_bins; ++b) {
        if (bins[b].size() >= 5) {
            level[b] = median_of(bins[b]);
        }
    }
    std::vector<double> deviation(angle_bins, std::numeric_limits<double>::quiet_NaN());
    std::vector<double> window;
    for (std::size_t b = 0; b < angle_bins; ++b) {
        if (!std::isfinite(level[b])) {
            continue;
        }
        window.clear();
        for (std::size_t j = 0; j < angle_window; ++j) {
            const double v = level[(b + angle_bins + j - angle_window / 2) % angle_bins];
            if (std::isfinite(v)) {
                window.push_back(v);
            }
        }
        deviation[b] = level[b] - median_of(window);
    }
    std::vector<double> spread;
    for (const double d : deviation) {
        if (std::isfinite(d)) {
            spread.push_back(d);
        }
    }
    if (spread.size() < angle_window) {
        return;
    }
    const double centre = median_of(spread);
    for (double& d : spread) {
        d = std::abs(d - centre);
    }
    const double scatter = 1.4826 * median_of(spread);
    if (!(scatter > 0.0)) {
        return;
    }
    std::vector<std::uint8_t> spoke_bins(angle_bins, 0);
    for (std::size_t b = 0; b < angle_bins; ++b) {
        if (std::isfinite(deviation[b]) && deviation[b] > spoke_level * scatter) {
            for (std::size_t j = 0; j <= 2 * spoke_widening; ++j) {
                spoke_bins[(b + angle_bins + j - spoke_widening) % angle_bins] = 1;
            }
        }
    }
    // The spokes as runs of bins, for the findings; a run across angle 0 ends beyond 360 degrees.
    if (std::find(spoke_bins.begin(), spoke_bins.end(), 0) != spoke_bins.end()) {
        std::size_t first = 0;
        while (spoke_bins[first] != 0) {
            ++first;
        }
        constexpr double bin_degrees = 360.0 / static_cast<double>(angle_bins);
        for (std::size_t j = 1; j <= angle_bins; ++j) {
            const std::size_t b = (first + j) % angle_bins;
            if (spoke_bins[b] == 0 || spoke_bins[(b + angle_bins - 1) % angle_bins] != 0) {
                continue;
            }
            std::size_t width = 0;
            while (spoke_bins[(b + width) % angle_bins] != 0) {
                ++width;
            }
            const double from = static_cast<double>(b) * bin_degrees;
            masks.spokes.push_back(
                HaloSpoke{.from = from, .to = from + static_cast<double>(width) * bin_degrees});
        }
    } else {
        masks.spokes.push_back(HaloSpoke{.from = 0.0, .to = 360.0});
    }
    for (std::size_t y = box.y0; y < box.y1; ++y) {
        if ((y & 63U) == 0) {
            check_cancel(context);
        }
        for (std::size_t x = box.x0; x < box.x1; ++x) {
            const double dx = static_cast<double>(x) + 0.5 - star.x;
            const double dy = static_cast<double>(y) + 0.5 - star.y;
            if (std::hypot(dx, dy) >= 0.5 * star.core && spoke_bins[bin_of(dx, dy)] != 0) {
                mark(masks.flags[(y - box.y0) * box.width() + (x - box.x0)], Flag::spoke);
            }
        }
    }
}

// --- Step 4: the free halo centre ---------------------------------------------------------------

/// The centre of the halo within bound of the star (step 4): the trial centre about which the
/// medians of 16 sectors of each ring scatter least about the ring's median, in noise widths.
std::pair<double, double> free_centre(const Frame& frame, const Star& star, double reach,
                                      double bound, const Masks& masks,
                                      const ExecutionContext& context) {
    const double inner = core_ramp * star.core;
    const double outer = std::min(reach, std::max(4.0 * star.core, 0.5 * reach));
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    if (outer <= inner + 2.0) {
        return {star.x, star.y};
    }
    struct Pixel {
        float x;
        float y;
        float value;
    };
    std::vector<Pixel> pixels;
    const Box& box = masks.box;
    for (std::size_t y = box.y0; y < box.y1; ++y) {
        if ((y & 63U) == 0) {
            check_cancel(context);
        }
        for (std::size_t x = box.x0; x < box.x1; ++x) {
            const double r = distance(x, y, star.x, star.y);
            if (r >= inner - bound && r <= outer + bound && sampled(x, y, r) &&
                masks.measured(x, y)) {
                pixels.push_back({static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F,
                                  static_cast<float>(frame.brightness(y * frame.width() + x))});
            }
        }
    }
    // The noise of a pixel by radius, about the star.
    const Rings rings = gather_rings(
        frame, box, star.x, star.y, ring_edges(inner, outer),
        [&](std::size_t x, std::size_t y) { return masks.measured(x, y); }, context);
    const Plane plane{
        .channel = frame.channels(), .background = {}, .cx = 0.0, .cy = 0.0, .scale = 1.0};
    const std::vector<RingStatistics> stats = ring_statistics(frame, rings, plane, false, quiet);
    std::vector<double> radii;
    std::vector<double> noises;
    for (const RingStatistics& s : stats) {
        if (s.measured() && s.noise > 0.0) {
            radii.push_back(s.radius);
            noises.push_back(s.noise);
        }
    }
    if (radii.empty() || pixels.empty()) {
        return {star.x, star.y};
    }
    const std::vector<double> edges = ring_edges(inner, outer);
    const std::size_t ring_count = edges.size() - 1;
    std::vector<double> ring_noise(ring_count);
    for (std::size_t k = 0; k < ring_count; ++k) {
        ring_noise[k] = interpolate(radii, noises, 0.5 * (edges[k] + edges[k + 1]));
    }
    // The buckets of a trial, one set per slot of the loop over the trials: as many trials run
    // at once as trial_memory allows.
    using Buckets = std::vector<std::vector<float>>;
    const auto scatter = [&](double cx, double cy, Buckets& buckets) {
        buckets.resize(ring_count * sectors);
        for (std::vector<float>& bucket : buckets) {
            bucket.clear();
        }
        for (const Pixel& p : pixels) {
            const double dx = static_cast<double>(p.x) - cx;
            const double dy = static_cast<double>(p.y) - cy;
            const std::optional<std::size_t> k = ring_of(edges, std::hypot(dx, dy));
            if (!k) {
                continue;
            }
            double angle = std::atan2(dy, dx) / (2.0 * std::numbers::pi);
            if (angle < 0.0) {
                angle += 1.0;
            }
            const auto s = std::min(static_cast<std::size_t>(angle * static_cast<double>(sectors)),
                                    sectors - 1);
            buckets[*k * sectors + s].push_back(p.value);
        }
        double sum = 0.0;
        std::size_t used = 0;
        std::vector<double> all;
        std::vector<double> sector_medians;
        std::vector<double> values;
        for (std::size_t k = 0; k < ring_count; ++k) {
            if (!(ring_noise[k] > 0.0)) {
                continue;
            }
            all.clear();
            sector_medians.clear();
            for (std::size_t s = 0; s < sectors; ++s) {
                const std::vector<float>& bucket = buckets[k * sectors + s];
                all.insert(all.end(), bucket.begin(), bucket.end());
                if (bucket.size() >= 5) {
                    values.assign(bucket.begin(), bucket.end());
                    sector_medians.push_back(median_of(values));
                }
            }
            if (sector_medians.size() < sectors / 2) {
                continue;
            }
            const double ring_median = median_of(all);
            for (const double m : sector_medians) {
                const double z = (m - ring_median) / ring_noise[k];
                sum += z * z;
                ++used;
            }
        }
        return used < 8 ? std::numeric_limits<double>::infinity() : sum / static_cast<double>(used);
    };
    double best_x = star.x;
    double best_y = star.y;
    const auto search = [&](double base_x, double base_y, double span, double step) {
        std::vector<std::pair<double, double>> trials;
        const auto steps = static_cast<int>(std::floor(span / step + 1e-9));
        for (int j = -steps; j <= steps; ++j) {
            for (int i = -steps; i <= steps; ++i) {
                const double x = base_x + i * step;
                const double y = base_y + j * step;
                if (std::hypot(x - star.x, y - star.y) <= bound + 1e-9) {
                    trials.emplace_back(x, y);
                }
            }
        }
        std::vector<double> values(trials.size(), std::numeric_limits<double>::infinity());
        ExecutionContext bounded = quiet;
        bounded.thread_limit = static_cast<unsigned>(std::clamp<std::size_t>(
            trial_memory / std::max<std::size_t>(1, pixels.size() * sizeof(float)), 1,
            quiet.thread_count()));
        std::vector<Buckets> slots(detail::parallel_slot_count(trials.size(), 1, bounded));
        detail::parallel_for_slots(
            trials.size(), 1, bounded, [&](std::size_t slot, std::size_t begin, std::size_t end) {
                for (std::size_t t = begin; t < end; ++t) {
                    values[t] = scatter(trials[t].first, trials[t].second, slots[slot]);
                }
            });
        double best = std::numeric_limits<double>::infinity();
        for (std::size_t t = 0; t < trials.size(); ++t) {
            if (values[t] < best) {
                best = values[t];
                best_x = trials[t].first;
                best_y = trials[t].second;
            }
        }
    };
    search(star.x, star.y, bound, std::max(1.0, bound / 6.0));
    context.report_progress(0.4);
    search(best_x, best_y, std::max(1.0, bound / 6.0), 0.5);
    context.report_progress(0.7);
    search(best_x, best_y, 0.5, 0.125);
    context.report_progress(1.0);
    return {best_x, best_y};
}

// --- Step 5: the background plane ----------------------------------------------------------------

struct Background {
    bool ok = false;
    std::array<double, 3> plane{};
    double noise = 0.0;
    /// The lower envelope of the background: the cap quantile of the residuals to the plane plus
    /// the noise widths of the cap.
    double envelope = 0.0;
    /// The width of the background about the plane, noise and structure together: 1.4826 times
    /// the MAD of the residuals, at least the noise.
    double width = 0.0;
    /// The share of the pixels that lie more than below_noise_widths widths below the plane.
    double below = 0.0;
};

/// The width of the sorted residuals of a background (Background::width), and the share below.
void describe_background(Background& background, std::vector<double>& sorted) {
    const double centre = sorted_quantile(sorted, 0.5);
    std::vector<double> deviations(sorted.size());
    for (std::size_t k = 0; k < sorted.size(); ++k) {
        deviations[k] = std::abs(sorted[k] - centre);
    }
    background.width = std::max(background.noise, 1.4826 * median_of(deviations));
    background.envelope =
        sorted_quantile(sorted, cap_quantile) + cap_noise_widths * background.noise;
    background.below = share_below(sorted, -below_noise_widths * background.width);
}

/// The background plane of a channel (step 5): a + b u + c v with u, v the offsets from the halo
/// centre over the reach, fitted by least squares with Tukey's biweight (c = 4.685 robust widths,
/// the width 1.4826 times the MAD of the residuals) to the measured pixels from the reach to 1.25
/// times it; a constant (the median) for fewer than 30 pixels.
Background fit_background(const Frame& frame, std::size_t channel, const Masks& masks, double hx,
                          double hy, double reach, const ExecutionContext& context) {
    Background result;
    struct Sample {
        double u;
        double v;
        double value;
    };
    std::vector<Sample> samples;
    std::vector<double> fines;
    const Box& box = masks.box;
    for (std::size_t y = box.y0; y < box.y1; ++y) {
        if ((y & 63U) == 0) {
            check_cancel(context);
        }
        for (std::size_t x = box.x0; x < box.x1; ++x) {
            const double r = distance(x, y, hx, hy);
            if (r < reach || r > background_ring * reach || !sampled(x, y, r) ||
                (masks.at(x, y) & static_cast<std::uint8_t>(~Flag::in_core)) != 0) {
                continue;
            }
            const std::size_t i = y * frame.width() + x;
            samples.push_back({(static_cast<double>(x) + 0.5 - hx) / reach,
                               (static_cast<double>(y) + 0.5 - hy) / reach,
                               frame.value_of(channel, i)});
            const double f = frame.fine(channel, x, y);
            if (std::isfinite(f)) {
                fines.push_back(std::abs(f));
            }
        }
    }
    if (samples.size() < 3) {
        return result;
    }
    result.ok = true;
    result.noise = fines.empty() ? 0.0 : fine_noise_factor * median_of(fines);
    std::vector<double> values;
    for (const Sample& s : samples) {
        values.push_back(s.value);
    }
    result.plane = {median_of(values), 0.0, 0.0};
    if (samples.size() < 30) {
        for (double& v : values) {
            v -= result.plane[0];
        }
        std::sort(values.begin(), values.end());
        describe_background(result, values);
        return result;
    }
    std::vector<double> weights(samples.size(), 1.0);
    std::vector<double> residuals(samples.size());
    for (int round = 0; round < 10; ++round) {
        check_cancel(context);
        std::array<double, 9> normal{};
        std::array<double, 3> right{};
        for (std::size_t k = 0; k < samples.size(); ++k) {
            const std::array<double, 3> basis{1.0, samples[k].u, samples[k].v};
            for (std::size_t r = 0; r < 3; ++r) {
                right[r] += weights[k] * basis[r] * samples[k].value;
                for (std::size_t c = 0; c < 3; ++c) {
                    normal[r * 3 + c] += weights[k] * basis[r] * basis[c];
                }
            }
        }
        if (!detail::solve_linear<3>(normal, right)) {
            break;
        }
        result.plane = right;
        for (std::size_t k = 0; k < samples.size(); ++k) {
            residuals[k] =
                samples[k].value - (right[0] + right[1] * samples[k].u + right[2] * samples[k].v);
        }
        std::vector<double> deviations = residuals;
        const double centre = median_of(deviations);
        for (std::size_t k = 0; k < samples.size(); ++k) {
            deviations[k] = std::abs(residuals[k] - centre);
        }
        const double width = 1.4826 * median_of(deviations);
        if (!(width > 0.0)) {
            break;
        }
        for (std::size_t k = 0; k < samples.size(); ++k) {
            const double t = residuals[k] / (4.685 * width);
            weights[k] = std::abs(t) < 1.0 ? (1.0 - t * t) * (1.0 - t * t) : 0.0;
        }
    }
    for (std::size_t k = 0; k < samples.size(); ++k) {
        residuals[k] = samples[k].value - (result.plane[0] + result.plane[1] * samples[k].u +
                                           result.plane[2] * samples[k].v);
    }
    std::sort(residuals.begin(), residuals.end());
    describe_background(result, residuals);
    return result;
}

// --- Step 5b: the reflection disc ----------------------------------------------------------------

/// The fit of the disc keeps at most this many pixels, and its search at most search_pixels of
/// them, one in m beyond by a hash of the position (thinned) with a salt of each.
constexpr std::size_t disc_pixels = 150000;
constexpr std::size_t search_pixels = 50000;
constexpr std::uint64_t fit_salt = 0x9e3779b97f4a7c15ULL;
constexpr std::uint64_t search_salt = 0xc2b2ae3d27d4eb4fULL;
/// The widths of the windows of the edge filter, in rings of one pixel, and the steps each is
/// judged against: those within this many widths on either side.
constexpr std::array<std::size_t, 2> edge_windows{3, 6};
constexpr std::size_t edge_neighbourhood = 8;
/// The search steps on a grid of this share of the bound, at least a pixel, then on one a quarter
/// as fine, at least half a pixel.
constexpr double disc_grid_share = 1.0 / 8.0;
/// The search leaves out the pixels within this many times the core's ramp of the star, where
/// the wing is steepest and its preliminary fit least sure.
constexpr double disc_core_share = 1.5;
/// The fit takes the pixels out to the outer radius plus this share of it, at least
/// disc_margin pixels.
constexpr double disc_margin_share = 0.3;
constexpr double disc_margin = 16.0;
/// The softness of the edge: its start for each window of the filter, and its least and most.
constexpr double least_softness = 0.5;
constexpr double most_softness = 20.0;
/// The least outer radius, in pixels.
constexpr double least_disc = 4.0;
/// The scale of the soft L1 loss of the joint fit, in noise widths, as in the study; its rounds
/// of weights, the iterations in each, the least share of the cost an iteration must gain, and
/// the most pixels it takes (thinned with a salt of its own).
constexpr double disc_loss_scale = 2.0;
constexpr int disc_fit_rounds = 5;
constexpr int disc_fit_iterations = 30;
constexpr double disc_fit_gain = 1e-7;
constexpr std::size_t fitted_pixels = 30000;
constexpr std::uint64_t fitted_salt = 0x165667b19e3779f9ULL;
/// The step of the search from which the disc is fitted, in widths of the steps about it.
constexpr double disc_search_level = 4.0;
/// The sectors of the edge test, and the fewest that must be measured.
constexpr std::size_t disc_sectors = 8;
constexpr std::size_t disc_least_sectors = 5;
/// The lower quartile of the sectors' heights must reach this share of their median for the
/// edge test to count in full.
constexpr double edge_agreement = 0.5;
/// A hole's edge must step down by at least this share of the outer edge's step up, and its fit
/// lower the loss by this much per channel.
constexpr double hole_share = 0.5;
constexpr double hole_gain = 25.0;
/// The widths of the median of n values from a distribution of the given scatter: sqrt(pi / 2)
/// scatters over sqrt(n) for Gaussian values.
constexpr double median_error_factor = 1.2533;

/// Whether a pixel is one of one in m kept (m of 1 keeps every pixel): by a hash of its position
/// and a salt, another than that of sampled, so that the choices do not fall on each other.
bool thinned(std::size_t x, std::size_t y, std::size_t m, std::uint64_t salt) {
    if (m <= 1) {
        return true;
    }
    std::uint64_t h = (static_cast<std::uint64_t>(y) << 32U) ^ static_cast<std::uint64_t>(x) ^ salt;
    h = (h ^ (h >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    h = (h ^ (h >> 27U)) * 0x94d049bb133111ebULL;
    h ^= h >> 31U;
    return h % m == 0;
}

/// The pixels the disc is sought and fitted on: those from the halo's centre to the reach
/// (sampled, thinned to at most disc_pixels), whether each is measured (not masked, outside the
/// core's ramp) and per channel its value less the background plane and the noise of its ring.
struct DiscPixels {
    std::size_t channels = 0;
    std::vector<double> x;
    std::vector<double> y;
    /// The distances from the halo's centre and from the star's.
    std::vector<double> r;
    std::vector<double> r_star;
    std::vector<std::uint8_t> measured;
    /// Per pixel, channel after channel.
    std::vector<double> value;
    std::vector<double> noise;

    [[nodiscard]] std::size_t size() const noexcept { return x.size(); }
};

/// The steps of a profile at the edges of rings of one pixel about a centre (step 5b).
struct EdgeProfile {
    /// Per window of edge_windows, per radius: how far the step there stands out (NaN where
    /// it is not judged).
    std::array<std::vector<double>, edge_windows.size()> z;
    /// The outer edge: the step that stands out most between the least and the most radius,
    /// its radius and window (an index into edge_windows).
    double score = -std::numeric_limits<double>::infinity();
    std::size_t radius = 0;
    std::size_t window = 0;
};

/// The working memory of one edge profile.
struct EdgeBuffers {
    std::vector<std::uint32_t> bins;
    std::vector<std::size_t> total;
    std::vector<std::size_t> counts;
    std::vector<std::size_t> offsets;
    std::vector<std::size_t> next;
    std::vector<double> values;
    std::vector<double> medians;
    std::vector<double> errors;
    std::vector<double> local;
    std::vector<double> scratch;
};

/// The median and the scatter (1.4826 times the MAD) of values, with scratch as working memory.
std::pair<double, double> median_and_scatter(std::span<const double> values,
                                             std::vector<double>& scratch) {
    scratch.assign(values.begin(), values.end());
    const double median = median_of(scratch);
    scratch.clear();
    for (const double v : values) {
        scratch.push_back(std::abs(v - median));
    }
    return {median, 1.4826 * median_of(scratch)};
}

/// The edge profile of signal (one value per pixel) about (cx, cy): the median of each ring of
/// one pixel that holds at least least_ring_pixels measured pixels and at least half of its
/// pixels measured, with its error from the ring's scatter; then at each radius s and for each
/// window width L the step 1.5 (I1 - O1) - 0.5 (I2 - O2) of the means of the rings
/// s - L .. s - 1 (I1), s .. s + L - 1 (O1) and the windows of L beyond them (I2 inside, O2
/// outside), which is the height of a sharp step at s and 0 for a profile that changes linearly,
/// over its error; less the median of those within edge_neighbourhood windows on either side and
/// over their scatter where that exceeds 1, so that structure that moves the rings' medians more
/// than their noise does widens the measure.
EdgeProfile edge_profile(const DiscPixels& pixels, const std::vector<double>& signal, double cx,
                         double cy, double least, double most, EdgeBuffers& b) {
    EdgeProfile profile;
    const std::size_t n = pixels.size();
    b.bins.resize(n);
    std::size_t rings = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const auto k = static_cast<std::uint32_t>(std::hypot(pixels.x[i] - cx, pixels.y[i] - cy));
        b.bins[i] = k;
        rings = std::max<std::size_t>(rings, k + 1);
    }
    b.total.assign(rings, 0);
    b.counts.assign(rings, 0);
    for (std::size_t i = 0; i < n; ++i) {
        ++b.total[b.bins[i]];
        b.counts[b.bins[i]] += pixels.measured[i];
    }
    b.offsets.assign(rings + 1, 0);
    for (std::size_t k = 0; k < rings; ++k) {
        b.offsets[k + 1] = b.offsets[k] + b.counts[k];
    }
    b.values.resize(b.offsets.back());
    b.next.assign(b.offsets.begin(), b.offsets.end() - 1);
    for (std::size_t i = 0; i < n; ++i) {
        if (pixels.measured[i] != 0) {
            b.values[b.next[b.bins[i]]++] = signal[i];
        }
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    b.medians.assign(rings, nan);
    b.errors.assign(rings, nan);
    for (std::size_t k = 0; k < rings; ++k) {
        const std::size_t count = b.counts[k];
        if (count < least_ring_pixels || 2 * count < b.total[k]) {
            continue;
        }
        const auto ring = std::span<const double>(b.values).subspan(b.offsets[k], count);
        const auto [median, scatter] = median_and_scatter(ring, b.scratch);
        b.medians[k] = median;
        b.errors[k] =
            std::max(median_error_factor * scatter / std::sqrt(static_cast<double>(count)), 1e-9);
    }
    for (std::size_t w = 0; w < edge_windows.size(); ++w) {
        const std::size_t width = edge_windows[w];
        std::vector<double>& z = profile.z[w];
        z.assign(rings + 1, nan);
        const auto window = [&](std::size_t from, double& mean, double& variance) {
            mean = 0.0;
            variance = 0.0;
            for (std::size_t k = from; k < from + width; ++k) {
                if (!std::isfinite(b.medians[k])) {
                    return false;
                }
                mean += b.medians[k];
                variance += b.errors[k] * b.errors[k];
            }
            const auto l = static_cast<double>(width);
            mean /= l;
            variance /= l * l;
            return true;
        };
        for (std::size_t s = 2 * width; s + 2 * width <= rings; ++s) {
            double i2 = 0.0;
            double i1 = 0.0;
            double o1 = 0.0;
            double o2 = 0.0;
            double v_i2 = 0.0;
            double v_i1 = 0.0;
            double v_o1 = 0.0;
            double v_o2 = 0.0;
            if (!window(s - 2 * width, i2, v_i2) || !window(s - width, i1, v_i1) ||
                !window(s, o1, v_o1) || !window(s + width, o2, v_o2)) {
                continue;
            }
            const double step = 1.5 * (i1 - o1) - 0.5 * (i2 - o2);
            const double variance = 2.25 * (v_i1 + v_o1) + 0.25 * (v_i2 + v_o2);
            z[s] = step / std::sqrt(variance);
        }
        // Each step against those about it: less their median and over their scatter where that
        // exceeds 1, within edge_neighbourhood windows on either side, so that a profile the
        // preliminary wing leaves curved, or structure, does not stand out as an edge.
        const std::size_t reach_of = edge_neighbourhood * width;
        std::vector<double>& local = b.local;
        local.assign(z.size(), nan);
        std::vector<double> about;
        for (std::size_t s = 0; s < z.size(); ++s) {
            if (!std::isfinite(z[s])) {
                continue;
            }
            about.clear();
            for (std::size_t t = s >= reach_of ? s - reach_of : 0;
                 t <= std::min(s + reach_of, z.size() - 1); ++t) {
                if (std::isfinite(z[t])) {
                    about.push_back(z[t]);
                }
            }
            if (about.size() < 2 * width) {
                continue;
            }
            const auto [centre, scatter] = median_and_scatter(about, b.scratch);
            local[s] = (z[s] - centre) / std::max(1.0, scatter);
        }
        z = local;
        for (std::size_t s = 0; s < z.size(); ++s) {
            const auto radius = static_cast<double>(s);
            if (std::isfinite(z[s]) && radius >= least && radius <= most && z[s] > profile.score) {
                profile.score = z[s];
                profile.radius = s;
                profile.window = w;
            }
        }
    }
    return profile;
}

/// What the disc option found (step 5b).
struct DiscResult {
    bool edge_found = false;
    bool found = false;
    bool at_bound = false;
    bool at_limit = false;
    double edge = std::numeric_limits<double>::quiet_NaN();
    /// The disc as fitted, with the amplitude of each channel as subtracted (0 where none).
    Disc disc;
    std::vector<double> fitted;
    std::vector<double> significance;
};

/// The joint fit of the halo's wing and the disc on the pixels about the disc (step 5b): per
/// channel c and pixel i the model A_c W(r_i) + D_c P(q_i) + k_c, W the shape
/// (1 + (r / r0)^2)^(-alpha / 2) about the halo's centre, P the disc's shape, k a constant; the
/// geometry (the disc's centre, radii and softness, r0 and alpha) shared by the channels and
/// fitted by Levenberg-Marquardt on the residuals in noise widths with the soft L1 loss (by
/// iteratively reweighted least squares), the amplitudes and constants of each channel solved
/// for each geometry (variable projection, with the Jacobian of L. Kaufman 1975).
class DiscFit {
  public:
    /// The parameters: the disc's centre, outer and inner radius, softness, ln r0 and alpha.
    using Geometry = std::array<double, 7>;

    DiscFit(const DiscPixels& pixels, std::vector<std::size_t> taken, double hx, double hy,
            bool hole)
        : pixels_(pixels), taken_(std::move(taken)), hx_(hx), hy_(hy), hole_(hole),
          channels_(pixels.channels) {
        robust_.assign(taken_.size() * channels_, 1.0);
    }

    /// The limits of the geometry: the centre within bound of start, the outer radius at most
    /// the largest the reach allows less the centre's distance from the halo's.
    void set_limits(double start_x, double start_y, double bound, double largest, double reach) {
        start_x_ = start_x;
        start_y_ = start_y;
        bound_ = bound;
        largest_ = largest;
        reach_ = reach;
    }

    [[nodiscard]] double largest_outer(const Geometry& g) const {
        return std::max(least_disc, largest_ - std::hypot(g[0] - hx_, g[1] - hy_));
    }

    void clamp(Geometry& g) const {
        const double dx = g[0] - start_x_;
        const double dy = g[1] - start_y_;
        const double d = std::hypot(dx, dy);
        if (d > bound_) {
            g[0] = start_x_ + dx * bound_ / d;
            g[1] = start_y_ + dy * bound_ / d;
        }
        g[4] = std::clamp(g[4], least_softness, most_softness);
        g[2] = std::clamp(g[2], least_disc, largest_outer(g));
        g[4] = std::min(g[4], std::max(least_softness, g[2] / 4.0));
        g[3] = hole_ ? std::clamp(g[3], g[4], std::max(g[4], g[2] - 3.0 * g[4])) : 0.0;
        g[5] = std::clamp(g[5], std::log(0.3), std::log(std::max(4.0 * reach_, 1.0)));
        g[6] = std::clamp(g[6], 0.3, 8.0);
    }

    /// The shapes at a pixel, and with derivative their derivatives by the geometry.
    void shapes(const Geometry& g, std::size_t i, double& wing, double& disc,
                std::array<double, 7>* derivative) const {
        const double r0 = std::exp(g[5]);
        const double u = (pixels_.r[i] / r0) * (pixels_.r[i] / r0);
        const double gr = 1.0 + u;
        wing = std::exp(-0.5 * g[6] * std::log(gr));
        const double qx = pixels_.x[i] - g[0];
        const double qy = pixels_.y[i] - g[1];
        const double q = std::hypot(qx, qy);
        const double t1 = std::tanh((q - g[2]) / g[4]);
        disc = 0.5 * (1.0 - t1);
        double t2 = 0.0;
        if (hole_) {
            t2 = std::tanh((q - g[3]) / g[4]);
            disc -= 0.5 * (1.0 - t2);
        }
        if (derivative == nullptr) {
            return;
        }
        std::array<double, 7>& d = *derivative;
        const double s1 = 0.5 * (1.0 - t1 * t1) / g[4];
        const double s2 = hole_ ? 0.5 * (1.0 - t2 * t2) / g[4] : 0.0;
        const double by_q = -s1 + s2;
        d[0] = q > 0.0 ? by_q * -qx / q : 0.0;
        d[1] = q > 0.0 ? by_q * -qy / q : 0.0;
        d[2] = s1;
        d[3] = -s2;
        d[4] = (s1 * (q - g[2]) - (hole_ ? s2 * (q - g[3]) : 0.0)) / g[4];
        d[5] = wing * g[6] * u / gr;
        d[6] = -0.5 * wing * std::log(gr);
    }

    /// The amplitudes and constants of each channel for a geometry, with the robust weights as
    /// they are, and the weighted cost; false where a channel's system is singular.
    bool project(const Geometry& g, std::vector<std::array<double, 3>>& linear,
                 double& cost) const {
        const std::size_t n = taken_.size();
        std::vector<double> wings(n);
        std::vector<double> discs(n);
        for (std::size_t k = 0; k < n; ++k) {
            shapes(g, taken_[k], wings[k], discs[k], nullptr);
        }
        linear.assign(channels_, {});
        cost = 0.0;
        for (std::size_t c = 0; c < channels_; ++c) {
            std::array<double, 9> normal{};
            std::array<double, 3> right{};
            for (std::size_t k = 0; k < n; ++k) {
                const std::size_t i = taken_[k];
                const double sigma = pixels_.noise[i * channels_ + c];
                const double weight = robust_[k * channels_ + c] / (sigma * sigma);
                const std::array<double, 3> basis{wings[k], discs[k], 1.0};
                for (std::size_t a = 0; a < 3; ++a) {
                    right[a] += weight * basis[a] * pixels_.value[i * channels_ + c];
                    for (std::size_t b = 0; b < 3; ++b) {
                        normal[a * 3 + b] += weight * basis[a] * basis[b];
                    }
                }
            }
            if (!detail::solve_linear<3>(normal, right)) {
                return false;
            }
            linear[c] = right;
            for (std::size_t k = 0; k < n; ++k) {
                const std::size_t i = taken_[k];
                const double e = residual(i, c, wings[k], discs[k], right);
                cost += robust_[k * channels_ + c] * e * e;
            }
        }
        return std::isfinite(cost);
    }

    /// Fits the geometry from start; returns it with the amplitudes and constants of each channel.
    Geometry fit(Geometry g, std::vector<std::array<double, 3>>& linear,
                 const ExecutionContext& context) {
        clamp(g);
        const std::size_t n = taken_.size();
        for (int round = 0; round < disc_fit_rounds; ++round) {
            check_cancel(context);
            const Geometry before = g;
            double cost = 0.0;
            if (!project(g, linear, cost)) {
                break;
            }
            // The weights of the soft L1 loss at the residuals of the geometry as it stands.
            for (std::size_t k = 0; k < n; ++k) {
                double wing = 0.0;
                double disc = 0.0;
                shapes(g, taken_[k], wing, disc, nullptr);
                for (std::size_t c = 0; c < channels_; ++c) {
                    const double e =
                        residual(taken_[k], c, wing, disc, linear[c]) / disc_loss_scale;
                    robust_[k * channels_ + c] = 1.0 / std::sqrt(1.0 + e * e);
                }
            }
            if (!project(g, linear, cost)) {
                break;
            }
            double lambda = 1e-3;
            for (int iteration = 0; iteration < disc_fit_iterations; ++iteration) {
                std::array<double, 49> normal{};
                std::array<double, 7> gradient{};
                for (std::size_t k = 0; k < n; ++k) {
                    const std::size_t i = taken_[k];
                    double wing = 0.0;
                    double disc = 0.0;
                    std::array<double, 7> d{};
                    shapes(g, i, wing, disc, &d);
                    for (std::size_t c = 0; c < channels_; ++c) {
                        const double sigma = pixels_.noise[i * channels_ + c];
                        const double e = residual(i, c, wing, disc, linear[c]);
                        const double weight = robust_[k * channels_ + c];
                        std::array<double, 7> j{};
                        for (std::size_t p = 0; p < 5; ++p) {
                            j[p] = linear[c][1] * d[p] / sigma;
                        }
                        j[5] = linear[c][0] * d[5] / sigma;
                        j[6] = linear[c][0] * d[6] / sigma;
                        for (std::size_t a = 0; a < 7; ++a) {
                            const double wa = weight * j[a];
                            gradient[a] += wa * e;
                            for (std::size_t b = a; b < 7; ++b) {
                                normal[a * 7 + b] += wa * j[b];
                            }
                        }
                    }
                }
                for (std::size_t a = 0; a < 7; ++a) {
                    for (std::size_t b = 0; b < a; ++b) {
                        normal[a * 7 + b] = normal[b * 7 + a];
                    }
                }
                if (!hole_) {
                    // The inner radius is not fitted.
                    for (std::size_t a = 0; a < 7; ++a) {
                        normal[3 * 7 + a] = 0.0;
                        normal[a * 7 + 3] = 0.0;
                    }
                    normal[3 * 7 + 3] = 1.0;
                    gradient[3] = 0.0;
                }
                bool improved = false;
                for (int attempt = 0; attempt < 12; ++attempt) {
                    std::array<double, 49> damped = normal;
                    for (std::size_t a = 0; a < 7; ++a) {
                        damped[a * 7 + a] += lambda * std::max(normal[a * 7 + a], 1e-12);
                    }
                    std::array<double, 7> step = gradient;
                    if (!detail::solve_linear<7>(damped, step)) {
                        lambda *= 10.0;
                        continue;
                    }
                    Geometry trial = g;
                    for (std::size_t a = 0; a < 7; ++a) {
                        trial[a] -= step[a];
                    }
                    clamp(trial);
                    std::vector<std::array<double, 3>> trial_linear;
                    double trial_cost = 0.0;
                    if (project(trial, trial_linear, trial_cost) && trial_cost < cost) {
                        const double gain = cost - trial_cost;
                        g = trial;
                        linear = std::move(trial_linear);
                        cost = trial_cost;
                        lambda = std::max(lambda / 3.0, 1e-12);
                        improved = gain > disc_fit_gain * cost;
                        break;
                    }
                    lambda *= 4.0;
                }
                if (!improved) {
                    break;
                }
            }
            // The weights have settled once the geometry moves by less than a hundredth of a
            // pixel in a round.
            double moved = 0.0;
            for (std::size_t a = 0; a < 5; ++a) {
                moved = std::max(moved, std::abs(g[a] - before[a]));
            }
            if (round > 0 && moved < 0.01) {
                break;
            }
        }
        double cost = 0.0;
        project(g, linear, cost);
        return g;
    }

    /// The soft L1 loss of a geometry and its amplitudes and constants.
    [[nodiscard]] double loss(const Geometry& g,
                              const std::vector<std::array<double, 3>>& linear) const {
        double sum = 0.0;
        for (const std::size_t i : taken_) {
            double wing = 0.0;
            double disc = 0.0;
            shapes(g, i, wing, disc, nullptr);
            for (std::size_t c = 0; c < channels_ && c < linear.size(); ++c) {
                const double e = residual(i, c, wing, disc, linear[c]) / disc_loss_scale;
                sum += 2.0 * (std::sqrt(1.0 + e * e) - 1.0);
            }
        }
        return sum;
    }

  private:
    [[nodiscard]] double residual(std::size_t i, std::size_t c, double wing, double disc,
                                  const std::array<double, 3>& linear) const {
        return (linear[0] * wing + linear[1] * disc + linear[2] -
                pixels_.value[i * channels_ + c]) /
               pixels_.noise[i * channels_ + c];
    }

    const DiscPixels& pixels_;
    std::vector<std::size_t> taken_;
    double hx_;
    double hy_;
    bool hole_;
    std::size_t channels_;
    std::vector<double> robust_;
    double start_x_ = 0.0;
    double start_y_ = 0.0;
    double bound_ = 0.0;
    double largest_ = 0.0;
    double reach_ = 1.0;
};

/// The steps at an edge, sector by sector (step 5b).
struct SectorSteps {
    /// The lower quartile of the steps of the sectors over their errors, shrunk where their
    /// heights disagree (sector_steps): at least three quarters of the edge stand out that far;
    /// NaN where fewer than disc_least_sectors sectors could be measured.
    double significance = std::numeric_limits<double>::quiet_NaN();
    /// The median of the steps' heights, in the units of the signal.
    double height = std::numeric_limits<double>::quiet_NaN();
};

/// The steps at an edge of radius edge about (cx, cy) in disc_sectors sectors (step 5b): in each,
/// the median of signal in a band just inside the edge less that in a band just outside it, the
/// bands 2 softness from the edge and max(4, 2 softness) wide, inside no nearer the centre than
/// inside_from and outside no farther than outside_to; times sign (-1 for the edge of a hole,
/// which is darker inside), over its error from the scatter of the bands. A sector counts where
/// both its bands hold least_ring_pixels pixels that are used. The lower quartile of the steps
/// over their errors is the measure, shrunk where the heights disagree (edge_agreement).
SectorSteps sector_steps(const DiscPixels& pixels, const std::vector<std::uint8_t>& used,
                         const std::vector<double>& signal, double cx, double cy, double edge,
                         double softness, double inside_from, double outside_to, double sign) {
    SectorSteps result;
    const double gap = 2.0 * softness;
    const double band = std::max(4.0, 2.0 * softness);
    const double in_low = std::max(inside_from, edge - gap - band);
    const double in_high = edge - gap;
    const double out_low = edge + gap;
    const double out_high = std::min(outside_to, edge + gap + band);
    if (in_high - in_low < 2.0 || out_high - out_low < 2.0) {
        return result;
    }
    std::array<std::vector<double>, 2 * disc_sectors> values;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        if (used[i] == 0) {
            continue;
        }
        const double dx = pixels.x[i] - cx;
        const double dy = pixels.y[i] - cy;
        const double q = std::hypot(dx, dy);
        std::size_t side = 0;
        if (q >= in_low && q < in_high) {
            side = 0;
        } else if (q >= out_low && q < out_high) {
            side = 1;
        } else {
            continue;
        }
        double angle = std::atan2(dy, dx) / (2.0 * std::numbers::pi);
        if (angle < 0.0) {
            angle += 1.0;
        }
        const auto sector = std::min(
            static_cast<std::size_t>(angle * static_cast<double>(disc_sectors)), disc_sectors - 1);
        values[2 * sector + side].push_back(signal[i]);
    }
    std::vector<double> scratch;
    std::vector<double> significances;
    std::vector<double> heights;
    std::vector<double> errors;
    for (std::size_t sector = 0; sector < disc_sectors; ++sector) {
        const std::vector<double>& inside = values[2 * sector];
        const std::vector<double>& outside = values[2 * sector + 1];
        if (inside.size() < least_ring_pixels || outside.size() < least_ring_pixels) {
            continue;
        }
        const auto [in_median, in_scatter] = median_and_scatter(inside, scratch);
        const auto [out_median, out_scatter] = median_and_scatter(outside, scratch);
        const double in_error =
            median_error_factor * in_scatter / std::sqrt(static_cast<double>(inside.size()));
        const double out_error =
            median_error_factor * out_scatter / std::sqrt(static_cast<double>(outside.size()));
        const double height = sign * (in_median - out_median);
        const double error =
            std::max(std::hypot(in_error, out_error), 1e-12 * std::abs(height) + 1e-300);
        heights.push_back(height);
        errors.push_back(error);
        significances.push_back(height / error);
    }
    if (significances.size() < disc_least_sectors) {
        return result;
    }
    // The heights of an edge all around a disc are alike; structure steps by much in some
    // sectors and little in others. Where the lower quartile of the heights falls below
    // edge_agreement of their median, the measure shrinks in proportion.
    result.height = median_of(scratch = heights);
    std::sort(heights.begin(), heights.end());
    const double agreement =
        result.height > 0.0
            ? std::clamp(sorted_quantile(heights, 0.25) / (edge_agreement * result.height), 0.0,
                         1.0)
            : 1.0;
    std::sort(significances.begin(), significances.end());
    result.significance = sorted_quantile(significances, 0.25) * agreement;
    return result;
}

/// Step 5b: seeks the reflection disc within bound of (start_x, start_y) and fits it with the
/// wing (see the top of this file).
DiscResult seek_disc(const Frame& frame, const Star& star, const Masks& masks, double hx, double hy,
                     double reach, const std::vector<Background>& backgrounds, double start_x,
                     double start_y, double bound, const ExecutionContext& context) {
    DiscResult result;
    const std::size_t channels = frame.channels();
    const std::size_t width = frame.width();
    const Box& box = masks.box;
    // The noise of each channel by the distance from the halo's centre.
    const double inner = core_ramp * star.core;
    const Rings noise_rings = gather_rings(
        frame, box, hx, hy, ring_edges(inner, reach),
        [&](std::size_t x, std::size_t y) { return masks.measured(x, y); }, context);
    std::vector<std::vector<double>> noise_radii(channels);
    std::vector<std::vector<double>> noise_values(channels);
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    for (std::size_t c = 0; c < channels; ++c) {
        const Plane plane{.channel = c, .background = {}, .cx = hx, .cy = hy, .scale = reach};
        for (const RingStatistics& s : ring_statistics(frame, noise_rings, plane, false, quiet)) {
            if (s.measured() && s.noise > 0.0) {
                noise_radii[c].push_back(s.radius);
                noise_values[c].push_back(s.noise);
            }
        }
        if (noise_radii[c].empty()) {
            const double fallback = backgrounds[c].noise > 0.0 ? backgrounds[c].noise : 1.0;
            noise_radii[c] = {inner};
            noise_values[c] = {fallback};
        }
    }
    context.report_progress(0.15);

    // The pixels: from the halo's centre to the reach, sampled, then thinned.
    DiscPixels pixels;
    pixels.channels = channels;
    const Box within = box_about(hx, hy, reach, width, frame.height());
    const auto each = [&](const auto& visit) {
        for (std::size_t y = within.y0; y < within.y1; ++y) {
            if ((y & 63U) == 0) {
                check_cancel(context);
            }
            for (std::size_t x = within.x0; x < within.x1; ++x) {
                const double r = distance(x, y, hx, hy);
                if (r < reach && sampled(x, y, r)) {
                    visit(x, y, r);
                }
            }
        }
    };
    std::size_t count = 0;
    each([&](std::size_t, std::size_t, double) { ++count; });
    const std::size_t thinning = (count + disc_pixels - 1) / disc_pixels;
    std::vector<Plane> planes(channels);
    for (std::size_t c = 0; c < channels; ++c) {
        planes[c] = Plane{
            .channel = c, .background = backgrounds[c].plane, .cx = hx, .cy = hy, .scale = reach};
    }
    each([&](std::size_t x, std::size_t y, double r) {
        if (!thinned(x, y, thinning, fit_salt)) {
            return;
        }
        const double px = static_cast<double>(x) + 0.5;
        const double py = static_cast<double>(y) + 0.5;
        const double r_star = std::hypot(px - star.x, py - star.y);
        pixels.x.push_back(px);
        pixels.y.push_back(py);
        pixels.r.push_back(r);
        pixels.r_star.push_back(r_star);
        pixels.measured.push_back(masks.measured(x, y) && r_star >= inner ? 1U : 0U);
        const std::size_t i = y * width + x;
        for (std::size_t c = 0; c < channels; ++c) {
            pixels.value.push_back(frame.value(c, i) - planes[c].background_at(px, py));
            pixels.noise.push_back(
                std::max(interpolate(noise_radii[c], noise_values[c], r), 1e-30));
        }
    });
    const std::size_t n = pixels.size();
    context.report_progress(0.25);

    // The signal of the search: the sum of the channels in noise widths, less the power law fitted
    // to the half-sample modes of its rings about the halo's centre; the search leaves out the
    // pixels near the star.
    std::vector<double> signal(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t c = 0; c < channels; ++c) {
            signal[i] += pixels.value[i * channels + c] / pixels.noise[i * channels + c];
        }
    }
    PowerLaw preliminary;
    {
        const std::vector<double> edges = ring_edges(inner, reach);
        std::vector<std::vector<double>> by_ring(edges.size() > 1 ? edges.size() - 1 : 0);
        std::vector<double> radius_sum(by_ring.size(), 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            if (pixels.measured[i] != 0) {
                if (const std::optional<std::size_t> k = ring_of(edges, pixels.r[i])) {
                    by_ring[*k].push_back(signal[i]);
                    radius_sum[*k] += pixels.r[i];
                }
            }
        }
        std::vector<double> radii;
        std::vector<double> modes;
        std::vector<double> weights;
        std::vector<double> scratch;
        for (std::size_t k = 0; k < by_ring.size(); ++k) {
            if (by_ring[k].size() < least_ring_pixels) {
                continue;
            }
            const double mean_radius = radius_sum[k] / static_cast<double>(by_ring[k].size());
            const auto [median, scatter] = median_and_scatter(by_ring[k], scratch);
            std::sort(by_ring[k].begin(), by_ring[k].end());
            radii.push_back(mean_radius);
            modes.push_back(half_sample_mode(by_ring[k]));
            weights.push_back(1.0 / std::max(scatter, 1e-30));
        }
        preliminary = fit_power_law(radii, modes, weights, reach);
    }
    std::vector<std::uint8_t> search_measured = pixels.measured;
    for (std::size_t i = 0; i < n; ++i) {
        if (preliminary.ok) {
            signal[i] -= preliminary.wing(pixels.r[i]) + preliminary.constant;
        }
        if (pixels.r_star[i] < disc_core_share * inner) {
            search_measured[i] = 0;
        }
    }
    // The pixels of the search: thinned again.
    DiscPixels searched;
    std::vector<double> searched_signal;
    {
        const std::size_t again = (n + search_pixels - 1) / search_pixels;
        for (std::size_t i = 0; i < n; ++i) {
            if (thinned(static_cast<std::size_t>(pixels.x[i]),
                        static_cast<std::size_t>(pixels.y[i]), again, search_salt)) {
                searched.x.push_back(pixels.x[i]);
                searched.y.push_back(pixels.y[i]);
                searched.measured.push_back(search_measured[i]);
                searched_signal.push_back(signal[i]);
            }
        }
    }
    check_cancel(context);
    context.report_progress(0.3);

    // The search: the centre on a grid within the bound whose outer edge stands out most, then
    // on a finer grid about the best.
    const double largest = (1.0 - taper_share) * reach;
    const auto outer_range = [&](double cx, double cy) {
        return std::pair{std::max(least_disc, inner), largest - std::hypot(cx - hx, cy - hy)};
    };
    double best_x = start_x;
    double best_y = start_y;
    double best_score = -std::numeric_limits<double>::infinity();
    const auto search = [&](double base_x, double base_y, double span, double step) {
        std::vector<std::pair<double, double>> trials;
        const auto steps = static_cast<int>(std::floor(span / step + 1e-9));
        for (int j = -steps; j <= steps; ++j) {
            for (int i = -steps; i <= steps; ++i) {
                const double x = base_x + i * step;
                const double y = base_y + j * step;
                if (std::hypot(x - start_x, y - start_y) <= bound + 1e-9) {
                    trials.emplace_back(x, y);
                }
            }
        }
        std::vector<double> scores(trials.size(), -std::numeric_limits<double>::infinity());
        std::vector<EdgeBuffers> slots(detail::parallel_slot_count(trials.size(), 1, quiet));
        detail::parallel_for_slots(
            trials.size(), 1, quiet, [&](std::size_t slot, std::size_t begin, std::size_t end) {
                for (std::size_t t = begin; t < end; ++t) {
                    const auto [least, most] = outer_range(trials[t].first, trials[t].second);
                    scores[t] = edge_profile(searched, searched_signal, trials[t].first,
                                             trials[t].second, least, most, slots[slot])
                                    .score;
                }
            });
        for (std::size_t t = 0; t < trials.size(); ++t) {
            if (scores[t] > best_score) {
                best_score = scores[t];
                best_x = trials[t].first;
                best_y = trials[t].second;
            }
        }
    };
    const double coarse = std::max(1.0, disc_grid_share * bound);
    search(start_x, start_y, bound, coarse);
    context.report_progress(0.5);
    if (coarse > 1.0) {
        const double fine = std::max(0.5, coarse / 4.0);
        search(best_x, best_y, coarse, fine);
    }
    context.report_progress(0.6);
    EdgeBuffers buffers;
    const auto [least, most] = outer_range(best_x, best_y);
    const EdgeProfile profile =
        edge_profile(searched, searched_signal, best_x, best_y, least, most, buffers);
    result.disc.x = best_x;
    result.disc.y = best_y;
    result.disc.outer = static_cast<double>(profile.radius);
    result.disc.inner = 0.0;
    if (!std::isfinite(profile.score) || profile.score < disc_search_level) {
        return result;
    }

    // The joint fit on the measured pixels out to the outer radius and a margin beyond.
    const double reach_of_fit =
        result.disc.outer + std::max(disc_margin, disc_margin_share * result.disc.outer) + bound;
    std::vector<std::size_t> taken;
    for (std::size_t i = 0; i < n; ++i) {
        if (pixels.measured[i] != 0 &&
            std::hypot(pixels.x[i] - best_x, pixels.y[i] - best_y) <= reach_of_fit) {
            taken.push_back(i);
        }
    }
    if (taken.size() > fitted_pixels) {
        const std::size_t again = (taken.size() + fitted_pixels - 1) / fitted_pixels;
        std::erase_if(taken, [&](std::size_t i) {
            return !thinned(static_cast<std::size_t>(pixels.x[i]),
                            static_cast<std::size_t>(pixels.y[i]), again, fitted_salt);
        });
    }
    const double softness = 0.5 * static_cast<double>(edge_windows[profile.window]);
    DiscFit::Geometry g{best_x,
                        best_y,
                        result.disc.outer,
                        0.0,
                        softness,
                        std::log(preliminary.ok ? preliminary.r0 : std::max(inner, 1.0)),
                        preliminary.ok ? preliminary.alpha : 2.5};
    std::vector<std::array<double, 3>> linear;
    {
        DiscFit fit(pixels, taken, hx, hy, false);
        fit.set_limits(start_x, start_y, bound, largest, reach);
        g = fit.fit(g, linear, context);
    }
    check_cancel(context);
    context.report_progress(0.75);
    // What the fitted wing and constant leave, the disc kept: per channel in noise widths, and
    // their sum.
    std::vector<std::vector<double>> left(channels, std::vector<double>(n, 0.0));
    std::vector<double> left_sum(n, 0.0);
    const auto leave = [&](const DiscFit::Geometry& geometry) {
        const double r0 = std::exp(geometry[5]);
        std::fill(left_sum.begin(), left_sum.end(), 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            const double u = (pixels.r[i] / r0) * (pixels.r[i] / r0);
            const double wing = std::exp(-0.5 * geometry[6] * std::log(1.0 + u));
            for (std::size_t c = 0; c < channels; ++c) {
                const double e = c < linear.size() ? linear[c][0] * wing + linear[c][2] : 0.0;
                left[c][i] = (pixels.value[i * channels + c] - e) / pixels.noise[i * channels + c];
                left_sum[i] += left[c][i];
            }
        }
    };
    leave(g);
    // The hole: the edge inside the outer one whose step down stands out most all around, if it
    // stands out enough and steps down by at least hole_share of the outer edge's step up; in
    // what the fitted wing leaves and in what the preliminary one left, since a wing fitted
    // about a hole on its centre takes the hole in. Each is fitted, and the hole kept where it
    // lowers the loss by hole_gain per channel.
    const auto hole_at = [&](const std::vector<double>& sig, const std::vector<std::uint8_t>& use) {
        const SectorSteps outer_step = sector_steps(pixels, use, sig, g[0], g[1], g[2], g[4], 0.0,
                                                    std::numeric_limits<double>::infinity(), 1.0);
        double best = -std::numeric_limits<double>::infinity();
        double radius = 0.0;
        for (double s = std::ceil(2.0 * g[4] + 2.0); s <= g[2] - 4.0 * g[4] - 4.0; s += 1.0) {
            const SectorSteps step =
                sector_steps(pixels, use, sig, g[0], g[1], s, g[4], 0.0, g[2] - 2.0 * g[4], -1.0);
            if (std::isfinite(step.significance) && step.significance > best &&
                step.height >= hole_share * outer_step.height) {
                best = step.significance;
                radius = s;
            }
        }
        return std::pair{best, radius};
    };
    bool hole = false;
    {
        DiscFit plain(pixels, taken, hx, hy, false);
        const double plain_loss = plain.loss(g, linear);
        double best_loss = plain_loss;
        DiscFit::Geometry best_geometry = g;
        std::vector<std::array<double, 3>> best_linear;
        std::vector<double> tried;
        for (const auto& [score, radius] :
             {hole_at(left_sum, pixels.measured), hole_at(signal, search_measured)}) {
            if (score < halo_disc_edge_level ||
                std::any_of(tried.begin(), tried.end(),
                            [&](double r) { return std::abs(r - radius) < 2.0; })) {
                continue;
            }
            tried.push_back(radius);
            DiscFit fit(pixels, taken, hx, hy, true);
            fit.set_limits(start_x, start_y, bound, largest, reach);
            DiscFit::Geometry with_hole = g;
            with_hole[3] = radius;
            std::vector<std::array<double, 3>> hole_linear;
            with_hole = fit.fit(with_hole, hole_linear, context);
            if (hole_linear.size() != channels) {
                continue;
            }
            const double hole_loss = fit.loss(with_hole, hole_linear);
            if (hole_loss < best_loss) {
                best_loss = hole_loss;
                best_geometry = with_hole;
                best_linear = std::move(hole_linear);
            }
        }
        if (!best_linear.empty() &&
            plain_loss - best_loss >= hole_gain * static_cast<double>(channels)) {
            g = best_geometry;
            linear = std::move(best_linear);
            hole = true;
            leave(g);
        }
    }
    check_cancel(context);
    context.report_progress(0.9);
    DiscFit limits(pixels, {}, hx, hy, hole);
    limits.set_limits(start_x, start_y, bound, largest, reach);
    result.disc.x = g[0];
    result.disc.y = g[1];
    result.disc.outer = g[2];
    result.disc.inner = hole ? g[3] : 0.0;
    result.disc.softness = g[4];
    result.at_bound = std::hypot(g[0] - start_x, g[1] - start_y) > bound - 0.25;
    result.at_limit = g[2] >= limits.largest_outer(g) - 0.5;
    const double inside_from = hole ? g[3] + 2.0 * g[4] : 0.0;
    result.edge = sector_steps(pixels, pixels.measured, left_sum, g[0], g[1], g[2], g[4],
                               inside_from, std::numeric_limits<double>::infinity(), 1.0)
                      .significance;
    result.edge_found = result.edge >= halo_disc_edge_level;
    result.disc.amplitude.assign(channels, 0.0);
    result.fitted.assign(channels, 0.0);
    result.significance.assign(channels, 0.0);
    if (linear.size() != channels) {
        return result;
    }
    for (std::size_t c = 0; c < channels; ++c) {
        result.fitted[c] = linear[c][1];
        const double significance =
            sector_steps(pixels, pixels.measured, left[c], g[0], g[1], g[2], g[4], inside_from,
                         std::numeric_limits<double>::infinity(), 1.0)
                .significance;
        result.significance[c] = std::isfinite(significance) ? significance : 0.0;
        // A centre at its bound or an outer radius at its limit is a guess, not a disc found.
        if (result.edge_found && !result.at_bound && !result.at_limit &&
            result.significance[c] >= halo_disc_amplitude_level && linear[c][1] > 0.0) {
            result.disc.amplitude[c] = linear[c][1];
            result.found = true;
        }
    }
    context.report_progress(1.0);
    return result;
}

// --- Step 6: the model ---------------------------------------------------------------------------

/// The model of one profile: per ring the free statistic, the fit and the blend.
struct Profile {
    std::vector<double> radii;     // of the measured rings
    std::vector<std::size_t> ring; // the index of each among all rings
    std::vector<double> fit;
    std::vector<double> model;
    PowerLaw law;
    double blend_radius = 0.0;
};

/// The hybrid model of a plane's rings (step 6): the smooth fit of the half-sample modes, the free
/// median where the fit stands far above the ring's scatter, blended in between. With given, that
/// power law (the shape the stars share, with this star's amplitude) in place of the fit.
Profile hybrid_model(const std::vector<RingStatistics>& stats, double core, double reach,
                     const PowerLaw* given = nullptr) {
    Profile profile;
    std::vector<double> modes;
    std::vector<double> weights;
    std::vector<double> medians;
    std::vector<double> scatters;
    for (std::size_t k = 0; k < stats.size(); ++k) {
        if (stats[k].measured()) {
            profile.ring.push_back(k);
            profile.radii.push_back(stats[k].radius);
            modes.push_back(stats[k].mode);
            // The inverse of the ring's scatter: the structure under a ring is not averaged away
            // by its pixels, so a ring's statistic is about as uncertain as its scatter.
            weights.push_back(1.0 / std::max(stats[k].scatter, 1e-30));
            medians.push_back(stats[k].median);
            scatters.push_back(stats[k].scatter);
        }
    }
    profile.law = given != nullptr ? *given : fit_power_law(profile.radii, modes, weights, reach);
    const std::size_t n = profile.radii.size();
    profile.fit.assign(n, std::numeric_limits<double>::quiet_NaN());
    profile.model.assign(n, 0.0);
    profile.blend_radius = core;
    // The ratio of the median to the scatter of each ring, as the median of it over 5 rings.
    std::vector<double> ratios(n);
    for (std::size_t i = 0; i < n; ++i) {
        ratios[i] =
            scatters[i] > 0.0 ? medians[i] / scatters[i] : std::numeric_limits<double>::infinity();
    }
    std::vector<double> window;
    double share = 1.0;
    bool blended = false;
    for (std::size_t i = 0; i < n; ++i) {
        double weight = 1.0;
        if (profile.law.ok) {
            profile.fit[i] = profile.law.wing(profile.radii[i]) - profile.law.wing(reach);
            window.assign(ratios.begin() + static_cast<std::ptrdiff_t>(i >= 2 ? i - 2 : 0),
                          ratios.begin() + static_cast<std::ptrdiff_t>(std::min(i + 3, n)));
            const double ratio = median_of(window);
            weight = smoothstep((ratio - blend_low) / (blend_high - blend_low));
        }
        // Once the fit has taken over, it keeps the rest.
        share = std::min(share, weight);
        if (!blended && share < 0.5) {
            // From the first ring on: the fit everywhere, from the core.
            profile.blend_radius = i == 0 ? core : profile.radii[i];
            blended = true;
        }
        const double smooth = profile.law.ok ? profile.fit[i] : medians[i];
        profile.model[i] = std::max(0.0, share * medians[i] + (1.0 - share) * smooth);
    }
    if (!blended && n > 0) {
        profile.blend_radius = reach;
    }
    return profile;
}

/// What the process gives (the parameter Result).
enum class Output { corrected, model };

/// The weight of the core about the star at distance r: 0 within it, rising to 1 at 1.5 times it.
double core_weight(double r, double core) {
    return smoothstep((r - core) / ((core_ramp - 1.0) * core));
}

/// The taper at distance r from the halo centre: 1 up to the outer share of the reach, 0 at it.
double taper_weight(double r, double reach) {
    return 1.0 - smoothstep((r - (1.0 - taper_share) * reach) / (taper_share * reach));
}

/// The disc's cap (step 7): per channel and per ring of one pixel about the disc's centre, how
/// far below 0 the lower envelope of what the halo and the disc leave in the ring (its 10 %
/// quantile plus 1.2816 noise widths) lies below that of the background, or 0; the disc's model is
/// lowered by it, never below 0. A ring with fewer than least_cap_pixels pixels takes the value of
/// the nearest that has them.
struct DiscCap {
    std::size_t rings = 0;
    std::vector<double> deficit;
    /// Per channel: the share of the disc's pixels (its shape at least a half) in rings that
    /// lower it.
    std::vector<double> capped;
};

template <class WingLevel, class WeightAt>
DiscCap measure_disc_cap(const Frame& frame, const DiscTable& cleaned, const Disc& disc,
                         const Masks& masks, double hx, double hy, double reach,
                         const std::vector<Background>& backgrounds, const WingLevel& wing_level,
                         const WeightAt& weight_at, const ExecutionContext& context) {
    DiscCap cap;
    const std::size_t channels = frame.channels();
    const std::size_t width = frame.width();
    cap.rings = static_cast<std::size_t>(std::ceil(disc.extent())) + 1;
    cap.deficit.assign(channels * cap.rings, 0.0);
    cap.capped.assign(channels, 0.0);
    const Box about = box_about(disc.x, disc.y, disc.extent(), width, frame.height());
    const Box& box = masks.box;
    const Box area{.x0 = std::max(about.x0, box.x0),
                   .y0 = std::max(about.y0, box.y0),
                   .x1 = std::min(about.x1, box.x1),
                   .y1 = std::min(about.y1, box.y1)};
    if (area.x1 <= area.x0 || area.y1 <= area.y0) {
        return cap;
    }
    std::vector<std::vector<double>> values(cap.rings);
    std::vector<std::vector<double>> fines(cap.rings);
    std::vector<std::size_t> inside(cap.rings, 0);
    for (std::size_t c = 0; c < channels; ++c) {
        if (disc.amplitude[c] == 0.0) {
            continue;
        }
        for (std::size_t k = 0; k < cap.rings; ++k) {
            values[k].clear();
            fines[k].clear();
            inside[k] = 0;
        }
        const Plane plane{
            .channel = c, .background = backgrounds[c].plane, .cx = hx, .cy = hy, .scale = reach};
        for (std::size_t y = area.y0; y < area.y1; ++y) {
            if ((y & 63U) == 0) {
                check_cancel(context);
            }
            for (std::size_t x = area.x0; x < area.x1; ++x) {
                const double q = distance(x, y, disc.x, disc.y);
                const auto k = static_cast<std::size_t>(q);
                const double r = distance(x, y, hx, hy);
                if (k >= cap.rings || r >= reach || !masks.measured(x, y) || !sampled(x, y, q)) {
                    continue;
                }
                const double weight = weight_at(x, y, r);
                if (!(weight > 0.0)) {
                    continue;
                }
                const std::size_t i = y * width + x;
                const double px = static_cast<double>(x) + 0.5;
                const double py = static_cast<double>(y) + 0.5;
                const double shape = cleaned.shape(i);
                values[k].push_back(frame.value(c, i) - plane.background_at(px, py) -
                                    weight * wing_level(c, r) - disc.amplitude[c] * shape);
                inside[k] += shape >= 0.5 ? 1U : 0U;
                const double f = frame.fine(c, x, y);
                if (std::isfinite(f)) {
                    fines[k].push_back(std::abs(f));
                }
            }
        }
        std::vector<std::uint8_t> valid(cap.rings, 0);
        double* deficit = cap.deficit.data() + c * cap.rings;
        for (std::size_t k = 0; k < cap.rings; ++k) {
            if (values[k].size() < least_cap_pixels) {
                continue;
            }
            std::sort(values[k].begin(), values[k].end());
            const double noise = fines[k].empty() ? 0.0 : fine_noise_factor * median_of(fines[k]);
            deficit[k] = std::min(0.0, sorted_quantile(values[k], cap_quantile) +
                                           cap_noise_widths * noise - backgrounds[c].envelope);
            valid[k] = 1;
        }
        // A ring without enough pixels: the value of the nearest that has them (the inner one
        // where two lie as near).
        std::vector<double> filled(deficit, deficit + cap.rings);
        for (std::size_t k = 0; k < cap.rings; ++k) {
            if (valid[k] != 0) {
                continue;
            }
            for (std::size_t d = 1; d < cap.rings; ++d) {
                if (k >= d && valid[k - d] != 0) {
                    filled[k] = deficit[k - d];
                    break;
                }
                if (k + d < cap.rings && valid[k + d] != 0) {
                    filled[k] = deficit[k + d];
                    break;
                }
            }
        }
        std::copy(filled.begin(), filled.end(), deficit);
        std::size_t lowered = 0;
        std::size_t total = 0;
        for (std::size_t k = 0; k < cap.rings; ++k) {
            total += inside[k];
            lowered += deficit[k] < 0.0 ? inside[k] : 0U;
        }
        cap.capped[c] = total > 0 ? static_cast<double>(lowered) / static_cast<double>(total) : 0.0;
    }
    return cap;
}

// --- Several stars
// --------------------------------------------------------------------------------

HaloStarList read_stars(std::string_view text);

/// The settings of a run, from the parameters.
struct RunSettings {
    Output output = Output::corrected;
    /// Shared channels (one shape from the sum of the channels).
    bool shared = true;
    double strength = 1.0;
    bool cap = true;
    bool clamp = false;
    bool free_halo = false;
    double bound = 0.0;
    bool with_disc = false;
    double disc_bound = 0.0;
    /// The reach given, 0 for automatic.
    double reach = 0.0;
    /// Wing shape: Shared.
    bool shared_shape = false;
};

/// A star of the run and what its measurement leaves for the correction (steps 1 to 7).
struct StarModel {
    /// The position given, and Disc x and Disc y where they are set for this star (the first).
    HaloStarPosition given;
    std::optional<HaloStarPosition> disc_start;
    bool measured = false;
    Star star;
    double hx = 0.0;
    double hy = 0.0;
    double reach = 0.0;
    Masks masks;
    std::vector<Background> backgrounds;
    Rings rings;
    /// Per plane (the channels, and with Shared channels their sum last) the statistics of the
    /// rings.
    std::vector<std::vector<RingStatistics>> stats;
    std::vector<Profile> profiles;
    std::vector<double> amplitudes;
    bool cap = true;
    /// Per channel and ring: the cap (HaloRing::cap); per channel the radii, noise and trend of
    /// the measured rings.
    std::vector<std::vector<double>> caps;
    std::vector<std::vector<double>> noise_radii;
    std::vector<std::vector<double>> noise_values;
    std::vector<std::vector<double>> trend_values;
    bool disc_subtracted = false;
    Disc disc_model;
    DiscTable disc_table;
    DiscCap disc_cap;
    /// With several stars: the model at strength 1 over the box of the masks, channel after
    /// channel, row after row, for the measurement of the other stars; empty otherwise.
    std::vector<float> stored;

    /// The halo's model of a channel at a distance r from its centre, at strength 1 and before
    /// the core and the taper.
    [[nodiscard]] double wing_level(std::size_t c, double r) const {
        double level = interpolate(profiles[c].radii, profiles[c].model, r);
        if (cap) {
            // The cap of the ring the pixel lies in (the first for the core's ramp), moved
            // across the ring by the trend that the ring's quantile was measured without (the
            // medians of pass 1), from the ring's radius to the pixel's: the interpolation
            // between two rings stays below it too.
            const std::size_t k = ring_of(rings.edges, r).value_or(0);
            if (stats[c][k].measured()) {
                level =
                    std::min(level, caps[c][k] + interpolate(noise_radii[c], trend_values[c], r) -
                                        stats[c][k].trend);
            }
        }
        // The model never adds light: a cap moved below 0 subtracts nothing.
        return std::max(0.0, level);
    }

    /// The core's ramp about the star times the taper at distance r from the halo's centre.
    [[nodiscard]] double weight_at(std::size_t x, std::size_t y, double r) const {
        return core_weight(distance(x, y, star.x, star.y), star.core) * taper_weight(r, reach);
    }

    /// The disc's model of a channel at pixel i, at strength 1, after its cap.
    [[nodiscard]] double disc_level(std::size_t c, std::size_t i, std::size_t width) const {
        if (!disc_subtracted || disc_model.amplitude[c] == 0.0) {
            return 0.0;
        }
        double level = disc_model.amplitude[c] * disc_table.shape(i);
        if (!disc_cap.deficit.empty()) {
            const auto k = static_cast<std::size_t>(
                std::hypot(static_cast<double>(i % width) + 0.5 - disc_model.x,
                           static_cast<double>(i / width) + 0.5 - disc_model.y));
            if (k < disc_cap.rings) {
                level += disc_cap.deficit[c * disc_cap.rings + k];
            }
        }
        return std::max(0.0, level);
    }
};

/// Records a caution of a star (reported when the run ends).
void caution(HaloRemovalFindings& findings, HaloCaution kind, std::string text) {
    findings.warnings.push_back(std::move(text));
    findings.caution_kinds.push_back(kind);
}

/// The halo of a star could not be measured: the reason as a caution; nothing is subtracted for
/// it.
void unmeasured(HaloRemovalFindings& findings, HaloCaution kind, const std::string& reason,
                Output output, bool alone) {
    findings.measured = false;
    std::string text = "Halo Removal: the halo could not be measured: " + reason;
    if (!alone) {
        text += ". Nothing is subtracted for this star.";
    } else {
        text += output == Output::model ? ". The model is 0." : ". The image is left as it is.";
    }
    caution(findings, kind, std::move(text));
}

/// The fits and the models of the profiles of a measured star (step 6), its cap per ring (step 7)
/// and the disc's cap, with the findings of its rings. given holds per plane of the shape (the sum
/// with Shared channels, otherwise each channel) the power law the stars share, with this star's
/// amplitude, or none for the star's own fit.
void build_model(StarModel& m, HaloRemovalFindings& findings, const Frame& frame,
                 const RunSettings& settings, const std::vector<std::optional<PowerLaw>>& given,
                 const ExecutionContext& context) {
    const std::size_t channels = frame.channels();
    const bool shared = settings.shared;
    const bool cap = settings.cap;
    const auto& stats = m.stats;
    const std::size_t ring_count = m.rings.count();
    const double reach = m.reach;
    const auto law_of = [&](std::size_t plane) {
        return plane < given.size() && given[plane] ? &*given[plane] : nullptr;
    };

    // The model of every channel at the radii of its measured rings.
    std::vector<Profile> profiles(channels);
    std::vector<double> amplitudes(channels, 1.0);
    const auto fit_of = [](const Profile& profile) {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        return HaloFit{.fitted = profile.law.ok,
                       .alpha = profile.law.ok ? profile.law.alpha : nan,
                       .r0 = profile.law.ok ? profile.law.r0 : nan,
                       .blend_radius = profile.blend_radius};
    };
    const auto describe_fit = [&](const Profile& profile) {
        const HaloFit fit = fit_of(profile);
        findings.fitted = fit.fitted;
        findings.alpha = fit.alpha;
        findings.r0 = fit.r0;
        findings.blend_radius = fit.blend_radius;
    };
    findings.fits.clear();
    // The shared shape, kept for the findings of the rings.
    Profile shape;
    if (shared) {
        shape = hybrid_model(stats[channels], core_ramp * m.star.core, reach, law_of(0));
        describe_fit(shape);
        findings.fits.assign(channels, fit_of(shape));
        for (std::size_t c = 0; c < channels; ++c) {
            // The amplitude: the weighted median of the ratios of the channel's medians to the
            // shape, weighted by the shape's square over the square of the channel's scatter in
            // the ring and by the ring's pixels.
            std::vector<std::pair<double, double>> ratios;
            for (std::size_t i = 0; i < shape.radii.size(); ++i) {
                const RingStatistics& s = stats[c][shape.ring[i]];
                const double h = shape.model[i];
                // The ring's scatter (noise and the structure beneath): a ring over bright
                // structure tells less of the halo than one over a plain sky.
                const double spread = s.scatter;
                if (h > 0.0 && s.measured() && spread > 0.0) {
                    ratios.emplace_back(s.median / h,
                                        static_cast<double>(s.pixels) * h * h / (spread * spread));
                } else if (h > 0.0 && s.measured()) {
                    ratios.emplace_back(s.median / h, static_cast<double>(s.pixels) * h * h);
                }
            }
            double amplitude = 0.0;
            if (!ratios.empty()) {
                std::sort(ratios.begin(), ratios.end());
                double total = 0.0;
                for (const auto& r : ratios) {
                    total += r.second;
                }
                double running = 0.0;
                amplitude = ratios.back().first;
                for (const auto& r : ratios) {
                    running += r.second;
                    if (running >= 0.5 * total) {
                        amplitude = r.first;
                        break;
                    }
                }
            }
            amplitudes[c] = std::max(0.0, amplitude);
            profiles[c] = shape;
            for (std::size_t i = 0; i < shape.radii.size(); ++i) {
                profiles[c].model[i] = amplitudes[c] * shape.model[i];
                profiles[c].fit[i] = amplitudes[c] * shape.fit[i];
            }
        }
    } else {
        for (std::size_t c = 0; c < channels; ++c) {
            profiles[c] = hybrid_model(stats[c], core_ramp * m.star.core, reach, law_of(c));
            findings.fits.push_back(fit_of(profiles[c]));
        }
        describe_fit(profiles[0]);
    }
    findings.amplitudes = amplitudes;

    // The cap per ring, and the findings of the rings.
    findings.rings.assign(ring_count, HaloRing{});
    m.caps.assign(channels, std::vector<double>(ring_count, 0.0));
    for (std::size_t k = 0; k < ring_count; ++k) {
        HaloRing& ring = findings.rings[k];
        ring.inner = m.rings.edges[k];
        ring.outer = m.rings.edges[k + 1];
        ring.radius = stats[0][k].measured() ? stats[0][k].radius : 0.5 * (ring.inner + ring.outer);
        ring.pixels = stats[0][k].pixels;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        ring.median.assign(channels, nan);
        ring.trend.assign(channels, nan);
        ring.mode.assign(channels, nan);
        ring.fit.assign(channels, nan);
        ring.cap.assign(channels, std::numeric_limits<double>::infinity());
        ring.noise.assign(channels, nan);
        ring.model.assign(channels, nan);
        for (std::size_t c = 0; c < channels; ++c) {
            const RingStatistics& s = stats[c][k];
            ring.median[c] = s.median;
            ring.trend[c] = s.trend;
            ring.mode[c] = s.mode;
            ring.noise[c] = s.noise;
            if (std::isfinite(s.quantile)) {
                ring.cap[c] = std::max(0.0, s.quantile + cap_noise_widths * s.noise -
                                                m.backgrounds[c].envelope);
            }
            m.caps[c][k] = ring.cap[c];
        }
        if (shared) {
            ring.shared_median = stats[channels][k].measured() ? stats[channels][k].median : nan;
        }
    }
    for (std::size_t i = 0; i < shape.radii.size(); ++i) {
        findings.rings[shape.ring[i]].shared_fit = shape.fit[i];
    }
    findings.rings_capped.assign(channels, 0.0);
    m.noise_radii.assign(channels, {});
    m.noise_values.assign(channels, {});
    m.trend_values.assign(channels, {});
    for (std::size_t c = 0; c < channels; ++c) {
        Profile& profile = profiles[c];
        std::size_t capped = 0;
        for (std::size_t i = 0; i < profile.radii.size(); ++i) {
            HaloRing& ring = findings.rings[profile.ring[i]];
            ring.fit[c] = profile.fit[i];
            if (cap && profile.model[i] > ring.cap[c]) {
                profile.model[i] = ring.cap[c];
                ++capped;
            }
            ring.model[c] = profile.model[i];
        }
        findings.rings_capped[c] =
            profile.radii.empty()
                ? 0.0
                : static_cast<double>(capped) / static_cast<double>(profile.radii.size());
        for (std::size_t k = 0; k < ring_count; ++k) {
            if (stats[c][k].measured()) {
                m.noise_radii[c].push_back(stats[c][k].radius);
                m.noise_values[c].push_back(stats[c][k].noise);
                m.trend_values[c].push_back(stats[c][k].trend);
            }
        }
    }
    m.profiles = std::move(profiles);
    m.amplitudes = amplitudes;
    m.cap = cap;

    // The disc's cap (step 7): per ring of one pixel about the disc's centre, how far the
    // lower envelope of what the halo and the disc leave lies below that of the background.
    const auto wing_level = [&](std::size_t c, double r) { return m.wing_level(c, r); };
    const auto weight_at = [&](std::size_t x, std::size_t y, double r) {
        return m.weight_at(x, y, r);
    };
    m.disc_cap = m.disc_subtracted && cap
                     ? measure_disc_cap(frame, m.disc_table, m.disc_model, m.masks, m.hx, m.hy,
                                        reach, m.backgrounds, wing_level, weight_at, context)
                     : DiscCap{};
    HaloDisc& disc = findings.disc;
    if (settings.with_disc) {
        // The disc's mean over the measured pixels of each ring about the halo's centre.
        for (std::size_t k = 0; k < ring_count; ++k) {
            HaloRing& ring = findings.rings[k];
            ring.disc.assign(channels, 0.0);
            const auto pixels = m.rings.ring(k);
            if (!m.disc_subtracted || pixels.empty()) {
                continue;
            }
            for (std::size_t c = 0; c < channels; ++c) {
                double sum = 0.0;
                for (const std::size_t i : pixels) {
                    sum += m.disc_level(c, i, frame.width());
                }
                ring.disc[c] = sum / static_cast<double>(pixels.size());
            }
        }
        for (std::size_t c = 0; c < channels && m.disc_subtracted; ++c) {
            disc.capped[c] = c < m.disc_cap.capped.size() ? m.disc_cap.capped[c] : 0.0;
        }
    }
}

/// Measures a star (steps 1 to 7) on frame, the image less the models of the other stars, into
/// m and findings; with given, the power laws build_model takes. alone: the only star of the run
/// (for the words of a caution). Returns whether it was measured.
bool measure_star(StarModel& m, HaloRemovalFindings& findings_of, const Frame& frame,
                  const RunSettings& settings, bool alone, const ExecutionContext& context) {
    HaloRemovalFindings* findings = &findings_of;
    const std::size_t channels = frame.channels();
    const std::size_t width = frame.width();
    const std::size_t height = frame.height();
    const bool free_halo = settings.free_halo;
    const double bound = settings.bound;
    const bool with_disc = settings.with_disc;
    m.measured = false;

    // Step 1: the star.
    const Star star = find_star(frame, m.given.x, m.given.y, context.part(0.0, 0.02));
    m.star = star;
    check_cancel(context);
    context.report_progress(0.02);
    findings->star_found = star.found;
    findings->saturated = star.saturated;
    findings->star_x = star.x;
    findings->star_y = star.y;
    findings->halo_x = star.x;
    findings->halo_y = star.y;
    findings->core_radius = star.core;
    if (!star.found) {
        caution(*findings, HaloCaution::no_star,
                "Halo Removal: no star stands out at the position (" + fixed(findings->given_x, 1) +
                    ", " + fixed(findings->given_y, 1) + ") within " + fixed(search_radius, 0) +
                    " pixels; the halo is measured about the position as given, with a core of " +
                    fixed(star.core, 0) +
                    " pixels. For a star removed from the image this is as it "
                    "should be; otherwise check the position.");
    }

    // Step 2: the reach.
    double reach = settings.reach;
    findings->reach_automatic = !(reach > 0.0);
    if (findings->reach_automatic) {
        reach = automatic_reach(frame, star, context.part(0.02, 0.15));
    }
    findings->reach = reach;
    m.reach = reach;
    if (reach <= core_ramp * star.core + 2.0) {
        unmeasured(*findings, HaloCaution::no_room,
                   "the reach of " + fixed(reach, 0) +
                       " pixels leaves no room outside the star's core of " + fixed(star.core, 0) +
                       " pixels",
                   settings.output, alone);
        return false;
    }
    // Step 3: the masks in the box about the star.
    Masks& masks = m.masks;
    masks = Masks{};
    masks.box = box_about(star.x, star.y, background_ring * reach + (free_halo ? bound : 0.0) + 2.0,
                          width, height);
    masks.flags.assign(masks.box.count(), 0);
    for (std::size_t y = masks.box.y0; y < masks.box.y1; ++y) {
        if ((y & 63U) == 0) {
            check_cancel(context);
        }
        for (std::size_t x = masks.box.x0; x < masks.box.x1; ++x) {
            std::uint8_t& flag =
                masks.flags[(y - masks.box.y0) * masks.box.width() + (x - masks.box.x0)];
            if (!frame.usable(y * width + x)) {
                mark(flag, Flag::no_value);
            }
            if (distance(x, y, star.x, star.y) < star.core) {
                mark(flag, Flag::in_core);
            }
        }
    }
    check_cancel(context);
    mask_compact_sources(frame, star, masks, context.part(0.15, 0.45));
    mask_clipped(frame, star, masks, context);
    check_cancel(context);
    mask_spokes(frame, star, reach, masks, context.part(0.45, 0.55));
    findings->neighbours = std::move(masks.neighbours);
    findings->spokes = std::move(masks.spokes);
    findings->spoke_inner = 0.5 * star.core;
    findings->clipped = std::move(masks.clipped);
    // Every pixel the masks leave out (but those without a value and the core), as runs.
    {
        constexpr auto left_out = static_cast<std::uint8_t>(Flag::compact | Flag::clipped |
                                                            Flag::spoke | Flag::clipped_sample);
        const Box& box = masks.box;
        for (std::size_t y = 0; y < box.height(); ++y) {
            std::size_t x = 0;
            while (x < box.width()) {
                if ((masks.flags[y * box.width() + x] & left_out) == 0) {
                    ++x;
                    continue;
                }
                std::size_t end = x + 1;
                while (end < box.width() && (masks.flags[y * box.width() + end] & left_out) != 0) {
                    ++end;
                }
                masks.keep(findings->masked,
                           HaloRun{.y = box.y0 + y, .x_begin = box.x0 + x, .x_end = box.x0 + end});
                x = end;
            }
        }
        findings->overlay_complete = !masks.overlay_cut;
    }

    // Step 4: the halo centre.
    double hx = star.x;
    double hy = star.y;
    if (free_halo) {
        findings->centre_bound = bound;
        std::tie(hx, hy) = free_centre(frame, star, reach, bound, masks, context.part(0.55, 0.65));
        if (std::hypot(hx - star.x, hy - star.y) > bound - 0.25) {
            caution(*findings, HaloCaution::centre_at_bound,
                    "Halo Removal: the halo centre found lies at the bound of " + fixed(bound, 0) +
                        " pixels from the star; the halo may lie farther off, which a larger "
                        "Centre bound would find, or not be round.");
        }
    }
    findings->halo_x = hx;
    findings->halo_y = hy;
    m.hx = hx;
    m.hy = hy;
    // The rings and the background run about the halo centre: their circle is judged from it.
    {
        const double edge = std::min(std::min(hx, static_cast<double>(width) - hx),
                                     std::min(hy, static_cast<double>(height) - hy));
        findings->edge_distance = edge;
        if (edge < reach) {
            caution(*findings, HaloCaution::edge,
                    "Halo Removal: the reach of " + fixed(reach, 0) +
                        " pixels crosses the edge of the frame, " + fixed(edge, 0) +
                        " pixels from the halo's centre, so the rings and the background are "
                        "measured on part of the circle only. A smaller reach, or a star farther "
                        "from the edge, measures them whole.");
        }
    }
    check_cancel(context);

    // Step 5: the background plane of every channel.
    std::vector<Background>& backgrounds = m.backgrounds;
    backgrounds.assign(channels, Background{});
    for (std::size_t c = 0; c < channels; ++c) {
        backgrounds[c] = fit_background(frame, c, masks, hx, hy, reach, context);
        if (!backgrounds[c].ok) {
            unmeasured(*findings, HaloCaution::no_background,
                       "fewer than 3 pixels of sky lie between the reach and 1.25 times it "
                       "inside the frame",
                       settings.output, alone);
            return false;
        }
        findings->background.push_back(backgrounds[c].plane[0]);
        findings->background_noise.push_back(backgrounds[c].noise);
    }
    {
        double level = 0.0;
        for (const Background& b : backgrounds) {
            level = std::max(level, b.plane[0]);
        }
        if (level >= 0.2 && level <= 1.0) {
            caution(*findings, HaloCaution::stretched,
                    "Halo Removal: the image looks stretched: its background lies at " +
                        figure(level) +
                        ". The process expects linear data, in which the halo adds to the light "
                        "beneath it; the result is computed all the same, but on stretched data "
                        "the structure beneath the halo keeps less of its contrast.");
        }
    }
    check_cancel(context);
    context.report_progress(0.66);

    // Step 5b: the reflection disc; the rings are measured with its model taken out.
    Frame cleaned = frame;
    HaloDisc& disc = findings->disc;
    m.disc_subtracted = false;
    m.disc_model = Disc{};
    m.disc_table = DiscTable{};
    if (with_disc) {
        disc.sought = true;
        disc.start_x = m.disc_start ? m.disc_start->x : star.x;
        disc.start_y = m.disc_start ? m.disc_start->y : star.y;
        disc.bound = settings.disc_bound;
        const DiscResult found =
            seek_disc(frame, star, masks, hx, hy, reach, backgrounds, disc.start_x, disc.start_y,
                      disc.bound, context.part(0.66, 0.76));
        disc.edge_found = found.edge_found;
        disc.found = found.found;
        disc.x = found.disc.x;
        disc.y = found.disc.y;
        disc.outer = found.disc.outer;
        disc.inner = found.disc.inner;
        disc.softness =
            found.edge_found ? found.disc.softness : std::numeric_limits<double>::quiet_NaN();
        disc.edge_significance = found.edge;
        disc.amplitude = found.disc.amplitude;
        disc.fitted = found.fitted;
        disc.significance = found.significance;
        disc.at_bound = found.at_bound;
        disc.at_limit = found.at_limit;
        disc.capped.assign(channels, 0.0);
        if (found.found) {
            m.disc_model = found.disc;
            cleaned.set_disc(m.disc_model);
            m.disc_table = cleaned.disc_table();
            m.disc_subtracted = true;
        } else if (found.edge_found && (found.at_bound || found.at_limit)) {
            caution(*findings, HaloCaution::disc_at_bound,
                    found.at_bound
                        ? "Halo Removal: the disc's centre found lies at the bound of " +
                              fixed(disc.bound, 0) +
                              " pixels from where it was sought, so none is subtracted: give "
                              "Disc x and Disc y near its centre, or a larger Disc bound."
                        : "Halo Removal: the disc's outer radius found, " + fixed(disc.outer, 0) +
                              " pixels, is the largest the reach allows, so none is subtracted: "
                              "a larger Reach measures it whole.");
        } else {
            caution(*findings, HaloCaution::no_disc,
                    std::string("Halo Removal: no reflection disc stands out ") +
                        (found.edge_found
                             ? "of the noise in any channel"
                             : "within " + fixed(disc.bound, 0) +
                                   " pixels of where it was sought: its edge was not found") +
                        ", so none is subtracted. Give Disc x and Disc y near its centre where a "
                        "disc is seen.");
        }
    }
    check_cancel(context);
    const double rings_from = with_disc ? 0.76 : 0.66;
    context.report_progress(rings_from);

    // Step 6: the rings and their statistics, per channel and for the shared shape.
    m.rings = gather_rings(
        cleaned, masks.box, hx, hy, ring_edges(core_ramp * star.core, reach),
        [&](std::size_t x, std::size_t y) { return masks.measured(x, y); }, context);
    const std::size_t planes = settings.shared ? channels + 1 : channels;
    m.stats.assign(planes, {});
    for (std::size_t p = 0; p < planes; ++p) {
        Plane plane{.channel = p, .background = {}, .cx = hx, .cy = hy, .scale = reach};
        if (p < channels) {
            plane.background = backgrounds[p].plane;
        } else {
            // The sum of the channels less the sum of their planes.
            plane.channel = channels + 1;
            for (std::size_t c = 0; c < channels; ++c) {
                for (std::size_t k = 0; k < 3; ++k) {
                    plane.background[k] += backgrounds[c].plane[k];
                }
            }
        }
        const double share = 0.86 - rings_from;
        const double begin =
            rings_from + share * static_cast<double>(p) / static_cast<double>(planes);
        const double end =
            rings_from + share * static_cast<double>(p + 1) / static_cast<double>(planes);
        m.stats[p] = ring_statistics(cleaned, m.rings, plane, true, context.part(begin, end));
    }
    std::size_t measured_rings = 0;
    for (const RingStatistics& s : m.stats[0]) {
        measured_rings += s.measured() ? 1U : 0U;
    }
    if (measured_rings < 3) {
        unmeasured(*findings, HaloCaution::no_rings,
                   "fewer than 3 rings between the core and the reach have " +
                       std::to_string(least_ring_pixels) + " pixels without a mask",
                   settings.output, alone);
        return false;
    }
    build_model(m, *findings, frame, settings, {}, context);
    check_cancel(context);
    context.report_progress(0.87);
    m.measured = true;
    return true;
}

/// The model of a measured star at strength 1 over the box of its masks (StarModel::stored): 0
/// beyond the reach, on clipped samples and in the core.
void store_model(StarModel& m, std::size_t width, std::size_t channels,
                 const ExecutionContext& context) {
    const Box& box = m.masks.box;
    m.stored.assign(channels * box.count(), 0.0F);
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    detail::parallel_for(
        box.height() * channels, rows_per_block, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t index = begin; index < end; ++index) {
                const std::size_t c = index / box.height();
                const std::size_t row = index % box.height();
                const std::size_t y = box.y0 + row;
                float* target = m.stored.data() + c * box.count() + row * box.width();
                for (std::size_t x = box.x0; x < box.x1; ++x) {
                    const double r = distance(x, y, m.hx, m.hy);
                    if (r >= m.reach || (m.masks.at(x, y) & Flag::clipped_sample) != 0) {
                        continue;
                    }
                    const double weight = m.weight_at(x, y, r);
                    if (!(weight > 0.0)) {
                        continue;
                    }
                    target[x - box.x0] = detail::float_result(
                        weight * (m.wing_level(c, r) + m.disc_level(c, y * width + x, width)));
                }
            }
        });
}

/// Sets others to the sum of the stored models of every star but one (none for no star).
void sum_others(std::vector<float>& others, const std::vector<StarModel>& models,
                std::optional<std::size_t> but, std::size_t width, std::size_t height,
                std::size_t channels) {
    std::fill(others.begin(), others.end(), 0.0F);
    for (std::size_t j = 0; j < models.size(); ++j) {
        const StarModel& other = models[j];
        if ((but && j == *but) || other.stored.empty()) {
            continue;
        }
        const Box& box = other.masks.box;
        for (std::size_t c = 0; c < channels; ++c) {
            for (std::size_t y = box.y0; y < box.y1; ++y) {
                const float* source =
                    other.stored.data() + c * box.count() + (y - box.y0) * box.width();
                float* target = others.data() + c * width * height + y * width + box.x0;
                for (std::size_t x = 0; x < box.width(); ++x) {
                    target[x] += source[x];
                }
            }
        }
    }
}

/// How much a star's model changed between two passes: the largest difference over both boxes,
/// in noise widths of its background, or in hundredths of the model where that is larger;
/// infinite where it was measured in one pass only.
double model_change(const StarModel& now, const std::vector<float>& before, const Box& before_box,
                    std::size_t channels) {
    if (now.stored.empty() != before.empty()) {
        return std::numeric_limits<double>::infinity();
    }
    if (now.stored.empty()) {
        return 0.0;
    }
    const Box& box = now.masks.box;
    const Box both{.x0 = std::min(box.x0, before_box.x0),
                   .y0 = std::min(box.y0, before_box.y0),
                   .x1 = std::max(box.x1, before_box.x1),
                   .y1 = std::max(box.y1, before_box.y1)};
    const auto at = [](const std::vector<float>& stored, const Box& in, std::size_t c,
                       std::size_t x, std::size_t y) {
        if (x < in.x0 || y < in.y0 || x >= in.x1 || y >= in.y1) {
            return 0.0;
        }
        return static_cast<double>(stored[c * in.count() + (y - in.y0) * in.width() + (x - in.x0)]);
    };
    double largest = 0.0;
    for (std::size_t c = 0; c < channels; ++c) {
        const double noise = std::max(now.backgrounds[c].noise, 1e-30);
        for (std::size_t y = both.y0; y < both.y1; ++y) {
            for (std::size_t x = both.x0; x < both.x1; ++x) {
                const double a = at(now.stored, box, c, x, y);
                const double b = at(before, before_box, c, x, y);
                if (a == b) {
                    continue;
                }
                const double unit = std::max(noise, 0.01 * std::max(std::abs(a), std::abs(b)));
                largest = std::max(largest, std::abs(a - b) / unit);
            }
        }
    }
    return largest;
}

// --- The shape the stars share
// ---------------------------------------------------------------------

/// The rings of one star in one plane, for the shape the stars share.
struct ShapeRings {
    std::vector<double> radii;
    std::vector<double> modes;
    std::vector<double> weights;
    std::vector<double> medians;
    std::vector<double> scatters;
    std::vector<double> pixels;
    /// Whether the ring stands at least blend_high times its scatter above the background (the
    /// ratio as the median over 5 rings): a ring of the amplitude.
    std::vector<std::uint8_t> inner;
    /// The robust scale of the residuals, as fit_power_law takes it.
    double scale = 0.0;
    /// The star's own fit.
    PowerLaw own;
};

/// The rings of a plane of a measured star, as hybrid_model takes them.
ShapeRings shape_rings(const std::vector<RingStatistics>& stats, const PowerLaw& own) {
    ShapeRings rings;
    rings.own = own;
    for (const RingStatistics& s : stats) {
        if (s.measured()) {
            rings.radii.push_back(s.radius);
            rings.modes.push_back(s.mode);
            rings.weights.push_back(1.0 / std::max(s.scatter, 1e-30));
            rings.medians.push_back(s.median);
            rings.scatters.push_back(s.scatter);
            rings.pixels.push_back(static_cast<double>(s.pixels));
        }
    }
    const std::size_t n = rings.radii.size();
    std::vector<double> ratios(n);
    for (std::size_t i = 0; i < n; ++i) {
        ratios[i] = rings.scatters[i] > 0.0 ? rings.medians[i] / rings.scatters[i]
                                            : std::numeric_limits<double>::infinity();
    }
    std::vector<double> window;
    rings.inner.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        window.assign(ratios.begin() + static_cast<std::ptrdiff_t>(i >= 2 ? i - 2 : 0),
                      ratios.begin() + static_cast<std::ptrdiff_t>(std::min(i + 3, n)));
        rings.inner[i] = median_of(window) >= blend_high ? 1U : 0U;
    }
    if (n >= 2) {
        std::vector<double> steps;
        double magnitude = 0.0;
        for (std::size_t i = 0; i + 1 < n; ++i) {
            steps.push_back(std::abs(rings.modes[i + 1] - rings.modes[i]) *
                            std::min(rings.weights[i], rings.weights[i + 1]));
        }
        for (std::size_t i = 0; i < n; ++i) {
            magnitude = std::max(magnitude, std::abs(rings.modes[i]) * rings.weights[i]);
        }
        rings.scale = std::max(1.4826 * median_of(steps) / std::sqrt(2.0), 1e-9 * magnitude);
    }
    return rings;
}

/// The robust loss of a star's rings for the shape (alpha, r0), with its amplitude and constant
/// fitted by iteratively reweighted least squares (the soft L1 loss of fit_power_law); the
/// amplitude and the constant go to amplitude and constant where given.
double shape_loss(const ShapeRings& rings, double alpha, double r0, double* amplitude = nullptr,
                  double* constant = nullptr) {
    const std::size_t n = rings.radii.size();
    std::vector<double> shape(n);
    for (std::size_t i = 0; i < n; ++i) {
        shape[i] = std::pow(1.0 + (rings.radii[i] / r0) * (rings.radii[i] / r0), -0.5 * alpha);
    }
    std::vector<double> robust(n, 1.0);
    double a = 0.0;
    double b = 0.0;
    const auto residual = [&](std::size_t i) {
        return rings.weights[i] * (a * shape[i] + b - rings.modes[i]) / rings.scale;
    };
    for (int round = 0; round < 8; ++round) {
        // Weighted least squares of a shape + b: the normal equations of two unknowns.
        double sww = 0.0;
        double sw = 0.0;
        double s1 = 0.0;
        double swy = 0.0;
        double sy = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double w = robust[i] * rings.weights[i] * rings.weights[i];
            sww += w * shape[i] * shape[i];
            sw += w * shape[i];
            s1 += w;
            swy += w * shape[i] * rings.modes[i];
            sy += w * rings.modes[i];
        }
        const double determinant = sww * s1 - sw * sw;
        if (!(std::abs(determinant) > 1e-300)) {
            break;
        }
        a = (swy * s1 - sw * sy) / determinant;
        b = (sww * sy - sw * swy) / determinant;
        for (std::size_t i = 0; i < n; ++i) {
            const double e = residual(i);
            robust[i] = 1.0 / std::sqrt(1.0 + e * e);
        }
    }
    double loss = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double e = residual(i);
        loss += 2.0 * (std::sqrt(1.0 + e * e) - 1.0);
    }
    if (amplitude != nullptr) {
        *amplitude = a;
    }
    if (constant != nullptr) {
        *constant = b;
    }
    return loss;
}

/// The shape (alpha, r0) that fits the rings of all the stars given best together, each with an
/// amplitude and a constant of its own: the least sum over the stars of how much worse the shape
/// fits a star's rings than its own fit, per ring (each star counts alike, however many rings it
/// has and however bright it is), that misfit taken at most 4 times halo_shape_misfit_limit (so
/// that one star of another shape cannot pull the others' shape to its own); on a grid of alpha
/// (0.3 to 8 in steps of 0.1) and of ln r0 (0.3 pixels to 4 times the largest reach, 48 steps),
/// then on a grid 20 times finer about the best point.
std::pair<double, double> fit_shared_shape(const std::vector<const ShapeRings*>& stars,
                                           double largest_reach) {
    const double low = std::log(0.3);
    const double high = std::log(std::max(4.0 * largest_reach, 1.0));
    const double r0_step = (high - low) / 48.0;
    std::vector<double> own;
    for (const ShapeRings* rings : stars) {
        own.push_back(shape_loss(*rings, rings->own.alpha, rings->own.r0));
    }
    const auto total = [&](double alpha, double log_r0) {
        double sum = 0.0;
        for (std::size_t s = 0; s < stars.size(); ++s) {
            const double misfit = (shape_loss(*stars[s], alpha, std::exp(log_r0)) - own[s]) /
                                  static_cast<double>(stars[s]->radii.size());
            sum += std::min(misfit, 4.0 * halo_shape_misfit_limit);
        }
        return sum;
    };
    double best_alpha = 2.5;
    double best_log_r0 = low;
    double best = std::numeric_limits<double>::infinity();
    for (int i = 0; i <= 77; ++i) {
        const double alpha = 0.3 + 0.1 * i;
        for (int j = 0; j <= 48; ++j) {
            const double log_r0 = low + r0_step * j;
            const double loss = total(alpha, log_r0);
            if (loss < best) {
                best = loss;
                best_alpha = alpha;
                best_log_r0 = log_r0;
            }
        }
    }
    const double centre_alpha = best_alpha;
    const double centre_log_r0 = best_log_r0;
    for (int i = -20; i <= 20; ++i) {
        const double alpha = std::clamp(centre_alpha + 0.005 * i, 0.3, 8.0);
        for (int j = -20; j <= 20; ++j) {
            const double log_r0 = std::clamp(centre_log_r0 + r0_step * j / 20.0, low, high);
            const double loss = total(alpha, log_r0);
            if (loss < best) {
                best = loss;
                best_alpha = alpha;
                best_log_r0 = log_r0;
            }
        }
    }
    return {best_alpha, std::exp(best_log_r0)};
}

/// The amplitude of a star for a shape from its inner rings (ShapeRings::inner): the weighted
/// median of the ratios of their medians to the shape, weighted by the ring's pixels and the
/// shape's square over the square of its scatter; and how many rings it was measured on.
std::pair<double, std::size_t> inner_amplitude(const ShapeRings& rings, double alpha, double r0) {
    std::vector<std::pair<double, double>> ratios;
    for (std::size_t i = 0; i < rings.radii.size(); ++i) {
        if (rings.inner[i] == 0) {
            continue;
        }
        const double h =
            std::pow(1.0 + (rings.radii[i] / r0) * (rings.radii[i] / r0), -0.5 * alpha);
        const double spread = std::max(rings.scatters[i], 1e-30);
        ratios.emplace_back(rings.medians[i] / h, rings.pixels[i] * h * h / (spread * spread));
    }
    if (ratios.empty()) {
        return {0.0, 0};
    }
    std::sort(ratios.begin(), ratios.end());
    double sum = 0.0;
    for (const auto& r : ratios) {
        sum += r.second;
    }
    double running = 0.0;
    for (const auto& r : ratios) {
        running += r.second;
        if (running >= 0.5 * sum) {
            return {r.first, ratios.size()};
        }
    }
    return {ratios.back().first, ratios.size()};
}

/// The fewest inner rings for a star's amplitude, and the fewest measured rings for its shape to
/// be judged (as for a power law of its own).
constexpr std::size_t least_amplitude_rings = 3;
constexpr std::size_t least_shape_rings = 5;

/// What the shared shape gives each star: per plane its power law, or none where it keeps its own.
struct SharedShape {
    bool sought = false;
    bool used = false;
    /// Per plane the shape.
    std::vector<double> alpha;
    std::vector<double> r0;
    /// Per star: whether it shares it, its misfit (the largest over the planes), its inner rings
    /// (the fewest over the planes), and per plane its power law.
    std::vector<std::uint8_t> shares;
    std::vector<double> misfit;
    std::vector<std::size_t> amplitude_rings;
    std::vector<std::vector<std::optional<PowerLaw>>> laws;
    /// Why it was refused, where it was.
    std::string refusal;
};

/// The shape the measured stars share (Wing shape: Shared): per plane the shape fitted to the
/// rings of the stars that share it; a star shares it where it has enough rings and inner rings
/// in every plane and the shape fits its rings at most halo_shape_misfit_limit worse per ring
/// than its own fit, the worst of them left out first and the shape fitted again without it.
SharedShape share_shape(const std::vector<StarModel>& models, const RunSettings& settings,
                        std::size_t channels) {
    SharedShape result;
    const std::size_t count = models.size();
    result.shares.assign(count, 0);
    result.misfit.assign(count, std::numeric_limits<double>::quiet_NaN());
    result.amplitude_rings.assign(count, 0);
    result.laws.assign(count, {});
    std::vector<std::size_t> measured;
    for (std::size_t s = 0; s < count; ++s) {
        if (models[s].measured) {
            measured.push_back(s);
        }
    }
    if (measured.size() < 2) {
        result.refusal = "fewer than two stars were measured";
        return result;
    }
    result.sought = true;
    // The planes of the shape: the sum of the channels, or each channel.
    const std::size_t planes = settings.shared ? 1 : channels;
    const auto plane_of = [&](std::size_t p) { return settings.shared ? channels : p; };
    std::vector<std::vector<ShapeRings>> rings(count, std::vector<ShapeRings>(planes));
    std::vector<std::size_t> taking;
    double largest_reach = 0.0;
    for (const std::size_t s : measured) {
        bool usable = true;
        std::size_t fewest = std::numeric_limits<std::size_t>::max();
        for (std::size_t p = 0; p < planes; ++p) {
            const PowerLaw own = models[s].profiles[settings.shared ? 0 : p].law;
            rings[s][p] = shape_rings(models[s].stats[plane_of(p)], own);
            const ShapeRings& r = rings[s][p];
            const auto inner =
                static_cast<std::size_t>(std::count(r.inner.begin(), r.inner.end(), 1U));
            fewest = std::min(fewest, inner);
            usable = usable && own.ok && r.radii.size() >= least_shape_rings &&
                     inner >= least_amplitude_rings && r.scale > 0.0;
        }
        result.amplitude_rings[s] = fewest;
        if (usable) {
            taking.push_back(s);
            largest_reach = std::max(largest_reach, models[s].reach);
        }
    }
    const std::size_t usable = taking.size();
    result.alpha.assign(planes, std::numeric_limits<double>::quiet_NaN());
    result.r0.assign(planes, std::numeric_limits<double>::quiet_NaN());
    while (taking.size() >= 2) {
        std::vector<double> worst_misfit(count, -std::numeric_limits<double>::infinity());
        for (std::size_t p = 0; p < planes; ++p) {
            std::vector<const ShapeRings*> given;
            for (const std::size_t s : taking) {
                given.push_back(&rings[s][p]);
            }
            const auto [alpha, r0] = fit_shared_shape(given, largest_reach);
            result.alpha[p] = alpha;
            result.r0[p] = r0;
            for (const std::size_t s : taking) {
                const ShapeRings& r = rings[s][p];
                const double own = shape_loss(r, r.own.alpha, r.own.r0);
                const double shared = shape_loss(r, alpha, r0);
                worst_misfit[s] =
                    std::max(worst_misfit[s], (shared - own) / static_cast<double>(r.radii.size()));
            }
        }
        std::size_t worst = taking.front();
        for (const std::size_t s : taking) {
            result.misfit[s] = worst_misfit[s];
            if (worst_misfit[s] > worst_misfit[worst]) {
                worst = s;
            }
        }
        if (worst_misfit[worst] <= halo_shape_misfit_limit) {
            break;
        }
        taking.erase(std::find(taking.begin(), taking.end(), worst));
    }
    if (taking.size() < 2) {
        result.refusal = usable < 2 ? "no two stars have rings enough for it"
                                    : "the stars' rings do not fit one shape";
        // Every judged star keeps its own; the misfits stay as judged.
        return result;
    }
    result.used = true;
    for (const std::size_t s : taking) {
        result.shares[s] = 1;
        result.laws[s].assign(planes, std::nullopt);
        std::size_t fewest = std::numeric_limits<std::size_t>::max();
        for (std::size_t p = 0; p < planes; ++p) {
            const ShapeRings& r = rings[s][p];
            const auto [amplitude, used] = inner_amplitude(r, result.alpha[p], result.r0[p]);
            fewest = std::min(fewest, used);
            double fitted_amplitude = 0.0;
            double constant = 0.0;
            (void)shape_loss(r, result.alpha[p], result.r0[p], &fitted_amplitude, &constant);
            result.laws[s][p] = PowerLaw{.ok = true,
                                         .amplitude = amplitude,
                                         .r0 = result.r0[p],
                                         .alpha = result.alpha[p],
                                         .constant = constant};
        }
        result.amplitude_rings[s] = fewest;
    }
    return result;
}

// --- The process ---------------------------------------------------------------------------------

class HaloRemoval final : public Process {
  public:
    HaloRemoval() : Process(halo_removal_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (parameters.real("x") < 0.0 || parameters.real("y") < 0.0) {
            return "Halo Removal needs the star's position: set Star x and Star y, in pixels from "
                   "the top left corner of the image.";
        }
        if (parameters.boolean("disc") &&
            (parameters.real("disc_x") < 0.0) != (parameters.real("disc_y") < 0.0)) {
            return "Halo Removal: set both Disc x and Disc y, or neither (-1 each) to look for the "
                   "disc about the star.";
        }
        const HaloStarList more = read_stars(parameters.text("more_stars"));
        if (!more.problem.empty()) {
            return "Halo Removal: More stars: " + more.problem;
        }
        if (more.positions.size() + 1 > halo_most_stars) {
            return "Halo Removal measures at most " + std::to_string(halo_most_stars) +
                   " stars in one step: Star x and Star y and " +
                   std::to_string(halo_most_stars - 1) +
                   " positions of More stars; More stars "
                   "holds " +
                   std::to_string(more.positions.size()) + ".";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        const double x = parameters.real("x");
        const double y = parameters.real("y");
        if (x >= static_cast<double>(size.width) || y >= static_cast<double>(size.height)) {
            return "Halo Removal: the position (" + fixed(x, 1) + ", " + fixed(y, 1) +
                   ") lies outside the image of " + std::to_string(size.width) + " x " +
                   std::to_string(size.height) +
                   " pixels; give the star's position in pixels from the top left corner.";
        }
        const HaloStarList more = read_stars(parameters.text("more_stars"));
        for (std::size_t k = 0; k < more.positions.size(); ++k) {
            const HaloStarPosition& p = more.positions[k];
            if (p.x >= static_cast<double>(size.width) || p.y >= static_cast<double>(size.height)) {
                return "Halo Removal: position " + std::to_string(k + 1) + " of More stars (" +
                       fixed(p.x, 1) + ", " + fixed(p.y, 1) + ") lies outside the image of " +
                       std::to_string(size.width) + " x " + std::to_string(size.height) +
                       " pixels.";
            }
        }
        const double disc_x = parameters.real("disc_x");
        const double disc_y = parameters.real("disc_y");
        if (parameters.boolean("disc") && (disc_x >= static_cast<double>(size.width) ||
                                           disc_y >= static_cast<double>(size.height))) {
            return "Halo Removal: the disc's position (" + fixed(disc_x, 1) + ", " +
                   fixed(disc_y, 1) + ") lies outside the image of " + std::to_string(size.width) +
                   " x " + std::to_string(size.height) +
                   " pixels; give it in pixels from the top left corner, or -1 for none.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<FittedModel>
    model_fitted(const ParameterSet& parameters) const override {
        if (parameters.choice("result") != "corrected") {
            return std::nullopt;
        }
        FittedModel fitted{
            .name = "Halo", .model = parameters, .correction = parameters, .divides = false};
        fitted.model.set("result", std::string("model"));
        fitted.correction.set("result", std::string("model"));
        return fitted;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        return run(input, parameters, context, nullptr);
    }

    [[nodiscard]] Image compute_with_model(const Image& input, const ParameterSet& parameters,
                                           const ExecutionContext& context,
                                           Image& model) const override {
        model = Image(input.width(), input.height(), input.channels());
        model.metadata() = input.metadata();
        return run(input, parameters, context, &model);
    }

  private:
    static Image run(const Image& input, const ParameterSet& parameters,
                     const ExecutionContext& context, Image* model);
};

/// "Halo Removal, star 2 at 812.4, 300.0: ..." for "Halo Removal: ..." of a star of several.
std::string of_star(const std::string& text, const HaloRemovalFindings& star) {
    const std::string head = "Halo Removal: ";
    const std::string named = "Halo Removal, star " + std::to_string(star.index + 1) + " at " +
                              fixed(star.given_x, 1) + ", " + fixed(star.given_y, 1) + ": ";
    return text.starts_with(head) ? named + text.substr(head.size()) : named + text;
}

/// The words of the summary of a measured star (the message of the run).
std::string summary_of(const HaloRemovalFindings& f, const RunSettings& settings) {
    const std::size_t channels = f.channels.size();
    std::string text = "Halo Removal: centre " + fixed(f.halo_x, 2) + ", " + fixed(f.halo_y, 2) +
                       ", core " + fixed(f.core_radius, 1) + " px, reach " + fixed(f.reach, 0) +
                       " px" + (f.reach_automatic ? " (found)" : "") + ", blend at " +
                       fixed(f.blend_radius, 0) + " px";
    if (settings.shared) {
        text += ", amplitudes";
        for (std::size_t c = 0; c < channels; ++c) {
            text += (c == 0 ? " " : ", ") + figure(f.amplitudes[c]);
        }
    }
    if (f.shape_shared) {
        text += ", shared shape";
    }
    const HaloDisc& disc = f.disc;
    if (disc.found) {
        text += ", disc at " + fixed(disc.x, 1) + ", " + fixed(disc.y, 1) + ", radius " +
                fixed(disc.outer, 1) + " px";
        if (disc.inner > 0.0) {
            text += ", hole " + fixed(disc.inner, 1) + " px";
        }
        text += ", edge " + fixed(disc.softness, 1) + " px, disc amplitudes";
        for (std::size_t c = 0; c < channels; ++c) {
            text += (c == 0 ? " " : ", ") + figure(disc.amplitude[c]);
        }
    } else if (settings.with_disc) {
        text += ", no disc";
    }
    if (settings.clamp) {
        text += ", clamped";
        for (std::size_t c = 0; c < channels; ++c) {
            text += (c == 0 ? " " : ", ") + fixed(100.0 * f.pixels_clamped[c], 1) + " %";
        }
        text += " of the pixels";
    }
    return text + ".";
}

/// The rank of a star in the order of measurement: a clipped star before the others, by the
/// radius of its flat top, the others by their height; a star not found last.
bool brighter(const Star& a, const Star& b) {
    if (a.found != b.found) {
        return a.found;
    }
    if (a.saturated != b.saturated) {
        return a.saturated;
    }
    if (a.saturated) {
        return a.plateau_radius > b.plateau_radius;
    }
    return a.height > b.height;
}

Image HaloRemoval::run(const Image& input, const ParameterSet& parameters,
                       const ExecutionContext& context, Image* model) {
    const std::size_t channels = input.channels();
    const std::size_t width = input.width();
    const std::size_t height = input.height();
    RunSettings settings;
    settings.output = parameters.choice("result") == "model" ? Output::model : Output::corrected;
    settings.shared = parameters.choice("channels") == "shared" && channels > 1;
    settings.strength = parameters.real("strength");
    settings.cap = parameters.boolean("ring_cap");
    settings.clamp = parameters.boolean("pixel_clamp");
    settings.free_halo = parameters.boolean("free_centre");
    settings.bound = parameters.real("centre_bound");
    settings.with_disc = parameters.boolean("disc");
    settings.disc_bound = parameters.real("disc_bound");
    settings.reach = parameters.real("reach");
    settings.shared_shape = parameters.choice("star_shape") == "shared";
    const Output output = settings.output;
    const double strength = settings.strength;
    const bool clamp = settings.clamp;

    // The stars: Star x and Star y, then the positions of More stars.
    std::vector<HaloStarPosition> positions{{parameters.real("x"), parameters.real("y")}};
    for (const HaloStarPosition& p : read_stars(parameters.text("more_stars")).positions) {
        positions.push_back(p);
    }
    const std::size_t count = positions.size();
    const bool alone = count == 1;
    std::vector<StarModel> models(count);
    std::vector<HaloRemovalFindings> found(count);
    const auto fresh = [&](std::size_t s) {
        HaloRemovalFindings f;
        f.index = s;
        f.given_x = positions[s].x;
        f.given_y = positions[s].y;
        f.shared = settings.shared;
        for (std::size_t c = 0; c < channels; ++c) {
            f.channels.push_back(channel_name(c, channels));
        }
        return f;
    };
    for (std::size_t s = 0; s < count; ++s) {
        found[s] = fresh(s);
        models[s].given = positions[s];
    }
    if (settings.with_disc && parameters.real("disc_x") >= 0.0 &&
        parameters.real("disc_y") >= 0.0) {
        models[0].disc_start =
            HaloStarPosition{parameters.real("disc_x"), parameters.real("disc_y")};
    }
    // Run-level cautions, after those of the stars.
    std::vector<std::string> run_warnings;
    std::vector<HaloCaution> run_kinds;
    std::size_t passes = 1;
    bool settled = true;
    double change = 0.0;
    SharedShape shared_shape;

    if (alone) {
        const Frame frame(input);
        measure_star(models[0], found[0], frame, settings, true, context);
    } else {
        // The order of measurement: the brightest first; a position that finds the same star as
        // one before it is measured once.
        const Frame plain(input);
        std::vector<Star> first(count);
        ExecutionContext quiet = context;
        quiet.progress = nullptr;
        for (std::size_t s = 0; s < count; ++s) {
            first[s] = find_star(plain, positions[s].x, positions[s].y, quiet);
            check_cancel(context);
        }
        std::vector<std::size_t> order;
        for (std::size_t s = 0; s < count; ++s) {
            for (std::size_t j = 0; j < s; ++j) {
                if (first[s].found && first[j].found && !found[j].same_as &&
                    std::hypot(first[s].x - first[j].x, first[s].y - first[j].y) <= 2.0) {
                    found[s].same_as = j;
                    break;
                }
            }
            if (!found[s].same_as) {
                order.push_back(s);
            }
        }
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return brighter(first[a], first[b]);
        });
        std::vector<float> others(channels * width * height, 0.0F);
        // Each pass's share of the progress: half of what is left.
        double pass_begin = 0.0;
        std::vector<std::vector<float>> before(count);
        std::vector<Box> before_box(count);
        for (passes = 1; passes <= halo_most_passes; ++passes) {
            const double pass_end = pass_begin + 0.5 * (0.87 - pass_begin);
            for (std::size_t k = 0; k < order.size(); ++k) {
                const std::size_t s = order[k];
                before[s] = std::move(models[s].stored);
                before_box[s] = models[s].masks.box;
                models[s].stored.clear();
                sum_others(others, models, s, width, height, channels);
                const Frame frame(input, &others);
                found[s] = fresh(s);
                found[s].order = k;
                const double begin = pass_begin + (pass_end - pass_begin) * static_cast<double>(k) /
                                                      static_cast<double>(order.size());
                const double end = pass_begin + (pass_end - pass_begin) *
                                                    static_cast<double>(k + 1) /
                                                    static_cast<double>(order.size());
                if (measure_star(models[s], found[s], frame, settings, false,
                                 context.part(begin, end))) {
                    store_model(models[s], width, channels, context);
                }
            }
            if (settings.shared_shape) {
                shared_shape = share_shape(models, settings, channels);
                for (std::size_t s = 0; s < count; ++s) {
                    if (!shared_shape.used || shared_shape.shares[s] == 0) {
                        continue;
                    }
                    sum_others(others, models, s, width, height, channels);
                    const Frame frame(input, &others);
                    build_model(models[s], found[s], frame, settings, shared_shape.laws[s],
                                context);
                    store_model(models[s], width, channels, context);
                }
            }
            change = 0.0;
            for (const std::size_t s : order) {
                change =
                    std::max(change, model_change(models[s], before[s], before_box[s], channels));
            }
            pass_begin = pass_end;
            context.report_progress(pass_end);
            if (order.size() <= 1 || (passes >= 2 && change <= halo_settled_change)) {
                break;
            }
        }
        if (passes > halo_most_passes) {
            passes = halo_most_passes;
            settled = false;
            run_warnings.push_back("Halo Removal: the models of the stars still changed by " +
                                   figure(change) + " noise widths in the last of " +
                                   std::to_string(halo_most_passes) +
                                   " passes, so their halos may be separated only roughly where "
                                   "they overlap. Compare Result: Halo model with the image.");
            run_kinds.push_back(HaloCaution::not_settled);
        }
        for (std::size_t s = 0; s < count; ++s) {
            if (const auto j = found[s].same_as) {
                caution(found[s], HaloCaution::same_star,
                        "Halo Removal: the position finds the same star as position " +
                            std::to_string(*j + 1) + " (" + fixed(positions[*j].x, 1) + ", " +
                            fixed(positions[*j].y, 1) + "), so it is measured once.");
            }
        }
        if (settings.shared_shape) {
            for (std::size_t s = 0; s < count; ++s) {
                found[s].shape_misfit = shared_shape.misfit[s];
                found[s].amplitude_rings = shared_shape.amplitude_rings[s];
                found[s].shape_shared = shared_shape.used && shared_shape.shares[s] != 0;
                if (shared_shape.used && models[s].measured && shared_shape.shares[s] == 0) {
                    caution(found[s], HaloCaution::own_shape,
                            std::isfinite(shared_shape.misfit[s])
                                ? "Halo Removal: the shape the stars share fits this star's "
                                  "rings worse than its own by " +
                                      figure(shared_shape.misfit[s]) +
                                      " per ring, so it keeps its own: its halo differs from "
                                      "the others'."
                                : "Halo Removal: this star has too few rings, or too few "
                                  "where its halo stands well above the background, to share "
                                  "the shape of the others, so it keeps its own.");
                }
            }
        }
    }
    if (settings.shared_shape && !shared_shape.used) {
        run_warnings.push_back("Halo Removal: Wing shape Shared needs at least two measured stars "
                               "whose rings fit one shape, and " +
                               (!shared_shape.refusal.empty() ? shared_shape.refusal
                                : count == 1 ? std::string("More stars lists none besides Star x "
                                                           "and Star y")
                                             : std::string("fewer than two stars were measured")) +
                               ", so each star keeps its own shape.");
        run_kinds.push_back(HaloCaution::shape_refused);
    }

    // The stars measured, in the order of the list.
    std::vector<std::size_t> active;
    for (std::size_t s = 0; s < count; ++s) {
        if (models[s].measured) {
            active.push_back(s);
        }
    }

    // Step 8: the model at every pixel, the correction, the clamp and the share below the
    // background.
    Image result;
    if (active.empty()) {
        if (model != nullptr) {
            std::fill(model->samples().begin(), model->samples().end(), 0.0F);
        }
        if (output == Output::model) {
            result = Image(width, height, channels);
            result.metadata() = input.metadata();
        } else {
            result = input;
        }
    } else {
        result = output == Output::model ? Image(width, height, channels) : input;
        result.metadata() = input.metadata();
        Box box = models[active.front()].masks.box;
        for (const std::size_t s : active) {
            const Box& b = models[s].masks.box;
            box = Box{.x0 = std::min(box.x0, b.x0),
                      .y0 = std::min(box.y0, b.y0),
                      .x1 = std::max(box.x1, b.x1),
                      .y1 = std::max(box.y1, b.y1)};
        }
        const std::size_t stars = active.size();
        const std::size_t rows = box.height();
        const auto slot = [&](std::size_t a, std::size_t c, std::size_t row) {
            return (a * channels + c) * rows + row;
        };
        std::vector<std::size_t> clamped(stars * channels * rows, 0);
        std::vector<std::size_t> modelled(stars * channels * rows, 0);
        std::vector<std::size_t> below(stars * channels * rows, 0);
        std::vector<std::size_t> judged(stars * channels * rows, 0);
        detail::parallel_for(
            rows * channels, rows_per_block, context.part(0.87, 1.0),
            [&](std::size_t begin, std::size_t end) {
                std::vector<double> neighbourhood;
                std::vector<double> radius(stars);
                std::vector<double> weights(stars);
                for (std::size_t index = begin; index < end; ++index) {
                    const std::size_t c = index / rows;
                    const std::size_t row = index % rows;
                    const std::size_t y = box.y0 + row;
                    const auto source = input.plane(c);
                    const auto target = result.plane(c);
                    for (std::size_t x = box.x0; x < box.x1; ++x) {
                        const std::size_t i = y * width + x;
                        double m = 0.0;
                        bool any = false;
                        bool kept = false;
                        std::size_t main = 0;
                        double largest = -1.0;
                        for (std::size_t a = 0; a < stars; ++a) {
                            const StarModel& star = models[active[a]];
                            weights[a] = 0.0;
                            const Box& b = star.masks.box;
                            if (x < b.x0 || y < b.y0 || x >= b.x1 || y >= b.y1) {
                                continue;
                            }
                            const double r = distance(x, y, star.hx, star.hy);
                            radius[a] = r;
                            if (r >= star.reach) {
                                continue;
                            }
                            if ((star.masks.at(x, y) & Flag::clipped_sample) != 0) {
                                kept = true;
                                break;
                            }
                            const double weight = star.weight_at(x, y, r);
                            if (!(weight > 0.0)) {
                                continue;
                            }
                            weights[a] = weight;
                            const double term =
                                strength * weight *
                                (star.wing_level(c, r) + star.disc_level(c, i, width));
                            m += term;
                            any = true;
                            if (term > largest) {
                                largest = term;
                                main = a;
                            }
                        }
                        if (kept || !any) {
                            continue;
                        }
                        const double px = static_cast<double>(x) + 0.5;
                        const double py = static_cast<double>(y) + 0.5;
                        if (clamp && m > 0.0) {
                            // The pixel itself and the 5 x 5 median about it, less the background
                            // plane of the star whose model is largest there: the subtraction
                            // takes neither below the plane.
                            const StarModel& star = models[active[main]];
                            const Plane plane{.channel = c,
                                              .background = star.backgrounds[c].plane,
                                              .cx = star.hx,
                                              .cy = star.hy,
                                              .scale = star.reach};
                            neighbourhood.clear();
                            for (std::size_t yy = y >= 2 ? y - 2 : 0;
                                 yy <= std::min(y + 2, height - 1); ++yy) {
                                for (std::size_t xx = x >= 2 ? x - 2 : 0;
                                     xx <= std::min(x + 2, width - 1); ++xx) {
                                    const float v = source[yy * width + xx];
                                    if (std::isfinite(v)) {
                                        neighbourhood.push_back(v);
                                    }
                                }
                            }
                            if (!neighbourhood.empty()) {
                                const double limit =
                                    std::max(0.0, std::min(median_of(neighbourhood),
                                                           static_cast<double>(source[i])) -
                                                      plane.background_at(px, py));
                                ++modelled[slot(main, c, row)];
                                if (m > limit) {
                                    m = limit;
                                    ++clamped[slot(main, c, row)];
                                }
                            }
                        }
                        const float layer = detail::float_result(m);
                        if (output == Output::model) {
                            target[i] = layer;
                        } else {
                            target[i] = detail::blend_sample(BlendMode::subtract, source[i], layer);
                        }
                        if (model != nullptr) {
                            model->plane(c)[i] = layer;
                        }
                        // The share below the background, over the measured pixels of each star
                        // outside the core's ramp.
                        for (std::size_t a = 0; a < stars; ++a) {
                            const StarModel& star = models[active[a]];
                            if (!(weights[a] > 0.0) || !star.masks.measured(x, y) ||
                                distance(x, y, star.star.x, star.star.y) <
                                    core_ramp * star.star.core) {
                                continue;
                            }
                            const Plane plane{.channel = c,
                                              .background = star.backgrounds[c].plane,
                                              .cx = star.hx,
                                              .cy = star.hy,
                                              .scale = star.reach};
                            const double noise = std::max(
                                star.backgrounds[c].width,
                                interpolate(star.noise_radii[c], star.noise_values[c], radius[a]));
                            const double left =
                                static_cast<double>(source[i]) - m - plane.background_at(px, py);
                            ++judged[slot(a, c, row)];
                            if (left < -below_noise_widths * noise) {
                                ++below[slot(a, c, row)];
                            }
                        }
                    }
                }
            });
        for (std::size_t a = 0; a < stars; ++a) {
            HaloRemovalFindings& f = found[active[a]];
            f.pixels_clamped.assign(channels, 0.0);
            f.below_background.assign(channels, 0.0);
            f.below_background_beyond.assign(channels, 0.0);
            for (std::size_t c = 0; c < channels; ++c) {
                std::size_t clamped_sum = 0;
                std::size_t modelled_sum = 0;
                std::size_t below_sum = 0;
                std::size_t judged_sum = 0;
                for (std::size_t row = 0; row < rows; ++row) {
                    clamped_sum += clamped[slot(a, c, row)];
                    modelled_sum += modelled[slot(a, c, row)];
                    below_sum += below[slot(a, c, row)];
                    judged_sum += judged[slot(a, c, row)];
                }
                if (modelled_sum > 0) {
                    f.pixels_clamped[c] =
                        static_cast<double>(clamped_sum) / static_cast<double>(modelled_sum);
                }
                if (judged_sum > 0) {
                    f.below_background[c] =
                        static_cast<double>(below_sum) / static_cast<double>(judged_sum);
                }
                f.below_background_beyond[c] = models[active[a]].backgrounds[c].below;
            }
            f.measured = true;
            if (output == Output::corrected) {
                const auto excess = [&](std::size_t c) {
                    return f.below_background[c] - f.below_background_beyond[c];
                };
                std::size_t worst = 0;
                for (std::size_t c = 1; c < channels; ++c) {
                    if (excess(c) > excess(worst)) {
                        worst = c;
                    }
                }
                if (excess(worst) > halo_below_background_warning) {
                    caution(f, HaloCaution::below_background,
                            "Halo Removal: after the correction " +
                                fixed(100.0 * f.below_background[worst], 1) +
                                " % of the pixels between the core and the reach lie more than 2 "
                                "widths below the background (its width, or the noise of their "
                                "ring where that is larger) in " +
                                f.channels[worst] + ", against " +
                                fixed(100.0 * f.below_background_beyond[worst], 1) +
                                " % beyond the reach: the halo may be over-subtracted, or the "
                                "structure beneath taken with it. Compare Result: Halo model "
                                "with the image; a lower Strength or a smaller Reach takes "
                                "less.");
                }
            }
        }
    }

    // The findings: those of every star, and at the top those of the first with the cautions
    // of the whole run.
    auto findings = std::make_shared<HaloRemovalFindings>();
    std::vector<std::string> messages;
    if (!alone) {
        for (HaloRemovalFindings& f : found) {
            for (std::string& warning : f.warnings) {
                warning = of_star(warning, f);
            }
        }
    }
    *findings = found[0];
    findings->warnings.clear();
    findings->caution_kinds.clear();
    for (const HaloRemovalFindings& f : found) {
        findings->warnings.insert(findings->warnings.end(), f.warnings.begin(), f.warnings.end());
        findings->caution_kinds.insert(findings->caution_kinds.end(), f.caution_kinds.begin(),
                                       f.caution_kinds.end());
        if (f.measured) {
            messages.push_back(alone ? summary_of(f, settings)
                                     : of_star(summary_of(f, settings), f));
        }
    }
    findings->warnings.insert(findings->warnings.end(), run_warnings.begin(), run_warnings.end());
    findings->caution_kinds.insert(findings->caution_kinds.end(), run_kinds.begin(),
                                   run_kinds.end());
    findings->passes = passes;
    findings->settled = settled;
    findings->change = change;
    HaloShape& shape = findings->shape;
    shape.sought = shared_shape.sought;
    shape.used = shared_shape.used;
    if (shared_shape.used) {
        for (std::size_t s = 0; s < count; ++s) {
            if (shared_shape.shares[s] != 0) {
                shape.stars.push_back(s);
            }
        }
        for (std::size_t c = 0; c < channels; ++c) {
            const std::size_t p = settings.shared ? 0 : c;
            shape.alpha.push_back(shared_shape.alpha[p]);
            shape.r0.push_back(shared_shape.r0[p]);
        }
    }
    findings->stars = std::move(found);
    if (!alone) {
        messages.push_back(
            "Halo Removal: " + std::to_string(active.size()) + " of " + std::to_string(count) +
            " stars measured, separated in " + std::to_string(passes) + " passes" +
            (settled ? "" : " (not settled)") +
            (shape.used ? ", " + std::to_string(shape.stars.size()) + " sharing one shape" : "") +
            ".");
    }
    for (const std::string& warning : findings->warnings) {
        context.report_caution(warning);
    }
    for (const std::string& message : messages) {
        context.report_message(message);
    }
    context.report_findings(std::shared_ptr<const HaloRemovalFindings>(findings));
    return result;
}

// --- The list of stars and the proposal ----------------------------------------------------------

HaloStarList read_stars(std::string_view text) {
    HaloStarList list;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        std::size_t end = text.find_first_of(";\n", begin);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string part(text.substr(begin, end - begin));
        begin = end + 1;
        for (char& c : part) {
            if (c == ',' || c == '\t' || c == '\r') {
                c = ' ';
            }
        }
        std::istringstream stream(part);
        stream.imbue(std::locale::classic());
        std::vector<double> numbers;
        std::string word;
        while (stream >> word) {
            std::istringstream number(word);
            number.imbue(std::locale::classic());
            double value = 0.0;
            number >> value;
            if (!number || !number.eof() || !std::isfinite(value)) {
                list.problem = "'" + word +
                               "' is not a number; give positions as x, y in pixels, "
                               "separated by semicolons.";
                list.positions.clear();
                return list;
            }
            numbers.push_back(value);
        }
        if (numbers.empty()) {
            continue;
        }
        if (numbers.size() != 2) {
            list.problem = "'" + std::string(part) +
                           "' is not one position; give positions as "
                           "x, y in pixels, separated by semicolons.";
            list.positions.clear();
            return list;
        }
        if (numbers[0] < 0.0 || numbers[1] < 0.0) {
            list.problem = "a position lies left of or above the image; x and y are 0 or more.";
            list.positions.clear();
            return list;
        }
        list.positions.push_back({numbers[0], numbers[1]});
    }
    return list;
}

std::string stars_text(std::span<const HaloStarPosition> positions) {
    std::string text;
    for (const HaloStarPosition& p : positions) {
        text += (text.empty() ? "" : "; ") + fixed(p.x, 1) + ", " + fixed(p.y, 1);
    }
    return text;
}

std::vector<HaloStarProposal> propose_stars(const Image& image, std::size_t most,
                                            const ExecutionContext& context) {
    std::vector<HaloStarProposal> proposals;
    if (most == 0 || image.width() < 8 || image.height() < 8) {
        return proposals;
    }
    const Frame frame(image);
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    // The sources of the brightness, by their area, clipped ones first.
    Image plane = Image::uninitialized(width, height, 1);
    {
        const auto target = plane.plane(0);
        for (std::size_t i = 0; i < width * height; ++i) {
            target[i] = image.channels() >= 3 ? detail::float_result(frame.brightness(i))
                                              : frame.sample(0, i);
        }
    }
    check_cancel(context);
    const detail::StarCandidates found = detail::find_star_candidates(
        plane, detail::StarDetectionSettings{}, context.part(0.0, 0.3));
    struct Candidate {
        double x;
        double y;
        std::size_t area;
        double peak;
    };
    std::vector<Candidate> candidates;
    for (std::size_t k = 1; k < found.parts.size(); ++k) {
        const detail::StarCandidate& part = found.parts[k];
        // Not a piece of a spike, nor a hot pixel; a star with a wide halo is no compact source
        // for the detection, so the size does not count here: the search for the star's centre
        // and the level of its halo decide.
        if (part.spike || part.attached || part.sharper_than_star) {
            continue;
        }
        candidates.push_back({part.shape.x / part.shape.n + 0.5, part.shape.y / part.shape.n + 0.5,
                              part.area, std::isfinite(part.peak) ? part.peak : 0.0});
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate& a, const Candidate& b) {
                         return a.area != b.area ? a.area > b.area : a.peak > b.peak;
                     });
    const std::size_t tried = std::min(candidates.size(), 4 * most);
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    for (std::size_t k = 0; k < tried; ++k) {
        check_cancel(context);
        context.report_progress(0.3 + 0.7 * static_cast<double>(k) / static_cast<double>(tried));
        const Star star = find_star(frame, candidates[k].x, candidates[k].y, quiet);
        if (!star.found) {
            continue;
        }
        bool near = false;
        for (const HaloStarProposal& p : proposals) {
            near = near || std::hypot(p.x - star.x, p.y - star.y) < search_radius;
        }
        if (near) {
            continue;
        }
        const ReachProfile profile =
            reach_profile(frame, star, quiet, std::max(512.0, 64.0 * star.core));
        if (!(profile.level >= halo_worth_level) || !(profile.reach >= 4.0 * star.core)) {
            continue;
        }
        proposals.push_back({.x = star.x,
                             .y = star.y,
                             .saturated = star.saturated,
                             .core = star.core,
                             .reach = profile.reach,
                             .level = profile.level});
    }
    std::stable_sort(
        proposals.begin(), proposals.end(),
        [](const HaloStarProposal& a, const HaloStarProposal& b) { return a.level > b.level; });
    if (proposals.size() > most) {
        proposals.resize(most);
    }
    context.report_progress(1.0);
    return proposals;
}

} // namespace

std::unique_ptr<Process> make_halo_removal() { return std::make_unique<HaloRemoval>(); }

} // namespace starbench::processes

namespace starbench {

HaloStarList read_halo_stars(std::string_view text) { return processes::read_stars(text); }

std::string halo_stars_text(std::span<const HaloStarPosition> positions) {
    return processes::stars_text(positions);
}

std::vector<HaloStarProposal> propose_halo_stars(const Image& image, std::size_t most,
                                                 const ExecutionContext& context) {
    return processes::propose_stars(image, most, context);
}

} // namespace starbench
