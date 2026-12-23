// SPDX-License-Identifier: GPL-3.0-or-later

// The rejection of the drizzle integration (starbench/drizzle.h): every sample of a frame judged
// against the first result read at its point (reject_outliers), with the frame as the drizzle
// prepares it and the constants of its limits. frames/drizzle.cpp implements it; the tests keep
// a plain form of it to compare with. docs/architecture.md, section "Drizzle integration",
// describes the limits.

#pragma once

#include "frames/drizzle_geometry.h"
#include "frames/integration_frames.h"

#include <starbench/colour_filter_array.h>
#include <starbench/drizzle.h>
#include <starbench/image.h>
#include <starbench/integration.h>
#include <starbench/process.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace starbench::detail {

/// A sample is compared with the first result only where the finite samples of the first result
/// around its point carry at least this share of the weights of the cubic interpolation.
inline constexpr double least_blot_weight = 0.25;
/// A colour of a mosaic is sampled every other pixel, so its first result follows the sky less
/// closely than a mono frame's; the share of the change of the first result across a sample's
/// neighbourhood that its limits allow is this many times rejection_tolerance.
inline constexpr double mosaic_slack = 2.0;
/// The square of the spacing of the samples of a channel, in square frame pixels: the least area
/// by which the curvature of the first result is multiplied (reject_outliers). A colour of a
/// mosaic is sampled every other pixel.
inline constexpr double mono_sample_area = 1.0;
inline constexpr double mosaic_sample_area = 4.0;
/// The standard deviation of the five-point Laplacian of independent values of standard deviation
/// 1: the curvature the noise of the first result gives by itself.
inline constexpr double laplacian_noise = 4.47213595499958; // sqrt(20)
/// The planes of a mosaic's first result are filled in from the mean of two or four samples of
/// their colour, which halves the noise of most of their pixels.
inline constexpr double mosaic_noise_share = 0.5;
/// The five-point Laplacian of a sample standing out by 1 in the first result made with it
/// (reject_outliers): a lone spike, and in a mosaic one with its filled neighbours, for the red,
/// the green and the blue of the first result.
inline constexpr double mono_own_curvature = 4.0;
inline constexpr std::array<double, 3> mosaic_own_curvature{2.0, 3.0, 2.0};
/// The neighbours of a rejected sample are rejected beyond this share of their limits.
inline constexpr double grow_share = 0.5;

/// Keys' cubic convolution kernel (a = -1/2), with which the first result is read at the point
/// of a sample.
[[nodiscard]] inline double keys(double t) noexcept {
    t = std::abs(t);
    if (t < 1.0) {
        return (1.5 * t - 2.5) * t * t + 1.0;
    }
    if (t < 2.0) {
        return ((-0.5 * t + 2.5) * t - 4.0) * t + 2.0;
    }
    return 0.0;
}

using DrizzlePlane = std::vector<float, DefaultInitAllocator<float>>;

/// How the samples of a frame reach the channels of the result.
struct FrameLayout {
    std::size_t width = 0;
    std::size_t height = 0;
    /// Channels of the file.
    std::size_t channels = 0;
    /// Whether the single channel is a colour mosaic, and the output channel of each of the four
    /// places of its cells (CfaPattern::place).
    bool mosaic = false;
    std::array<std::size_t, 4> place_channel{0, 1, 1, 2};

    [[nodiscard]] std::size_t channel_of(std::size_t file_channel, std::size_t x,
                                         std::size_t y) const noexcept {
        return mosaic ? place_channel[CfaPattern::place(x, y)] : file_channel;
    }
};

/// A frame ready to be dropped: its samples normalised for the output, which of them count, and
/// its weight per output channel.
struct PreparedFrame {
    FrameLayout layout;
    /// Channel after channel, each row by row, as Image holds them.
    DrizzlePlane values;
    /// 1 where the sample counts: finite, inside the range rejection's limits, not rejected.
    std::vector<std::uint8_t> usable;
    std::vector<double> weight;
};

/// What the curvature term of the rejection's limits is scaled by (reject_outliers).
struct CurvatureScale {
    /// The variance of the stars' profile in square frame pixels, from the median FWHM of the
    /// record's frames; 0 if the record gives none.
    double star_variance = 0.0;
};

/// Twice the relative rounding of a float (2^-23 is the most by which a float of a value differs
/// from it, relative to the value, with a margin of 2): what the rounding of the offset of the
/// kept samples' mean (KeptSpread::offset) to a float can make of a sample's deviation from that
/// mean, relative to the offset, and of the square of a spread stored as a float, relative to it.
inline constexpr double float_rounding = 2.384185791015625e-07; // 2^-22

/// The standard deviation of n samples whose standard deviation is spread (divided by n - 1) with
/// one of them, deviation from their mean, taken out: of the sum of the squares of the deviations
/// from the mean, (n - 1) spread^2, that sample takes deviation^2 n / (n - 1), and the rest is
/// divided by n - 2. 0 for fewer than three samples or where nothing is left. rounding is the
/// most by which deviation may differ from the sample's deviation from the samples' own mean
/// (KeptSpread::offset, which places that mean, was rounded to a float), and spread is a float
/// too: where what is left is no more than those roundings can make of it, nothing is left, since
/// the samples left may be equal.
[[nodiscard]] inline double spread_without(double spread, double deviation, std::size_t n,
                                           double rounding = 0.0) {
    if (n < 3) {
        return 0.0;
    }
    const auto count = static_cast<double>(n);
    const double all = spread * spread * (count - 1.0);
    const double squares = all - deviation * deviation * count / (count - 1.0);
    // The share taken out with a deviation larger by the rounding, (|d| + r)^2 - d^2 more, and
    // the square of the spread smaller by its own rounding.
    const double doubt = count / (count - 1.0) * (2.0 * std::abs(deviation) + rounding) * rounding +
                         all * float_rounding;
    return squares > doubt ? std::sqrt(squares / (count - 2.0)) : 0.0;
}

/// Compares every sample of the frame that counts with the first result at its point and marks
/// the outliers as not counting; excess is scratch space. Counts the samples rejected per output
/// channel into low and high. The samples of the frame are normalised for the output by
/// statistics, and the first result (first, with the spread and the number of the samples its
/// integration kept in kept_spread) is in the frames' rejection normalisation, in which the
/// samples are judged. frames/drizzle.cpp describes the limits.
void reject_outliers(PreparedFrame& frame, DrizzlePlane& excess,
                     const FrameToReference& to_reference, const Image& first,
                     const KeptSpread& kept_spread, const IntegratedFrame& statistics,
                     const DrizzleOptions& options, const CurvatureScale& curvature_scale,
                     std::vector<std::uint64_t>& low, std::vector<std::uint64_t>& high,
                     const ExecutionContext& context);

} // namespace starbench::detail
