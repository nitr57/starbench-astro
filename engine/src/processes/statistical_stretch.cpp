// SPDX-License-Identifier: GPL-3.0-or-later

// statistical_stretch: a first stretch of a linear image from the statistics of its sky: a black
// point a number of noise widths below the sky and a midtone transfer function that brings the
// sky to a target, for each channel, for the channels linked, or through the luminance with the
// colour of every pixel kept.
//
// Measuring the sky. Of the samples of a plane, only the finite ones above 0 count (0 and below
// is the empty border of a registered image or clipped black, not sky). With m their median, q
// the median of those at or below m and v the smallest of them, the noise width is
//
//     w = 1.4826 (m - q),
//
// the median absolute deviation of the darker half, which for normally distributed noise is the
// MAD of all samples (q lies 0.6745 standard deviations below m) and which stars and nebulae,
// all brighter than the sky, do not widen; arcsinh_stretch measures the sky the same way. With
// the shadow clipping k the black point is
//
//     b = max(v, m - k w)          (b = 0 where w = 0, as in a constant image),
//
// so that it never lies below the darkest sample of the sky; v <= q < m when w > 0, so b < m.
// The sky after the black point is x = (m - b) / (1 - b), and the midtone that brings it to the
// target t is midtone_for(x, t) (midtone_transfer.h). Each channel uses its own b and m; linked
// channels use the lowest of the channels' black points and the mean of their medians, as
// auto_stretch links them; the luminance mode measures the BT.709 luminance of each pixel
// (brightness.h), rounded to float, in the same way. The default k is 5: on normally distributed
// noise the black point then clips about 3 in 10 million samples, next to nothing.
//
// What the black point clips. For each black point the process counts the finite samples above
// 0 at or below it, which the stretch makes 0, against the finite samples above 0 it measured
// the sky on: per channel when they are each on their own, over all channels together when they
// are linked, and in the luminance mode for the linked stretch and, over the pixels whose
// luminance is above 0, for the luminance (with colour keeping s between 0 and 1 a sample turns
// black where both clip it). Samples at or below 0 do not count: they are black already. Each
// message says how many and what share, and the counts go to the findings as a
// BlackPointClipping (starbench/stretch_curve.h), which statistical_stretch_clipping gives
// without applying the process, for the figure the process window shows before Apply. No
// caution is given for a large share: it follows from the setting the user chose, and the
// window shows it beforehand.
//
// What it measured. The skies (of each channel, and of the luminance where the luminance mode
// measured it) go to ExecutionContext::measurements. Given them back (ExecutionContext::measured,
// Process::runs_measured), the process computes the same transfers from them, bit for bit, and
// measures nothing: it is pointwise then, for a preview on a reduced copy of the image. Every
// setting acts on the skies, so a measurement serves them all, except the luminance mode where
// only the channels were measured. Without measuring, it counts nothing that the black points
// clip and gives neither findings nor messages.
//
// The stretch. The transfers are those of midtone_transfer.h with the white point 1: values at or
// below the black point become 0, values at or above 1 become 1, NaN stays NaN; on a GPU device
// the same kernel applies them (tolerance midtone_transfer_gpu_tolerance). In the luminance mode,
// for an image of three channels or more, the first three channels R, G, B of a pixel whose three
// samples are finite are multiplied by one factor: with Y its luminance rounded to float and f
// the transfer of the luminance,
//
//     c_l = max(0, c f(Y) / Y),   then all three divided by max(1, c_l of the three),
//
// which keeps the ratios of the channels of the linear image and stays within 0..1; f(Y) = 0
// (Y at or below the luminance's black point, Y <= 0 included) gives 0 for all three. The
// result is (1 - s) c_k + s c_l, s the colour keeping and c_k the linked stretch of the sample.
// Pixels with a sample that is not finite or a luminance too large for a float, the channels
// after the third and images of fewer than three channels get the linked stretch. Everything is
// computed in double precision from the float samples and rounded once. The luminance mode runs
// on the CPU also when a GPU device is asked for: the measurement, on the CPU in every mode,
// takes most of the time, and a kernel would have to repeat the factor and the mix in the
// exact 64-bit arithmetic of the prelude to keep a tolerance; the other modes run on the
// device.
//
// Sources. The method, a black point a number of noise widths below the median, the midtone
// transfer function that moves the median to the target, the stretch of the luminance put back
// onto the colours by their ratio and scaled down where a channel passes 1, the mix of that with
// the linked stretch, and the defaults (target 0.25, channels each on their own, colour keeping
// 0.6) are those of Statistical Stretch in Seti Astro Suite Pro by Franklin Marek (GPL-3.0,
// https://github.com/setiastro/setiastrosuitepro, stat_stretch.py and imageops/stretch.py, read
// in version 2.2.3). No code was taken; the formulas are written here in the terms of
// midtone_transfer.h and differ from that tool's: there the noise width is 1.4826 times the
// median absolute deviation of the darker half from its own median, measured on a sample of at
// most 400 000 pixels, which for normally distributed noise is 0.59 of the standard deviation
// (by simulation), so that its default of 5 lies about 2.96 standard deviations below the median:
// here the noise width is the standard deviation, and the default 5 lies further below the sky
// and clips less; it counts every sample, including 0 and below, and lets the black point go
// below 0 with the darkest sample, where
// here only samples above 0 count; it links the channels by the statistics of all their samples
// together, and here by auto_stretch's rule; its luminance mode measures the luminance with a
// choice of weights, here those of BT.709. Its options to divide the result by its maximum, to
// add an S-shaped curve and to compress the highlights are left out: Histogram Stretch (its white
// point), Curves and Dynamic Range Compression do those jobs. Its window counts, on request and
// again shortly after the black point setting changes, the pixels at or below the black point
// over all pixels, 0 and below included: in the luminance for linked channels and the luminance
// mode, and a pixel with any channel at or below its own for channels each on their own, where
// here each black point gets its own count of the samples above 0.

#include "process/credits.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "processes/midtone_transfer.h"
#include "processes/sky_measure.h"
#include "statistics_range.h"

#include <starbench/data_numbers.h>
#include <starbench/process.h>
#include <starbench/statistics.h>
#include <starbench/stretch_curve.h>

#include <algorithm>
#include <any>
#include <array>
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
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

constexpr const char* label = "Statistical Stretch";

ProcessDeclaration statistical_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(statistical_stretch_identifier);
    declaration.label = label;
    declaration.summary = "Stretches a linear image from the statistics of its sky: the black "
                          "point a few noise widths below it, and the sky brought to a chosen "
                          "brightness.";
    declaration.description =
        "Makes a linear image, as it comes from stacking, visible in one step. It measures the "
        "sky of each colour channel: its typical brightness (the median of the samples above 0) "
        "and its noise, measured on the darker half of those samples, which stars and nebulae "
        "do not reach. The black point goes Shadow clipping noise widths below the sky, but "
        "never below the darkest sample; then the midtone curve of Histogram Stretch, with the "
        "white point at 1, brings the sky to exactly Background target.\n"
        "\n"
        "Channels says how colour images are stretched. Each on its own gives every channel its "
        "own black point and curve, which makes the background neutral grey. Linked stretches "
        "all channels alike and keeps the colour balance, including a colour cast. Luminance "
        "stretches the brightness of each pixel and multiplies its colour channels by one "
        "factor, which keeps the colours of the linear image and gives strong colour; Colour "
        "keeping mixes that with the linked stretch. A mono image gives the same result in "
        "every mode.\n"
        "\n"
        "Unlike Auto Stretch, which leaves an image whose background is already at the target "
        "or brighter as it is, this process always brings the sky to the target, darker as well "
        "as brighter, and says so when it darkens. It reports the black point and midtone it "
        "found, and how many samples above 0 lie at or below the black point: those become "
        "black, and what they held is lost. Its window shows that share before Apply, below "
        "Shadow clipping. Values above 1 become white, and pixels without a value stay without "
        "a value. It stops with a message, and leaves the image "
        "unchanged, if no sample is above 0 or if the sky is at or above 1 (the image is not "
        "scaled to the range 0 to 1). As an adjustment layer it leaves the picture below as it is "
        "where that picture's sky is at or above 1, and says so.\n"
        "\n"
        "The method follows Statistical Stretch of Seti Astro Suite Pro by Franklin Marek "
        "(GPL-3.0).";
    declaration.credits = {
        detail::seti_astro_suite_pro_credit(CreditKind::method, "Statistical Stretch")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    declaration.assumes_unit_range = true;
    // The statistics are measured on the CPU; the device applies the transfers, except in the
    // luminance mode (see the top of this file).
    declaration.gpu = GpuImplementation{.tolerance = detail::midtone_transfer_gpu_tolerance};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "background_target",
            .label = "Background target",
            .help = "Brightness the sky background should have after the stretch, from 0 "
                    "(black) to 1 (white). Around 0.25 shows faint detail well; lower values give "
                    "a darker picture with more contrast, higher values bring out the faintest "
                    "parts together with their noise.",
            .kind = RealParameter{.default_value = 0.25,
                                  .minimum = 0.001,
                                  .maximum = 0.99,
                                  .step = 0.005,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "shadow_clipping",
            .label = "Shadow clipping",
            .help = "How far below the sky the black point lies, in noise widths: standard "
                    "deviations of the sky's noise, measured on the darker half of the samples "
                    "above 0. Smaller values clip more of the noise to black and give a darker, "
                    "harder background; larger values give a softer one. At 5 next to nothing of "
                    "plain noise is clipped. The black point never goes below the darkest sample "
                    "above 0.",
            .kind = RealParameter{.default_value = 5.0,
                                  .minimum = 0.5,
                                  .maximum = 10.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "channels",
            .label = "Channels",
            .help = "How the channels of a colour image are stretched. Makes no difference for "
                    "mono images.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = "each",
                                 .label = "Each on its own",
                                 .help = "Every channel gets its own black point and curve, so "
                                         "the background becomes neutral grey."},
                                {.identifier = "linked",
                                 .label = "Linked",
                                 .help = "All channels get the same black point and curve, so "
                                         "the colour balance stays, including a colour cast of "
                                         "the background."},
                                {.identifier = "luminance",
                                 .label = "Luminance",
                                 .help = "The brightness of each pixel is stretched and its "
                                         "colour channels are multiplied by one factor, which "
                                         "keeps the colours of the linear image."}},
                    .default_value = "each"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "colour_keeping",
            .label = "Colour keeping",
            .help = "With Channels set to Luminance: how much of the result keeps the colours of "
                    "the linear image. 1 takes the luminance stretch alone, which gives the "
                    "strongest colour; 0 takes the linked stretch; values between mix the two.",
            .kind = RealParameter{.default_value = 0.6,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
            .used_when = ParameterCondition{.parameter = "channels", .options = {"luminance"}},
        },
    };
    return declaration;
}

/// Share of the progress range taken by the statistics; the rest is the stretch itself.
constexpr double statistics_share = 0.7;

/// Pixels per block of the parallel loops.
constexpr std::size_t block_size = std::size_t{1} << 15U;

/// The smallest float above 0, as the lower bound of the samples that count as sky.
constexpr double above_zero = static_cast<double>(std::numeric_limits<float>::denorm_min());

/// A number for a message: six significant digits are enough to recognise a value.
std::string message_number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// "the red channel", "channel 4", "the image", for messages.
std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return "the image";
    }
    if (channels == 3) {
        constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
        return std::string("the ") + colours[channel] + " channel";
    }
    return "channel " + std::to_string(channel + 1);
}

/// The sky of a plane (processes/sky_measure.h).
using Sky = detail::SkyMeasure;

std::optional<Sky> measure_sky(std::span<const float> samples, const ExecutionContext& context) {
    return detail::measure_sky(samples, context);
}

double black_point(const Sky& sky, double shadow_clipping) {
    return detail::sky_black_point(sky, shadow_clipping);
}

/// What the stretch measures on an image, which it reports as its measurement
/// (ExecutionContext::measurements, a std::shared_ptr<const Skies>) and can run with again
/// instead of measuring (ExecutionContext::measured): the sky of each channel, which is all
/// that each channel on its own and the linked channels need, and in the luminance mode for an
/// image of three channels or more the sky of the luminance. The black point, the target and
/// the colour keeping act on the skies, so one measurement serves every setting but the
/// luminance mode where the luminance was not measured.
struct Skies {
    /// One per channel; empty for a channel without a sample above 0.
    std::vector<std::optional<Sky>> channels;
    /// Whether the luminance was measured (the luminance mode, three channels or more).
    bool luminance_measured = false;
    std::optional<Sky> luminance;
};

/// What the stretch does with an image.
struct Plan {
    /// One transfer per channel: the stretch of each channel, or with linked channels and in the
    /// luminance mode the linked stretch.
    std::vector<detail::MidtoneTransfer> transfers;
    /// In the luminance mode, for an image of three channels or more: the transfer of the
    /// luminance.
    std::optional<detail::MidtoneTransfer> luminance;
    double colour_keeping = 0.0;
    /// What each black point clips, in the order of the messages; nothing for a plan made from
    /// a measurement (plan_measured), which counts nothing.
    BlackPointClipping clipping;
    /// What was measured.
    Skies skies;
    /// Whether the image stays as it is: a composite below an adjustment layer whose sky is at or
    /// above white. There are no transfers then.
    bool unchanged = false;
};

/// The transfer that brings median, after the black point black, to the target: the one
/// computation of the transfers, measured or given the measurement.
detail::MidtoneTransfer transfer_of(double median, double black, double target) {
    // 0 <= black < median < 1 (see the top of this file), so 0 < x < 1.
    const double x = (median - black) / (1.0 - black);
    return {black, detail::midtone_for(x, target), 1.0};
}

/// The black point and median of the linked channels: the lowest of the channels' black points
/// and the mean of their medians, over the channels that have a sky.
std::pair<double, double> linked_sky(const std::vector<std::optional<Sky>>& skies,
                                     double shadow_clipping) {
    double black = 1.0;
    double median_sum = 0.0;
    std::size_t measured = 0;
    for (const std::optional<Sky>& sky : skies) {
        if (sky) {
            black = std::min(black, black_point(*sky, shadow_clipping));
            median_sum += sky->median;
            ++measured;
        }
    }
    return {black, median_sum / static_cast<double>(measured)};
}

/// "red", "channel 4", "image": the subject of a channel's black point (BlackPointClip).
std::string channel_subject(std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return "image";
    }
    if (channels == 3) {
        constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
        return colours[channel];
    }
    return "channel " + std::to_string(channel + 1);
}

/// The finite samples above 0 at or below the black point, which the transfer makes 0.
std::uint64_t clipped_samples(std::span<const float> samples, double black,
                              const ExecutionContext& context) {
    // range_count counts nothing where black lies below the smallest float above 0.
    return detail::range_count(samples, above_zero, black, context);
}

/// A share in percent for a message: two significant digits, and at least two decimals, so that
/// a share above 0 never reads as 0 (the app's figures follow the same rule).
std::string percent_text(double share) {
    const double percent = 100.0 * share;
    int decimals = 2;
    if (percent > 0.0 && percent < 1.0) {
        decimals = std::max(2, 1 - static_cast<int>(std::floor(std::log10(percent))));
    }
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(decimals) << percent << " %";
    return stream.str();
}

/// What a black point clips, as the end of its message.
std::string clip_text(const BlackPointClip& clip, bool pixels) {
    if (clip.clipped == 0) {
        return "the black point clips nothing";
    }
    return "the black point clips " + std::to_string(clip.clipped) + " of the " +
           std::to_string(clip.counted) +
           (pixels ? " pixels whose luminance is above 0 (" : " samples above 0 (") +
           percent_text(clip.share()) + ")";
}

/// The transfer that brings median, after the black point, to the target, and its message with
/// what the black point clips (clip.black_point is the black point).
detail::MidtoneTransfer transfer_for(double median, const BlackPointClip& clip, double target,
                                     const std::string& subject, const ExecutionContext& context) {
    const double black = clip.black_point;
    const double x = (median - black) / (1.0 - black);
    const detail::MidtoneTransfer transfer = transfer_of(median, black, target);
    const double midtone = detail::midtone_for(x, target);
    context.report_message(std::string(label) + ": " + subject + ": sky " + message_number(median) +
                           ", black point " + message_number(black) + ", midtone " +
                           message_number(midtone) + "; " +
                           clip_text(clip, clip.subject == "luminance") + ".");
    if (x > target) {
        context.report_caution(std::string(label) + ": the sky of " + subject + " is brighter " +
                               "than the target after the black point, so the stretch darkens "
                               "it; the image may have been stretched before.");
    }
    return transfer;
}

/// Whether the sky of a channel, or with luminance that of the luminance, is at or above white.
bool sky_at_white(const Skies& skies, bool luminance) {
    const auto at_white = [](const std::optional<Sky>& sky) { return sky && sky->median >= 1.0; };
    return std::any_of(skies.channels.begin(), skies.channels.end(), at_white) ||
           (luminance && at_white(skies.luminance));
}

/// The skies of the channels, each checked to lie below 1, except in a composite below an
/// adjustment layer.
std::vector<std::optional<Sky>> channel_skies(const Image& input, const ExecutionContext& context) {
    const std::size_t channels = input.channels();
    std::vector<std::optional<Sky>> skies;
    for (std::size_t c = 0; c < channels; ++c) {
        const auto share = static_cast<double>(channels);
        skies.push_back(
            measure_sky(input.plane(c), context.part(static_cast<double>(c) / share,
                                                     static_cast<double>(c + 1) / share)));
        if (skies.back() && skies.back()->median >= 1.0 && !context.composite) {
            throw ProcessError(detail::unit_range_refusal(
                label, "the sky of " + channel_name(c, channels), skies.back()->median));
        }
    }
    if (std::none_of(skies.begin(), skies.end(),
                     [](const std::optional<Sky>& sky) { return sky.has_value(); })) {
        throw ProcessError(std::string(label) +
                           ": the image has no sample above 0, so there is no sky to measure.");
    }
    return skies;
}

/// One transfer for all channels: the lowest of their black points and the mean of their
/// medians, over the channels that have a sky; what the black point clips of all their samples
/// goes to clipping.
detail::MidtoneTransfer
linked_transfer(const Image& input, const std::vector<std::optional<Sky>>& skies,
                double shadow_clipping, double target, BlackPointClipping& clipping,
                const ExecutionContext& counting, const ExecutionContext& context) {
    const auto [black, median] = linked_sky(skies, shadow_clipping);
    BlackPointClip clip{.subject = skies.size() == 1 ? "image" : "linked"};
    for (const std::optional<Sky>& sky : skies) {
        if (sky) {
            clip.counted += sky->count;
        }
    }
    clip.black_point = black;
    const auto share = static_cast<double>(skies.size());
    for (std::size_t c = 0; c < skies.size(); ++c) {
        if (skies[c]) {
            clip.clipped += clipped_samples(
                input.plane(c), black,
                counting.part(static_cast<double>(c) / share, static_cast<double>(c + 1) / share));
        }
    }
    clipping.black_points.push_back(clip);
    const std::string subject = skies.size() == 1 ? "the image" : "the linked channels";
    return transfer_for(median, clip, target, subject, context);
}

Plan plan_for(const Image& input, const ParameterSet& parameters, const ExecutionContext& context) {
    const double target = parameters.real("background_target");
    const double clipping = parameters.real("shadow_clipping");
    const std::string mode = parameters.choice("channels");
    const std::size_t channels = input.channels();
    const bool luminance = mode == "luminance" && channels >= 3;
    const ExecutionContext own = context.part(0.0, luminance ? 0.5 : 1.0);
    // The sky first, then the count of what the black points clip.
    const ExecutionContext counting = own.part(0.9, 1.0);

    Plan plan;
    const std::vector<std::optional<Sky>> skies = channel_skies(input, own.part(0.0, 0.9));
    plan.skies.channels = skies;
    plan.skies.luminance_measured = luminance;
    const auto left_as_it_is = [&] {
        context.report_caution(std::string(label) + ": the sky is at or above white, so the image "
                                                    "is left as it is.");
        context.report_progress(1.0);
        Plan none;
        none.skies = plan.skies;
        none.unchanged = true;
        return none;
    };
    if (sky_at_white(plan.skies, false)) {
        return left_as_it_is();
    }
    // The luminance is measured last, and its sky can leave a composite as it is. What the linked
    // stretch reports waits until then.
    std::vector<std::pair<bool, std::string>> held; // whether a caution, and the text
    ExecutionContext linked_context = context;
    if (luminance && context.composite) {
        linked_context.messages = [&held](std::string_view text) {
            held.emplace_back(false, text);
        };
        linked_context.cautions = [&held](std::string_view text) { held.emplace_back(true, text); };
    }
    if (mode == "each" && channels > 1) {
        const auto share = static_cast<double>(channels);
        for (std::size_t c = 0; c < channels; ++c) {
            if (skies[c]) {
                const double black = black_point(*skies[c], clipping);
                const BlackPointClip clip{
                    .subject = channel_subject(c, channels),
                    .black_point = black,
                    .clipped = clipped_samples(input.plane(c), black,
                                               counting.part(static_cast<double>(c) / share,
                                                             static_cast<double>(c + 1) / share)),
                    .counted = skies[c]->count};
                plan.clipping.black_points.push_back(clip);
                plan.transfers.push_back(transfer_for(skies[c]->median, clip, target,
                                                      channel_name(c, channels), context));
            } else {
                // A channel without a sample above 0 is left as it is (clipped to 0..1).
                plan.transfers.emplace_back(0.0, 0.5, 1.0);
            }
        }
    } else {
        plan.transfers.assign(channels, linked_transfer(input, skies, clipping, target,
                                                        plan.clipping, counting, linked_context));
    }
    if (luminance) {
        const std::vector<float> plane = detail::brightness_plane(input, context.part(0.5, 0.6));
        const std::optional<Sky> sky = measure_sky(plane, context.part(0.6, 0.95));
        if (!sky) {
            throw ProcessError(std::string(label) +
                               ": no pixel has a luminance above 0, so there is no sky to "
                               "measure. Choose Linked or Each on its own for this image.");
        }
        plan.skies.luminance = sky;
        if (sky_at_white(plan.skies, true) && context.composite) {
            return left_as_it_is();
        }
        for (const auto& [caution, text] : held) {
            if (caution) {
                context.report_caution(text);
            } else {
                context.report_message(text);
            }
        }
        if (sky->median >= 1.0) {
            throw ProcessError(
                detail::unit_range_refusal(label, "the sky of the luminance", sky->median));
        }
        const double black = black_point(*sky, clipping);
        const BlackPointClip clip{.subject = "luminance",
                                  .black_point = black,
                                  .clipped = clipped_samples(plane, black, context.part(0.95, 1.0)),
                                  .counted = sky->count};
        plan.clipping.black_points.push_back(clip);
        plan.luminance = transfer_for(sky->median, clip, target, "the luminance", context);
        plan.colour_keeping = parameters.real("colour_keeping");
    }
    context.report_progress(1.0);
    return plan;
}

/// The skies of the context's measurement (ExecutionContext::measured) if they serve the
/// parameters on an image of that many channels; null otherwise, and the stretch measures.
const Skies* given_skies(const ExecutionContext& context, const ParameterSet& parameters,
                         std::size_t channels) {
    const auto* given = std::any_cast<std::shared_ptr<const Skies>>(&context.measured);
    if (given == nullptr || !*given || (*given)->channels.size() != channels) {
        return nullptr;
    }
    const Skies& skies = **given;
    const bool luminance = parameters.choice("channels") == "luminance" && channels >= 3;
    if (luminance && !skies.luminance_measured) {
        return nullptr;
    }
    if (!context.composite && sky_at_white(skies, luminance)) {
        return nullptr; // measured in a composite; elsewhere such an image is refused
    }
    return &skies;
}

/// The plan of plan_for from what it measured, computed as plan_for computes it, so that the
/// transfers are the same, bit for bit; without the count of what the black points clip and
/// without messages or cautions.
Plan plan_measured(const Skies& skies, const ParameterSet& parameters) {
    const double target = parameters.real("background_target");
    const double clipping = parameters.real("shadow_clipping");
    const std::string mode = parameters.choice("channels");
    const std::size_t channels = skies.channels.size();
    Plan plan;
    plan.skies = skies;
    if (sky_at_white(skies, mode == "luminance" && channels >= 3)) {
        plan.unchanged = true;
        return plan;
    }
    if (mode == "each" && channels > 1) {
        for (const std::optional<Sky>& sky : skies.channels) {
            plan.transfers.push_back(
                sky ? transfer_of(sky->median, black_point(*sky, clipping), target)
                    : detail::MidtoneTransfer(0.0, 0.5, 1.0));
        }
    } else {
        const auto [black, median] = linked_sky(skies.channels, clipping);
        plan.transfers.assign(channels, transfer_of(median, black, target));
    }
    if (mode == "luminance" && channels >= 3) {
        const Sky& sky = *skies.luminance;
        plan.luminance = transfer_of(sky.median, black_point(sky, clipping), target);
        plan.colour_keeping = parameters.real("colour_keeping");
    }
    return plan;
}

/// The pixel x stretched through its luminance with its colour kept, into kept, all within 0..1.
/// False where the luminance cannot be taken: a sample that is not finite, or a luminance too
/// large for a float.
bool kept_colour(const std::array<float, 3>& x, const detail::MidtoneTransfer& luminance,
                 std::array<double, 3>& kept) {
    if (!std::all_of(x.begin(), x.end(), [](float v) { return std::isfinite(v); })) {
        return false;
    }
    // As brightness_plane computes it, so that the pixel meets the transfer measured there.
    const float y = detail::float_result((detail::luminance_red * static_cast<double>(x[0]) +
                                          detail::luminance_green * static_cast<double>(x[1])) +
                                         detail::luminance_blue * static_cast<double>(x[2]));
    if (!std::isfinite(y)) {
        return false;
    }
    const double stretched = luminance.unrounded(y);
    kept = {};
    if (!(stretched > 0.0)) {
        // At or below the black point of the luminance (which is at least 0): black.
        return true;
    }
    const double factor = stretched / static_cast<double>(y);
    double largest = 1.0;
    for (std::size_t c = 0; c < 3; ++c) {
        kept[c] = std::max(0.0, static_cast<double>(x[c]) * factor);
        largest = std::max(largest, kept[c]);
    }
    for (double& value : kept) {
        value /= largest;
    }
    return true;
}

/// The luminance mode (see the top of this file).
void stretch_keeping_colour(const Image& input, const Plan& plan, Image& output,
                            const ExecutionContext& context) {
    const std::size_t channels = input.channels();
    const detail::MidtoneTransfer& luminance = *plan.luminance;
    const double keeping = plan.colour_keeping;
    std::vector<std::span<const float>> sources;
    std::vector<std::span<float>> targets;
    for (std::size_t c = 0; c < channels; ++c) {
        sources.push_back(input.plane(c));
        targets.push_back(output.plane(c));
    }
    detail::parallel_for(
        input.plane_size(), block_size, context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const std::array<float, 3> x{sources[0][i], sources[1][i], sources[2][i]};
                std::array<double, 3> linked{};
                for (std::size_t c = 0; c < 3; ++c) {
                    linked[c] = plan.transfers[c].unrounded(x[c]);
                }
                std::array<double, 3> kept{};
                const bool colour = kept_colour(x, luminance, kept);
                for (std::size_t c = 0; c < 3; ++c) {
                    targets[c][i] = static_cast<float>(
                        colour ? (1.0 - keeping) * linked[c] + keeping * kept[c] : linked[c]);
                }
                for (std::size_t c = 3; c < channels; ++c) {
                    targets[c][i] = plan.transfers[c](sources[c][i]);
                }
            }
        });
}

class StatisticalStretch final : public Process {
  public:
    StatisticalStretch() : Process(statistical_stretch_declaration()) {}

  protected:
    [[nodiscard]] bool can_run_measured(const ParameterSet& parameters,
                                        const std::any& measurement) const override {
        const auto* skies = std::any_cast<std::shared_ptr<const Skies>>(&measurement);
        if (skies == nullptr || !*skies) {
            return false;
        }
        return parameters.choice("channels") != "luminance" || (*skies)->channels.size() < 3 ||
               (*skies)->luminance_measured;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Plan plan = plan_of(input, parameters, context);
        if (plan.unchanged) {
            return input;
        }
        // Every sample is written by apply_transfers or stretch_keeping_colour.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const ExecutionContext rest = context.part(statistics_share, 1.0);
        if (plan.luminance) {
            stretch_keeping_colour(input, plan, output, rest);
        } else {
            detail::apply_transfers(input, plan.transfers, output, rest);
        }
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        if (parameters.choice("channels") == "luminance" && input.channels() >= 3) {
            // On the CPU (see the top of this file).
            context.report_processor();
            return compute(input, parameters, context);
        }
        const Plan plan = plan_of(input, parameters, context);
        if (plan.unchanged) {
            return input;
        }
        return detail::apply_transfers_on_gpu(input, plan.transfers,
                                              context.part(statistics_share, 1.0));
    }

  private:
    /// The plan for the input: from the measurement the context gives where it serves, without
    /// findings; otherwise measured, with the findings and the measurement reported.
    static Plan plan_of(const Image& input, const ParameterSet& parameters,
                        const ExecutionContext& context) {
        if (const Skies* skies = given_skies(context, parameters, input.channels())) {
            context.report_progress(statistics_share);
            return plan_measured(*skies, parameters);
        }
        Plan plan = plan_for(input, parameters, context.part(0.0, statistics_share));
        context.report_findings(std::make_shared<const BlackPointClipping>(plan.clipping));
        context.report_measurement(std::make_shared<const Skies>(plan.skies));
        return plan;
    }
};

} // namespace

std::unique_ptr<Process> make_statistical_stretch() {
    return std::make_unique<StatisticalStretch>();
}

} // namespace starbench::processes

namespace starbench {

BlackPointClipping statistical_stretch_clipping(const Image& image, const ParameterSet& parameters,
                                                const ExecutionContext& context) {
    if (parameters.declaration().identifier != statistical_stretch_identifier) {
        throw ParameterError("the parameters belong to " + parameters.declaration().identifier +
                             ", not to statistical_stretch");
    }
    if (image.empty()) {
        throw ProcessError(std::string(processes::label) + ": there is no image to process");
    }
    // Measured as the process measures before it stretches; its messages go to the context.
    BlackPointClipping clipping = processes::plan_for(image, parameters, context).clipping;
    context.report_progress(1.0);
    return clipping;
}

} // namespace starbench
