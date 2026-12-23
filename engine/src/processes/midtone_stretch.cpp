// SPDX-License-Identifier: GPL-3.0-or-later

// midtone_stretch: black point, white point and the midtone transfer function. The function and
// its published description are in midtone_transfer.h.
//
// The targets (StretchTarget in starbench/stretch_curve.h): black_point, midtone and white_point
// stretch all channels; black_point_red to white_point_blue are the single channels' own
// stretches, which act first, each on the first, second or third channel of an image of three or
// more, and the stretch of all channels acts on their float result. That is the order of Curves
// (single channels, then every channel), so that a step gives, bit for bit, what a step with the
// single channels' points alone followed by a step with the points of all channels gives. A
// single channel whose points are the defaults (0, 0.5, 1) has no stretch of its own: the
// transfer with them would clip that channel's samples to 0..1, which the stretch of all channels
// does anyway, but nothing is computed for it. The stretch of all channels is always applied, as
// it was before the single channels had stretches of their own, so that a set without them gives
// what it always gave, clipping included.
//
// channels_apart, with green_* and blue_*, is the earlier way of giving each channel its own
// points: with it on, the points of all channels are the red channel's, green and blue have their
// own, further channels and a mono image take red's, and the single channels' own stretches are
// not used (their condition). It is computed exactly as before, so that process icons, steps of a
// history and calls that use it keep their results.

#include "gpu/tiled_kernel.h"
#include "process/parallel.h"
#include "processes/midtone_transfer.h"
#include "processes/stretch_targets.h"
#include "text/number_text.h"

#include <starbench/process.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench::processes {

namespace {

ProcessDeclaration midtone_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "midtone_stretch";
    declaration.label = "Histogram Stretch";
    declaration.summary = "Sets the black and white points on the histogram and brightens or "
                          "darkens the midtones with a smooth curve that keeps black and white in "
                          "place.";
    declaration.description =
        "Changes the brightness of every pixel in two steps. First the black point and the white "
        "point choose the range of brightness to keep: values at or below the black point become "
        "black, values at or above the white point become white, and the values between them are "
        "spread over the whole range from black to white. Then a smooth curve brightens or "
        "darkens everything between black and white. Midtone sets how far from the black point "
        "towards the white point a value must lie to become middle grey. Black stays black and "
        "white stays white.\n"
        "\n"
        "This is the classic way to make a linear image, as it comes from stacking, visible. A "
        "small midtone value brightens the faint parts strongly; a black point slightly below the "
        "sky background darkens the background without cutting into faint detail. Pixels without "
        "a value stay without a value.\n"
        "\n"
        "Every colour channel is stretched with the same settings. Red, green and blue can each "
        "have a stretch of their own as well, with their own black point, midtone and white "
        "point: these act first, each on its channel, and the stretch of all channels then acts "
        "on what they give, as the curves of the single channels come before the curve of every "
        "channel in Curves. A channel whose own points are at their defaults (0, 0.5 and 1) has "
        "no stretch of its own, and an image of fewer than three channels has none; with more, "
        "the further channels have only the stretch of all channels. Each channel by itself is "
        "the earlier way of giving the channels their own points; settings stored with it keep "
        "their meaning, and Display Stretch hands over a stretch whose channels differ with it "
        "on.\n"
        "\n"
        "With the default settings the image is not changed, except that values below black or "
        "above white are clipped.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every pixel is mapped on its own.
    declaration.pointwise = true;
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    declaration.assumes_unit_range = true;
    declaration.gpu = GpuImplementation{.tolerance = detail::midtone_transfer_gpu_tolerance};

    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "black_point",
            .label = "Black point",
            .help = "Brightness that becomes pure black. Everything at or below it is clipped to "
                    "black. Set it just below the darkest part of the sky background, not into "
                    "it, or faint detail is lost. 0 keeps all dark values.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.00001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 7},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "midtone",
            .label = "Midtone",
            .help = "The fraction of the way from the black point to the white point that becomes "
                    "middle grey. Values below 0.5 brighten the midtones, values above 0.5 darken "
                    "them, and 0.5 leaves them unchanged. A linear image "
                    "straight from stacking typically needs a value between about 0.001 and "
                    "0.05 to show faint nebulosity. Black and white do not move.",
            .kind = RealParameter{.default_value = 0.5,
                                  .minimum = 0.0001,
                                  .maximum = 0.9999,
                                  .step = 0.0001,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "",
                                  .decimals = 6},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "white_point",
            .label = "White point",
            .help = "Brightness that becomes pure white. Everything at or above it is clipped to "
                    "white. Leave it at 1 unless you want the brightest parts, such as star "
                    "cores, to saturate so that the rest of the image becomes brighter.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.001,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 7},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "channels_apart",
            .label = "Each channel by itself",
            .help = "The earlier way of giving each channel its own points. Settings stored with "
                    "it keep their meaning, and Display Stretch hands over a stretch whose "
                    "channels differ with it on. Off: Black point, Midtone and "
                    "White point are those of all channels, after the single channels' own "
                    "stretches. On: those three are the red channel's, green and blue each have "
                    "their own below, further channels take the red channel's and a mono image "
                    "uses the red channel's; the single channels' own stretches are not used.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
        },
    };
    // The points of green and blue, used only with Each channel by itself.
    for (const char* colour : {"green", "blue"}) {
        const std::string name(colour);
        for (const ParameterDeclaration& red : std::vector<ParameterDeclaration>(
                 declaration.parameters.begin(), declaration.parameters.begin() + 3)) {
            ParameterDeclaration parameter = red;
            parameter.identifier = name + "_" + red.identifier;
            parameter.label = red.label + " (" + name + ")";
            parameter.help = red.help + " This one is for the " + name +
                             " channel, with Each channel by itself.";
            parameter.advanced = true;
            parameter.used_when = ParameterCondition{.parameter = "channels_apart", .hide = true};
            declaration.parameters.push_back(std::move(parameter));
        }
    }
    // The single channels' own stretches (starbench/stretch_curve.h, StretchTarget), not used
    // with Each channel by itself.
    const std::vector<ParameterDeclaration> all(declaration.parameters.begin(),
                                                declaration.parameters.begin() + 3);
    const std::vector<std::string> what{"black point", "midtone", "white point"};
    for (std::size_t channel = 0; channel < 3; ++channel) {
        for (std::size_t i = 0; i < all.size(); ++i) {
            ParameterDeclaration parameter = detail::channel_parameter(
                all[i], channel,
                "The " + what[i] + " of the " + std::string(detail::channel_names.at(channel)) +
                    " channel's own stretch, which acts on that channel before the stretch of "
                    "all channels. With its own points at 0, 0.5 and 1, the defaults, the channel "
                    "has no stretch of its own; an image of fewer than three channels has none, "
                    "and neither does one with Each channel by itself on.",
                {});
            parameter.used_when =
                ParameterCondition{.parameter = "channels_apart", .hide = true, .when_on = false};
            declaration.parameters.push_back(std::move(parameter));
        }
    }
    return declaration;
}

/// The identifiers of black point, midtone and white point of a channel: those without a prefix
/// for red (and all channels together), green_ and blue_ for the others.
struct PointNames {
    std::string black;
    std::string midtone;
    std::string white;
};

PointNames point_names(std::size_t channel) {
    if (channel == 1 || channel == 2) {
        const std::string prefix = channel == 1 ? "green_" : "blue_";
        return {prefix + "black_point", prefix + "midtone", prefix + "white_point"};
    }
    return {"black_point", "midtone", "white_point"};
}

class MidtoneStretch final : public detail::PointwiseAdjustment {
  public:
    MidtoneStretch() : PointwiseAdjustment(midtone_stretch_declaration()) {}

  protected:
    /// The points of all channels (with Each channel by itself those of red), which every image
    /// uses.
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        return points_problem(parameters, 0);
    }

    /// The points of the single channels, where the image has the channels that use them.
    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override {
        if (parameters.boolean("channels_apart")) {
            for (std::size_t channel = 1; channel < std::min<std::size_t>(size.channels, 3);
                 ++channel) {
                if (auto problem = points_problem(parameters, channel)) {
                    return problem;
                }
            }
            return std::nullopt;
        }
        if (size.channels < 3) {
            return std::nullopt;
        }
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const std::string suffix(detail::channel_suffixes.at(channel));
            const double black = parameters.real("black_point" + suffix);
            const double white = parameters.real("white_point" + suffix);
            if (!(black < white)) {
                const std::string of =
                    " of the " + std::string(detail::channel_names.at(channel)) + " channel";
                return "The black point" + of + " (" + detail::shortest_real_text(black) +
                       ") must be below its white point (" + detail::shortest_real_text(white) +
                       ").";
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::vector<detail::MidtoneTransfer> transfers =
            transfers_for(input.channels(), parameters);
        const std::vector<std::optional<detail::MidtoneTransfer>> own =
            own_transfers(input.channels(), parameters);
        // Every sample is written by apply_transfers.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        if (own.empty()) {
            detail::apply_transfers(input, transfers, output, context);
        } else {
            apply_own_then_all(input, own, transfers, output, context);
        }
        return output;
    }

    [[nodiscard]] Image compute_on_gpu(const Image& input, const ParameterSet& parameters,
                                       const ExecutionContext& context) const override {
        const std::vector<std::optional<detail::MidtoneTransfer>> own =
            own_transfers(input.channels(), parameters);
        if (own.empty()) {
            return detail::apply_transfers_on_gpu(
                input, transfers_for(input.channels(), parameters), context);
        }
        // The single channels on the processor, so that the device gets the float samples the
        // stretch of all channels gets on the processor, and its tolerance holds for the step:
        // through the device both would differ by the first one's error times the slope of the
        // second.
        Image own_stretched = Image::uninitialized(input.width(), input.height(), input.channels());
        own_stretched.metadata() = input.metadata();
        // The two passes report on their own parts of the progress, so that it never goes back.
        apply_own_then_all(input, own, {}, own_stretched, context.part(0.0, 0.5));
        return detail::apply_transfers_on_gpu(
            own_stretched, transfers_for(input.channels(), parameters), context.part(0.5, 1.0));
    }

  private:
    /// What is wrong with the points that point_names gives for the channel.
    static std::optional<std::string> points_problem(const ParameterSet& parameters,
                                                     std::size_t channel) {
        const PointNames names = point_names(channel);
        const double black = parameters.real(names.black);
        const double white = parameters.real(names.white);
        if (black < white) {
            return std::nullopt;
        }
        const std::string of = channel == 1                           ? " of green"
                               : channel == 2                         ? " of blue"
                               : parameters.boolean("channels_apart") ? " of red"
                                                                      : "";
        return "The black point" + of + " (" + detail::shortest_real_text(black) +
               ") must be below the white point" + of + " (" + detail::shortest_real_text(white) +
               ").";
    }

    [[nodiscard]] std::optional<detail::TileOperation>
    operation(std::size_t channels, const ParameterSet& parameters) const override {
        // The channel-specific prepass must still round on the CPU.
        if (!own_transfers(channels, parameters).empty()) {
            return std::nullopt;
        }
        return detail::midtone_operation(transfers_for(channels, parameters));
    }

    /// Every channel is stretched with the same settings, or with Each channel by itself the
    /// first three each with their own.
    static std::vector<detail::MidtoneTransfer> transfers_for(std::size_t channels,
                                                              const ParameterSet& parameters) {
        const bool apart = parameters.boolean("channels_apart");
        std::vector<detail::MidtoneTransfer> transfers;
        transfers.reserve(channels);
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const PointNames names = point_names(apart ? channel : 0);
            transfers.emplace_back(parameters.real(names.black), parameters.real(names.midtone),
                                   parameters.real(names.white));
        }
        return transfers;
    }

    /// The single channels' own stretches, one per channel of the image (nothing for a channel
    /// without one), or none at all: on an image of fewer than three channels, with Each channel
    /// by itself, and where every one of them has its defaults.
    static std::vector<std::optional<detail::MidtoneTransfer>>
    own_transfers(std::size_t channels, const ParameterSet& parameters) {
        if (channels < 3 || parameters.boolean("channels_apart")) {
            return {};
        }
        std::vector<std::optional<detail::MidtoneTransfer>> own(channels);
        bool any = false;
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const std::string suffix(detail::channel_suffixes.at(channel));
            const double black = parameters.real("black_point" + suffix);
            const double midtone = parameters.real("midtone" + suffix);
            const double white = parameters.real("white_point" + suffix);
            if (black != 0.0 || midtone != 0.5 || white != 1.0) {
                own[channel].emplace(black, midtone, white);
                any = true;
            }
        }
        return any ? own : std::vector<std::optional<detail::MidtoneTransfer>>{};
    }

    /// Writes all[c](own[c](sample)) for every sample of channel c of input into the same place
    /// of output: the channel's own transfer (if it has one) rounded to float, then the transfer
    /// of all channels; without transfers of all channels (empty) the own ones alone.
    static void apply_own_then_all(const Image& input,
                                   std::span<const std::optional<detail::MidtoneTransfer>> own,
                                   std::span<const detail::MidtoneTransfer> all, Image& output,
                                   const ExecutionContext& context) {
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane_size = input.plane_size();
        detail::parallel_for(
            source.size(), detail::transfer_block_size, context,
            [&](std::size_t begin, std::size_t end) {
                // A block may span the end of one plane and the start of the next.
                while (begin < end) {
                    const std::size_t channel = begin / plane_size;
                    const std::size_t stop = std::min(end, (channel + 1) * plane_size);
                    const std::optional<detail::MidtoneTransfer>& first = own[channel];
                    const detail::MidtoneTransfer* then = all.empty() ? nullptr : &all[channel];
                    for (std::size_t i = begin; i < stop; ++i) {
                        const float sample = first ? (*first)(source[i]) : source[i];
                        target[i] = then != nullptr ? (*then)(sample) : sample;
                    }
                    begin = stop;
                }
            });
    }
};

} // namespace

std::unique_ptr<Process> make_midtone_stretch() { return std::make_unique<MidtoneStretch>(); }

} // namespace starbench::processes
