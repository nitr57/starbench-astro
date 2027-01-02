// SPDX-License-Identifier: GPL-3.0-or-later

// integrate_frames and its pixel arithmetic, on synthetic stacks with known truth: the rejection
// methods against plain references written here from the published descriptions (per-pixel loops
// in double), with exact counts on constructed cases; the scale estimators against hand-computed
// values; the normalisations recover injected offsets and scales; the weights follow their
// formulas and give the noise of the optimal weighted mean; rejection maps, the region, the
// independence of strips and threads, header keywords, and the robust variants against
// combine_frames.

#include "frame_test_support.h"
#include "test_random.h"
#include "test_support.h"

#include "frames/acquisition.h"
#include "frames/integration_frames.h"
#include "frames/integration_pixel.h"

#include <starbench/flux_scale.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::IntegrationCombination;
using starbench::IntegrationNormalisation;
using starbench::IntegrationOptions;
using starbench::IntegrationRejection;
using starbench::IntegrationWeighting;
using starbench::ScaleEstimator;
using starbench::detail::SampleFate;

namespace {

using Paths = std::vector<std::filesystem::path>;
using Fates = std::vector<SampleFate>;

// --- Plain references, from the published descriptions -----------------------------------------

double ref_median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

double ref_deviation(const std::vector<double>& values) {
    double sum = 0.0;
    for (const double v : values) {
        sum += v;
    }
    const double mean = sum / static_cast<double>(values.size());
    double squares = 0.0;
    for (const double v : values) {
        squares += (v - mean) * (v - mean);
    }
    return std::sqrt(squares / static_cast<double>(values.size() - 1));
}

std::vector<double> kept_of(const std::vector<double>& x, const Fates& fates) {
    std::vector<double> kept;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (fates[i] == SampleFate::kept) {
            kept.push_back(x[i]);
        }
    }
    return kept;
}

struct Settings {
    double sigma_low = 4.0;
    double sigma_high = 3.0;
    std::size_t low = 1;
    std::size_t high = 1;
    double percentile_low = 0.2;
    double percentile_high = 0.1;
    bool clip_low = true;
    bool clip_high = true;
    double gain = 1.0;
    double read_noise = 10.0;
    double scale_noise = 0.0;
    double full_scale = 65535.0;
    double cutoff = 5.0;
    double fit_low = 5.0;
    double fit_high = 4.0;
    double esd_outliers = 0.3;
    double esd_significance = 0.05;
    double esd_low_relaxation = 1.0;
    // Sensor noise clipping: the frame of each sample (SensorSample); empty, every sample
    // counts as normalised by nothing, with a factor of 1.
    std::vector<starbench::detail::SensorSample> sensor;
    // Averaged sigma clipping: the factor of the pixel's row (ref_row_factor).
    double averaged_factor = 0.0;
};

// The factor of averaged sigma clipping of a row from the samples of its pixels, as the help text
// of "imcombine" describes avsigclip with mclip: over the pixels of at least three samples and a
// median m above 0, the mean of (x - m)^2 / m over all their samples (n - 1); here 0 unless the
// samples less one per pixel number at least 16. Summed per pixel, then over the pixels in their
// order in runs of 512, then over the runs.
double ref_row_factor(const std::vector<std::vector<double>>& pixels) {
    double sum = 0.0;
    double run = 0.0;
    std::size_t count = 0;
    std::size_t contributing = 0;
    for (std::size_t p = 0; p < pixels.size(); ++p) {
        if (p % 512 == 0 && p > 0) {
            sum += run;
            run = 0.0;
        }
        const std::vector<double>& x = pixels[p];
        if (x.size() < 3) {
            continue;
        }
        const double m = ref_median(x);
        if (!(m > 0.0)) {
            continue;
        }
        double pixel = 0.0;
        for (const double v : x) {
            pixel += (v - m) * (v - m) / m;
        }
        run += pixel;
        count += x.size();
        ++contributing;
    }
    sum += run;
    if (count < contributing + 16) {
        return 0.0;
    }
    return std::sqrt(sum / static_cast<double>(count - 1));
}

starbench::detail::PixelRejectionSettings engine_settings(IntegrationRejection method,
                                                          const Settings& s) {
    starbench::detail::PixelRejectionSettings e;
    e.method = method;
    e.sigma_low = s.sigma_low;
    e.sigma_high = s.sigma_high;
    e.min_max_low = s.low;
    e.min_max_high = s.high;
    e.percentile_low = s.percentile_low;
    e.percentile_high = s.percentile_high;
    e.clip_low = s.clip_low;
    e.clip_high = s.clip_high;
    e.sensor_gain = s.gain;
    e.sensor_read_noise = s.read_noise;
    e.sensor_scale_noise = s.scale_noise;
    e.sensor_full_scale = s.full_scale;
    e.winsorisation_cutoff = s.cutoff;
    e.linear_fit_low = s.fit_low;
    e.linear_fit_high = s.fit_high;
    e.esd_outliers = s.esd_outliers;
    e.esd_significance = s.esd_significance;
    e.esd_low_relaxation = s.esd_low_relaxation;
    return e;
}

// One pass of the sigma test: (m - x) / s > sigma_low low, (x - m) / s > sigma_high high.
std::size_t ref_test(const std::vector<double>& x, Fates& fates, double m, double s,
                     const Settings& set) {
    std::size_t rejected = 0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (fates[i] != SampleFate::kept) {
            continue;
        }
        if (set.clip_low && (m - x[i]) / s > set.sigma_low) {
            fates[i] = SampleFate::rejected_low;
            ++rejected;
        } else if (set.clip_high && (x[i] - m) / s > set.sigma_high) {
            fates[i] = SampleFate::rejected_high;
            ++rejected;
        }
    }
    return rejected;
}

// The iteration shared by the documented methods: repeat { centre, spread, test } while
// something was rejected and more than three samples remain; at least three to start.
template <typename Spread>
void ref_iterate(const std::vector<double>& x, Fates& fates, const Settings& set, Spread spread) {
    std::size_t n = kept_of(x, fates).size();
    if (n < 3) {
        return;
    }
    std::size_t rejected = 0;
    do {
        const auto kept = kept_of(x, fates);
        double m = ref_median(kept);
        double s = 0.0;
        if (!spread(kept, m, s) || !(s > 0.0)) {
            return;
        }
        rejected = ref_test(x, fates, m, s, set);
        n -= rejected;
    } while (rejected > 0 && n > 3);
}

Fates reference_reject(IntegrationRejection method, const Settings& set,
                       const std::vector<double>& x) {
    Fates fates(x.size(), SampleFate::kept);
    switch (method) {
    case IntegrationRejection::none:
        break;
    case IntegrationRejection::min_max: {
        const std::size_t low = set.clip_low ? set.low : 0;
        const std::size_t high = set.clip_high ? set.high : 0;
        if (x.size() <= low + high) {
            break;
        }
        std::vector<std::size_t> order(x.size());
        for (std::size_t i = 0; i < x.size(); ++i) {
            order[i] = i;
        }
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t a, std::size_t b) { return x[a] < x[b]; });
        for (std::size_t k = 0; k < low; ++k) {
            fates[order[k]] = SampleFate::rejected_low;
        }
        for (std::size_t k = 0; k < high; ++k) {
            fates[order[x.size() - 1 - k]] = SampleFate::rejected_high;
        }
        break;
    }
    case IntegrationRejection::percentile_clipping: {
        const double m = ref_median(x);
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (set.clip_low && (m - x[i]) > set.percentile_low * std::abs(m)) {
                fates[i] = SampleFate::rejected_low;
            } else if (set.clip_high && (x[i] - m) > set.percentile_high * std::abs(m)) {
                fates[i] = SampleFate::rejected_high;
            }
        }
        break;
    }
    case IntegrationRejection::sigma_clipping:
        ref_iterate(x, fates, set, [](const std::vector<double>& kept, double&, double& s) {
            s = ref_deviation(kept);
            return true;
        });
        break;
    case IntegrationRejection::winsorised_sigma_clipping: {
        // As sigma clipping, but each pass first leaves out the samples beyond the cutoff (in
        // standard deviations from the median) and then measures the spread of the others
        // winsorised.
        std::size_t n = kept_of(x, fates).size();
        if (n < 3) {
            break;
        }
        std::size_t rejected = 0;
        do {
            auto kept = kept_of(x, fates);
            double m = ref_median(kept);
            double s = ref_deviation(kept);
            if (!(s > 0.0)) {
                break;
            }
            if (set.cutoff > 0.0) {
                Settings cut = set;
                cut.sigma_low = set.cutoff;
                cut.sigma_high = set.cutoff;
                const std::size_t far = ref_test(x, fates, m, s, cut);
                if (far > 0) {
                    n -= far;
                    if (n <= 3) {
                        break;
                    }
                    kept = kept_of(x, fates);
                    m = ref_median(kept);
                    s = ref_deviation(kept);
                    if (!(s > 0.0)) {
                        break;
                    }
                }
            }
            std::vector<double> t = kept;
            for (int iteration = 0; iteration < 50; ++iteration) {
                for (double& v : t) {
                    v = std::clamp(v, m - 1.5 * s, m + 1.5 * s);
                }
                m = ref_median(t);
                const double previous = s;
                s = 1.134 * ref_deviation(t);
                if (!(s > 0.0) || !(std::abs(s - previous) / previous > 0.0005)) {
                    break;
                }
            }
            if (!(s > 0.0)) {
                break;
            }
            rejected = ref_test(x, fates, m, s, set);
            n -= rejected;
        } while (rejected > 0 && n > 3);
        break;
    }
    case IntegrationRejection::averaged_sigma_clipping: {
        const double factor = set.averaged_factor;
        if (!(factor > 0.0)) {
            break;
        }
        ref_iterate(x, fates, set, [&](const std::vector<double>&, double& m, double& s) {
            if (!(m > 0.0)) {
                return false;
            }
            s = factor * std::sqrt(m);
            return true;
        });
        break;
    }
    case IntegrationRejection::sensor_noise_clipping: {
        // The documented model at the median taken back into each sample's own frame, its
        // noise carried through the frame's factor: a spread for every sample, at least the
        // floor of the kept samples' spread.
        std::size_t n = x.size();
        if (n < 3) {
            break;
        }
        std::size_t rejected = 0;
        do {
            const auto kept = kept_of(x, fates);
            const double m = ref_median(kept);
            std::vector<double> deviations;
            for (const double v : kept) {
                deviations.push_back(std::abs(v - m));
            }
            // At least the kept samples' own spread.
            const double floor = starbench::mad_to_standard_deviation * ref_median(deviations);
            rejected = 0;
            for (std::size_t i = 0; i < x.size(); ++i) {
                if (fates[i] != SampleFate::kept) {
                    continue;
                }
                const auto frame =
                    set.sensor.empty() ? starbench::detail::SensorSample{} : set.sensor[i];
                const double own = (m - frame.reference) / frame.scale + frame.offset;
                const double signal = std::max(own, 0.0) * set.full_scale;
                const double read = set.read_noise / set.gain;
                const double relative = set.scale_noise * signal;
                const double s =
                    std::max(std::sqrt(read * read + signal / set.gain + relative * relative) /
                                 set.full_scale * frame.factor,
                             floor);
                if (set.clip_low && (m - x[i]) / s > set.sigma_low) {
                    fates[i] = SampleFate::rejected_low;
                    ++rejected;
                } else if (set.clip_high && (x[i] - m) / s > set.sigma_high) {
                    fates[i] = SampleFate::rejected_high;
                    ++rejected;
                }
            }
            n -= rejected;
        } while (rejected > 0 && n > 3);
        break;
    }
    case IntegrationRejection::robust_sigma_clipping:
    case IntegrationRejection::robust_winsorised_sigma_clipping: {
        // combine_frames' rules (frame_combination.h): MAD start, test that never rejects all.
        const bool winsorised = method == IntegrationRejection::robust_winsorised_sigma_clipping;
        while (true) {
            const auto kept = kept_of(x, fates);
            const std::size_t n = kept.size();
            if (n < 3) {
                break;
            }
            double m = ref_median(kept);
            std::vector<double> deviations;
            for (const double v : kept) {
                deviations.push_back(std::abs(v - m));
            }
            double s = 1.4826 * ref_median(deviations);
            if (winsorised) {
                if (!(s > 0.0)) {
                    double squares = 0.0;
                    for (const double v : kept) {
                        squares += (v - m) * (v - m);
                    }
                    s = std::sqrt(squares / static_cast<double>(n - 1));
                    if (!(s > 0.0)) {
                        break;
                    }
                }
                for (int iteration = 0; iteration < 50; ++iteration) {
                    double sum = 0.0;
                    for (const double v : kept) {
                        sum += std::clamp(v, m - 1.5 * s, m + 1.5 * s);
                    }
                    const double mean = sum / static_cast<double>(n);
                    double squares = 0.0;
                    for (const double v : kept) {
                        const double d = std::clamp(v, m - 1.5 * s, m + 1.5 * s) - mean;
                        squares += d * d;
                    }
                    const double next = 1.133393 * std::sqrt(squares / static_cast<double>(n - 1));
                    const bool converged = std::abs(next - s) <= 5e-4 * s;
                    m = mean;
                    s = next;
                    if (converged || !(s > 0.0)) {
                        break;
                    }
                }
            }
            if (!(s > 0.0)) {
                break;
            }
            const double low = m - set.sigma_low * s;
            const double high = m + set.sigma_high * s;
            Fates next = fates;
            std::size_t rejected = 0;
            for (std::size_t i = 0; i < x.size(); ++i) {
                if (next[i] != SampleFate::kept) {
                    continue;
                }
                if (set.clip_low && x[i] < low) {
                    next[i] = SampleFate::rejected_low;
                    ++rejected;
                } else if (set.clip_high && x[i] > high) {
                    next[i] = SampleFate::rejected_high;
                    ++rejected;
                }
            }
            if (rejected == 0 || rejected == n) {
                break;
            }
            fates = next;
        }
        break;
    }
    case IntegrationRejection::linear_fit_clipping:
    case IntegrationRejection::generalised_esd:
        // ref_linear_fit and ref_esd.
        break;
    }
    return fates;
}

// Linear fit clipping: the kept samples sorted by value (ties by frame) against their ranks; the
// line of the least sum of absolute deviations, found here by trying every line through two of
// the points (one such line is always among the best); the spread is twice the mean absolute
// deviation; samples more than fit_low spreads below or fit_high above the line are rejected;
// repeated while something is rejected and at least five samples remain. Empty where the best
// line is not unique, which leaves the choice to the method.
std::optional<Fates> ref_linear_fit(const Settings& set, const std::vector<double>& x) {
    Fates fates(x.size(), SampleFate::kept);
    std::size_t n = x.size();
    if (n < 5) {
        return fates;
    }
    std::size_t rejected = 0;
    do {
        std::vector<std::pair<double, std::size_t>> v;
        for (std::size_t i = 0; i < x.size(); ++i) {
            if (fates[i] == SampleFate::kept) {
                v.emplace_back(x[i], i);
            }
        }
        std::sort(v.begin(), v.end());
        const std::size_t m = v.size();
        struct Line {
            double sum;
            double slope;
            double intercept;
        };
        std::vector<Line> lines;
        double size = 0.0;
        for (const auto& point : v) {
            size = std::max(size, std::abs(point.first));
        }
        for (std::size_t i = 0; i < m; ++i) {
            for (std::size_t j = i + 1; j < m; ++j) {
                const double slope =
                    (v[j].first - v[i].first) / (static_cast<double>(j) - static_cast<double>(i));
                const double intercept = v[i].first - slope * static_cast<double>(i);
                double sum = 0.0;
                for (std::size_t k = 0; k < m; ++k) {
                    sum += std::abs(v[k].first - (intercept + slope * static_cast<double>(k)));
                }
                lines.push_back({sum, slope, intercept});
            }
        }
        const auto best = *std::min_element(
            lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.sum < b.sum; });
        // Another line as good that differs somewhere: the best line is not unique.
        const auto last = static_cast<double>(m - 1);
        for (const Line& line : lines) {
            if (line.sum <= best.sum + 1e-9 * (best.sum + size) &&
                (std::abs(line.intercept - best.intercept) > 1e-9 * (size + 1.0) ||
                 std::abs(line.intercept + line.slope * last - best.intercept - best.slope * last) >
                     1e-9 * (size + 1.0))) {
                return std::nullopt;
            }
        }
        // A spread within the rounding of the samples (1e-12 of the largest) is none.
        const double spread = 2.0 * best.sum / static_cast<double>(m);
        if (!(spread > 1e-12 * size)) {
            break;
        }
        rejected = 0;
        for (std::size_t k = 0; k < m; ++k) {
            const double fitted = best.intercept + best.slope * static_cast<double>(k);
            const double value = v[k].first;
            if (set.clip_low && (fitted - value) / spread > set.fit_low) {
                fates[v[k].second] = SampleFate::rejected_low;
                ++rejected;
            } else if (set.clip_high && (value - fitted) / spread > set.fit_high) {
                fates[v[k].second] = SampleFate::rejected_high;
                ++rejected;
            }
        }
        n -= rejected;
    } while (rejected > 0 && n >= 5);
    return fates;
}

// The generalised extreme Studentised deviate test (Rosner 1983): up to r = floor(share x n)
// (at most n - 2) samples removed one after another, each time the one farthest from the mean
// of the rest in standard deviations (a deviation below the mean divided by the low relaxation);
// the outliers are the first i of them, i the largest step whose deviation exceeds
// lambda_i = (n - i) t / sqrt((n - i - 1 + t^2)(n - i + 1)), t the 1 - alpha / (2 (n - i + 1))
// quantile of Student's t with n - i - 1 degrees of freedom.
Fates ref_esd(const Settings& set, const std::vector<double>& x) {
    Fates fates(x.size(), SampleFate::kept);
    const std::size_t n = x.size();
    if (n < 3) {
        return fates;
    }
    const auto most = std::min(
        static_cast<std::size_t>(std::floor(set.esd_outliers * static_cast<double>(n))), n - 2);
    std::vector<bool> alive(n, true);
    std::vector<std::pair<std::size_t, SampleFate>> removed;
    std::size_t outliers = 0;
    for (std::size_t step = 1; step <= most; ++step) {
        const std::size_t r = n - step + 1;
        double sum = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            sum += alive[i] ? x[i] : 0.0;
        }
        const double mean = sum / static_cast<double>(r);
        double squares = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            squares += alive[i] ? (x[i] - mean) * (x[i] - mean) : 0.0;
        }
        const double sd = std::sqrt(squares / static_cast<double>(r - 1));
        if (!(sd > 0.0)) {
            break;
        }
        double largest = -1.0;
        std::size_t which = n;
        for (std::size_t i = 0; i < n; ++i) {
            const bool low = x[i] < mean;
            if (!alive[i] || (low && !set.clip_low) || (!low && !set.clip_high)) {
                continue;
            }
            const double deviation =
                std::abs(x[i] - mean) / sd / (low ? set.esd_low_relaxation : 1.0);
            if (deviation > largest) {
                largest = deviation;
                which = i;
            }
        }
        if (which == n) {
            break;
        }
        alive[which] = false;
        removed.emplace_back(which, x[which] < mean ? SampleFate::rejected_low
                                                    : SampleFate::rejected_high);
        const auto count = static_cast<double>(r);
        const double t = starbench::detail::student_t_quantile(
            1.0 - set.esd_significance / (2.0 * count), count - 2.0);
        const double lambda = (count - 1.0) * t / std::sqrt((count - 2.0 + t * t) * count);
        if (largest > lambda) {
            outliers = step;
        }
    }
    for (std::size_t k = 0; k < outliers; ++k) {
        fates[removed[k].first] = removed[k].second;
    }
    return fates;
}

Fates engine_reject(IntegrationRejection method, const Settings& set,
                    const std::vector<double>& x) {
    const std::vector<double> critical =
        starbench::detail::esd_critical_values(set.esd_significance, x.size());
    starbench::detail::PixelRejector rejector(engine_settings(method, set), critical);
    rejector.set_averaged_factor(set.averaged_factor);
    Fates fates(x.size(), SampleFate::kept);
    rejector.reject(x, fates, set.sensor);
    return fates;
}

// PixelRejector::winsorised as it was before it found the middle values of the kept samples once
// per set of them: the winsorised samples copied and their median selected anew on every pass,
// the same operations otherwise. The reference of the form that replaced it, which must give its
// fates bit for bit; fates holds the samples' fates before.
Fates replaced_winsorised(const Settings& set, const std::vector<double>& x, Fates fates) {
    namespace detail = starbench::detail;
    const auto deviation_of = [](const std::vector<double>& values) {
        if (values.size() < 2) {
            return 0.0;
        }
        return ref_deviation(values);
    };
    std::size_t n = kept_of(x, fates).size();
    if (n < detail::least_for_clipping) {
        return fates;
    }
    std::vector<double> scratch;
    std::size_t rejected = 0;
    do {
        scratch = kept_of(x, fates);
        double centre = detail::median_in_place(scratch);
        double spread = deviation_of(kept_of(x, fates));
        if (!(spread > 0.0)) {
            return fates;
        }
        if (set.cutoff > 0.0) {
            Settings cut = set;
            cut.sigma_low = set.cutoff;
            cut.sigma_high = set.cutoff;
            const std::size_t far = ref_test(x, fates, centre, spread, cut);
            if (far > 0) {
                n -= far;
                if (n <= detail::least_for_clipping) {
                    return fates;
                }
                scratch = kept_of(x, fates);
                centre = detail::median_in_place(scratch);
                spread = deviation_of(kept_of(x, fates));
                if (!(spread > 0.0)) {
                    return fates;
                }
            }
        }
        std::vector<double> winsorised = kept_of(x, fates);
        for (int iteration = 0; iteration < detail::winsorising_iterations; ++iteration) {
            const double low = centre - detail::winsorising_bound * spread;
            const double high = centre + detail::winsorising_bound * spread;
            for (double& value : winsorised) {
                value = std::clamp(value, low, high);
            }
            scratch.assign(winsorised.begin(), winsorised.end());
            centre = detail::median_in_place(scratch);
            const double previous = spread;
            spread = detail::documented_winsorising_correction * deviation_of(winsorised);
            if (!(spread > 0.0) ||
                !(std::abs(spread - previous) / previous > detail::winsorising_convergence)) {
                break;
            }
        }
        if (!(spread > 0.0)) {
            return fates;
        }
        rejected = ref_test(x, fates, centre, spread, set);
        n -= rejected;
    } while (rejected > 0 && n > detail::least_for_clipping);
    return fates;
}

std::size_t count_of(const Fates& fates, SampleFate fate) {
    return static_cast<std::size_t>(std::count(fates.begin(), fates.end(), fate));
}

const std::vector<IntegrationRejection> all_methods{
    IntegrationRejection::none,
    IntegrationRejection::min_max,
    IntegrationRejection::percentile_clipping,
    IntegrationRejection::sigma_clipping,
    IntegrationRejection::winsorised_sigma_clipping,
    IntegrationRejection::averaged_sigma_clipping,
    IntegrationRejection::sensor_noise_clipping,
    IntegrationRejection::robust_sigma_clipping,
    IntegrationRejection::robust_winsorised_sigma_clipping,
    IntegrationRejection::linear_fit_clipping,
    IntegrationRejection::generalised_esd,
};

// The reference of any method; empty where linear fit clipping has no unique best line.
std::optional<Fates> any_reference(IntegrationRejection method, const Settings& set,
                                   const std::vector<double>& x) {
    if (method == IntegrationRejection::linear_fit_clipping) {
        return ref_linear_fit(set, x);
    }
    if (method == IntegrationRejection::generalised_esd) {
        return ref_esd(set, x);
    }
    return reference_reject(method, set, x);
}

// --- Synthetic stacks --------------------------------------------------------------------------

// A frame of width x height x channels whose sample is value(c, x, y).
Image frame_of(std::size_t width, std::size_t height, std::size_t channels,
               const std::function<double(std::size_t, std::size_t, std::size_t)>& value) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        auto plane = image.plane(c);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                plane[y * width + x] = static_cast<float>(value(c, x, y));
            }
        }
    }
    return image;
}

Paths save_all(const std::filesystem::path& directory, std::vector<Image> images) {
    std::filesystem::create_directories(directory);
    Paths paths;
    for (std::size_t k = 0; k < images.size(); ++k) {
        paths.push_back(starbench::test::save_frame(
            images[k], directory / ("frame_" + std::to_string(k) + ".fits")));
    }
    return paths;
}

// Options with everything that changes samples off: no normalisation, weights or range
// rejection.
IntegrationOptions plain_options(IntegrationRejection rejection) {
    IntegrationOptions options;
    options.rejection = rejection;
    options.output_normalisation = IntegrationNormalisation::none;
    options.rejection_normalisation = IntegrationNormalisation::none;
    options.weighting = IntegrationWeighting::none;
    options.range_low = false;
    options.range_high = false;
    return options;
}

std::vector<double> plane_of(const Image& image, std::size_t channel = 0) {
    return starbench::test::plane_of(image, channel);
}

const starbench::HeaderKeyword* keyword_of(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

bool has_history(const Image& image, const std::string& text) {
    return std::any_of(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                       [&](const starbench::HeaderKeyword& keyword) {
                           return keyword.name == "HISTORY" &&
                                  keyword.comment.find(text) != std::string::npos;
                       });
}

double rms_about(const std::vector<double>& values, double truth) {
    double sum = 0.0;
    for (const double v : values) {
        sum += (v - truth) * (v - truth);
    }
    return std::sqrt(sum / static_cast<double>(values.size()));
}

// A stack with known outliers: frames of level 0.3 plus Gaussian noise, a cosmic-ray-like high in
// some frames, dead (zero-like) lows and a satellite trail along row 5 of frame 3.
std::vector<Image> outlier_stack(std::size_t frames, std::size_t width, std::size_t height,
                                 std::size_t channels, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0.0, 0.004);
    std::vector<Image> images;
    for (std::size_t k = 0; k < frames; ++k) {
        images.push_back(
            frame_of(width, height, channels, [&](std::size_t c, std::size_t x, std::size_t y) {
                double v = 0.3 + 0.05 * static_cast<double>(c) + 0.001 * static_cast<double>(x) +
                           noise(random);
                if ((x * 7 + y * 3 + k * 5) % 41 == 0) {
                    v += 0.6; // cosmic ray
                }
                if ((x * 5 + y * 11 + k) % 53 == 0) {
                    v = 0.02; // dead sample
                }
                if (k == 3 && y == 5) {
                    v += 0.3; // satellite trail
                }
                return v;
            }));
    }
    return images;
}

} // namespace

// --- Pixel arithmetic --------------------------------------------------------------------------

TEST_CASE("Integration identifiers go both ways", "[integration]") {
    for (const auto text : starbench::integration_rejection_identifiers()) {
        const auto value = starbench::integration_rejection_from(text);
        REQUIRE(value);
        CHECK(starbench::identifier(*value) == text);
    }
    for (const auto text : starbench::integration_combination_identifiers()) {
        CHECK(starbench::identifier(*starbench::integration_combination_from(text)) == text);
    }
    for (const auto text : starbench::integration_normalisation_identifiers()) {
        CHECK(starbench::identifier(*starbench::integration_normalisation_from(text)) == text);
    }
    for (const auto text : starbench::scale_estimator_identifiers()) {
        CHECK(starbench::identifier(*starbench::scale_estimator_from(text)) == text);
    }
    for (const auto text : starbench::integration_weighting_identifiers()) {
        CHECK(starbench::identifier(*starbench::integration_weighting_from(text)) == text);
    }
    CHECK(starbench::integration_rejection_identifiers().size() == all_methods.size());
    CHECK_FALSE(starbench::integration_rejection_from("automatic"));
}

TEST_CASE("Scale estimators give the hand-computed values", "[integration]") {
    using starbench::detail::scale_of;
    // 1, 2, 3, 4, 100: median 3, deviations 2, 1, 0, 1, 97.
    std::vector<double> values{1.0, 2.0, 3.0, 4.0, 100.0};
    CHECK(scale_of(ScaleEstimator::mad, values, 3.0) == 1.4826 * 1.0);
    CHECK_THAT(scale_of(ScaleEstimator::average_absolute_deviation, values, 3.0),
               WithinRel(1.2533141373155001 * (2.0 + 1.0 + 0.0 + 1.0 + 97.0) / 5.0, 1e-15));
    // Biweight midvariance: u = (x - 3) / (9 MAD) with MAD 1; 100 lies beyond |u| = 1.
    {
        double numerator = 0.0;
        double denominator = 0.0;
        for (const double x : {1.0, 2.0, 3.0, 4.0}) {
            const double u = (x - 3.0) / 9.0;
            numerator += (x - 3.0) * (x - 3.0) * std::pow(1.0 - u * u, 4);
            denominator += (1.0 - u * u) * (1.0 - 5.0 * u * u);
        }
        const double expected = std::sqrt(5.0 * numerator / (denominator * denominator)) / 1.009179;
        CHECK_THAT(scale_of(ScaleEstimator::biweight_midvariance, values, 3.0),
                   WithinRel(expected, 1e-14));
    }
    // An even count: the MAD is the mean of the two middle deviations.
    // Deviations 2, 1, 1, 5 from 3.
    std::vector<double> even{1.0, 2.0, 4.0, 8.0};
    CHECK(scale_of(ScaleEstimator::mad, even, 3.0) == 1.4826 * (1.0 + 2.0) / 2.0);
    // No spread.
    std::vector<double> flat{2.0, 2.0, 2.0, 5.0};
    CHECK(scale_of(ScaleEstimator::biweight_midvariance, flat, 2.0) == 0.0);
    CHECK(scale_of(ScaleEstimator::mad, flat, 2.0) == 0.0);

    // Each is an estimate of the standard deviation of normal samples.
    std::mt19937 random(3);
    std::normal_distribution<double> normal(1.0, 0.25);
    std::vector<double> many(400000);
    for (double& v : many) {
        v = normal(random);
    }
    for (const auto estimator : {ScaleEstimator::mad, ScaleEstimator::average_absolute_deviation,
                                 ScaleEstimator::biweight_midvariance}) {
        std::vector<double> copy = many;
        const double median = starbench::detail::median_in_place(copy);
        CHECK_THAT(scale_of(estimator, copy, median), WithinRel(0.25, 0.01));
    }
}

TEST_CASE("Each rejection method agrees with its plain reference on random stacks",
          "[integration]") {
    starbench::test::TestRandom random(11);
    Settings settings;
    settings.sigma_low = 2.5;
    settings.sigma_high = 2.0;
    settings.gain = 0.5;
    settings.read_noise = 3.0;
    settings.full_scale = 1000.0;
    std::size_t rejected = 0;
    std::size_t rejected_averaged = 0;
    std::size_t ambiguous = 0;
    for (int trial = 0; trial < 3000; ++trial) {
        const auto n = 1 + random.index(30);
        std::vector<double> x(n);
        for (double& v : x) {
            v = 0.5 + 0.02 * random.normal();
            if (trial % 3 == 0) {
                v = std::round(v * 100.0) / 100.0; // ties
            }
            const double u = random.unit();
            if (u < 0.08) {
                v += 0.5 * random.unit(); // highs
            } else if (u < 0.12) {
                v -= 0.4 * random.unit(); // lows
            }
        }
        settings.clip_low = trial % 7 != 0;
        settings.clip_high = trial % 11 != 0;
        settings.cutoff = std::array{5.0, 0.0, 1.5}[static_cast<std::size_t>(trial % 3)];
        settings.fit_low = trial % 2 == 0 ? 5.0 : 1.5;
        settings.fit_high = trial % 2 == 0 ? 4.0 : 1.0;
        settings.esd_outliers = trial % 2 == 0 ? 0.3 : 0.6;
        settings.esd_significance = trial % 5 == 0 ? 0.2 : 0.05;
        settings.esd_low_relaxation = trial % 4 == 0 ? 2.0 : 1.0;
        // The factor a row of such samples has (a spread of 0.02 at 0.5), or none.
        settings.averaged_factor = trial % 5 == 0 ? 0.0 : 0.028;
        for (const auto method : all_methods) {
            CAPTURE(trial, n, starbench::identifier(method));
            const std::optional<Fates> expected = any_reference(method, settings, x);
            const Fates got = engine_reject(method, settings, x);
            if (!expected) {
                ++ambiguous;
                continue;
            }
            REQUIRE(got == *expected);
            rejected += n - count_of(got, SampleFate::kept);
            if (method == IntegrationRejection::averaged_sigma_clipping) {
                rejected_averaged += n - count_of(got, SampleFate::kept);
            }
        }
    }
    CHECK(rejected > 1000);
    CHECK(rejected_averaged > 500);
    // Several best lines are common with few or rounded samples; most trials compare.
    CHECK(ambiguous < 1000);
}

TEST_CASE("Winsorising with the median found once per set of samples gives the replaced fates",
          "[integration]") {
    // Odd and even counts, few samples, ties, zeros of both signs, far outliers, samples already
    // rejected before; each method that winsorises against the form it had or its reference.
    std::mt19937 random(29);
    std::normal_distribution<double> normal(0.0, 1.0);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    std::size_t compared = 0;
    std::size_t rejected = 0;
    for (int trial = 0; trial < 6000; ++trial) {
        const std::size_t n = trial % 4 == 0 ? 3 + static_cast<std::size_t>(trial / 4 % 3)
                                             : 1 + static_cast<std::size_t>(uniform(random) * 40.0);
        const int kind = trial % 5;
        std::vector<double> x(n);
        for (double& v : x) {
            v = 0.5 + 0.02 * normal(random);
            if (kind == 1) {
                v = std::round(v * 100.0) / 100.0; // ties
            } else if (kind == 2) {
                v = std::round(v * 10.0) / 10.0; // many ties
            } else if (kind == 3) {
                // About 0, with zeros of either sign.
                v = std::round(0.02 * normal(random) * 50.0) / 50.0;
                if (v == 0.0 && uniform(random) < 0.5) {
                    v = -0.0;
                }
            }
            const double u = uniform(random);
            if (u < 0.08) {
                v += 0.5 * uniform(random);
            } else if (u < 0.12) {
                v -= 0.4 * uniform(random);
            } else if (u < 0.14) {
                v += 50.0; // beyond the cutoff
            }
        }
        if (kind == 4 && n > 1) {
            x[n - 1] = x[0]; // equal first and last
        }
        Settings set;
        set.sigma_low = std::array{4.0, 2.5, 1.0}[static_cast<std::size_t>(trial % 3)];
        set.sigma_high = std::array{3.0, 2.0, 1.0}[static_cast<std::size_t>(trial / 3 % 3)];
        set.clip_low = trial % 7 != 0;
        set.clip_high = trial % 11 != 0;
        set.cutoff = std::array{5.0, 0.0, 1.5}[static_cast<std::size_t>(trial / 9 % 3)];
        // Some samples rejected before (as a range rejection would leave them out).
        Fates before(n, SampleFate::kept);
        if (trial % 6 == 5) {
            for (auto& fate : before) {
                if (uniform(random) < 0.15) {
                    fate = SampleFate::rejected_high;
                }
            }
        }
        CAPTURE(trial, n, kind);
        {
            starbench::detail::PixelRejector rejector(
                engine_settings(IntegrationRejection::winsorised_sigma_clipping, set));
            Fates got = before;
            rejector.reject(x, got);
            REQUIRE(got == replaced_winsorised(set, x, before));
            if (trial % 6 != 5) {
                REQUIRE(got ==
                        reference_reject(IntegrationRejection::winsorised_sigma_clipping, set, x));
            }
            rejected += n - count_of(got, SampleFate::kept);
            ++compared;
        }
        if (trial % 6 != 5) {
            // Robust winsorised clipping winsorises about the mean: no median within its passes.
            REQUIRE(
                engine_reject(IntegrationRejection::robust_winsorised_sigma_clipping, set, x) ==
                reference_reject(IntegrationRejection::robust_winsorised_sigma_clipping, set, x));
        }
    }
    CHECK(compared == 6000);
    CHECK(rejected > 3000);
}

TEST_CASE("Rejection methods on constructed pixels give exact counts", "[integration]") {
    Settings set;
    SECTION("min/max orders ties by frame") {
        const Fates fates =
            engine_reject(IntegrationRejection::min_max, set, {1.0, 1.0, 1.0, 5.0, 5.0});
        CHECK(fates == Fates{SampleFate::rejected_low, SampleFate::kept, SampleFate::kept,
                             SampleFate::kept, SampleFate::rejected_high});
        // Two samples, one low and one high: nothing would remain.
        CHECK(count_of(engine_reject(IntegrationRejection::min_max, set, {1.0, 2.0}),
                       SampleFate::kept) == 2);
        // Counts whose sum does not fit a number: nothing would remain either.
        Settings most = set;
        most.low = std::numeric_limits<std::size_t>::max();
        CHECK(count_of(engine_reject(IntegrationRejection::min_max, most, {1.0, 2.0, 3.0}),
                       SampleFate::kept) == 3);
    }
    SECTION("percentile clipping in fractions of the median") {
        const Fates fates = engine_reject(IntegrationRejection::percentile_clipping, set,
                                          {10.0, 10.0, 7.0, 10.0, 12.0, 10.0, 11.0});
        CHECK(fates[2] == SampleFate::rejected_low);  // 0.3 > 0.2
        CHECK(fates[4] == SampleFate::rejected_high); // 0.2 > 0.1
        CHECK(fates[6] == SampleFate::kept);          // 0.1 is not above 0.1
        CHECK(count_of(fates, SampleFate::kept) == 5);
    }
    SECTION("sigma clipping on three samples") {
        set.sigma_high = 1.0;
        // Median 1.1, standard deviation 28.26: 50 lies 1.73 deviations above.
        const Fates fates =
            engine_reject(IntegrationRejection::sigma_clipping, set, {1.0, 1.1, 50.0});
        CHECK(fates == Fates{SampleFate::kept, SampleFate::kept, SampleFate::rejected_high});
    }
    SECTION("the documented and the robust sigma clipping differ on a small stack") {
        // The outlier inflates the standard deviation (40.2) so much that it lies only 2.24
        // deviations above the median; the MAD (0.05) is not moved by it.
        const std::vector<double> x{10.0, 10.1, 9.9, 10.05, 100.0};
        CHECK(count_of(engine_reject(IntegrationRejection::sigma_clipping, set, x),
                       SampleFate::kept) == 5);
        const Fates robust = engine_reject(IntegrationRejection::robust_sigma_clipping, set, x);
        CHECK(robust[4] == SampleFate::rejected_high);
        CHECK(count_of(robust, SampleFate::kept) == 4);
        // Winsorising brings the documented variant to it as well.
        const Fates winsorised =
            engine_reject(IntegrationRejection::winsorised_sigma_clipping, set, x);
        CHECK(winsorised[4] == SampleFate::rejected_high);
        CHECK(count_of(winsorised, SampleFate::kept) == 4);
    }
    SECTION("the documented and the robust winsorised clipping differ on skewed samples") {
        // The documented variant starts from the standard deviation and recentres on the median
        // of the winsorised samples, the robust one starts from the MAD and recentres on their
        // mean, which the skew pulls towards the high sample.
        const std::vector<double> x{1.5, 3.0, 2.0, 5.0, 1.2};
        Settings tight;
        tight.sigma_low = 2.0;
        tight.sigma_high = 2.0;
        const Fates documented =
            engine_reject(IntegrationRejection::winsorised_sigma_clipping, tight, x);
        const Fates robust =
            engine_reject(IntegrationRejection::robust_winsorised_sigma_clipping, tight, x);
        CHECK(documented == Fates{SampleFate::kept, SampleFate::kept, SampleFate::kept,
                                  SampleFate::rejected_high, SampleFate::kept});
        CHECK(count_of(robust, SampleFate::kept) == 5);
    }
    SECTION("every sample can be rejected by the documented methods, never by the robust ones") {
        set.sigma_low = 0.5;
        set.sigma_high = 0.5;
        const std::vector<double> x{1.0, 1.0, 3.0, 3.0};
        const Fates fates = engine_reject(IntegrationRejection::sigma_clipping, set, x);
        CHECK(count_of(fates, SampleFate::rejected_low) == 2);
        CHECK(count_of(fates, SampleFate::rejected_high) == 2);
        CHECK(count_of(engine_reject(IntegrationRejection::robust_sigma_clipping, set, x),
                       SampleFate::kept) == 4);
    }
    SECTION("clip low and clip high switch a side off") {
        std::vector<double> high(15, 0.5);
        for (std::size_t i = 0; i < high.size(); ++i) {
            high[i] += 0.001 * static_cast<double>(i % 3);
        }
        std::vector<double> low = high;
        high[7] = 5.0; // 3.9 standard deviations above
        low[7] = -4.0; // as far below
        set.sigma_low = 3.0;
        CHECK(engine_reject(IntegrationRejection::sigma_clipping, set, high)[7] ==
              SampleFate::rejected_high);
        CHECK(engine_reject(IntegrationRejection::sigma_clipping, set, low)[7] ==
              SampleFate::rejected_low);
        set.clip_high = false;
        CHECK(count_of(engine_reject(IntegrationRejection::sigma_clipping, set, high),
                       SampleFate::kept) == 15);
        CHECK(engine_reject(IntegrationRejection::robust_sigma_clipping, set, low)[7] ==
              SampleFate::rejected_low);
        set.clip_high = true;
        set.clip_low = false;
        CHECK(count_of(engine_reject(IntegrationRejection::sigma_clipping, set, low),
                       SampleFate::kept) == 15);
        CHECK(count_of(engine_reject(IntegrationRejection::robust_sigma_clipping, set, low),
                       SampleFate::kept) == 15);
        CHECK(count_of(engine_reject(IntegrationRejection::min_max, set, low),
                       SampleFate::rejected_low) == 0);
    }
    SECTION("averaged sigma clipping scales the spread of its row with the square root of the "
            "signal") {
        // A row of 40 pixels of 12 samples at levels 0.05 to 0.44, each with a spread of 0.01
        // times the square root of its level; pixel 20 (level 0.25) has a sample 0.15 high.
        std::vector<std::vector<double>> row;
        for (std::size_t p = 0; p < 40; ++p) {
            const double level = 0.05 + 0.01 * static_cast<double>(p);
            std::vector<double> x(12);
            for (std::size_t i = 0; i < x.size(); ++i) {
                x[i] = level + 0.01 * std::sqrt(level) * (static_cast<double>((i + p) % 5) - 2.0);
            }
            row.push_back(x);
        }
        row[20][3] += 0.15;
        starbench::detail::AveragedRow terms;
        std::vector<double> scratch;
        for (const std::vector<double>& x : row) {
            terms.add(starbench::detail::averaged_terms(x, scratch));
        }
        CHECK(terms.pixels == 40);
        CHECK(terms.count == 480);
        set.averaged_factor = terms.factor();
        CHECK(set.averaged_factor == ref_row_factor(row));
        const std::vector<double>& x = row[20];
        const Fates fates = engine_reject(IntegrationRejection::averaged_sigma_clipping, set, x);
        CHECK(fates[3] == SampleFate::rejected_high);
        CHECK(count_of(fates, SampleFate::kept) == 11);
        CHECK(fates == reference_reject(IntegrationRejection::averaged_sigma_clipping, set, x));
        // Measured on the pixel alone (11 samples beyond one, fewer than 16) there is no factor,
        // and nothing is rejected.
        CHECK(ref_row_factor({x}) == 0.0);
        set.averaged_factor = 0.0;
        CHECK(count_of(engine_reject(IntegrationRejection::averaged_sigma_clipping, set, x),
                       SampleFate::kept) == x.size());
        // Without a positive median the model does not hold: such pixels add nothing to the
        // factor, and are not clipped.
        std::vector<double> negative(x.size());
        std::transform(x.begin(), x.end(), negative.begin(), [](double v) { return v - 1.0; });
        CHECK(starbench::detail::averaged_terms(negative, scratch).count == 0);
        set.averaged_factor = ref_row_factor(row);
        CHECK(count_of(engine_reject(IntegrationRejection::averaged_sigma_clipping, set, negative),
                       SampleFate::kept) == x.size());
    }
    SECTION("the sensor noise model in data numbers") {
        // Gain 1 e-/DN, read noise 10 e-: at 0.1 of 65535 DN the noise is
        // sqrt(100 + 6553.5) = 81.57 DN, 0.0012447 in sample units.
        const double sigma = std::sqrt(100.0 + 6553.5) / 65535.0;
        std::vector<double> x(9, 0.1);
        x[1] = 0.1 + 2.0 * sigma;
        x[2] = 0.1 + 3.5 * sigma;
        x[3] = 0.1 - 3.5 * sigma;
        const Fates fates = engine_reject(IntegrationRejection::sensor_noise_clipping, set, x);
        CHECK(fates[1] == SampleFate::kept);
        CHECK(fates[2] == SampleFate::rejected_high); // above 3
        CHECK(fates[3] == SampleFate::kept);          // below 4
        CHECK(count_of(fates, SampleFate::kept) == 8);
    }
    SECTION("linear fit clipping follows a sky that changes from frame to frame") {
        // Twelve frames whose sky rises steadily (a gradient that moves across the field), with
        // a small wobble, and one satellite trail. Sigma clipping takes the frames at the ends
        // of the rise for outliers; the line through the sorted samples does not.
        std::vector<double> x;
        for (std::size_t k = 0; k < 12; ++k) {
            x.push_back(0.1 + 0.01 * static_cast<double>(k) +
                        0.0004 * static_cast<double>((k * 7) % 5));
        }
        Settings tight;
        tight.sigma_low = 1.5;
        tight.sigma_high = 1.5;
        CHECK(count_of(engine_reject(IntegrationRejection::sigma_clipping, tight, x),
                       SampleFate::kept) < 12);
        CHECK(count_of(engine_reject(IntegrationRejection::linear_fit_clipping, tight, x),
                       SampleFate::kept) == 12);
        x[4] = 0.4;
        const Fates fates = engine_reject(IntegrationRejection::linear_fit_clipping, tight, x);
        CHECK(fates[4] == SampleFate::rejected_high);
        CHECK(count_of(fates, SampleFate::kept) == 11);
        if (const auto expected = ref_linear_fit(tight, x)) {
            CHECK(fates == *expected);
        }
        // Four samples are too few for a line.
        const std::vector<double> four{0.1, 0.1, 0.1, 5.0};
        CHECK(count_of(engine_reject(IntegrationRejection::linear_fit_clipping, tight, four),
                       SampleFate::kept) == 4);
    }
    SECTION("the generalised ESD test finds as many outliers as there are") {
        std::vector<double> x;
        for (std::size_t k = 0; k < 20; ++k) {
            x.push_back(0.5 + 0.001 * (static_cast<double>((k * 7) % 11) - 5.0));
        }
        x[3] = 0.6;    // far above
        x[11] = 0.58;  // above as well; masked by the first in a single test
        x[16] = 0.488; // about 3.7 deviations of the rest below
        Settings set_esd;
        const Fates fates = engine_reject(IntegrationRejection::generalised_esd, set_esd, x);
        CHECK(fates[3] == SampleFate::rejected_high);
        CHECK(fates[11] == SampleFate::rejected_high);
        CHECK(fates[16] == SampleFate::rejected_low);
        CHECK(count_of(fates, SampleFate::kept) == 17);
        // Relaxed below, the low sample stays.
        set_esd.esd_low_relaxation = 3.0;
        const Fates relaxed = engine_reject(IntegrationRejection::generalised_esd, set_esd, x);
        CHECK(relaxed[16] == SampleFate::kept);
        CHECK(count_of(relaxed, SampleFate::kept) == 18);
        // At most a share of the samples: 0.1 of 20 is two.
        set_esd.esd_low_relaxation = 1.0;
        set_esd.esd_outliers = 0.1;
        CHECK(count_of(engine_reject(IntegrationRejection::generalised_esd, set_esd, x),
                       SampleFate::kept) >= 18);
    }
    SECTION("the critical values of the generalised ESD test") {
        using starbench::detail::student_t_quantile;
        // Quantiles of Student's t from the standard tables.
        CHECK_THAT(student_t_quantile(0.975, 10.0), WithinAbs(2.228139, 1e-6));
        CHECK_THAT(student_t_quantile(0.995, 1.0), WithinAbs(63.65674, 1e-4));
        CHECK_THAT(student_t_quantile(0.95, 5.0), WithinAbs(2.015048, 1e-6));
        CHECK_THAT(student_t_quantile(0.999, 30.0), WithinAbs(3.385185, 1e-6));
        // Rosner's lambda for 54 values at 0.05, for the first three steps, as tabulated in the
        // worked example of the NIST/SEMATECH e-Handbook of Statistical Methods.
        const std::vector<double> lambda = starbench::detail::esd_critical_values(0.05, 54);
        CHECK_THAT(lambda[54], WithinAbs(3.158, 1e-3));
        CHECK_THAT(lambda[53], WithinAbs(3.151, 1e-3));
        CHECK_THAT(lambda[52], WithinAbs(3.143, 1e-3));
    }
    SECTION("winsorised sigma clipping leaves out far samples first") {
        // A far outlier among 14 samples: with the cutoff it goes before the winsorising, which
        // then measures the spread of the rest; without, it widens that spread so far that the
        // milder outlier stays.
        std::vector<double> x(14, 0.0);
        for (std::size_t k = 0; k < x.size(); ++k) {
            x[k] = 0.5 + 0.002 * (static_cast<double>((k * 5) % 7) - 3.0);
        }
        x[2] = 50.0;
        x[9] = 0.53;
        Settings with;
        with.sigma_high = 4.0;
        const Fates cut = engine_reject(IntegrationRejection::winsorised_sigma_clipping, with, x);
        CHECK(cut[2] == SampleFate::rejected_high);
        CHECK(cut[9] == SampleFate::rejected_high);
        CHECK(cut == reference_reject(IntegrationRejection::winsorised_sigma_clipping, with, x));
        with.cutoff = 0.0;
        CHECK(engine_reject(IntegrationRejection::winsorised_sigma_clipping, with, x) ==
              reference_reject(IntegrationRejection::winsorised_sigma_clipping, with, x));
    }
    SECTION("tiny stacks") {
        for (std::size_t n = 1; n <= 5; ++n) {
            std::vector<double> x(n, 1.0);
            for (std::size_t i = 0; i < n; ++i) {
                x[i] += 0.01 * static_cast<double>(i);
            }
            x.back() = 9.0;
            for (const auto method : all_methods) {
                CAPTURE(n, starbench::identifier(method));
                const auto expected = any_reference(method, set, x);
                REQUIRE(expected);
                CHECK(engine_reject(method, set, x) == *expected);
                if (n < 3 && method != IntegrationRejection::min_max &&
                    method != IntegrationRejection::percentile_clipping) {
                    CHECK(count_of(engine_reject(method, set, x), SampleFate::kept) == n);
                }
            }
        }
    }
}

TEST_CASE("Kept samples are combined as the combination says", "[integration]") {
    using starbench::detail::combine_kept;
    std::vector<double> scratch;
    const std::vector<double> x{0.3, 0.1, 0.5, 0.2, 0.4, 9.0};
    const std::vector<double> w{1.0, 1.0, 1.0, 1.0, 6.0, 1.0};
    const Fates fates{SampleFate::kept, SampleFate::kept, SampleFate::kept,
                      SampleFate::kept, SampleFate::kept, SampleFate::rejected_high};
    const std::vector<double> ones(6, 1.0);
    CHECK(combine_kept(IntegrationCombination::average, x, ones, fates, scratch) ==
          (0.3 + 0.1 + 0.5 + 0.2 + 0.4) / 5.0);
    CHECK(combine_kept(IntegrationCombination::average, x, w, fates, scratch) ==
          (0.3 + 0.1 + 0.5 + 0.2 + 6.0 * 0.4) / 10.0);
    CHECK(combine_kept(IntegrationCombination::median, x, w, fates, scratch) == 0.3);
    CHECK(combine_kept(IntegrationCombination::minimum, x, w, fates, scratch) == 0.1);
    CHECK(combine_kept(IntegrationCombination::maximum, x, w, fates, scratch) == 0.5);
    const Fates four{SampleFate::kept, SampleFate::kept,         SampleFate::kept,
                     SampleFate::kept, SampleFate::rejected_low, SampleFate::rejected_high};
    CHECK(combine_kept(IntegrationCombination::median, x, w, four, scratch) == (0.2 + 0.3) / 2.0);
    const Fates none(6, SampleFate::rejected_low);
    CHECK(std::isnan(combine_kept(IntegrationCombination::average, x, w, none, scratch)));
}

// --- Whole runs --------------------------------------------------------------------------------

TEST_CASE("Each combination of a stack", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_combinations");
    const std::vector<double> levels{0.3, 0.1, 0.5, 0.2, 0.4};
    std::vector<Image> images;
    for (std::size_t k = 0; k < levels.size(); ++k) {
        images.push_back(
            frame_of(8, 6, 1, [&](std::size_t, std::size_t, std::size_t) { return levels[k]; }));
        starbench::test::set_keyword(images.back(), "EXPTIME", k == 4 ? 360.0 : 60.0);
    }
    const Paths paths = save_all(directory, images);
    const auto value = [&](IntegrationCombination combination, IntegrationWeighting weighting) {
        IntegrationOptions options = plain_options(IntegrationRejection::none);
        options.combination = combination;
        options.weighting = weighting;
        options.evaluate_noise = false;
        const auto result = starbench::integrate_frames(paths, options);
        return static_cast<double>(result.image.plane(0)[13]);
    };
    const auto f = [](double v) { return static_cast<double>(static_cast<float>(v)); };
    const auto sample = [&](std::size_t k) {
        return static_cast<double>(static_cast<float>(levels[k]));
    };
    CHECK(value(IntegrationCombination::average, IntegrationWeighting::none) ==
          f((sample(0) + sample(1) + sample(2) + sample(3) + sample(4)) / 5.0));
    CHECK(value(IntegrationCombination::average, IntegrationWeighting::exposure_time) ==
          f((sample(0) + sample(1) + sample(2) + sample(3) + 6.0 * sample(4)) / 10.0));
    CHECK(value(IntegrationCombination::median, IntegrationWeighting::exposure_time) == sample(0));
    CHECK(value(IntegrationCombination::minimum, IntegrationWeighting::none) == sample(1));
    CHECK(value(IntegrationCombination::maximum, IntegrationWeighting::none) == sample(2));
}

TEST_CASE("Each rejection method of a whole run agrees with the per-pixel reference",
          "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_methods");
    const std::size_t width = 23;
    const std::size_t height = 17;
    const std::size_t count = 9;
    std::vector<Image> images = outlier_stack(count, width, height, 2, 5);
    // NaN samples: outside a registered frame.
    for (std::size_t x = 0; x < 4; ++x) {
        images[2].plane(0)[x] = std::numeric_limits<float>::quiet_NaN();
    }
    const Paths paths = save_all(directory, images);
    for (const auto method : all_methods) {
        CAPTURE(starbench::identifier(method));
        IntegrationOptions options = plain_options(method);
        options.sigma_low = 3.0;
        options.sigma_high = 2.5;
        options.sensor_gain = 2.0;
        options.sensor_read_noise = 5.0;
        options.sensor_full_scale = 10000.0;
        const auto result = starbench::integrate_frames(paths, options);
        Settings set;
        set.sigma_low = 3.0;
        set.sigma_high = 2.5;
        set.gain = 2.0;
        set.read_noise = 5.0;
        set.full_scale = 10000.0;
        std::vector<std::uint64_t> low(count, 0);
        std::vector<std::uint64_t> high(count, 0);
        bool same = true;
        bool maps = true;
        for (std::size_t c = 0; c < 2; ++c) {
            // The finite samples of a pixel, in the order of the frames.
            const auto finite_samples = [&](std::size_t i) {
                std::vector<double> x;
                for (std::size_t k = 0; k < count; ++k) {
                    const auto v = static_cast<double>(images[k].plane(c)[i]);
                    if (std::isfinite(v)) {
                        x.push_back(v);
                    }
                }
                return x;
            };
            for (std::size_t i = 0; i < width * height; ++i) {
                if (i % width == 0) {
                    // Averaged sigma clipping: the factor of the row.
                    std::vector<std::vector<double>> row;
                    for (std::size_t x = 0; x < width; ++x) {
                        row.push_back(finite_samples(i + x));
                    }
                    set.averaged_factor = ref_row_factor(row);
                }
                std::vector<double> x;
                std::vector<std::size_t> sources;
                set.sensor.clear();
                for (std::size_t k = 0; k < count; ++k) {
                    const auto v = static_cast<double>(images[k].plane(c)[i]);
                    if (std::isfinite(v)) {
                        x.push_back(v);
                        sources.push_back(k);
                        if (method == IntegrationRejection::sensor_noise_clipping) {
                            // Not normalised; the model's noise times the frame's excess.
                            set.sensor.push_back(
                                {0.0, 1.0, 0.0, result.report.frames[k].sensor_excess[c]});
                        }
                    }
                }
                // Where the best line of linear fit clipping is not unique, the pixel's own
                // rejection stands for the choice.
                const auto expected_fates = any_reference(method, set, x);
                const Fates fates =
                    expected_fates ? *expected_fates : engine_reject(method, set, x);
                double sum = 0.0;
                std::size_t kept = 0;
                for (std::size_t j = 0; j < x.size(); ++j) {
                    if (fates[j] == SampleFate::kept) {
                        sum += x[j];
                        ++kept;
                    } else if (fates[j] == SampleFate::rejected_low) {
                        ++low[sources[j]];
                    } else {
                        ++high[sources[j]];
                    }
                }
                const double expected = kept > 0 ? sum / static_cast<double>(kept) : ref_median(x);
                same = same && result.image.plane(c)[i] == static_cast<float>(expected);
                const double low_fraction =
                    static_cast<double>(count_of(fates, SampleFate::rejected_low)) / 9.0;
                maps = maps &&
                       result.low_rejection_map->plane(c)[i] == static_cast<float>(low_fraction);
            }
        }
        CHECK(same);
        CHECK(maps);
        std::uint64_t total_low = 0;
        std::uint64_t total_high = 0;
        for (std::size_t k = 0; k < count; ++k) {
            CHECK(result.report.frames[k].rejected_low[0] +
                      result.report.frames[k].rejected_low[1] ==
                  low[k]);
            CHECK(result.report.frames[k].rejected_high[0] +
                      result.report.frames[k].rejected_high[1] ==
                  high[k]);
            total_low += low[k];
            total_high += high[k];
        }
        CHECK(result.report.rejected_low[0] + result.report.rejected_low[1] == total_low);
        CHECK(result.report.rejected_high[0] + result.report.rejected_high[1] == total_high);
        CHECK(result.report.non_finite_samples == 4);
        // The satellite trail of frame 3 is gone. Averaged sigma clipping measures its noise
        // model on the row, the trail's samples among them, which run along all of row 5; the
        // mean deviation from the line of linear fit clipping takes in the trail too.
        if (method != IntegrationRejection::none && method != IntegrationRejection::min_max &&
            method != IntegrationRejection::percentile_clipping &&
            method != IntegrationRejection::averaged_sigma_clipping &&
            method != IntegrationRejection::linear_fit_clipping) {
            for (std::size_t x = 0; x < width; ++x) {
                CHECK_THAT(result.image.plane(0)[5 * width + x],
                           WithinAbs(0.3 + 0.001 * static_cast<double>(x), 0.02));
            }
        }
    }
}

TEST_CASE("A pixel whose every sample is rejected takes the median", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_all_rejected");
    // Two pixels: one where 1, 1, 3, 3 are all rejected at 0.5 deviations, one where every sample
    // lies at or below the range limit.
    const std::vector<double> first{1.0, 1.0, 3.0, 3.0};
    const std::vector<double> second{-0.1, 0.0, -0.3, -0.2};
    std::vector<Image> images;
    for (std::size_t k = 0; k < 4; ++k) {
        images.push_back(frame_of(2, 1, 1, [&](std::size_t, std::size_t x, std::size_t) {
            return x == 0 ? first[k] : second[k];
        }));
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::sigma_clipping);
    options.sigma_low = 0.5;
    options.sigma_high = 0.5;
    options.range_low = true;
    options.range_low_limit = 0.0;
    options.evaluate_noise = false;
    const auto result = starbench::integrate_frames(paths, options);
    CHECK(result.image.plane(0)[0] == 2.0F);
    CHECK(result.image.plane(0)[1] ==
          static_cast<float>((static_cast<double>(-0.2F) + static_cast<double>(-0.1F)) / 2.0));
    CHECK(result.report.all_rejected_pixels == std::vector<std::uint64_t>{2});
    CHECK(result.low_rejection_map->plane(0)[0] == 0.5F);
    CHECK(result.high_rejection_map->plane(0)[0] == 0.5F);
    CHECK(result.report.range_low == std::vector<std::uint64_t>{4});
    CHECK(result.report.rejected_low == std::vector<std::uint64_t>{2});
    // The maps count the range rejection too, unless asked not to; the report keeps it apart.
    CHECK(result.low_rejection_map->plane(0)[1] == 1.0F);
    options.map_range_rejection = false;
    const auto apart = starbench::integrate_frames(paths, options);
    CHECK(apart.low_rejection_map->plane(0)[1] == 0.0F);
    CHECK(apart.low_rejection_map->plane(0)[0] == 0.5F);
    CHECK(starbench::test::identical(apart.image, result.image));
    CHECK(apart.report.range_low == result.report.range_low);
}

TEST_CASE("Range rejection leaves out samples outside the limits", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_range");
    std::vector<Image> images;
    for (std::size_t k = 0; k < 5; ++k) {
        images.push_back(frame_of(4, 4, 1, [&](std::size_t, std::size_t x, std::size_t y) {
            if (k == 1 && x == 1 && y == 1) {
                return 0.0; // an empty border pixel
            }
            if (k == 2 && x == 2) {
                return 0.99; // saturated
            }
            return 0.2 + 0.01 * static_cast<double>(k);
        }));
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.range_low = true;
    options.range_high = true;
    options.range_high_limit = 0.98;
    options.evaluate_noise = false;
    const auto result = starbench::integrate_frames(paths, options);
    CHECK(result.report.frames[1].range_low[0] == 1);
    CHECK(result.report.frames[2].range_high[0] == 4);
    const auto level = [](std::size_t k) {
        return static_cast<double>(static_cast<float>(0.2 + 0.01 * static_cast<double>(k)));
    };
    CHECK(result.image.plane(0)[1 * 4 + 1] ==
          static_cast<float>((level(0) + level(2) + level(3) + level(4)) / 4.0));
    CHECK(result.image.plane(0)[0 * 4 + 2] ==
          static_cast<float>((level(0) + level(1) + level(3) + level(4)) / 4.0));
    // The statistics leave them out too.
    CHECK_THAT(result.report.frames[2].location[0], WithinAbs(0.22, 1e-6));
}

TEST_CASE("Each normalisation recovers injected offsets and scales", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_normalisation");
    const std::size_t width = 96;
    const std::size_t height = 80;
    const std::vector<double> scales{1.0, 0.8, 1.25, 0.9, 1.1, 0.7};
    const std::vector<double> offsets{0.05, 0.02, 0.08, 0.0, 0.11, 0.04};
    const double sigma = 0.004;
    // The signal: a gradient and a few stars.
    const auto signal = [&](std::size_t x, std::size_t y) {
        double v = 0.15 + 0.2 * static_cast<double>(x) / static_cast<double>(width) +
                   0.1 * static_cast<double>(y) / static_cast<double>(height);
        for (const auto& [sx, sy] : {std::pair{20.0, 30.0}, std::pair{70.0, 50.0}}) {
            const double r2 = (static_cast<double>(x) - sx) * (static_cast<double>(x) - sx) +
                              (static_cast<double>(y) - sy) * (static_cast<double>(y) - sy);
            v += 0.4 * std::exp(-r2 / 4.0);
        }
        return v;
    };

    for (const auto estimator : {ScaleEstimator::mad, ScaleEstimator::average_absolute_deviation,
                                 ScaleEstimator::biweight_midvariance}) {
        CAPTURE(starbench::identifier(estimator));
        std::mt19937 random(7);
        std::normal_distribution<double> noise(0.0, sigma);
        std::vector<Image> images;
        for (std::size_t k = 0; k < scales.size(); ++k) {
            images.push_back(
                frame_of(width, height, 1, [&](std::size_t, std::size_t x, std::size_t y) {
                    return scales[k] * (signal(x, y) + noise(random)) + offsets[k];
                }));
        }
        const Paths paths = save_all(directory / starbench::identifier(estimator), images);
        IntegrationOptions options = plain_options(IntegrationRejection::winsorised_sigma_clipping);
        options.scale_estimator = estimator;
        options.evaluate_noise = false;

        SECTION("additive with scaling") {
            options.output_normalisation = IntegrationNormalisation::additive_with_scaling;
            options.rejection_normalisation = IntegrationNormalisation::additive_with_scaling;
            const auto result = starbench::integrate_frames(paths, options);
            std::vector<double> error;
            for (std::size_t k = 0; k < scales.size(); ++k) {
                const auto& f = result.report.frames[k];
                CHECK_THAT(f.output_scale[0], WithinRel(scales[0] / scales[k], 0.02));
                CHECK(f.rejection_scale[0] == f.output_scale[0]);
                // A level of the frame's signal maps to that of the reference.
                const double level = scales[k] * 0.3 + offsets[k];
                CHECK_THAT((level - f.output_offset[0]) * f.output_scale[0] + f.output_reference[0],
                           WithinAbs(scales[0] * 0.3 + offsets[0], 0.004));
            }
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    error.push_back(result.image.plane(0)[y * width + x] -
                                    (scales[0] * signal(x, y) + offsets[0]));
                }
            }
            // Within the noise of the mean of six frames (and the errors of the estimates).
            CHECK(rms_about(error, 0.0) < 2.0 * sigma / std::sqrt(6.0));
        }
        SECTION("multiplicative") {
            options.output_normalisation = IntegrationNormalisation::multiplicative;
            options.rejection_normalisation = IntegrationNormalisation::multiplicative;
            const auto result = starbench::integrate_frames(paths, options);
            for (std::size_t k = 0; k < scales.size(); ++k) {
                const auto& f = result.report.frames[k];
                CHECK(f.output_offset[0] == 0.0);
                CHECK_THAT(f.output_scale[0],
                           WithinRel(result.report.frames[0].location[0] / f.location[0], 1e-15));
            }
        }
    }

    SECTION("additive and multiplicative on frames that differ only so") {
        std::mt19937 random(9);
        std::normal_distribution<double> noise(0.0, sigma);
        std::vector<Image> added;
        std::vector<Image> multiplied;
        for (std::size_t k = 0; k < scales.size(); ++k) {
            added.push_back(
                frame_of(width, height, 1, [&](std::size_t, std::size_t x, std::size_t y) {
                    return signal(x, y) + noise(random) + offsets[k];
                }));
            multiplied.push_back(
                frame_of(width, height, 1, [&](std::size_t, std::size_t x, std::size_t y) {
                    return scales[k] * (signal(x, y) + noise(random));
                }));
        }
        IntegrationOptions options = plain_options(IntegrationRejection::none);
        options.evaluate_noise = false;
        options.output_normalisation = IntegrationNormalisation::additive;
        const auto a = starbench::integrate_frames(save_all(directory / "added", added), options);
        options.output_normalisation = IntegrationNormalisation::multiplicative;
        const auto m =
            starbench::integrate_frames(save_all(directory / "multiplied", multiplied), options);
        for (std::size_t k = 0; k < scales.size(); ++k) {
            const auto& fa = a.report.frames[k];
            CHECK(fa.output_scale[0] == 1.0);
            CHECK_THAT(fa.output_reference[0] - fa.output_offset[0],
                       WithinAbs(offsets[0] - offsets[k], 0.002));
            CHECK_THAT(m.report.frames[k].output_scale[0], WithinRel(scales[0] / scales[k], 0.01));
            // No rejection normalisation was asked for.
            CHECK(fa.rejection_scale[0] == 1.0);
            CHECK(fa.rejection_offset[0] == 0.0);
        }
    }
}

TEST_CASE("The message of a normalisation names the frame that does not fit, also the reference",
          "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_normalisation_messages");
    std::mt19937 random(8);
    std::normal_distribution<double> noise(0.0, 0.01);
    const auto noisy = [&](double level) {
        return frame_of(32, 32, 1, [&](std::size_t, std::size_t, std::size_t) {
            return level + noise(random);
        });
    };
    const Image flat =
        frame_of(32, 32, 1, [](std::size_t, std::size_t, std::size_t) { return 0.5; });
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.reference_frame = 1;
    options.evaluate_noise = false;
    const auto message = [&](const Paths& paths) {
        try {
            (void)starbench::integrate_frames(paths, options);
        } catch (const starbench::ProcessError& error) {
            return std::string(error.what());
        }
        return std::string("no error");
    };

    SECTION("a median that is not above 0") {
        const Paths reference = save_all(directory / "median", {noisy(0.5), noisy(-0.2)});
        const Paths other = save_all(directory / "other", {noisy(-0.2), noisy(0.5)});
        for (const auto normalisation : {IntegrationNormalisation::multiplicative,
                                         IntegrationNormalisation::multiplicative_with_scaling}) {
            options.output_normalisation = normalisation;
            CHECK_THAT(message(reference), ContainsSubstring("frame_1.fits has the median -0."));
            CHECK_THAT(message(other), ContainsSubstring("frame_0.fits has the median -0."));
        }
    }
    SECTION("no spread") {
        const Paths reference = save_all(directory / "spread", {noisy(0.5), flat});
        const Paths other = save_all(directory / "flat", {flat, noisy(0.5)});
        for (const auto normalisation : {IntegrationNormalisation::multiplicative_with_scaling,
                                         IntegrationNormalisation::additive_with_scaling}) {
            options.output_normalisation = normalisation;
            CHECK_THAT(message(reference),
                       ContainsSubstring("frame_1.fits has no measurable spread"));
            CHECK_THAT(message(other), ContainsSubstring("frame_0.fits has no measurable spread"));
        }
    }
}

TEST_CASE("Noise weights do not reward a smooth gradient, and follow the transparency",
          "[integration]") {
    // Frames of 256 x 192 pixels: a sky of 0.05, fine structure (a pattern of 16 pixels whose
    // spread is ten times the noise) seen through a transparency, and white noise of 0.002 that
    // the header gives. A smooth gradient added without noise must leave the weights as they
    // are; a frame of half the transparency gets a quarter of the weight.
    const auto directory = starbench::test::fresh_directory("integration_gradient_weights");
    const std::size_t width = 256;
    const std::size_t height = 192;
    const double noise = 0.002;
    const auto make = [&](std::size_t k, double transparency, int gradient) {
        std::mt19937 random(static_cast<unsigned>(100 + k));
        std::normal_distribution<double> gauss(0.0, noise);
        Image image = frame_of(width, height, 1, [&](std::size_t, std::size_t x, std::size_t y) {
            const double u = static_cast<double>(x);
            const double v = static_cast<double>(y);
            const double pattern =
                0.02 * (std::sin(u * 0.39) * std::cos(v * 0.41) + 0.5 * std::sin((u + v) * 0.23));
            double value = 0.05 + transparency * (0.03 + pattern) + gauss(random);
            const double sky = 0.05;
            const double cx = u / static_cast<double>(width) - 0.5;
            const double cy = v / static_cast<double>(height) - 0.5;
            if (gradient == 1) {
                value += 3.0 * sky * (u / static_cast<double>(width)); // linear, 3 skies
            } else if (gradient == 2) {
                value += 2.0 * sky * 2.0 * (cx * cx + cy * cy); // radial, about 1 sky at corners
            }
            return value;
        });
        starbench::test::set_keyword(image, "NOISE00", noise);
        return image;
    };
    IntegrationOptions options;
    options.weighting = IntegrationWeighting::noise;
    options.rejection = IntegrationRejection::none;
    options.evaluate_noise = false;
    const auto weights = [&](const std::string& name, const std::vector<Image>& images) {
        const auto result =
            starbench::integrate_frames(save_all(directory / name, images), options);
        std::vector<double> w;
        for (const auto& frame : result.report.frames) {
            w.push_back(frame.weight[0]);
        }
        return std::pair{w, result.report.warnings};
    };
    std::vector<Image> plain;
    std::vector<Image> graded;
    for (std::size_t k = 0; k < 5; ++k) {
        const double transparency = k == 4 ? 0.5 : 1.0;
        plain.push_back(make(k, transparency, 0));
        graded.push_back(make(k, transparency, k == 2 ? 1 : (k == 3 || k == 4) ? 2 : 0));
    }
    const auto [without, without_warnings] = weights("plain", plain);
    const auto [with, with_warnings] = weights("graded", graded);
    for (std::size_t k = 0; k < 5; ++k) {
        CAPTURE(k);
        CHECK_THAT(with[k] / without[k], WithinAbs(1.0, 0.02));
    }
    // Half the transparency: about a quarter of the weight, with the gradient too.
    CHECK_THAT(without[4], WithinAbs(0.25, 0.05));
    CHECK_THAT(with[4], WithinAbs(0.25, 0.05));
    CHECK(without_warnings.empty());
    CHECK(with_warnings.empty());

    // A frame whose header claims a third of the noise outweighs the others nine times over.
    std::vector<Image> claimed = plain;
    starbench::test::set_keyword(claimed[1], "NOISE00", noise / 3.0);
    const auto [dominated, warnings] = weights("claimed", claimed);
    CHECK(dominated[1] > 8.0 * dominated[0]);
    REQUIRE(warnings.size() == 1);
    CHECK_THAT(warnings[0], ContainsSubstring("frame_1.fits: its weight is"));
    CHECK_THAT(warnings[0], ContainsSubstring("times the median weight"));
}

TEST_CASE("Weights follow their formulas", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_weights");
    const std::size_t width = 128;
    const std::size_t height = 128;
    const std::vector<double> sigmas{0.01, 0.02, 0.006, 0.015, 0.03, 0.012};
    const std::vector<double> exposures{60.0, 120.0, 30.0, 300.0, 60.0, 90.0};
    std::mt19937 random(21);
    std::vector<Image> images;
    for (std::size_t k = 0; k < sigmas.size(); ++k) {
        std::normal_distribution<double> noise(0.0, sigmas[k]);
        images.push_back(frame_of(width, height, 1, [&](std::size_t, std::size_t, std::size_t) {
            return 0.5 + noise(random);
        }));
        starbench::test::set_keyword(images.back(), "EXPTIME", exposures[k]);
        starbench::test::set_keyword(images.back(), "MYWEIGHT", 1.0 + static_cast<double>(k));
    }
    const Paths measured = save_all(directory / "measured", images);
    for (std::size_t k = 0; k < images.size(); ++k) {
        starbench::test::set_keyword(images[k], "NOISE00", sigmas[k]);
    }
    const Paths given = save_all(directory / "given", images);

    IntegrationOptions options = plain_options(IntegrationRejection::none);
    double inverse = 0.0;
    for (const double s : sigmas) {
        inverse += 1.0 / (s * s);
    }
    const double optimal = 1.0 / std::sqrt(inverse);

    SECTION("inverse variance from the keywords, and the noise of the optimal mean") {
        options.weighting = IntegrationWeighting::noise;
        const auto result = starbench::integrate_frames(given, options);
        for (std::size_t k = 0; k < sigmas.size(); ++k) {
            CHECK(result.report.frames[k].noise_source == starbench::NoiseSource::keyword);
            CHECK_THAT(result.report.frames[k].weight[0],
                       WithinRel((sigmas[0] * sigmas[0]) / (sigmas[k] * sigmas[k]), 1e-12));
        }
        const auto values = plane_of(result.image);
        CHECK_THAT(rms_about(values, 0.5), WithinRel(optimal, 0.05));
        // The unweighted mean is noisier.
        options.weighting = IntegrationWeighting::none;
        const auto plain = starbench::integrate_frames(given, options);
        double sum = 0.0;
        for (const double s : sigmas) {
            sum += s * s;
        }
        CHECK_THAT(rms_about(plane_of(plain.image), 0.5),
                   WithinRel(std::sqrt(sum) / static_cast<double>(sigmas.size()), 0.05));
        // The noise of the result, measured.
        CHECK_THAT(result.report.noise[0], WithinRel(optimal, 0.05));
    }
    SECTION("inverse variance from the measured noise") {
        options.weighting = IntegrationWeighting::noise;
        const auto result = starbench::integrate_frames(measured, options);
        for (std::size_t k = 0; k < sigmas.size(); ++k) {
            const auto& f = result.report.frames[k];
            CHECK(f.noise_source == starbench::NoiseSource::measured);
            CHECK_THAT(f.noise[0], WithinRel(sigmas[k], 0.03));
            CHECK_THAT(f.weight[0], WithinRel(1.0 / (f.noise[0] * f.noise[0]) *
                                                  (result.report.frames[0].noise[0] *
                                                   result.report.frames[0].noise[0]),
                                              1e-12));
        }
    }
    SECTION("inverse variance with the normalisation factor") {
        options.weighting = IntegrationWeighting::noise;
        options.output_normalisation = IntegrationNormalisation::multiplicative;
        std::vector<Image> scaled = images;
        for (std::size_t k = 0; k < scaled.size(); ++k) {
            for (float& v : scaled[k].plane(0)) {
                v = static_cast<float>(v * (1.0 + 0.1 * static_cast<double>(k)));
            }
        }
        const auto result =
            starbench::integrate_frames(save_all(directory / "scaled", scaled), options);
        const auto& f0 = result.report.frames[0];
        for (std::size_t k = 0; k < sigmas.size(); ++k) {
            const auto& f = result.report.frames[k];
            const double w = 1.0 / std::pow(f.output_scale[0] * sigmas[k], 2.0);
            const double w0 = 1.0 / std::pow(f0.output_scale[0] * sigmas[0], 2.0);
            CHECK_THAT(f.weight[0], WithinRel(w / w0, 1e-12));
        }
    }
    SECTION("signal to noise") {
        options.weighting = IntegrationWeighting::snr;
        const auto result = starbench::integrate_frames(given, options);
        const auto& f0 = result.report.frames[0];
        for (const auto& f : result.report.frames) {
            CHECK_THAT(f.weight[0],
                       WithinRel((f.scale[0] * f.scale[0] / (f.noise[0] * f.noise[0])) /
                                     (f0.scale[0] * f0.scale[0] / (f0.noise[0] * f0.noise[0])),
                                 1e-12));
        }
    }
    SECTION("stored channel weights or SSWEIGHT are used and leave the stack unweighted") {
        options.weighting = IntegrationWeighting::stored;
        CHECK_THROWS_AS(starbench::integrate_frames(given, options), starbench::ProcessError);
        for (std::size_t k = 0; k < images.size(); ++k) {
            starbench::test::set_keyword(images[k], "SSWEIGHT", 1.0);
            if (k == 1) {
                starbench::set_image_weights(images[k].metadata(), std::array{0.25});
            }
        }
        const auto result =
            starbench::integrate_frames(save_all(directory / "stored", images), options);
        CHECK(result.report.frames[1].weight[0] == 0.25);
        CHECK(starbench::image_weights(result.image.metadata(), 1).empty());
    }
    SECTION("a formula uses saved measurements and exposure, and rejects invalid output") {
        options.weighting = IntegrationWeighting::formula;
        options.weight_formula = "exposure / max(fwhm, 0.1)^2";
        for (const auto& file : given) {
            options.measures[file].fwhm = 2;
        }
        options.measures[given[1]].fwhm = 4;
        const auto integrated = starbench::integrate_frames(given, options);
        CHECK(integrated.report.frames[1].weight[0] == 0.5);
        options.weight_formula = "if(finite(snr), snr, 1)";
        CHECK(starbench::WeightFormula(options.weight_formula).evaluate({}) == 1.0);
        options.weight_formula = "0";
        CHECK_THROWS_AS(starbench::integrate_frames(given, options), starbench::ProcessError);
        options.weight_formula = "-1";
        CHECK_THROWS_AS(starbench::integrate_frames(given, options), starbench::ProcessError);
        options.weight_formula = "image(\"bad\")";
        CHECK_THROWS_AS(starbench::integrate_frames(given, options), starbench::ParameterError);
        options.weight_formula = "1 / (fwhm - 2)";
        CHECK_THROWS_AS(starbench::integrate_frames(given, options), starbench::ProcessError);
    }
    SECTION("exposure time and a keyword") {
        options.weighting = IntegrationWeighting::exposure_time;
        auto result = starbench::integrate_frames(given, options);
        for (std::size_t k = 0; k < sigmas.size(); ++k) {
            CHECK(result.report.frames[k].weight[0] == exposures[k] / exposures[0]);
        }
        options.weighting = IntegrationWeighting::keyword;
        options.weight_keyword = "MYWEIGHT";
        result = starbench::integrate_frames(given, options);
        for (std::size_t k = 0; k < sigmas.size(); ++k) {
            CHECK(result.report.frames[k].weight[0] == 1.0 + static_cast<double>(k));
        }
        options.weight_keyword = "NOSUCHKEY";
        CHECK_THROWS_WITH(starbench::integrate_frames(given, options),
                          ContainsSubstring("NOSUCHKEY"));
    }
    SECTION("the minimum weight and the reference of the highest weight") {
        options.weighting = IntegrationWeighting::noise;
        options.minimum_weight = 0.05; // frame 4: (0.006 / 0.03)^2 = 0.04 of the best
        options.reference_highest_weight = true;
        const auto result = starbench::integrate_frames(given, options);
        CHECK(result.report.reference == 2);
        CHECK(result.report.frames[2].weight[0] == 1.0);
        CHECK_FALSE(result.report.frames[4].included);
        CHECK(result.report.included == 5);
        const auto* combined = keyword_of(result.image, "NCOMBINE");
        REQUIRE(combined != nullptr);
        CHECK(std::get<std::int64_t>(combined->value) == 5);
        CHECK(result.report.frames[4].rejected_low[0] == 0);
        // A given reference below the minimum is left out like the others; the frame of the
        // highest weight takes its place, and a warning says so.
        options.reference_highest_weight = false;
        options.reference_frame = 4;
        const auto replaced = starbench::integrate_frames(given, options);
        CHECK(replaced.report.reference == 2);
        CHECK_FALSE(replaced.report.frames[4].included);
        CHECK(replaced.report.included == 5);
        CHECK(replaced.report.frames[2].weight[0] == 1.0);
        CHECK(std::any_of(replaced.report.warnings.begin(), replaced.report.warnings.end(),
                          [](const std::string& warning) {
                              return warning.find("is the reference instead") != std::string::npos;
                          }));
        // The same samples as with the reference of the highest weight asked for.
        CHECK(std::equal(replaced.image.plane(0).begin(), replaced.image.plane(0).end(),
                         result.image.plane(0).begin()));
    }
}

TEST_CASE("Clipping on a stack with Poisson noise removes the outliers", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_poisson");
    const std::size_t width = 40;
    const std::size_t height = 30;
    const std::size_t count = 15;
    // Photon counts with a mean of 2000 electrons at gain 1, read as data numbers over 10000.
    std::mt19937 random(31);
    // Invert the Poisson CDF so each library draws the same counts. Start at the mode
    // with relative weight 1 because exp(-mean) underflows at these photon levels.
    std::array<std::vector<double>, width> cumulative;
    for (std::size_t x = 0; x < width; ++x) {
        const std::size_t mean = 2000 + 10 * x;
        auto& weights = cumulative[x];
        weights.resize(mean + 1);
        weights[mean] = 1.0;
        for (std::size_t i = mean; i > 0; --i) {
            weights[i - 1] = weights[i] * static_cast<double>(i) / static_cast<double>(mean);
        }
        while (weights.back() > 1e-18) {
            weights.push_back(weights.back() * static_cast<double>(mean) /
                              static_cast<double>(weights.size()));
        }
        std::partial_sum(weights.begin(), weights.end(), weights.begin());
    }
    std::vector<Image> images;
    for (std::size_t k = 0; k < count; ++k) {
        images.push_back(frame_of(width, height, 1, [&](std::size_t, std::size_t x, std::size_t y) {
            const auto& cdf = cumulative[x];
            const double u = (static_cast<double>(random()) + 0.5) * 0x1p-32;
            const auto at = std::upper_bound(cdf.begin(), cdf.end(), u * cdf.back());
            double v = static_cast<double>(at - cdf.begin()) / 10000.0;
            if ((x + y * 3 + k * 7) % 29 == 0) {
                v += 0.1;
            }
            return v;
        }));
    }
    const Paths paths = save_all(directory, images);
    for (const auto method :
         {IntegrationRejection::sigma_clipping, IntegrationRejection::winsorised_sigma_clipping,
          IntegrationRejection::averaged_sigma_clipping,
          IntegrationRejection::sensor_noise_clipping, IntegrationRejection::robust_sigma_clipping,
          IntegrationRejection::robust_winsorised_sigma_clipping}) {
        CAPTURE(starbench::identifier(method));
        IntegrationOptions options = plain_options(method);
        options.sensor_gain = 1.0;
        options.sensor_read_noise = 0.0;
        options.sensor_full_scale = 10000.0;
        options.evaluate_noise = false;
        const auto result = starbench::integrate_frames(paths, options);
        std::vector<double> error;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                error.push_back(result.image.plane(0)[y * width + x] -
                                (2000.0 + 10.0 * static_cast<double>(x)) / 10000.0);
            }
        }
        // The noise of the mean of 15 frames is sqrt(2000) / 10000 / sqrt(15) = 0.00115; the hits
        // would add 0.1 / 15 at about every second pixel.
        CHECK(rms_about(error, 0.0) < 0.0013);
        std::uint64_t injected = 0;
        for (std::size_t k = 0; k < count; ++k) {
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    injected += (x + y * 3 + k * 7) % 29 == 0 ? 1U : 0U;
                }
            }
        }
        CHECK(result.report.rejected_high[0] >= injected);
        CHECK(result.report.rejected_high[0] + result.report.rejected_low[0] <
              injected + width * height * count / 50);
    }
}

TEST_CASE("Sensor noise clipping takes the gain from EGAIN of the frames", "[integration]") {
    // A sensor of 0.25 e-/DN and 1.5 e- read noise under a faint sky, with stars of 10 to 40 times
    // its level on every eighth column and row.
    const auto directory = starbench::test::fresh_directory("integration_egain");
    const std::size_t width = 192;
    const std::size_t height = 128;
    const std::size_t count = 16;
    const double gain = 0.25;
    const double read_noise = 1.5;
    const auto star = [](std::size_t x, std::size_t y) { return x % 8 == 3 && y % 8 == 3; };
    const auto frames = [&](const std::string& name, const std::vector<double>& recorded) {
        std::mt19937 random(23);
        std::vector<Image> images;
        for (std::size_t k = 0; k < count; ++k) {
            images.push_back(
                frame_of(width, height, 1, [&](std::size_t, std::size_t x, std::size_t y) {
                    const double level = star(x, y) ? 600.0 + 10.0 * static_cast<double>(x) : 60.0;
                    std::poisson_distribution<int> light(level * gain);
                    std::normal_distribution<double> read(0.0, read_noise);
                    return (static_cast<double>(light(random)) + read(random)) / gain / 65535.0;
                }));
            if (k < recorded.size()) {
                images.back().metadata().keywords.push_back({"EGAIN", recorded[k], "e-/ADU"});
            }
        }
        return save_all(directory / name, images);
    };
    const auto integrate = [&](const Paths& paths, const IntegrationOptions& options) {
        auto result = starbench::integrate_frames(paths, options);
        double rejected = 0.0;
        double stars = 0.0;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                if (star(x, y)) {
                    stars += 1.0;
                    rejected += static_cast<double>(result.low_rejection_map->at(x, y)) +
                                static_cast<double>(result.high_rejection_map->at(x, y));
                }
            }
        }
        return std::pair(std::move(result.report), rejected / stars);
    };
    const auto warned = [](const starbench::IntegrationReport& report, const std::string& text) {
        return std::any_of(
            report.warnings.begin(), report.warnings.end(),
            [&](const std::string& warning) { return warning.find(text) != std::string::npos; });
    };
    IntegrationOptions options = plain_options(IntegrationRejection::sensor_noise_clipping);
    options.evaluate_noise = false;
    IntegrationOptions from_header = options;
    from_header.sensor_gain_from_header = true;

    SECTION("with the read noise the measured noise allows") {
        const Paths paths = frames("all", std::vector<double>(count, gain));
        const auto [report, rejected] = integrate(paths, from_header);
        CHECK(report.options.sensor_gain == gain);
        CHECK(report.options.sensor_gain_from_header);
        CHECK(std::abs(report.options.sensor_read_noise - read_noise) < 0.3);
        CHECK_FALSE(warned(report, "EGAIN"));
        CHECK_FALSE(warned(report, "times the noise of the sensor model"));
        CHECK(starbench::detail::integration_rejection_text(report.options)
                  .find("0.25 e-/DN (EGAIN)") != std::string::npos);

        // Fewer samples of the stars go than with the defaults, and than with the gain alone.
        IntegrationOptions gain_alone = options;
        gain_alone.sensor_gain = gain;
        const double with_defaults = integrate(paths, options).second;
        CHECK(rejected < 0.6 * with_defaults);
        CHECK(with_defaults < integrate(paths, gain_alone).second);

        // The same as with the values given.
        IntegrationOptions given = options;
        given.sensor_gain = report.options.sensor_gain;
        given.sensor_read_noise = report.options.sensor_read_noise;
        CHECK(integrate(paths, given).second == rejected);

        // A read noise below what is measured stays.
        from_header.sensor_read_noise = 0.5;
        CHECK(integrate(paths, from_header).first.options.sensor_read_noise == 0.5);
    }
    SECTION("a gain of the counts of 12 bits leaves the read noise given and is warned of") {
        const auto report =
            integrate(frames("bits", std::vector<double>(count, 16.0 * gain)), from_header).first;
        CHECK(report.options.sensor_gain == 16.0 * gain);
        CHECK(report.options.sensor_read_noise == 10.0);
        CHECK(warned(report, "times the noise of the sensor model"));
    }
    SECTION("no frame records it") {
        const auto [report, rejected] = integrate(frames("none", {}), from_header);
        CHECK(report.options.sensor_gain == 1.0);
        CHECK(report.options.sensor_read_noise == 10.0);
        CHECK_FALSE(report.options.sensor_gain_from_header);
        CHECK(warned(report, "no frame records its gain (EGAIN)"));
    }
    SECTION("some frames record it, one of them another or none at all") {
        const auto report = integrate(frames("some", {0.25, 0.25, 0.5, 0.0}), from_header).first;
        CHECK(report.options.sensor_gain == gain);
        CHECK(warned(report, "3 of the 16 frames record their gain (EGAIN), from 0.25 to 0.5"));
    }
    SECTION("switched off the header changes nothing") {
        const auto report =
            integrate(frames("off", std::vector<double>(count, gain)), options).first;
        CHECK(report.options.sensor_gain == 1.0);
        CHECK(report.options.sensor_read_noise == 10.0);
    }
    SECTION("another rejection takes no gain, and the report says so") {
        from_header.rejection = IntegrationRejection::sigma_clipping;
        const auto report =
            integrate(frames("other", std::vector<double>(count, gain)), from_header).first;
        CHECK(report.options.sensor_gain == 1.0);
        CHECK_FALSE(report.options.sensor_gain_from_header);
    }
}

TEST_CASE("Averaged sigma clipping measures its noise on whole rows", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_averaged");
    // Four frames of 64 x 6 pixels with photon noise of 1000 photons in 0.1 (a spread of 0.0032
    // at the sky); one sample of pixel (10, 1) in frame 2 is 0.1 high.
    const std::size_t width = 64;
    const std::size_t height = 6;
    const auto stack =
        [&](const std::function<double(std::size_t, std::size_t, std::size_t, double)>& change) {
            std::mt19937 random(31);
            std::vector<Image> images;
            for (std::size_t k = 0; k < 4; ++k) {
                images.push_back(
                    frame_of(width, height, 1, [&](std::size_t, std::size_t x, std::size_t y) {
                        std::poisson_distribution<int> photons(1000.0 +
                                                               10.0 * static_cast<double>(x));
                        const double v = static_cast<double>(photons(random)) / 10000.0;
                        return change(k, x, y, v);
                    }));
            }
            return images;
        };
    const auto pixel = [&](const std::vector<Image>& images, std::size_t at) {
        std::vector<double> x;
        for (const Image& image : images) {
            const auto v = static_cast<double>(image.plane(0)[at]);
            if (std::isfinite(v)) {
                x.push_back(v);
            }
        }
        return x;
    };
    const auto row_factor = [&](const std::vector<Image>& images, std::size_t y) {
        std::vector<std::vector<double>> row;
        for (std::size_t x = 0; x < width; ++x) {
            row.push_back(pixel(images, y * width + x));
        }
        return ref_row_factor(row);
    };
    const IntegrationOptions options = plain_options(IntegrationRejection::averaged_sigma_clipping);

    SECTION("an outlier among four frames goes, which the stack alone would keep") {
        const std::vector<Image> images =
            stack([](std::size_t k, std::size_t x, std::size_t y, double v) {
                return k == 2 && x == 10 && y == 1 ? v + 0.1 : v;
            });
        const auto result =
            starbench::integrate_frames(save_all(directory / "four", images), options);
        const std::size_t at = width + 10;
        CHECK(result.high_rejection_map->plane(0)[at] == 0.25F);
        CHECK(result.report.frames[2].rejected_high[0] >= 1);
        // The pixel is the mean of the other three samples.
        const std::vector<double> x = pixel(images, at);
        CHECK(result.image.plane(0)[at] == static_cast<float>((x[0] + x[1] + x[3]) / 3.0));
        // The factor measured on the pixel's stack alone, as before, widens the limit with the
        // outlier: (x - m) / (s sqrt(m)) stays below sqrt(n - 1) = 1.73, under the limit of 3.
        double sum = 0.0;
        const double m = ref_median(x);
        for (const double v : x) {
            sum += (v - m) * (v - m) / m;
        }
        const double own = std::sqrt(sum / 3.0);
        CHECK((x[2] - m) / (own * std::sqrt(m)) < 1.74);
        CHECK((x[2] - m) / (row_factor(images, 1) * std::sqrt(m)) > 3.0);
        // Few good samples go with it: measured about the medians of four samples, the factor
        // reads some 0.89 of the noise, so that about 0.5 % of the 1536 samples go at limits of
        // 4 and 3 spreads.
        const std::uint64_t rejected =
            result.report.rejected_low[0] + result.report.rejected_high[0];
        CHECK(rejected < 16);
    }
    SECTION("a row of constant samples clips nothing, but an outlier in it") {
        const std::vector<Image> images =
            stack([](std::size_t k, std::size_t x, std::size_t y, double v) {
                if (y == 2) {
                    return 0.2;
                }
                if (y == 3) {
                    return k == 1 && x == 30 ? 0.3 : 0.2;
                }
                return v;
            });
        const auto result =
            starbench::integrate_frames(save_all(directory / "constant", images), options);
        CHECK(row_factor(images, 2) == 0.0);
        CHECK(row_factor(images, 3) > 0.0);
        for (std::size_t x = 0; x < width; ++x) {
            CAPTURE(x);
            CHECK(result.image.plane(0)[2 * width + x] == 0.2F);
            CHECK(result.image.plane(0)[3 * width + x] == 0.2F);
            CHECK(result.low_rejection_map->plane(0)[2 * width + x] == 0.0F);
            CHECK(result.high_rejection_map->plane(0)[2 * width + x] == 0.0F);
            CHECK(result.high_rejection_map->plane(0)[3 * width + x] == (x == 30 ? 0.25F : 0.0F));
        }
    }
    SECTION("pixels with missing samples count with those they have, and a row of too few "
            "clips nothing") {
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        const std::vector<Image> images =
            stack([&](std::size_t k, std::size_t x, std::size_t y, double v) {
                // Row 1: frame 0 missing at every other pixel (three samples left there).
                if (y == 1 && k == 0 && x % 2 == 0) {
                    return nan;
                }
                // Row 4: two frames missing but at five pixels (15 samples beyond one per
                // pixel there, fewer than 16).
                if (y == 4 && k < 2 && x >= 5) {
                    return nan;
                }
                if ((y == 1 || y == 4) && k == 2 && x == 3) {
                    return v + 0.1;
                }
                return v;
            });
        const auto result =
            starbench::integrate_frames(save_all(directory / "missing", images), options);
        CHECK(row_factor(images, 1) > 0.0);
        CHECK(row_factor(images, 4) == 0.0);
        CHECK(result.high_rejection_map->plane(0)[width + 3] == 0.25F);
        for (std::size_t x = 0; x < width; ++x) {
            CAPTURE(x);
            CHECK(result.low_rejection_map->plane(0)[4 * width + x] == 0.0F);
            CHECK(result.high_rejection_map->plane(0)[4 * width + x] == 0.0F);
        }
    }
    SECTION("neither the strips, the threads nor a region change a bit") {
        const Paths paths = save_all(directory / "bits", outlier_stack(9, 37, 29, 3, 17));
        IntegrationOptions run;
        run.rejection = IntegrationRejection::averaged_sigma_clipping;
        run.sigma_low = 3.0;
        run.sigma_high = 2.0;
        ExecutionContext single;
        single.thread_limit = 1;
        const auto reference = starbench::integrate_frames(paths, run, single);
        CHECK(reference.report.rejected_high[0] > 0);
        const std::size_t row_bytes = 9 * 3 * 37 * sizeof(float);
        for (const std::size_t budget : {std::size_t{1}, row_bytes * 5}) {
            for (const unsigned threads : {1U, 3U, 0U}) {
                CAPTURE(budget, threads);
                run.memory_budget = budget;
                ExecutionContext context;
                context.thread_limit = threads;
                const auto result = starbench::integrate_frames(paths, run, context);
                CHECK(starbench::test::identical(result.image, reference.image));
                CHECK(starbench::test::identical(*result.low_rejection_map,
                                                 *reference.low_rejection_map));
                CHECK(starbench::test::identical(*result.high_rejection_map,
                                                 *reference.high_rejection_map));
                CHECK(result.report.rejected_low == reference.report.rejected_low);
                CHECK(result.report.rejected_high == reference.report.rejected_high);
            }
        }
        // A region measures the factor on the whole rows of the frames: its rectangle is the
        // whole run's.
        run.region = starbench::IntegrationRegion{5, 7, 20, 11};
        const auto part = starbench::integrate_frames(paths, run);
        bool same = true;
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < 11; ++y) {
                for (std::size_t x = 0; x < 20; ++x) {
                    const std::size_t i = (y + 7) * 37 + x + 5;
                    const std::size_t j = y * 20 + x;
                    same = same && reference.image.plane(c)[i] == part.image.plane(c)[j] &&
                           reference.high_rejection_map->plane(c)[i] ==
                               part.high_rejection_map->plane(c)[j] &&
                           reference.low_rejection_map->plane(c)[i] ==
                               part.low_rejection_map->plane(c)[j];
                }
            }
        }
        CHECK(same);
    }
}

TEST_CASE("The region of a run is the same region of the whole run", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_region");
    const Paths paths = save_all(directory, outlier_stack(7, 31, 23, 3, 13));
    IntegrationOptions options;
    options.rejection = IntegrationRejection::winsorised_sigma_clipping;
    const auto whole = starbench::integrate_frames(paths, options);
    options.region = starbench::IntegrationRegion{5, 7, 20, 11};
    const auto part = starbench::integrate_frames(paths, options);
    REQUIRE(part.image.width() == 20);
    REQUIRE(part.image.height() == 11);
    bool same = true;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 11; ++y) {
            for (std::size_t x = 0; x < 20; ++x) {
                const std::size_t i = (y + 7) * 31 + x + 5;
                const std::size_t j = y * 20 + x;
                same =
                    same && whole.image.plane(c)[i] == part.image.plane(c)[j] &&
                    whole.low_rejection_map->plane(c)[i] == part.low_rejection_map->plane(c)[j] &&
                    whole.high_rejection_map->plane(c)[i] == part.high_rejection_map->plane(c)[j];
            }
        }
    }
    CHECK(same);
    for (std::size_t k = 0; k < 7; ++k) {
        CHECK(whole.report.frames[k].weight == part.report.frames[k].weight);
    }
    options.region = starbench::IntegrationRegion{25, 0, 10, 5};
    CHECK_THROWS_AS(starbench::integrate_frames(paths, options), starbench::ParameterError);
}

TEST_CASE("Integration gives the same bits for every memory budget and thread count",
          "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_bits");
    const std::size_t width = 37;
    const Paths paths = save_all(directory, outlier_stack(9, width, 29, 3, 17));
    for (const auto method :
         {IntegrationRejection::winsorised_sigma_clipping,
          IntegrationRejection::robust_sigma_clipping, IntegrationRejection::min_max,
          IntegrationRejection::linear_fit_clipping, IntegrationRejection::generalised_esd}) {
        CAPTURE(starbench::identifier(method));
        IntegrationOptions options;
        options.rejection = method;
        options.combination = method == IntegrationRejection::min_max
                                  ? IntegrationCombination::median
                                  : IntegrationCombination::average;
        ExecutionContext single;
        single.thread_limit = 1;
        const auto reference = starbench::integrate_frames(paths, options, single);
        CHECK(reference.report.strip_count == 1);
        const std::size_t row_bytes = 9 * 3 * width * sizeof(float);
        for (const std::size_t budget : {std::size_t{1}, row_bytes * 5, row_bytes * 22}) {
            for (const unsigned threads : {1U, 3U, 0U}) {
                CAPTURE(budget, threads);
                options.memory_budget = budget;
                ExecutionContext context;
                context.thread_limit = threads;
                const auto result = starbench::integrate_frames(paths, options, context);
                CHECK(starbench::test::identical(result.image, reference.image));
                CHECK(starbench::test::identical(*result.low_rejection_map,
                                                 *reference.low_rejection_map));
                CHECK(starbench::test::identical(*result.high_rejection_map,
                                                 *reference.high_rejection_map));
                CHECK(result.report.rejected_low == reference.report.rejected_low);
                CHECK(result.report.rejected_high == reference.report.rejected_high);
                CHECK(result.report.noise == reference.report.noise);
                CHECK(result.report.measured_noise == reference.report.measured_noise);
                CHECK(result.image.metadata().keywords == reference.image.metadata().keywords);
                const std::size_t rows = std::max<std::size_t>(budget / row_bytes, 1);
                CHECK(result.report.rows_per_strip == std::min<std::size_t>(rows, 29));
            }
        }
    }
}

TEST_CASE("The robust variants give combine_frames' samples", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_robust");
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        const Paths paths =
            save_all(directory / std::to_string(channels), outlier_stack(11, 21, 15, channels, 23));
        for (const auto normalisation :
             {starbench::FrameNormalisation::none, starbench::FrameNormalisation::additive,
              starbench::FrameNormalisation::multiplicative,
              starbench::FrameNormalisation::additive_with_scaling}) {
            for (const auto method :
                 {starbench::FrameRejection::none, starbench::FrameRejection::min_max,
                  starbench::FrameRejection::sigma_clipping,
                  starbench::FrameRejection::robust_sigma_clipping,
                  starbench::FrameRejection::winsorised_sigma_clipping}) {
                CAPTURE(channels, starbench::frame_normalisation_identifier(normalisation),
                        starbench::frame_rejection_identifier(method));
                starbench::FrameCombinationOptions old;
                old.rejection = method;
                old.normalisation = normalisation;
                const auto expected = starbench::combine_frames(paths, old);
                IntegrationOptions options = plain_options(IntegrationRejection::none);
                options.scale_estimator = ScaleEstimator::mad; // combine_frames' scale
                options.rejection =
                    method == starbench::FrameRejection::none      ? IntegrationRejection::none
                    : method == starbench::FrameRejection::min_max ? IntegrationRejection::min_max
                    : method == starbench::FrameRejection::sigma_clipping
                        ? IntegrationRejection::sigma_clipping
                    : method == starbench::FrameRejection::robust_sigma_clipping
                        ? IntegrationRejection::robust_sigma_clipping
                        : IntegrationRejection::robust_winsorised_sigma_clipping;
                const auto same = *starbench::integration_normalisation_from(
                    starbench::frame_normalisation_identifier(normalisation));
                options.output_normalisation = same;
                options.rejection_normalisation = same;
                const auto result = starbench::integrate_frames(paths, options);
                CHECK(starbench::test::plane_of(result.image, 0) ==
                      starbench::test::plane_of(expected.image, 0));
                CHECK(starbench::test::plane_of(result.image, channels - 1) ==
                      starbench::test::plane_of(expected.image, channels - 1));
                for (std::size_t k = 0; k < 11; ++k) {
                    std::uint64_t low = 0;
                    std::uint64_t high = 0;
                    for (std::size_t c = 0; c < channels; ++c) {
                        low += result.report.frames[k].rejected_low[c];
                        high += result.report.frames[k].rejected_high[c];
                    }
                    CHECK(low == expected.report.frames[k].rejected_low);
                    CHECK(high == expected.report.frames[k].rejected_high);
                    CHECK(result.report.frames[k].scale == expected.report.frames[k].noise);
                }
            }
        }
    }
}

TEST_CASE("Integration writes its keywords", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_keywords");
    std::vector<Image> images = outlier_stack(6, 64, 64, 1, 29);
    for (Image& image : images) {
        starbench::test::set_keyword(image, "NOISE00", 0.004);
        starbench::test::set_keyword(image, "NCOMBINE", 3.0);
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options;
    options.reference_frame = 2;
    options.rejection = IntegrationRejection::winsorised_sigma_clipping;
    const auto result = starbench::integrate_frames(paths, options);
    const auto* combined = keyword_of(result.image, "NCOMBINE");
    REQUIRE(combined != nullptr);
    CHECK(std::get<std::int64_t>(combined->value) == 6);
    const auto* noise = keyword_of(result.image, "NOISE00");
    REQUIRE(noise != nullptr);
    CHECK(std::get<double>(noise->value) == result.report.noise[0]);
    CHECK(result.report.noise[0] < 0.004);
    CHECK_THAT(noise->comment, ContainsSubstring("from the frames' noise"));
    const auto* measured = keyword_of(result.image, "MNOISE00");
    REQUIRE(measured != nullptr);
    CHECK(std::get<double>(measured->value) == result.report.measured_noise[0]);
    CHECK_THAT(measured->comment, ContainsSubstring("measured"));
    CHECK(std::count_if(result.image.metadata().keywords.begin(),
                        result.image.metadata().keywords.end(),
                        [](const auto& k) { return k.name == "NOISE00"; }) == 1);
    CHECK(has_history(result.image, "integrate_frames: average of 6 frames"));
    CHECK(has_history(result.image, "reference frame frame_2.fits"));
    CHECK(
        has_history(result.image, "rejection winsorised_sigma_clipping (low 4, high 3), cutoff 5"));
    CHECK(has_history(result.image, "noise NOISEnn: propagated"));
    CHECK(has_history(result.image, "weights noise"));
    CHECK(has_history(*result.low_rejection_map, "low rejection map"));
    CHECK(keyword_of(*result.low_rejection_map, "NOISE00") == nullptr);
    CHECK(result.report.reference == 2);
    CHECK(result.report.frames[2].weight[0] == 1.0);
    CHECK(result.report.frames[2].output_scale[0] == 1.0);
}

TEST_CASE("An integration drops the flux calibration of its reference frame", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_flux_scale");
    std::vector<Image> images = outlier_stack(4, 64, 64, 1, 31);
    IntegrationOptions options;
    options.reference_frame = 1;
    const auto notes = [](const starbench::Integration& result) {
        return std::count_if(result.report.warnings.begin(), result.report.warnings.end(),
                             [](const std::string& warning) {
                                 return warning.find("flux calibration") != std::string::npos;
                             });
    };
    CHECK(notes(starbench::integrate_frames(save_all(directory / "without", images), options)) ==
          0);
    starbench::FluxScale scale;
    scale.channels = {
        {.zero_point = 21.5, .zero_point_error = 0.01, .pivot_wavelength = 550.0, .passband = "V"}};
    scale.pixel_scale = 1.2;
    scale.samples_scaled = true;
    starbench::write_flux_scale(images[1].metadata(), scale);
    REQUIRE(starbench::holds_flux_scale(images[1].metadata()));
    const auto result = starbench::integrate_frames(save_all(directory / "with", images), options);
    CHECK_FALSE(starbench::holds_flux_scale(result.image.metadata()));
    REQUIRE(result.low_rejection_map);
    CHECK_FALSE(starbench::holds_flux_scale(result.low_rejection_map->metadata()));
    CHECK(notes(result) == 1);
}

TEST_CASE("The header of an integration holds its total exposure and the time it spans",
          "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_observation");
    std::vector<Image> images = outlier_stack(5, 32, 24, 1, 41);
    const std::vector<std::string> starts{"2026-03-01T21:04:20.5", "2026-03-01T21:00:00",
                                          "2026-03-01T23:59:00", "2026-03-01T21:02:10.25",
                                          "2026-03-01T21:06:30"};
    for (std::size_t k = 0; k < images.size(); ++k) {
        Image& image = images[k];
        starbench::test::set_keyword(image, "EXPTIME", 120.0);
        starbench::test::set_keyword(image, "EXPOSURE", 120.0);
        starbench::test::set_keyword(image, "DARKTIME", k == 1 ? 60.0 : 120.0);
        starbench::test::set_keyword(image, "PSFFLX00", 10.0 + static_cast<double>(k));
        starbench::test::set_keyword(image, "MJD-AVG", 61100.0 + static_cast<double>(k));
        image.metadata().keywords.push_back({"DATE-OBS", starts[k], "start of the exposure"});
        image.metadata().keywords.push_back({"PSFSGTYP", std::string("Moffat4"), ""});
    }
    // The exposure of frame 3 differs; frame 2 ends after midnight.
    starbench::test::set_keyword(images[3], "EXPTIME", 60.0);
    starbench::test::set_keyword(images[3], "EXPOSURE", 60.0);
    starbench::test::set_keyword(images[2], "EXPTIME", 90.0);
    starbench::test::set_keyword(images[2], "EXPOSURE", 90.0);
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.reference_frame = 4;
    const auto count = [](const Image& image, const std::string& name) {
        return std::count_if(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                             [&](const auto& k) { return k.name == name; });
    };
    {
        const auto result = starbench::integrate_frames(paths, options);
        const Image& image = result.image;
        const auto* exposure = keyword_of(image, "EXPTIME");
        REQUIRE(exposure != nullptr);
        CHECK(std::get<double>(exposure->value) == 120.0 * 3 + 60.0 + 90.0);
        CHECK_THAT(exposure->comment, ContainsSubstring("total"));
        CHECK(count(image, "EXPTIME") == 1);
        // The frames differ in exposure: no DIT, and no EXPOSURE of one of them. TEXPTIME says
        // that EXPTIME is a total, so that no reader takes it for the exposure of one frame.
        CHECK(keyword_of(image, "DIT") == nullptr);
        CHECK(keyword_of(image, "EXPOSURE") == nullptr);
        const auto* total = keyword_of(image, "TEXPTIME");
        REQUIRE(total != nullptr);
        CHECK(std::get<double>(total->value) == 120.0 * 3 + 60.0 + 90.0);
        CHECK_FALSE(starbench::detail::acquisition_settings(image.metadata()).exposure);
        // The start of the earliest frame (1), the end of the latest (2: 23:59:00 + 90 s).
        const auto* start = keyword_of(image, "DATE-OBS");
        REQUIRE(start != nullptr);
        CHECK(std::get<std::string>(start->value) == "2026-03-01T21:00:00");
        CHECK(count(image, "DATE-OBS") == 1);
        const auto* end = keyword_of(image, "DATE-END");
        REQUIRE(end != nullptr);
        CHECK(std::get<std::string>(end->value) == "2026-03-02T00:00:30.00");
        // Measurements of one frame are gone.
        CHECK(keyword_of(image, "PSFFLX00") == nullptr);
        CHECK(keyword_of(image, "PSFSGTYP") == nullptr);
        CHECK(keyword_of(image, "MJD-AVG") == nullptr);
        // The frames differ in dark time: the reference's does not hold for the result.
        CHECK(keyword_of(image, "DARKTIME") == nullptr);
    }
    // Frames of one exposure: DIT holds it, and it is the exposure of the master's data.
    for (Image& image : images) {
        starbench::test::set_keyword(image, "EXPTIME", 120.0);
    }
    const Paths same = save_all(directory / "same", images);
    const auto result = starbench::integrate_frames(same, options);
    const auto* exposure = keyword_of(result.image, "EXPTIME");
    REQUIRE(exposure != nullptr);
    CHECK(std::get<double>(exposure->value) == 600.0);
    const auto* each = keyword_of(result.image, "DIT");
    REQUIRE(each != nullptr);
    CHECK(std::get<double>(each->value) == 120.0);
    CHECK(starbench::detail::acquisition_settings(result.image.metadata()).exposure == 120.0);
    {
        // Integrations combined again: the totals add up and the exposure of each frame stays.
        const Paths stacks =
            save_all(directory / "stacks", {result.image, result.image, result.image});
        const auto again =
            starbench::integrate_frames(stacks, plain_options(IntegrationRejection::none));
        const auto* sum = keyword_of(again.image, "EXPTIME");
        REQUIRE(sum != nullptr);
        CHECK(std::get<double>(sum->value) == 1800.0);
        const auto* single = keyword_of(again.image, "DIT");
        REQUIRE(single != nullptr);
        CHECK(std::get<double>(single->value) == 120.0);
        // The stacks end where their last frame ended, not their total exposure after their
        // start.
        const auto* last = keyword_of(again.image, "DATE-END");
        REQUIRE(last != nullptr);
        CHECK(std::get<std::string>(last->value) == "2026-03-02T00:01:00.00");
    }
    const auto* end = keyword_of(result.image, "DATE-END");
    REQUIRE(end != nullptr);
    CHECK(std::get<std::string>(end->value) == "2026-03-02T00:01:00.00");
    {
        // Starts with a "Z" or an offset from universal time, as some programs write them: frame
        // 1 is the earliest (22:30 universal time) and frame 2 the latest (23:20).
        std::vector<Image> zoned = images;
        const auto set_start = [](Image& image, const std::string& text) {
            for (auto& keyword : image.metadata().keywords) {
                if (keyword.name == "DATE-OBS") {
                    keyword.value = text;
                }
            }
        };
        for (Image& image : zoned) {
            set_start(image, "2026-03-01T23:00:00Z");
        }
        set_start(zoned[1], "2026-03-01T23:30:00+01:00");
        set_start(zoned[2], "2026-03-01T22:50:00-0030");
        const auto of_zones =
            starbench::integrate_frames(save_all(directory / "zoned", zoned), options);
        const auto* first = keyword_of(of_zones.image, "DATE-OBS");
        REQUIRE(first != nullptr);
        CHECK(std::get<std::string>(first->value) == "2026-03-01T23:30:00+01:00");
        const auto* last = keyword_of(of_zones.image, "DATE-END");
        REQUIRE(last != nullptr);
        CHECK_THAT(std::get<std::string>(last->value), StartsWith("2026-03-01T23:22:00"));
    }
    // A frame without DATE-OBS: no DATE-END, and the reference's start stays.
    images[0].metadata().keywords.erase(
        std::remove_if(images[0].metadata().keywords.begin(), images[0].metadata().keywords.end(),
                       [](const auto& k) { return k.name == "DATE-OBS"; }),
        images[0].metadata().keywords.end());
    const Paths undated = save_all(directory / "undated", images);
    const auto partly = starbench::integrate_frames(undated, options);
    CHECK(keyword_of(partly.image, "DATE-END") == nullptr);
    const auto* kept = keyword_of(partly.image, "DATE-OBS");
    REQUIRE(kept != nullptr);
    CHECK(std::get<std::string>(kept->value) == starts[4]);
}

TEST_CASE("Integration reports wrong lists and options, and can be cancelled", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_errors");
    const Paths paths = save_all(directory, outlier_stack(4, 8, 8, 1, 37));
    CHECK_THROWS_AS(starbench::integrate_frames(Paths{}), starbench::ProcessError);
    const Paths other = save_all(directory / "other", outlier_stack(1, 9, 8, 1, 37));
    Paths mixed = paths;
    mixed.push_back(other.front());
    CHECK_THROWS_WITH(starbench::integrate_frames(mixed), ContainsSubstring("differ in size"));
    const auto bad = [&](auto change) {
        IntegrationOptions options;
        change(options);
        CHECK_THROWS_AS(starbench::integrate_frames(paths, options), starbench::ParameterError);
    };
    bad([](IntegrationOptions& o) { o.sigma_low = 0.0; });
    bad([](IntegrationOptions& o) { o.minimum_weight = 1.0; });
    bad([](IntegrationOptions& o) { o.percentile_high = -0.1; });
    bad([](IntegrationOptions& o) { o.sensor_gain = 0.0; });
    bad([](IntegrationOptions& o) { o.reference_frame = 4; });
    bad([](IntegrationOptions& o) { o.weighting = IntegrationWeighting::keyword; });
    bad([](IntegrationOptions& o) {
        o.range_high = true;
        o.range_high_limit = -1.0;
    });
    bad([](IntegrationOptions& o) { o.region = starbench::IntegrationRegion{0, 0, 0, 4}; });
    // Frames without spread cannot be scaled.
    const Paths flat =
        save_all(directory / "flat", {frame_of(4, 4, 1, [](auto, auto, auto) { return 0.5; }),
                                      frame_of(4, 4, 1, [](auto, auto, auto) { return 0.6; })});
    CHECK_THROWS_WITH(starbench::integrate_frames(flat), ContainsSubstring("spread"));
    // Also frames of several background cells, whose interpolated background must be the
    // constant exactly: no spread comes from rounding.
    const Paths wide = save_all(directory / "wide",
                                {frame_of(200, 200, 1, [](auto, auto, auto) { return 0.1F; }),
                                 frame_of(200, 200, 1, [](auto, auto, auto) { return 0.3F; })});
    CHECK_THROWS_WITH(starbench::integrate_frames(wide), ContainsSubstring("spread"));

    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::integrate_frames(paths, {}, context), starbench::ProcessCancelled);
    cancel = false;
    int calls = 0;
    context.progress = [&](double fraction) {
        if (++calls == 3) {
            cancel = true;
        }
        static_cast<void>(fraction);
    };
    CHECK_THROWS_AS(starbench::integrate_frames(paths, {}, context), starbench::ProcessCancelled);
}

TEST_CASE("The noise reduction of a stack against its reference frame", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_reduction");
    std::mt19937 random(41);
    std::normal_distribution<double> noise(0.0, 0.01);
    std::vector<Image> images;
    for (std::size_t k = 0; k < 16; ++k) {
        const double scale = 1.0 + 0.05 * static_cast<double>(k % 4);
        images.push_back(frame_of(160, 140, 1, [&](std::size_t, std::size_t x, std::size_t y) {
            return scale * (0.2 + 0.001 * static_cast<double>(x + y) + noise(random));
        }));
    }
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.output_normalisation = IntegrationNormalisation::additive_with_scaling;
    const auto result = starbench::integrate_frames(save_all(directory, images), options);
    CHECK(result.report.frames[0].noise_source == starbench::NoiseSource::measured);
    // The noise of the result is propagated from that of every frame.
    CHECK(result.report.frames[1].noise_source == starbench::NoiseSource::measured);
    CHECK_THAT(result.report.frames[0].noise[0], WithinRel(0.01, 0.03));
    CHECK_THAT(result.report.noise[0], WithinRel(0.01 / 4.0, 0.06));
    CHECK_THAT(result.report.noise_reduction[0], WithinRel(4.0, 0.08));
}

TEST_CASE("The noise reduction counts every frame alike where the weights are not used",
          "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_reduction_unweighted");
    // Frames of full and of half the light, those of half the light noisier against it.
    std::mt19937 random(43);
    std::normal_distribution<double> noise(0.0, 0.01);
    std::vector<Image> images;
    for (std::size_t k = 0; k < 8; ++k) {
        const double light = k % 2 == 0 ? 1.0 : 0.5;
        images.push_back(frame_of(160, 140, 1, [&](std::size_t, std::size_t x, std::size_t y) {
            const double star = (x % 8 < 2 && y % 8 < 2) ? 0.3 : 0.0;
            return 0.2 + light * star + (k % 2 == 0 ? 1.0 : 1.5) * noise(random);
        }));
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.output_normalisation = IntegrationNormalisation::additive;
    const auto reduction = [&](IntegrationCombination combination, IntegrationWeighting weighting) {
        options.combination = combination;
        options.weighting = weighting;
        return starbench::integrate_frames(paths, options).report.noise_reduction[0];
    };
    for (const auto combination : {IntegrationCombination::median, IntegrationCombination::minimum,
                                   IntegrationCombination::maximum}) {
        INFO(starbench::identifier(combination));
        CHECK(reduction(combination, IntegrationWeighting::noise) ==
              reduction(combination, IntegrationWeighting::none));
    }
    // The average uses its weights.
    CHECK(reduction(IntegrationCombination::average, IntegrationWeighting::noise) !=
          reduction(IntegrationCombination::average, IntegrationWeighting::none));
}

TEST_CASE("The memory of a run", "[integration]") {
    IntegrationOptions options;
    // A 60-megapixel monochrome result and its two maps, and the working memory of one thread.
    const std::size_t memory = starbench::integration_memory(9576, 6388, 1, options, 1);
    CHECK(memory > std::size_t{3} * 9576 * 6388 * 4);
    CHECK(memory < std::size_t{3} * 9576 * 6388 * 4 + (std::size_t{100} << 20U));
    options.rejection_maps = false;
    CHECK(starbench::integration_memory(9576, 6388, 1, options, 1) <
          std::size_t{9576} * 6388 * 4 + (std::size_t{100} << 20U));
}

// --- The noise of the result
// ----------------------------------------------------------------------

namespace {

// Frames of a known sky (a gradient) plus white Gaussian noise of sigma_k, each with NOISE00 =
// sigma_k unless without_keywords. With shifted, the noise is resampled bilinearly by a sub-pixel
// shift of each frame, as registration resamples: correlated from pixel to pixel and lower per
// pixel, while the keyword keeps the noise before resampling, as calibration writes it.
struct NoisyStack {
    std::vector<Image> images;
    std::vector<double> sigmas;
};

double sky(std::size_t x, std::size_t y) { return 0.2 + 0.002 * static_cast<double>(x + y); }

NoisyStack noisy_stack(std::size_t frames, std::size_t size, bool shifted, bool without_keywords,
                       unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<double> normal(0.0, 1.0);
    std::uniform_real_distribution<double> shift(0.25, 0.75);
    NoisyStack stack;
    for (std::size_t k = 0; k < frames; ++k) {
        const double sigma = 0.008 + 0.0005 * static_cast<double>(k % 5);
        std::vector<double> field((size + 1) * (size + 1));
        for (double& v : field) {
            v = sigma * normal(random);
        }
        const double dx = shifted ? shift(random) : 0.0;
        const double dy = shifted ? shift(random) : 0.0;
        Image image = frame_of(size, size, 1, [&](std::size_t, std::size_t x, std::size_t y) {
            const auto at = [&](std::size_t u, std::size_t v) { return field[v * (size + 1) + u]; };
            const double noise = (1.0 - dx) * (1.0 - dy) * at(x, y) +
                                 dx * (1.0 - dy) * at(x + 1, y) + (1.0 - dx) * dy * at(x, y + 1) +
                                 dx * dy * at(x + 1, y + 1);
            return sky(x, y) + noise;
        });
        if (!without_keywords) {
            starbench::test::set_keyword(image, "NOISE00", sigma);
        }
        stack.images.push_back(std::move(image));
        stack.sigmas.push_back(sigma);
    }
    return stack;
}

// The noise of the inverse-variance weighted mean: 1 / sqrt(sum 1 / sigma_k^2).
double optimal_noise(const std::vector<double>& sigmas) {
    double sum = 0.0;
    for (const double sigma : sigmas) {
        sum += 1.0 / (sigma * sigma);
    }
    return 1.0 / std::sqrt(sum);
}

// The rms of the result about the known sky.
double true_noise(const Image& image) {
    double sum = 0.0;
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double d = static_cast<double>(image.at(x, y)) - sky(x, y);
            sum += d * d;
        }
    }
    return std::sqrt(sum / static_cast<double>(image.width() * image.height()));
}

} // namespace

TEST_CASE("The noise of the result is propagated from the frames' noise", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_noise_propagation");
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.weighting = IntegrationWeighting::noise;

    SECTION("frames as they were taken") {
        const NoisyStack stack = noisy_stack(12, 96, false, false, 3);
        const Paths paths = save_all(directory, stack.images);
        const auto result = starbench::integrate_frames(paths, options);
        const double expected = optimal_noise(stack.sigmas);
        // The propagation of the keywords through the weights is exact.
        CHECK_THAT(result.report.noise[0], WithinRel(expected, 1e-9));
        // It is the noise of the result about the known sky, within 4 % for 9216 pixels.
        CHECK_THAT(true_noise(result.image), WithinRel(expected, 0.04));
        // On uncorrelated noise the measurement agrees, within 10 %.
        CHECK_THAT(result.report.measured_noise[0], WithinRel(expected, 0.1));

        // The median: the noise of the mean of equal weights times sqrt(pi / 2).
        options.combination = IntegrationCombination::median;
        const auto median = starbench::integrate_frames(paths, options);
        double variance = 0.0;
        for (const double sigma : stack.sigmas) {
            variance += sigma * sigma;
        }
        const double median_noise = std::sqrt(variance) / 12.0 * std::sqrt(std::acos(-1.0) / 2.0);
        CHECK_THAT(median.report.noise[0], WithinRel(median_noise, 1e-9));
        // The large-sample efficiency of the median holds for 12 frames within 8 %.
        CHECK_THAT(true_noise(median.image), WithinRel(median_noise, 0.08));

        // The minimum has no such propagation: its noise is the measured one.
        options.combination = IntegrationCombination::minimum;
        const auto minimum = starbench::integrate_frames(paths, options);
        CHECK(minimum.report.noise == minimum.report.measured_noise);
    }
    SECTION("samples left out count less") {
        // A third of the pixels of frame 0 are left out by the range rejection: its share of the
        // combination is two thirds, which the propagation follows.
        NoisyStack stack = noisy_stack(8, 60, false, false, 5);
        for (std::size_t y = 0; y < 20; ++y) {
            for (std::size_t x = 0; x < 60; ++x) {
                stack.images[0].at(x, y) = 0.0F;
            }
        }
        options.range_low = true;
        options.range_low_limit = 0.0;
        const auto result = starbench::integrate_frames(save_all(directory, stack.images), options);
        const double reference = stack.sigmas[0];
        double variance = 0.0;
        double weights = 0.0;
        for (std::size_t k = 0; k < 8; ++k) {
            const double weight = reference * reference / (stack.sigmas[k] * stack.sigmas[k]);
            const double share = k == 0 ? 2.0 / 3.0 : 1.0;
            variance += weight * weight * stack.sigmas[k] * stack.sigmas[k] * share;
            weights += weight * share;
        }
        CHECK_THAT(result.report.noise[0], WithinRel(std::sqrt(variance) / weights, 1e-9));
    }
    SECTION("samples without data count less") {
        // A third of the pixels of frame 0 hold no data, as beside a registered frame's edge.
        NoisyStack stack = noisy_stack(8, 60, false, false, 5);
        for (std::size_t y = 0; y < 20; ++y) {
            for (std::size_t x = 0; x < 60; ++x) {
                stack.images[0].at(x, y) = std::numeric_limits<float>::quiet_NaN();
            }
        }
        const auto result = starbench::integrate_frames(save_all(directory, stack.images), options);
        CHECK(result.report.frames[0].non_finite[0] == 1200);
        CHECK(result.report.frames[1].non_finite[0] == 0);
        const double reference = stack.sigmas[0];
        double variance = 0.0;
        double weights = 0.0;
        for (std::size_t k = 0; k < 8; ++k) {
            const double weight = reference * reference / (stack.sigmas[k] * stack.sigmas[k]);
            const double share = k == 0 ? 2.0 / 3.0 : 1.0;
            variance += weight * weight * stack.sigmas[k] * stack.sigmas[k] * share;
            weights += weight * share;
        }
        CHECK_THAT(result.report.noise[0], WithinRel(std::sqrt(variance) / weights, 1e-9));
    }
    SECTION("registered frames, resampled by sub-pixel shifts") {
        const NoisyStack stack = noisy_stack(12, 96, true, false, 7);
        const auto result = starbench::integrate_frames(save_all(directory, stack.images), options);
        const double expected = optimal_noise(stack.sigmas);
        // The keywords hold the noise before resampling: the propagated value does not depend on
        // the shifts.
        CHECK_THAT(result.report.noise[0], WithinRel(expected, 1e-9));
        // The resampling smooths the noise; measured on the correlated result it reads low.
        CHECK(result.report.measured_noise[0] < 0.85 * expected);
        CHECK(true_noise(result.image) < expected);

        // Without keywords, the frames are measured after resampling and read low as well.
        const NoisyStack bare = noisy_stack(12, 96, true, true, 7);
        const auto measured =
            starbench::integrate_frames(save_all(directory / "bare", bare.images), options);
        CHECK(measured.report.noise[0] < 0.85 * expected);
    }
}

TEST_CASE("Frames without noise keywords give one caution", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_noise_caution");
    const Paths bare = save_all(directory / "bare", noisy_stack(5, 32, true, true, 9).images);
    const Paths kept = save_all(directory / "kept", noisy_stack(5, 32, true, false, 9).images);
    const auto cautions_of = [](const Paths& paths, const IntegrationOptions& options) {
        std::vector<std::string> cautions;
        ExecutionContext context;
        context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
        static_cast<void>(starbench::integrate_frames(paths, options, context));
        return cautions;
    };
    IntegrationOptions options;
    // Noise weights and the noise of the result: one caution for the run.
    const auto both = cautions_of(bare, options);
    REQUIRE(both.size() == 1);
    CHECK_THAT(both[0], ContainsSubstring("5 of the 5 frames have no noise in their headers"));
    CHECK_THAT(both[0], ContainsSubstring("the noise weights and the noise of the result are"));
    // Frames with their keywords: none.
    CHECK(cautions_of(kept, options).empty());
    // Only the noise of the result needs it.
    options.weighting = IntegrationWeighting::none;
    const auto result_only = cautions_of(bare, options);
    REQUIRE(result_only.size() == 1);
    CHECK_THAT(result_only[0], ContainsSubstring("the noise of the result is less exact"));
    // Nothing uses the noise: none.
    options.evaluate_noise = false;
    CHECK(cautions_of(bare, options).empty());
    options.evaluate_noise = true;
    options.combination = IntegrationCombination::maximum;
    CHECK(cautions_of(bare, options).empty());
}

TEST_CASE("Weights that overshoot count with the median weight, or their frames are left out",
          "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_overshoot");
    // Keyword weights: the upper quartile of 1, 1.2, 0.9, 1.1, 40 and 1.05 is 1.175, so 40 lies
    // above 10 times it; 1.2 does not. The frames' levels tell which ones the result took.
    const std::vector<double> weights{1.0, 1.2, 0.9, 1.1, 40.0, 1.05};
    std::vector<Image> images;
    for (std::size_t k = 0; k < weights.size(); ++k) {
        const double level = k == 4 ? 0.9 : 0.5;
        images.push_back(
            frame_of(16, 16, 1, [&](std::size_t, std::size_t, std::size_t) { return level; }));
        starbench::test::set_keyword(images.back(), "MYWEIGHT", weights[k]);
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.weighting = IntegrationWeighting::keyword;
    options.weight_keyword = "MYWEIGHT";
    options.evaluate_noise = false;

    SECTION("kept by default: the weight counts as it is") {
        const auto result = starbench::integrate_frames(paths, options);
        CHECK(result.report.frames[4].weight[0] == 40.0);
        CHECK_FALSE(result.report.frames[4].weight_overshoot);
        CHECK(result.report.included == 6);
    }
    SECTION("the median weight") {
        options.weight_overshoot = starbench::WeightOvershoot::median;
        const auto result = starbench::integrate_frames(paths, options);
        // The median of the six weights: (1.05 + 1.1) / 2.
        CHECK_THAT(result.report.frames[4].weight[0], WithinRel(1.075, 1e-12));
        CHECK(result.report.frames[4].weight_overshoot);
        CHECK(result.report.frames[4].included);
        CHECK(result.report.frames[1].weight[0] == 1.2);
        CHECK_FALSE(result.report.frames[1].weight_overshoot);
        const double total = 1.0 + 1.2 + 0.9 + 1.1 + 1.075 + 1.05;
        CHECK_THAT(static_cast<double>(result.image.plane(0)[0]),
                   WithinRel((0.5 * (total - 1.075) + 0.9 * 1.075) / total, 1e-6));
        CHECK(std::any_of(result.report.warnings.begin(), result.report.warnings.end(),
                          [](const std::string& warning) {
                              return warning.find("frame_4.fits: its weight is more than 10 times "
                                                  "the upper quartile") != std::string::npos &&
                                     warning.find("median weight") != std::string::npos;
                          }));
        CHECK(has_history(result.image, "weights above 10 times the upper quartile made the "
                                        "median"));
    }
    SECTION("left out, also as the reference asked for") {
        options.weight_overshoot = starbench::WeightOvershoot::leave_out;
        options.reference_frame = 4;
        const auto result = starbench::integrate_frames(paths, options);
        CHECK_FALSE(result.report.frames[4].included);
        CHECK(result.report.frames[4].weight_overshoot);
        CHECK(result.report.included == 5);
        CHECK(result.report.reference == 1);
        CHECK(result.image.plane(0)[0] == 0.5F);
        CHECK(std::any_of(result.report.warnings.begin(), result.report.warnings.end(),
                          [](const std::string& warning) {
                              return warning.find("has a weight that overshoots and is left "
                                                  "out") != std::string::npos;
                          }));
        // Nothing says its weight were too low.
        CHECK(std::none_of(result.report.warnings.begin(), result.report.warnings.end(),
                           [](const std::string& warning) {
                               return warning.find("below the minimum weight") != std::string::npos;
                           }));
        CHECK(has_history(result.image, "1 frames left out for weights far above the others'"));
        CHECK_FALSE(has_history(result.image, "frames left out by the minimum weight"));
    }
    SECTION("a higher limit, and too few frames") {
        options.weight_overshoot = starbench::WeightOvershoot::leave_out;
        options.weight_overshoot_limit = 50.0;
        CHECK(starbench::integrate_frames(paths, options).report.included == 6);
        options.weight_overshoot_limit = 10.0;
        const Paths three(paths.begin() + 2, paths.begin() + 5);
        CHECK(starbench::integrate_frames(three, options).report.included == 3);
        options.weight_overshoot_limit = 1.5;
        CHECK_THROWS_WITH(starbench::integrate_frames(paths, options),
                          ContainsSubstring("weight_overshoot_limit"));
    }
    SECTION("the identifiers") {
        for (const auto value :
             {starbench::WeightOvershoot::none, starbench::WeightOvershoot::median,
              starbench::WeightOvershoot::leave_out}) {
            CHECK(starbench::weight_overshoot_from(starbench::identifier(value)) == value);
        }
        CHECK(starbench::weight_overshoot_identifiers().size() == 3);
        CHECK_FALSE(starbench::weight_overshoot_from("cap"));
    }
}

namespace {

/// Colour frames of a flat level with a little noise, each with a PSF signal in its header whose
/// signal weight is proportional to the weights given per channel (0 for none), and its noise.
Paths psf_weighted_frames(const std::filesystem::path& directory,
                          const std::vector<std::array<double, 3>>& weights) {
    std::vector<Image> images;
    std::mt19937 generator(17);
    std::normal_distribution<double> noise(0.0, 0.001);
    for (const std::array<double, 3>& weight : weights) {
        images.push_back(frame_of(16, 16, 3, [&](std::size_t, std::size_t, std::size_t c) {
            return 0.2 + 0.1 * static_cast<double>(c) + noise(generator);
        }));
        Image& image = images.back();
        for (std::size_t c = 0; c < 3; ++c) {
            const std::string nn = "0" + std::to_string(c);
            starbench::test::set_keyword(image, "NOISE" + nn, 0.001);
            starbench::test::set_keyword(image, "PSFFLX" + nn, weight[c]);
            starbench::test::set_keyword(image, "PSFMFL" + nn, 1.0);
            starbench::test::set_keyword(image, "PSFMST" + nn, 1.0);
            starbench::test::set_keyword(image, "PSFSGN" + nn, 40.0);
        }
        image.metadata().keywords.push_back(
            {"PSFSGTYP", std::string(starbench::psf_signal_profile), ""});
    }
    return save_all(directory, images);
}

} // namespace

TEST_CASE("A frame that dominates is named with a weight formula too", "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_dominant_formula");
    std::vector<Image> images = outlier_stack(6, 64, 64, 1, 37);
    for (std::size_t k = 0; k < images.size(); ++k) {
        starbench::test::set_keyword(images[k], "NOISE00", 0.004);
        starbench::test::set_keyword(images[k], "PSFFLX00", k == 4 ? 16.0 : 1.0);
        starbench::test::set_keyword(images[k], "PSFMFL00", 1.0);
        starbench::test::set_keyword(images[k], "PSFMST00", 1.0);
        starbench::test::set_keyword(images[k], "PSFSGN00", 40.0);
        images[k].metadata().keywords.push_back(
            {"PSFSGTYP", std::string(starbench::psf_signal_profile), ""});
        starbench::test::set_keyword(images[k], "MYWEIGHT", k == 4 ? 16.0 : 1.0);
        starbench::test::set_keyword(images[k], "EXPTIME", k == 4 ? 960.0 : 60.0);
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.weight_formula = "psf_signal";
    options.weight_keyword = "MYWEIGHT";
    const auto named = [&](IntegrationWeighting weighting) {
        options.weighting = weighting;
        const auto result = starbench::integrate_frames(paths, options);
        CHECK_THAT(result.report.frames[4].weight[0], WithinRel(16.0, 1e-9));
        std::vector<std::string> warnings;
        for (const std::string& warning : result.report.warnings) {
            if (warning.find("times the median weight") != std::string::npos) {
                warnings.push_back(warning);
            }
        }
        return warnings;
    };
    const auto measured = named(IntegrationWeighting::psf_signal);
    REQUIRE(measured.size() == 1);
    CHECK_THAT(measured[0], ContainsSubstring("frame_4.fits"));
    CHECK(named(IntegrationWeighting::formula) == measured);
    // Weights given as numbers are the user's own.
    CHECK(named(IntegrationWeighting::keyword).empty());
    CHECK(named(IntegrationWeighting::exposure_time).empty());
}

TEST_CASE("A reference that takes the place of one left out weighs above zero in every channel, "
          "or the integration says none does",
          "[integration]") {
    const auto directory = starbench::test::fresh_directory("integration_reference_channels");
    IntegrationOptions options = plain_options(IntegrationRejection::none);
    options.weighting = IntegrationWeighting::psf_signal;
    options.weight_overshoot = starbench::WeightOvershoot::leave_out;
    options.weight_overshoot_limit = 10.0;
    options.minimum_weight = 0.0;
    options.evaluate_noise = false;
    options.reference_frame = 0;
    // The first overshoots in red and is left out; the second weighs most of those left, but
    // nothing in blue: a frame that weighs in every channel replaces the reference.
    const Paths paths = psf_weighted_frames(
        directory / "some",
        {{1000.0, 1.0, 1.0}, {1.0, 1.0, 0.0}, {0.1, 0.1, 1.0}, {0.1, 0.1, 1.0}, {0.1, 0.1, 1.0}});
    const auto result = starbench::integrate_frames(paths, options);
    CHECK_FALSE(result.report.frames[0].included);
    CHECK(result.report.reference >= 2);
    for (const auto& frame : result.report.frames) {
        for (const double weight : frame.weight) {
            CHECK(std::isfinite(weight));
        }
    }
    for (std::size_t c = 0; c < 3; ++c) {
        for (const float sample : result.image.plane(c)) {
            CHECK(std::isfinite(sample));
        }
    }
    // None of those left weighs in every channel: the integration says so.
    const Paths none = psf_weighted_frames(
        directory / "none",
        {{1000.0, 1.0, 1.0}, {1.0, 1.0, 0.0}, {0.1, 0.0, 1.0}, {0.1, 0.0, 1.0}, {0.1, 0.0, 1.0}});
    CHECK_THROWS_WITH(starbench::integrate_frames(none, options),
                      ContainsSubstring("weighs above zero in every channel"));
}
