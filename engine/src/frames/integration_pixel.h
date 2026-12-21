// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic of one pixel of integrate_frames (starbench/integration.h): the rejection of
// outlying samples and the combination of those kept, and the scale estimators of the frames.
// integration_pixel.cpp names the published descriptions of the methods.

#pragma once

#include "frames/pixel_rejection.h"

#include <starbench/integration.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace starbench::detail {

/// The rejection settings of IntegrationOptions.
struct PixelRejectionSettings {
    IntegrationRejection method = IntegrationRejection::none;
    double sigma_low = 4.0;
    double sigma_high = 3.0;
    std::size_t min_max_low = 1;
    std::size_t min_max_high = 1;
    double percentile_low = 0.2;
    double percentile_high = 0.1;
    bool clip_low = true;
    bool clip_high = true;
    double sensor_gain = 1.0;
    double sensor_read_noise = 10.0;
    double sensor_scale_noise = 0.0;
    double sensor_full_scale = 65535.0;
    /// Winsorised sigma clipping: kept samples more than this many spreads from the median are
    /// rejected at the start of every pass; 0 for none.
    double winsorisation_cutoff = 5.0;
    double linear_fit_low = 5.0;
    double linear_fit_high = 4.0;
    double esd_outliers = 0.3;
    double esd_significance = 0.05;
    double esd_low_relaxation = 1.0;
};

/// The constants of the methods.
inline constexpr double winsorising_bound = 1.5;
/// The correction of the standard deviation of samples winsorised at 1.5 standard deviations,
/// as the documented winsorised sigma clipping gives it (robust_winsorised_sigma_clipping uses
/// the derived 1.133393, pixel_rejection.cpp).
inline constexpr double documented_winsorising_correction = 1.134;
/// The correction of robust_winsorised_sigma_clipping, combine_frames' (pixel_rejection.cpp).
inline constexpr double robust_winsorising_correction = 1.133393;
inline constexpr double winsorising_convergence = 5e-4;
inline constexpr int winsorising_iterations = 50;
/// The iterated clipping methods start with at least this many samples and go on while more
/// than this many remain.
inline constexpr std::size_t least_for_clipping = 3;
/// sqrt(pi / 2): the mean absolute deviation of normal samples times this is their standard
/// deviation.
inline constexpr double average_deviation_to_standard_deviation = 1.2533141373155001;
/// The square root of the biweight midvariance (c = 9) of normal samples, in standard
/// deviations: the asymptotic value, by numerical integration.
inline constexpr double biweight_normal_value = 1.009179;
inline constexpr double biweight_tuning = 9.0;
/// Averaged sigma clipping: the factor of a row counts where its pixels' samples less one per
/// pixel add up to at least this many; in a row with fewer, nothing is clipped.
inline constexpr std::uint64_t least_averaged_degrees = 16;
/// Averaged sigma clipping: the terms of a row are added in runs of this many columns, whose sums
/// are then added in their order (AveragedRow), so that threads can measure the runs of a row
/// apart.
inline constexpr std::size_t averaged_run_columns = 512;
/// Linear fit clipping starts with at least this many kept samples.
inline constexpr std::size_t least_for_linear_fit = 5;
/// Linear fit clipping: the spread of the samples about the fitted line is this many mean
/// absolute deviations from it.
inline constexpr double linear_fit_deviations = 2.0;
/// Linear fit clipping: a spread at most this share of the largest sample is rounding, not
/// spread, and ends the clipping of the pixel.
inline constexpr double least_linear_fit_spread = 1e-12;
/// Linear fit clipping: samples within this share of the largest sample of the fitted line lie on
/// it, and are tried as the next pivot where the descent stalls.
inline constexpr double linear_fit_on_line = 1e-9;

/// The quantile of Student's t distribution with the given degrees of freedom (at least 1) at
/// probability p (0 < p < 1).
[[nodiscard]] double student_t_quantile(double p, double degrees_of_freedom);

/// The critical values of the generalised extreme Studentised deviate test at significance alpha
/// for a sample of n values, n = 0 ... largest (0 for n below 3): (n - 1) t / sqrt((n - 2 + t^2)
/// n), with t the quantile of Student's t at 1 - alpha / (2 n) with n - 2 degrees of freedom.
[[nodiscard]] std::vector<double> esd_critical_values(double alpha, std::size_t largest);

/// What sensor noise clipping needs of the frame of each judged sample: the rejection
/// normalisation that made the sample, x = (v - offset) scale + reference (reference with the
/// local normalisation's offset at the pixel added), so that the centre can be taken back into
/// the frame's own units; and the factor of the model's noise there, the normalisation's scale
/// times the frame's measured excess (IntegratedFrame::sensor_excess).
struct SensorSample {
    double offset = 0.0;
    double scale = 1.0;
    double reference = 0.0;
    double factor = 1.0;
};

/// What one pixel adds to the factor of averaged sigma clipping of its row: with n judged samples
/// x (at least three) and their median m above 0, the sum of (x - m)^2 / m over the samples in
/// their order, and n; nothing (0 and 0) otherwise.
struct AveragedTerms {
    double sum = 0.0;
    std::uint64_t count = 0;
};

/// The terms of one pixel's judged samples; scratch is working memory.
[[nodiscard]] AveragedTerms averaged_terms(std::span<const double> samples,
                                           std::vector<double>& scratch);

/// The terms of a run of averaged_run_columns columns of a row (the last run may be shorter):
/// those of its pixels added in the order of the columns (sum = sum + pixel.sum, from 0); and of
/// a row: those of its runs added in their order.
struct AveragedRow {
    double sum = 0.0;
    std::uint64_t count = 0;
    std::uint64_t pixels = 0;

    void add(const AveragedTerms& terms) noexcept {
        if (terms.count > 0) {
            sum = sum + terms.sum;
            count += terms.count;
            ++pixels;
        }
    }
    void add(const AveragedRow& run) noexcept {
        sum = sum + run.sum;
        count += run.count;
        pixels += run.pixels;
    }
    /// The factor s of the row, sqrt(sum / (count - 1)), where count - pixels is at least
    /// least_averaged_degrees; 0 otherwise.
    [[nodiscard]] double factor() const;
};

/// Rejects outlying samples of one pixel. One object per thread: it holds the scratch space.
class PixelRejector {
  public:
    /// esd_critical holds esd_critical_values for generalised_esd: for at least as many values
    /// as there are frames.
    explicit PixelRejector(const PixelRejectionSettings& settings,
                           std::span<const double> esd_critical = {})
        : settings_(settings), esd_critical_(esd_critical) {}

    /// Rejects among the samples whose fate is kept; the others are left as they are and take no
    /// part. The samples must be finite. The result depends only on the samples, their order and
    /// their fates, so it is the same on every thread. sensor_noise_clipping takes the frame of
    /// each sample from sensor (one per sample); without, every sample counts as normalised by
    /// nothing, with a factor of 1.
    void reject(std::span<const double> samples, std::span<SampleFate> fates,
                std::span<const SensorSample> sensor = {});

    /// Averaged sigma clipping: the factor s of the row of the next pixels (AveragedRow::factor),
    /// whose spread is s sqrt(c) at the median c of their kept samples; 0 clips nothing.
    void set_averaged_factor(double factor) noexcept { averaged_factor_ = factor; }

  private:
    double median_of_kept(std::span<const double> samples, std::span<const SampleFate> fates);
    /// The standard deviation of the kept samples, divided by n - 1.
    static double deviation_of_kept(std::span<const double> samples,
                                    std::span<const SampleFate> fates);
    /// Rejects kept samples with (centre - x) / spread > sigma_low or (x - centre) / spread >
    /// sigma_high (as clip_low and clip_high allow); returns the number rejected.
    std::size_t sigma_test(std::span<const double> samples, std::span<SampleFate> fates,
                           double centre, double spread) const;
    /// sigma_test with other limits.
    std::size_t sigma_test(std::span<const double> samples, std::span<SampleFate> fates,
                           double centre, double spread, double low, double high) const;
    /// combine_frames' rejection test: outside centre - sigma_low spread to centre + sigma_high
    /// spread, and none if that would reject every kept sample.
    bool robust_test(std::span<const double> samples, std::span<SampleFate> fates, double centre,
                     double spread) const;
    void min_max(std::span<const double> samples, std::span<SampleFate> fates);
    void percentile(std::span<const double> samples, std::span<SampleFate> fates);
    void sigma_clipping(std::span<const double> samples, std::span<SampleFate> fates);
    void winsorised(std::span<const double> samples, std::span<SampleFate> fates);
    void averaged(std::span<const double> samples, std::span<SampleFate> fates);
    void sensor_noise(std::span<const double> samples, std::span<SampleFate> fates,
                      std::span<const SensorSample> sensor);
    void robust_sigma(std::span<const double> samples, std::span<SampleFate> fates);
    void robust_winsorised(std::span<const double> samples, std::span<SampleFate> fates);
    void linear_fit(std::span<const double> samples, std::span<SampleFate> fates);
    void generalised_esd(std::span<const double> samples, std::span<SampleFate> fates);

    PixelRejectionSettings settings_;
    std::span<const double> esd_critical_;
    double averaged_factor_ = 0.0;
    std::vector<double> scratch_;
    std::vector<double> winsorised_;
    std::vector<std::pair<double, std::size_t>> order_;
    std::vector<std::pair<double, std::size_t>> slopes_;
};

/// The value of a pixel from its kept samples: the weighted mean (summed in the order given, in
/// double precision), the median, the minimum or the maximum. NaN if no sample is kept. scratch
/// is working memory.
[[nodiscard]] double combine_kept(IntegrationCombination combination,
                                  std::span<const double> samples, std::span<const double> weights,
                                  std::span<const SampleFate> fates, std::vector<double>& scratch);

/// The standard deviation of the kept samples about their mean, unweighted and divided by n - 1;
/// 0 where fewer than two are kept. The deviations d from the first kept sample are summed in the
/// order of the samples, as sum = sum + d and squares = squares + d d, and the variance is
/// (squares - sum sum / n) / (n - 1), 0 if that is not above 0; with mean not null, the mean
/// they are about, first + sum / n, goes there (0 where none is kept). frames/integration.comp
/// does the same operations, so the device gives the same bits.
[[nodiscard]] double kept_deviation(std::span<const double> samples,
                                    std::span<const SampleFate> fates, double* mean = nullptr);

/// The median of values, which it reorders: the middle value, or the mean of the two middle
/// values for an even number; NaN for none.
[[nodiscard]] double median_in_place(std::span<double> values);

/// The scale of values by the estimator, as ScaleEstimator describes it, around their median;
/// values is reordered. 0 for fewer than two values or no spread.
[[nodiscard]] double scale_of(ScaleEstimator estimator, std::span<double> values, double median);

/// The same, with deviations as working memory, which a caller that measures many sets of values
/// keeps from one to the next.
[[nodiscard]] double scale_of(ScaleEstimator estimator, std::span<double> values, double median,
                              std::vector<double>& deviations);

} // namespace starbench::detail
