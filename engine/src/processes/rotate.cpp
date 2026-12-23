// SPDX-License-Identifier: GPL-3.0-or-later

// rotate: turns the image about its centre by any angle, by quarter turns, or mirrors it.
//
// An angle a turns the picture anticlockwise as the image is shown (clockwise if negative), as
// position angles and most programs count. With y pointing down, the point q of the image lands at
//     p = c' + R (q - c),   R = [cos a  sin a; -sin a  cos a],
// c = (W / 2, H / 2) the centre of the image and c' that of the result. The result is W x H
// (Canvas: keep, the corners cut away) or the bounding box of the turned image,
// round(W |cos a| + H |sin a|) x round(W |sin a| + H |cos a|) (Canvas: expand, the default), whose
// corners take the fill. cos and sin are exactly 0 and +-1 at multiples of 90 degrees, so quarter
// turns, half turns and the mirror images map pixel centres to pixel centres and copy the samples
// bit for bit, whether they are chosen as an operation or as an angle; on a canvas that keeps an
// image of odd W - H for a quarter turn, the place that is read is moved by half a pixel up and
// left so that it still copies: the result moves by half a pixel right and up (anticlockwise) or
// left and down (clockwise; the pivot rule of starbench/layer_transform.h). Any other angle is
// resampled by the core of geometry.cpp with the chosen interpolation, which also moves the
// astrometric solution, the pixel size keywords and the pattern of a colour filter array.

#include "processes/geometry_core.h"

#include <starbench/process.h>

#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace starbench {

namespace processes {

namespace {

ProcessDeclaration rotate_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "rotate";
    declaration.label = "Rotate";
    declaration.summary = "Turns the image by any angle or by quarter turns, or mirrors it.";
    declaration.description =
        "Turns the image about its centre, or mirrors it. Quarter turns, the half turn and the "
        "mirror images move every pixel to the place of another and keep the samples exactly "
        "as they are; they are also used when Angle is a multiple of 90 degrees. Any other angle "
        "computes new pixels with the chosen interpolation.\n"
        "\n"
        "Use it to put north up, to match the orientation of another image, or to straighten a "
        "picture before cropping. To turn and crop in one step, with handles on the image, use "
        "Crop with a turned rectangle, which resamples the image only once.\n"
        "\n"
        "A positive angle turns the picture anticlockwise. With Canvas at Expand, the result "
        "grows to hold the whole turned image and its corners take the fill; at Keep it keeps "
        "the image's size and the corners of the turned image are cut away. In an image with "
        "layers, the rotation acts on the whole image: every layer, every mask and the "
        "selection. An astrometric solution in the header turns with the pixels, its distortion "
        "included, and so do the pixel size keywords and the pattern of raw data of a colour "
        "filter array, which is only mirrored or turned by quarter turns, never interpolated.";
    declaration.keeps_size = false;
    // A preview on a reduced copy (ReducedPreview): it changes the size.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // Raw data of a colour filter array (BAYERPAT) is refused where it would be interpolated.
    declaration.reads_metadata = true;
    declaration.mask_parameters = detail::fill_for_masks();

    const ParameterCondition angle{.parameter = "operation", .options = {"angle"}};
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = "operation",
            .label = "Rotation",
            .help = "Turn by an angle, by a quarter or a half turn, or mirror the image. Quarter "
                    "turns, the half turn and the mirror images keep every sample exactly.",
            .kind =
                ChoiceParameter{
                    .options = {ChoiceOption{.identifier = "angle",
                                             .label = "By an angle",
                                             .help = "Turns the picture anticlockwise by Angle "
                                                     "(clockwise if negative)."},
                                ChoiceOption{.identifier = "anticlockwise",
                                             .label = "90° anticlockwise",
                                             .help = "A quarter turn anticlockwise, exact."},
                                ChoiceOption{.identifier = "clockwise",
                                             .label = "90° clockwise",
                                             .help = "A quarter turn clockwise, exact."},
                                ChoiceOption{.identifier = "half",
                                             .label = "180°",
                                             .help = "A half turn, exact."},
                                ChoiceOption{.identifier = "mirror_horizontal",
                                             .label = "Mirror left to right",
                                             .help = "The left edge becomes the right edge, "
                                                     "exact."},
                                ChoiceOption{.identifier = "mirror_vertical",
                                             .label = "Mirror top to bottom",
                                             .help = "The top edge becomes the bottom edge, "
                                                     "exact."}},
                    .default_value = "angle"},
            .advanced = false,
        },
        ParameterDeclaration{
            .identifier = "angle",
            .label = "Angle",
            .help = "Degrees to turn the picture anticlockwise (clockwise if negative). "
                    "Multiples of 90 degrees keep every sample exactly. Used with By an angle.",
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = -180.0,
                                  .maximum = 180.0,
                                  .step = 0.1,
                                  .scale = ControlScale::linear,
                                  .unit = "°",
                                  .decimals = 2},
            .advanced = false,
            .used_when = angle,
        },
        ParameterDeclaration{
            .identifier = "canvas",
            .label = "Canvas",
            .help = "Whether the result grows to hold the whole turned image, or keeps the "
                    "image's size and cuts away the corners.",
            .kind = ChoiceParameter{.options = {ChoiceOption{.identifier = "expand",
                                                             .label = "Expand",
                                                             .help = "The result holds the whole "
                                                                     "turned image; its corners "
                                                                     "take the fill."},
                                                ChoiceOption{.identifier = "keep",
                                                             .label = "Keep",
                                                             .help = "The result has the image's "
                                                                     "size; what the turned image "
                                                                     "leaves empty takes the "
                                                                     "fill."}},
                                    .default_value = "expand"},
            .advanced = false,
        },
        detail::interpolation_parameter(angle, " at an angle that is not a multiple of 90 "
                                               "degrees (used with By an angle)"),
    };
    for (ParameterDeclaration& parameter :
         detail::fill_parameters("where the turned image leaves the canvas empty")) {
        declaration.parameters.push_back(std::move(parameter));
    }
    declaration.folded_groups = {"Fill"};
    return declaration;
}

} // namespace

std::unique_ptr<Process> make_rotate() {
    return std::make_unique<detail::GeometryProcess>(rotate_declaration());
}

} // namespace processes

namespace detail {

std::variant<GeometryPlan, std::string> rotate_plan(const ParameterSet& parameters,
                                                    const ImageSize& size) {
    const auto w = static_cast<double>(size.width);
    const auto h = static_cast<double>(size.height);
    const std::string& operation = parameters.choice("operation");
    GeometryPlan plan;
    plan.fill = fill_of(parameters);
    if (operation == "mirror_horizontal" || operation == "mirror_vertical") {
        const bool horizontal = operation == "mirror_horizontal";
        plan.width = size.width;
        plan.height = size.height;
        plan.to_result.matrix = {horizontal ? -1.0 : 1.0, 0.0, 0.0, horizontal ? 1.0 : -1.0};
        plan.to_result.offset = {horizontal ? w : 0.0, horizontal ? 0.0 : h};
        plan.to_source = plan.to_result;
        finish_plan(plan, std::nullopt);
        return plan;
    }
    const double degrees = operation == "anticlockwise" ? 90.0
                           : operation == "clockwise"   ? -90.0
                           : operation == "half"        ? 180.0
                                                        : parameters.real("angle");
    const auto [c, s] = cos_sin_degrees(degrees);
    double width = w;
    double height = h;
    if (parameters.choice("canvas") == "expand") {
        width = std::floor(w * std::abs(c) + h * std::abs(s) + 0.5);
        height = std::floor(w * std::abs(s) + h * std::abs(c) + 0.5);
    }
    if (const auto problem = result_size_problem("Rotate", width, height)) {
        return *problem;
    }
    plan.width = static_cast<std::size_t>(width);
    plan.height = static_cast<std::size_t>(height);
    const PixelPosition centre{w / 2.0, h / 2.0};
    const PixelPosition result_centre{width / 2.0, height / 2.0};
    // p = c' + R (q - c), and back q = c + R^T (p - c').
    plan.to_result.matrix = {c, s, -s, c};
    plan.to_result.offset = {result_centre.x - (c * centre.x + s * centre.y),
                             result_centre.y - (-s * centre.x + c * centre.y)};
    plan.to_source.matrix = {c, -s, s, c};
    plan.to_source.offset = {centre.x - (c * result_centre.x - s * result_centre.y),
                             centre.y - (s * result_centre.x + c * result_centre.y)};
    finish_plan(plan, chosen_kernel(parameters));
    const auto& a = plan.to_source.matrix;
    const bool quarter = (a[0] == 0.0 && a[3] == 0.0) || (a[1] == 0.0 && a[2] == 0.0);
    if (plan.method == GeometryMethod::interpolate && quarter && plan.reduction_x == 1.0 &&
        plan.reduction_y == 1.0) {
        // A quarter turn on a kept canvas of odd W - H: the place that is read moves by half a
        // pixel up and left, so that pixel centres land on pixel centres. The result moves right
        // and up (anticlockwise) or left and down (clockwise).
        const PixelPosition first = plan.to_source({0.5, 0.5});
        const PixelPosition shift{std::floor(first.x - 0.5) - (first.x - 0.5),
                                  std::floor(first.y - 0.5) - (first.y - 0.5)};
        plan.to_source.offset.x += shift.x;
        plan.to_source.offset.y += shift.y;
        const auto& l = plan.to_result.matrix;
        plan.to_result.offset.x -= l[0] * shift.x + l[1] * shift.y;
        plan.to_result.offset.y -= l[2] * shift.x + l[3] * shift.y;
        finish_plan(plan, chosen_kernel(parameters));
    }
    return plan;
}

} // namespace detail

} // namespace starbench
