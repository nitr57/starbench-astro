// SPDX-License-Identifier: GPL-3.0-or-later

// neutral_background: makes the sky background of a colour image neutral grey by shifting or
// scaling the channels so that their background levels agree.
//
// The background level of a channel is a clipped median: starting from all finite samples up to
// the ceiling, the median m and the noise width s = 1.4826 MAD (statistics.h) are measured, the
// samples outside m - k s .. m + k s are left out, and this is repeated with the remaining
// samples until they no longer change or m moves by at most a thousandth of s (at most
// max_rounds times). This is the background estimate of E. Bertin and S. Arnouts, "SExtractor:
// Software for source extraction", Astronomy and Astrophysics Supplement Series 117 (1996),
// 393-404, in its section on background estimation: a histogram clipped iteratively at +-3 sigma
// around its median until convergence; here with the MAD as the robust measure of sigma
// (P. J. Rousseeuw and C. Croux, cited in statistics.h) and the clipped median as the level. Stars,
// nebulae and dark borders lie outside the clipping range of the sky and drop out; the median and
// MAD are exact (radix selection) and the same with any number of threads.
//
// The correction is then the simplest that makes the levels agree: an offset per channel
// (light pollution adds to every pixel, so subtracting its colour is physically right for it), or
// a factor per channel.
//
// On a GPU device the measurement stays on the CPU, with the exact median and MAD above, and
// gives the same offsets and factors; they reach the kernel channel_scale.comp as the bits of
// the doubles, in its parameters. The kernel computes the correction in the prelude's 64-bit
// arithmetic, which gives the CPU's results bit for bit (tolerance 0).

#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/background_area.h"
#include "processes/channel_scale.h"
#include "statistics_range.h"

#include <starbench/process.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <ios>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration neutral_background_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "neutral_background";
    declaration.label = "Neutral Background";
    declaration.summary = "Makes the sky background neutral grey by bringing the background "
                          "levels of the colour channels together.";
    declaration.description =
        "Removes a colour cast from the sky background of a colour image, such as the orange "
        "glow of street lights or a green tint from the camera. It measures the background level "
        "of each colour channel and then shifts (or scales) each channel so that all of them "
        "have the same background level. Stars and objects keep their colours relative to the "
        "background.\n"
        "\n"
        "Use it on the linear image, before stretching, after gradients are removed (a gradient "
        "of a different colour in each corner cannot be neutralised with one setting per "
        "channel). The background level is measured robustly: the median brightness of the "
        "channel, after pixels much brighter or darker than the typical sky (stars, nebulae, "
        "dark borders) are left out; Tolerance says how far from the sky a pixel may be and "
        "still count. If an object fills most of the frame, set Ceiling just above the "
        "brightness of the sky, so that the object is not taken for background.\n"
        "\n"
        "Shift adds a constant to each channel; it is the right correction for light pollution "
        "and sky glow, which add light to every pixel. Scale multiplies each channel instead, "
        "like a white balance, which also changes the colour of stars. Target says where the "
        "common background level ends up: at the average of the channels' levels, which keeps "
        "the background as bright as it was, or at the darkest channel's level, which only ever "
        "darkens.\n"
        "\n"
        "Values are not clipped: a shift may take dark pixels of a channel below 0, which "
        "stretches show as black. Pixels without a value stay without a value, and infinite "
        "values stay infinite; neither is used for the measurement. A mono image is left as it "
        "is, since it has no colour to neutralise, and so is a channel without any finite value "
        "(it is not used for the target either). The process stops with a message, and leaves "
        "the image as it was, if a channel has no pixel at or below Ceiling, or, with Scale, if "
        "a channel's background is at or below 0.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // Bit-identical results; see the top of this file and channel_scale.comp.
    declaration.gpu = GpuImplementation{.tolerance = 0.0};
    // 32-bit floating point for previews; see channel_scale_fast.comp. The measurement runs on
    // the CPU as in the reference.
    declaration.fast_gpu = FastGpuImplementation{.tolerance = detail::fast_channel_scale_tolerance,
                                                 .outlier_fraction = 0.0,
                                                 .outweighs_copying = false};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "correction",
            .label = "Correction",
            .help = "How the channels are brought together. Shift adds a constant to each "
                    "channel, right for light pollution. Scale multiplies each channel, like a "
                    "white balance on the background.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = "shift",
                                         .label = "Shift",
                                         .help = "Adds a constant to each channel, so that its "
                                                 "background reaches the target. Keeps the "
                                                 "colour of stars and objects."},
                            ChoiceOption{.identifier = "scale",
                                         .label = "Scale",
                                         .help = "Multiplies each channel, so that its "
                                                 "background reaches the target. Changes the "
                                                 "colour of everything by the same factors."},
                        },
                    .default_value = "shift"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "target",
            .label = "Target",
            .help = "The background level all channels end up with: the average of their "
                    "levels (keeps the brightness of the background) or the level of the darkest "
                    "channel (the background only gets darker).",
            .kind = ChoiceParameter{.options =
                                        {
                                            ChoiceOption{.identifier = "average",
                                                         .label = "Average",
                                                         .help = "The mean of the channels' "
                                                                 "background levels."},
                                            ChoiceOption{.identifier = "darkest",
                                                         .label = "Darkest channel",
                                                         .help = "The lowest of the channels' "
                                                                 "background levels."},
                                        },
                                    .default_value = "average"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "tolerance",
            .label = "Tolerance",
            .help = "How far from the typical sky a pixel may be and still count as background, "
                    "in noise widths (standard deviations of the background noise). Smaller "
                    "values leave out more of the faint outskirts of objects; larger values let "
                    "more of them in. 3 suits most images.",
            .kind = RealParameter{.default_value = 3.0,
                                  .minimum = 1.0,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "ceiling",
            .label = "Ceiling",
            .help = "Pixels brighter than this never count as background, in any channel. "
                    "Leave it at 1 unless an object fills most of the frame; then set it just "
                    "above the brightness of the sky between the stars.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.00001,
                                  .maximum = 1.0,
                                  .step = 0.00001,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 5},
            .advanced = true,
        },
    };
    for (auto& parameter : detail::background_area_parameters()) {
        declaration.parameters.push_back(std::move(parameter));
    }
    return declaration;
}

/// Most rounds of clipping. The clipped set converges after a handful of rounds on sky images;
/// the limit keeps the time bounded for pathological ones.
constexpr int max_rounds = 10;

/// The clipping stops when the level moves by at most this fraction of the noise width from one
/// round to the next: far below the uncertainty of the level, and it saves the many rounds in
/// which the edges of a clipped noise distribution shrink by single samples.
constexpr double settled_fraction = 0.001;

/// Share of the progress range taken by the measurement; the rest is the correction.
constexpr double measuring_share = 0.8;

/// Samples per block of the parallel loop of the correction.
constexpr std::size_t block_size = std::size_t{1} << 16U;

/// A number for a message: six significant digits are enough to recognise a value.
std::string message_number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// "the red channel" and so on for the channels of an RGB image, otherwise "channel <n>".
std::string channel_name(std::size_t channel, std::size_t channels) {
    if (channels == 3) {
        constexpr const char* colours[] = {"red", "green", "blue"};
        return std::string("the ") + colours[channel] + " channel";
    }
    return "channel " + std::to_string(channel + 1);
}

/// The background level of one channel (see the top of this file), or nothing if the channel has
/// no finite sample up to the ceiling.
std::optional<double> background_level(std::span<const float> samples, double tolerance,
                                       double ceiling, const ExecutionContext& context) {
    double lower = -std::numeric_limits<double>::max();
    double upper = ceiling;
    std::size_t count = 0;
    std::optional<double> level;
    for (int round = 0; round < max_rounds; ++round) {
        const ExecutionContext part = context.part(static_cast<double>(round) / max_rounds,
                                                   static_cast<double>(round + 1) / max_rounds);
        const detail::RangeStatistics statistics =
            detail::range_statistics(samples, lower, upper, part);
        if (statistics.count == 0) {
            break;
        }
        const double noise = mad_to_standard_deviation * statistics.mad;
        const bool settled =
            level && std::abs(statistics.median - *level) <= settled_fraction * noise;
        level = statistics.median;
        if (statistics.count == count || settled) {
            // The set is the same, or the level moves by much less than its own uncertainty.
            break;
        }
        count = statistics.count;
        const double width = tolerance * noise;
        const double next_lower = statistics.median - width;
        const double next_upper = std::min(ceiling, statistics.median + width);
        if (next_lower == lower && next_upper == upper) {
            break;
        }
        lower = next_lower;
        upper = next_upper;
    }
    context.report_progress(1.0);
    return level;
}

class NeutralBackground final : public Process {
  public:
    NeutralBackground() : Process(neutral_background_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        const auto area = detail::background_area_in(size, parameters, "Neutral Background");
        if (const auto* problem = std::get_if<std::string>(&area)) {
            return *problem;
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::size_t channels = input.channels();
        // Offset and factor of every channel; a channel with offset 0 and factor 1 is copied.
        std::vector<double> offsets(channels, 0.0);
        std::vector<double> factors(channels, 1.0);
        if (channels > 1) {
            measure(input, parameters, context.part(0.0, measuring_share), offsets, factors);
        }

        // Every sample is written by the loop below.
        Image output = Image::uninitialized(input.width(), input.height(), channels);
        output.metadata() = input.metadata();
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane = input.plane_size();
        detail::parallel_for(
            source.size(), block_size, context.part(channels > 1 ? measuring_share : 0.0, 1.0),
            [&](std::size_t begin, std::size_t end) {
                // A block may cross from one plane into the next.
                for (std::size_t i = begin; i < end;) {
                    const std::size_t channel = i / plane;
                    const std::size_t stop = std::min(end, (channel + 1) * plane);
                    const double offset = offsets[channel];
                    const double factor = factors[channel];
                    if (offset == 0.0 && factor == 1.0) {
                        // Copied, so that every bit stays (-0 and the payload of NaN included).
                        std::copy(source.begin() + static_cast<std::ptrdiff_t>(i),
                                  source.begin() + static_cast<std::ptrdiff_t>(stop),
                                  target.begin() + static_cast<std::ptrdiff_t>(i));
                        i = stop;
                        continue;
                    }
                    for (; i < stop; ++i) {
                        // NaN and infinities pass through unchanged: the offset and the factor
                        // are finite, and the factor is above 0.
                        target[i] =
                            detail::float_result(static_cast<double>(source[i]) * factor + offset);
                    }
                }
            });
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        return scale_on_gpu(input, parameters, false, context);
    }

    [[nodiscard]] Image compute_fast_on_gpu(const Image& input, const ParameterSet& parameters,
                                            const ExecutionContext& context) const override {
        return scale_on_gpu(input, parameters, true, context);
    }

  private:
    /// The GPU implementations: the measurement on the CPU, the correction on the device, with
    /// the fast kernel if fast is true.
    static Image scale_on_gpu(const Image& input, const ParameterSet& parameters, bool fast,
                              const ExecutionContext& context) {
        const std::size_t channels = input.channels();
        std::vector<double> offsets(channels, 0.0);
        std::vector<double> factors(channels, 1.0);
        if (channels > 1) {
            measure(input, parameters, context.part(0.0, measuring_share), offsets, factors);
        }
        std::vector<detail::ChannelScale> scales;
        for (std::size_t c = 0; c < channels; ++c) {
            const bool unchanged = offsets[c] == 0.0 && factors[c] == 1.0;
            scales.push_back({.form = unchanged ? detail::ChannelScale::Form::copy
                                                : detail::ChannelScale::Form::scale_offset,
                              .factor = factors[c],
                              .offset = offsets[c]});
        }
        const ExecutionContext correcting = context.part(channels > 1 ? measuring_share : 0.0, 1.0);
        return fast ? detail::fast_scale_channels_on_gpu(input, scales, correcting)
                    : detail::scale_channels_on_gpu(input, scales, correcting);
    }

    /// Measures the background of every channel and sets the offsets (Shift) or factors (Scale)
    /// that bring them to the target. Throws ProcessError for a background at or below 0 with
    /// Scale.
    static void measure(const Image& input, const ParameterSet& parameters,
                        const ExecutionContext& context, std::vector<double>& offsets,
                        std::vector<double>& factors) {
        const std::size_t channels = input.channels();
        const double tolerance = parameters.real("tolerance");
        const double ceiling = parameters.real("ceiling");
        const auto area = std::get<detail::BackgroundArea>(detail::background_area_in(
            {input.width(), input.height(), channels}, parameters, "Neutral Background"));
        std::vector<float> storage;
        std::vector<std::optional<double>> levels(channels);
        for (std::size_t c = 0; c < channels; ++c) {
            const auto index = static_cast<double>(c);
            const auto plane = detail::area_samples(input, c, area, storage);
            levels[c] =
                background_level(plane, tolerance, ceiling,
                                 context.part(index / static_cast<double>(channels),
                                              (index + 1.0) / static_cast<double>(channels)));
            if (!levels[c] && parameters.choice("background_area") == "rectangle") {
                throw ProcessError("Neutral Background: no finite sample of " +
                                   channel_name(c, channels) +
                                   " at or below Ceiling in the rectangle. Choose another area.");
            }
            if (!levels[c] && std::any_of(plane.begin(), plane.end(),
                                          [](float sample) { return std::isfinite(sample); })) {
                throw ProcessError("Neutral Background: no pixel of " + channel_name(c, channels) +
                                   " is at or below the ceiling (" + message_number(ceiling) +
                                   "), so there is no background to measure. Raise Ceiling, or "
                                   "scale the image to the range 0 to 1 first.");
            }
        }

        double sum = 0.0;
        double darkest = std::numeric_limits<double>::infinity();
        std::size_t measured = 0;
        for (const auto& level : levels) {
            if (level) {
                sum += *level;
                darkest = std::min(darkest, *level);
                ++measured;
            }
        }
        if (measured == 0) {
            // No channel has a background to measure: nothing to neutralise.
            return;
        }
        const double target = parameters.choice("target") == "darkest"
                                  ? darkest
                                  : sum / static_cast<double>(measured);
        const bool scale = parameters.choice("correction") == "scale";
        for (std::size_t c = 0; c < channels; ++c) {
            if (!levels[c]) {
                continue;
            }
            if (!scale) {
                offsets[c] = target - *levels[c];
                continue;
            }
            if (!(*levels[c] > 0.0)) {
                throw ProcessError("Neutral Background: the background of " +
                                   channel_name(c, channels) + " is " + message_number(*levels[c]) +
                                   ", at or below 0, so it cannot be scaled to the others. Use "
                                   "Shift, or check the image for an offset that made the "
                                   "background negative.");
            }
            factors[c] = target / *levels[c];
        }
    }
};

} // namespace

std::unique_ptr<Process> make_neutral_background() { return std::make_unique<NeutralBackground>(); }

} // namespace starbench::processes
