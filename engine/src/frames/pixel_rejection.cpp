// SPDX-License-Identifier: GPL-3.0-or-later

// Rejection of outlying samples of one pixel before the mean over a list of frames.
//
// Sources, published descriptions only:
//
// - Combining calibration frames into masters by averaging, with outliers such as cosmic-ray
//   hits removed first: S. B. Howell, "Handbook of CCD Astronomy", 2nd edition, Cambridge
//   University Press 2006, chapter 4.
// - Sigma clipping is the classical rejection of samples that lie more than k standard
//   deviations from the centre of the others, repeated until none is rejected. sigma_clipping
//   takes the median as the centre and the standard deviation of the kept samples as the
//   spread, as integrate_frames does (frames/integration_pixel.cpp names its description).
//   robust_sigma_clipping takes the spread as 1.4826 times the median absolute deviation (MAD),
//   which a few outliers hardly move (P. J. Rousseeuw and C. Croux, "Alternatives to the Median
//   Absolute Deviation", Journal of the American Statistical Association 88 (1993), 1273-1283;
//   see mad_to_standard_deviation in starbench/statistics.h); the MAD of few samples varies
//   much, so that form leaves out more samples of normally distributed data.
// - Percentile clipping, which leaves out samples further from the median than a fraction of
//   it, as integrate_frames does (frames/integration_pixel.cpp names its description). The
//   automatic choice of it for 3 to 5 frames follows the automatic rejection of a published
//   preprocessing script, which takes it below 6 frames (robyx, "WBPP 2.4.0 released",
//   PixInsight Forum, Pleiades Astrophoto, 2022-03-15,
//   https://pixinsight.com/forum/index.php?threads/wbpp-2-4-0-released.18182/, read
//   2026-12-13).
// - Trimming the most extreme order statistics (min_max) and winsorising them, that is, moving
//   samples beyond a bound onto the bound before the mean and the variance are taken: J. W. Tukey
//   and D. H. McLaughlin, "Less vulnerable confidence and significance procedures for location
//   based on a single sample: trimming/winsorization 1", Sankhya A 25 (1963), 331-352.
// - Estimating location and scale together by iterated winsorisation at c = 1.5 scale units,
//   with the scale corrected for the winsorising: P. J. Huber, "Robust Statistics", Wiley 1981,
//   on the simultaneous estimation of location and scale.
//
// The correction factor is derived here. For a standard normal variable Z winsorised at +-c,
// E[min(max(Z, -c), c)^2] = 2 Phi(c) - 1 - 2 c phi(c) + 2 c^2 (1 - Phi(c)), with Phi and phi the
// normal distribution and density. For c = 1.5 that is 0.778465, so the standard deviation of
// winsorised normal samples is 0.882307 times that of the samples, and 1 / 0.882307 = 1.133393
// turns it back into an estimate of the latter.

#include "frames/pixel_rejection.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>

namespace starbench::detail {

namespace {

constexpr double winsorising_bound = 1.5;
constexpr double winsorising_correction = 1.133393;
// The iteration of centre and spread stops when the spread changes by less than this fraction.
constexpr double winsorising_convergence = 5e-4;
constexpr int winsorising_iterations = 50;
// Sigma clipping needs this many samples to measure a centre and a spread.
constexpr std::size_t minimum_for_clipping = 3;

std::size_t kept_count(std::span<const SampleFate> fates) {
    return static_cast<std::size_t>(std::count(fates.begin(), fates.end(), SampleFate::kept));
}

// The median of values, which it reorders: the middle value, or the mean of the two middle values
// for an even number.
double median_in_place(std::vector<double>& values) {
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (n % 2 == 1) {
        return upper;
    }
    const double lower = *std::max_element(values.begin(), middle);
    return (lower + upper) / 2.0;
}

} // namespace

void percentile_clipping(std::span<const double> samples, std::span<SampleFate> fates,
                         const PercentileLimits& limits, std::vector<double>& scratch) {
    scratch.clear();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            scratch.push_back(samples[i]);
        }
    }
    if (scratch.empty()) {
        return;
    }
    const std::size_t kept = scratch.size();
    const double median = median_in_place(scratch);
    const double magnitude = std::abs(median);
    const double low_limit = limits.low * magnitude;
    const double high_limit = limits.high * magnitude;
    const auto is_low = [&](double value) { return limits.clip_low && median - value > low_limit; };
    const auto is_high = [&](double value) {
        return limits.clip_high && value - median > high_limit;
    };
    if (limits.keep_some) {
        std::size_t rejected = 0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept && (is_low(samples[i]) || is_high(samples[i]))) {
                ++rejected;
            }
        }
        if (rejected == kept) {
            return;
        }
    }
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (is_low(samples[i])) {
            fates[i] = SampleFate::rejected_low;
        } else if (is_high(samples[i])) {
            fates[i] = SampleFate::rejected_high;
        }
    }
}

double PixelCombiner::median_of_kept(std::span<const double> samples,
                                     std::span<const SampleFate> fates) {
    scratch_.clear();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            scratch_.push_back(samples[i]);
        }
    }
    return median_in_place(scratch_);
}

double PixelCombiner::mad_of_kept(std::span<const double> samples,
                                  std::span<const SampleFate> fates, double centre) {
    scratch_.clear();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            scratch_.push_back(std::abs(samples[i] - centre));
        }
    }
    return median_in_place(scratch_);
}

bool PixelCombiner::reject_outside(std::span<const double> samples, std::span<SampleFate> fates,
                                   double centre, double spread) {
    const double low = centre - settings_.sigma_low * spread;
    const double high = centre + settings_.sigma_high * spread;
    std::size_t rejected = 0;
    std::size_t kept = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (samples[i] < low || samples[i] > high) {
            ++rejected;
        } else {
            ++kept;
        }
    }
    if (rejected == 0 || kept == 0) {
        return false;
    }
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (samples[i] < low) {
            fates[i] = SampleFate::rejected_low;
        } else if (samples[i] > high) {
            fates[i] = SampleFate::rejected_high;
        }
    }
    return true;
}

double PixelCombiner::deviation_of_kept(std::span<const double> samples,
                                        std::span<const SampleFate> fates) {
    std::size_t n = 0;
    double sum = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            sum += samples[i];
            ++n;
        }
    }
    if (n < 2) {
        return 0.0;
    }
    const double mean = sum / static_cast<double>(n);
    double squares = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            squares += (samples[i] - mean) * (samples[i] - mean);
        }
    }
    return std::sqrt(squares / static_cast<double>(n - 1));
}

std::size_t PixelCombiner::reject_beyond(std::span<const double> samples,
                                         std::span<SampleFate> fates, double centre,
                                         double spread) {
    // The comparison of integrate_frames' sigma test (frames/integration_pixel.cpp), written the
    // same way so that both decide every sample alike.
    const auto is_low = [&](double value) {
        return (centre - value) / spread > settings_.sigma_low;
    };
    const auto is_high = [&](double value) {
        return (value - centre) / spread > settings_.sigma_high;
    };
    std::size_t rejected = 0;
    std::size_t kept = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (is_low(samples[i]) || is_high(samples[i])) {
            ++rejected;
        } else {
            ++kept;
        }
    }
    if (rejected == 0 || kept == 0) {
        return 0;
    }
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (is_low(samples[i])) {
            fates[i] = SampleFate::rejected_low;
        } else if (is_high(samples[i])) {
            fates[i] = SampleFate::rejected_high;
        }
    }
    return rejected;
}

void PixelCombiner::sigma_clipping(std::span<const double> samples, std::span<SampleFate> fates) {
    // The classic form, with the arithmetic of integrate_frames' sigma_clipping: the test is
    // repeated while it rejects samples and more than minimum_for_clipping remain.
    std::size_t n = kept_count(fates);
    if (n < minimum_for_clipping) {
        return;
    }
    std::size_t rejected = 0;
    do {
        const double centre = median_of_kept(samples, fates);
        const double spread = deviation_of_kept(samples, fates);
        if (!(spread > 0.0)) {
            return;
        }
        rejected = reject_beyond(samples, fates, centre, spread);
        n -= rejected;
    } while (rejected > 0 && n > minimum_for_clipping);
}

void PixelCombiner::robust_sigma_clipping(std::span<const double> samples,
                                          std::span<SampleFate> fates) {
    // Every pass that continues rejects at least one sample, so there are fewer passes than
    // samples.
    while (kept_count(fates) >= minimum_for_clipping) {
        const double centre = median_of_kept(samples, fates);
        const double spread = mad_to_standard_deviation * mad_of_kept(samples, fates, centre);
        if (!(spread > 0.0) || !reject_outside(samples, fates, centre, spread)) {
            return;
        }
    }
}

void PixelCombiner::winsorised_sigma_clipping(std::span<const double> samples,
                                              std::span<SampleFate> fates) {
    while (true) {
        const std::size_t n = kept_count(fates);
        if (n < minimum_for_clipping) {
            return;
        }
        double centre = median_of_kept(samples, fates);
        double spread = mad_to_standard_deviation * mad_of_kept(samples, fates, centre);
        if (!(spread > 0.0)) {
            // More than half of the samples are equal; start from the standard deviation.
            double sum = 0.0;
            for (std::size_t i = 0; i < samples.size(); ++i) {
                if (fates[i] == SampleFate::kept) {
                    sum += (samples[i] - centre) * (samples[i] - centre);
                }
            }
            spread = std::sqrt(sum / static_cast<double>(n - 1));
            if (!(spread > 0.0)) {
                return;
            }
        }
        for (int iteration = 0; iteration < winsorising_iterations; ++iteration) {
            const double low = centre - winsorising_bound * spread;
            const double high = centre + winsorising_bound * spread;
            double sum = 0.0;
            for (std::size_t i = 0; i < samples.size(); ++i) {
                if (fates[i] == SampleFate::kept) {
                    sum += std::clamp(samples[i], low, high);
                }
            }
            const double mean = sum / static_cast<double>(n);
            double squares = 0.0;
            for (std::size_t i = 0; i < samples.size(); ++i) {
                if (fates[i] == SampleFate::kept) {
                    const double deviation = std::clamp(samples[i], low, high) - mean;
                    squares += deviation * deviation;
                }
            }
            const double next =
                winsorising_correction * std::sqrt(squares / static_cast<double>(n - 1));
            const bool converged = std::abs(next - spread) <= winsorising_convergence * spread;
            centre = mean;
            spread = next;
            if (converged || !(spread > 0.0)) {
                break;
            }
        }
        if (!(spread > 0.0) || !reject_outside(samples, fates, centre, spread)) {
            return;
        }
    }
}

void PixelCombiner::min_max(std::span<const double> samples, std::span<SampleFate> fates) {
    const std::size_t n = samples.size();
    // Compared without adding the two counts, whose sum may not fit.
    if (settings_.min_max_low >= n || settings_.min_max_high >= n - settings_.min_max_low) {
        return;
    }
    // Equal samples are ordered by their frame, so that the same frames are counted on every
    // run.
    order_.clear();
    for (std::size_t i = 0; i < n; ++i) {
        order_.emplace_back(samples[i], i);
    }
    std::sort(order_.begin(), order_.end());
    for (std::size_t k = 0; k < settings_.min_max_low; ++k) {
        fates[order_[k].second] = SampleFate::rejected_low;
    }
    for (std::size_t k = 0; k < settings_.min_max_high; ++k) {
        fates[order_[n - 1 - k].second] = SampleFate::rejected_high;
    }
}

void PixelCombiner::percentile(std::span<const double> samples, std::span<SampleFate> fates) {
    PercentileLimits limits;
    limits.low = settings_.percentile_low;
    limits.high = settings_.percentile_high;
    limits.keep_some = true;
    percentile_clipping(samples, fates, limits, scratch_);
}

double PixelCombiner::combine(std::span<const double> samples, std::span<SampleFate> fates) {
    std::fill(fates.begin(), fates.end(), SampleFate::kept);
    switch (settings_.method) {
    case FrameRejection::sigma_clipping:
        sigma_clipping(samples, fates);
        break;
    case FrameRejection::winsorised_sigma_clipping:
        winsorised_sigma_clipping(samples, fates);
        break;
    case FrameRejection::robust_sigma_clipping:
        robust_sigma_clipping(samples, fates);
        break;
    case FrameRejection::min_max:
        min_max(samples, fates);
        break;
    case FrameRejection::percentile_clipping:
        percentile(samples, fates);
        break;
    case FrameRejection::none:
    case FrameRejection::automatic:
        break;
    }
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            sum += samples[i];
            ++count;
        }
    }
    return sum / static_cast<double>(count);
}

} // namespace starbench::detail
