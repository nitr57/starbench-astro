// SPDX-License-Identifier: GPL-3.0-or-later

// The geometric processes crop, rotate and resample: what one of them does to an image of a
// given size, as a plan that the processes carry out, the tests check against and the program
// draws on the image. docs/methods/geometric-transforms.md describes the resampling and what
// happens to the header, docs/methods/interpolation.md the kernels and their choice.
//
// Pixel coordinates are those of starbench/world_coordinates.h: x to the right, y downwards, the
// pixel at column i and row j is the square from (i, j) to (i + 1, j + 1) and its value lies at
// its centre (i + 0.5, j + 0.5). The FITS pixel coordinates of the same point are x + 0.5 and
// y + 0.5 (the centre of the first pixel is 1, 1), so a map of these coordinates is the same map
// of FITS coordinates moved by half a pixel on both sides.

#pragma once

#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace starbench {

/// The kernels with which a geometric process computes new pixels. Their identifiers, the
/// options of the parameter "interpolation", are stable.
enum class ResamplingKernel {
    /// The sample of the pixel that contains the source point.
    nearest,
    /// The triangle (linear between the two nearest samples along each axis).
    bilinear,
    /// Keys' cubic convolution with a = -1/2 (the Catmull-Rom spline), limited to the range of
    /// its samples.
    bicubic,
    /// The cubic B-spline, which smooths: all weights positive, existing samples not kept.
    bspline,
    /// The cubic filter of Mitchell and Netravali with B = C = 1/3, limited to the range of its
    /// samples.
    mitchell,
    /// The Lanczos kernels of three and four lobes, limited to the range of their samples.
    lanczos3,
    lanczos4,
};

/// The stable identifier of a kernel, such as "lanczos3".
[[nodiscard]] std::string_view resampling_kernel_identifier(ResamplingKernel kernel) noexcept;

/// The name of a kernel for the user, such as "Lanczos-3".
[[nodiscard]] std::string_view resampling_kernel_name(ResamplingKernel kernel) noexcept;

/// The kernel the choice "auto" takes for a map that makes a pixel of the result
/// source_pixels_per_result_pixel pixels of the image wide (the largest along either axis of
/// the image): Mitchell-Netravali from 2 on (a reduction to half or less), Lanczos-3 below.
[[nodiscard]] ResamplingKernel automatic_kernel(double source_pixels_per_result_pixel) noexcept;

/// The reduction from 2 on (source pixels per result pixel) where "auto" changes to
/// Mitchell-Netravali.
inline constexpr double automatic_filter_reduction = 2.0;

/// An affine map of pixel positions: p' = matrix (x, y) + offset, with the matrix
/// [matrix[0] matrix[1]; matrix[2] matrix[3]].
struct PixelMap {
    std::array<double, 4> matrix{1.0, 0.0, 0.0, 1.0};
    PixelPosition offset;

    [[nodiscard]] PixelPosition operator()(const PixelPosition& point) const noexcept;

    friend bool operator==(const PixelMap&, const PixelMap&) = default;
};

/// How a geometric step computes the result.
enum class GeometryMethod {
    /// Every pixel centre of the result comes from a pixel centre of the image (or lies outside
    /// it): the samples are copied bit for bit, NaN payloads too. Crops by whole pixels, quarter
    /// turns, flips and their combinations.
    copy,
    /// Each pixel of the result is interpolated with the kernel at its source point.
    interpolate,
    /// Blocks of factor x factor pixels become one pixel by a statistic (integer reduction).
    bin,
    /// Each pixel becomes factor x factor pixels of its value (integer enlargement).
    replicate,
};

/// The statistic of an integer reduction.
enum class BinStatistic { average, median, minimum, maximum };

/// What a geometric process does to an image of a size.
struct GeometryPlan {
    /// The size of the result.
    std::size_t width = 0;
    std::size_t height = 0;
    /// Where a point of the image lands in the result, and back: to_source maps a point of the
    /// result to the point of the image it shows. The two are inverses of each other within
    /// rounding (exactly for copies).
    PixelMap to_result;
    PixelMap to_source;
    GeometryMethod method = GeometryMethod::copy;
    /// For interpolate: the kernel, the one "auto" chose if that was the choice.
    ResamplingKernel kernel = ResamplingKernel::lanczos3;
    /// For bin and replicate.
    std::size_t factor = 1;
    BinStatistic statistic = BinStatistic::average;
    /// The value of the pixels of the result whose source point lies outside the image: red (or
    /// grey), green and blue; a channel beyond the third takes the third. NaN for "no value".
    std::array<float, 3> fill{0.0F, 0.0F, 0.0F};
    /// Source pixels per pixel of the result along the image's x and y (for the widening of the
    /// kernel when reducing).
    double reduction_x = 1.0;
    double reduction_y = 1.0;

    /// The corners of the result as points of the image, to_source of (0, 0), (width, 0),
    /// (width, height) and (0, height): the outline a program draws on the image.
    [[nodiscard]] std::array<PixelPosition, 4> outline() const noexcept;
};

/// The plan of a geometric process (crop, rotate, resample) with these parameters for an image of
/// the size, or the message with which the process refuses that size. Throws ParameterError for
/// a set of another process, or one that fails its check.
[[nodiscard]] std::variant<GeometryPlan, std::string> geometry_plan(const ParameterSet& parameters,
                                                                    const ImageSize& size);

/// Whether the process is one of the geometric processes geometry_plan knows.
[[nodiscard]] bool is_geometry_process(std::string_view identifier) noexcept;

} // namespace starbench
