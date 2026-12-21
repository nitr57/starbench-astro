// SPDX-License-Identifier: GPL-3.0-or-later

// crop: keeps a part of the image, given in one of five ways (Mode), and drops the rest; where the
// part reaches beyond the image, the new pixels take the fill. The first process that changes
// the image size; in a document it acts on the whole image (see Document::apply), and masks and
// the selection get 0 where the canvas grows (ProcessDeclaration::mask_parameters).
//
// The modes and their plans (starbench/geometry.h; coordinates with the pixel (i, j) the square
// from (i, j) to (i + 1, j + 1)):
// - rectangle: Left, Top, Width, Height in pixels, inside the image; the meaning and the messages
//   of the first version of crop, whose parameter sets replay bit for bit (the samples are copied,
//   CRPIX1 and CRPIX2 go down by Left and Top).
// - fractions: the rectangle in fractions of the image's width and height, its edges rounded to
//   the nearest pixel edge: x0 = round(left W), x1 = round((left + width) W), alike for y, so
//   that one set crops images of any size alike.
// - margins: pixels added (positive) or cut away (negative) at each edge.
// - canvas: a new width and height with the image anchored at one of nine places; an odd
//   difference puts the extra pixel at the right or bottom (left margin = difference / 2,
//   truncated towards zero).
// - turned: a rectangle of Width x Height image pixels about its centre (Centre X, Y), turned
//   anticlockwise on the screen by Angle, scaled by Scale and mirrored by the flips, in one
//   resampling step: the result pixel p shows the image at
//       q = c + R F (p - (W' / 2, H' / 2)) / s,   R = [cos a  sin a; -sin a  cos a],
//   F = diag(+-1, +-1) the flips, s the scale and W' x H' = round(Width s) x round(Height s) the
//   size of the result. At angles that are multiples of 90 degrees, a scale of 100 % and a centre
//   that puts pixel centres on pixel centres, the samples are copied bit for bit.
// Crops along pixel edges copy the samples without arithmetic; everything else is resampled by
// the core of geometry.cpp, which also moves the astrometric solution, the pixel size keywords
// and the pattern of a colour filter array.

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

/// Largest value of a coordinate in pixels: larger than any image the engine can hold in
/// practice (a million pixels on a side).
constexpr std::int64_t largest_coordinate = 1'000'000;

ParameterCondition when_mode(std::initializer_list<const char*> modes) {
    ParameterCondition condition{.parameter = "mode", .options = {}};
    for (const char* mode : modes) {
        condition.options.emplace_back(mode);
    }
    return condition;
}

ParameterDeclaration integer(std::string identifier, std::string label, std::string help,
                             std::int64_t minimum, ParameterCondition condition,
                             std::string group) {
    return ParameterDeclaration{
        .identifier = std::move(identifier),
        .label = std::move(label),
        .help = std::move(help),
        .kind = IntegerParameter{.default_value = 0,
                                 .minimum = minimum,
                                 .maximum = largest_coordinate,
                                 .step = 1,
                                 .scale = ControlScale::linear,
                                 .unit = "px"},
        .advanced = false,
        .used_when = std::move(condition),
        .group = std::move(group),
    };
}

ParameterDeclaration fraction(std::string identifier, std::string label, std::string help,
                              double default_value) {
    return ParameterDeclaration{
        .identifier = std::move(identifier),
        .label = std::move(label),
        .help = std::move(help),
        .kind = RealParameter{.default_value = default_value,
                              .minimum = 0.0,
                              .maximum = 1.0,
                              .step = 0.01,
                              .scale = ControlScale::linear,
                              .unit = "",
                              .decimals = 4},
        .advanced = false,
        .used_when = when_mode({"fractions"}),
        .group = "Rectangle",
    };
}

ProcessDeclaration crop_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = "crop";
    declaration.label = "Crop";
    declaration.summary =
        "Keeps a rectangle of the image, upright or turned, and can add a border.";
    declaration.description =
        "Cuts the image down to a part of it, or adds a border around it. Mode says how the part "
        "is given: as a rectangle in pixels (Left, Top, Width and Height, counted from the top "
        "left corner of the image, which is pixel 0, 0; a width or height of 0 reaches the right "
        "or bottom edge, so with all four at 0 the image stays as it is); as a rectangle in "
        "fractions of the image's width and height, which crops images of any size alike; as "
        "margins to cut away (negative) or add (positive) at each edge; as a new canvas size "
        "with the image anchored at a corner, an edge or the centre; or as a turned rectangle "
        "with its centre, size, angle, scale and mirror images, which the image window shows "
        "with handles while the Crop window is open.\n"
        "\n"
        "Use it to remove the ragged borders that registration and stacking leave, where only "
        "some of the frames overlap: those borders are darker or noisier than the rest and spoil "
        "background measurements, gradient removal and stretches. Crop before those steps. The "
        "window's To the Area All Frames Cover sets the rectangle to the area of a stack that "
        "all its frames cover, as Integration and Drizzle Integration record it in the header "
        "(CAREAX and the others), or for an image without that record to the largest rectangle "
        "whose pixels all hold values. It also frames the object for the finished picture, "
        "straightens it with a turned rectangle, or adds room around it.\n"
        "\n"
        "A rectangle in pixels must lie inside the image; otherwise the process stops with a "
        "message that gives the image size. Crops along pixel edges keep the samples exactly as "
        "they are, including pixels without a value; a turned or scaled rectangle computes new "
        "pixels with the chosen interpolation, and where a part reaches beyond the image the new "
        "pixels take the fill. In an image with layers, the crop acts on the whole image: every "
        "layer, every mask and the selection. An astrometric solution in the header moves with "
        "the pixels, its distortion included, so that it still fits the image; so do the pixel "
        "size keywords and, for raw data of a colour filter array, its pattern (BAYERPAT). Raw "
        "data of a colour filter array is only cropped along pixel edges, mirrored or turned by "
        "quarter turns, never interpolated.";
    declaration.keeps_size = false;
    // A preview on a reduced copy (ReducedPreview): it changes the size.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    // Raw data of a colour filter array (BAYERPAT) is refused where it would be interpolated.
    declaration.reads_metadata = true;
    declaration.mask_parameters = detail::fill_for_masks();

    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "mode",
        .label = "Mode",
        .help = "How the part to keep is given.",
        .kind =
            ChoiceParameter{
                .options =
                    {ChoiceOption{.identifier = "rectangle",
                                  .label = "Rectangle in pixels",
                                  .help = "Left, Top, Width and Height in pixels; the rectangle "
                                          "must lie inside the image."},
                     ChoiceOption{.identifier = "fractions",
                                  .label = "Rectangle in fractions",
                                  .help = "The rectangle in fractions of the image's width and "
                                          "height, for any size of image."},
                     ChoiceOption{.identifier = "margins",
                                  .label = "Margins",
                                  .help = "Pixels to cut away (negative) or add (positive) at "
                                          "each edge."},
                     ChoiceOption{.identifier = "canvas",
                                  .label = "Canvas size",
                                  .help = "A new width and height, with the image anchored at "
                                          "a corner, an edge or the centre."},
                     ChoiceOption{.identifier = "turned",
                                  .label = "Turned rectangle",
                                  .help = "A rectangle about its centre, turned, scaled and "
                                          "mirrored as the handles on the image set it."}},
                .default_value = "rectangle"},
        .advanced = false,
    });

    const auto rectangle = when_mode({"rectangle"});
    declaration.parameters.push_back(of_one_image(
        integer("left", "Left",
                "Number of pixel columns cut away at the left edge: the column where the kept "
                "rectangle starts, counted from 0 at the left edge of the image.",
                0, rectangle, "Rectangle")));
    declaration.parameters.push_back(of_one_image(
        integer("top", "Top",
                "Number of pixel rows cut away at the top edge: the row where the kept "
                "rectangle starts, counted from 0 at the top edge of the image.",
                0, rectangle, "Rectangle")));
    declaration.parameters.push_back(of_one_image(
        integer("width", "Width",
                "Width of the kept rectangle in pixels. 0 keeps everything from Left to the "
                "right edge of the image.",
                0, rectangle, "Rectangle")));
    declaration.parameters.push_back(of_one_image(
        integer("height", "Height",
                "Height of the kept rectangle in pixels. 0 keeps everything from Top to the "
                "bottom edge of the image.",
                0, rectangle, "Rectangle")));
    declaration.parameters.push_back(
        fraction("relative_left", "Left (fraction)",
                 "Where the kept rectangle starts, as a fraction of the image's width from its "
                 "left edge (0.1 cuts away a tenth). Used with Rectangle in fractions.",
                 0.0));
    declaration.parameters.push_back(
        fraction("relative_top", "Top (fraction)",
                 "Where the kept rectangle starts, as a fraction of the image's height from its "
                 "top edge. Used with Rectangle in fractions.",
                 0.0));
    declaration.parameters.push_back(fraction(
        "relative_width", "Width (fraction)",
        "The width of the kept rectangle as a fraction of the image's width; its edges are "
        "rounded to the nearest pixel. Used with Rectangle in fractions.",
        1.0));
    declaration.parameters.push_back(
        fraction("relative_height", "Height (fraction)",
                 "The height of the kept rectangle as a fraction of the image's height. Used with "
                 "Rectangle in fractions.",
                 1.0));

    const auto margins = when_mode({"margins"});
    const std::string margin_help = " Positive adds that many pixels of the fill, negative cuts "
                                    "that many away. Used with Margins.";
    declaration.parameters.push_back(integer("margin_left", "Left margin",
                                             "Pixels at the left edge." + margin_help,
                                             -largest_coordinate, margins, "Margins and Canvas"));
    declaration.parameters.push_back(integer("margin_top", "Top margin",
                                             "Pixels at the top edge." + margin_help,
                                             -largest_coordinate, margins, "Margins and Canvas"));
    declaration.parameters.push_back(integer("margin_right", "Right margin",
                                             "Pixels at the right edge." + margin_help,
                                             -largest_coordinate, margins, "Margins and Canvas"));
    declaration.parameters.push_back(integer("margin_bottom", "Bottom margin",
                                             "Pixels at the bottom edge." + margin_help,
                                             -largest_coordinate, margins, "Margins and Canvas"));
    const auto canvas = when_mode({"canvas"});
    declaration.parameters.push_back(integer(
        "canvas_width", "Canvas width",
        "The width of the result in pixels; 0 keeps the image's. Wider adds the fill, narrower "
        "cuts away, on the sides Anchor says. Used with Canvas size.",
        0, canvas, "Margins and Canvas"));
    declaration.parameters.push_back(
        integer("canvas_height", "Canvas height",
                "The height of the result in pixels; 0 keeps the image's. Used with Canvas size.",
                0, canvas, "Margins and Canvas"));
    const auto anchor = [](const char* identifier, const char* label) {
        return ChoiceOption{.identifier = identifier,
                            .label = label,
                            .help =
                                std::string("The image stays at the ") + label + " of the canvas."};
    };
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "anchor",
        .label = "Anchor",
        .help = "Where the image stays on the new canvas; the canvas grows or shrinks on the "
                "other sides. At the centre, an odd difference goes to the right or bottom. Used "
                "with Canvas size.",
        .kind =
            ChoiceParameter{.options = {anchor("top_left", "top left"), anchor("top", "top"),
                                        anchor("top_right", "top right"), anchor("left", "left"),
                                        anchor("centre", "centre"), anchor("right", "right"),
                                        anchor("bottom_left", "bottom left"),
                                        anchor("bottom", "bottom"),
                                        anchor("bottom_right", "bottom right")},
                            .default_value = "centre"},
        .advanced = false,
        .used_when = canvas,
        .group = "Margins and Canvas",
    });

    const auto turned = when_mode({"turned"});
    const auto position = [&](std::string identifier, std::string label, std::string help) {
        return ParameterDeclaration{
            .identifier = std::move(identifier),
            .label = std::move(label),
            .help = std::move(help),
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = -static_cast<double>(largest_coordinate),
                                  .maximum = static_cast<double>(largest_coordinate),
                                  .step = 1.0,
                                  .scale = ControlScale::linear,
                                  .unit = "px",
                                  .decimals = 2},
            .advanced = false,
            .used_when = turned,
            .group = "Turned Rectangle",
        };
    };
    declaration.parameters.push_back(of_one_image(position(
        "centre_x", "Centre X",
        "The centre of the turned rectangle, in pixels from the left edge of the image (the "
        "centre of an image 1000 pixels wide is 500). It must lie on the image. Used with Turned "
        "rectangle.")));
    declaration.parameters.push_back(of_one_image(position(
        "centre_y", "Centre Y",
        "The centre of the turned rectangle, in pixels from the top edge of the image. Used with "
        "Turned rectangle.")));
    declaration.parameters.push_back(of_one_image(integer(
        "turned_width", "Rectangle width",
        "The width of the turned rectangle in pixels of the image; 0 takes the image's width. "
        "Used with Turned rectangle.",
        0, turned, "Turned Rectangle")));
    declaration.parameters.push_back(of_one_image(integer(
        "turned_height", "Rectangle height",
        "The height of the turned rectangle in pixels of the image; 0 takes the image's height. "
        "Used with Turned rectangle.",
        0, turned, "Turned Rectangle")));
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "angle",
        .label = "Angle",
        .help = "How far the rectangle is turned anticlockwise on the image, in degrees "
                "(clockwise if negative); the result shows it upright, so the picture turns the "
                "other way. Used with Turned rectangle.",
        .kind = RealParameter{.default_value = 0.0,
                              .minimum = -180.0,
                              .maximum = 180.0,
                              .step = 0.1,
                              .scale = ControlScale::linear,
                              .unit = "°",
                              .decimals = 2},
        .advanced = false,
        .used_when = turned,
        .group = "Turned Rectangle",
        .of_image = true,
    });
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "scale",
        .label = "Scale",
        .help = "The size of the result in percent of the rectangle: 50 % makes each side half "
                "as long. Used with Turned rectangle.",
        .kind = RealParameter{.default_value = 100.0,
                              .minimum = 1.0,
                              .maximum = 10000.0,
                              .step = 1.0,
                              .scale = ControlScale::logarithmic,
                              .unit = "%",
                              .decimals = 2},
        .advanced = false,
        .used_when = turned,
        .group = "Turned Rectangle",
    });
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "flip_horizontal",
        .label = "Mirror left to right",
        .help = "Mirrors the result left to right. Used with Turned rectangle.",
        .kind = BooleanParameter{.default_value = false},
        .advanced = false,
        .used_when = turned,
        .group = "Turned Rectangle",
    });
    declaration.parameters.push_back(ParameterDeclaration{
        .identifier = "flip_vertical",
        .label = "Mirror top to bottom",
        .help = "Mirrors the result top to bottom. Used with Turned rectangle.",
        .kind = BooleanParameter{.default_value = false},
        .advanced = false,
        .used_when = turned,
        .group = "Turned Rectangle",
    });
    ParameterDeclaration interpolation = detail::interpolation_parameter(
        turned, " for a turned or scaled rectangle (used with Turned rectangle)");
    interpolation.group = "Turned Rectangle";
    declaration.parameters.push_back(std::move(interpolation));

    for (ParameterDeclaration& parameter : detail::fill_parameters(
             "where the part reaches beyond the image (margins, a larger canvas, a turned "
             "rectangle over an edge)")) {
        if (parameter.identifier == "fill") {
            parameter.used_when = when_mode({"margins", "canvas", "turned"});
        }
        declaration.parameters.push_back(std::move(parameter));
    }
    declaration.folded_groups = {"Margins and Canvas", "Fill"};
    return declaration;
}

std::string size_text(const ImageSize& size) {
    return std::to_string(size.width) + " x " + std::to_string(size.height) + " pixels";
}

/// A crop along pixel edges: the image moved by (-left, -top) on a canvas of width x height.
GeometryPlan moved(double left, double top, std::size_t width, std::size_t height,
                   const ParameterSet& parameters) {
    GeometryPlan plan;
    plan.width = width;
    plan.height = height;
    plan.to_source.offset = {left, top};
    plan.to_result.offset = {-left, -top};
    if (parameters.choice("mode") != "rectangle" && parameters.choice("mode") != "fractions") {
        plan.fill = detail::fill_of(parameters);
    }
    detail::finish_plan(plan, std::nullopt);
    return plan;
}

/// The rectangle of the first version of crop, with its messages.
std::variant<GeometryPlan, std::string> rectangle_plan(const ParameterSet& parameters,
                                                       const ImageSize& size) {
    // The parameters lie from 0 to largest_coordinate, so these conversions keep their values.
    const auto left = static_cast<std::size_t>(parameters.integer("left"));
    const auto top = static_cast<std::size_t>(parameters.integer("top"));
    const auto width = static_cast<std::size_t>(parameters.integer("width"));
    const auto height = static_cast<std::size_t>(parameters.integer("height"));
    const std::string prefix = "Crop: the image is " + size_text(size) + ", ";
    if (left >= size.width) {
        return prefix + "so Left (" + std::to_string(left) + ") must be below its width, " +
               std::to_string(size.width) + ".";
    }
    if (top >= size.height) {
        return prefix + "so Top (" + std::to_string(top) + ") must be below its height, " +
               std::to_string(size.height) + ".";
    }
    const std::size_t kept_width = width == 0 ? size.width - left : width;
    const std::size_t kept_height = height == 0 ? size.height - top : height;
    if (kept_width > size.width - left) {
        return prefix + "but Left " + std::to_string(left) + " plus Width " +
               std::to_string(width) + " is " + std::to_string(left + width) +
               ", beyond its right edge. From Left " + std::to_string(left) +
               " the width can be at most " + std::to_string(size.width - left) + ".";
    }
    if (kept_height > size.height - top) {
        return prefix + "but Top " + std::to_string(top) + " plus Height " +
               std::to_string(height) + " is " + std::to_string(top + height) +
               ", beyond its bottom edge. From Top " + std::to_string(top) +
               " the height can be at most " + std::to_string(size.height - top) + ".";
    }
    return moved(static_cast<double>(left), static_cast<double>(top), kept_width, kept_height,
                 parameters);
}

std::int64_t rounded(double value) { return static_cast<std::int64_t>(std::floor(value + 0.5)); }

std::variant<GeometryPlan, std::string> fractions_plan(const ParameterSet& parameters,
                                                       const ImageSize& size) {
    const auto w = static_cast<double>(size.width);
    const auto h = static_cast<double>(size.height);
    const double left = parameters.real("relative_left");
    const double top = parameters.real("relative_top");
    const std::int64_t x0 = rounded(left * w);
    const std::int64_t x1 = rounded((left + parameters.real("relative_width")) * w);
    const std::int64_t y0 = rounded(top * h);
    const std::int64_t y1 = rounded((top + parameters.real("relative_height")) * h);
    if (x1 <= x0 || y1 <= y0) {
        return "Crop: the image is " + size_text(size) +
               ", so the rectangle in fractions keeps less than a pixel of it " +
               (x1 <= x0 ? "across" : "down") + ". Make it larger.";
    }
    return moved(static_cast<double>(x0), static_cast<double>(y0),
                 static_cast<std::size_t>(x1 - x0), static_cast<std::size_t>(y1 - y0), parameters);
}

/// The plan of margins (positive adds), or why they do not fit.
std::variant<GeometryPlan, std::string>
margins_plan(std::int64_t left, std::int64_t top, std::int64_t right, std::int64_t bottom,
             const ParameterSet& parameters, const ImageSize& size, const std::string& what) {
    const auto w = static_cast<std::int64_t>(size.width);
    const auto h = static_cast<std::int64_t>(size.height);
    const std::int64_t width = w + left + right;
    const std::int64_t height = h + top + bottom;
    if (const auto problem = detail::result_size_problem("Crop", static_cast<double>(width),
                                                         static_cast<double>(height))) {
        return *problem;
    }
    // What is left of the image across and down.
    const std::int64_t across =
        w - std::max<std::int64_t>(0, -left) - std::max<std::int64_t>(0, -right);
    const std::int64_t down =
        h - std::max<std::int64_t>(0, -top) - std::max<std::int64_t>(0, -bottom);
    if (across <= 0 || down <= 0) {
        return "Crop: the image is " + size_text(size) + ", and " + what + " cut away all of it " +
               (across <= 0 ? "across" : "down") + ".";
    }
    return moved(static_cast<double>(-left), static_cast<double>(-top),
                 static_cast<std::size_t>(width), static_cast<std::size_t>(height), parameters);
}

std::variant<GeometryPlan, std::string> canvas_plan(const ParameterSet& parameters,
                                                    const ImageSize& size) {
    const auto w = static_cast<std::int64_t>(size.width);
    const auto h = static_cast<std::int64_t>(size.height);
    const std::int64_t width =
        parameters.integer("canvas_width") == 0 ? w : parameters.integer("canvas_width");
    const std::int64_t height =
        parameters.integer("canvas_height") == 0 ? h : parameters.integer("canvas_height");
    const std::string& anchor = parameters.choice("anchor");
    const std::int64_t dx = width - w;
    const std::int64_t dy = height - h;
    const bool at_left = anchor.ends_with("left");
    const bool at_right = anchor.ends_with("right");
    const bool at_top = anchor.starts_with("top");
    const bool at_bottom = anchor.starts_with("bottom");
    // Integer division truncates towards zero: an odd difference goes to the right or bottom.
    const std::int64_t left = at_left ? 0 : at_right ? dx : dx / 2;
    const std::int64_t top = at_top ? 0 : at_bottom ? dy : dy / 2;
    return margins_plan(left, top, dx - left, dy - top, parameters, size, "the canvas size would");
}

std::variant<GeometryPlan, std::string> turned_plan(const ParameterSet& parameters,
                                                    const ImageSize& size) {
    const auto w = static_cast<double>(size.width);
    const auto h = static_cast<double>(size.height);
    const double cx = parameters.real("centre_x");
    const double cy = parameters.real("centre_y");
    if (!(cx >= 0.0 && cx <= w && cy >= 0.0 && cy <= h)) {
        return "Crop: the image is " + size_text(size) +
               ", so the centre of the turned rectangle (" + parameters.to_text("centre_x") + ", " +
               parameters.to_text("centre_y") +
               ") lies outside it. It must lie on the "
               "image.";
    }
    const double rectangle_width = parameters.integer("turned_width") == 0
                                       ? w
                                       : static_cast<double>(parameters.integer("turned_width"));
    const double rectangle_height = parameters.integer("turned_height") == 0
                                        ? h
                                        : static_cast<double>(parameters.integer("turned_height"));
    const double s = parameters.real("scale") / 100.0;
    const auto width = static_cast<double>(rounded(rectangle_width * s));
    const auto height = static_cast<double>(rounded(rectangle_height * s));
    if (const auto problem = detail::result_size_problem("Crop", width, height)) {
        return *problem;
    }
    const auto [c, sn] = detail::cos_sin_degrees(parameters.real("angle"));
    const double fx = parameters.boolean("flip_horizontal") ? -1.0 : 1.0;
    const double fy = parameters.boolean("flip_vertical") ? -1.0 : 1.0;
    GeometryPlan plan;
    plan.width = static_cast<std::size_t>(width);
    plan.height = static_cast<std::size_t>(height);
    // q = centre + R F (p - (W' / 2, H' / 2)) / s.
    auto& a = plan.to_source.matrix;
    a = {c * fx / s, sn * fy / s, -sn * fx / s, c * fy / s};
    const double half_width = width / 2.0;
    const double half_height = height / 2.0;
    plan.to_source.offset = {cx - (a[0] * half_width + a[1] * half_height),
                             cy - (a[2] * half_width + a[3] * half_height)};
    // p = (W' / 2, H' / 2) + s F R^T (q - centre).
    auto& l = plan.to_result.matrix;
    l = {s * fx * c, -s * fx * sn, s * fy * sn, s * fy * c};
    plan.to_result.offset = {half_width - (l[0] * cx + l[1] * cy),
                             half_height - (l[2] * cx + l[3] * cy)};
    plan.fill = detail::fill_of(parameters);
    detail::finish_plan(plan, detail::chosen_kernel(parameters));
    return plan;
}

class Crop final : public detail::GeometryProcess {
  public:
    Crop() : GeometryProcess(crop_declaration()) {}

  protected:
    [[nodiscard]] std::optional<std::string>
    check_combination(const ParameterSet& parameters) const override {
        if (parameters.choice("mode") != "fractions") {
            return std::nullopt;
        }
        // A little room for the rounding of decimal fractions such as 0.1 + 0.9.
        constexpr double room = 1e-9;
        if (parameters.real("relative_left") + parameters.real("relative_width") > 1.0 + room) {
            return "Crop: Left (fraction) plus Width (fraction) is more than 1, beyond the right "
                   "edge of the image.";
        }
        if (parameters.real("relative_top") + parameters.real("relative_height") > 1.0 + room) {
            return "Crop: Top (fraction) plus Height (fraction) is more than 1, beyond the bottom "
                   "edge of the image.";
        }
        return std::nullopt;
    }
};

} // namespace

std::unique_ptr<Process> make_crop() { return std::make_unique<Crop>(); }

} // namespace processes

namespace detail {

std::variant<GeometryPlan, std::string> crop_plan(const ParameterSet& parameters,
                                                  const ImageSize& size) {
    using namespace processes;
    const std::string& mode = parameters.choice("mode");
    if (mode == "fractions") {
        return fractions_plan(parameters, size);
    }
    if (mode == "margins") {
        return margins_plan(parameters.integer("margin_left"), parameters.integer("margin_top"),
                            parameters.integer("margin_right"), parameters.integer("margin_bottom"),
                            parameters, size, "the margins would");
    }
    if (mode == "canvas") {
        return canvas_plan(parameters, size);
    }
    if (mode == "turned") {
        return turned_plan(parameters, size);
    }
    return rectangle_plan(parameters, size);
}

} // namespace detail

} // namespace starbench
