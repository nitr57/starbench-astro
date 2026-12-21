// SPDX-License-Identifier: GPL-3.0-or-later

// Rejection and combination of the samples of one pixel for integrate_frames, and the scale
// estimators of the frames.
//
// Sources, published descriptions only:
//
// - Sigma clipping, winsorised sigma clipping, averaged sigma clipping, percentile clipping and
//   range rejection as the reference documentation of the tool ImageIntegration of PixInsight
//   documents them in pseudo-code (Pleiades Astrophoto, generated 2014-02-18, section "Pixel
//   Rejection", https://pixinsight.com/doc/tools/ImageIntegration/ImageIntegration.html, no
//   longer served there and read in the copy of 2024-04-19 at https://web.archive.org): the
//   median as the centre, the standard deviation of the kept samples as the spread, and iteration
//   while samples are rejected and more than three remain. The winsorised variant clamps the
//   samples to the median +- 1.5 spreads, recentres on the median of the clamped samples and
//   takes 1.134 times their standard deviation, until the spread changes by less than 0.05 %.
// - Averaged sigma clipping and the sensor noise model come from the help text of the
//   image-combination task of the National Optical Astronomy Observatory ("imcombine":
//   avsigclip and ccdclip) and from J. C. Shaw and K. Horne, "Noise model-based cosmic ray
//   rejection for WF/PC images", in Astronomical Data Analysis Software and Systems I, ASP
//   Conference Series 25 (1992), 311: the noise of a pixel in data numbers is
//   sqrt((r / g)^2 + I / g + (S I)^2), with the read noise r in electrons, the gain g in
//   electrons per data number, the signal I and the scale noise S. Averaged sigma clipping as
//   that help text describes it and as its source computes it (IRAF, Association of
//   Universities for Research in Astronomy, licence in its file COPYRIGHT; the help text
//   pkg/images/immatch/doc/imcombine.hlp and pkg/images/immatch/src/imcombine/src/icaclip.gx,
//   procedures ic_aavsigclip and ic_mavsigclip, read 2026-12-13 at
//   https://github.com/iraf-community/iraf; no code taken):
//   the factor of the noise model is measured once on each line of the image, as the mean of
//   (x - m)^2 / m over every sample of every pixel of at least three samples (n - 1, n all
//   those samples), m the median of the pixel (or the mean without its lowest and highest
//   sample); then each pixel is clipped at its median with the spread factor sqrt(m), the
//   median recomputed after each pass and the factor kept.
// - Winsorising: J. W. Tukey and D. H. McLaughlin, Sankhya A 25 (1963), 331-352; P. J. Huber,
//   "Robust Statistics", Wiley 1981. Trimming the extreme order statistics (min/max): the same
//   paper of Tukey and McLaughlin.
// - Linear fit clipping as the same documentation describes it in pseudo-code: the sorted kept
//   samples are fitted by a straight line over their ranks by least absolute deviation, and
//   samples more than linear_fit_low spreads below or linear_fit_high spreads above the line are
//   rejected, while samples are rejected and at least five remain; at least five samples to
//   start. The least-absolute-deviation line: G. Bassett and R. Koenker, Journal of the American
//   Statistical Association 73 (1978), 618; a best line passes through two of the points, and the
//   best line through a given point has the weighted median of the slopes to the other points.
//   It is found by descent from point to point on the line (G. O. Wesolowsky, Communications in
//   Statistics - Simulation and Computation 10 (1981), 479-491); where more than two points lie
//   on a line, as with quantised samples, each of them is tried as the next pivot.
// - See NIST/SEMATECH, e-Handbook of Statistical Methods, section 1.3.5.17.3,
//   https://www.itl.nist.gov/div898/handbook/eda/section3/eda35h3.htm, for the two-sided test
//   and an example at significance 0.05. A low relaxation of 1 leaves both tails symmetric.
//   See IntegrationOptions in starbench/integration.h for the outlier cap, winsorisation
//   cutoff and counting of range rejections in the maps.
// - The generalised extreme Studentised deviate test: B. Rosner, Technometrics 25 (1983),
//   165-172: the most deviating sample (from the mean, in standard deviations of the remaining
//   samples, n - 1) is removed up to r times, and the largest i whose deviation exceeds the
//   critical value lambda_i = (n - i) t / sqrt((n - i - 1 + t^2) (n - i + 1)), t the quantile of
//   Student's t at 1 - alpha / (2 (n - i + 1)) with n - i - 1 degrees of freedom, gives the
//   number of outliers. Student's t from the regularised incomplete beta function, by its
//   continued fraction (NIST Digital Library of Mathematical Functions, 8.17.22, and 8.17.4 for
//   the symmetry).
// - The robust variants are those of combine_frames (pixel_rejection.cpp), with the same
//   arithmetic, so that both give the same samples; combine_frames' sigma_clipping is the one
//   here.
// - Scale estimators: the median absolute deviation (F. R. Hampel, Journal of the American
//   Statistical Association 69 (1974), 383; P. J. Rousseeuw and C. Croux, ibid. 88 (1993), 1273),
//   the mean absolute deviation from the median, and the biweight midvariance (T. C. Beers,
//   K. Flynn and K. Gebhardt, The Astronomical Journal 100 (1990), 32, equation 9; F. Mosteller
//   and J. W. Tukey, "Data Analysis and Regression", Addison-Wesley 1977).
//
// Choices where the descriptions leave the details open: the standard deviation divides by
// n - 1; a spread of 0 (or a median of 0 or less for averaged sigma clipping) ends the clipping
// of the pixel; the iterated methods start with at least three kept samples; averaged sigma
// clipping measures its factor on the median of each pixel (the help text's mclip), leaves out
// pixels whose median is 0 or less (the source takes at least 1 data number, which normalised
// samples do not have), adds the terms in runs of 512 columns and has no factor (and clips
// nothing) in a row whose samples less one per pixel are fewer than 16, judges the samples
// after the rejection normalisation rather than in each frame's units, and iterates while more
// than three samples remain, as the other methods do (the source: while at least three
// remain); the winsorised samples are clamped again on every inner pass, as the pseudo-code does,
// at most 50 times; the percentile limits are fractions of |m|; the sensor model takes the signal
// as the median of the normalised samples taken back into the units of each sample's own frame (the
// help text of "imcombine" evaluates its model at the level of each scaled image too; read
// 2026-12-12 at https://iraf.readthedocs.io/en/latest/tasks/images/immatch/imcombine.html), at 0
// where that is negative, and carries the model's noise through the frame's normalisation scale and
// its measured excess (SensorSample), so that each sample has a spread of its own, at least the
// kept samples' own spread (1.4826 times their MAD about the centre); a sample with too little
// spread is kept. Linear fit clipping takes the spread about the line as twice the mean absolute
// deviation from it, and ranks the kept samples anew in every pass; the winsorised cutoff measures
// in the spread of the pass (the standard deviation about the median) and rejects before the
// winsorising; generalised ESD divides the deviations of samples below the mean by the relaxation,
// takes at most floor(share n) and at most n - 2 samples, and counts a sample below the mean as
// rejected low.

#include "frames/integration_pixel.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace starbench::detail {

namespace {

std::size_t kept_count(std::span<const SampleFate> fates) {
    return static_cast<std::size_t>(std::count(fates.begin(), fates.end(), SampleFate::kept));
}

// The standard deviation of values, divided by n - 1 (0 for fewer than two).
double deviation_of(std::span<const double> values) {
    const std::size_t n = values.size();
    if (n < 2) {
        return 0.0;
    }
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    const double mean = sum / static_cast<double>(n);
    double squares = 0.0;
    for (const double value : values) {
        squares += (value - mean) * (value - mean);
    }
    return std::sqrt(squares / static_cast<double>(n - 1));
}

// The continued fraction of the regularised incomplete beta function I_x(a, b) (DLMF 8.17.22),
// by the modified method of Lentz; for x below (a + 1) / (a + b + 2).
double beta_fraction(double a, double b, double x) {
    constexpr double tiny = 1e-300;
    constexpr double accuracy = 1e-15;
    const auto guarded = [](double value) { return std::abs(value) < tiny ? tiny : value; };
    double c = 1.0;
    double d = 1.0 / guarded(1.0 - (a + b) * x / (a + 1.0));
    double fraction = d;
    for (int m = 1; m <= 1000; ++m) {
        const double md = m;
        // The even and the odd term of step m.
        const double even = md * (b - md) * x / ((a + 2.0 * md - 1.0) * (a + 2.0 * md));
        d = 1.0 / guarded(1.0 + even * d);
        c = guarded(1.0 + even / c);
        fraction *= d * c;
        const double odd = -(a + md) * (a + b + md) * x / ((a + 2.0 * md) * (a + 2.0 * md + 1.0));
        d = 1.0 / guarded(1.0 + odd * d);
        c = guarded(1.0 + odd / c);
        const double step = d * c;
        fraction *= step;
        if (std::abs(step - 1.0) < accuracy) {
            break;
        }
    }
    return fraction;
}

// I_x(a, b) for 0 <= x <= 1.
double regularised_beta(double a, double b, double x) {
    if (x <= 0.0) {
        return 0.0;
    }
    if (x >= 1.0) {
        return 1.0;
    }
    const double front = std::exp(std::lgamma(a + b) - std::lgamma(a) - std::lgamma(b) +
                                  a * std::log(x) + b * std::log1p(-x));
    if (x < (a + 1.0) / (a + b + 2.0)) {
        return front * beta_fraction(a, b, x) / a;
    }
    return 1.0 - front * beta_fraction(b, a, 1.0 - x) / b;
}

// The share of Student's t distribution with nu degrees of freedom above t >= 0.
double student_t_upper(double t, double nu) {
    return 0.5 * regularised_beta(0.5 * nu, 0.5, nu / (nu + t * t));
}

} // namespace

double student_t_quantile(double p, double degrees_of_freedom) {
    if (p == 0.5) {
        return 0.0;
    }
    if (p < 0.5) {
        return -student_t_quantile(1.0 - p, degrees_of_freedom);
    }
    const double upper = 1.0 - p;
    // The upper share falls as t rises: bisection between bounds that enclose it.
    double low = 0.0;
    double high = 1.0;
    while (student_t_upper(high, degrees_of_freedom) > upper && high < 1e300) {
        low = high;
        high *= 2.0;
    }
    for (int step = 0; step < 200; ++step) {
        const double middle = 0.5 * (low + high);
        if (middle == low || middle == high) {
            break;
        }
        if (student_t_upper(middle, degrees_of_freedom) > upper) {
            low = middle;
        } else {
            high = middle;
        }
    }
    return 0.5 * (low + high);
}

std::vector<double> esd_critical_values(double alpha, std::size_t largest) {
    std::vector<double> values(largest + 1, 0.0);
    for (std::size_t n = 3; n <= largest; ++n) {
        const double count = static_cast<double>(n);
        const double t = student_t_quantile(1.0 - alpha / (2.0 * count), count - 2.0);
        values[n] = (count - 1.0) * t / std::sqrt((count - 2.0 + t * t) * count);
    }
    return values;
}

namespace {

/// The two middle values of values (one or more), which it reorders: the lower and the upper,
/// the same value for an odd number.
std::pair<double, double> middle_values(std::span<double> values) {
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (n % 2 == 1) {
        return {upper, upper};
    }
    return {*std::max_element(values.begin(), middle), upper};
}

/// The median of n values from their middle values (middle_values).
double median_of_middle(std::pair<double, double> middle, std::size_t n) {
    return n % 2 == 1 ? middle.second : (middle.first + middle.second) / 2.0;
}

} // namespace

double median_in_place(std::span<double> values) {
    const std::size_t n = values.size();
    if (n == 0) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return median_of_middle(middle_values(values), n);
}

double scale_of(ScaleEstimator estimator, std::span<double> values, double median) {
    std::vector<double> deviations;
    return scale_of(estimator, values, median, deviations);
}

double scale_of(ScaleEstimator estimator, std::span<double> values, double median,
                std::vector<double>& deviations) {
    const std::size_t n = values.size();
    if (n < 2 || !std::isfinite(median)) {
        return 0.0;
    }
    if (estimator == ScaleEstimator::average_absolute_deviation) {
        double sum = 0.0;
        for (const double value : values) {
            sum += std::abs(value - median);
        }
        return average_deviation_to_standard_deviation * sum / static_cast<double>(n);
    }
    // Every element is written here.
    deviations.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        deviations[i] = std::abs(values[i] - median);
    }
    const double mad = median_in_place(deviations);
    if (estimator == ScaleEstimator::mad) {
        return mad_to_standard_deviation * mad;
    }
    if (!(mad > 0.0)) {
        return 0.0;
    }
    // Beers, Flynn and Gebhardt (1990), equation 9, with n all samples and the sums over
    // |u| < 1.
    double numerator = 0.0;
    double denominator = 0.0;
    for (const double value : values) {
        const double u = (value - median) / (biweight_tuning * mad);
        if (std::abs(u) < 1.0) {
            const double v = 1.0 - u * u;
            numerator += (value - median) * (value - median) * v * v * v * v;
            denominator += v * (1.0 - 5.0 * u * u);
        }
    }
    if (denominator == 0.0) {
        return 0.0;
    }
    const double variance = static_cast<double>(n) * numerator / (denominator * denominator);
    return std::sqrt(variance) / biweight_normal_value;
}

double kept_deviation(std::span<const double> samples, std::span<const SampleFate> fates,
                      double* mean) {
    double first = 0.0;
    double sum = 0.0;
    double squares = 0.0;
    std::size_t n = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (n == 0) {
            first = samples[i];
        }
        const double d = samples[i] - first;
        sum = sum + d;
        squares = squares + d * d;
        ++n;
    }
    if (mean != nullptr) {
        *mean = n > 0 ? first + sum / static_cast<double>(n) : 0.0;
    }
    if (n < 2) {
        return 0.0;
    }
    const auto count = static_cast<double>(n);
    const double variance = (squares - sum * sum / count) / (count - 1.0);
    return variance > 0.0 ? std::sqrt(variance) : 0.0;
}

double combine_kept(IntegrationCombination combination, std::span<const double> samples,
                    std::span<const double> weights, std::span<const SampleFate> fates,
                    std::vector<double>& scratch) {
    switch (combination) {
    case IntegrationCombination::average: {
        double sum = 0.0;
        double total = 0.0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                sum += weights[i] * samples[i];
                total += weights[i];
            }
        }
        return total > 0.0 ? sum / total : std::numeric_limits<double>::quiet_NaN();
    }
    case IntegrationCombination::median:
        scratch.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                scratch.push_back(samples[i]);
            }
        }
        return median_in_place(scratch);
    case IntegrationCombination::minimum:
    case IntegrationCombination::maximum: {
        double result = std::numeric_limits<double>::quiet_NaN();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] != SampleFate::kept) {
                continue;
            }
            if (std::isnan(result) ||
                (combination == IntegrationCombination::minimum ? samples[i] < result
                                                                : samples[i] > result)) {
                result = samples[i];
            }
        }
        return result;
    }
    }
    return std::numeric_limits<double>::quiet_NaN();
}

double PixelRejector::median_of_kept(std::span<const double> samples,
                                     std::span<const SampleFate> fates) {
    scratch_.clear();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            scratch_.push_back(samples[i]);
        }
    }
    return median_in_place(scratch_);
}

double PixelRejector::deviation_of_kept(std::span<const double> samples,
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

std::size_t PixelRejector::sigma_test(std::span<const double> samples, std::span<SampleFate> fates,
                                      double centre, double spread) const {
    return sigma_test(samples, fates, centre, spread, settings_.sigma_low, settings_.sigma_high);
}

std::size_t PixelRejector::sigma_test(std::span<const double> samples, std::span<SampleFate> fates,
                                      double centre, double spread, double low, double high) const {
    std::size_t rejected = 0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (settings_.clip_low && (centre - samples[i]) / spread > low) {
            fates[i] = SampleFate::rejected_low;
            ++rejected;
        } else if (settings_.clip_high && (samples[i] - centre) / spread > high) {
            fates[i] = SampleFate::rejected_high;
            ++rejected;
        }
    }
    return rejected;
}

bool PixelRejector::robust_test(std::span<const double> samples, std::span<SampleFate> fates,
                                double centre, double spread) const {
    const double low = centre - settings_.sigma_low * spread;
    const double high = centre + settings_.sigma_high * spread;
    const auto is_low = [&](double value) { return settings_.clip_low && value < low; };
    const auto is_high = [&](double value) { return settings_.clip_high && value > high; };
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
        return false;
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
    return true;
}

void PixelRejector::min_max(std::span<const double> samples, std::span<SampleFate> fates) {
    const std::size_t low = settings_.clip_low ? settings_.min_max_low : 0;
    const std::size_t high = settings_.clip_high ? settings_.min_max_high : 0;
    order_.clear();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            order_.emplace_back(samples[i], i);
        }
    }
    const std::size_t n = order_.size();
    // Compared without adding the two counts, whose sum may not fit.
    if (low >= n || high >= n - low) {
        return;
    }
    // Equal samples are ordered by their frame.
    std::sort(order_.begin(), order_.end());
    for (std::size_t k = 0; k < low; ++k) {
        fates[order_[k].second] = SampleFate::rejected_low;
    }
    for (std::size_t k = 0; k < high; ++k) {
        fates[order_[n - 1 - k].second] = SampleFate::rejected_high;
    }
}

void PixelRejector::percentile(std::span<const double> samples, std::span<SampleFate> fates) {
    PercentileLimits limits;
    limits.low = settings_.percentile_low;
    limits.high = settings_.percentile_high;
    limits.clip_low = settings_.clip_low;
    limits.clip_high = settings_.clip_high;
    percentile_clipping(samples, fates, limits, scratch_);
}

void PixelRejector::sigma_clipping(std::span<const double> samples, std::span<SampleFate> fates) {
    std::size_t n = kept_count(fates);
    if (n < least_for_clipping) {
        return;
    }
    std::size_t rejected = 0;
    do {
        const double centre = median_of_kept(samples, fates);
        const double spread = deviation_of_kept(samples, fates);
        if (!(spread > 0.0)) {
            return;
        }
        rejected = sigma_test(samples, fates, centre, spread);
        n -= rejected;
    } while (rejected > 0 && n > least_for_clipping);
}

void PixelRejector::winsorised(std::span<const double> samples, std::span<SampleFate> fates) {
    std::size_t n = kept_count(fates);
    if (n < least_for_clipping) {
        return;
    }
    // The kept samples' two middle values with their median: clamping is monotonic, so the
    // middle values of the winsorised samples, clamped again on every pass, are these two
    // clamped alike on every pass (equal samples differ at most in the sign of a zero, which
    // changes neither the bounds nor a test), and the median is found once per set of kept
    // samples (frames/integration.comp does the same).
    std::pair<double, double> middle;
    const auto median_of_kept_middle = [&] {
        scratch_.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                scratch_.push_back(samples[i]);
            }
        }
        middle = middle_values(scratch_);
        return median_of_middle(middle, scratch_.size());
    };
    std::size_t rejected = 0;
    do {
        double centre = median_of_kept_middle();
        double spread = deviation_of_kept(samples, fates);
        if (!(spread > 0.0)) {
            return;
        }
        // Far outliers first, so that they do not widen the spread of the winsorised samples.
        if (settings_.winsorisation_cutoff > 0.0) {
            const std::size_t cut =
                sigma_test(samples, fates, centre, spread, settings_.winsorisation_cutoff,
                           settings_.winsorisation_cutoff);
            if (cut > 0) {
                n -= cut;
                if (n <= least_for_clipping) {
                    return;
                }
                centre = median_of_kept_middle();
                spread = deviation_of_kept(samples, fates);
                if (!(spread > 0.0)) {
                    return;
                }
            }
        }
        winsorised_.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                winsorised_.push_back(samples[i]);
            }
        }
        for (int iteration = 0; iteration < winsorising_iterations; ++iteration) {
            const double low = centre - winsorising_bound * spread;
            const double high = centre + winsorising_bound * spread;
            for (double& value : winsorised_) {
                value = std::clamp(value, low, high);
            }
            middle = {std::clamp(middle.first, low, high), std::clamp(middle.second, low, high)};
            centre = median_of_middle(middle, winsorised_.size());
            const double previous = spread;
            spread = documented_winsorising_correction * deviation_of(winsorised_);
            if (!(spread > 0.0) ||
                !(std::abs(spread - previous) / previous > winsorising_convergence)) {
                break;
            }
        }
        if (!(spread > 0.0)) {
            return;
        }
        rejected = sigma_test(samples, fates, centre, spread);
        n -= rejected;
    } while (rejected > 0 && n > least_for_clipping);
}

AveragedTerms averaged_terms(std::span<const double> samples, std::vector<double>& scratch) {
    if (samples.size() < least_for_clipping) {
        return {};
    }
    scratch.assign(samples.begin(), samples.end());
    const double median = median_in_place(scratch);
    if (!(median > 0.0)) {
        return {};
    }
    double sum = 0.0;
    for (const double sample : samples) {
        sum += (sample - median) * (sample - median) / median;
    }
    return {sum, samples.size()};
}

double AveragedRow::factor() const {
    if (count < pixels + least_averaged_degrees) {
        return 0.0;
    }
    return std::sqrt(sum / static_cast<double>(count - 1));
}

void PixelRejector::averaged(std::span<const double> samples, std::span<SampleFate> fates) {
    std::size_t n = kept_count(fates);
    // The factor of the row, measured once on all its pixels (AveragedRow).
    if (n < least_for_clipping || !(averaged_factor_ > 0.0)) {
        return;
    }
    std::size_t rejected = 0;
    do {
        const double centre = median_of_kept(samples, fates);
        if (!(centre > 0.0)) {
            return;
        }
        const double spread = averaged_factor_ * std::sqrt(centre);
        if (!(spread > 0.0)) {
            return;
        }
        rejected = sigma_test(samples, fates, centre, spread);
        n -= rejected;
    } while (rejected > 0 && n > least_for_clipping);
}

void PixelRejector::sensor_noise(std::span<const double> samples, std::span<SampleFate> fates,
                                 std::span<const SensorSample> sensor) {
    std::size_t n = kept_count(fates);
    if (n < least_for_clipping) {
        return;
    }
    const double scale = settings_.sensor_full_scale;
    const double read = settings_.sensor_read_noise / settings_.sensor_gain;
    std::size_t rejected = 0;
    do {
        const double centre = median_of_kept(samples, fates);
        scratch_.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                scratch_.push_back(std::abs(samples[i] - centre));
            }
        }
        // At least the kept samples' own spread, so that where the frames differ by more than
        // the model allows, as in the cores of stars of differing seeing, the clipping is that
        // of robust sigma clipping; in the sky the model decides wherever it is the larger.
        const double floor = mad_to_standard_deviation * median_in_place(scratch_);
        rejected = 0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] != SampleFate::kept) {
                continue;
            }
            const SensorSample frame = sensor.empty() ? SensorSample{} : sensor[i];
            // The centre in the frame's own units, the model's noise there, and that noise in
            // the units of the normalised samples, times the frame's measured excess.
            const double own = (centre - frame.reference) / frame.scale + frame.offset;
            const double signal = std::max(own, 0.0) * scale;
            const double relative = settings_.sensor_scale_noise * signal;
            const double model =
                std::sqrt(read * read + signal / settings_.sensor_gain + relative * relative) /
                scale;
            const double spread = std::max(model * frame.factor, floor);
            if (!(spread > 0.0)) {
                continue;
            }
            if (settings_.clip_low && (centre - samples[i]) / spread > settings_.sigma_low) {
                fates[i] = SampleFate::rejected_low;
                ++rejected;
            } else if (settings_.clip_high &&
                       (samples[i] - centre) / spread > settings_.sigma_high) {
                fates[i] = SampleFate::rejected_high;
                ++rejected;
            }
        }
        n -= rejected;
    } while (rejected > 0 && n > least_for_clipping);
}

void PixelRejector::robust_sigma(std::span<const double> samples, std::span<SampleFate> fates) {
    while (kept_count(fates) >= least_for_clipping) {
        const double centre = median_of_kept(samples, fates);
        scratch_.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                scratch_.push_back(std::abs(samples[i] - centre));
            }
        }
        const double spread = mad_to_standard_deviation * median_in_place(scratch_);
        if (!(spread > 0.0) || !robust_test(samples, fates, centre, spread)) {
            return;
        }
    }
}

void PixelRejector::robust_winsorised(std::span<const double> samples,
                                      std::span<SampleFate> fates) {
    // combine_frames' arithmetic (pixel_rejection.cpp), step for step.
    constexpr double correction = robust_winsorising_correction;
    while (true) {
        const std::size_t n = kept_count(fates);
        if (n < least_for_clipping) {
            return;
        }
        double centre = median_of_kept(samples, fates);
        scratch_.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                scratch_.push_back(std::abs(samples[i] - centre));
            }
        }
        double spread = mad_to_standard_deviation * median_in_place(scratch_);
        if (!(spread > 0.0)) {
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
            const double next = correction * std::sqrt(squares / static_cast<double>(n - 1));
            const bool converged = std::abs(next - spread) <= winsorising_convergence * spread;
            centre = mean;
            spread = next;
            if (converged || !(spread > 0.0)) {
                break;
            }
        }
        if (!(spread > 0.0) || !robust_test(samples, fates, centre, spread)) {
            return;
        }
    }
}

void PixelRejector::linear_fit(std::span<const double> samples, std::span<SampleFate> fates) {
    std::size_t n = kept_count(fates);
    if (n < least_for_linear_fit) {
        return;
    }
    std::size_t rejected = 0;
    do {
        // The kept samples by value (equal ones in the order of the frames), ranked 0 ... n - 1.
        order_.clear();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                order_.emplace_back(samples[i], i);
            }
        }
        std::sort(order_.begin(), order_.end());
        const auto rank = [](std::size_t k) { return static_cast<double>(k); };
        // The least-absolute-deviation line: the best line through a pivot is the weighted median
        // of the slopes to the other points, weighted by the distance of their ranks; the line
        // then meets another point, which is the next pivot. From the middle point, while the sum
        // of the absolute deviations falls; where it does not, any other point on the line (more
        // than two with quantised samples) is tried before the line is taken.
        struct Fit {
            double slope;
            double intercept;
            double sum;
            std::size_t next;
        };
        const auto through = [&](std::size_t pivot) {
            slopes_.clear();
            double total = 0.0;
            for (std::size_t k = 0; k < n; ++k) {
                if (k != pivot) {
                    const double distance = rank(k) - rank(pivot);
                    slopes_.emplace_back((order_[k].first - order_[pivot].first) / distance, k);
                    total += std::abs(distance);
                }
            }
            // The weighted median: the smallest slope whose cumulative weight reaches half.
            std::sort(slopes_.begin(), slopes_.end());
            Fit fit{slopes_.front().first, 0.0, 0.0, slopes_.front().second};
            double cumulative = 0.0;
            for (const auto& [value, point] : slopes_) {
                cumulative += std::abs(rank(point) - rank(pivot));
                if (2.0 * cumulative >= total) {
                    fit.slope = value;
                    fit.next = point;
                    break;
                }
            }
            fit.intercept = order_[pivot].first - fit.slope * rank(pivot);
            for (std::size_t k = 0; k < n; ++k) {
                fit.sum += std::abs(order_[k].first - (fit.intercept + fit.slope * rank(k)));
            }
            return fit;
        };
        double size = 0.0;
        for (std::size_t k = 0; k < n; ++k) {
            size = std::max(size, std::abs(order_[k].first));
        }
        const double on_line = linear_fit_on_line * size;
        std::size_t pivot = n / 2;
        Fit fit = through(pivot);
        for (std::size_t step = 0; step < n * n; ++step) {
            const std::size_t met = fit.next;
            bool improved = false;
            const auto attempt = [&](std::size_t candidate) {
                const Fit other = through(candidate);
                if (other.sum < fit.sum) {
                    fit = other;
                    pivot = candidate;
                    improved = true;
                }
                return improved;
            };
            if (!attempt(met)) {
                for (std::size_t k = 0; k < n; ++k) {
                    if (k != pivot && k != met &&
                        std::abs(order_[k].first - (fit.intercept + fit.slope * rank(k))) <=
                            on_line &&
                        attempt(k)) {
                        break;
                    }
                }
            }
            if (!improved) {
                break;
            }
        }
        const double best = fit.sum;
        const double intercept = fit.intercept;
        const double slope = fit.slope;
        // Samples on a line within their rounding have no spread to measure outliers by.
        const double spread = linear_fit_deviations * best / static_cast<double>(n);
        if (!(spread > least_linear_fit_spread * size)) {
            return;
        }
        rejected = 0;
        for (std::size_t k = 0; k < n; ++k) {
            const double fitted = intercept + slope * rank(k);
            const double value = order_[k].first;
            SampleFate& fate = fates[order_[k].second];
            if (settings_.clip_low && (fitted - value) / spread > settings_.linear_fit_low) {
                fate = SampleFate::rejected_low;
                ++rejected;
            } else if (settings_.clip_high &&
                       (value - fitted) / spread > settings_.linear_fit_high) {
                fate = SampleFate::rejected_high;
                ++rejected;
            }
        }
        n -= rejected;
    } while (rejected > 0 && n >= least_for_linear_fit);
}

void PixelRejector::generalised_esd(std::span<const double> samples, std::span<SampleFate> fates) {
    const std::size_t n = kept_count(fates);
    if (n < least_for_clipping) {
        return;
    }
    const std::size_t most = std::min(
        static_cast<std::size_t>(std::floor(settings_.esd_outliers * static_cast<double>(n))),
        n - 2);
    // The samples removed one after another, and the largest step whose deviation exceeds its
    // critical value.
    order_.clear();
    std::size_t outliers = 0;
    for (std::size_t step = 1; step <= most; ++step) {
        const std::size_t remaining = n - step + 1;
        double sum = 0.0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                sum += samples[i];
            }
        }
        const double mean = sum / static_cast<double>(remaining);
        double squares = 0.0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                squares += (samples[i] - mean) * (samples[i] - mean);
            }
        }
        const double deviation = std::sqrt(squares / static_cast<double>(remaining - 1));
        if (!(deviation > 0.0)) {
            break;
        }
        double largest = -1.0;
        std::size_t which = samples.size();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (fates[i] != SampleFate::kept) {
                continue;
            }
            const bool low = samples[i] < mean;
            if ((low && !settings_.clip_low) || (!low && !settings_.clip_high)) {
                continue;
            }
            double studentised = std::abs(samples[i] - mean) / deviation;
            if (low) {
                studentised /= settings_.esd_low_relaxation;
            }
            if (studentised > largest) {
                largest = studentised;
                which = i;
            }
        }
        if (which == samples.size()) {
            break;
        }
        // Removed for the next step; kept again below if it is not among the outliers.
        fates[which] = samples[which] < mean ? SampleFate::rejected_low : SampleFate::rejected_high;
        order_.emplace_back(largest, which);
        if (remaining < esd_critical_.size() && largest > esd_critical_[remaining]) {
            outliers = step;
        }
    }
    for (std::size_t k = outliers; k < order_.size(); ++k) {
        fates[order_[k].second] = SampleFate::kept;
    }
}

void PixelRejector::reject(std::span<const double> samples, std::span<SampleFate> fates,
                           std::span<const SensorSample> sensor) {
    switch (settings_.method) {
    case IntegrationRejection::none:
        break;
    case IntegrationRejection::min_max:
        min_max(samples, fates);
        break;
    case IntegrationRejection::percentile_clipping:
        percentile(samples, fates);
        break;
    case IntegrationRejection::sigma_clipping:
        sigma_clipping(samples, fates);
        break;
    case IntegrationRejection::winsorised_sigma_clipping:
        winsorised(samples, fates);
        break;
    case IntegrationRejection::averaged_sigma_clipping:
        averaged(samples, fates);
        break;
    case IntegrationRejection::sensor_noise_clipping:
        sensor_noise(samples, fates, sensor);
        break;
    case IntegrationRejection::robust_sigma_clipping:
        robust_sigma(samples, fates);
        break;
    case IntegrationRejection::robust_winsorised_sigma_clipping:
        robust_winsorised(samples, fates);
        break;
    case IntegrationRejection::linear_fit_clipping:
        linear_fit(samples, fates);
        break;
    case IntegrationRejection::generalised_esd:
        generalised_esd(samples, fates);
        break;
    }
}

} // namespace starbench::detail
