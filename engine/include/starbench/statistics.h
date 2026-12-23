// SPDX-License-Identifier: GPL-3.0-or-later

// Statistics of the samples of an image, per channel.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace starbench {

/// Factor that turns the median absolute deviation (MAD) of normally distributed data into an
/// estimate of their standard deviation: 1 / q(3/4) = 1.4826 (to five significant digits), where
/// q is the quantile function of the standard normal distribution. See P. J. Rousseeuw
/// and C. Croux, "Alternatives to the Median Absolute Deviation", Journal of the American
/// Statistical Association 88 (1993), 1273-1283, section 1.
inline constexpr double mad_to_standard_deviation = 1.4826;

/// Factor that turns the average absolute deviation from the median of normally distributed data
/// into an estimate of their standard deviation: sqrt(pi / 2), since the mean of |x - mu| is
/// sigma sqrt(2 / pi) for the normal distribution.
inline constexpr double average_deviation_to_standard_deviation = 1.2533141373155001;

/// The square root of the biweight midvariance (tuning constant 9, below) of normally distributed
/// data in units of their standard deviation, its asymptotic value by numerical integration:
/// dividing the square root by it estimates the standard deviation. Integration uses the same
/// value (integration.h, ScaleEstimator::biweight_midvariance).
inline constexpr double biweight_to_standard_deviation = 1.009179;

/// The tuning constant c of the biweight midvariance, in MADs: samples further than c MAD from
/// the median have no weight.
inline constexpr double biweight_tuning_constant = 9.0;

/// A pixel of an image: column x and row y, counted from 0 at the top left.
struct PixelIndex {
    std::size_t x = 0;
    std::size_t y = 0;

    friend bool operator==(const PixelIndex&, const PixelIndex&) = default;
};

/// A rectangle of pixels: the columns x to x + width - 1 of the rows y to y + height - 1.
struct PixelRectangle {
    std::size_t x = 0;
    std::size_t y = 0;
    std::size_t width = 0;
    std::size_t height = 0;

    friend bool operator==(const PixelRectangle&, const PixelRectangle&) = default;
};

/// Statistics of the samples of one channel.
///
/// NaN and infinite samples are counted in non_finite_count and ignored by every other value. A
/// channel without any finite sample has finite_count 0, and minimum, maximum, mean,
/// standard_deviation, median and mad are NaN.
///
/// With StatisticsOptions, the samples are those of a region and a mask, and finite samples at or
/// outside a range are counted in out_of_range_count and ignored too; the values are then of the
/// count samples that remain. A value that was not asked for and not needed for another is NaN.
struct ChannelStatistics {
    /// Number of finite samples.
    std::size_t finite_count = 0;
    /// Number of NaN and infinite samples.
    std::size_t non_finite_count = 0;

    double minimum = std::numeric_limits<double>::quiet_NaN();
    double maximum = std::numeric_limits<double>::quiet_NaN();
    double mean = std::numeric_limits<double>::quiet_NaN();
    /// Population standard deviation: the square root of the mean squared deviation from the
    /// mean (divided by the number of samples, not by one less). 0 for a single sample.
    double standard_deviation = std::numeric_limits<double>::quiet_NaN();
    /// The middle value of the sorted samples; for an even number of samples, the mean of the two
    /// middle values. Exact: no histogram or sampling approximation.
    double median = std::numeric_limits<double>::quiet_NaN();
    /// Median absolute deviation from the median: the median (same rule as above) of
    /// |sample - median|, unscaled. Multiply by mad_to_standard_deviation for an estimate of the
    /// standard deviation that, unlike standard_deviation, is hardly affected by stars and other
    /// outliers. The deviations are computed in double precision; the result is exact up to that
    /// rounding.
    double mad = std::numeric_limits<double>::quiet_NaN();

    /// Number of samples the values are of: finite_count less out_of_range_count.
    std::size_t count = 0;
    /// Number of finite samples left out by the range of StatisticsOptions; 0 without one.
    std::size_t out_of_range_count = 0;
    /// Number of the samples counted (count) that equal minimum, and that equal maximum; 0 without
    /// samples. One at the maximum is a hot pixel or the core of one star; thousands are a
    /// clipped image. -0 and +0 are equal.
    std::size_t minimum_count = 0;
    std::size_t maximum_count = 0;
    /// Population variance: the square of standard_deviation, the mean squared deviation from
    /// the mean.
    double variance = std::numeric_limits<double>::quiet_NaN();
    /// Average absolute deviation from the median: the mean of |sample - median|, unscaled.
    /// Multiply by average_deviation_to_standard_deviation for an estimate of the standard
    /// deviation.
    double average_deviation = std::numeric_limits<double>::quiet_NaN();
    /// Biweight midvariance (F. Mosteller and J. W. Tukey, "Data Analysis and Regression",
    /// Addison-Wesley 1977; T. C. Beers, K. Flynn and K. Gebhardt, The Astronomical Journal 100
    /// (1990), 32, equation 9): with M the median, u = (x - M) / (c MAD), c =
    /// biweight_tuning_constant, and both sums over the samples with |u| < 1,
    ///
    ///     n sum (x - M)^2 (1 - u^2)^4 / [sum (1 - u^2)(1 - 5 u^2)]^2,
    ///
    /// n the count of all samples. A variance: its square root, the biweight scale, divided by
    /// biweight_to_standard_deviation estimates the standard deviation. 0 where the MAD is 0.
    double biweight_midvariance = std::numeric_limits<double>::quiet_NaN();
    /// The noise of the samples, in their units: the engine's multiscale noise estimator, the
    /// standard deviation of the first detail layer of the starlet transform, over the layer's
    /// factor for white noise, where none of the first four layers holds significant structure
    /// (the multiresolution support; Starck and Murtagh, PASP 110 (1998) 193;
    /// docs/methods/noise-estimation.md). It assumes noise that is independent from pixel to pixel.
    /// 0 if no coefficient is usable or the samples show no noise.
    double noise = std::numeric_limits<double>::quiet_NaN();
    /// The first pixel in row-major order (top row first, each from the left) whose sample
    /// equals minimum, and the same for maximum; none unless asked for or without samples.
    std::optional<PixelIndex> minimum_position;
    std::optional<PixelIndex> maximum_position;
};

/// Which statistics image_statistics computes. The counts, minimum, maximum (with
/// minimum_count and maximum_count), mean, standard deviation and variance come from one pass over
/// the samples and are always computed; each of the others costs one pass or more and is computed
/// only when it is asked for or needed by another one asked for (the median for the deviations from
/// it, the MAD for the biweight midvariance).
struct StatisticsSet {
    bool median = true;
    bool mad = true;
    bool average_deviation = false;
    bool biweight_midvariance = false;
    /// minimum_position and maximum_position.
    bool extreme_positions = false;
    /// The multiscale noise estimate; it holds two planes of the region's size besides the image.
    bool noise = false;

    friend bool operator==(const StatisticsSet&, const StatisticsSet&) = default;
};

/// The range of sample values that count: samples at or below low and at or above high are left
/// out (counted in out_of_range_count), such as the black edges of a registered stack (0) and
/// saturated stars (1). Both must be finite, low below high.
struct StatisticsRange {
    double low = 0.0;
    double high = 1.0;

    friend bool operator==(const StatisticsRange&, const StatisticsRange&) = default;
};

/// What image_statistics measures and of which samples.
struct StatisticsOptions {
    StatisticsSet compute;
    /// The pixels measured; the whole image without one. It must lie within the image and not be
    /// empty.
    std::optional<PixelRectangle> region;
    /// The range of values that count; every finite sample without one.
    std::optional<StatisticsRange> range;
    /// Which pixels count: one weight per pixel of the image (width x height, row by row), such
    /// as the weights of a selection; a pixel counts where its weight is above 0, or, with
    /// mask_inverted, below 1 (where the inverted selection's weight 1 - w is above 0). The
    /// weights only choose pixels; they do not weigh the samples. Empty for every pixel.
    std::span<const float> mask;
    bool mask_inverted = false;
};

/// Statistics of every channel of an image, in channel order. An empty image gives an empty
/// list.
///
/// Sums are accumulated in double precision, per block of a fixed size and then over the blocks
/// in a fixed order, so the result is the same with any number of threads. The context's thread
/// limit, cancellation flag (ProcessCancelled is thrown) and progress callback are honoured; the
/// last progress report is 1.
[[nodiscard]] std::vector<ChannelStatistics> image_statistics(const Image& image,
                                                              const ExecutionContext& context = {});

/// The same with options: the statistics asked for, of the samples of the region and the mask
/// within the range. The values that both compute are the same, bit for bit, as without options
/// for the default options (the whole image, every finite sample, the median and the MAD). The
/// median and the MAD are exact order statistics; no sample is skipped. Throws
/// std::invalid_argument for a region that is empty or does not lie within the image, a range
/// that is not finite or whose low is not below its high, and a mask of another size.
[[nodiscard]] std::vector<ChannelStatistics> image_statistics(const Image& image,
                                                              const StatisticsOptions& options,
                                                              const ExecutionContext& context = {});

/// The statistics of the luminance of a colour image, with the options: of Y = 0.2126 R + 0.7152
/// G + 0.0722 B (Recommendation ITU-R BT.709-6, item 3.2), computed per pixel in double
/// precision and rounded to float, as extract_luminance with LuminanceKind::luminance gives it
/// (channels.h); a NaN in any channel gives NaN. For linear images, where it is proportional to
/// the light. It holds one plane of the image's size while it measures. Throws ProcessError for
/// an image without three channels, and what image_statistics throws.
[[nodiscard]] ChannelStatistics luminance_statistics(const Image& image,
                                                     const StatisticsOptions& options = {},
                                                     const ExecutionContext& context = {});

} // namespace starbench
