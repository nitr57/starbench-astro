// SPDX-License-Identifier: GPL-3.0-or-later

// The curve through the points of a point list parameter (PointListParameter), as a process
// computes it: for a user interface that draws the curve, and for anything else that needs its
// values without running the process.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_declaration.h>

#include <array>
#include <span>
#include <vector>

namespace starbench {

class ParameterSet;

/// The values of the curve through the points at each of the positions xs, in double precision.
///
/// The points must be a valid value of a point list parameter: at least one point, finite
/// coordinates, x strictly increasing; otherwise std::invalid_argument is thrown.
///
/// Every curve is that of the curves process, computed by the same code: the process maps a
/// sample v to this value at v, rounded once to a float. Left of the first point and right of
/// the last one, within 0 to 1, the curve is level at the first or last point's y; below 0 and
/// above 1 it continues with slope 1 from its values at 0 and 1. A single point gives a level line
/// at its y, two points the straight line between them, the same for every curve.
/// - PointCurve::monotone_cubic never leaves its points.
/// - PointCurve::akima_cubic and PointCurve::natural_cubic are limited to 0 to 1 (or to the
///   lowest and highest y of the points, where they lie beyond), so that a swing beyond a point is
///   cut there.
/// - PointCurve::straight joins neighbouring points with straight lines.
///
/// A NaN position gives NaN.
[[nodiscard]] std::vector<double> point_curve_values(PointCurve curve, const PointList& points,
                                                     std::span<const double> xs);

/// The curve the process joins the points of a point list parameter with, under these values:
/// that of the chosen option of PointListParameter::curve_choice, or PointListParameter::curve
/// for a parameter without a choice. Throws std::invalid_argument if the parameter is no point
/// list parameter or the chosen option has no curve, and ParameterError if the choice names no
/// choice parameter of the set.
[[nodiscard]] PointCurve point_curve_of(const ParameterDeclaration& parameter,
                                        const ParameterSet& parameters);

/// What x stands for under these values: the input of the chosen option of
/// PointListParameter::input_choice, or PointListParameter::input for a parameter without a
/// choice. Throws as point_curve_of does.
[[nodiscard]] PointInput point_input_of(const ParameterDeclaration& parameter,
                                        const ParameterSet& parameters);

/// The x of the curve at every pixel of the image, as an image of its width and height, computed
/// as the process curves computes it and rounded once to a float: for PointInput::samples the
/// image itself; for the others one channel (the luminance, L* / 100, C*ab / 200,
/// 0.5 + a* / 256, 0.5 + b* / 256, the HSV hue or saturation, the relative chroma, or the
/// channel) for an image of three channels (three or more for a channel), and for other images
/// the samples of every channel (L* / 100 of each sample as a grey for the lightness) or, for the
/// inputs that need colour (chroma, a*, b*, hue, saturation, relative chroma), an empty image.
/// Pixels with a sample that is not finite have none of the values of a pixel as a whole: NaN;
/// so has a grey for the hue, a pixel with a sample below 0 for the hue and the saturation, and
/// a pixel whose luminance is not between 0 and 1 for the relative chroma. Runs on the threads
/// the context allows.
[[nodiscard]] Image point_input_image(PointInput input, const Image& image,
                                      const ExecutionContext& context = {});

/// The same for the samples of one pixel (one per channel): one value per channel of the
/// result of point_input_image, in double precision.
[[nodiscard]] std::vector<double> point_inputs(PointInput input, std::span<const float> pixel);

/// The colours that stand for the positions xs on the axis of the input, as sRGB-encoded samples
/// (red, green, blue) from 0 to 1, for a strip a user interface draws along the axis: for
/// PointInput::hue the HSV hue at a saturation and value that read well, for PointInput::lab_a
/// and PointInput::lab_b the colour of that a* or b* at the lightness L* = 60 with the other axis
/// 0, with only as much chroma as the range 0 to 1 holds. Empty for every other input, which
/// has no strip.
[[nodiscard]] std::vector<std::array<float, 3>> point_input_colours(PointInput input,
                                                                    std::span<const double> xs);

} // namespace starbench
