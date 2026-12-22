// SPDX-License-Identifier: GPL-3.0-or-later

// The shared core of the geometric processes crop, rotate and resample (starbench/geometry.h):
// the parameters they have in common, the completion of a plan (whether it copies or
// interpolates, and with which kernel), and the step that carries a plan out on an image and its
// header. docs/architecture.md, section "Geometry", describes the method.

#pragma once

#include <starbench/geometry.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench::detail {

/// The choice "interpolation" with "auto" and every kernel, used under the condition.
[[nodiscard]] ParameterDeclaration
interpolation_parameter(std::optional<ParameterCondition> used_when, std::string help_condition);

/// The kernel the parameter "interpolation" chooses; nothing for "auto".
[[nodiscard]] std::optional<ResamplingKernel> chosen_kernel(const ParameterSet& parameters);

/// The parameters "fill", "fill_red", "fill_green" and "fill_blue" in the group "Fill":
/// what the pixels of the result that show no part of the image hold. where says when that
/// happens, for the help text, such as "where the turned image leaves the corners empty".
[[nodiscard]] std::vector<ParameterDeclaration> fill_parameters(const std::string& where);

/// The values of the fill parameters as GeometryPlan::fill holds them.
[[nodiscard]] std::array<float, 3> fill_of(const ParameterSet& parameters);

/// The values a document gives the fill parameters for masks and the selection
/// (ProcessDeclaration::mask_parameters): 0, so that the area an expansion adds is not covered
/// by a layer and not selected.
[[nodiscard]] std::vector<std::pair<std::string, ParameterValue>> fill_for_masks();

/// The largest width or height of a result, in pixels.
inline constexpr std::size_t largest_result_side = 1'000'000;

/// Completes a plan whose size and maps are set: the reductions along the image's axes, and the
/// method: copy where every pixel centre of the result comes from a pixel centre of the image,
/// else interpolate with the chosen kernel (the automatic one for nothing).
void finish_plan(GeometryPlan& plan, std::optional<ResamplingKernel> chosen);

/// The message for a result of the size that is larger than largest_result_side, or nothing.
[[nodiscard]] std::optional<std::string> result_size_problem(const std::string& label, double width,
                                                             double height);

/// The plans of the three processes for an image of the size, or the reason they do not fit it.
/// Defined in crop.cpp, rotate.cpp and resample.cpp; the parameters passed the check.
[[nodiscard]] std::variant<GeometryPlan, std::string> crop_plan(const ParameterSet& parameters,
                                                                const ImageSize& size);
[[nodiscard]] std::variant<GeometryPlan, std::string> rotate_plan(const ParameterSet& parameters,
                                                                  const ImageSize& size);
[[nodiscard]] std::variant<GeometryPlan, std::string> resample_plan(const ParameterSet& parameters,
                                                                    const ImageSize& size);

/// The plan for the image, or ProcessError with the message of the plan.
[[nodiscard]] GeometryPlan plan_for(const ParameterSet& parameters, const Image& image);

/// Carries the plan out: the samples of the result and its header (the astrometric solution,
/// the pixel size and binning keywords, the pattern of a colour filter array, the record of the
/// area all frames cover of starbench/common_area.h). Refuses with ProcessError raw data of a
/// colour filter array that the plan would interpolate or bin. label names the process in
/// messages.
[[nodiscard]] Image apply_geometry(const Image& input, const GeometryPlan& plan,
                                   const std::string& label, const ExecutionContext& context);

/// The header keywords of an image whose pixels the plan moves, as apply_geometry changes them:
/// the astrometric solution, the pixel size, pixel scale and binning keywords, and the record of
/// the area all frames cover; the pattern of a colour filter array is left as it is. width and
/// height are those of the image before the plan; label names the process in messages.
void move_header(ImageMetadata& metadata, std::size_t width, std::size_t height,
                 const GeometryPlan& plan, const std::string& label,
                 const ExecutionContext& context);

/// A geometric process: checks the size and computes through its plan.
class GeometryProcess : public Process {
  public:
    explicit GeometryProcess(ProcessDeclaration declaration) : Process(std::move(declaration)) {}

  protected:
    [[nodiscard]] std::optional<std::string> check_size(const ParameterSet& parameters,
                                                        const ImageSize& size) const override;
    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override;
};

/// The cosine and sine of an angle in degrees, exactly 0 and +-1 at multiples of 90 degrees.
[[nodiscard]] std::array<double, 2> cos_sin_degrees(double degrees);

/// The inverse of an invertible map.
[[nodiscard]] PixelMap inverse(const PixelMap& map);

} // namespace starbench::detail
