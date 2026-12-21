// SPDX-License-Identifier: GPL-3.0-or-later

// Moving and transforming a layer: an affine map of the layer's pixels and mask about a pivot
// (translation, independent scales along x and y, where a negative scale flips, and rotation),
// resampled with a choice of interpolation. Document::transform_layer makes a step of the
// history from one; the document keeps its size.
//
// Coordinates are those of selection_shape.h: x to the right, y downwards, the pixel at column i
// and row j is the square from (i, j) to (i + 1, j + 1), and its value is taken at its centre
// (i + 0.5, j + 0.5).
//
// The map. A transform has the translation d = (dx, dy) in pixels (fractions allowed), the
// scales sx and sy, the rotation a in degrees and a pivot c. A point q of the layer before the
// transform lands at
//     T(q) = c + R(a) S (q - c) + d,   S = diag(sx, sy),   R(a) = [cos a  -sin a]
//                                                                 [sin a   cos a],
// in this order: scaled along the image's axes about the pivot, then rotated about the pivot,
// then moved by d. Because y points down, a positive angle turns the layer clockwise as the
// image is shown. cos a and sin a are exactly 0, 1 or -1 at multiples of 90 degrees.
//
// The pivot is the one given, or the centre of the image, (W / 2, H / 2) for an image of W x H
// pixels; for a rotation by an odd multiple of 90 degrees in an image where W - H is odd, it is
// (floor(W / 2), floor(H / 2)) instead, the nearest point about which such a rotation takes
// pixel centres to pixel centres (transform_pivot).
//
// Resampling. The transformed layer at the pixel p = (i + 0.5, j + 0.5) is the layer before at
// the source point q = T^-1(p) = c + S^-1 R(-a) (p - c - d), in the layer's index coordinates
// x = q.x - 0.5 and y = q.y - 0.5 (the centre of pixel (i, j) is at x = i, y = j):
// - nearest: the sample of the pixel that contains q, (floor(q.x), floor(q.y)), without
//   filtering. It keeps every sample value as it was, and aliases when scaling down.
// - bilinear, bicubic and Lanczos-3: a separable kernel k of radius r along the layer's own
//   axes. Column i gets the weight k((i - x) / fx) for |i - x| < r fx, row j the weight
//   k((j - y) / fy) for |j - y| < r fy, each set of weights divided by its sum, and the result
//   is the sum of the weights of row and column times the sample:
//       bilinear (r = 1):  k(t) = 1 - |t|;
//       bicubic (r = 2):   the cubic convolution kernel of Keys with a = -1/2,
//                          k(t) = 3/2 |t|^3 - 5/2 |t|^2 + 1 for |t| <= 1,
//                          k(t) = -1/2 |t|^3 + 5/2 |t|^2 - 4 |t| + 2 for 1 < |t| < 2;
//       Lanczos-3 (r = 3): k(t) = sinc(t) sinc(t / 3), sinc(t) = sin(pi t) / (pi t), sinc(0) = 1.
//   All three are 1 at 0 and exactly 0 at the other whole numbers, so a source point on a pixel
//   centre takes that sample as it is. fx = max(1, 1 / |sx|) and fy = max(1, 1 / |sy|) widen
//   the kernel when the layer is scaled down: the transform scales along the layer's axes
//   before it rotates, so the area that one pixel of the result covers in the layer is a
//   circle of diameter 1 stretched by 1 / |sx| and 1 / |sy| along the layer's own axes, and the
//   widened kernel averages over it (area filtering) instead of skipping samples, which would
//   alias the noise and the stars. Scaled up (|s| >= 1) the kernel is the plain interpolation.
//   Samples outside the layer are taken from its nearest edge pixel (clamp to edge), so that
//   values near the edge are not pulled towards 0; what the layer covers is decided by the
//   coverage below.
// Every result is computed in double precision from the 32-bit samples and rounded once to
// 32-bit floating point; a pixel that takes light back from the clamp (below) is rounded a
// second time. The first pass computes each pixel from the layer before alone, and the second
// sums in a fixed order from the first pass's values, so the result does not depend on the
// number of threads or on how the rows are split among them.
//
// Ringing. Bicubic and Lanczos-3 have negative lobes: next to a bright star they overshoot and
// leave a dark ring below the background, and a bright one around a dark spot. For astronomical
// images that is an artefact, so their result is limited to the range from the smallest to the
// largest of the samples with a non-zero weight (the clamp). Where no lobe overshoots the clamp
// changes nothing. Where it does, it changes the light: next to a star narrower than about 1.6
// pixels (FWHM) it fills the lobes and adds light, about 9 % for a Gaussian star of 1 pixel and 5 %
// of 1.2 pixels on average over sub-pixel shifts, and it cuts the peak of a broader one by up to
// 5 % of its light. The clamp is therefore compensated: the light it changed at a pixel, the
// unclamped value minus the clamped one, is given back to the result pixels within the reach, the
// box about it that holds the kernel's support mapped into the result (3 pixels each way for
// Lanczos-3 without scaling, more when the layer is enlarged, at most 16), each pixel in proportion
// to its height above the lower bound of the clamp where it acted; that pixel itself takes part.
// Light the clamp cut thus goes back to the star's core and light it added (a filled ring) is taken
// from the core, never from the sky at the lower bound, so no ring comes back. A row or column of
// the box in which no pixel has a value (a hole across it, or the part the layer no longer covers)
// ends the box: no light is taken across it. Cut light with nothing within the box above the bound
// stays at its pixel, which keeps the unclamped value. Where less lies above the bound in all than
// the light to be taken, nothing is taken and the pixel keeps the clamped value: where a star's
// core lies beyond the result's edge or in a hole; the rule does not exclude it in the interior,
// but none was found there in the measurements (docs/architecture.md, "Resampling"). A pixel from
// which light is taken ends at or above the lowest lower bound of the places that take it, which
// can lie below its own (on the flank of a star next to a ring, by a fraction of the noise). So
// the sum over the result is that of the unclamped kernel (the light of every star and the ratios
// of colour channels are kept), while the result still has no dark ring; the peaks of stars
// narrower than about 1.6 pixels come out a little lower than with the plain clamp, 8 % at 1 pixel,
// 4 % at 1.2. On the bottom layer without a mask, which is mixed with black by its coverage (see
// below), each pixel's light counts by its coverage, so that the layer keeps the coverage-weighted
// sum of the unclamped kernel. The mask is limited plainly to 0 to 1, without compensation: it is a
// weight, not light. Bilinear and nearest never overshoot.
//
// The ringing limit. Layer transforms and the geometry processes (Rotate, Resample, Crop) clamp to
// the range of all the samples the kernel uses, as said. Resampling onto a reference or a sky grid
// (registration, the Preprocessing plan, the sky mosaic and Sky Grid Reprojection) narrows that
// range further with the ringing limit, 0.3 by default (ResamplingOptions in
// starbench/registration.h), so the two give different results also where every sample is finite.
//
// Special samples. A NaN with a non-zero weight makes the result NaN; otherwise infinities with
// a non-zero weight make it that infinity if they all have the same sign and NaN if both signs
// occur. So a NaN or an infinity spreads over the pixels whose kernel reaches it (up to r fx
// pixels away), as in any filter; nearest, and the exact cases below, copy them as they are.
//
// Exact cases. When sx and sy are 1 or -1, the angle is a multiple of 90 degrees and the source
// point of the pixel centre (0.5, 0.5) is a pixel centre, computed in double precision as
// written above, every pixel centre comes from a pixel centre: the result copies the samples
// without arithmetic, bit for bit (NaN payloads too), whatever the interpolation. That holds
// for translations by whole pixels, flips about the centre or a whole or half pixel, rotations
// by 180 degrees about the centre, and rotations by 90 degrees about the default pivot, with any
// translation by whole pixels added.
//
// What the layer no longer covers. The coverage c of a pixel is the fraction of its square
// inside the layer's frame after the transform: the rectangle from (0, 0) to (W, H) mapped by T
// (shape_coverage of selection_shape.h; a rectangle, exact, when the angle is a multiple of 90
// degrees, otherwise a polygon, exact along x and measured on 16 lines per row along y). In
// the exact cases c is exactly 0 or 1. A document has no transparency (see document.h): a layer
// stops covering what lies below it through its mask, as the eraser hides it. So:
// - a layer with a mask, pixel or adjustment layer: the mask is transformed with the pixels, by
//   the same interpolation, limited to 0 to 1, and multiplied by c (rounded once);
// - a pixel layer above the bottom one without a mask gets the mask c, so that the layers below
//   show where the layer has left; none if c is 1 everywhere (a flip, a rotation by 180
//   degrees, or a scale that fills the image);
// - the bottom pixel layer without a mask gets no mask: below it is only the black that the
//   composite starts from, and a mask would make it stop covering everything below it, which
//   merging and flattening rely on (see document.h). Its pixels are mixed with black by c
//   instead, v c rounded once (for bicubic and Lanczos-3 v after the light is given back),
//   which in the normal mode at opacity 1 gives the same composite as the mask c would;
// - an adjustment layer without a mask is refused: it has no pixels, so a transform could
//   change nothing but a mask;
// - where c is 0 the pixels of a pixel layer are set to 0, so that no hidden part keeps old
//   samples.
// Where c is above 0 the pixels hold the interpolated samples (times c on the bottom layer
// without a mask, as said).
//
// Neither the selection nor the mask's choice in the layers panel limits a transform: it moves
// the whole layer, its pixels and its mask together. A transform limited to a part would tear
// the layer apart at the edge of the selection; to move a part, duplicate the layer, hide the
// rest through its mask and move the copy.
//
// Method (provenance). Resampling an image under an affine map by inverse mapping, with a
// reconstruction filter that is widened to the footprint of an output pixel where the map
// shrinks the image, follows P. S. Heckbert, "Fundamentals of Texture Mapping and Image
// Warping", Master's thesis, University of California, Berkeley, 1989 (sections 3 and 4: the
// inverse mapping, and the resampling filter as the convolution of the reconstruction filter
// with the prefilter, approximated by the reconstruction filter scaled to the footprint). The
// cubic kernel is that of R. G. Keys, "Cubic convolution interpolation for digital image
// processing", IEEE Transactions on Acoustics, Speech, and Signal Processing 29 (1981),
// 1153-1160, with a = -1/2; D. P. Mitchell and A. N. Netravali, "Reconstruction filters in
// computer graphics", Computer Graphics 22(4) (Proceedings of SIGGRAPH 88), 221-228, describe
// the trade-off between blurring and ringing of such cubic filters. The Lanczos window
// sinc(t / 3) of the sinc kernel is due to C. E. Duchon, "Lanczos filtering in one and two
// dimensions", Journal of Applied Meteorology 18 (1979), 1016-1022, and the three-lobed form
// with normalised weights for resampling images is described by K. Turkowski, "Filters for
// common resampling tasks", in A. S. Glassner (ed.), Graphics Gems, Academic Press 1990,
// 147-165. Limiting the result to the range of the contributing samples, against the ringing
// Mitchell and Netravali describe, giving the light that limit changes back to the pixels near
// by (the compensated clamp), and the rule for what the layer no longer covers are Starbench's
// own.

#pragma once

#include <starbench/selection_shape.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace starbench {

/// How the samples of a transformed layer are taken from the layer before (see the top of this
/// file). The identifiers (not the numbers of the values) are stable and may be stored.
enum class Interpolation {
    /// The sample of the pixel that contains the source point, unfiltered.
    nearest,
    /// Linear between the four nearest samples; a triangle filter when scaling down.
    bilinear,
    /// Keys' cubic convolution (a = -1/2), limited to the range of its samples.
    bicubic,
    /// The three-lobed Lanczos kernel, limited to the range of its samples.
    lanczos3,
};

/// The interpolation a transform uses unless another is chosen: Lanczos-3, which keeps the
/// sharpness of stars and noise best, with the clamp against ringing (see the top of this file).
inline constexpr Interpolation default_interpolation = Interpolation::lanczos3;

/// Every interpolation, in the order a list for the user shows them.
[[nodiscard]] std::span<const Interpolation> all_interpolations() noexcept;

/// The stable identifier of an interpolation: "nearest", "bilinear", "bicubic" or "lanczos3";
/// empty for a value that is none of them.
[[nodiscard]] std::string_view interpolation_identifier(Interpolation interpolation) noexcept;

/// The name for the user: "Nearest neighbour", "Bilinear", "Bicubic" or "Lanczos-3"; empty for a
/// value that is none of them.
[[nodiscard]] std::string_view interpolation_name(Interpolation interpolation) noexcept;

/// The interpolation with an identifier, or nothing if none has it.
[[nodiscard]] std::optional<Interpolation> find_interpolation(std::string_view identifier) noexcept;

/// The smallest and the largest magnitude of a scale.
inline constexpr double smallest_layer_scale = 0.01;
inline constexpr double largest_layer_scale = 100.0;

/// An affine transform of a layer (see the top of this file).
struct LayerTransform {
    /// The translation in pixels, x to the right and y downwards; applied last.
    double dx = 0.0;
    double dy = 0.0;
    /// The scales along x and y about the pivot; a negative scale flips the layer. Their
    /// magnitudes lie from smallest_layer_scale to largest_layer_scale.
    double scale_x = 1.0;
    double scale_y = 1.0;
    /// The rotation in degrees about the pivot, clockwise as the image is shown.
    double rotation = 0.0;
    /// The point the layer is scaled and rotated about, in image coordinates; nothing for the
    /// default (see transform_pivot).
    std::optional<ShapePoint> pivot;

    /// A translation by (x, y) pixels.
    [[nodiscard]] static LayerTransform translation(double x, double y);
    /// A flip about the vertical (horizontally) or the horizontal (vertically) line through the
    /// centre of the image.
    [[nodiscard]] static LayerTransform flip(bool horizontally);
    /// A rotation by the angle in degrees, clockwise as the image is shown, about the default
    /// pivot.
    [[nodiscard]] static LayerTransform rotation_by(double degrees);

    friend bool operator==(const LayerTransform&, const LayerTransform&) = default;
};

/// Why the transform cannot be applied, in words for the user, or nothing if it can: every
/// number must be finite, the translation and the pivot at most largest_shape_coordinate in
/// magnitude, and the scales from smallest_layer_scale to largest_layer_scale in magnitude.
[[nodiscard]] std::optional<std::string> layer_transform_problem(const LayerTransform& transform);

/// Whether the transform leaves every point where it is: no translation, both scales 1 and an
/// angle that is a multiple of 360 degrees (whatever the pivot).
[[nodiscard]] bool is_identity(const LayerTransform& transform) noexcept;

/// The pivot of the transform in an image of width x height pixels: the one it names, or the
/// default described at the top of this file.
[[nodiscard]] ShapePoint transform_pivot(const LayerTransform& transform, std::size_t width,
                                         std::size_t height) noexcept;

/// Where the point of the layer before the transform lands, T(point), in an image of width x
/// height pixels. Requires a transform without problem.
[[nodiscard]] ShapePoint transform_point(const LayerTransform& transform, ShapePoint point,
                                         std::size_t width, std::size_t height) noexcept;

/// The corners of the layer's frame after the transform, T of (0, 0), (width, 0), (width,
/// height) and (0, height) in this order: the outline a preview draws.
[[nodiscard]] std::array<ShapePoint, 4>
transformed_frame(const LayerTransform& transform, std::size_t width, std::size_t height) noexcept;

/// Whether the transform takes every pixel centre to a pixel centre in an image of width x
/// height pixels, so that it copies samples bit for bit (the exact cases at the top of this
/// file). Requires a transform without problem.
[[nodiscard]] bool transform_is_exact(const LayerTransform& transform, std::size_t width,
                                      std::size_t height) noexcept;

/// The description of the step of a transform of the layer labelled label (in quotes, such as
/// "'Stars'"): "Move the layer 'Stars' by (12, -40)" for a translation, "Flip the layer 'Stars'
/// horizontally", "Rotate the layer 'Stars' by 90° clockwise" for a flip or a rotation alone,
/// otherwise "Transform the layer 'Stars' (scale 50 %, rotation 12.5°, moved by (3.5, 0))" with
/// the parts that apply (", width 50 %, height 80 %" for different scales, "flipped
/// horizontally"). Numbers in the C locale with up to six significant digits.
[[nodiscard]] std::string layer_transform_description(const LayerTransform& transform,
                                                      std::string_view label);

} // namespace starbench
