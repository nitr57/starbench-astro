// SPDX-License-Identifier: GPL-3.0-or-later

// auto_stretch: a midtone stretch whose black point and midtone are derived from the median and
// the median absolute deviation (MAD) of the image.
//
// The black point lies shadow_clipping noise widths below the median, the noise width being
// estimated as 1.4826 MAD (see starbench/statistics.h); the midtone is the one for which the
// midtone transfer function maps the median, after the black point, to background_target (the
// closed form and its derivation are at midtone_for in midtone_transfer.h). The Siril
// documentation describes an automatic stretch with the same kind of settings, shadows clipping
// in sigma units below the background and a target background, on the page cited in
// midtone_transfer.h (command "autostretch"); the formulas here are derived independently. The
// defaults, 2.8 noise widths and a background of 0.25, are the defaults that the same
// documentation gives for that command: Free-Astro Team, Siril 1.4.4 documentation, "Commands",
// autostretch (2025), https://siril.readthedocs.io/en/stable/Commands.html.

#include "process/credits.h"
#include "processes/midtone_transfer.h"

#include <starbench/data_numbers.h>

#include <starbench/display.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <ios>
#include <locale>
#include <memory>
#include <mutex>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration auto_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "auto_stretch";
    declaration.label = "Auto Stretch";
    declaration.summary = "Makes a linear image visible by measuring its background and choosing "
                          "the black point and midtone automatically.";
    declaration.description =
        "Brightens a linear image, as it comes from stacking, without asking for any numbers. "
        "It measures the sky background of each colour channel: its typical brightness (the "
        "median) and how much it varies (the median absolute deviation, a measure of the noise "
        "that stars hardly affect). From these it chooses a black point and a midtone and "
        "applies the same curve as Histogram Stretch, with the white point at 1.\n"
        "\n"
        "The black point lies a few noise widths below the background (Shadow clipping), so the "
        "background turns dark without losing its faint detail. The midtone is chosen so that "
        "the background ends up exactly as bright as Background target.\n"
        "\n"
        "With Link channels on, all colour channels get the same black point and midtone, so the "
        "colour balance of the image is kept, including a colour cast of the background. The "
        "black point is then the lowest of the channels' own black points, so that no channel "
        "loses more of its background than Shadow clipping allows, and the average of the "
        "channels' backgrounds is brought to the target. With Link channels off, each channel "
        "gets its own black point and midtone and its background is brought to the target, "
        "which makes the background neutral grey. A mono image gives the same result either "
        "way.\n"
        "\n"
        "Special cases. A background that is already at or above the target, as in an image that "
        "was stretched before, is not darkened: the image (or the channel, when the channels are "
        "not linked) gets no curve. If the background has no measurable noise, as in a constant "
        "image, the black point is 0. A channel without any finite value is not measured. Channels "
        "after the third, or after the first of a grey image, such as an alpha channel, are not "
        "measured: linked, they get the common curve, otherwise none. As in Histogram Stretch, "
        "values below the black point become black and values above 1 white; where there is no "
        "curve, values below 0 and above 1 are clipped all the same. Pixels without a value stay "
        "without a value. The process stops with a message, and leaves the image unchanged, if the "
        "background is at or below 0, if it is at or above 1 (the image is not scaled to the range "
        "0 to 1), or if the measured channels have no pixel value at all. As an adjustment layer "
        "it leaves the picture below as it is where that picture's background is at or above 1, "
        "and says so.";
    declaration.credits = {detail::siril_credit(CreditKind::defaults, "autostretch")};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it measures the whole image.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    // The statistics are measured on the CPU; the device applies the transfers.
    declaration.gpu = GpuImplementation{.tolerance = detail::midtone_transfer_gpu_tolerance};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "background_target",
            .label = "Background target",
            .help =
                "Brightness the sky background should have after the stretch, on the scale "
                "from 0 (black) to 1 (white). Around 0.25 shows faint detail well; lower values "
                "give a darker, higher-contrast picture, higher values bring out more of the "
                "faintest parts together with their noise.",
            .kind = RealParameter{.default_value = 0.25,
                                  .minimum = 0.01,
                                  .maximum = 0.5,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "link_channels",
            .label = "Link channels",
            .help = "On: every colour channel is stretched with the same settings, which keeps "
                    "the colour balance of the image, including a colour cast of the background. "
                    "Off: every channel is stretched on its own, which makes the background "
                    "neutral grey; use it when the background still has a colour cast that "
                    "should go. Makes no difference for mono images.",
            .kind = BooleanParameter{.default_value = true},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "shadow_clipping",
            .label = "Shadow clipping",
            .help = "Distance of the black point below the background in noise widths. Smaller "
                    "values give more contrast but clip more faint detail.",
            .kind = RealParameter{.default_value = 2.8,
                                  .minimum = 0.5,
                                  .maximum = 10.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "sigma",
                                  .decimals = 1},
            .advanced = true,
        },
    };
    return declaration;
}

/// Share of the progress range taken by the statistics; the rest is the stretch itself. Measured:
/// about 0.5 s against 0.23 s on one thread for a 26-megapixel RGB image.
constexpr double statistics_share = 0.7;

/// A number for a message: six significant digits are enough to recognise a value.
std::string message_number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

/// "the background" or "the background of the red channel", of 1 or 3 measured channels.
std::string background_name(std::size_t channel, std::size_t channels) {
    if (channels == 1) {
        return "the background";
    }
    constexpr const char* colours[] = {"red", "green", "blue"};
    return std::string("the background of the ") + colours[channel] + " channel";
}

/// Black point and midtone; the white point is always 1.
struct Settings {
    double black = 0.0;
    double midtone = 0.5;
};

/// Black point 0 and midtone 1/2: values in 0..1 stay as they are.
constexpr Settings unchanged{};

/// The black point for one channel: shadow_clipping noise widths below the median, not below 0.
/// A MAD of 0 (more than half of the samples have the same value, as in a constant image) gives
/// no noise width to measure with; the black point is then 0, so that nothing is clipped and the
/// median can still be brought to the target.
double black_point(const ChannelStatistics& statistics, double shadow_clipping) {
    if (!(statistics.mad > 0.0)) {
        return 0.0;
    }
    return std::max(0.0, statistics.median -
                             shadow_clipping * mad_to_standard_deviation * statistics.mad);
}

/// Settings that bring median to target with the given black point, for 0 < median < 1 and
/// 0 <= black < median.
///
/// A median at or above the target means that the image is not linear any more, for example
/// because it was stretched before. It is then left as it is rather than darkened: a darkening
/// curve would undo a stretch that someone chose on purpose. Below the target, the median after
/// the black point, x = (median - black) / (1 - black), is at most the median (because
/// black (1 - median) >= 0), so it is below the target as well and the midtone brightens.
Settings settings_for(double median, double black, double target) {
    if (median >= target) {
        return unchanged;
    }
    const double x = (median - black) / (1.0 - black);
    return Settings{.black = black, .midtone = detail::midtone_for(x, target)};
}

[[noreturn]] void background_not_above_zero(const std::string& name, double median) {
    throw ProcessError("Auto Stretch: " + name + " (median " + message_number(median) +
                       ") is at or below 0, so it cannot be brightened to the target. This "
                       "happens when more than half of the image is black or negative, for "
                       "example with wide empty borders after registration. Crop such borders "
                       "first, or use Histogram Stretch.");
}

using Statistics = std::vector<ChannelStatistics>;
using Measurement = std::shared_ptr<const Statistics>;

// Only immutable document images have an identity across calls. Keep the numbers alone.
Measurement statistics_for(const Image& input, const ExecutionContext& context) {
    auto source = context.immutable_input.lock();
    if (source && (source->width() != input.width() || source->height() != input.height() ||
                   source->channels() != input.channels())) {
        source.reset();
    }
    using Entry = std::pair<std::weak_ptr<const Image>, Measurement>;
    static std::mutex mutex;
    static std::vector<Entry> entries;
    if (source) {
        const std::lock_guard lock(mutex);
        for (const auto& [version, result] : entries) {
            if (version.lock() == source) {
                return result;
            }
        }
    }
    auto result = std::make_shared<const Statistics>(image_statistics(input, context));
    if (source) {
        const std::lock_guard lock(mutex);
        std::erase_if(entries, [&](const Entry& entry) {
            const auto version = entry.first.lock();
            return !version || version == source;
        });
        entries.emplace_back(source, result);
        if (entries.size() > 8) {
            entries.erase(entries.begin());
        }
    }
    return result;
}

class AutoStretch final : public Process {
  public:
    AutoStretch() : Process(auto_stretch_declaration()) {}

  protected:
    [[nodiscard]] bool can_run_measured(const ParameterSet&, const std::any& value) const override {
        const auto* given = std::any_cast<Measurement>(&value);
        return given && *given && !(*given)->empty();
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::vector<detail::MidtoneTransfer> transfers =
            transfers_for(input, parameters, context.part(0.0, statistics_share));
        if (transfers.empty()) {
            return input;
        }
        // Every sample is written by apply_transfers.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        detail::apply_transfers(input, transfers, output, context.part(statistics_share, 1.0));
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const std::vector<detail::MidtoneTransfer> transfers =
            transfers_for(input, parameters, context.part(0.0, statistics_share));
        if (transfers.empty()) {
            return input;
        }
        return detail::apply_transfers_on_gpu(input, transfers,
                                              context.part(statistics_share, 1.0));
    }

  private:
    /// Measures the image and returns the transfer of each channel; none for a composite below an
    /// adjustment layer whose background is at or above white, which stays as it is. Throws
    /// ProcessError for the images described in the declaration.
    static std::vector<detail::MidtoneTransfer> transfers_for(const Image& input,
                                                              const ParameterSet& parameters,
                                                              const ExecutionContext& context) {
        const double target = parameters.real("background_target");
        const double shadow_clipping = parameters.real("shadow_clipping");
        const bool linked = parameters.boolean("link_channels");
        const std::size_t channels = input.channels();

        const auto* given = std::any_cast<Measurement>(&context.measured);
        Measurement measured_channels;
        if (given && *given && (*given)->size() == channels) {
            measured_channels = *given;
            context.report_progress(1.0);
        } else {
            measured_channels = statistics_for(input, context);
            context.report_measurement(measured_channels);
        }
        // The channels a display shows; a further one, such as an alpha channel, says nothing
        // about the background.
        const std::size_t shown = display_channel_count(input);
        const std::span<const ChannelStatistics> statistics =
            std::span(*measured_channels).first(shown);

        bool any_finite = false;
        for (std::size_t c = 0; c < shown; ++c) {
            const ChannelStatistics& channel = statistics[c];
            if (channel.finite_count == 0) {
                continue;
            }
            any_finite = true;
            if (channel.median >= 1.0 && context.composite) {
                context.report_caution("Auto Stretch: the sky is at or above white, so the image "
                                       "is left as it is.");
                return {};
            }
            if (channel.median >= 1.0) {
                throw ProcessError(detail::unit_range_refusal(
                    "Auto Stretch", background_name(c, shown), channel.median));
            }
        }
        if (!any_finite) {
            throw ProcessError("Auto Stretch: the image has no pixel value that is a finite "
                               "number (all are NaN or infinite), so there is no background to "
                               "measure.");
        }

        std::vector<Settings> settings(channels, unchanged);
        if (linked) {
            // One black point and midtone for all channels, so their balance is kept. The black
            // point is the lowest of the channels' own black points: a common black point above
            // the background of the darkest channel would clip most of that channel's background
            // to black and change the colour of the background, which linking is meant to keep.
            // The midtone brings the mean of the channels' medians, the average background, to
            // the target.
            double black = 1.0;
            double median_sum = 0.0;
            std::size_t measured = 0;
            for (const ChannelStatistics& channel : statistics) {
                if (channel.finite_count == 0) {
                    continue;
                }
                black = std::min(black, black_point(channel, shadow_clipping));
                median_sum += channel.median;
                ++measured;
            }
            const double median = median_sum / static_cast<double>(measured);
            if (!(median > 0.0)) {
                background_not_above_zero(shown == 1 ? "the background"
                                                     : "the average background of the channels",
                                          median);
            }
            // black <= every channel's black point < its median when that median is above 0, and
            // black is 0 for channels with a median at or below 0; so black < the mean median.
            std::fill(settings.begin(), settings.end(), settings_for(median, black, target));
        } else {
            for (std::size_t c = 0; c < shown; ++c) {
                const ChannelStatistics& channel = statistics[c];
                if (channel.finite_count == 0) {
                    continue; // left unchanged
                }
                if (!(channel.median > 0.0)) {
                    background_not_above_zero(background_name(c, shown), channel.median);
                }
                settings[c] =
                    settings_for(channel.median, black_point(channel, shadow_clipping), target);
            }
        }

        std::vector<detail::MidtoneTransfer> transfers;
        transfers.reserve(channels);
        for (const Settings& channel : settings) {
            transfers.emplace_back(channel.black, channel.midtone, 1.0);
        }
        return transfers;
    }
};

} // namespace

std::unique_ptr<Process> make_auto_stretch() { return std::make_unique<AutoStretch>(); }

} // namespace starbench::processes
