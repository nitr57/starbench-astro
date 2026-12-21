// SPDX-License-Identifier: GPL-3.0-or-later

// Selection by similarity: the pixels whose value lies within a tolerance of the value of a seed
// pixel, either those connected to the seed or those anywhere in the image.
// Document::select_similar makes the selection of a document from it, measured on the composite.
//
// The seed is a point in image coordinates (those of selection_shape.h); it picks the pixel that
// contains it, the pixel at column floor(x) and row floor(y).
//
// Values. A pixel's value is its sample in a single-channel image (and the first sample of an
// image with two channels), or its first three samples as red, green and blue, the channels a
// display shows. They are measured
// - as sample values: the samples as they are, or
// - as shown stretched: each channel first goes through the display transfer that the engine
//   suggests for the image (starbench/display.h, suggest_display_transfers from the statistics of
//   the shown channels, linked), so that the tolerance means the same on a linear image, whose
//   samples are mostly a few thousandths, and on a stretched one: 0 is black on the screen, 1
//   white. An image that is stretched already gets the identity from that rule.
//
// Smoothing. With a smoothing s above 0 the values that are compared, the seed's and every
// pixel's, are taken from a smoothed copy of the measured values (after the display transfer when
// measured as shown) rather than from the single pixels, so that the selection follows
// structures larger than s rather than the noise of single pixels: on a stretched deep-sky image
// the noise of the background is larger than a useful tolerance, and a contiguous region would
// end at every noisy pixel. Each measured channel is convolved with a two-dimensional Gaussian of
// standard deviation s pixels as the process gaussian_blur does it, with the engine's own filter
// (multiscale/plane_filters.h: gaussian_kernel, truncated at ceil(4 s) pixels from the centre
// and scaled to a sum of 1; smooth_plane, a row pass and a column pass in double precision whose
// results are stored as float; the mirror rule at the borders, so that the border is measured
// like the inside without an edge of its own). See R. C. Gonzalez and R. E. Woods, "Digital Image
// Processing", 3rd ed., Pearson (2008), section 3.5 (smoothing spatial filters). The edges of the
// selection then follow the smoothed image: they are smooth on the scale of s, and an object much
// smaller than s (a star) is measured fainter and wider than it is. Smoothing 0 compares the
// values of the single pixels, as above. The combination of a seed fill with a smoothed measure
// is Starbench's own.
//
// Pixels without a value under smoothing. A pixel without a value (a NaN among its measured
// values, or, measured as sample values, an infinity) takes no part in the smoothing of its
// neighbours: each smoothed value is the weighted mean of the pixels with a value within the
// reach of the Gaussian, their weights scaled again to a sum of 1 (normalised convolution,
// H. Knutsson and C.-F. Westin, "Normalized and differential convolution", Proceedings of the
// IEEE Conference on Computer Vision and Pattern Recognition (1993), 515-523, as
// plane_filters.h implements it), so that a pixel without a value does not take the value of
// its neighbourhood with it. The pixel itself keeps no value and is never selected, as without
// smoothing.
//
// Distance. The distance between a pixel and the seed is |v - v_seed| for one channel, and for
// colour the root mean square of the three differences,
//     d = sqrt(((r - r_seed)^2 + (g - g_seed)^2 + (b - b_seed)^2) / 3),
// so that a grey that is brighter by d in every channel lies at the distance d, as in a
// single-channel image, and every direction of colour counts alike. Computed in double precision.
// A pixel with a NaN (or, measured as sample values, an infinity) among its values has no
// distance and is never selected.
//
// Weights. A pixel at the distance d gets the weight 1 for d <= tolerance; with a softness above
// 0 the weight falls from 1 to 0 for tolerance < d < tolerance + softness along the smoothstep
// S(u) = u^2 (3 - 2 u) of u = 1 - (d - tolerance) / softness, and is 0 beyond; without softness
// it is 0 for d > tolerance. Contiguous: only pixels connected to the seed by a path of pixels
// with a weight above 0 keep their weight, where a path steps from a pixel to one of its four
// neighbours that share an edge with it (4-connectivity; diagonal neighbours are not connected,
// so a selection does not leak through the corners of a one-pixel line). Everywhere: every
// pixel keeps its weight. The seed itself always has the weight 1.
//
// Method (provenance). The connected region is found with a scan-line seed fill: the fill takes a
// run of pixels along a row at a time and looks for new runs in the rows above and below it,
// keeping the runs still to visit on an explicit stack instead of recursing, so that its depth
// does not grow with the size or shape of the region (a spiral or a comb fills as any other
// region). This is the fill of A. R. Smith, "Tint fill", Computer Graphics 13(2) (Proceedings of
// SIGGRAPH 79), 276-283, in the form of P. S. Heckbert, "A seed fill algorithm", Graphics Gems,
// Academic Press 1990, 275-277 (a stack of runs); Starbench's own form pushes the start of every
// run it finds next to a filled run and skips runs that are filled already when it takes them
// from the stack. The weights are computed for every pixel first, on all threads, and the fill
// then only reads them; the fill visits every pixel of the region once and every pixel next to
// it at most twice more, so it takes time in proportion to the region. The smoothing runs on all
// threads, and every smoothed value is computed by one thread in a fixed order. The result does
// not depend on the number of threads.
//
// Cost. Without smoothing: the result, a byte per pixel for the fill and, measured as shown, the
// statistics of the image. Smoothing keeps the measured values as 32-bit floats (4 bytes per
// pixel and channel, 12 for colour) and, where pixels without a value exist, a byte per pixel
// for their mask and 4 bytes per pixel for the sums of the weights; its time grows with the
// pixels, the channels and the length of the Gaussian, 2 ceil(4 s) + 1, in each of its two
// passes. On an RGB image of 6224 x 4168 pixels, as shown, select_similar took 1.7 s without
// smoothing, 2.4 s at s = 2, 3.0 s at s = 5 and 8.1 s at s = 25 on one thread of a desktop
// processor, and 0.14, 0.28, 0.30 and 0.49 s on 64 threads.
//
// The default smoothing. On a stretched linear deep-sky image (6224 x 4168 pixels, background
// noise about 0.04 as shown) a click on the background without smoothing selected nothing at a
// tolerance of 0.1 and 89 % of the image at 0.15, depending on the noise of the pixel clicked;
// with s = 2 it selected 95 to 96 % at 0.1 from four places, without the stars and the
// galaxies, and the selection grew gradually from 91 % at 0.04 to 99 % at 0.3. s = 1 still
// tipped over between 0.02 and 0.06, and from s = 3 the edges of stars entered the selection
// from a tolerance of 0.12. A click on the core of the galaxy selected its core at 0.1 and
// grew gradually with the tolerance at every smoothing.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <cstddef>
#include <optional>
#include <string>

namespace starbench {

/// How the values of pixels are measured for a selection by similarity.
enum class SimilarityMeasure {
    /// As the display stretch shows the image (see the top of this file).
    stretched,
    /// The samples as they are.
    samples,
};

/// The largest tolerance and softness: values as shown stretched lie in 0 to 1, and sample values
/// of nominal images too.
inline constexpr double largest_similarity_tolerance = 1.0;
/// The largest smoothing, in pixels.
inline constexpr double largest_similarity_smoothing = 25.0;
/// The smoothing of the magic wand and of the interfaces unless chosen otherwise, in pixels.
inline constexpr double default_similarity_smoothing = 2.0;

/// Which pixels count as similar to a seed (see the top of this file).
struct SimilarPixels {
    /// A point in image coordinates in the seed pixel.
    ShapePoint seed;
    /// The largest distance of a fully selected pixel, 0 to largest_similarity_tolerance.
    double tolerance = 0.1;
    /// How far beyond the tolerance the weights fall to 0, 0 (a hard edge) to
    /// largest_similarity_tolerance.
    double softness = 0.0;
    /// Only the pixels connected to the seed, rather than those anywhere in the image.
    bool contiguous = true;
    SimilarityMeasure measure = SimilarityMeasure::stretched;
    /// The standard deviation of the Gaussian that smooths the measured values, in pixels: 0
    /// (none) to largest_similarity_smoothing.
    double smoothing = default_similarity_smoothing;

    friend bool operator==(const SimilarPixels&, const SimilarPixels&) = default;
};

/// Why the pixels cannot be selected in an image of the given width and height, in words for the
/// user, or nothing if they can: the seed must lie in the image (finite coordinates), and the
/// tolerance, the softness and the smoothing must be numbers in their ranges.
[[nodiscard]] std::optional<std::string>
similar_pixels_problem(const SimilarPixels& similar, std::size_t width, std::size_t height);

/// The weights of the pixels of the image similar to the seed (see the top of this file): a
/// single-channel image of its width and height with values from 0 to 1. Computed on the threads
/// of the context, with its progress; allocates the result, a byte per pixel for the fill, for
/// the stretched measure the statistics of the image, and with smoothing what the top of this
/// file names under Cost. Throws std::invalid_argument if
/// similar_pixels_problem names a problem or the image is empty, std::domain_error if the seed
/// pixel has no value (a NaN, or as sample values an infinity, among its values), and
/// ProcessCancelled.
[[nodiscard]] Image similar_pixel_weights(const Image& image, const SimilarPixels& similar,
                                          const ExecutionContext& context = {});

} // namespace starbench
