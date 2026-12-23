// SPDX-License-Identifier: GPL-3.0-or-later

// resample: changes the number of pixels of the image, by a scale, to a width or a height in
// proportion, to a width and a height, or by a whole factor.
//
// The result of W' x H' pixels covers the image exactly: its pixel p shows the image at
//     q = (W / W' p.x, H / H' p.y),
// so that the edges of the result lie on the edges of the image and the centre on the centre
// (the convention of image scaling in which pixels are areas, not points: a result pixel spans
// W / W' image pixels). With a scale, W' = round(W s) and H' = round(H s), each at least 1, and
// the map uses W / W' rather than 1 / s, so that no part of the image is lost or repeated. The
// core of geometry.cpp computes the new pixels with the chosen interpolation, widening the
// kernel where the image is reduced, and moves the astrometric solution, the pixel size keywords
// and, as a refusal, raw data of a colour filter array.
//
// Integer reduction combines each block of factor x factor pixels into one by their average,
// median, minimum or maximum; columns and rows at the right and bottom edges that do not fill a
// block are left out. Integer enlargement repeats each pixel factor x factor times. Enlargement
// keeps the samples' statistics exactly, a reduction does not; enlarging and then reducing by
// average or median gives the image back bit for bit. The integer reduction also multiplies
// XBINNING and YBINNING by the factor.

#include "processes/geometry_core.h"

#include <starbench/process.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace starbench {

namespace processes {

namespace {

ProcessDeclaration resample_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "resample";
    declaration.label = "Resample";
    declaration.summary = "Changes the number of pixels of the image: smaller, larger or binned.";
    declaration.description =
        "Makes the image smaller or larger: by a scale in percent, to a width or a height with "
        "the other side in proportion, to a width and a height, or by a whole factor. The "
        "result covers exactly the same field as the image.\n"
        "\n"
        "Use it to reduce an oversampled image (a long focal length with small pixels) to a "
        "scale that matches the seeing, which also lowers the noise per pixel, to make a smaller "
        "copy for the web, or to enlarge a crop for a print. Reduce before noise reduction and "
        "sharpening rather than after.\n"
        "\n"
        "A scale, width or height computes new pixels with the chosen interpolation; when the "
        "image is reduced, each new pixel averages over the pixels it covers, so that noise and "
        "fine detail do not turn into coarse patterns (aliasing); only Nearest neighbour takes a "
        "single pixel. Integer reduction combines blocks of pixels by their average, median, "
        "minimum or maximum without interpolating, as binning on the camera does; integer "
        "enlargement repeats each pixel. Pixels without a value are left out of the averages. In "
        "an image with layers, Resample acts on the whole image: every layer, every mask and the "
        "selection. An astrometric solution in the header is scaled with the pixels, its "
        "distortion included; the pixel size keywords (XPIXSZ, YPIXSZ) follow the new pixels, and "
        "integer reduction multiplies the binning keywords (XBINNING, YBINNING). Raw data of a "
        "colour filter array is refused: debayer it first.";
    declaration.keeps_size = false;
    // A preview on a reduced copy (ReducedPreview): it changes the size.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // Raw data of a colour filter array (BAYERPAT) is refused.
    declaration.reads_metadata = true;

    const auto when = [](std::initializer_list<const char*> options) {
        ParameterCondition condition{.parameter = "size_by", .options = {}};
        for (const char* option : options) {
            condition.options.emplace_back(option);
        }
        return condition;
    };
    const auto side = [&](std::string identifier, std::string label, std::string help,
                          ParameterCondition condition) {
        return ParameterDeclaration{
            .identifier = std::move(identifier),
            .label = std::move(label),
            .help = std::move(help),
            .kind =
                IntegerParameter{.default_value = 1000,
                                 .minimum = 1,
                                 .maximum = static_cast<std::int64_t>(detail::largest_result_side),
                                 .step = 1,
                                 .scale = ControlScale::linear,
                                 .unit = "px"},
            .advanced = false,
            .used_when = std::move(condition),
        };
    };
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "size_by",
            .label = "Size by",
            .help = "How the new size is given.",
            .kind =
                ChoiceParameter{
                    .options = {ChoiceOption{.identifier = "scale",
                                             .label = "Scale",
                                             .help = "Both sides by the same percentage."},
                                ChoiceOption{.identifier = "width",
                                             .label = "Width",
                                             .help = "A width in pixels; the height follows in "
                                                     "proportion."},
                                ChoiceOption{.identifier = "height",
                                             .label = "Height",
                                             .help = "A height in pixels; the width follows in "
                                                     "proportion."},
                                ChoiceOption{.identifier = "width_and_height",
                                             .label = "Width and height",
                                             .help = "Both in pixels; the proportions may change."},
                                ChoiceOption{.identifier = "integer_reduction",
                                             .label = "Integer reduction",
                                             .help = "Blocks of Factor x Factor pixels become one, "
                                                     "as binning does."},
                                ChoiceOption{.identifier = "integer_enlargement",
                                             .label = "Integer enlargement",
                                             .help = "Each pixel becomes Factor x Factor pixels of "
                                                     "its value."}},
                    .default_value = "scale"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "scale",
            .label = "Scale",
            .help = "The new size in percent of the image's: 50 % halves each side. Used with "
                    "Scale.",
            .kind = RealParameter{.default_value = 50.0,
                                  .minimum = 1.0,
                                  .maximum = 10000.0,
                                  .step = 1.0,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "%",
                                  .decimals = 2},
            .advanced = false,
            .used_when = when({"scale"}),
        },
        side("width", "Width",
             "The width of the result in pixels. Used with Width (the height follows in "
             "proportion) and with Width and height.",
             when({"width", "width_and_height"})),
        side("height", "Height",
             "The height of the result in pixels. Used with Height (the width follows in "
             "proportion) and with Width and height.",
             when({"height", "width_and_height"})),
        ParameterDeclaration{
            .identifier = "factor",
            .label = "Factor",
            .help = "How many pixels along each side become one (reduction) or how many one "
                    "becomes (enlargement). Used with Integer reduction and Integer enlargement.",
            .kind = IntegerParameter{.default_value = 2,
                                     .minimum = 2,
                                     .maximum = 64,
                                     .step = 1,
                                     .scale = ControlScale::linear,
                                     .unit = ""},
            .advanced = false,
            .used_when = when({"integer_reduction", "integer_enlargement"}),
        },
        ParameterDeclaration{
            .identifier = "statistic",
            .label = "Combine by",
            .help = "How a block of pixels becomes one: the average lowers the noise most; the "
                    "median ignores a hot pixel or a cosmic ray; the minimum and maximum keep the "
                    "darkest or brightest. Pixels without a value are left out. Used with "
                    "Integer reduction.",
            .kind = ChoiceParameter{.options = {ChoiceOption{.identifier = "average",
                                                             .label = "Average",
                                                             .help = "The mean of the block."},
                                                ChoiceOption{.identifier = "median",
                                                             .label = "Median",
                                                             .help = "The middle value of the "
                                                                     "block."},
                                                ChoiceOption{.identifier = "minimum",
                                                             .label = "Minimum",
                                                             .help = "The smallest value of the "
                                                                     "block."},
                                                ChoiceOption{.identifier = "maximum",
                                                             .label = "Maximum",
                                                             .help = "The largest value of the "
                                                                     "block."}},
                                    .default_value = "average"},
            .advanced = false,
            .used_when = when({"integer_reduction"}),
        },
        detail::interpolation_parameter(when({"scale", "width", "height", "width_and_height"}),
                                        " (used with Scale, Width, Height and Width and height)"),
    };
    return declaration;
}

} // namespace

std::unique_ptr<Process> make_resample() {
    return std::make_unique<detail::GeometryProcess>(resample_declaration());
}

} // namespace processes

namespace detail {

namespace {

double rounded_side(double value) { return std::max(1.0, std::floor(value + 0.5)); }

} // namespace

std::variant<GeometryPlan, std::string> resample_plan(const ParameterSet& parameters,
                                                      const ImageSize& size) {
    const auto w = static_cast<double>(size.width);
    const auto h = static_cast<double>(size.height);
    const std::string& by = parameters.choice("size_by");
    GeometryPlan plan;
    if (by == "integer_reduction" || by == "integer_enlargement") {
        const auto factor = static_cast<std::size_t>(parameters.integer("factor"));
        const auto f = static_cast<double>(factor);
        plan.factor = factor;
        if (by == "integer_reduction") {
            if (size.width < factor || size.height < factor) {
                return "Resample: the image is " + std::to_string(size.width) + " x " +
                       std::to_string(size.height) + " pixels, smaller than one block of " +
                       std::to_string(factor) + " x " + std::to_string(factor) + " pixels.";
            }
            plan.width = size.width / factor;
            plan.height = size.height / factor;
            plan.to_source.matrix = {f, 0.0, 0.0, f};
            plan.to_result.matrix = {1.0 / f, 0.0, 0.0, 1.0 / f};
            plan.method = GeometryMethod::bin;
            const std::string& statistic = parameters.choice("statistic");
            plan.statistic = statistic == "median"    ? BinStatistic::median
                             : statistic == "minimum" ? BinStatistic::minimum
                             : statistic == "maximum" ? BinStatistic::maximum
                                                      : BinStatistic::average;
        } else {
            if (const auto problem = result_size_problem("Resample", w * f, h * f)) {
                return *problem;
            }
            plan.width = size.width * factor;
            plan.height = size.height * factor;
            plan.to_source.matrix = {1.0 / f, 0.0, 0.0, 1.0 / f};
            plan.to_result.matrix = {f, 0.0, 0.0, f};
            plan.method = GeometryMethod::replicate;
        }
        plan.reduction_x = plan.to_source.matrix[0];
        plan.reduction_y = plan.to_source.matrix[3];
        return plan;
    }
    double width = w;
    double height = h;
    if (by == "scale") {
        const double s = parameters.real("scale") / 100.0;
        width = rounded_side(w * s);
        height = rounded_side(h * s);
    } else if (by == "width") {
        width = static_cast<double>(parameters.integer("width"));
        height = rounded_side(h * width / w);
    } else if (by == "height") {
        height = static_cast<double>(parameters.integer("height"));
        width = rounded_side(w * height / h);
    } else {
        width = static_cast<double>(parameters.integer("width"));
        height = static_cast<double>(parameters.integer("height"));
    }
    if (const auto problem = result_size_problem("Resample", width, height)) {
        return *problem;
    }
    plan.width = static_cast<std::size_t>(width);
    plan.height = static_cast<std::size_t>(height);
    plan.to_source.matrix = {w / width, 0.0, 0.0, h / height};
    plan.to_result.matrix = {width / w, 0.0, 0.0, height / h};
    finish_plan(plan, chosen_kernel(parameters));
    return plan;
}

} // namespace detail

} // namespace starbench
