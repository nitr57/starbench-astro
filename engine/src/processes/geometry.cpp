// SPDX-License-Identifier: GPL-3.0-or-later

// The shared core of the geometric processes crop, rotate and resample (geometry_core.h,
// starbench/geometry.h).
//
// Resampling. A result pixel (i, j) shows the point q = to_source(i + 0.5, j + 0.5) of the image,
// in the coordinates of starbench/geometry.h (pixel centres at half-integers; the FITS
// coordinates of a point are these plus 0.5). Inverse mapping: each result pixel is computed from
// the image alone, in double precision, and rounded once to 32-bit floating point; the light the
// clamp changes is then given back in a second pass, summed in a fixed order (Ringing below), so
// the result does not depend on the number of threads.
// - copy: when the map takes every pixel centre to a pixel centre (its matrix holds only 0 and
//   +-1, one non-zero entry per row, and the centre of the first pixel lands on a centre), the
//   sample is copied, bit for bit.
// - interpolate: the kernel is separable along the image's axes: column k gets the weight
//   w((k - x) / fx), row l the weight w((l - y) / fy), with x = q.x - 0.5, y = q.y - 0.5, each set
//   of weights divided by its sum. fx and fy widen the kernel where the map reduces the image:
//   fx = max(1, |row 1 of the matrix of to_source|), the number of image pixels along x that one
//   result pixel spans (fy alike), so that the kernel averages over the footprint of the result
//   pixel instead of skipping samples (P. S. Heckbert, "Fundamentals of Texture Mapping and Image
//   Warping", Master's thesis, UC Berkeley, 1989: the resampling filter as the reconstruction
//   filter convolved with the prefilter, approximated by the reconstruction filter scaled to the
//   footprint). Without reduction fx = fy = 1 and the kernel interpolates. For maps that do not
//   turn the image (resampling, crops), the weights of every column and every row are computed
//   once; for turned maps once per pixel.
//   Kernels (t in units of the widened pixel):
//     bilinear       1 - |t| (|t| < 1);
//     bicubic        Keys' cubic convolution with a = -1/2 (R. G. Keys, "Cubic convolution
//                    interpolation for digital image processing", IEEE Trans. ASSP 29 (1981)
//                    1153-1160), which is also the Catmull-Rom spline;
//     bspline        the cubic B-spline, (4 - 6t^2 + 3|t|^3) / 6 and (2 - |t|)^3 / 6: the filter
//                    of Mitchell and Netravali (next) with B = 1 and C = 0;
//     mitchell       the cubic filter of D. P. Mitchell and A. N. Netravali, "Reconstruction
//                    filters in computer graphics", Computer Graphics 22(4) (SIGGRAPH 88),
//                    221-228, with B = C = 1/3, the pair they recommend;
//     lanczos3/4     sinc(t) sinc(t / n) for |t| < n (C. E. Duchon, "Lanczos filtering in one
//                    and two dimensions", J. Appl. Meteorology 18 (1979) 1016-1022; K. Turkowski,
//                    "Filters for common resampling tasks", Graphics Gems, 1990, 147-165).
//   Samples beyond the image's edge repeat its edge pixel (clamp to edge). A result pixel whose
//   source point lies outside the image (outside 0 <= q.x < width, 0 <= q.y < height) takes the
//   fill instead: the image is never blended with the fill.
//   Ringing: bicubic, mitchell and the Lanczos kernels have negative lobes and overshoot next to
//   a star; their result is limited to the range of the finite samples with a non-zero weight,
//   and the light that changes is given back to the result pixels near by, the compensated
//   clamp of starbench/layer_transform.h (sampling/clamped_light.h), with the reach taken from
//   the widened kernel under the map. Pixels outside the image are NaN until the light is given
//   back and take the fill afterwards, so that they take no light. Bilinear and bspline have
//   positive weights.
//   Special samples: a sample that is NaN or infinite counts as unknown, as registration treats
//   it (sampling/interpolation.h, interpolate_known): the result is NaN where the pixel that
//   contains the source point is not finite, and elsewhere the finite samples are renormalised,
//   so that a region without value does not grow by the reach of the kernel.
// - bin: the statistic of the finite samples of each block of factor x factor pixels (the
//   remainder at the right and bottom edges is left out); NaN for a block without one. The
//   average sums in double precision; the median of an even number of samples is the mean of
//   the middle two.
// - replicate: every pixel becomes factor x factor copies of itself, bit for bit.
//
// The header. The astrometric solution moves with the pixels (to_result): a map that only moves
// the image shifts CRPIX1 and CRPIX2 at the keyword level, as crop always did, so that any
// projection keeps working; any other map transforms a solution that read_world_coordinates
// reads exactly with with_pixels_moved (the linear part and the SIP polynomials, starbench/
// world_coordinates.h), and removes world coordinates it cannot read, with a message. Pixel size
// keywords (XPIXSZ, YPIXSZ, PIXSIZE1, PIXSIZE2) follow the size of a result pixel in image pixels
// along their axis, the pixel scale keywords (PIXSCALE, SCALE) follow it where it is the same
// along both axes and are removed otherwise; XBINNING and YBINNING are multiplied by the factor
// of an integer reduction. The pattern of a colour filter array (BAYERPAT) is moved with a copy
// and written without offsets (XBAYROFF, YBAYROFF removed) where it changes; raw data of a
// colour filter array is never interpolated, binned or replicated. The record of the area all
// frames cover (CAREAX and the others, starbench/common_area.h) moves with a map that keeps rows
// and columns upright and is removed by any other.

#include "processes/geometry_core.h"

#include "process/parallel.h"
#include "sampling/clamped_light.h"
#include "sampling/interpolation.h"

#include <starbench/colour_filter_array.h>
#include <starbench/common_area.h>
#include <starbench/flux_scale.h>
#include <starbench/geometry.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

struct KernelName {
    ResamplingKernel kernel;
    std::string_view identifier;
    std::string_view name;
};

constexpr std::array<KernelName, 7> kernel_names{{
    {ResamplingKernel::nearest, "nearest", "Nearest neighbour"},
    {ResamplingKernel::bilinear, "bilinear", "Bilinear"},
    {ResamplingKernel::bicubic, "bicubic", "Bicubic"},
    {ResamplingKernel::bspline, "bspline", "Cubic B-spline"},
    {ResamplingKernel::mitchell, "mitchell", "Mitchell-Netravali"},
    {ResamplingKernel::lanczos3, "lanczos3", "Lanczos-3"},
    {ResamplingKernel::lanczos4, "lanczos4", "Lanczos-4"},
}};

} // namespace

std::string_view resampling_kernel_identifier(ResamplingKernel kernel) noexcept {
    for (const KernelName& entry : kernel_names) {
        if (entry.kernel == kernel) {
            return entry.identifier;
        }
    }
    return {};
}

std::string_view resampling_kernel_name(ResamplingKernel kernel) noexcept {
    for (const KernelName& entry : kernel_names) {
        if (entry.kernel == kernel) {
            return entry.name;
        }
    }
    return {};
}

ResamplingKernel automatic_kernel(double source_pixels_per_result_pixel) noexcept {
    return source_pixels_per_result_pixel >= automatic_filter_reduction
               ? ResamplingKernel::mitchell
               : ResamplingKernel::lanczos3;
}

PixelPosition PixelMap::operator()(const PixelPosition& point) const noexcept {
    return PixelPosition{matrix[0] * point.x + matrix[1] * point.y + offset.x,
                         matrix[2] * point.x + matrix[3] * point.y + offset.y};
}

std::array<PixelPosition, 4> GeometryPlan::outline() const noexcept {
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    return {to_source({0.0, 0.0}), to_source({w, 0.0}), to_source({w, h}), to_source({0.0, h})};
}

bool is_geometry_process(std::string_view identifier) noexcept {
    return identifier == "crop" || identifier == "rotate" || identifier == "resample";
}

std::variant<GeometryPlan, std::string> geometry_plan(const ParameterSet& parameters,
                                                      const ImageSize& size) {
    const std::string& identifier = parameters.declaration().identifier;
    const Process* process = find_process(identifier);
    if (process == nullptr || !is_geometry_process(identifier)) {
        throw ParameterError("geometry_plan: " + identifier + " is not a geometric process");
    }
    if (const auto problem = process->check(parameters)) {
        throw ParameterError(*problem);
    }
    if (identifier == "crop") {
        return detail::crop_plan(parameters, size);
    }
    if (identifier == "rotate") {
        return detail::rotate_plan(parameters, size);
    }
    return detail::resample_plan(parameters, size);
}

namespace detail {

namespace {

// --- Parameters ------------------------------------------------------------------------------

ChoiceOption kernel_option(ResamplingKernel kernel, std::string help) {
    return ChoiceOption{.identifier = std::string(resampling_kernel_identifier(kernel)),
                        .label = std::string(resampling_kernel_name(kernel)),
                        .help = std::move(help)};
}

} // namespace

ParameterDeclaration interpolation_parameter(std::optional<ParameterCondition> used_when,
                                             std::string help_condition) {
    std::vector<ChoiceOption> options{
        ChoiceOption{
            .identifier = "auto",
            .label = "Automatic",
            .help = "Lanczos-3, the sharpest, where the image keeps its scale, is enlarged or "
                    "reduced a little; Mitchell-Netravali where it is reduced to half its size "
                    "or less, which keeps the noise from turning into coarse grain."},
        kernel_option(ResamplingKernel::nearest,
                      "Takes the value of the nearest pixel unchanged: no new values, but "
                      "jagged edges, and stars that shift by up to half a pixel."),
        kernel_option(ResamplingKernel::bilinear,
                      "Mixes the four nearest pixels: smooth, a little soft, never overshoots."),
        kernel_option(ResamplingKernel::bicubic,
                      "Keys' cubic convolution (Catmull-Rom): sharper than bilinear; held within "
                      "the range of its pixels so that no dark rings appear around stars."),
        kernel_option(ResamplingKernel::bspline,
                      "The cubic B-spline: very smooth and free of rings, but softens stars and "
                      "noise noticeably; it does not keep the values of existing pixels."),
        kernel_option(ResamplingKernel::mitchell,
                      "The cubic filter of Mitchell and Netravali: a balance of sharpness and "
                      "smoothness, good for strong reductions."),
        kernel_option(ResamplingKernel::lanczos3,
                      "Three-lobed Lanczos: keeps stars and fine detail sharpest; held within "
                      "the range of its pixels so that no dark rings appear around stars."),
        kernel_option(ResamplingKernel::lanczos4,
                      "Four-lobed Lanczos: a little sharper still and slower than Lanczos-3, "
                      "held within the range of its pixels in the same way."),
    };
    return ParameterDeclaration{
        .identifier = "interpolation",
        .label = "Interpolation",
        .help = "How the new pixels are computed from the pixels of the image" + help_condition +
                ". When the image is reduced, every method but Nearest neighbour averages over the "
                "pixels that one new pixel covers, so that fine detail and noise do not alias. "
                "Crops by whole pixels, quarter turns and mirror images copy the pixels exactly "
                "whatever is chosen.",
        .kind = ChoiceParameter{.options = std::move(options), .default_value = "auto"},
        .advanced = false,
        .used_when = std::move(used_when),
    };
}

std::optional<ResamplingKernel> chosen_kernel(const ParameterSet& parameters) {
    const std::string& choice = parameters.choice("interpolation");
    for (const KernelName& entry : kernel_names) {
        if (entry.identifier == choice) {
            return entry.kernel;
        }
    }
    return std::nullopt;
}

std::vector<ParameterDeclaration> fill_parameters(const std::string& where) {
    const auto value = [](std::string identifier, std::string label, std::string help) {
        return ParameterDeclaration{
            .identifier = std::move(identifier),
            .label = std::move(label),
            .help = std::move(help),
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 3},
            .advanced = false,
            .used_when = ParameterCondition{.parameter = "fill", .options = {"value"}},
            .group = "Fill",
        };
    };
    return {
        ParameterDeclaration{
            .identifier = "fill",
            .label = "Fill with",
            .help = "What the pixels hold " + where +
                    ". In an image with layers, masks and the selection get 0 there, so that "
                    "layers above the bottom one leave it to the bottom layer and it is not "
                    "selected.",
            .kind =
                ChoiceParameter{
                    .options = {ChoiceOption{.identifier = "zero",
                                             .label = "Black",
                                             .help = "0 in every channel."},
                                ChoiceOption{.identifier = "value",
                                             .label = "Colour",
                                             .help = "The values of Red, Green and Blue below; "
                                                     "an image of one channel takes Red."},
                                ChoiceOption{.identifier = "none",
                                             .label = "No value",
                                             .help =
                                                 "Pixels without a value (NaN), which statistics, "
                                                 "stretches and integration leave out, as the "
                                                 "borders of registered frames."}},
                    .default_value = "zero"},
            .advanced = false,
            .group = "Fill",
        },
        value("fill_red", "Red",
              "The value of the first channel (the only one of a grey image) "
              "where the image is filled, from 0 to 1."),
        value("fill_green", "Green", "The value of the second channel where the image is filled."),
        value("fill_blue", "Blue",
              "The value of the third channel (and of any further one) where the image is "
              "filled."),
    };
}

std::array<float, 3> fill_of(const ParameterSet& parameters) {
    const std::string& fill = parameters.choice("fill");
    if (fill == "none") {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        return {nan, nan, nan};
    }
    if (fill == "value") {
        return {static_cast<float>(parameters.real("fill_red")),
                static_cast<float>(parameters.real("fill_green")),
                static_cast<float>(parameters.real("fill_blue"))};
    }
    return {0.0F, 0.0F, 0.0F};
}

std::vector<std::pair<std::string, ParameterValue>> fill_for_masks() {
    return {{"fill", ParameterValue{std::string("zero")}}};
}

namespace {

/// A size in pixels for a message: the whole number below it.
std::string size_number(double value) {
    if (!std::isfinite(value) || std::abs(value) >= 1e15) {
        return "more than " + std::to_string(largest_result_side);
    }
    return std::to_string(static_cast<std::int64_t>(std::floor(value)));
}

} // namespace

std::optional<std::string> result_size_problem(const std::string& label, double width,
                                               double height) {
    const auto largest = static_cast<double>(largest_result_side);
    if (!(width <= largest && height <= largest)) {
        return label + ": the result would be " + size_number(width) + " x " + size_number(height) +
               " pixels, larger than " + std::to_string(largest_result_side) + " pixels on a side.";
    }
    if (!(width >= 1.0 && height >= 1.0)) {
        return label + ": the result would have no pixels.";
    }
    return std::nullopt;
}

namespace {

/// Whether the value is +1 or -1 exactly.
bool unit(double value) { return value == 1.0 || value == -1.0; }

/// Whether the matrix takes pixel centres to pixel centres up to the offset: entries 0 and +-1,
/// one non-zero per row and column.
bool permutation(const std::array<double, 4>& m) {
    const bool straight = unit(m[0]) && unit(m[3]) && m[1] == 0.0 && m[2] == 0.0;
    const bool crossed = unit(m[1]) && unit(m[2]) && m[0] == 0.0 && m[3] == 0.0;
    return straight || crossed;
}

/// The index of the pixel whose centre the first result pixel's centre maps to, if it is a
/// centre; for a permutation matrix.
std::optional<std::array<std::int64_t, 2>> first_source_index(const PixelMap& map) {
    const PixelPosition q = map({0.5, 0.5});
    const double x = q.x - 0.5;
    const double y = q.y - 0.5;
    if (x != std::floor(x) || y != std::floor(y) || std::abs(x) > 4.0e15 || std::abs(y) > 4.0e15) {
        return std::nullopt;
    }
    return std::array<std::int64_t, 2>{static_cast<std::int64_t>(x), static_cast<std::int64_t>(y)};
}

} // namespace

void finish_plan(GeometryPlan& plan, std::optional<ResamplingKernel> chosen) {
    const auto& m = plan.to_source.matrix;
    plan.reduction_x = std::hypot(m[0], m[1]);
    plan.reduction_y = std::hypot(m[2], m[3]);
    if (permutation(m) && first_source_index(plan.to_source)) {
        plan.method = GeometryMethod::copy;
        return;
    }
    plan.method = GeometryMethod::interpolate;
    plan.kernel = chosen ? *chosen : automatic_kernel(std::max(plan.reduction_x, plan.reduction_y));
}

std::optional<std::string> GeometryProcess::check_size(const ParameterSet& parameters,
                                                       const ImageSize& size) const {
    auto plan = geometry_plan(parameters, size);
    if (auto* problem = std::get_if<std::string>(&plan)) {
        return std::move(*problem);
    }
    return std::nullopt;
}

Image GeometryProcess::compute(const Image& input, const ParameterSet& parameters,
                               const ExecutionContext& context) const {
    return apply_geometry(input, plan_for(parameters, input), declaration().label, context);
}

std::array<double, 2> cos_sin_degrees(double degrees) {
    const double turns = degrees / 90.0;
    if (turns == std::floor(turns) && std::abs(turns) < 1e9) {
        const auto quarter = ((static_cast<std::int64_t>(turns) % 4) + 4) % 4;
        constexpr std::array<std::array<double, 2>, 4> exact{
            {{1.0, 0.0}, {0.0, 1.0}, {-1.0, 0.0}, {0.0, -1.0}}};
        return exact[static_cast<std::size_t>(quarter)];
    }
    const double radians = degrees * std::numbers::pi / 180.0;
    return {std::cos(radians), std::sin(radians)};
}

PixelMap inverse(const PixelMap& map) {
    const auto& m = map.matrix;
    const double determinant = m[0] * m[3] - m[1] * m[2];
    PixelMap result;
    result.matrix = {m[3] / determinant, -m[1] / determinant, -m[2] / determinant,
                     m[0] / determinant};
    const auto& r = result.matrix;
    result.offset = {-(r[0] * map.offset.x + r[1] * map.offset.y),
                     -(r[2] * map.offset.x + r[3] * map.offset.y)};
    return result;
}

GeometryPlan plan_for(const ParameterSet& parameters, const Image& image) {
    auto plan =
        geometry_plan(parameters, ImageSize{image.width(), image.height(), image.channels()});
    if (auto* problem = std::get_if<std::string>(&plan)) {
        throw ProcessError(*problem);
    }
    return std::get<GeometryPlan>(std::move(plan));
}

namespace {

// --- Kernels ---------------------------------------------------------------------------------

double kernel_radius(ResamplingKernel kernel) {
    switch (kernel) {
    case ResamplingKernel::nearest:
    case ResamplingKernel::bilinear:
        return 1.0;
    case ResamplingKernel::bicubic:
    case ResamplingKernel::bspline:
    case ResamplingKernel::mitchell:
        return 2.0;
    case ResamplingKernel::lanczos3:
        return 3.0;
    case ResamplingKernel::lanczos4:
        return 4.0;
    }
    return 1.0;
}

double lanczos(double a, double lobes) {
    if (a >= lobes) {
        return 0.0;
    }
    if (a == 0.0) {
        return 1.0;
    }
    if (a == std::floor(a)) {
        // sin(pi t) is 0 at whole numbers; computed it would be a tiny number.
        return 0.0;
    }
    const double x = std::numbers::pi * a;
    return lobes * std::sin(x) * std::sin(x / lobes) / (x * x);
}

double kernel_weight(ResamplingKernel kernel, double t) {
    const double a = std::abs(t);
    switch (kernel) {
    case ResamplingKernel::nearest:
        return a < 0.5 ? 1.0 : 0.0;
    case ResamplingKernel::bilinear:
        return a < 1.0 ? 1.0 - a : 0.0;
    case ResamplingKernel::bicubic:
        if (a <= 1.0) {
            return (1.5 * a - 2.5) * a * a + 1.0;
        }
        if (a < 2.0) {
            return ((-0.5 * a + 2.5) * a - 4.0) * a + 2.0;
        }
        return 0.0;
    case ResamplingKernel::bspline:
        // B = 1, C = 0 in the general form of Mitchell and Netravali (their equation 8).
        if (a < 1.0) {
            return (4.0 + a * a * (3.0 * a - 6.0)) / 6.0;
        }
        if (a < 2.0) {
            const double b = 2.0 - a;
            return b * b * b / 6.0;
        }
        return 0.0;
    case ResamplingKernel::mitchell:
        // B = C = 1/3 in the general form of Mitchell and Netravali (their equation 8).
        if (a < 1.0) {
            return (7.0 * a * a * a - 12.0 * a * a + 16.0 / 3.0) / 6.0;
        }
        if (a < 2.0) {
            return (-7.0 / 3.0 * a * a * a + 12.0 * a * a - 20.0 * a + 32.0 / 3.0) / 6.0;
        }
        return 0.0;
    case ResamplingKernel::lanczos3:
        return lanczos(a, 3.0);
    case ResamplingKernel::lanczos4:
        return lanczos(a, 4.0);
    }
    return 0.0;
}

bool clamps(ResamplingKernel kernel) {
    return kernel == ResamplingKernel::bicubic || kernel == ResamplingKernel::mitchell ||
           kernel == ResamplingKernel::lanczos3 || kernel == ResamplingKernel::lanczos4;
}

/// The taps along an axis of size samples for the source coordinate q, with the kernel widened
/// by widen; as axis_taps of sampling/interpolation.h for the kernels of this file.
void kernel_taps(ResamplingKernel kernel, double q, double widen, std::size_t size, Taps& taps) {
    taps.index.clear();
    taps.weight.clear();
    const auto last = static_cast<double>(size - 1);
    const auto clamped = [last](double i) {
        return static_cast<std::size_t>(std::clamp(i, 0.0, last));
    };
    const double position = q - 0.5;
    const double reach = kernel_radius(kernel) * widen;
    const double end = std::floor(position + reach);
    double sum = 0.0;
    for (double i = std::ceil(position - reach); i <= end; i += 1.0) {
        const double weight = kernel_weight(kernel, (i - position) / widen);
        if (weight == 0.0) {
            continue;
        }
        taps.index.push_back(clamped(i));
        taps.weight.push_back(weight);
        sum += weight;
    }
    if (taps.index.empty() || !(sum > 0.0)) {
        taps.index.assign(1, clamped(std::floor(q)));
        taps.weight.assign(1, 1.0);
        return;
    }
    for (double& weight : taps.weight) {
        weight /= sum;
    }
}

// --- Carrying a plan out ---------------------------------------------------------------------

/// Rows of the result per block of the parallel loop: about 64 thousand samples, depending only
/// on the width of the result.
std::size_t rows_per_block(std::size_t width) {
    return std::max<std::size_t>(1, 65536 / std::max<std::size_t>(1, width));
}

float fill_for(const GeometryPlan& plan, std::size_t channel) {
    return plan.fill[std::min<std::size_t>(channel, 2)];
}

void copy_samples(const Image& input, Image& output, const GeometryPlan& plan,
                  const ExecutionContext& context) {
    const auto& m = plan.to_source.matrix;
    const auto first = *first_source_index(plan.to_source);
    const auto a = static_cast<std::int64_t>(m[0]);
    const auto b = static_cast<std::int64_t>(m[1]);
    const auto c = static_cast<std::int64_t>(m[2]);
    const auto d = static_cast<std::int64_t>(m[3]);
    const auto source_width = static_cast<std::int64_t>(input.width());
    const auto source_height = static_cast<std::int64_t>(input.height());
    const std::size_t width = plan.width;
    const std::size_t channels = input.channels();
    parallel_for(
        plan.height, rows_per_block(width), context, [&](std::size_t begin, std::size_t end) {
            for (std::size_t j = begin; j < end; ++j) {
                const auto jj = static_cast<std::int64_t>(j);
                for (std::size_t i = 0; i < width; ++i) {
                    const auto ii = static_cast<std::int64_t>(i);
                    const std::int64_t x = first[0] + a * ii + b * jj;
                    const std::int64_t y = first[1] + c * ii + d * jj;
                    const bool inside = x >= 0 && x < source_width && y >= 0 && y < source_height;
                    const std::size_t target = j * width + i;
                    const auto source = static_cast<std::size_t>(inside ? y * source_width + x : 0);
                    for (std::size_t ch = 0; ch < channels; ++ch) {
                        output.plane(ch)[target] =
                            inside ? input.plane(ch)[source] : fill_for(plan, ch);
                    }
                }
            }
        });
}

void interpolate_samples(const Image& input, Image& output, const GeometryPlan& plan,
                         const ExecutionContext& context) {
    const auto& m = plan.to_source.matrix;
    const PixelPosition o = plan.to_source.offset;
    const std::size_t width = plan.width;
    const std::size_t source_width = input.width();
    const std::size_t source_height = input.height();
    const auto width_d = static_cast<double>(source_width);
    const auto height_d = static_cast<double>(source_height);
    const std::size_t channels = input.channels();
    const ResamplingKernel kernel = plan.kernel;
    const bool nearest = kernel == ResamplingKernel::nearest;
    const bool clamp = clamps(kernel);
    const double widen_x = nearest ? 1.0 : std::max(1.0, plan.reduction_x);
    const double widen_y = nearest ? 1.0 : std::max(1.0, plan.reduction_y);
    const bool straight = m[1] == 0.0 && m[2] == 0.0;

    // For a map that does not turn the image, the taps of each column and row once.
    std::vector<Taps> column_taps;
    std::vector<Taps> row_taps;
    if (straight && !nearest) {
        column_taps.resize(width);
        for (std::size_t i = 0; i < width; ++i) {
            const double qx = m[0] * (static_cast<double>(i) + 0.5) + o.x;
            if (qx >= 0.0 && qx < width_d) {
                kernel_taps(kernel, qx, widen_x, source_width, column_taps[i]);
            }
        }
        row_taps.resize(plan.height);
        for (std::size_t j = 0; j < plan.height; ++j) {
            const double qy = m[3] * (static_cast<double>(j) + 0.5) + o.y;
            if (qy >= 0.0 && qy < height_d) {
                kernel_taps(kernel, qy, widen_y, source_height, row_taps[j]);
            }
        }
    }

    // The light the clamp changes, given back after the first pass (sampling/clamped_light.h).
    // Until then the pixels whose source lies outside the image are NaN, so that they take no
    // part, and the fill comes afterwards. A mask or the selection of a document keeps the
    // plain clamp (ExecutionContext::mask): its values weigh, they are not light.
    std::optional<ClampedLight> clamped;
    if (clamp && !context.mask) {
        clamped.emplace(width, plan.height, channels);
    }
    const auto source_of = [&](std::size_t i, std::size_t j) {
        const double px = static_cast<double>(i) + 0.5;
        const double py = static_cast<double>(j) + 0.5;
        return std::array<double, 2>{m[0] * px + m[1] * py + o.x, m[2] * px + m[3] * py + o.y};
    };
    const auto inside = [&](const std::array<double, 2>& q) {
        return q[0] >= 0.0 && q[0] < width_d && q[1] >= 0.0 && q[1] < height_d;
    };

    parallel_for(
        plan.height, rows_per_block(width), clamped ? context.part(0.0, 0.95) : context,
        [&](std::size_t begin, std::size_t end) {
            Taps columns;
            Taps rows;
            for (std::size_t j = begin; j < end; ++j) {
                for (std::size_t i = 0; i < width; ++i) {
                    const auto [qx, qy] = source_of(i, j);
                    const std::size_t target = j * width + i;
                    if (!inside({qx, qy})) {
                        for (std::size_t ch = 0; ch < channels; ++ch) {
                            output.plane(ch)[target] = clamped
                                                           ? std::numeric_limits<float>::quiet_NaN()
                                                           : fill_for(plan, ch);
                        }
                        continue;
                    }
                    const auto nearest_column =
                        std::min(static_cast<std::size_t>(qx), source_width - 1);
                    const auto nearest_row =
                        std::min(static_cast<std::size_t>(qy), source_height - 1);
                    if (nearest) {
                        const std::size_t source = nearest_row * source_width + nearest_column;
                        for (std::size_t ch = 0; ch < channels; ++ch) {
                            output.plane(ch)[target] = input.plane(ch)[source];
                        }
                        continue;
                    }
                    const Taps* column = &columns;
                    const Taps* row = &rows;
                    if (straight) {
                        column = &column_taps[i];
                        row = &row_taps[j];
                    } else {
                        kernel_taps(kernel, qx, widen_x, source_width, columns);
                        kernel_taps(kernel, qy, widen_y, source_height, rows);
                    }
                    for (std::size_t ch = 0; ch < channels; ++ch) {
                        const float* plane = input.plane(ch).data();
                        if (!clamp) {
                            output.plane(ch)[target] = static_cast<float>(interpolate_known<false>(
                                plane, source_width, *column, *row, nearest_column, nearest_row));
                            continue;
                        }
                        std::array<double, 2> range{};
                        const double raw = interpolate_known<false, true>(
                            plane, source_width, *column, *row, nearest_column, nearest_row,
                            range.data());
                        const double value = std::clamp(raw, range[0], range[1]);
                        if (clamped) {
                            clamped->note(ch, j, i, raw, value, range[0]);
                        }
                        output.plane(ch)[target] = static_cast<float>(value);
                    }
                }
            }
        });
    if (!clamped) {
        return;
    }
    std::vector<float*> planes(channels);
    for (std::size_t ch = 0; ch < channels; ++ch) {
        planes[ch] = output.plane(ch).data();
    }
    clamped->give_back(
        planes, light_reach(kernel_radius(kernel), widen_x, widen_y, {m[0], m[1], m[2], m[3]}),
        context.part(0.95, 0.99));
    parallel_for(plan.height, rows_per_block(width), context.part(0.99, 1.0),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t j = begin; j < end; ++j) {
                         for (std::size_t i = 0; i < width; ++i) {
                             if (!inside(source_of(i, j))) {
                                 for (std::size_t ch = 0; ch < channels; ++ch) {
                                     planes[ch][j * width + i] = fill_for(plan, ch);
                                 }
                             }
                         }
                     }
                 });
}

void bin_samples(const Image& input, Image& output, const GeometryPlan& plan,
                 const ExecutionContext& context) {
    const std::size_t f = plan.factor;
    const std::size_t width = plan.width;
    const std::size_t source_width = input.width();
    const std::size_t channels = input.channels();
    parallel_for(
        plan.height, rows_per_block(width), context, [&](std::size_t begin, std::size_t end) {
            std::vector<double> values;
            values.reserve(f * f);
            for (std::size_t j = begin; j < end; ++j) {
                for (std::size_t i = 0; i < width; ++i) {
                    for (std::size_t ch = 0; ch < channels; ++ch) {
                        const float* plane = input.plane(ch).data();
                        values.clear();
                        for (std::size_t y = j * f; y < (j + 1) * f; ++y) {
                            for (std::size_t x = i * f; x < (i + 1) * f; ++x) {
                                const float sample = plane[y * source_width + x];
                                if (std::isfinite(sample)) {
                                    values.push_back(sample);
                                }
                            }
                        }
                        double result = std::numeric_limits<double>::quiet_NaN();
                        if (!values.empty()) {
                            switch (plan.statistic) {
                            case BinStatistic::average: {
                                double sum = 0.0;
                                for (const double value : values) {
                                    sum += value;
                                }
                                result = sum / static_cast<double>(values.size());
                                break;
                            }
                            case BinStatistic::median: {
                                const std::size_t half = values.size() / 2;
                                std::nth_element(values.begin(),
                                                 values.begin() + static_cast<std::ptrdiff_t>(half),
                                                 values.end());
                                result = values[half];
                                if (values.size() % 2 == 0) {
                                    const double below = *std::max_element(
                                        values.begin(),
                                        values.begin() + static_cast<std::ptrdiff_t>(half));
                                    result = (below + result) / 2.0;
                                }
                                break;
                            }
                            case BinStatistic::minimum:
                                result = *std::min_element(values.begin(), values.end());
                                break;
                            case BinStatistic::maximum:
                                result = *std::max_element(values.begin(), values.end());
                                break;
                            }
                        }
                        output.plane(ch)[j * width + i] = static_cast<float>(result);
                    }
                }
            }
        });
}

void replicate_samples(const Image& input, Image& output, const GeometryPlan& plan,
                       const ExecutionContext& context) {
    const std::size_t f = plan.factor;
    const std::size_t width = plan.width;
    const std::size_t source_width = input.width();
    const std::size_t channels = input.channels();
    parallel_for(plan.height, rows_per_block(width), context,
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t j = begin; j < end; ++j) {
                         for (std::size_t ch = 0; ch < channels; ++ch) {
                             const float* source = input.plane(ch).data() + (j / f) * source_width;
                             float* target = output.plane(ch).data() + j * width;
                             for (std::size_t i = 0; i < width; ++i) {
                                 target[i] = source[i / f];
                             }
                         }
                     }
                 });
}

// --- The header ------------------------------------------------------------------------------

HeaderKeyword* find(ImageMetadata& metadata, std::string_view name) {
    for (HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

void erase(ImageMetadata& metadata, std::string_view name) {
    std::erase_if(metadata.keywords,
                  [&](const HeaderKeyword& keyword) { return keyword.name == name; });
}

/// Adds shift to a numeric keyword; an integer stays an integer while the shift is whole.
void shift_keyword(HeaderKeyword& keyword, double shift) {
    if (shift == 0.0) {
        return;
    }
    if (auto* real = std::get_if<double>(&keyword.value)) {
        *real += shift;
    } else if (auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
        if (shift == std::floor(shift) && std::abs(shift) < 9.0e15) {
            *integer += static_cast<std::int64_t>(shift);
        } else {
            keyword.value = static_cast<double>(*integer) + shift;
        }
    }
}

/// Multiplies a numeric keyword by factor; an integer stays an integer for a whole factor.
void scale_keyword(HeaderKeyword& keyword, double factor) {
    if (factor == 1.0) {
        return;
    }
    if (auto* real = std::get_if<double>(&keyword.value)) {
        *real *= factor;
    } else if (auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
        if (factor == std::floor(factor) && std::abs(factor) < 1.0e9) {
            *integer *= static_cast<std::int64_t>(factor);
        } else {
            keyword.value = static_cast<double>(*integer) * factor;
        }
    }
}

bool numeric(const HeaderKeyword& keyword) {
    return std::holds_alternative<double>(keyword.value) ||
           std::holds_alternative<std::int64_t>(keyword.value);
}

void move_world_coordinates(ImageMetadata& metadata, const GeometryPlan& plan,
                            const std::string& label, const ExecutionContext& context) {
    const PixelMap& map = plan.to_result;
    if (map.matrix == std::array<double, 4>{1.0, 0.0, 0.0, 1.0}) {
        // A move: the reference pixel moves with the image, whatever the projection.
        for (HeaderKeyword& keyword : metadata.keywords) {
            if (keyword.name == "CRPIX1") {
                shift_keyword(keyword, map.offset.x);
            } else if (keyword.name == "CRPIX2") {
                shift_keyword(keyword, map.offset.y);
            }
        }
        return;
    }
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (reading.solution) {
        if (!reading.note.empty()) {
            context.report_caution(label + ": " + reading.note +
                                   ", and they are gone from the header of the result.");
        }
        write_world_coordinates(metadata,
                                with_pixels_moved(*reading.solution, map.matrix, map.offset));
        return;
    }
    const bool any = std::any_of(
        metadata.keywords.begin(), metadata.keywords.end(),
        [](const HeaderKeyword& keyword) { return is_world_coordinate_keyword(keyword.name); });
    if (any) {
        remove_world_coordinates(metadata);
        context.report_caution(
            label + " removed the world coordinates of the header" +
            (reading.problem.empty() ? std::string() : " (" + reading.problem + ")") +
            ", which it cannot move with the pixels; a wrong solution is worse "
            "than none. Solve the result again if it needs one.");
    }
}

/// Whether sides that shrink or grow by one number, each then rounded to a whole pixel, give the
/// result of the plan: the two ranges of numbers that round to its width and to its height have
/// one in common. along_x and along_y are the width and the height of a result pixel in image
/// pixels.
bool rounded_from_one_scale(const GeometryPlan& plan, double along_x, double along_y) {
    const double half_x = 0.5 / (along_x * static_cast<double>(plan.width));
    const double half_y = 0.5 / (along_y * static_cast<double>(plan.height));
    return std::abs(1.0 / along_x - 1.0 / along_y) <= half_x + half_y;
}

void scale_pixel_keywords(ImageMetadata& metadata, const GeometryPlan& plan,
                          const std::string& label, const ExecutionContext& context) {
    const auto& m = plan.to_source.matrix;
    // The width and the height of a result pixel in image pixels, and whether the axes swap.
    double along_x = 1.0;
    double along_y = 1.0;
    bool swapped = false;
    if (m[1] == 0.0 && m[2] == 0.0) {
        along_x = std::abs(m[0]);
        along_y = std::abs(m[3]);
    } else if (m[0] == 0.0 && m[3] == 0.0) {
        along_x = std::abs(m[2]);
        along_y = std::abs(m[1]);
        swapped = true;
    } else {
        along_x = along_y = std::sqrt(std::abs(m[0] * m[3] - m[1] * m[2]));
    }
    // XPIXSZ and PIXSIZE1 describe the image's x axis, YPIXSZ and PIXSIZE2 its y axis.
    const std::array<std::pair<std::string_view, std::string_view>, 2> pairs{
        {{"XPIXSZ", "YPIXSZ"}, {"PIXSIZE1", "PIXSIZE2"}}};
    for (const auto& [x_name, y_name] : pairs) {
        HeaderKeyword* x = find(metadata, x_name);
        HeaderKeyword* y = find(metadata, y_name);
        if (swapped && x != nullptr && y != nullptr && numeric(*x) && numeric(*y)) {
            std::swap(x->value, y->value);
        }
        if (x != nullptr) {
            scale_keyword(*x, swapped && y == nullptr ? along_y : along_x);
        }
        if (y != nullptr) {
            scale_keyword(*y, along_y);
        }
    }
    // The side of a square of a result pixel's area, in image pixels.
    const double side = along_x == along_y ? along_x : std::sqrt(along_x * along_y);
    rescale_flux_scale(metadata, side);
    // Pixels that differ from squares only because both sides are whole numbers of pixels still
    // have one pixel scale, the mean of the two.
    const bool one_scale = std::abs(along_x - along_y) <= 1e-12 * std::max(along_x, along_y) ||
                           rounded_from_one_scale(plan, along_x, along_y);
    for (const std::string_view name : {std::string_view("PIXSCALE"), std::string_view("SCALE")}) {
        HeaderKeyword* keyword = find(metadata, name);
        if (keyword == nullptr || !numeric(*keyword)) {
            continue;
        }
        if (one_scale) {
            scale_keyword(*keyword, side);
        } else {
            erase(metadata, name);
            context.report_caution(label + " removed " + std::string(name) +
                                   ": the pixels of the result are not square, so one pixel "
                                   "scale no longer describes them.");
        }
    }
    if (plan.method == GeometryMethod::bin) {
        for (const std::string_view name :
             {std::string_view("XBINNING"), std::string_view("YBINNING")}) {
            if (HeaderKeyword* keyword = find(metadata, name); keyword != nullptr) {
                scale_keyword(*keyword, static_cast<double>(plan.factor));
            }
        }
    }
}

std::int64_t parity(std::int64_t value) { return ((value % 2) + 2) % 2; }

/// For raw data of a colour filter array: refuses what would mix its colours, and moves the
/// pattern with a copy.
void follow_colour_filter_array(const Image& input, ImageMetadata& metadata,
                                const GeometryPlan& plan, const std::string& label,
                                const ExecutionContext& context) {
    const CfaReading cfa = read_cfa_pattern(input.metadata(), input.channels(), input.height());
    if (!cfa.pattern && !cfa.unrecognised) {
        return;
    }
    const std::string named = cfa.pattern ? "BAYERPAT " + cfa.pattern->text() : "BAYERPAT";
    if (plan.method != GeometryMethod::copy) {
        throw ProcessError(
            label + ": the image is raw data of a colour filter array (" + named +
            "), whose neighbouring pixels saw different colours; " +
            (plan.method == GeometryMethod::interpolate ? "interpolating" : "combining") +
            " them would mix the colours. Debayer it first, or crop, mirror or turn it by "
            "quarter turns, which keep the pattern.");
    }
    const auto first = *first_source_index(plan.to_source);
    if (!cfa.pattern) {
        const bool unmoved = plan.to_source.matrix == std::array<double, 4>{1.0, 0.0, 0.0, 1.0} &&
                             first[0] == 0 && first[1] == 0;
        if (!unmoved) {
            throw ProcessError(label + ": the image is raw data of a colour filter array whose "
                                       "pattern (BAYERPAT) is not a Bayer pattern of 2 x 2 "
                                       "pixels; Starbench cannot move that pattern with the "
                                       "pixels. Crop only at the right and bottom edges, or "
                                       "debayer it first.");
        }
        return;
    }
    const auto& m = plan.to_source.matrix;
    CfaPattern moved;
    for (std::int64_t y = 0; y < 2; ++y) {
        for (std::int64_t x = 0; x < 2; ++x) {
            const std::int64_t sx = first[0] + static_cast<std::int64_t>(m[0]) * x +
                                    static_cast<std::int64_t>(m[1]) * y;
            const std::int64_t sy = first[1] + static_cast<std::int64_t>(m[2]) * x +
                                    static_cast<std::int64_t>(m[3]) * y;
            moved.colours[CfaPattern::place(static_cast<std::size_t>(x),
                                            static_cast<std::size_t>(y))] =
                cfa.pattern->colours[CfaPattern::place(static_cast<std::size_t>(parity(sx)),
                                                       static_cast<std::size_t>(parity(sy)))];
        }
    }
    const bool offsets =
        find(metadata, "XBAYROFF") != nullptr || find(metadata, "YBAYROFF") != nullptr;
    if (moved == *cfa.pattern) {
        return;
    }
    HeaderKeyword* bayer = find(metadata, "BAYERPAT");
    bayer->value = moved.text();
    if (offsets) {
        erase(metadata, "XBAYROFF");
        erase(metadata, "YBAYROFF");
    }
    context.report_message(label +
                           " moved the pattern of the colour filter array with the "
                           "pixels: BAYERPAT is now " +
                           moved.text() + ".");
}

} // namespace

void move_header(ImageMetadata& metadata, std::size_t width, std::size_t height,
                 const GeometryPlan& plan, const std::string& label,
                 const ExecutionContext& context) {
    move_world_coordinates(metadata, plan, label, context);
    scale_pixel_keywords(metadata, plan, label, context);
    move_common_area(metadata, width, height, plan);
}

Image apply_geometry(const Image& input, const GeometryPlan& plan, const std::string& label,
                     const ExecutionContext& context) {
    ImageMetadata metadata = input.metadata();
    follow_colour_filter_array(input, metadata, plan, label, context);
    // Every sample is written below.
    Image output = Image::uninitialized(plan.width, plan.height, input.channels());
    switch (plan.method) {
    case GeometryMethod::copy:
        copy_samples(input, output, plan, context);
        break;
    case GeometryMethod::interpolate:
        interpolate_samples(input, output, plan, context);
        break;
    case GeometryMethod::bin:
        bin_samples(input, output, plan, context);
        break;
    case GeometryMethod::replicate:
        replicate_samples(input, output, plan, context);
        break;
    }
    move_world_coordinates(metadata, plan, label, context);
    scale_pixel_keywords(metadata, plan, label, context);
    move_common_area(metadata, input.width(), input.height(), plan);
    output.metadata() = std::move(metadata);
    return output;
}

} // namespace detail

} // namespace starbench
