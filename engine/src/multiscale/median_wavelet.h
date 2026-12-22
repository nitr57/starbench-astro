// SPDX-License-Identifier: GPL-3.0-or-later

// Multiscale decompositions built on medians: the multiscale median transform and the
// median-wavelet transform, which merges it with the starlet transform (starlet.h).
//
// What is computed. With c_0 the plane, each layer i (0-based) takes c_i to c_{i+1}, and the
// detail layer is w_i = c_i - c_{i+1}; the plane is the sum of its layers and the last c (the
// residual), c_0 = w_0 + ... + w_{J-1} + c_J, since the sum telescopes.
//
// Median: c_{i+1} = M_i(c_i), M_i one scale of radius 2^i of the median transform, the mean of
// the medians of two discs (median_transform.h). Layer i holds structures about 2^i pixels across.
// A median ignores what covers less than half of its disc: a bright star whose profile falls off
// from its centre gives no negative coefficient in any layer, and neither does a straight edge or
// a slope; only what is darker than most of its surroundings does.
//
// Median-wavelet: at layer i the median residual m_i = c_i - M_i(c_i), M_i the median of radius
// 2^(i+1) (the reach of the smoothing below), marks what is brighter or darker than most of its
// surroundings; its significant part, |m_i| > 3 n'_i with n'_i the noise of m_i (1.4826 times the
// MAD of the residuals, clipped at 3 widths about their median until the set holds still,
// the median moves by at most a thousandth of the width, or after ten rounds: clipped_background in
// statistics_range.h), is kept out of the smoothing:
//     c_{i+1} = h_i * (c_i - m_i [|m_i| > 3 n'_i]),
// h_i the B3-spline kernel of the starlet transform at scale i (starlet_kernel, taps 2^i apart).
// Layer i is that of the starlet transform, structures of 2^i to 2^(i+1) pixels, where the plane
// is smooth; but a star or a bright core that the median takes out is not spread by the smoothing
// into its surroundings, so the starlet's negative ring around it does not form, and a dark lane
// or spot taken out is not filled in. The decomposition also marks the bright samples of each
// layer, those whose residual is significantly positive, m_i > 3 n'_i: brighter than most of
// their surroundings at that scale. A caller that enhances or removes the layer's negative part
// can leave those samples alone, since where the median leaves part of a large star's wing in the
// smoothing the wing still gets a small negative coefficient there.
//
// Planes and rounding. c_0 and the outputs of the medians are held in double precision; the
// smoothed planes of the median-wavelet transform are summed in double precision and stored as
// float (plane_filters.h) before they become the next c. The visitor receives both planes of a
// layer in double precision; a detail is best computed as finer - coarser in double precision.
//
// Special values. Samples marked unusable (NaN, infinities, or anything the caller marks) take no
// part in the medians, the smoothing (normalised convolution) or the noise measurement: c_0 and
// every c_i hold NaN there, so the details are NaN there and every usable sample has a finite
// value in every plane. Borders: the medians reflect the plane with the edge sample repeated
// (median_transform.h), the smoothing mirrors it (plane_filters.h); every radius is defined on
// every plane, also on one smaller than the disc, down to one sample.
//
// Memory, besides the input: c_i and c_{i+1} in double precision (16 bytes per pixel), a float
// plane (4) that serves the median-wavelet transform for the residual and is handed to the
// visitor as working memory, with the median-wavelet transform the plane to be smoothed (4), the
// marks of the bright samples (1) and, with unusable samples, the sums of the weights of the
// smoothing (4); and the working memory of the medians, 16 bytes per pixel or where that is less,
// enough for every thread to work on a block of its own (median_scratch_bytes in
// median_transform.h). median_layer_working_bytes gives the sum for a plane.
//
// Cost: a median of radius r costs about 8 r + 4 count updates per sample (median_transform.h),
// so the largest radius sets the time, each doubling of it about doubling the work; for the same
// layer the median-wavelet transform takes a median of twice the radius and adds a smoothing.
//
// Results do not depend on the number of threads (median_transform.h, plane_filters.h,
// statistics_range.h). Cancellation throws ProcessCancelled between and within the steps.
//
// Sources: J.-L. Starck, F. Murtagh and A. Bijaoui, "Image Processing and Data Analysis: The
// Multiscale Approach", Cambridge University Press (1998), chapter 1 (the multiscale median
// transform); J.-L. Starck, F. Murtagh and J. M. Fadili, "Sparse Image and Signal Processing",
// Cambridge University Press (2010), chapter 6 (multiscale transforms built on medians, which
// keep bright isolated structures out of the coarser scales, and the median-wavelet transform);
// J.-L. Starck and F. Murtagh, "Astronomical Image and Data Analysis", 2nd ed., Springer (2006),
// chapter 2 (the starlet transform; k-sigma clipping in the wavelet domain). This form of the
// transforms (the two discs of each median, the noise measured per layer, the marks of the bright
// samples) is Starbench's own, and no code was taken from anywhere.

#pragma once

#include "multiscale/median_device.h"
#include "multiscale/median_transform.h"
#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace starbench::detail {

/// The two decompositions of this file.
enum class MedianDecomposition {
    /// The multiscale median transform: layer i of radius 2^i.
    median,
    /// The median-wavelet transform: layer i the starlet layer of 2^i to 2^(i+1) pixels.
    median_wavelet,
};

/// The radius of the median of layer i (0-based): 2^i for the median transform, 2^(i+1) for the
/// median-wavelet one.
[[nodiscard]] constexpr std::size_t median_layer_radius(MedianDecomposition decomposition,
                                                        std::size_t layer) noexcept {
    return std::size_t{1} << (decomposition == MedianDecomposition::median_wavelet ? layer + 1
                                                                                   : layer);
}

/// The largest radius of a median of the decompositions.
inline constexpr std::size_t largest_median_layer_radius = 256;

/// The largest number of layers: up to the radius largest_median_layer_radius, 9 for the median
/// transform and 8 (structures up to 256 pixels) for the median-wavelet transform.
[[nodiscard]] constexpr std::size_t max_median_layers(MedianDecomposition decomposition) noexcept {
    return decomposition == MedianDecomposition::median_wavelet ? 8 : 9;
}

/// Significance of the median residual that the median-wavelet transform keeps out of the
/// smoothing, and from which it marks a sample bright, in noise widths of the residual.
inline constexpr double median_residual_significance = 3.0;

/// Working memory of the medians, in bytes per pixel (with the floor of median_scratch_bytes).
inline constexpr std::size_t median_layer_bytes_per_pixel = 16;

/// One layer of the decomposition as the visitor receives it. All spans stay valid only during
/// the call.
struct MedianLayer {
    /// The 0-based index of the layer.
    std::size_t layer = 0;
    /// The plane c_layer, NaN at the unusable samples.
    std::span<const double> finer;
    /// The plane c_{layer+1}, NaN at the unusable samples. The details are finer - coarser.
    std::span<const double> coarser;
    /// With the median-wavelet transform, 1 at the usable samples whose median residual is
    /// significantly positive (bright at this scale), else 0 (also at the unusable samples).
    /// Empty with the median transform.
    std::span<const std::uint8_t> bright;
    /// A plane of working memory for the visitor, whose contents it may overwrite.
    std::span<float> scratch;
};

/// Receives one layer. context is a part of the caller's context for the visitor's own work (it
/// reports progress within the share given to visitors).
using MedianLayerVisitor =
    std::function<void(const MedianLayer& layer, const ExecutionContext& context)>;

/// Computes the layers 0 .. layers - 1 of a plane one after the other and hands each to visit,
/// holding only two planes c at a time. After the last visit, coarser of that visit was the
/// residual.
///
/// usable marks the usable samples (plane_filters.h): empty if all are; every NaN and infinite
/// sample must be marked unusable. finer of the first visit is the plane in double precision
/// with NaN at its unusable samples. layers must be from 1 to max_median_layers(decomposition).
/// Each layer takes a share of the progress range in proportion to its cost, its radius + 8, of
/// which visitor_share goes to visit. disc_choice chooses the discs of the medians
/// (median_transform.h); the default is the mean of two. With device, prepared for planes of the
/// size, the medians it takes are computed there, with the same result (median_device.h); a
/// failure of the device throws GpuError. Honours the context's thread limit and cancellation
/// (ProcessCancelled); throws std::invalid_argument for invalid arguments.
void for_each_median_layer(std::span<const float> plane, PlaneSize size,
                           MedianDecomposition decomposition, std::size_t layers,
                           std::span<const std::uint8_t> usable, const ExecutionContext& context,
                           double visitor_share, const MedianLayerVisitor& visit,
                           MedianDiscs disc_choice = MedianDiscs::two_mean,
                           DeviceMedian* device = nullptr);

/// Whether so many layers of a decomposition have a median that a device computes.
[[nodiscard]] constexpr bool device_takes_median_layers(MedianDecomposition decomposition,
                                                        std::size_t layers) noexcept {
    for (std::size_t i = 0; i < layers; ++i) {
        if (device_takes_median_radius(median_layer_radius(decomposition, i))) {
            return true;
        }
    }
    return false;
}

/// The working memory for_each_median_layer needs on a plane of the size for so many layers,
/// besides the input and the visitor's own: see the top of this file (the few rows per thread of
/// the smoothing aside). with_unusable says whether the mask of usable samples is not empty;
/// threads is the context's thread count.
[[nodiscard]] std::size_t median_layer_working_bytes(PlaneSize size,
                                                     MedianDecomposition decomposition,
                                                     std::size_t layers, bool with_unusable,
                                                     unsigned threads) noexcept;

/// All layers of a plane, stored.
struct MedianLayers {
    PlaneSize size;
    /// details[i] holds w_i = c_i - c_{i+1} in double precision, NaN at the unusable samples.
    std::vector<std::vector<double>> details;
    /// With the median-wavelet transform, the marks of the bright samples of each layer, as
    /// MedianLayer::bright; empty with the median transform.
    std::vector<std::vector<std::uint8_t>> bright;
    /// The last plane c_J, NaN at the unusable samples.
    std::vector<double> residual;
};

/// The decomposition of a plane into so many layers and the residual, stored in full (layers + 1
/// planes of doubles): for tests and for callers that need all layers at once. A cancelled call
/// throws and returns nothing.
[[nodiscard]] MedianLayers median_decompose(std::span<const float> plane, PlaneSize size,
                                            MedianDecomposition decomposition, std::size_t layers,
                                            std::span<const std::uint8_t> usable,
                                            const ExecutionContext& context = {},
                                            MedianDiscs disc_choice = MedianDiscs::two_mean);

} // namespace starbench::detail
