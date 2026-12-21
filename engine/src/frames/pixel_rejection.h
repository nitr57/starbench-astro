// SPDX-License-Identifier: GPL-3.0-or-later

// The mean of the samples of one pixel over a list of frames, with rejection of outlying samples.
// pixel_rejection.cpp names the published descriptions of the methods.

#pragma once

#include <starbench/frame_combination.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace starbench::detail {

/// The rejection settings of FrameCombinationOptions, with the method resolved (never
/// automatic).
struct RejectionSettings {
    FrameRejection method = FrameRejection::none;
    double sigma_low = 4.0;
    double sigma_high = 3.0;
    std::size_t min_max_low = 1;
    std::size_t min_max_high = 1;
    double percentile_low = default_percentile_low;
    double percentile_high = default_percentile_high;
};

/// What happened to one sample.
enum class SampleFate : std::uint8_t { kept, rejected_low, rejected_high };

/// The limits of percentile clipping: fractions of |m| below and above the median m, and on
/// which sides samples may be rejected at all.
struct PercentileLimits {
    double low = default_percentile_low;
    double high = default_percentile_high;
    bool clip_low = true;
    bool clip_high = true;
    /// Reject none where that would reject every kept sample (combine_frames), rather than all
    /// of them (integrate_frames).
    bool keep_some = false;
};

/// Percentile clipping of the kept samples of one pixel, in one pass: those with m - x > low |m|
/// are rejected low and those with x - m > high |m| rejected high, m the median of the kept
/// samples (the mean of the two middle ones for an even number). Samples whose fate is not kept
/// take no part. combine_frames and integrate_frames both reject with it. scratch is working
/// memory.
void percentile_clipping(std::span<const double> samples, std::span<SampleFate> fates,
                         const PercentileLimits& limits, std::vector<double>& scratch);

/// Combines the samples of one pixel. One object per thread: it holds the scratch space.
class PixelCombiner {
  public:
    explicit PixelCombiner(const RejectionSettings& settings) : settings_(settings) {}

    /// The mean of the samples that are kept, summed in the order given; fates receives the fate
    /// of each sample and must have the size of samples. The samples must be finite and at least
    /// one. The result depends only on the samples and their order, so it is the same on every
    /// thread.
    double combine(std::span<const double> samples, std::span<SampleFate> fates);

  private:
    /// The median of the kept samples (the mean of the two middle ones for an even number).
    double median_of_kept(std::span<const double> samples, std::span<const SampleFate> fates);
    /// The median of |sample - centre| over the kept samples.
    double mad_of_kept(std::span<const double> samples, std::span<const SampleFate> fates,
                       double centre);
    /// Rejects the kept samples outside centre - sigma_low x spread to centre + sigma_high x
    /// spread; returns whether any was rejected. If that would reject every sample, rejects none.
    bool reject_outside(std::span<const double> samples, std::span<SampleFate> fates, double centre,
                        double spread);
    /// The standard deviation (n - 1) of the kept samples; 0 for fewer than two.
    double deviation_of_kept(std::span<const double> samples, std::span<const SampleFate> fates);
    /// Rejects the kept samples with (centre - x) / spread > sigma_low or (x - centre) / spread >
    /// sigma_high and returns how many; if that would reject every sample, rejects none.
    std::size_t reject_beyond(std::span<const double> samples, std::span<SampleFate> fates,
                              double centre, double spread);
    void sigma_clipping(std::span<const double> samples, std::span<SampleFate> fates);
    void robust_sigma_clipping(std::span<const double> samples, std::span<SampleFate> fates);
    void winsorised_sigma_clipping(std::span<const double> samples, std::span<SampleFate> fates);
    void min_max(std::span<const double> samples, std::span<SampleFate> fates);
    void percentile(std::span<const double> samples, std::span<SampleFate> fates);

    RejectionSettings settings_;
    std::vector<double> scratch_;
    std::vector<std::pair<double, std::size_t>> order_;
};

} // namespace starbench::detail
