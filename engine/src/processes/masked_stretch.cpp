// SPDX-License-Identifier: GPL-3.0-or-later

// masked_stretch: distribute the requested change in sky level over a sequence of passes.
// A pixel supplies its own mask for the next pass. Near black we apply almost all of the
// correction. At a bright stellar core the mask leaves very little room for further gain.
//
// Sources. Masked stretching is an established technique among astrophotographers; the process
// is built from public descriptions of it, and no code was read. Juan Conejero (Pleiades
// Astrophoto) announced the tool MaskedStretch of PixInsight 1.8.1 in the thread "New
// MaskedStretch Tool" of the PixInsight Forum, 23 January 2014,
// https://pixinsight.com/forum/index.php?threads/new-maskedstretch-tool.6420/, crediting the
// technique to Carlos Sonnenstein: several weaker midtone transfer functions applied one after
// another, each masked with the image the step before left, strictly as a point operation, to a
// target value of the background that a region of interest may measure. V. Peris, "Dynamic
// Range and Local Contrast", tutorial, Pleiades Astrophoto,
// https://pixinsight.com/tutorials/NGC7023-HDR/, describes the earlier script of the technique
// the same way, as masked histogram transformations repeated up to a chosen mean background.
// C. van den Berge, CEDIC 2017, slide 30, shows the settings used here:
// https://www.cedic.at/arc/c17/dwn/pub/CEDIC17_L04_Christian_vd_Berge.pdf#page=30.
// We solve a scalar problem once: starting at the median of the selected reference samples,
// reach the requested background after N iterations.
// Each iteration derives a weight from the current pixel and applies the same weight to
// the channel increments. The lower quantile sets the clipping threshold. See also
// midtone_transfer.h for the transfer function and the published
// description cited there.
//
// Method, for an image whose samples lie from 0 to 1:
//
// 1. Black point b: the finite samples of all channels together, sorted, give b at the rank
//    floor(share * count) (black_point_rank), at least 0. With a share of 0 it is the darkest
//    sample. Every sample v becomes x = (v - b) / (1 - b), 0 at or below b and 1 at or above 1
//    (masked_normalised), NaN staying NaN.
// 2. Background: in each channel, the median of the samples of the background area (the whole
//    image or a rectangle of it) that lie above Floor and at or below Ceiling, in the image as it
//    is; spread as in 1. Channels without a sample above Floor take no part; where no channel has
//    one between the limits but samples lie above Ceiling, the image is left as it is if the
//    median of its samples above Floor (the mean over the channels) lies at or above the target,
//    as an image stretched before, and refused as below otherwise. A channel whose sky lies
//    above Ceiling, so that the limits catch only the faint end of its noise and the background
//    would end far above the target, is refused with a message (sky_above_ceiling). The public
//    descriptions (Sources) leave open whether the limits apply before or after the black point.
//    After it, they would catch a flat sky above Ceiling, but not one whose black point lies at
//    0 (frames with borders of 0) or far below the sky (a gradient): there they would again catch
//    only the faint end of the noise, and the result would not show it. Starbench applies them to
//    the image as it is, whatever the black point: where they catch the sky they measure it, and
//    where they miss it the process says so instead of returning a wrong background.
// 3. Midtone m of every step: the one with which the given number of steps takes a pixel whose
//    channels are the background levels of 2 to a mean of the target over its channels
//    (step_midtone_for, by bisection on m between 1e-12 and 1/2).
// 4. Steps: n times, at every pixel, k = the mean (or the largest) of its channels that are not
//    NaN, and every such channel x becomes t + k (x - t) with t = ((m - 1) x) / ((2m - 1) x - m)
//    (protection, masked_step). The result is rounded once to float.
//
// What the documents say and what is reconstructed. Documented in the announcement: iterated
// midtone transfer functions, each masked by the image as the previous one left it; a point
// operation without blurring of the masks; a target value for the background, which a region of
// interest limits to a part of the image. The CEDIC example uses a target of 0.125, 100 steps,
// a clipping fraction of 0.0005, intensity and limits of 0 and 0.05. Starbench presents
// clipping as a percentage (0.05 %). Starbench uses the medians within the limits to find
// a common midtone. The mix is t + k (x - t), where k is the intensity (mean) or value
// (maximum) before the step. We choose the rank of the black point, limit it to at least 0
// and use the vector of channel medians for the background of a colour image. We solve by
// bisection for their mean to reach the target. An approximate target
// for the median in the cited description does not specify that solver. The selection includes
// the upper endpoint only. The announcement says that the tool computes the curves of its steps
// otherwise than the earlier script, without saying how; whether the steps share one midtone,
// and how they mix, is open. Two tutorials of users, "The ArcsinhStretch and MaskedStretch" of
// Madratter's AstroImaging
// (https://astroimages.weebly.com/the-arcsinhstretch-and-maskedstretch.html) and "Using
// MaskedStretch for better stars" of DSLR Astrophotography
// (https://dslr-astrophotography.com/maskedstretch-stars/), report rings or dark spots in bright
// stars with too few iterations (ten); the reconstruction gives a curve that falls somewhere only
// for midtones below about 0.047 (few steps on a very dark background or to a high target), so a
// star field at 10 and at 2 steps would show whether the rings come from the curve itself.
//
// Special values. NaN samples stay NaN (their bits kept) and take no part in a pixel's
// protection; infinite samples count as 0 and 1, values beyond 0 and 1 are clipped as in the
// other stretches. Samples that are not finite take no part in the black point and the
// background.
//
// Precision and threads. Every pixel goes through its steps in double precision on its own and
// is rounded once to float, so the result does not depend on the number of threads or on the
// order of the pixels. The statistics are exact (radix selection, statistics_range.h). The CPU
// computes several pixels side by side in the vector registers of the processor where it can
// (masked_steps_lanes.h, MaskedStepsPath), with the same operations on the same doubles in the
// same order as for one pixel, so with the same bits; the path is chosen at run time from the
// instruction sets of the processor, and the scalar one stays the reference.
//
// On a GPU device (compute_on_gpu) the statistics and the midtone are computed as above on the
// CPU, and a kernel (masked_stretch.comp) computes the steps, rounding each operation as the CPU
// does, in the same order, on the same doubles: the result is the CPU's bit for bit (tolerance
// 0), in either way of the prelude's 64-bit arithmetic (gpu/float64_way.h); the native way takes
// a fraction of the operations of the emulation, where a division is a loop of 64 steps. The mean
// of two or four channels is a product with 1/2 or 1/4, the same rounding of the same number, and
// that of three is corrected from the product with the double nearest 1/3 (f64_div_by_three).
// The kernel runs on tiles of at most masked_tile_pixels and splits the steps of a tile over
// several runs (passes) that keep the doubles in the scratch planes of the tile, so that a run
// stays short whatever the steps and the tiles stay large. Images with more than
// masked_stretch_gpu_channels channels are computed on the CPU, and the process says so.
//
// One channel of few values (masked_steps_table.h): where the samples of a one-channel image
// take few distinct values, as 8-bit and 16-bit data do, the CPU computes the steps once for
// each distinct value and looks the results up, the scalar steps' bits; this is decided on a
// sample of the image and taken before the steps on any device, since it is exact and faster
// than a GPU there.
//
// The fast variant (compute_fast_on_gpu, GpuAccuracy::fast) measures as above on the CPU and
// computes the steps in the device's native 32-bit floating point (masked_stretch_fast.comp).
// Each pixel carries a bound on its error through the steps; a pixel whose bound exceeds
// fast_masked_marked_bound is marked and computed again on the CPU, exactly, so every sample
// lies within fast_masked_tolerance (1e-4) of the CPU's result. The derivation is at the top of
// the kernel. 1e-4 is about 6.5 levels of 16-bit data and a fortieth of a level of an 8-bit
// display, far below the noise of a stretched sky; the declaration lets a program keep steps
// computed so (FastGpuImplementation::may_be_kept).

#include "processes/masked_stretch.h"

#include "gpu/tiled_kernel.h"
#include "kernels/masked_stretch.comp.h"
#include "kernels/masked_stretch_fast.comp.h"
#include "process/parallel.h"
#include "processes/background_area.h"
#include "processes/masked_steps_table.h"
#include "processes/masked_steps_vector.h"
#include "statistics_range.h"
#include "text/number_text.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <ios>
#include <iterator>
#include <limits>
#include <locale>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail {

MaskedChain MaskedChain::make(double black, double midtone, std::size_t steps,
                              StretchProtection protection) {
    MaskedChain chain;
    chain.black = black;
    chain.scale = 1.0 / (1.0 - black);
    chain.midtone = midtone;
    chain.numerator_factor = midtone - 1.0;
    chain.denominator_factor = 2.0 * midtone - 1.0;
    chain.steps = steps;
    chain.protection = protection;
    return chain;
}

double protection(const MaskedChain& chain, std::span<const double> values) {
    double weight = 0.0;
    std::size_t count = 0;
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        if (count == 0) {
            weight = value;
        } else if (chain.protection == StretchProtection::mean) {
            weight = weight + value;
        } else {
            weight = std::max(weight, value);
        }
        ++count;
    }
    if (chain.protection == StretchProtection::mean && count > 1) {
        weight = weight / static_cast<double>(count);
    }
    return weight;
}

void masked_step(const MaskedChain& chain, std::span<double> values) {
    const double k = protection(chain, values);
    for (double& x : values) {
        if (std::isnan(x)) {
            continue;
        }
        const double t =
            (chain.numerator_factor * x) / (chain.denominator_factor * x - chain.midtone);
        x = t + k * (x - t);
    }
}

void masked_steps(const MaskedChain& chain, std::span<double> values) {
    for (std::size_t i = 0; i < chain.steps; ++i) {
        masked_step(chain, values);
    }
}

namespace {

/// The mean of the channels of the background pixel after the steps with the midtone m.
double mean_after(std::span<const double> background, double midtone, std::size_t steps,
                  StretchProtection protection) {
    const MaskedChain chain = MaskedChain::make(0.0, midtone, steps, protection);
    std::vector<double> values(background.begin(), background.end());
    masked_steps(chain, values);
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    return sum / static_cast<double>(values.size());
}

} // namespace

std::optional<double> step_midtone_for(std::span<const double> background, double target,
                                       std::size_t steps, StretchProtection protection) {
    double low = smallest_step_midtone;
    double high = 0.5;
    double low_mean = mean_after(background, low, steps, protection);
    double high_mean = mean_after(background, high, steps, protection);
    if (low_mean < target) {
        return std::nullopt;
    }
    // The mean falls as the midtone rises (each step brightens less), except for very small
    // midtones and means above about 0.7, where it can rise. The bisection does not rely on it: it
    // keeps low_mean >= target > high_mean and stops when no double lies between low and high, so
    // it ends at a midtone that reaches the target.
    for (int i = 0; i < 2000; ++i) {
        const double middle = low + (high - low) / 2.0;
        if (!(middle > low && middle < high)) {
            break;
        }
        const double mean = mean_after(background, middle, steps, protection);
        if (mean >= target) {
            low = middle;
            low_mean = mean;
        } else {
            high = middle;
            high_mean = mean;
        }
    }
    return target - high_mean <= low_mean - target ? high : low;
}

std::size_t black_point_rank(double share, std::size_t count) {
    const auto rank = static_cast<std::size_t>(std::floor(share * static_cast<double>(count)));
    return std::min(rank, count - 1);
}

std::vector<MaskedStepsPath> masked_steps_paths() {
    std::vector<MaskedStepsPath> paths{MaskedStepsPath::scalar};
#if STARBENCH_MASKED_STEPS_LANES2
    paths.push_back(MaskedStepsPath::lanes2);
#endif
#if STARBENCH_MASKED_STEPS_AVX2
    if (__builtin_cpu_supports("avx2")) {
        paths.push_back(MaskedStepsPath::avx2);
    }
#endif
#if STARBENCH_MASKED_STEPS_AVX512
    if (__builtin_cpu_supports("avx512f")) {
        paths.push_back(MaskedStepsPath::avx512);
    }
#endif
    return paths;
}

namespace {

/// The path set by use_masked_steps_path, or -1 for the fastest.
std::atomic<int> path_in_use{-1};

} // namespace

void use_masked_steps_path(std::optional<MaskedStepsPath> path) noexcept {
    path_in_use.store(path ? static_cast<int>(*path) : -1);
}

MaskedStepsPath masked_steps_path() {
    static const MaskedStepsPath fastest = masked_steps_paths().back();
    const int set = path_in_use.load();
    return set < 0 ? fastest : static_cast<MaskedStepsPath>(set);
}

std::string_view masked_steps_path_name(MaskedStepsPath path) {
    switch (path) {
    case MaskedStepsPath::scalar:
        return "scalar";
    case MaskedStepsPath::lanes2:
        return "two lanes";
    case MaskedStepsPath::avx2:
        return "AVX2";
    case MaskedStepsPath::avx512:
        return "AVX-512F";
    }
    return "unknown";
}

void masked_steps_pixels(const MaskedChain& chain, const Image& input, Image& output,
                         std::size_t begin, std::size_t end, MaskedStepsPath path,
                         std::span<double> values_after) {
    const std::size_t channels = input.channels();
    const std::size_t plane = input.plane_size();
    const std::span<const float> source = input.samples();
    const std::span<float> target = output.samples();
#if STARBENCH_MASKED_STEPS_LANES2 || STARBENCH_MASKED_STEPS_AVX2 || STARBENCH_MASKED_STEPS_AVX512
    if (path != MaskedStepsPath::scalar && channels <= masked_steps_vector_channels) {
        const MaskedStepsBlock block{.black = chain.black,
                                     .scale = chain.scale,
                                     .midtone = chain.midtone,
                                     .numerator_factor = chain.numerator_factor,
                                     .denominator_factor = chain.denominator_factor,
                                     .steps = chain.steps,
                                     .brightest = chain.protection == StretchProtection::brightest,
                                     .source = source.data(),
                                     .target = target.data(),
                                     .plane = plane,
                                     .channels = channels,
                                     .begin = begin,
                                     .end = end,
                                     .values =
                                         values_after.empty() ? nullptr : values_after.data()};
        switch (path) {
#if STARBENCH_MASKED_STEPS_LANES2
        case MaskedStepsPath::lanes2:
            masked_steps_lanes2(block);
            return;
#endif
#if STARBENCH_MASKED_STEPS_AVX2
        case MaskedStepsPath::avx2:
            masked_steps_avx2(block);
            return;
#endif
#if STARBENCH_MASKED_STEPS_AVX512
        case MaskedStepsPath::avx512:
            masked_steps_avx512(block);
            return;
#endif
        default:
            break; // a path this build lacks: the scalar steps
        }
    }
#else
    static_cast<void>(path);
#endif
    std::vector<double> values(channels);
    for (std::size_t i = begin; i < end; ++i) {
        bool any = false;
        for (std::size_t c = 0; c < channels; ++c) {
            values[c] = masked_normalised(chain, static_cast<double>(source[c * plane + i]));
            any = any || !std::isnan(values[c]);
        }
        if (any) {
            masked_steps(chain, values);
        }
        for (std::size_t c = 0; c < channels; ++c) {
            // The values lie from 0 to 1, where the conversion is defined; NaN keeps its bits.
            target[c * plane + i] =
                std::isnan(values[c]) ? source[c * plane + i] : static_cast<float>(values[c]);
            if (!values_after.empty()) {
                values_after[c * plane + i] = values[c];
            }
        }
    }
}

} // namespace starbench::detail

namespace starbench::processes {

namespace {

using detail::MaskedChain;
using detail::StretchProtection;

ProcessDeclaration masked_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "masked_stretch";
    declaration.label = "Masked Stretch";
    declaration.summary = "Stretches a linear image until its sky reaches a chosen brightness, in "
                          "many weighted steps that leave bright pixels nearly unchanged, so that "
                          "stars stay small.";
    declaration.description =
        "Use it as the first stretch of a linear image, as stacking leaves it, when the stars "
        "should stay small and keep their colour.\n"
        "\n"
        "The stretch is split into Steps equal parts. Each part is the midtone curve of Histogram "
        "Stretch, but a pixel takes only some of it: the darker the pixel is at that moment, the "
        "more. A pixel near black takes nearly the whole part, a pixel near white almost none of "
        "it. The sky, dark at the start, therefore rises with every part, while the core of a "
        "star, bright from the start, hardly changes, and the glow around it rises less than under "
        "one curve that lifts the sky as far. With 100 steps a star that peaks at 0.9 ends at "
        "about 0.93, where a single curve to the same sky takes it to 1, and its width at half its "
        "peak comes out about a tenth smaller.\n"
        "\n"
        "Before the first step the process measures the image. The black point is the level under "
        "which the share Clipped to black of all samples lies; samples at or under it become 0, "
        "and the others are spread so that 1 stays 1. The sky is the median of the samples of the "
        "measured area that are above Floor and not above Ceiling, taken in each colour channel. "
        "From these the process computes one midtone for all steps, chosen so that after the last "
        "step a pixel at the level of the sky has the value Background target, as the mean of its "
        "channels.\n"
        "\n"
        "All channels of a pixel take the same steps with the same weight, which comes from the "
        "mean of the channels or from the brightest one (Protect by), so the order of the channels "
        "stays: the strongest remains the strongest. Colours still become paler, because the curve "
        "lifts the weaker channels by a larger factor. Pixels without a value (NaN) keep none.\n"
        "\n"
        "In the program, on a GPU device the steps are computed in 32-bit floating point, which "
        "leaves every sample within 0.0001 of the exact result; with the processor chosen in the "
        "Device menu they are exact.\n"
        "\n"
        "The result looks flat, because the bright parts hardly moved: give it contrast afterwards "
        "with Curves or Histogram Stretch. With few steps, if the sky is very dark or Background "
        "target high, the curve can turn downwards over part of its range, so that a brighter part "
        "of a star ends darker than a fainter part around it. This happens where the midtone that "
        "the process reports is below about 0.047; more steps raise it. A galaxy or nebula that "
        "covers much of the frame raises the median of the whole image: choose Measured on "
        "Rectangle and put the rectangle on empty sky. Under a bright sky raise Ceiling; the "
        "process says so when it finds the sky above it.\n"
        "\n"
        "The image stays as it is, with a message, when it has been stretched already: its sky is "
        "at or above the target, or the measured area has no sample between Floor and Ceiling and "
        "the median of its brighter samples is at or above the target. The process also stops "
        "with a message, without changing the image, when the measured area has no sample above "
        "Floor, when the sky lies above Ceiling (fewer than half of the area's samples above "
        "Floor are at or under Ceiling, and those are only the dark end of the sky's noise; or "
        "none is, while the sky is below the target or another channel has a sky between the "
        "limits), when the sky is at or under the black point, or when the given number of steps "
        "cannot reach the target.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    declaration.assumes_unit_range = true;
    // The black point and the background are measured on the whole image.
    declaration.pointwise = false;
    // Bit-identical results; see the top of this file and masked_stretch.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // In 32-bit floats, within the bound derived in masked_stretch_fast.comp, far below a level
    // of 16-bit data; a program may keep its steps as well (the owner's decision).
    declaration.fast_gpu = FastGpuImplementation{.tolerance = detail::fast_masked_tolerance,
                                                 .outlier_fraction = 0.0,
                                                 .outweighs_copying = true,
                                                 .may_be_kept = true};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "background_target",
            .label = "Background target",
            .help = "Value of the sky's median after the last step, from 0 (black) to 1 (white); "
                    "0.125 by default. A higher target shows fainter outer structure, at the price "
                    "of a brighter and noisier sky.",
            .kind = RealParameter{.default_value = 0.125,
                                  .minimum = 0.001,
                                  .maximum = 0.99,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "steps",
            .label = "Steps",
            .help = "Into how many weighted parts the stretch is split, 1 to 1000; 100 by default. "
                    "More parts hold the stars back more evenly and take proportionally longer. "
                    "With few parts, if the sky is very dark or Background target high, the curve "
                    "can turn downwards, so that a brighter part of a star ends darker than a "
                    "fainter one; more parts prevent it.",
            .kind = IntegerParameter{.default_value = 100,
                                     .minimum = 1,
                                     .maximum = 1000,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "clipped_to_black",
            .label = "Clipped to black",
            .help = "At 0 the black point is the darkest sample, so that one dead pixel can decide "
                    "it. Above 0, that percentage of all samples, the darkest ones, is set to 0 "
                    "instead (up to 1 %; 0.05 % by default), which puts the black point a little "
                    "under the sky.",
            .kind = RealParameter{.default_value = 0.05,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "%",
                                  .decimals = 3},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "protect_by",
            .label = "Protect by",
            .help = "Which value of a pixel decides how much of each step it takes. It makes no "
                    "difference for mono images.",
            .kind =
                ChoiceParameter{.options = {ChoiceOption{.identifier = "mean",
                                                         .label = "Mean of the channels",
                                                         .help = "The average of the channels. "
                                                                 "Stars end a little brighter "
                                                                 "than with Brightest channel."},
                                            ChoiceOption{.identifier = "brightest",
                                                         .label = "Brightest channel",
                                                         .help = "Use the largest of all channels "
                                                                 "of the image. A single bright "
                                                                 "channel then protects all of "
                                                                 "them, which keeps more of the "
                                                                 "colour of vivid stars."}},
                                .default_value = "mean"},
            .advanced = true,
        },
    };
    for (auto& parameter : detail::background_area_parameters()) {
        declaration.parameters.push_back(std::move(parameter));
    }
    declaration.parameters.insert(
        declaration.parameters.end(),
        {
            ParameterDeclaration{
                .identifier = "background_floor",
                .label = "Floor",
                .help =
                    "Samples of the measured area at or under this value do not count as sky, for "
                    "instance the zero borders that registration leaves. From 0 to 0.5; 0 by "
                    "default.",
                .kind = RealParameter{.default_value = 0.0,
                                      .minimum = 0.0,
                                      .maximum = 0.5,
                                      .step = 0.0001,
                                      .scale = ControlScale::linear,
                                      .unit = "",
                                      .decimals = 4},
                .advanced = true,
                .group = "Background",
            },
            ParameterDeclaration{
                .identifier = "background_ceiling",
                .label = "Ceiling",
                .help =
                    "Samples of the measured area above this value do not count as sky, up to 1. "
                    "The default 0.05 leaves out the stars and bright nebulosity of a linear "
                    "image; under a bright sky raise it (the process asks for that when it finds "
                    "the sky above it).",
                .kind = RealParameter{.default_value = 0.05,
                                      .minimum = 0.0001,
                                      .maximum = 1.0,
                                      .step = 0.0001,
                                      .scale = ControlScale::linear,
                                      .unit = "",
                                      .decimals = 4},
                .advanced = true,
                .group = "Background",
            },
        });
    return declaration;
}

/// Share of the progress range taken by the measurements; the rest is the steps.
constexpr double statistics_share = 0.1;

/// Samples times steps per block of the parallel loop: a few milliseconds of work, for frequent
/// progress reports and a quick reaction to cancellation.
constexpr std::size_t work_per_block = std::size_t{1} << 21U;

/// The name of the kernel of the steps, masked_stretch.comp, which declares its 64-bit
/// arithmetic under it (float64_arithmetic of gpu/tiled_kernel.h).
constexpr std::string_view masked_kernel_name = "masked_stretch";

/// Pixels per tile for the kernel of the steps (masked_stretch.comp), whatever the steps: enough
/// that a large device has work for all its units to the end of each kernel run (tiles whose size
/// shrank with the steps left it partly idle towards the end of every run), few enough that
/// progress and cancellation come often.
constexpr std::size_t masked_tile_pixels = std::size_t{1} << 20U;

/// The same for masked_stretch_fast.comp, whose passes take so much less time that a large device
/// spends a noticeable part of it between the runs of smaller tiles: four times the pixels, up to
/// a quarter of the most steps, so that no tile, which is submitted with all its passes at once,
/// is more work than one of masked_tile_pixels with the most steps.
constexpr std::size_t fast_masked_tile_pixels(std::size_t steps) {
    return steps <= 250 ? 4 * masked_tile_pixels : masked_tile_pixels;
}

/// Samples times steps per kernel run of masked_stretch.comp in the emulation: the steps of a
/// tile are split over passes of about this much work, so that one run stays short on a slow
/// device.
constexpr std::size_t work_per_run = std::size_t{1} << 26U;

/// The same in the native way, whose step takes far less time than the integer arithmetic's.
constexpr std::size_t work_per_native_run = std::size_t{1} << 28U;

/// The same for masked_stretch_fast.comp, whose step in 32-bit floats with its error bound takes
/// several times less time again than one in native 64-bit floats.
constexpr std::size_t work_per_fast_run = std::size_t{1} << 30U;

/// Pixels per block of the search for the pixels that masked_stretch_fast.comp marked.
constexpr std::size_t marked_scan_block = std::size_t{1} << 16U;

/// A number for a message: six significant digits are enough to recognise a value.
std::string message_number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// The sky lies above Ceiling when fewer than this share of the area's samples above Floor lie at
/// or below it, and those that do are the faint end of the sky's noise rather than a sky of their
/// own: fewer than sky_tail_share of them, or so few near Ceiling that their median lies closer
/// to Ceiling than sky_peak_ratio times its distance from their lower quartile. For normally
/// distributed sky noise that ratio is 1.08 to 1.27 with Ceiling 0.5 to 4 noise widths below
/// the sky, 1.42 with Ceiling at the sky and 2 or more with Ceiling a noise width above it; a sky
/// of its own below Ceiling, with brighter nebulae or a gradient above it, gives 2 or more.
constexpr double sky_window_share = 0.5;
constexpr double sky_tail_share = 0.05;
constexpr double sky_peak_ratio = 1.35;

/// The message that refuses a channel whose sky lies above Ceiling, or nothing. samples are the
/// channel's samples in the area; window those above Floor and at or below Ceiling, with their
/// median. A window without samples refuses every channel that has samples above Floor.
std::optional<std::string> sky_above_ceiling(std::span<const float> samples, double above_floor,
                                             double ceiling, const detail::RangeStatistics& window,
                                             std::size_t channel, std::size_t channels,
                                             const ExecutionContext& context) {
    const auto counts = [above_floor](float sample) {
        return std::isfinite(sample) && static_cast<double>(sample) >= above_floor;
    };
    // The finite samples at or above above_floor (a finite sample is at most the largest float).
    const std::size_t total =
        detail::range_count(samples, above_floor, std::numeric_limits<float>::max(), context);
    const double share = static_cast<double>(window.count) / static_cast<double>(total);
    if (!(share < sky_window_share)) {
        return std::nullopt;
    }
    std::vector<float> above;
    above.reserve(total);
    std::copy_if(samples.begin(), samples.end(), std::back_inserter(above), counts);
    if (share >= sky_tail_share) {
        std::vector<float> inside;
        for (const float sample : above) {
            if (static_cast<double>(sample) <= ceiling) {
                inside.push_back(sample);
            }
        }
        const auto quarter = inside.begin() + static_cast<std::ptrdiff_t>(inside.size() / 4);
        std::nth_element(inside.begin(), quarter, inside.end());
        const double lower_quartile = static_cast<double>(*quarter);
        if (ceiling - window.median >= sky_peak_ratio * (window.median - lower_quartile)) {
            return std::nullopt;
        }
    }
    const auto middle = above.begin() + static_cast<std::ptrdiff_t>(above.size() / 2);
    std::nth_element(above.begin(), middle, above.end());
    const double sky = static_cast<double>(*middle);
    static constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
    const std::string where = channels == 1 ? std::string()
                              : channels == 3
                                  ? std::string(" in the ") + colours[channel] + " channel"
                                  : " in channel " + std::to_string(channel + 1);
    const double suggested = std::min(1.0, std::ceil(2.0 * sky * 100.0) / 100.0);
    std::ostringstream percent;
    percent.imbue(std::locale::classic());
    percent << std::setprecision(2) << 100.0 * share;
    const std::string found =
        window.count == 0
            ? ", and none of them lies at or below Ceiling, so there is no background to "
              "measure there."
            : ", and only " + percent.str() +
                  " % of them lie at or below Ceiling, the faint end of the sky's noise, which "
                  "would end the background far above the target.";
    return "Masked Stretch: the sky lies above Ceiling (" + detail::shortest_real_text(ceiling) +
           ")" + where + ": the background area's samples above Floor have a median of " +
           message_number(sky) + found + " Raise Ceiling above the sky (" +
           detail::shortest_real_text(suggested) +
           " would do), or choose a background area of dark sky.";
}

/// The median of the finite samples at or above above_floor, the level of the sky when no sample
/// lies between Floor and Ceiling; nothing if there is no such sample.
std::optional<double> sky_level(std::span<const float> samples, double above_floor) {
    std::vector<float> above;
    std::copy_if(samples.begin(), samples.end(), std::back_inserter(above),
                 [above_floor](float sample) {
                     return std::isfinite(sample) && static_cast<double>(sample) >= above_floor;
                 });
    if (above.empty()) {
        return std::nullopt;
    }
    const auto middle = above.begin() + static_cast<std::ptrdiff_t>(above.size() / 2);
    std::nth_element(above.begin(), middle, above.end());
    return static_cast<double>(*middle);
}

/// What the measurements decide.
struct Plan {
    /// Whether the image stays as it is: its background is at or above the target already.
    bool unchanged = false;
    MaskedChain chain;
};

/// Measures the image and finds the chain; throws ProcessError for the images the declaration
/// names, and reports what it found through the context's messages.
Plan plan_for(const Image& input, const ParameterSet& parameters, const ExecutionContext& context) {
    const double target = parameters.real("background_target");
    const auto steps = static_cast<std::size_t>(parameters.integer("steps"));
    const double share = parameters.real("clipped_to_black") / 100.0;
    const StretchProtection protection = parameters.choice("protect_by") == "brightest"
                                             ? StretchProtection::brightest
                                             : StretchProtection::mean;
    const double floor = parameters.real("background_floor");
    const double ceiling = parameters.real("background_ceiling");
    const std::size_t channels = input.channels();

    // 1. The black point, from all channels together.
    const std::span<const float> all = input.samples();
    const std::size_t count = detail::finite_count(all, context.part(0.0, 0.2));
    if (count == 0) {
        throw ProcessError("Masked Stretch: the image has no pixel value that is a finite number "
                           "(all are NaN or infinite), so there is no background to measure.");
    }
    const std::size_t rank = detail::black_point_rank(share, count);
    const double black =
        std::max(0.0, detail::finite_sample_at_rank(all, count, rank, context.part(0.2, 0.5)));

    // 2. The background of each channel in the area, between the limits: above the floor (the
    // next double above it as the inclusive lower bound) and at or below the ceiling.
    const auto found = detail::background_area_in(
        ImageSize{.width = input.width(), .height = input.height(), .channels = channels},
        parameters, "Masked Stretch");
    const auto area =
        std::get<detail::BackgroundArea>(found); // check_size refused other rectangles
    const double above_floor = std::nextafter(floor, std::numeric_limits<double>::infinity());
    std::vector<double> medians;
    std::size_t background_samples = 0;
    std::vector<float> storage;
    // The refusal of the first channel whose samples above Floor all lie above Ceiling.
    std::optional<std::string> none_inside;
    // The threads and the cancellation of the context, for the counts of sky_above_ceiling.
    ExecutionContext counting = context;
    counting.progress = {};
    for (std::size_t c = 0; c < channels; ++c) {
        const double begin = 0.5 + 0.5 * static_cast<double>(c) / static_cast<double>(channels);
        const double end = 0.5 + 0.5 * static_cast<double>(c + 1) / static_cast<double>(channels);
        const std::span<const float> samples = detail::area_samples(input, c, area, storage);
        const detail::RangeStatistics statistics =
            detail::range_median(samples, above_floor, ceiling, context.part(begin, end));
        if (statistics.count > 0) {
            if (const auto refusal = sky_above_ceiling(samples, above_floor, ceiling, statistics, c,
                                                       channels, counting)) {
                throw ProcessError(*refusal);
            }
            medians.push_back(statistics.median);
            background_samples += statistics.count;
        } else if (!none_inside) {
            none_inside =
                sky_above_ceiling(samples, above_floor, ceiling, statistics, c, channels, counting);
        }
    }
    if (!medians.empty() && none_inside) {
        // A channel whose sky lies above Ceiling beside channels with a background of their own:
        // a linear image, whose channel would otherwise be stretched without a background.
        throw ProcessError(*none_inside);
    }
    if (medians.empty()) {
        // Without a sample between the limits but with samples above the ceiling, the sky lies
        // above where the background of a linear image lies. If it lies at or above the target
        // (the mean over the channels of the median of their samples above Floor), the image was
        // stretched before (or the process is applied again) and is left as it is, as a
        // background at the target; below the target it is a linear sky above Ceiling, and is
        // refused as one.
        std::vector<double> skies;
        for (std::size_t c = 0; c < channels; ++c) {
            if (const auto sky =
                    sky_level(detail::area_samples(input, c, area, storage), above_floor)) {
                skies.push_back(*sky);
            }
        }
        if (!skies.empty()) {
            double sky_sum = 0.0;
            for (const double sky : skies) {
                sky_sum += sky;
            }
            const double sky = sky_sum / static_cast<double>(skies.size());
            if (sky < target) {
                throw ProcessError(*none_inside);
            }
            context.report_caution(
                "Masked Stretch: no sample of the background area lies above Floor (" +
                detail::shortest_real_text(floor) + ") and at or below Ceiling (" +
                detail::shortest_real_text(ceiling) +
                "), but samples lie above it, with a sky of " + message_number(sky) +
                " at or above the target " + message_number(target) +
                ": the image looks stretched already and is left as it is. To stretch it, raise "
                "Ceiling to the brightness of its sky; an image whose values are not scaled to "
                "the range 0 to 1 has to be scaled first.");
            return Plan{.unchanged = true, .chain = {}};
        }
        throw ProcessError(
            "Masked Stretch: no sample of the background area lies above Floor (" +
            detail::shortest_real_text(floor) + ") and at or below Ceiling (" +
            detail::shortest_real_text(ceiling) +
            "), so there is no background to measure. Raise Ceiling to the brightness of the "
            "sky; an image whose values are not scaled to the range 0 to 1 has to be scaled "
            "first.");
    }

    // The background spread as the steps see it, and its mean over the channels. A black point
    // at or above 1 lies above every background sample (the ceiling is at most 1): the level is
    // then 0.
    std::vector<double> background;
    double sum = 0.0;
    double raw_sum = 0.0;
    for (const double median : medians) {
        const double x =
            black < 1.0
                ? detail::masked_normalised(MaskedChain::make(black, 0.5, 1, protection), median)
                : 0.0;
        background.push_back(x);
        sum += x;
        raw_sum += median;
    }
    const double level = sum / static_cast<double>(background.size());
    const double raw_level = raw_sum / static_cast<double>(medians.size());
    if (!(level > 0.0)) {
        throw ProcessError(
            "Masked Stretch: the background (" + message_number(raw_level) +
            ") is at or below the black point (" + message_number(black) +
            "), so it cannot be brightened. Lower Clipped to black, or raise Floor above the "
            "black borders that the background measurement takes in.");
    }
    const std::string measured = "Masked Stretch: black point " + message_number(black) +
                                 ", background " + message_number(raw_level) + " (median of " +
                                 std::to_string(background_samples) +
                                 " samples between Floor and Ceiling)";
    if (level >= target) {
        context.report_caution(measured + ", at or above the target " + message_number(target) +
                               " after the black point: the image is left as it is.");
        return Plan{.unchanged = true, .chain = {}};
    }

    // 3. The midtone of every step.
    const std::optional<double> midtone =
        detail::step_midtone_for(background, target, steps, protection);
    if (!midtone) {
        throw ProcessError("Masked Stretch: the background (" + message_number(level) +
                           " after the black point) cannot reach the target " +
                           message_number(target) + " in " + std::to_string(steps) +
                           " steps, since each step spares it by its own brightness. Raise "
                           "Steps or lower Background target.");
    }
    context.report_message(measured + "; midtone " + message_number(*midtone) + " in each of " +
                           std::to_string(steps) + " steps to the target " +
                           message_number(target) + ".");
    return Plan{.unchanged = false, .chain = MaskedChain::make(black, *midtone, steps, protection)};
}

/// The steps on the CPU, in double precision, along the fastest path of the processor
/// (detail::masked_steps_paths): every pixel on its own, or several side by side.
void stretch(const Image& input, const MaskedChain& chain, Image& output,
             const ExecutionContext& context) {
    const detail::MaskedStepsPath path = detail::masked_steps_path();
    // One channel: each distinct sample once, where that pays (masked_steps_table.h).
    if (detail::masked_steps_by_value(chain, input, output, path, context)) {
        return;
    }
    const std::size_t block =
        std::max<std::size_t>(1, work_per_block / (chain.steps * input.channels()));
    detail::parallel_for(input.plane_size(), block, context,
                         [&](std::size_t begin, std::size_t end) {
                             detail::masked_steps_pixels(chain, input, output, begin, end, path);
                         });
}

/// A copy of the input, reported as done.
Image unchanged_copy(const Image& input, const ExecutionContext& context) {
    Image output = input;
    context.report_progress(1.0);
    return output;
}

class MaskedStretch final : public Process {
  public:
    MaskedStretch() : Process(masked_stretch_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        const double floor = parameters.real("background_floor");
        const double ceiling = parameters.real("background_ceiling");
        if (!(floor < ceiling)) {
            return "Masked Stretch: Floor (" + detail::shortest_real_text(floor) +
                   ") must be below Ceiling (" + detail::shortest_real_text(ceiling) +
                   "), or no sample counts as background.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        const auto area = detail::background_area_in(size, parameters, "Masked Stretch");
        if (const auto* message = std::get_if<std::string>(&area)) {
            return *message;
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Plan plan = plan_for(input, parameters, context.part(0.0, statistics_share));
        const ExecutionContext rest = context.part(statistics_share, 1.0);
        if (plan.unchanged) {
            return unchanged_copy(input, rest);
        }
        // Every sample is written by stretch.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        stretch(input, plan.chain, output, rest);
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        if (input.channels() > detail::masked_stretch_gpu_channels) {
            context.report_caution("Masked Stretch: the GPU device computes images of at most " +
                                   std::to_string(detail::masked_stretch_gpu_channels) +
                                   " channels; this one has " + std::to_string(input.channels()) +
                                   ", so it runs on the processor.");
            context.report_processor();
            return compute(input, parameters, context);
        }
        const Plan plan = plan_for(input, parameters, context.part(0.0, statistics_share));
        const ExecutionContext rest = context.part(statistics_share, 1.0);
        if (plan.unchanged) {
            return unchanged_copy(input, rest);
        }
        if (std::optional<Image> table = by_value(input, plan.chain, rest)) {
            return std::move(*table);
        }
        return detail::masked_steps_on_device(input, plan.chain, rest);
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        if (input.channels() > detail::masked_stretch_gpu_channels) {
            return compute_on_gpu(input, parameters, context);
        }
        const Plan plan = plan_for(input, parameters, context.part(0.0, statistics_share));
        const ExecutionContext rest = context.part(statistics_share, 1.0);
        if (plan.unchanged) {
            return unchanged_copy(input, rest);
        }
        if (std::optional<Image> table = by_value(input, plan.chain, rest)) {
            return std::move(*table);
        }
        detail::FastMaskedSteps fast = detail::masked_steps_fast_on_device(input, plan.chain, rest);
        std::string message = "Masked Stretch: computed on the GPU in 32-bit floating point; "
                              "every sample lies within " +
                              detail::shortest_real_text(detail::fast_masked_tolerance) +
                              " of the exact result";
        if (fast.exact_pixels > 0) {
            message += " (" + std::to_string(fast.exact_pixels) +
                       (fast.exact_pixels == 1 ? " pixel" : " pixels") +
                       " computed exactly, where 32 bits do not hold that)";
        }
        context.report_message(message + ".");
        return std::move(fast.result);
    }

  private:
    /// The steps of a one-channel image with each distinct sample once on the CPU, where that
    /// pays (masked_steps_table.h): exact, and for data of 8 or 16 bits faster than a device. For
    /// a run on a device, which is told that the processor computed.
    [[nodiscard]] static std::optional<Image> by_value(const Image& input, const MaskedChain& chain,
                                                       const ExecutionContext& context) {
        if (input.channels() != 1) {
            return std::nullopt;
        }
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        if (!detail::masked_steps_by_value(chain, input, output, detail::masked_steps_path(),
                                           context)) {
            return std::nullopt;
        }
        context.report_processor();
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_masked_stretch() { return std::make_unique<MaskedStretch>(); }

} // namespace starbench::processes

namespace starbench::detail {

Image masked_steps_on_device(const Image& input, const MaskedChain& chain,
                             const ExecutionContext& context, std::size_t steps_per_pass,
                             std::uint32_t output_word) {
    // The kernel's own parameters, member for member as in masked_stretch.comp.
    struct KernelParameters {
        Float64Words black;
        Float64Words scale;
        Float64Words midtone;
        Float64Words numerator_factor;
        Float64Words denominator_factor;
        std::uint32_t steps;
        std::uint32_t brightest;
        std::uint32_t steps_per_pass;
        std::uint32_t output_word;
    };
    // Tiles of masked_tile_pixels at most, whatever the steps, with the steps of each tile split
    // over passes of about the work given for a kernel run, which depends on the way the kernel
    // computes its doubles on the device.
    const Float64Way way =
        float64_way(*context.gpu.device, float64_arithmetic(processes::masked_kernel_name));
    const std::size_t channels = input.channels();
    constexpr std::size_t scratch_planes = 2;
    ExecutionContext tiled = context;
    tiled.gpu.max_tile_pixels =
        context.gpu.max_tile_pixels == 0
            ? processes::masked_tile_pixels
            : std::min(context.gpu.max_tile_pixels, processes::masked_tile_pixels);
    // The memory is reserved before the tiles are chosen; the tile loop draws from it.
    const TileMemory memory = reserve_tile_memory(tiled, input.width(), input.height(), channels,
                                                  TileKernel{.name = processes::masked_kernel_name,
                                                             .source = {},
                                                             .margin = 0,
                                                             .passes = 1,
                                                             .scratch_planes = scratch_planes,
                                                             .constants = {}});
    tiled = within(tiled, memory.reservation);
    const std::size_t tile_pixels = std::min(input.plane_size(), memory.limit);
    tiled.gpu.max_tile_pixels = tile_pixels;
    const std::size_t run_work =
        way == Float64Way::emulation ? processes::work_per_run : processes::work_per_native_run;
    if (steps_per_pass == 0) {
        steps_per_pass = run_work / (tile_pixels * channels);
    }
    steps_per_pass = std::clamp<std::size_t>(steps_per_pass, 1, chain.steps);
    const std::uint32_t brightest = chain.protection == StretchProtection::brightest ? 1U : 0U;
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(
        KernelParameters{.black = float64_words(chain.black),
                         .scale = float64_words(chain.scale),
                         .midtone = float64_words(chain.midtone),
                         .numerator_factor = float64_words(chain.numerator_factor),
                         .denominator_factor = float64_words(chain.denominator_factor),
                         .steps = static_cast<std::uint32_t>(chain.steps),
                         .brightest = brightest,
                         .steps_per_pass = static_cast<std::uint32_t>(steps_per_pass),
                         .output_word = output_word})};
    const TileKernel kernel{.name = processes::masked_kernel_name,
                            .source = kernels::masked_stretch,
                            .margin = 0,
                            .passes = (chain.steps + steps_per_pass - 1) / steps_per_pass,
                            .scratch_planes = scratch_planes,
                            .constants = {}};
    return run_tile_kernel(input, kernel, blocks, tiled);
}

FastMaskedSteps masked_steps_fast_on_device(const Image& input, const MaskedChain& chain,
                                            const ExecutionContext& context,
                                            std::size_t steps_per_pass, bool output_bound) {
    // The kernel's own parameters, member for member as in masked_stretch_fast.comp.
    struct KernelParameters {
        float black;
        float scale;
        float midtone;
        float w;
        float midtone_product;
        std::uint32_t steps;
        std::uint32_t brightest;
        std::uint32_t steps_per_pass;
        float marked_bound;
        std::uint32_t output_bound;
    };
    const std::size_t channels = input.channels();
    constexpr std::size_t scratch_planes = 2;
    // The device's share of the progress; the rest is for the marked pixels.
    constexpr double device_share = 0.97;
    ExecutionContext tiled = context.part(0.0, device_share);
    tiled.gpu.max_tile_pixels =
        context.gpu.max_tile_pixels == 0
            ? processes::fast_masked_tile_pixels(chain.steps)
            : std::min(context.gpu.max_tile_pixels,
                       processes::fast_masked_tile_pixels(chain.steps));
    // The memory is reserved before the tiles are chosen; the tile loop draws from it.
    std::optional<TileMemory> memory;
    memory.emplace(reserve_tile_memory(tiled, input.width(), input.height(), channels,
                                       TileKernel{.name = "masked_stretch_fast",
                                                  .source = {},
                                                  .margin = 0,
                                                  .passes = 1,
                                                  .scratch_planes = scratch_planes,
                                                  .constants = {}}));
    tiled = within(tiled, memory->reservation);
    const std::size_t tile_pixels = std::min(input.plane_size(), memory->limit);
    tiled.gpu.max_tile_pixels = tile_pixels;
    if (steps_per_pass == 0) {
        steps_per_pass = processes::work_per_fast_run / (tile_pixels * channels);
    }
    steps_per_pass = std::clamp<std::size_t>(steps_per_pass, 1, chain.steps);
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(KernelParameters{
        .black = static_cast<float>(chain.black),
        .scale = static_cast<float>(chain.scale),
        .midtone = static_cast<float>(chain.midtone),
        .w = static_cast<float>(1.0 - 2.0 * chain.midtone),
        .midtone_product = static_cast<float>(chain.midtone * (1.0 - chain.midtone)),
        .steps = static_cast<std::uint32_t>(chain.steps),
        .brightest = chain.protection == StretchProtection::brightest ? 1U : 0U,
        .steps_per_pass = static_cast<std::uint32_t>(steps_per_pass),
        .marked_bound = static_cast<float>(fast_masked_marked_bound),
        .output_bound = output_bound ? 1U : 0U})};
    const TileKernel kernel{.name = "masked_stretch_fast",
                            .source = kernels::masked_stretch_fast,
                            .margin = 0,
                            .passes = (chain.steps + steps_per_pass - 1) / steps_per_pass,
                            .scratch_planes = scratch_planes,
                            .constants = {}};
    FastMaskedSteps fast{.result = run_tile_kernel(input, kernel, blocks, tiled),
                         .exact_pixels = 0};
    // The marked pixels need no device memory.
    memory.reset();
    const ExecutionContext rest = context.part(device_share, 1.0);
    if (output_bound) {
        rest.report_progress(1.0);
        return fast;
    }
    // The marked pixels: a sample with the bits 0xFFFFFFFF whose input has other bits, which no
    // pixel that is not marked has (its samples are numbers from 0 to 1, or the input's NaN).
    constexpr std::uint32_t marked = 0xFFFFFFFFU;
    const std::size_t plane = input.plane_size();
    const std::span<const float> source = input.samples();
    const std::span<float> target = fast.result.samples();
    const auto is_marked = [&](std::size_t i) {
        for (std::size_t c = 0; c < channels; ++c) {
            const std::size_t at = c * plane + i;
            if (std::bit_cast<std::uint32_t>(target[at]) == marked &&
                std::bit_cast<std::uint32_t>(source[at]) != marked) {
                return true;
            }
        }
        return false;
    };
    std::mutex mutex;
    std::vector<std::size_t> pixels;
    ExecutionContext scanning = rest;
    scanning.progress = {};
    parallel_for(plane, processes::marked_scan_block, scanning,
                 [&](std::size_t begin, std::size_t end) {
                     std::vector<std::size_t> found;
                     for (std::size_t i = begin; i < end; ++i) {
                         if (is_marked(i)) {
                             found.push_back(i);
                         }
                     }
                     if (!found.empty()) {
                         const std::lock_guard lock(mutex);
                         pixels.insert(pixels.end(), found.begin(), found.end());
                     }
                 });
    fast.exact_pixels = pixels.size();
    if (!pixels.empty()) {
        // The marked pixels side by side, through the CPU's steps, and back to their places.
        const std::size_t count = pixels.size();
        Image gathered = Image::uninitialized(count, 1, channels);
        for (std::size_t c = 0; c < channels; ++c) {
            for (std::size_t j = 0; j < count; ++j) {
                gathered.samples()[c * count + j] = source[c * plane + pixels[j]];
            }
        }
        Image computed = Image::uninitialized(count, 1, channels);
        const MaskedStepsPath path = masked_steps_path();
        const std::size_t block =
            std::max<std::size_t>(1, processes::work_per_block / (chain.steps * channels));
        parallel_for(count, block, rest, [&](std::size_t begin, std::size_t end) {
            masked_steps_pixels(chain, gathered, computed, begin, end, path);
        });
        for (std::size_t c = 0; c < channels; ++c) {
            for (std::size_t j = 0; j < count; ++j) {
                target[c * plane + pixels[j]] = computed.samples()[c * count + j];
            }
        }
    }
    rest.report_progress(1.0);
    return fast;
}

} // namespace starbench::detail
