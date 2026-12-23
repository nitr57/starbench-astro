// SPDX-License-Identifier: GPL-3.0-or-later

// generalised_hyperbolic_stretch: the stretch of D. Payne and M. Cranfield, which adds the most
// contrast at a chosen brightness, with the base functions of their documentation and a linear
// black point stretch. The curves and their published description are in hyperbolic_curve.h and
// hyperbolic_mapping.h.
//
// The targets (StretchTarget in starbench/stretch_curve.h): curve, stretch_factor,
// local_intensity, symmetry_point, shadow_protection, highlight_protection and black_point
// stretch all channels; the same parameters ending in _red, _green and _blue are the single
// channels' own stretches, each acting on the first, second or third channel of an image of three
// or more. They act first, and the stretch of all channels acts on their float result, as the
// curves of the single channels come before the curve of every channel in Curves; a step thus
// gives, bit for bit, what a step with the single channels' stretches alone followed by a step
// with the stretch of all channels gives. Keep colour belongs to the stretch of all channels: it
// applies that curve to the mean of each pixel's channels, while the single channels' stretches
// act on their own channel either way. Inverse applies to the whole step: the inverse of the
// stretch of all channels first, then the inverses of the single channels, the reverse order,
// so that the same settings with Inverse undo a step. A stretch whose curve is the identity (a
// stretch factor of 0, the default) is not computed at all; the stretch of all channels with it
// is a copy as before, so that a set without stretches of the single channels gives what it
// always gave.

#include "process/float_result.h"
#include "process/parallel.h"
#include "processes/hyperbolic_mapping.h"
#include "processes/stretch_targets.h"
#include "text/number_text.h"

#include <starbench/process.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::processes {

namespace {

namespace options = detail::hyperbolic_curve_options;

ProcessDeclaration generalised_hyperbolic_stretch_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "generalised_hyperbolic_stretch";
    declaration.label = "Generalised Hyperbolic Stretch";
    declaration.summary = "Brightens the image with a curve that adds the most contrast at a "
                          "chosen brightness and can protect shadows and stars: generalised "
                          "hyperbolic, midtone transfer, arcsinh or power law, or a black point "
                          "alone.";
    declaration.description =
        "Stretches the image with a curve whose slope, and with it the gain in contrast, is "
        "greatest at the symmetry point and falls off to both sides. Set the symmetry point to "
        "the brightness of what should gain contrast: for a linear image usually just above the "
        "peak of the sky background, so that the faint signal above it is spread out. Then raise "
        "the stretch factor until the image is bright enough. Black stays black and white stays "
        "white.\n"
        "\n"
        "The curve decides how the gain falls off away from the symmetry point. Generalised "
        "hyperbolic: the family of the authors, where the local intensity sets how narrowly the "
        "gain is concentrated, high values in a narrow range, 0 gently, negative values broadly, "
        "close to a logarithm. Midtone transfer: the curve of the Histogram Stretch mirrored at "
        "the symmetry point; with the symmetry point at 0 the brightness 1 / (2 (D + 1)) becomes "
        "middle grey. Arcsinh: the inverse hyperbolic sine, which rises like a logarithm away "
        "from the symmetry point and keeps the most contrast in bright parts. Power law: 1 - (1 - "
        "t)^(1 + D), close to the exponential curve but reaching its end exactly at black and "
        "white. Linear: no curve, only a black point; what lies at or below it becomes black and "
        "the rest is spread evenly up to white.\n"
        "\n"
        "Below the shadow protection and above the highlight protection the curve becomes a "
        "straight line, which keeps the shadows from being darkened too far and the stars from "
        "growing and turning white. Several gentle stretches one after the other give more "
        "control than one strong one. The inverse undoes a stretch with the same settings.\n"
        "\n"
        "Every colour channel is normally stretched alike. With \"Keep colour\" the curve is "
        "applied to the brightness of each pixel, the mean of its channels, and all channels of "
        "the pixel are multiplied by the same factor, so that the colour stays; a pixel whose "
        "brightest channel would rise above white is darkened until it is white, which again "
        "keeps the colour.\n"
        "\n"
        "Red, green and blue can each have a stretch of their own as well, with their own curve, "
        "stretch factor and points: these act first, each on its channel, and the stretch of all "
        "channels then acts on what they give, as the curves of the single channels come before "
        "the curve of every channel in Curves. Keep colour belongs to the stretch of all "
        "channels; the single channels' stretches act on their own channel either way. A channel "
        "whose own stretch factor is 0, with a curve other than Linear, has no stretch of its "
        "own, and an image of fewer than three channels has none; with more, the further "
        "channels have only the stretch of all channels. The inverse applies to the whole step, "
        "in the reverse order: the inverse of the stretch of all channels first, then those of "
        "the single channels.\n"
        "\n"
        "The method and its curves are those of the generalised hyperbolic stretch of D. Payne "
        "and M. Cranfield (2021 to 2023). With the stretch factor at 0 a curve does not change "
        "the image. Pixels without a value stay without a value.";
    declaration.credits = {Credit{.kind = CreditKind::method,
                                  .work = "Generalized Hyperbolic Stretch",
                                  .program = {},
                                  .author = "D. Payne and M. Cranfield",
                                  .licence = "GPL-3.0",
                                  .address = "https://github.com/mikec1485/GHS-Module"}};
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): pointwise, exact at stride 1 only.
    declaration.reduced_preview = ReducedPreview::exact;
    // Every pixel is mapped on its own, in both colour modes.
    declaration.pointwise = true;
    declaration.keeps_linearity = false;
    declaration.stretches = true;
    declaration.assumes_unit_range = true;

    // The points: seven decimals, for the peak of the sky background of a linear image, which
    // may lie near 0.001; a step of 0.00001 moves such a point by a hundredth of its value.
    const auto point = [](double default_value, double maximum) {
        return RealParameter{.default_value = default_value,
                             .minimum = 0.0,
                             .maximum = maximum,
                             .step = 0.00001,
                             .scale = ControlScale::linear,
                             .unit = "",
                             .decimals = 7};
    };
    const auto curves = [](std::initializer_list<std::string_view> identifiers) {
        ParameterCondition condition{.parameter = "curve", .options = {}};
        for (const std::string_view identifier : identifiers) {
            condition.options.emplace_back(identifier);
        }
        return condition;
    };
    const ParameterCondition with_a_curve =
        curves({options::generalised_hyperbolic, options::midtone_transfer, options::arcsinh,
                options::power_law});
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "curve",
            .label = "Curve",
            .help = "The kind of curve. The local intensity belongs to the generalised hyperbolic "
                    "curve; Linear uses only the black point.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            ChoiceOption{.identifier = std::string(options::generalised_hyperbolic),
                                         .label = "Generalised hyperbolic",
                                         .help = "The curve of D. Payne and M. Cranfield, shaped "
                                                 "by the local intensity."},
                            ChoiceOption{.identifier = std::string(options::midtone_transfer),
                                         .label = "Midtone transfer",
                                         .help = "The curve of the Histogram Stretch, mirrored "
                                                 "at the symmetry point."},
                            ChoiceOption{.identifier = std::string(options::arcsinh),
                                         .label = "Arcsinh",
                                         .help = "Rises like a logarithm away from the symmetry "
                                                 "point and keeps contrast in bright parts."},
                            ChoiceOption{.identifier = std::string(options::power_law),
                                         .label = "Power law",
                                         .help = "1 - (1 - t)^(1 + D): close to the exponential "
                                                 "curve, ending exactly at black and white."},
                            ChoiceOption{.identifier = std::string(options::linear),
                                         .label = "Linear",
                                         .help = "A black point alone: what lies at or below it "
                                                 "becomes black, the rest is spread evenly up to "
                                                 "white."},
                        },
                    .default_value = std::string(options::generalised_hyperbolic)},
            .advanced = false,
            .group = "Stretch",
        },
        ParameterDeclaration{
            .identifier = "stretch_factor",
            .label = "Stretch factor",
            .help = "How strongly the image is stretched, as ln(D + 1); 0 leaves it unchanged. A "
                    "linear image needs about 5 to 12 in one step. Not used by the linear curve.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 20.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
            .used_when = with_a_curve,
            .group = "Stretch",
        },
        ParameterDeclaration{
            .identifier = "local_intensity",
            .label = "Local intensity",
            .help = "How narrowly the contrast gathers at the symmetry point: high values "
                    "narrowly, 0 gently, negative values broadly, -1 as a logarithm. Generalised "
                    "hyperbolic curve only.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = -5.0,
                                  .maximum = 15.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
            .used_when = curves({options::generalised_hyperbolic}),
            .group = "Stretch",
        },
        ParameterDeclaration{
            .identifier = "symmetry_point",
            .label = "Symmetry point",
            .help = "Brightness that gains the most contrast; for a linear image just above the "
                    "peak of the sky background. Not used by the linear curve.",
            .kind = point(0.0, 1.0),
            .advanced = false,
            .used_when = with_a_curve,
            .group = "Points",
        },
        ParameterDeclaration{
            .identifier = "shadow_protection",
            .label = "Shadow protection",
            .help = "Below it the curve is a straight line, so that the darkest parts are not "
                    "pressed into black. At most the symmetry point. Not used by the linear "
                    "curve.",
            .kind = point(0.0, 1.0),
            .advanced = false,
            .used_when = with_a_curve,
            .group = "Points",
        },
        ParameterDeclaration{
            .identifier = "highlight_protection",
            .label = "Highlight protection",
            .help = "Above it the curve is a straight line, so that stars keep their size. At "
                    "least the symmetry point; 1 protects nothing. Not used by the linear curve.",
            .kind = point(1.0, 1.0),
            .advanced = false,
            .used_when = with_a_curve,
            .group = "Points",
        },
        ParameterDeclaration{
            .identifier = "black_point",
            .label = "Black point",
            .help = "Linear curve only: what lies at or below it becomes black, the rest is "
                    "spread evenly up to white. Set it just below the foot of the peak of the sky "
                    "background.",
            .kind = point(0.0, 0.9999999),
            .advanced = false,
            .used_when = curves({options::linear}),
            .group = "Points",
        },
        ParameterDeclaration{
            .identifier = "keep_colour",
            .label = "Keep colour",
            .help = "On: all channels of a pixel are multiplied by one factor, from their mean, "
                    "so that colours stay. Off: each channel is stretched on its own, which pales "
                    "bright colours. For the stretch of all channels; the single channels' own "
                    "stretches act on their channel either way.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
            .group = "Colour and inverse",
        },
        ParameterDeclaration{
            .identifier = "inverse",
            .label = "Inverse",
            .help = "Applies the inverse of the whole step, which undoes a stretch with the "
                    "same settings: the inverse of the stretch of all channels first, then those "
                    "of the single channels. Samples clipped to black, or darkened at white with "
                    "Keep colour, do not come back exactly.",
            .kind = BooleanParameter{.default_value = false},
            .advanced = true,
            .group = "Colour and inverse",
        },
    };
    // Each parameter of a target is followed by the same parameter of the red, green and blue
    // channel's own stretch, so that the parameters of a group stay together.
    const std::vector<std::string> targeted{
        "curve",          "stretch_factor",    "local_intensity",
        "symmetry_point", "shadow_protection", "highlight_protection",
        "black_point"};
    const std::vector<std::string> what{
        "curve",          "stretch factor",    "local intensity",
        "symmetry point", "shadow protection", "highlight protection",
        "black point"};
    std::vector<ParameterDeclaration> parameters;
    for (ParameterDeclaration& parameter : declaration.parameters) {
        const auto found = std::find(targeted.begin(), targeted.end(), parameter.identifier);
        parameters.push_back(parameter);
        if (found == targeted.end()) {
            continue;
        }
        const std::string& name = what[static_cast<std::size_t>(found - targeted.begin())];
        for (std::size_t channel = 0; channel < 3; ++channel) {
            parameters.push_back(detail::channel_parameter(
                parameter, channel,
                "The " + name + " of the " + std::string(detail::channel_names.at(channel)) +
                    " channel's own stretch, which acts on that channel before the stretch of "
                    "all channels (after it with Inverse). Unless its curve is Linear, a "
                    "stretch factor of 0, the default, leaves the channel without a stretch of "
                    "its own; an image of fewer than three channels has none.",
                targeted));
        }
    }
    declaration.parameters = std::move(parameters);
    // With the histogram above them the rows do not all fit a screen of 768 pixels; the points
    // have handles on the histogram, and a click on it sets the symmetry point.
    declaration.folded_groups = {"Points"};
    return declaration;
}

/// Samples (per channel) or pixels (colour mode) per block of the parallel loop: large enough
/// that handing out blocks costs nothing measurable, small enough for frequent progress reports
/// and a quick reaction to cancellation.
constexpr std::size_t block_size = std::size_t{1} << 15U;

using Mapping = detail::HyperbolicMapping;

class GeneralisedHyperbolicStretch final : public Process {
  public:
    GeneralisedHyperbolicStretch() : Process(generalised_hyperbolic_stretch_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (auto problem = check_points(parameters, "", "")) {
            return problem;
        }
        for (std::size_t channel = 0; channel < 3; ++channel) {
            if (auto problem = check_points(
                    parameters, std::string(detail::channel_suffixes.at(channel)),
                    " of the " + std::string(detail::channel_names.at(channel)) + " channel")) {
                return problem;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const Mapping mapping(parameters);
        const std::vector<std::optional<Mapping>> own = own_mappings(input, parameters);
        // Every sample is written by one of the loops below.
        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        if (!own.empty()) {
            const bool keep_colour = parameters.boolean("keep_colour");
            // Two passes report on the two halves of the progress, so that it never goes back.
            const ExecutionContext first = context.part(0.0, 0.5);
            const ExecutionContext second = context.part(0.5, 1.0);
            if (parameters.boolean("inverse")) {
                // The inverse of the stretch of all channels first, then the single channels'.
                if (mapping.identity()) {
                    stretch_own(input, output, own, context);
                } else {
                    stretch_all(input, output, mapping, keep_colour, first);
                    stretch_own(output, output, own, second);
                }
            } else if (mapping.identity()) {
                stretch_own(input, output, own, context);
            } else {
                stretch_own(input, output, own, first);
                stretch_all(output, output, mapping, keep_colour, second);
            }
        } else if (mapping.identity()) {
            // A copy, bit for bit (the way through double would quieten signalling NaNs, and the
            // colour mode would darken pixels brighter than white), in blocks like the others.
            const auto source = input.samples();
            const auto target = output.samples();
            detail::parallel_for(source.size(), block_size, context,
                                 [&](std::size_t begin, std::size_t end) {
                                     std::copy(source.begin() + static_cast<std::ptrdiff_t>(begin),
                                               source.begin() + static_cast<std::ptrdiff_t>(end),
                                               target.begin() + static_cast<std::ptrdiff_t>(begin));
                                 });
        } else if (!parameters.boolean("keep_colour") || input.channels() == 1) {
            stretch_channels(input, output, mapping, context);
        } else {
            stretch_keeping_colour(input, output, mapping, context);
        }
        return output;
    }

  private:
    /// Checks the points of a target (suffix: "" for all channels, "_red" and so on for the
    /// single channels; of names it in the message).
    static std::optional<std::string>
    check_points(const ParameterSet& parameters, const std::string& suffix, const std::string& of) {
        if (parameters.choice("curve" + suffix) == options::linear) {
            // The linear curve has no symmetry point and no protections.
            return std::nullopt;
        }
        const double low = parameters.real("shadow_protection" + suffix);
        const double symmetry = parameters.real("symmetry_point" + suffix);
        const double high = parameters.real("highlight_protection" + suffix);
        if (low > symmetry) {
            return "The shadow protection" + of + " (" + detail::shortest_real_text(low) +
                   ") must not be above the symmetry point" + of + " (" +
                   detail::shortest_real_text(symmetry) + ").";
        }
        if (high < symmetry) {
            return "The highlight protection" + of + " (" + detail::shortest_real_text(high) +
                   ") must not be below the symmetry point" + of + " (" +
                   detail::shortest_real_text(symmetry) + ").";
        }
        return std::nullopt;
    }

    /// The single channels' own stretches, one per channel of the image (nothing for a channel
    /// without one), or none at all: on an image of fewer than three channels and where every
    /// one of them is the identity.
    static std::vector<std::optional<Mapping>> own_mappings(const Image& input,
                                                            const ParameterSet& parameters) {
        if (input.channels() < 3) {
            return {};
        }
        std::vector<std::optional<Mapping>> own(input.channels());
        bool any = false;
        for (std::size_t channel = 0; channel < 3; ++channel) {
            Mapping mapping(parameters, detail::channel_suffixes.at(channel));
            if (!mapping.identity()) {
                own[channel].emplace(mapping);
                any = true;
            }
        }
        return any ? own : std::vector<std::optional<Mapping>>{};
    }

    /// The stretch of all channels from input into output (which may be the same image).
    static void stretch_all(const Image& input, Image& output, const Mapping& mapping,
                            bool keep_colour, const ExecutionContext& context) {
        if (!keep_colour || input.channels() == 1) {
            stretch_channels(input, output, mapping, context);
        } else {
            stretch_keeping_colour(input, output, mapping, context);
        }
    }

    /// The single channels' own stretches from input into output (which may be the same image):
    /// each channel through its own curve, as stretch_channels does, or copied where it has none.
    static void stretch_own(const Image& input, Image& output,
                            const std::vector<std::optional<Mapping>>& own,
                            const ExecutionContext& context) {
        const auto source = input.samples();
        const auto target = output.samples();
        const std::size_t plane_size = input.plane_size();
        detail::parallel_for(
            source.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                // A block may span the end of one plane and the start of the next.
                while (begin < end) {
                    const std::size_t channel = begin / plane_size;
                    const std::size_t stop = std::min(end, (channel + 1) * plane_size);
                    if (const std::optional<Mapping>& mapping = own[channel]) {
                        for (std::size_t i = begin; i < stop; ++i) {
                            target[i] =
                                detail::float_result((*mapping)(static_cast<double>(source[i])));
                        }
                    } else if (source.data() != target.data()) {
                        std::copy(source.begin() + static_cast<std::ptrdiff_t>(begin),
                                  source.begin() + static_cast<std::ptrdiff_t>(stop),
                                  target.begin() + static_cast<std::ptrdiff_t>(begin));
                    }
                    begin = stop;
                }
            });
    }

    /// The curve on every sample on its own. Beyond 0..1 the straight pieces of the curve
    /// continue (the linear curve clips below its black point to 0); NaN stays NaN and
    /// infinities stay infinite, but for minus infinity through the linear curve, which gives 0.
    /// Where the slope of a piece is 0 in double precision, as above 1 with a strong stretch and
    /// no highlight protection, every sample beyond it, infinite ones too, gets the value at its
    /// end (HyperbolicCurve: 1 above 1).
    static void stretch_channels(const Image& input, Image& output, const Mapping& mapping,
                                 const ExecutionContext& context) {
        const auto source = input.samples();
        const auto target = output.samples();
        detail::parallel_for(
            source.size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                for (std::size_t i = begin; i < end; ++i) {
                    target[i] = detail::float_result(mapping(static_cast<double>(source[i])));
                }
            });
    }

    /// The curve on the mean I of the channels of each pixel, every channel multiplied by
    /// f(I) / I, and the pixel divided by its brightest channel where that is above 1 (as the
    /// colour mode of arcsinh_stretch does). Channels without a value stay NaN and are left out
    /// of the mean and the maximum. A pixel whose mean is not above 0 or not finite has no
    /// factor; its channels are stretched on their own.
    static void stretch_keeping_colour(const Image& input, Image& output, const Mapping& mapping,
                                       const ExecutionContext& context) {
        const std::size_t channels = input.channels();
        std::vector<std::span<const float>> sources;
        std::vector<std::span<float>> targets;
        for (std::size_t c = 0; c < channels; ++c) {
            sources.push_back(input.plane(c));
            targets.push_back(output.plane(c));
        }
        detail::parallel_for(
            input.plane_size(), block_size, context, [&](std::size_t begin, std::size_t end) {
                std::vector<double> x(channels);
                for (std::size_t i = begin; i < end; ++i) {
                    double sum = 0.0;
                    std::size_t count = 0;
                    for (std::size_t c = 0; c < channels; ++c) {
                        x[c] = static_cast<double>(sources[c][i]);
                        if (!std::isnan(x[c])) {
                            sum += x[c];
                            ++count;
                        }
                    }
                    const double intensity = count == 0 ? 0.0 : sum / static_cast<double>(count);
                    if (!(intensity > 0.0) || !std::isfinite(intensity)) {
                        for (std::size_t c = 0; c < channels; ++c) {
                            targets[c][i] = detail::float_result(mapping(x[c]));
                        }
                        continue;
                    }
                    const double factor = mapping(intensity) / intensity;
                    double largest = 0.0;
                    for (std::size_t c = 0; c < channels; ++c) {
                        x[c] *= factor;
                        // NaN fails the comparison.
                        largest = x[c] > largest ? x[c] : largest;
                    }
                    const double divisor = largest > 1.0 ? largest : 1.0;
                    for (std::size_t c = 0; c < channels; ++c) {
                        targets[c][i] = detail::float_result(x[c] / divisor);
                    }
                }
            });
    }
};

} // namespace

std::unique_ptr<Process> make_generalised_hyperbolic_stretch() {
    return std::make_unique<GeneralisedHyperbolicStretch>();
}

} // namespace starbench::processes
