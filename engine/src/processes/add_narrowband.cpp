// SPDX-License-Identifier: GPL-3.0-or-later

// add_narrowband: colours a one-channel image by a hue and a strength and puts it into a colour
// image (starbench/narrowband_colour.h).
//
// The colour. The source's weights in red, green and blue are those of its colour in Combine
// Channels (channel_colour_weights, starbench/channels.h): strength x the colour of the hexcone of
// A. R. Smith ("Color gamut transform pairs", SIGGRAPH 1978) at the value 1, with the hue in
// degrees (0 red, 60 yellow, 120 green, 180 cyan, 240 blue, 300 magenta) and a saturation from 0
// (white) to 1 (the pure colour). A colour is a way to state weights, so that adding a source in a
// colour to an image of zeros gives what Combine Channels gives with that colour.
//
// The background. A source's sky level, added in a colour, would tint the whole image. With
// "measured" (the default) the level b is the clipped median of the source as neutral_background
// measures a background (E. Bertin and S. Arnouts, "SExtractor: Software for source extraction",
// A&AS 117, 1996, 393: the median and 1.4826 MAD of the samples up to 1, then repeatedly of those
// within 3 of those widths of the median, until the set or the level settles), and s - b is
// added: the background of the source then adds nothing on average, its noise stays. With "none"
// the source is taken as it is, for a source whose sky is at 0 (after a gradient removal that
// leaves it there; continuum_subtraction keeps the sky level of the narrowband image).
//
// The blend (setting "blend"), per channel k with the weight w_k other than 0 and
// v = w_k (s - b), in double precision, rounded once to float:
//
// - add: x_k + v. The honest arithmetic for linear images, in which light adds: the default. The
//   result may exceed 1 where the image is bright; the stretch that follows takes it.
// - screen: x_k + c (1 - x_k) with c = v limited to 0..1, the screen of two exposures, which for a
//   colour image within 0..1 stays within 0..1: for stretched images.
// - lighten: max(x_k, v), the source only where it is brighter than the channel, for a broadband
//   channel that already holds the line's light, which adding would count twice.
//
// A channel with the weight 0 is copied bit for bit, and so is every channel where v is 0 or
// below with screen, and where it is not above x_k with lighten. A NaN in the source makes the
// channels it reaches NaN; a NaN in the image stays; other special values follow IEEE 754 through
// the formulas (lighten and screen give NaN for a NaN in either). Every pixel is computed from its
// own samples in blocks of a fixed size, so the result does not depend on the number of threads.
//
// Sources. The hexcone is Smith's, the background estimate the one Starbench uses in
// neutral_background. Adding a line less its median, times a factor, to red is the same as in the
// forum post that docs/processes/add_narrowband.md cites. Screening a narrowband image coloured by
// a hue into a colour image is the same as in Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
// https://github.com/setiastro/setiastrosuitepro, narrowbandintegration.py). Lighten is the blend
// mode of that name. The clipped median as the background and its use in all three blends are
// Starbench's own. Read for comparison: Siril's RGB composition (free-astro team, GPL-3.0-or-later,
// https://gitlab.com/free-astro/siril, src/gui-gtk4/compositing.c), which sums each layer's value
// times its colour and clips at 1, without subtracting a background. No code of either program is
// used.
//
// The process runs on the CPU, which does this work as fast as the memory is. It reads another
// image, so it cannot be an adjustment layer.

#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"
#include "text/number_text.h"

#include <starbench/channels.h>
#include <starbench/narrowband_colour.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

/// A number for a message: six significant digits are enough to recognise a value.
std::string message_number(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

namespace options {
constexpr const char* add = "add";
constexpr const char* screen = "screen";
constexpr const char* lighten = "lighten";
constexpr const char* measured = "measured";
constexpr const char* none = "none";
} // namespace options

/// The clipping of the background, as in neutral_background: 3 widths, at most 10 rounds, until
/// the level moves by at most a thousandth of the width; samples above 1 are left out.
constexpr double clipping_widths = 3.0;
constexpr int max_rounds = 10;
constexpr double settled_fraction = 0.001;
constexpr double ceiling = 1.0;

/// Pixels per block of the parallel loop. The split depends only on the image size.
constexpr std::size_t pixels_per_block = std::size_t{1} << 15U;

/// The share of the progress taken by the measurement of the background.
constexpr double measure_share = 0.5;

ProcessDeclaration add_narrowband_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(add_narrowband_identifier);
    declaration.label = "Add Narrowband";
    declaration.summary = "Colours a one-channel image, such as H-alpha or O III, by a hue and a "
                          "strength and adds it to the colour image.";
    declaration.description =
        "Puts a narrowband image into a colour image in one step: H-alpha in red into the red of "
        "an RGB image, O III in turquoise into its green and blue. Apply it to the colour image "
        "and choose the one-channel image as Source, an open image by its name in the program, a "
        "file on the command line; it must have the colour image's width and height and be "
        "registered onto it, since nothing is resampled. The step is one entry of the colour "
        "image's history, undone like any other. The source is read once, when the process is "
        "applied; a process icon keeps its name and reads whatever image is open under it. "
        "Because it reads another image, the process cannot be an adjustment layer.\n"
        "\n"
        "Hue and Strength give the colour, as in Combine Channels: 0 is red, 60 yellow, 120 "
        "green, 180 cyan, 240 blue, 300 magenta; the source goes into each channel with the "
        "strength times that channel's share of the colour (red: 1, 0, 0; cyan: 0, 1, 1; the hue "
        "30, orange: 1, 0.5, 0). A strength of 1 adds the source as it is to the strongest "
        "channel of its colour; more brightens it, which a faint line often needs. Saturation, "
        "under Fine tuning, mixes the colour towards white.\n"
        "\n"
        "The source's sky would tint the whole image, so its background level is measured (a "
        "median of the sky, with stars and nebula left out) and taken off before it is added; "
        "its noise stays. Choose None only for a source whose sky is at 0 already, for example "
        "after Gradient Removal with Keep background level off. A line from Continuum Subtraction "
        "keeps the sky level of its narrowband image, so leave Measured for it.\n"
        "\n"
        "Add, the default, is for linear images: light adds, so the line's light adds to the "
        "channels, and the image is stretched afterwards. Bright parts may go above 1, which the "
        "stretch takes. Screen is for stretched images: the image and the coloured source are "
        "combined like two exposures on one frame, and a result never goes above white. Lighten "
        "takes the coloured source only where it is brighter than the channel, so that a broadband "
        "channel that already holds the line's light does not count it twice; it suits both.\n"
        "\n"
        "Without a source the image stays as it is. A channel to which the colour gives nothing "
        "stays as it is. A pixel without a value "
        "(NaN) in the source has none in the channels the colour reaches. A one-channel image has "
        "no colour to add to: combine channels for a new colour image instead.";
    declaration.keeps_size = true;
    // A preview on a reduced copy (ReducedPreview): it reads other images.
    declaration.reduced_preview = ReducedPreview::full;
    // Adding light keeps a linear image linear; screen is for stretched images, which stay so.
    declaration.keeps_linearity = true;
    // The background level is measured on the source, and the source has the image's size.
    declaration.pointwise = false;
    declaration.uses_images = true;
    // The result depends on the source throughout: nothing to settle it into.
    declaration.settles_images = false;

    const std::string fine = "Fine tuning";
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = std::string(add_narrowband_source_parameter),
            .label = "Source",
            .help = "The one-channel image to add, such as the H-alpha or O III stack, chosen by "
                    "name among the open images in the program, or as a file path on the command "
                    "line. It must have the colour image's width and height.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 1024,
                                  .examples = {"M42_Ha"},
                                  .names_image = true},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "hue",
            .label = "Hue",
            .help = "The colour of the source on the colour wheel, in degrees: 0 red (H-alpha, S "
                    "II), 60 yellow, 120 green, 180 cyan, 210 turquoise blue (O III), 240 blue, "
                    "300 magenta. 0 by default.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 360.0,
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "°",
                                  .decimals = 1},
        },
        ParameterDeclaration{
            .identifier = "strength",
            .label = "Strength",
            .help = "How strongly the source goes in, from 0 to 4: the weight of the strongest "
                    "channel of its colour. 1, the default, adds it as it is; 2 twice as bright.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = channel_colour_strength_maximum,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
        },
        ParameterDeclaration{
            .identifier = "blend",
            .label = "Blend",
            .help = "How the coloured source combines with the image: Add for linear images (the "
                    "default), Screen for stretched images, Lighten only where it is brighter.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            {.identifier = options::add,
                             .label = "Add (linear)",
                             .help = "Each channel plus the coloured source: light adds, so "
                                     "this is the arithmetic of linear images. Stretch after."},
                            {.identifier = options::screen,
                             .label = "Screen (stretched)",
                             .help = "As two exposures on one frame: brightens, never beyond "
                                     "white. For stretched images within 0 to 1."},
                            {.identifier = options::lighten,
                             .label = "Lighten",
                             .help = "Each channel becomes the coloured source where that is "
                                     "brighter and stays elsewhere: a channel that already holds "
                                     "the line's light does not count it twice."},
                        },
                    .default_value = options::add,
                },
        },
        ParameterDeclaration{
            .identifier = "background",
            .label = "Source background",
            .help = "Measured (the default): the source's sky level is measured and taken off, so "
                    "that it does not tint the image. None: the source is used as it is, for one "
                    "whose sky is at 0 already.",
            .kind =
                ChoiceParameter{
                    .options =
                        {
                            {.identifier = options::measured,
                             .label = "Measured",
                             .help = "The median of the source's sky, stars and nebula left "
                                     "out, is taken off before it is added."},
                            {.identifier = options::none,
                             .label = "None",
                             .help = "The source is added as it is: its background must be 0 "
                                     "already."},
                        },
                    .default_value = options::measured,
                },
            .advanced = true,
            .group = fine,
        },
        ParameterDeclaration{
            .identifier = std::string(add_narrowband_saturation_parameter),
            .label = "Saturation",
            .help = "The purity of the colour, from 0 to 1: at 1, the default, the pure colour of "
                    "the hue; lower values mix it towards white, so that the source goes into the "
                    "other channels too; at 0 it goes into all three alike.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = true,
            .group = fine,
        },
    };
    return declaration;
}

/// The clipped median of the source (see the top of this file); nothing without a finite sample
/// up to the ceiling.
std::optional<double> background_level(std::span<const float> samples,
                                       const ExecutionContext& context) {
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
            break;
        }
        count = statistics.count;
        const double width = clipping_widths * noise;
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

ChannelColour colour_of(const ParameterSet& parameters) {
    return ChannelColour{.hue = parameters.real("hue"),
                         .strength = parameters.real("strength"),
                         .saturation = parameters.real(add_narrowband_saturation_parameter)};
}

class AddNarrowband final : public Process {
  public:
    AddNarrowband() : Process(add_narrowband_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& /*parameters*/,
                                                        const ImageSize& size) const override {
        if (size.channels != colour_channel_count) {
            return "Add Narrowband adds to a colour image of three channels, and this image has " +
                   std::to_string(size.channels) +
                   (size.channels == 1 ? " channel. Combine Channels makes a colour image from "
                                         "one-channel images."
                                       : " channels.");
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::string>
    check_read_image(const ParameterSet& /*parameters*/, const NamedImageSize& image,
                     const ImageSize& /*size*/) const override {
        if (image.size.channels != 1) {
            return "Add Narrowband: the source " + image.name + " has " +
                   std::to_string(image.size.channels) + " channels; it needs one.";
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        const std::string& name = parameters.text(add_narrowband_source_parameter);
        if (name.empty()) {
            return {};
        }
        return {name};
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        return parameters.text(add_narrowband_source_parameter) + ", hue " +
               detail::shortest_real_text(parameters.real("hue")) + ", strength " +
               detail::shortest_real_text(parameters.real("strength"));
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const std::string& name = parameters.text(add_narrowband_source_parameter);
        if (name.empty()) {
            context.report_caution("Add Narrowband left the image as it is: no source is chosen.");
            Image output = input;
            context.report_progress(0.5);
            return output;
        }
        const std::shared_ptr<const Image> source = context.images(name);
        if (source == nullptr) {
            throw ProcessError("Add Narrowband: there is no image " + name + " to read.");
        }
        const NamedImageSize read{.name = name,
                                  .size = {source->width(), source->height(), source->channels()}};
        if (auto problem =
                check_images(parameters, ImageSize{input.width(), input.height(), input.channels()},
                             std::span<const NamedImageSize>(&read, 1))) {
            throw ProcessError(*problem);
        }
        const std::span<const float> samples = source->plane(0);

        double background = 0.0;
        const bool measure = parameters.choice("background") == options::measured;
        if (measure) {
            const std::optional<double> level =
                background_level(samples, context.part(0.0, measure_share));
            if (level) {
                background = *level;
                context.report_message("Add Narrowband measured the background of '" + name +
                                       "' at " + message_number(background) + " and took it off.");
            } else {
                context.report_caution("Add Narrowband found no sample of '" + name +
                                       "' from its background up to 1 to measure it on, so the "
                                       "source is added as it is.");
            }
        }

        const std::array<double, colour_channel_count> weights =
            channel_colour_weights(colour_of(parameters));
        const std::string& way = parameters.choice("blend");
        const int combination = way == options::add ? 0 : way == options::screen ? 1 : 2;

        Image output = Image::uninitialized(input.width(), input.height(), input.channels());
        output.metadata() = input.metadata();
        const float* given = samples.data();
        constexpr double nan = std::numeric_limits<double>::quiet_NaN();
        detail::parallel_for(
            input.plane_size(), pixels_per_block,
            measure ? context.part(measure_share, 1.0) : context,
            [&](std::size_t begin, std::size_t end) {
                for (std::size_t k = 0; k < colour_channel_count; ++k) {
                    const float* base = input.plane(k).data();
                    float* out = output.plane(k).data();
                    const double weight = weights[k];
                    if (weight == 0.0) {
                        std::copy(base + begin, base + end, out + begin);
                        continue;
                    }
                    for (std::size_t i = begin; i < end; ++i) {
                        const auto x = static_cast<double>(base[i]);
                        const double v = weight * (static_cast<double>(given[i]) - background);
                        double result = 0.0;
                        switch (combination) {
                        case 0:
                            result = x + v;
                            break;
                        case 1: {
                            if (std::isnan(v) || std::isnan(x)) {
                                result = nan;
                                break;
                            }
                            const double c = std::clamp(v, 0.0, 1.0);
                            if (c == 0.0) {
                                out[i] = base[i];
                                continue;
                            }
                            result = x + c * (1.0 - x);
                            break;
                        }
                        default:
                            result = std::isnan(v) || std::isnan(x) ? nan : std::max(x, v);
                            if (result == x) {
                                out[i] = base[i];
                                continue;
                            }
                            break;
                        }
                        out[i] = detail::float_result(result);
                    }
                }
            });
        return output;
    }
};

} // namespace

std::unique_ptr<Process> make_add_narrowband() { return std::make_unique<AddNarrowband>(); }

} // namespace starbench::processes
