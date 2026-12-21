// SPDX-License-Identifier: GPL-3.0-or-later

// The kernels of the process Convolution (processes/convolution.cpp): built from a shape, read
// from a matrix written as text, or taken from an image. kernels_for is the one place that turns
// a parameter set into the kernels the computation uses, so that whatever shows a kernel shows
// the one that is computed with.
//
// Shape. The weight at the centre of the pixel (x, y) from the kernel's centre, with x to the
// right and y down, after turning into the kernel's axes (u along the long axis, which lies at
// Rotation anticlockwise from the horizontal as the image is shown, v across it):
//
//     u = x cos a - y sin a,   v = x sin a + y cos a,
//     d = sqrt((u / s)^2 + (v / t)^2),   s = radius,   t = max(radius * aspect ratio, 0.3),
//     w = exp(-d^k / k),                 k = shape.
//
// This is the generalised normal distribution (S. Nadarajah, "A generalized normal
// distribution", Journal of Applied Statistics 32 (2005), 685-694) in two dimensions with
// elliptical contours; k = 2 is the Gaussian of standard deviation radius, a smaller k a peak with
// wide wings, a larger one a flat top with a steep edge. For k = 2 the reach is 4 radii, as in
// gaussian_kernel (multiscale/plane_filters.h). For another k it leaves out the same share of
// the weight in the plane as 4 standard deviations leave out of a two-dimensional Gaussian,
// exp(-8): in the elliptical coordinates the weight beyond d = D is the share Q(2 / k, D^k / k)
// of the whole (substituting r = d^k / k in the integral of w over the plane, 2 pi d dd), Q the
// regularised upper incomplete gamma function, so D = (k T)^(1 / k) with Q(2 / k, T) = exp(-8)
// (shape_reach_radii). The kernel holds every pixel of the axis-parallel rectangle around the
// ellipse d <= D, so that with k = 2 and an aspect ratio of 1 it is the product of two of the
// one-dimensional kernels of gaussian_kernel. The narrow axis is held at 0.3 pixels at least, so
// that a preview on a reduced copy, which divides the radius, is not refused where the full image
// is accepted.
//
// Matrix. One row of the kernel per line or per part between semicolons; the numbers of a row
// separated by spaces, tabs, or a comma followed by a space or tab. Rows and columns are each an
// odd number from 1 to 15, every row as long as the first. Numbers are written in the C locale
// ('.' as the decimal separator); a comma between two digits is refused with a word on the
// decimal point, so that "0,5" is not read as 0 and 5. The centre is the middle weight.
//
// Image. A kernel of one channel serves every channel of the image; one with the image's
// channels gives each channel its own. At most 2049 x 2049 pixels, every sample finite. Remove
// background subtracts from each channel the median of its outermost ring of pixels, the sky
// around a star cut out of an exposure; what is left below 0 stays. The centre is the pixel
// (floor(w / 2), floor(h / 2)), or with Centroid the centroid of the samples (of the sum of the
// channels, so that colours do not shift against each other) of at least half the largest one,
// weighted by their values and rounded to the nearest pixel. The kernel may reach at most 1024
// pixels from its centre in each direction.
//
// Keep brightness divides the weights by their sum S, unless |S| <= 1e-6 times the sum of their
// magnitudes: such a sum counts as 0 (a high-pass or edge filter), and the weights stay as they
// are. An image kernel with Keep brightness must have a sum above that.

#pragma once

#include "multiscale/convolution_2d.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace starbench::detail::convolution {

/// The most rows and columns of a matrix.
inline constexpr std::size_t largest_matrix_side = 15;

/// The largest width and height of a kernel image.
inline constexpr std::size_t largest_kernel_image_side = 2 * largest_kernel_reach + 1;

/// The narrow axis of a shape is at least this many pixels.
inline constexpr double narrowest_axis = 0.3;

/// A sum of weights at most this share of the sum of their magnitudes counts as 0.
inline constexpr double zero_sum_share = 1e-6;

/// A matrix read from its text: rows x columns weights, row after row.
struct Matrix {
    std::size_t rows = 0;
    std::size_t columns = 0;
    std::vector<double> weights;
};

/// A mistake in the text of a matrix: what is wrong, and the byte offset where it is (the
/// length of the text for a mistake at its end).
struct MatrixMistake {
    std::string message;
    std::size_t offset = 0;
};

/// Reads a matrix as the top of this file describes.
[[nodiscard]] std::variant<Matrix, MatrixMistake> parse_matrix(std::string_view text);

/// "at character n" (counted in characters from 1) or "at the end", for a message.
[[nodiscard]] std::string position_text(std::string_view text, std::size_t offset);

/// Whether a sum of weights counts as 0 for these weights: |sum| <= zero_sum_share times the sum
/// of their magnitudes.
[[nodiscard]] bool sum_counts_as_zero(const std::vector<double>& weights);

/// The reach of a shape in units of its axes, D above: 4 for k = 2.
[[nodiscard]] double shape_reach_radii(double shape);

/// How many pixels a shape reaches from its centre to either side and up and down: the
/// half-widths of the rectangle around its ellipse, rounded up.
struct ShapeReach {
    std::size_t x = 0;
    std::size_t y = 0;
};

[[nodiscard]] ShapeReach shape_reach(double radius, double shape, double aspect_ratio,
                                     double rotation_degrees);

/// The kernel of a shape; with keep_brightness its weights divided by their sum.
[[nodiscard]] Kernel2d shape_kernel(double radius, double shape, double aspect_ratio,
                                    double rotation_degrees, bool keep_brightness);

/// The weights of shape_kernel at the taps stride apart (at least 1), outwards from the centre
/// in each direction, the centre among them, as far as the kernel reaches, without the division
/// by their sum: the taps are the same functions of the same numbers, so that with stride 1 and
/// without Keep brightness they are the weights of shape_kernel bit for bit. For showing a large
/// shape without computing every weight.
[[nodiscard]] Kernel2d shape_kernel_taps(double radius, double shape, double aspect_ratio,
                                         double rotation_degrees, std::size_t stride);

/// The kernel of a matrix; with keep_brightness its weights divided by their sum unless that
/// counts as 0.
[[nodiscard]] Kernel2d matrix_kernel(const Matrix& matrix, bool keep_brightness);

/// What was found while a kernel image became kernels, for the message of a step.
struct KernelImageFacts {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t centre_x = 0;
    std::size_t centre_y = 0;
    /// The background subtracted from each channel of the kernel image; empty without.
    std::vector<double> background;
};

/// Why an image cannot be a kernel for an image of the given channels with these settings, or
/// nothing: another number of channels than 1 or those of the image, a side above
/// largest_kernel_image_side, a sample that is not finite, no sample above 0 for Centroid, a
/// centre from which it reaches more than largest_kernel_reach, a channel whose sum is not
/// above 0 with Keep brightness. name is the image's name, for the message.
[[nodiscard]] std::optional<std::string>
kernel_image_problem(const Image& kernel, std::string_view name, std::size_t channels,
                     bool remove_background, bool centroid, bool keep_brightness);

/// The kernels of a kernel image for an image of the given channels: one for each channel, or
/// one for all. Throws ProcessError with the message of kernel_image_problem.
[[nodiscard]] std::vector<Kernel2d> image_kernels(const Image& kernel, std::string_view name,
                                                  std::size_t channels, bool remove_background,
                                                  bool centroid, bool keep_brightness,
                                                  KernelImageFacts* facts = nullptr);

/// Whether the parameters ask for the Gaussian that smooth_plane computes as two passes (shape
/// 2, aspect ratio 1): the process then takes that way, bit for bit what Gaussian Blur gives.
[[nodiscard]] bool separable_gaussian(const ParameterSet& parameters);

/// The kernels that the parameters of Convolution give for an image of the given channels: one
/// that serves every channel, or one for each. kernel_image is the image the parameters name
/// (Kernel image), needed only where they ask for one. For a parameter set that passed the
/// check; throws ProcessError where the kernel image does not fit (kernel_image_problem) or is
/// missing.
[[nodiscard]] std::vector<Kernel2d> kernels_for(const ParameterSet& parameters,
                                                const Image* kernel_image, std::size_t channels,
                                                KernelImageFacts* facts = nullptr);

} // namespace starbench::detail::convolution
