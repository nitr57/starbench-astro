// SPDX-License-Identifier: GPL-3.0-or-later

// Calibration of frames with master bias, dark, flat and flat-dark frames.
//
// The model of a raw frame and its correction are those of S. B. Howell, "Handbook of CCD
// Astronomy", 2nd edition, Cambridge University Press 2006, chapter 4, and of R. Berry and
// J. Burnell, "The Handbook of Astronomical Image Processing", 2nd edition, Willmann-Bell 2005: a
// raw frame is the bias, plus the dark current, which grows in proportion to the exposure time,
// plus the light, which the flat field (vignetting, dust, the sensitivity of each pixel) has
// multiplied. So the light is recovered as
//
//     (raw - bias - k x dark current) / (flat / mean of the flat),
//
// with k the ratio of the light's dark time to the dark's when the dark is scaled, k fitted to each
// light when the dark is optimised, and 1 when the dark was taken with the light's exposure. The
// flat must itself be free of bias and dark signal (a flat-dark given with it is subtracted
// first); dividing by it scaled to a mean of 1 keeps the light's level. Pedestals of the inputs
// are taken off first and an output pedestal is added to the result, both in 16-bit data numbers.
//
// For dark optimisation and the master frames see the Siril documentation, "Calibration",
// https://siril.readthedocs.io/en/latest/preprocessing/calibration.html. The overscan correction,
// an image rectangle and one to four regions whose source median is taken off their target, is as
// E. L. Radice, ImageCalibration, PixInsight reference documentation, describes it (Pleiades
// Astrophoto, 2023-02-21, https://pixinsight.com/doc/tools/ImageCalibration/ImageCalibration.html,
// read 2026-12-11 in the copy of 2024-07-25 at https://web.archive.org).
// In Starbench a zero window selects the whole frame. A normalised flat below minimum_flat
// is unusable, so its sample becomes NaN.
// The factor k is Starbench's choice (DarkScaling::optimise): a plain slope of the
// light on the dark current over the selected pixels lets every star, nebula and gradient under
// them enter with its full signal, so that it moves from frame to frame with the field. k is
// measured instead on the small-scale part of both, each pixel less the median of its
// neighbours of weak dark current (of the same colour under a CFA): what is smooth or extended
// drops out, as the dark current of a warm or hot pixel does not. Pixels whose neighbours spread
// widely (stars) are left out, and the slope, with an intercept, starts from a weighted median
// of the slopes to each pixel, which the strongest dark current decides and a minority of
// outliers does not move, and is refitted by least squares without the residuals beyond 3
// robust standard deviations until none changes, which leaves out a star core on a hot pixel.
// The comparison is made on the light less the bias, before the flat divides it, where the dark
// is subtracted: the dark current is not vignetted, and the vignetting of the sky is smooth and
// drops out with it.
//
// The cosmetic correction within the run (CalibrationOptions::cosmetic_correction) is that of
// cosmetic_correction.h with its defaults, at the place the free programs that offer it within a
// calibration give it: after the bias, the dark and the flat and before debayering, as in Siril
// (Team free-astro, GPL-3.0-or-later, src/core/preprocess.c of
// https://gitlab.com/free-astro/siril, and
// https://siril.readthedocs.io/en/latest/preprocessing/calibration.html, both read
// 2026-12-11) and in the calibration of Seti Astro Suite Pro (F. Marek, GPL-3.0,
// src/setiastro/saspro/stacking_suite.py of https://github.com/setiastro/setiastrosuitepro, read
// 2026-12-11), which adds its pedestal before it. Here it follows a fixed output pedestal, which
// moves neither the medians nor the noise it compares, and precedes the automatic pedestal, the
// noise and the limit to 0 to 1, so that these see the repaired frame: a calibration with it
// equals a calibration followed by the batch whenever no sample lies outside 0 to 1 and the
// pedestal is fixed.

#include "frames/master_overscan.h"
#include "io/format.h"
#include <starbench/calibration.h>
#include <starbench/data_numbers.h>

#include <starbench/history.h>
#include <starbench/psf_signal.h>

#include "frames/acquisition.h"
#include "frames/calibration_hook.h"
#include "frames/calibration_vector.h"
#include "frames/frame_memory.h"
#include "frames/frame_set.h"
#include "frames/hot_pixel_strength.h"
#include "frames/master_row_order.h"
#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "process/first_failure.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <mutex>
#include <span>
#include <sstream>
#include <system_error>
#include <utility>
#include <variant>

namespace starbench {

namespace {

template <typename Value> struct Named {
    Value value;
    std::string_view identifier;
};

constexpr std::array<Named<FlatNormalisation>, 4> flat_normalisations{{
    {FlatNormalisation::automatic, "automatic"},
    {FlatNormalisation::per_channel, "per_channel"},
    {FlatNormalisation::per_cfa_site, "per_cfa_site"},
    {FlatNormalisation::per_cfa_colour, "per_cfa_colour"},
}};

constexpr std::array<Named<InputPedestal>, 3> input_pedestals{{
    {InputPedestal::none, "none"},
    {InputPedestal::keyword, "keyword"},
    {InputPedestal::literal, "literal"},
}};

constexpr std::array<Named<OutputPedestal>, 2> output_pedestals{{
    {OutputPedestal::literal, "literal"},
    {OutputPedestal::automatic, "automatic"},
}};

constexpr std::array<Named<DarkScaling>, 4> dark_scalings{{
    {DarkScaling::none, "none"},
    {DarkScaling::exposure_time, "exposure_time"},
    {DarkScaling::optimise, "optimise"},
    {DarkScaling::automatic, "automatic"},
}};

constexpr std::array<Named<ExistingResults>, 3> existing_results{{
    {ExistingResults::fail, "fail"},
    {ExistingResults::replace, "replace"},
    {ExistingResults::skip, "skip"},
}};

constexpr std::array<Named<DarkBiasEvidence>, 3> dark_bias_evidences{{
    {DarkBiasEvidence::given, "given"},
    {DarkBiasEvidence::header, "header"},
    {DarkBiasEvidence::medians, "medians"},
}};

// The fewest samples of the dark current that DarkScaling::optimise measures; with fewer above
// the threshold that have fewest_optimisation_neighbours neighbours of weak dark current it
// measures every sample of the window.
constexpr std::size_t fewest_optimisation_samples = 16;
constexpr std::size_t fewest_optimisation_neighbours = 3;
// DarkScaling::optimise: samples whose neighbours in the light spread more widely than this many
// times as at the typical sample are taken as in a star; residuals beyond this many robust
// standard deviations of the line are rejected; a factor whose standard error exceeds both this
// share of it and the least error below is too uncertain to use (the least error keeps a factor
// near 0 that is well measured).
constexpr double optimisation_star_range = 3.0;
constexpr double optimisation_rejection = 3.0;
// The largest share of the weights one sample has in the start of the fit (cap_weights), and the
// fewest samples whose dark current differs from their median (the samples that give a slope to
// the start) that a fit with the neighbours needs: with fewer no cap can keep every one of them
// at or below that share, and the factor is too uncertain.
constexpr double largest_slope_share = 0.05;
constexpr std::size_t fewest_varying_samples = 20;
static_assert(static_cast<double>(fewest_varying_samples) * largest_slope_share >= 1.0);
// A sample whose leaving out leaves the others less than this share of the sum of squared
// deviations of the dark current decides the fit alone (its leverage is 1 within rounding): the
// error of the slope is then not determined, and the factor is too uncertain.
constexpr double least_remaining_spread = 1e-9;
constexpr double largest_relative_dark_scale_error = 0.05;
constexpr double least_dark_scale_error_limit = 0.025;
// DarkScaling::automatic: a factor measured for a dark that fits differs clearly from 1 beyond
// this many standard errors and this distance (dark_scale_differs_clearly).
constexpr double clear_dark_scale_errors = 3.0;
constexpr double clear_dark_scale_distance = 0.1;

// The scale of another bit depth: the steps between 10, 12, 14 and 16 bits, how far the strength of
// the hot pixels may lie from a step (as a share of it: the dark current changes by about 12 % with
// temperature_tolerance), and the largest standard error of the strength, as a share of it.
constexpr std::array<double, 3> bit_depth_steps{4.0, 16.0, 64.0};
constexpr double bit_depth_tolerance = 0.15;
constexpr double largest_strength_error = 0.05;
// The median of the dark on the scale of the light, at most, as a share of the light's.
constexpr double largest_dark_level = 1.1;
// The lights looked at until one tells the scale of the dark.
constexpr std::size_t most_scale_lights = 5;
// A bias lies no higher than this share of a dark that contains it.
constexpr double bias_above_dark = 1.05;

// The 8 neighbours of a pixel, as steps in x and y, in the order of their bits.
constexpr std::array<std::array<std::ptrdiff_t, 2>, 8> ring_offsets{
    {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}}};

// The median of values (not empty), whose order it changes: the mean of the two middle ones for
// an even number.
double middle_value(std::span<double> values) {
    const std::size_t middle = values.size() / 2;
    const auto at = values.begin() + static_cast<std::ptrdiff_t>(middle);
    std::nth_element(values.begin(), at, values.end());
    const double upper = *at;
    if (values.size() % 2 == 1) {
        return upper;
    }
    return 0.5 * (*std::max_element(values.begin(), at) + upper);
}

// A least-squares line of values against the dark current, with an intercept: its slope, the
// standard error of the slope (NaN for fewer than 3 points, and where one point decides the line
// alone: single), the sum of squared deviations of the dark current and the number of points.
// The standard error is the larger of the classic one
// and the one that allows for each point's leverage (each point's residual widened by 1 / (1 -
// its leverage), the error a slope has when it is left out: J. G. MacKinnon and H. White, "Some
// heteroskedasticity-consistent covariance matrix estimators with improved finite sample
// properties", Journal of Econometrics 29, 1985, 305, their HC3), so that a slope that a few
// points of strong dark current decide has the error of the rest.
struct LineFit {
    double slope = 0.0;
    double intercept = 0.0;
    double error = std::numeric_limits<double>::quiet_NaN();
    double squares = 0.0;
    std::size_t count = 0;
    // Whether one point decides the line alone: leaving it out leaves the others less than
    // least_remaining_spread of the sum of squared deviations of the dark current.
    bool single = false;
};

LineFit line_fit(std::span<const double> current, std::span<const double> values,
                 double current_mean, double current_squares) {
    LineFit line;
    line.count = values.size();
    line.squares = current_squares;
    if (values.empty()) {
        return line;
    }
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    const double mean = sum / static_cast<double>(values.size());
    double products = 0.0;
    for (std::size_t n = 0; n < values.size(); ++n) {
        products += (values[n] - mean) * (current[n] - current_mean);
    }
    if (!(current_squares > 0.0)) {
        return line;
    }
    line.slope = products / current_squares;
    line.intercept = mean - line.slope * current_mean;
    if (values.size() > 2) {
        const auto count = static_cast<double>(values.size());
        double residuals = 0.0;
        double leveraged = 0.0;
        for (std::size_t n = 0; n < values.size(); ++n) {
            const double distance = current[n] - current_mean;
            const double residual = values[n] - mean - line.slope * distance;
            residuals += residual * residual;
            const double leverage = 1.0 / count + distance * distance / current_squares;
            // 1 - h = (n - 1) / n x the share of the squared deviations the others keep.
            if (!((1.0 - leverage) * count / (count - 1.0) >= least_remaining_spread)) {
                line.single = true;
                continue;
            }
            const double change = distance * residual / (1.0 - leverage);
            leveraged += change * change;
        }
        if (!line.single) {
            line.error = std::max(std::sqrt(residuals / (count - 2.0) / current_squares),
                                  std::sqrt(leveraged) / current_squares);
        }
    }
    return line;
}

LineFit line_fit(std::span<const double> current, std::span<const double> values) {
    if (current.empty()) {
        return {};
    }
    double sum = 0.0;
    for (const double value : current) {
        sum += value;
    }
    const double mean = sum / static_cast<double>(current.size());
    double squares = 0.0;
    for (const double value : current) {
        squares += (value - mean) * (value - mean);
    }
    return line_fit(current, values, mean, squares);
}

// A slope from the medians to one sample, its weight and the sample's place.
struct WeightedSlope {
    double slope;
    double weight;
    std::size_t place;
};

// The weighted median of the slopes (not empty), whose order it changes: the least slope up to
// which the weights reach half their sum. Equal slopes are ordered by their place, so that the
// result does not depend on the implementation of the selection.
double weighted_median(std::vector<WeightedSlope>& slopes) {
    const auto before = [](const WeightedSlope& a, const WeightedSlope& b) {
        return a.slope < b.slope || (a.slope == b.slope && a.place < b.place);
    };
    double total = 0.0;
    for (const WeightedSlope& slope : slopes) {
        total += slope.weight;
    }
    const double half = 0.5 * total;
    double below = 0.0; // the weight of the slopes before lower
    std::size_t lower = 0;
    std::size_t upper = slopes.size();
    while (upper - lower > 1) {
        const std::size_t middle = lower + (upper - lower) / 2;
        const auto first = slopes.begin();
        std::nth_element(first + static_cast<std::ptrdiff_t>(lower),
                         first + static_cast<std::ptrdiff_t>(middle),
                         first + static_cast<std::ptrdiff_t>(upper), before);
        double left = 0.0;
        for (std::size_t n = lower; n < middle; ++n) {
            left += slopes[n].weight;
        }
        if (below + left >= half) {
            upper = middle;
        } else if (below + left + slopes[middle].weight >= half) {
            return slopes[middle].slope;
        } else {
            below += left + slopes[middle].weight;
            lower = middle + 1;
        }
    }
    return slopes[std::min(lower, slopes.size() - 1)].slope;
}

// Lowers the weights of the slopes so that none carries more than share of their sum: those
// above a cap are set to it, the cap being the largest at which none exceeds the share; all
// equal where no cap can do it (fewer than 1 / share slopes, which optimised_dark_scale takes as
// too uncertain, or a cap lost to rounding). One sample of much stronger dark current, with a
// star or a cosmic ray on it, so cannot choose the slope alone.
void cap_weights(std::vector<WeightedSlope>& slopes, double share) {
    double total = 0.0;
    double largest = 0.0;
    for (const WeightedSlope& slope : slopes) {
        total += slope.weight;
        largest = std::max(largest, slope.weight);
    }
    if (largest <= share * total) {
        return;
    }
    std::vector<double> sorted;
    sorted.reserve(slopes.size());
    for (const WeightedSlope& slope : slopes) {
        sorted.push_back(slope.weight);
    }
    std::sort(sorted.begin(), sorted.end());
    // With the k smallest as they are and the others at the cap c, c = share x (sum of the k
    // smallest + (n - k) c), which must lie between the k-th and the (k + 1)-th weight.
    const std::size_t n = sorted.size();
    double smallest_sum = total - sorted[n - 1];
    std::optional<double> cap;
    for (std::size_t k = n - 1; k > 0; --k) {
        const double capped = static_cast<double>(n - k);
        if (share * capped >= 1.0) {
            break;
        }
        const double c = share * smallest_sum / (1.0 - share * capped);
        if (c >= sorted[k - 1] && c <= sorted[k]) {
            cap = c;
            break;
        }
        smallest_sum -= sorted[k - 1];
    }
    for (WeightedSlope& slope : slopes) {
        slope.weight = cap ? std::min(slope.weight, *cap) : 1.0;
    }
}

// A standard error in two significant digits.
std::string error_text(double error) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(2) << error;
    return stream.str();
}

template <typename Value, std::size_t N>
std::string_view identifier_of(const std::array<Named<Value>, N>& names, Value value) noexcept {
    for (const auto& entry : names) {
        if (entry.value == value) {
            return entry.identifier;
        }
    }
    return "unknown";
}

template <typename Value, std::size_t N>
std::optional<Value> value_of(const std::array<Named<Value>, N>& names, std::string_view text) {
    for (const auto& entry : names) {
        if (entry.identifier == text) {
            return entry.value;
        }
    }
    return std::nullopt;
}

// Rows of one channel calibrated per block of the parallel loop.
constexpr std::size_t rows_per_block = 8;
// Samples per block of the counting loops.
constexpr std::size_t samples_per_count = std::size_t{1} << 16U;

// A 32-bit integer sample of 65535 data numbers, as load_image scales it.
constexpr double largest_data_number_in_32_bits = 65535.0 / 4294967295.0;

bool has_keyword(const ImageMetadata& metadata, std::string_view name) {
    return std::any_of(metadata.keywords.begin(), metadata.keywords.end(),
                       [&](const HeaderKeyword& keyword) { return keyword.name == name; });
}

bool history_contains(const ImageMetadata& metadata, std::string_view text) {
    return std::any_of(
        metadata.keywords.begin(), metadata.keywords.end(), [&](const HeaderKeyword& keyword) {
            return keyword.name == "HISTORY" && keyword.comment.find(text) != std::string::npos;
        });
}

/// Whether the HISTORY of a master flat says that combine_frames made it from frames of which
/// nothing was subtracted and which were not calibrated before, so that it holds their bias.
bool combined_with_bias(const ImageMetadata& flat) {
    return history_contains(flat, "Starbench combine_frames:") &&
           !history_contains(flat, "subtracted from every frame") &&
           !history_contains(flat, "Starbench calibrate:") &&
           !history_contains(flat, "overscan correction before combination");
}

bool is_noise_keyword(std::string_view name) {
    return name.size() == 7 && name.starts_with("NOISE") &&
           std::isdigit(static_cast<unsigned char>(name[5])) != 0 &&
           std::isdigit(static_cast<unsigned char>(name[6])) != 0;
}

std::string file_name(const std::filesystem::path& path) {
    return detail::path_text(path.filename());
}

std::string data_numbers_text(double value) { return detail::number_text(value) + " DN"; }

DefectCorrectionOptions defect_correction_options(const CalibrationOptions& options,
                                                  DefectNeighbours neighbours) {
    return {options.detect_defects, options.defect_detection, neighbours};
}

/// Whether a run looks for the defects that recur in its lights: the cosmetic correction's
/// series, or the calibration's own.
bool series_wanted(const CalibrationOptions& options) {
    return options.cosmetic_correction ? options.cosmetic_correction->series
                                       : options.series_defects;
}

/// The options of the series: those of detection of the cosmetic correction, or of the
/// calibration's own detection.
SeriesDefectOptions series_options(const CalibrationOptions& options) {
    if (options.cosmetic_correction) {
        return series_defect_options(*options.cosmetic_correction);
    }
    SeriesDefectOptions series;
    series.hot_sigma = options.defect_detection.hot_sigma;
    series.cold_sigma = options.defect_detection.cold_sigma;
    series.star_fwhm = options.defect_detection.star_fwhm;
    series.cfa_star_test = options.defect_detection.cfa_star_test;
    return series;
}

struct Counts {
    std::uint64_t finite = 0;
    std::uint64_t below = 0; // finite samples below the lower limit
    std::uint64_t above = 0; // finite samples above the upper limit
};

/// Counts the finite samples, and those below lower and above upper. Sums of whole numbers, so
/// the counts do not depend on the threads.
Counts count_samples(std::span<const float> samples, double lower, double upper,
                     const ExecutionContext& context) {
    std::atomic<std::uint64_t> finite{0};
    std::atomic<std::uint64_t> below{0};
    std::atomic<std::uint64_t> above{0};
    ExecutionContext quiet = context;
    quiet.progress = {};
    detail::parallel_for(samples.size(), samples_per_count, quiet,
                         [&](std::size_t begin, std::size_t end) {
                             std::uint64_t f = 0;
                             std::uint64_t b = 0;
                             std::uint64_t a = 0;
                             for (std::size_t i = begin; i < end; ++i) {
                                 const double value = samples[i];
                                 if (!std::isfinite(value)) {
                                     continue;
                                 }
                                 ++f;
                                 b += value < lower ? 1U : 0U;
                                 a += value > upper ? 1U : 0U;
                             }
                             finite.fetch_add(f, std::memory_order_relaxed);
                             below.fetch_add(b, std::memory_order_relaxed);
                             above.fetch_add(a, std::memory_order_relaxed);
                         });
    return {finite.load(), below.load(), above.load()};
}

/// Counts of one pass over samples for several limits at once: the finite samples, those other
/// than 0, and those below Limits::lower[k] and above Limits::upper[k].
using Tally = detail::SampleCounts;

void add_to(Tally& total, const Tally& part) {
    total.finite += part.finite;
    total.nonzero += part.nonzero;
    for (std::size_t k = 0; k < 2; ++k) {
        total.below[k] += part.below[k];
    }
    for (std::size_t k = 0; k < 4; ++k) {
        total.above[k] += part.above[k];
    }
}

/// The limits of a Tally; by default limits that no sample passes.
struct Limits {
    static constexpr double infinity = std::numeric_limits<double>::infinity();
    std::array<double, 2> lower{-infinity, -infinity};
    std::array<double, 4> upper{infinity, infinity, infinity, infinity};

    [[nodiscard]] detail::CountedSamples of(std::span<const float> samples) const {
        return {.samples = samples.data(),
                .count = samples.size(),
                .lower = {lower[0], lower[1]},
                .upper = {upper[0], upper[1], upper[2], upper[3]}};
    }
};

/// Adds the counts of blocks. Sums of whole numbers, so the total does not depend on the
/// threads.
class TallyTotal {
  public:
    void add(const Tally& part) {
        const std::lock_guard lock(mutex_);
        add_to(total_, part);
    }
    [[nodiscard]] const Tally& total() const { return total_; }

  private:
    std::mutex mutex_;
    Tally total_{};
};

/// The counts of the samples for the limits, in one pass (along detail::calibration_lanes()).
Tally tally_samples(std::span<const float> samples, const Limits& limits,
                    const ExecutionContext& context) {
    TallyTotal total;
    ExecutionContext quiet = context;
    quiet.progress = {};
    const detail::CalibrationLanes lanes = detail::calibration_lanes();
    detail::parallel_for(
        samples.size(), samples_per_count, quiet, [&](std::size_t begin, std::size_t end) {
            Tally part{};
            detail::count_block(lanes, limits.of(samples.subspan(begin, end - begin)), part);
            total.add(part);
        });
    return total.total();
}

/// Adds value to every sample (rounded to float) and counts the results for the limits.
Tally add_and_tally(std::span<float> samples, double value, const Limits& limits,
                    const ExecutionContext& context) {
    TallyTotal total;
    ExecutionContext quiet = context;
    quiet.progress = {};
    const detail::CalibrationLanes lanes = detail::calibration_lanes();
    detail::parallel_for(
        samples.size(), samples_per_count, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                samples[i] = static_cast<float>(static_cast<double>(samples[i]) + value);
            }
            Tally part{};
            detail::count_block(
                lanes, limits.of(std::span<const float>(samples).subspan(begin, end - begin)),
                part);
            total.add(part);
        });
    return total.total();
}

/// Whether every finite sample is 0, or there is none: a frame a camera or a program wrote
/// without data.
bool is_empty(const Image& image) {
    return std::none_of(image.samples().begin(), image.samples().end(),
                        [](float sample) { return std::isfinite(sample) && sample != 0.0F; });
}

double median_of(const Image& image) {
    const detail::RangeStatistics statistics = detail::range_statistics(
        image.samples(), -std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), {});
    return statistics.count == 0 ? 0.0 : statistics.median;
}

bool is_32_bit_integer(SampleFormat format) {
    return format == SampleFormat::uint32 || format == SampleFormat::int32;
}

/// The factor that takes an input in data numbers back to 0 to 1, or 1 (see
/// CalibrationOptions::detect_data_numbers).
double data_number_factor(const Image& image, const ImageFileInfo* file,
                          const ExecutionContext& context) {
    if (file != nullptr && is_32_bit_integer(file->sample_format)) {
        const double limit = largest_data_number_in_32_bits * (1.0 + 1e-9);
        const Counts counts = count_samples(image.samples(), -limit, limit, context);
        const Counts positive = count_samples(image.samples(), 0.0, 0.0, context);
        if (counts.finite > 0 && counts.below == 0 && counts.above == 0 && positive.above > 0) {
            return 4294967295.0 / pedestal_data_numbers;
        }
        return 1.0;
    }
    if (file != nullptr && file->sample_format != SampleFormat::float32 &&
        file->sample_format != SampleFormat::float64) {
        return 1.0;
    }
    // The rule of opening a file (starbench/data_numbers.h).
    const Counts counts = count_samples(image.samples(), 0.0, 1.0, context);
    return data_numbers_by_count(counts.finite, counts.above) ? 1.0 / data_number_full_scale : 1.0;
}

/// data_number_factor for a master of bias or dark current. Without its bias a dark in data numbers
/// lies around 0, so its median does not show the unit; its hot pixels and its noise do. A sample
/// of 0 to 1 cannot lie above 1 whatever was subtracted from it, so some samples well above that
/// are enough here: more than one finite sample in dark_level_share above dark_level_limit.
double dark_level_factor(const Image& image, const ImageFileInfo* file,
                         const ExecutionContext& context) {
    const double factor = data_number_factor(image, file, context);
    if (factor != 1.0 || (file != nullptr && file->sample_format != SampleFormat::float32 &&
                          file->sample_format != SampleFormat::float64)) {
        return factor;
    }
    constexpr double dark_level_limit = 2.0;
    constexpr std::uint64_t dark_level_share = 10000;
    const Counts counts = count_samples(image.samples(), 0.0, dark_level_limit, context);
    return counts.above * dark_level_share > counts.finite ? 1.0 / data_number_full_scale : 1.0;
}

/// A number above 0 with three significant digits.
std::string three_digits_text(double value) {
    const double unit = std::pow(10.0, std::floor(std::log10(value)) - 2.0);
    return detail::number_text(std::round(value / unit) * unit);
}

double largest_of(const Image& image) {
    float largest = 0.0F;
    for (const float sample : image.samples()) {
        if (std::isfinite(sample)) {
            largest = std::max(largest, sample);
        }
    }
    return largest;
}

/// A master dark on the scale of another bit depth than the lights.
struct BitDepthStep {
    /// The factor that takes it to the scale of the lights.
    double factor = 1.0;
    /// How many times as strong its hot pixels are in the light, allowing for the exposures.
    detail::HotPixelStrength strength;
    /// Whether exposure, temperature and gain are recorded in both and the same, and the level of
    /// the dark fits, so that nothing else explains it.
    bool certain = false;
};

/// Whether the hot pixels of a dark are as strong in a light by the settings of the two.
enum class SettingsMatch {
    /// Exposure, temperature and gain are recorded in both and the same.
    same,
    /// One of them is missing, or the exposures differ, which can be allowed for.
    uncertain,
    /// Another temperature or gain, which make hot pixels stronger or weaker by an unknown factor.
    other,
};

SettingsMatch settings_match(const ImageMetadata& dark, const ImageMetadata& light) {
    const detail::AcquisitionSettings of_dark = detail::acquisition_settings(dark);
    const detail::AcquisitionSettings of_light = detail::acquisition_settings(light);
    if ((of_dark.temperature && of_light.temperature &&
         std::abs(*of_dark.temperature - *of_light.temperature) > detail::temperature_tolerance) ||
        (of_dark.gain && of_light.gain && *of_dark.gain != *of_light.gain)) {
        return SettingsMatch::other;
    }
    const bool recorded = of_dark.exposure && of_light.exposure && of_dark.temperature &&
                          of_light.temperature && of_dark.gain && of_light.gain;
    return recorded && std::abs(*of_dark.exposure - *of_light.exposure) <=
                           detail::exposure_tolerance * std::abs(*of_light.exposure)
               ? SettingsMatch::same
               : SettingsMatch::uncertain;
}

/// Finds whether a master dark is on the scale of another bit depth than the lights
/// (CalibrationOptions::detect_data_numbers). The dark and the lights are on 0 to 1; pedestals are
/// those of their own files.
class BitDepthCheck {
  public:
    BitDepthCheck(const Image& dark, double pedestal, const ExecutionContext& context)
        : dark_(dark), pedestal_(pedestal), context_(context), largest_(largest_of(dark)) {}

    /// Looks at a light. False if it tells nothing and the next one is to be asked: without hot
    /// pixels that can be measured.
    bool look_at(const Image& light, double light_pedestal) {
        // The samples of the smaller scale reach no further than its bit depth does.
        constexpr double whole = 1.0 + 1e-3;
        const double light_largest = largest_of(light);
        if (largest_ * bit_depth_steps.front() > whole &&
            light_largest * bit_depth_steps.front() > whole) {
            return true;
        }
        if (!hot_) {
            hot_ = detail::dark_hot_pixels(dark_, context_);
        }
        const auto measured = detail::hot_pixel_strength(*hot_, light);
        if (!measured || !(measured->ratio > 0.0) ||
            !(measured->error <= largest_strength_error * measured->ratio)) {
            return !hot_->enough; // No light tells then.
        }
        const SettingsMatch match = settings_match(dark_.metadata(), light.metadata());
        BitDepthStep found;
        found.strength = *measured;
        if (match == SettingsMatch::uncertain) {
            const auto dark_time = detail::acquisition_settings(dark_.metadata()).exposure;
            const auto light_time = detail::acquisition_settings(light.metadata()).exposure;
            if (dark_time && light_time && *dark_time > 0.0 && *light_time > 0.0) {
                const double longer = *light_time / *dark_time;
                // Hot pixels of the same strength in spite of other exposures: the header of the
                // dark gives the total of its frames, or these pixels do not grow with the time.
                // The dark fits.
                if (std::abs(measured->ratio - 1.0) <= bit_depth_tolerance) {
                    return true;
                }
                found.strength.ratio /= longer;
                found.strength.error /= longer;
            }
        }
        const double ratio = found.strength.ratio;
        const bool smaller = ratio > 1.0;
        for (const double step : bit_depth_steps) {
            const double factor = smaller ? step : 1.0 / step;
            if (std::abs(ratio / factor - 1.0) > bit_depth_tolerance ||
                (smaller ? largest_ : light_largest) * step > whole) {
                continue;
            }
            // A light holds all that its dark holds, so the dark cannot lie above it.
            const bool level_fits = (median_of(dark_) - pedestal_) * factor <=
                                    largest_dark_level * (median_of(light) - light_pedestal);
            if (level_fits || match == SettingsMatch::same) {
                found.factor = factor;
                found.certain = level_fits && match == SettingsMatch::same;
                step_ = found;
            }
            break;
        }
        return true;
    }

    /// What the last light told; nothing where the scale is the same.
    [[nodiscard]] const std::optional<BitDepthStep>& step() const { return step_; }

  private:
    const Image& dark_;
    double pedestal_;
    const ExecutionContext& context_;
    double largest_;
    std::optional<detail::DarkHotPixels> hot_;
    std::optional<BitDepthStep> step_;
};

/// What a light needs checked before it is calibrated, found in one pass.
struct LightScan {
    /// is_empty
    bool empty = false;
    /// data_number_factor
    double factor = 1.0;
    /// Whether check_range throws for that factor.
    bool above_range = false;
};

LightScan scan_light(const Image& light, const ImageFileInfo* file,
                     const ExecutionContext& context) {
    const bool integers = file != nullptr && is_32_bit_integer(file->sample_format);
    const bool floating = file == nullptr || file->sample_format == SampleFormat::float32 ||
                          file->sample_format == SampleFormat::float64;
    const double limit = largest_data_number_in_32_bits * (1.0 + 1e-9);
    const double scaled =
        integers ? 4294967295.0 / pedestal_data_numbers : 1.0 / pedestal_data_numbers;
    Limits limits;
    limits.lower[0] = -limit;
    limits.upper = {1.0, 1.0 / scaled, limit, 0.0};
    const Tally tally = tally_samples(light.samples(), limits, context);
    LightScan scan;
    scan.empty = tally.nonzero == 0;
    if (integers) {
        if (tally.finite > 0 && tally.below[0] == 0 && tally.above[2] == 0 && tally.above[3] > 0) {
            scan.factor = scaled;
        }
    } else if (floating && data_numbers_by_count(tally.finite, tally.above[0])) {
        scan.factor = scaled;
    }
    const std::uint64_t above = scan.factor == 1.0 ? tally.above[0] : tally.above[1];
    scan.above_range = tally.finite > 0 && 2 * above > tally.finite;
    return scan;
}

void throw_above_range(const std::string& name, double factor) {
    throw ProcessError(name + " has a median above 1" +
                       (factor != 1.0 ? " even taken as 16-bit data numbers" : "") +
                       ": it is above the range of the samples");
}

/// Throws if the samples, multiplied by factor, are still above 1 in their median.
void check_range(const Image& image, double factor, const std::string& name,
                 const ExecutionContext& context) {
    const Counts counts = count_samples(image.samples(), 0.0, 1.0 / factor, context);
    if (counts.finite > 0 && 2 * counts.above > counts.finite) {
        throw_above_range(name, factor);
    }
}

void multiply(Image& image, double factor) {
    for (float& sample : image.samples()) {
        sample = static_cast<float>(static_cast<double>(sample) * factor);
    }
}

std::string rectangle_text(const CalibrationRectangle& rectangle) {
    return std::to_string(rectangle.width) + " x " + std::to_string(rectangle.height) + " at " +
           std::to_string(rectangle.x) + ", " + std::to_string(rectangle.y);
}

bool inside(const CalibrationRectangle& rectangle, std::size_t width, std::size_t height) {
    return rectangle.x <= width && rectangle.width <= width - rectangle.x &&
           rectangle.y <= height && rectangle.height <= height - rectangle.y;
}

bool overlap(const CalibrationRectangle& a, const CalibrationRectangle& b) {
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height &&
           b.y < a.y + a.height;
}

/// Throws ParameterError for an overscan whose rectangles are empty, whose regions are not one
/// to four or whose targets overlap.
void check_overscan(const Overscan& overscan) {
    const auto check_size = [](const CalibrationRectangle& rectangle, const std::string& name) {
        if (rectangle.width == 0 || rectangle.height == 0) {
            throw ParameterError("overscan", "the " + name + " is empty");
        }
    };
    check_size(overscan.image, "image rectangle");
    if (overscan.regions.empty() || overscan.regions.size() > 4) {
        throw ParameterError("overscan", "overscan needs one to four regions, not " +
                                             std::to_string(overscan.regions.size()));
    }
    for (std::size_t r = 0; r < overscan.regions.size(); ++r) {
        const std::string number = std::to_string(r + 1);
        check_size(overscan.regions[r].source, "source of overscan region " + number);
        check_size(overscan.regions[r].target, "target of overscan region " + number);
        for (std::size_t s = 0; s < r; ++s) {
            if (overlap(overscan.regions[r].target, overscan.regions[s].target)) {
                throw ParameterError("overscan", "the targets of overscan regions " +
                                                     std::to_string(s + 1) + " and " + number +
                                                     " overlap");
            }
        }
    }
}

/// Whether an image of this size is taken as corrected already: it has the image rectangle's
/// size, and is no camera raw file, which holds what the sensor gave.
bool overscan_done(const Overscan& overscan, std::size_t width, std::size_t height,
                   bool camera_raw) {
    return !camera_raw && width == overscan.image.width && height == overscan.image.height;
}
bool overscan_done(const Overscan& overscan, const Image& image, bool camera_raw) {
    return overscan_done(overscan, image.width(), image.height(), camera_raw);
}

/// The median of the finite samples of a rectangle of one channel, in double precision after
/// multiplying by scale and subtracting offset; 0 when none is finite.
double rectangle_median(const Image& image, std::size_t channel,
                        const CalibrationRectangle& rectangle, double scale, double offset) {
    std::vector<double> values;
    values.reserve(rectangle.width * rectangle.height);
    const auto plane = image.plane(channel);
    for (std::size_t y = rectangle.y; y < rectangle.y + rectangle.height; ++y) {
        for (std::size_t x = rectangle.x; x < rectangle.x + rectangle.width; ++x) {
            const double value = plane[y * image.width() + x];
            if (std::isfinite(value)) {
                values.push_back(value * scale - offset);
            }
        }
    }
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    const double upper = values[middle];
    if (values.size() % 2 == 1) {
        return upper;
    }
    const double lower =
        *std::max_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle));
    return 0.5 * (lower + upper);
}

/// The overscan correction of a raw image: each sample multiplied by scale and offset
/// subtracted, each region's source median subtracted from its target (in the order of the
/// regions, each median of the samples before any region was subtracted), the image rectangle
/// cut out. Keeps the metadata; the medians are returned per region and channel. Throws
/// ProcessError for rectangles outside the image.
Image apply_overscan(const Image& image, const Overscan& overscan, double scale, double offset,
                     const std::string& name, std::vector<std::vector<double>>& medians) {
    const auto check = [&](const CalibrationRectangle& rectangle, const std::string& what) {
        if (!inside(rectangle, image.width(), image.height())) {
            throw ProcessError("the " + what + " (" + rectangle_text(rectangle) +
                               ") lies outside " + name + " of " +
                               detail::size_text(image.width(), image.height(), image.channels()));
        }
    };
    check(overscan.image, "overscan image rectangle");
    for (std::size_t r = 0; r < overscan.regions.size(); ++r) {
        check(overscan.regions[r].source, "source of overscan region " + std::to_string(r + 1));
        check(overscan.regions[r].target, "target of overscan region " + std::to_string(r + 1));
    }
    medians.assign(overscan.regions.size(), std::vector<double>(image.channels(), 0.0));
    for (std::size_t r = 0; r < overscan.regions.size(); ++r) {
        for (std::size_t c = 0; c < image.channels(); ++c) {
            medians[r][c] = rectangle_median(image, c, overscan.regions[r].source, scale, offset);
        }
    }
    const CalibrationRectangle& kept = overscan.image;
    Image result = Image::uninitialized(kept.width, kept.height, image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const auto input = image.plane(c);
        const auto output = result.plane(c);
        for (std::size_t y = 0; y < kept.height; ++y) {
            for (std::size_t x = 0; x < kept.width; ++x) {
                const std::size_t raw_x = kept.x + x;
                const std::size_t raw_y = kept.y + y;
                double value =
                    static_cast<double>(input[raw_y * image.width() + raw_x]) * scale - offset;
                for (std::size_t r = 0; r < overscan.regions.size(); ++r) {
                    const CalibrationRectangle& target = overscan.regions[r].target;
                    if (raw_x >= target.x && raw_x < target.x + target.width && raw_y >= target.y &&
                        raw_y < target.y + target.height) {
                        value -= medians[r][c];
                    }
                }
                output[y * kept.width + x] = static_cast<float>(value);
            }
        }
    }
    result.metadata() = image.metadata();
    return result;
}

std::string medians_text(const std::vector<std::vector<double>>& medians) {
    std::string text;
    for (std::size_t r = 0; r < medians.size(); ++r) {
        text += (r == 0 ? "" : "; ") + std::string("region ") + std::to_string(r + 1) + ":";
        for (std::size_t c = 0; c < medians[r].size(); ++c) {
            text += (c == 0 ? " " : ", ") + detail::number_text(medians[r][c]);
        }
    }
    return text;
}

struct PedestalReading {
    /// In units of the samples and in data numbers.
    double samples = 0.0;
    double data_numbers = 0.0;
    /// Recorded in units of the samples by an earlier version of this program.
    bool old_units = false;
    /// The keyword it was read from; empty for a literal value or none.
    std::string keyword;
};

PedestalReading input_pedestal_of(const ImageMetadata& metadata,
                                  const CalibrationOptions& options) {
    PedestalReading reading;
    if (options.input_pedestal == InputPedestal::literal) {
        reading.data_numbers = options.input_pedestal_value;
        reading.samples = options.input_pedestal_value / pedestal_data_numbers;
        return reading;
    }
    if (options.input_pedestal != InputPedestal::keyword) {
        return reading;
    }
    // The value and its unit from the same occurrence of the keyword.
    const auto found = detail::find_numeric_keyword(metadata, options.input_pedestal_keyword);
    if (!found || found->value == 0.0) {
        return reading;
    }
    const double magnitude = std::abs(found->value);
    reading.keyword = found->keyword->name;
    // Earlier versions of this program wrote the pedestal in units of the samples, and said so in
    // the comment; every other value is in data numbers, also one below 1.
    reading.old_units = found->keyword->comment.find("units of the samples") != std::string::npos;
    if (reading.old_units) {
        reading.samples = magnitude;
        reading.data_numbers = magnitude * pedestal_data_numbers;
    } else {
        reading.samples = magnitude / pedestal_data_numbers;
        reading.data_numbers = magnitude;
    }
    return reading;
}

std::string pedestal_text(const PedestalReading& pedestal) {
    std::string text = data_numbers_text(pedestal.data_numbers);
    if (!pedestal.keyword.empty()) {
        text += " (" + pedestal.keyword +
                (pedestal.old_units ? ", recorded in units of the samples" : "") + ")";
    }
    return text;
}

/// The (trimmed) mean of the finite samples of each channel, each place of the 2 x 2 cell or
/// each CFA colour.
std::vector<double> means_of_flat(const Image& flat, FlatNormalisation normalisation,
                                  const std::optional<CfaPattern>& pattern, double trim) {
    const std::size_t width = flat.width();
    std::size_t groups = flat.channels();
    if (normalisation == FlatNormalisation::per_cfa_site) {
        groups = 4;
    } else if (normalisation == FlatNormalisation::per_cfa_colour) {
        groups = 3;
    }
    const auto group_of = [&](std::size_t i, std::size_t c) -> std::size_t {
        switch (normalisation) {
        case FlatNormalisation::per_cfa_site:
            return CfaPattern::place(i % width, i / width);
        case FlatNormalisation::per_cfa_colour:
            return pattern->colour_index(CfaPattern::place(i % width, i / width));
        default:
            return c;
        }
    };
    std::vector<double> means(groups, std::numeric_limits<double>::quiet_NaN());
    if (trim == 0.0) {
        // The plain mean, summed in the order of the samples.
        std::vector<double> sums(groups, 0.0);
        std::vector<std::size_t> counts(groups, 0);
        for (std::size_t c = 0; c < flat.channels(); ++c) {
            const auto plane = flat.plane(c);
            for (std::size_t i = 0; i < plane.size(); ++i) {
                const double value = plane[i];
                if (!std::isfinite(value)) {
                    continue;
                }
                const std::size_t group = group_of(i, c);
                sums[group] += value;
                ++counts[group];
            }
        }
        for (std::size_t g = 0; g < groups; ++g) {
            if (counts[g] > 0) {
                means[g] = sums[g] / static_cast<double>(counts[g]);
            }
        }
        return means;
    }
    for (std::size_t g = 0; g < groups; ++g) {
        std::vector<float> values;
        for (std::size_t c = 0; c < flat.channels(); ++c) {
            const auto plane = flat.plane(c);
            for (std::size_t i = 0; i < plane.size(); ++i) {
                if (std::isfinite(plane[i]) && group_of(i, c) == g) {
                    values.push_back(plane[i]);
                }
            }
        }
        const std::size_t n = values.size();
        const auto k = static_cast<std::size_t>(std::floor(trim * static_cast<double>(n)));
        if (n == 0 || n <= 2 * k) {
            continue;
        }
        // The samples of ranks k to n - k - 1 end up in places k to n - k - 1.
        const auto begin = values.begin();
        std::nth_element(begin, begin + static_cast<std::ptrdiff_t>(k), values.end());
        if (k > 0) {
            std::nth_element(begin + static_cast<std::ptrdiff_t>(k),
                             begin + static_cast<std::ptrdiff_t>(n - k), values.end());
        }
        double sum = 0.0;
        for (std::size_t i = k; i < n - k; ++i) {
            sum += static_cast<double>(values[i]);
        }
        means[g] = sum / static_cast<double>(n - 2 * k);
    }
    return means;
}

std::string group_name(FlatNormalisation normalisation, std::size_t index) {
    switch (normalisation) {
    case FlatNormalisation::per_cfa_site: {
        constexpr std::array<const char*, 4> places{"top left", "top right", "bottom left",
                                                    "bottom right"};
        return places.at(index);
    }
    case FlatNormalisation::per_cfa_colour: {
        constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
        return colours.at(index);
    }
    default:
        return "channel " + std::to_string(index + 1);
    }
}

/// The noise of a plane from its multiresolution support (multiscale/noise_estimate.h); finite
/// says that every sample is known to be finite, which spares the pass that looks for others.
double plane_noise(std::span<const float> plane, detail::PlaneSize size, bool finite,
                   detail::NoiseWorkspace& workspace, const ExecutionContext& context) {
    if (size.count() == 0) {
        return 0.0;
    }
    const std::array<std::span<const float>, 1> planes{plane};
    const std::vector<std::uint8_t> usable =
        finite ? std::vector<std::uint8_t>() : detail::finite_mask(planes, context);
    if (!usable.empty() &&
        std::find(usable.begin(), usable.end(), std::uint8_t{1}) == usable.end()) {
        return 0.0;
    }
    return detail::noise_sigma(plane, size, usable, context, &workspace);
}

/// The noise of each channel; for a single-channel frame with a CFA the root of the mean of the
/// squares of the noise of the four planes of the places of the cell. finite as for plane_noise.
std::vector<double> frame_noise(const Image& image, bool cfa, bool finite,
                                const ExecutionContext& context) {
    ExecutionContext quiet = context;
    quiet.progress = {};
    std::vector<double> noise;
    // Kept from plane to plane.
    detail::NoiseWorkspace workspace;
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    if (cfa && image.channels() == 1 && width >= 2 && height >= 2) {
        const auto plane = image.plane(0);
        double sum = 0.0;
        detail::PlaneBuffer part;
        for (std::size_t place = 0; place < 4; ++place) {
            const std::size_t px = place % 2;
            const std::size_t py = place / 2;
            const detail::PlaneSize size{(width - px + 1) / 2, (height - py + 1) / 2};
            part.resize(size.count());
            detail::parallel_for(size.height, rows_per_block, quiet,
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t y = begin; y < end; ++y) {
                                         const float* row = plane.data() + (2 * y + py) * width;
                                         float* out = part.data() + y * size.width;
                                         for (std::size_t x = 0; x < size.width; ++x) {
                                             out[x] = row[2 * x + px];
                                         }
                                     }
                                 });
            const double sigma = plane_noise(part, size, finite, workspace, quiet);
            sum += sigma * sigma;
        }
        noise.push_back(std::sqrt(sum / 4.0));
        return noise;
    }
    for (std::size_t c = 0; c < image.channels(); ++c) {
        noise.push_back(plane_noise(image.plane(c), {width, height}, finite, workspace, quiet));
    }
    return noise;
}

void add_to_samples(Image& image, double value) {
    for (float& sample : image.samples()) {
        sample = static_cast<float>(static_cast<double>(sample) + value);
    }
}

} // namespace

std::string_view flat_normalisation_identifier(FlatNormalisation normalisation) noexcept {
    return identifier_of(flat_normalisations, normalisation);
}

std::optional<FlatNormalisation> flat_normalisation_from_identifier(std::string_view text) {
    return value_of(flat_normalisations, text);
}

std::string_view input_pedestal_identifier(InputPedestal pedestal) noexcept {
    return identifier_of(input_pedestals, pedestal);
}

std::optional<InputPedestal> input_pedestal_from_identifier(std::string_view text) {
    return value_of(input_pedestals, text);
}

std::string_view output_pedestal_identifier(OutputPedestal pedestal) noexcept {
    return identifier_of(output_pedestals, pedestal);
}

std::string_view dark_scaling_identifier(DarkScaling scaling) noexcept {
    return identifier_of(dark_scalings, scaling);
}

std::optional<DarkScaling> dark_scaling_from_identifier(std::string_view text) {
    return value_of(dark_scalings, text);
}

bool dark_fits_light(const ImageMetadata& light, const ImageMetadata& dark) {
    const detail::AcquisitionSettings a = detail::acquisition_settings(light);
    const detail::AcquisitionSettings b = detail::acquisition_settings(dark);
    if (!a.exposure || !b.exposure ||
        std::abs(*a.exposure - *b.exposure) >
            detail::exposure_tolerance * std::max(std::abs(*a.exposure), std::abs(*b.exposure))) {
        return false;
    }
    if (a.temperature && b.temperature &&
        std::abs(*a.temperature - *b.temperature) > detail::temperature_tolerance) {
        return false;
    }
    return !(a.gain && b.gain && *a.gain != *b.gain);
}

bool dark_scale_differs_clearly(double factor, double error) noexcept {
    if (!std::isfinite(factor) || !std::isfinite(error)) {
        return false;
    }
    const double distance = std::abs(factor - 1.0);
    return distance > clear_dark_scale_errors * error && distance > clear_dark_scale_distance;
}

std::string_view existing_results_identifier(ExistingResults existing) noexcept {
    return identifier_of(existing_results, existing);
}

std::optional<ExistingResults> existing_results_from_identifier(std::string_view text) {
    return value_of(existing_results, text);
}

std::string_view dark_bias_evidence_identifier(DarkBiasEvidence evidence) noexcept {
    return identifier_of(dark_bias_evidences, evidence);
}

std::optional<bool> dark_bias_from_header(const ImageMetadata& dark) {
    if (history_contains(dark, "subtracted master bias") ||
        history_contains(dark, "subtracted from every frame")) {
        return false;
    }
    return std::nullopt;
}

std::optional<Overscan> parse_overscan(std::string_view text) {
    std::string compact;
    for (const char character : text) {
        if (std::isspace(static_cast<unsigned char>(character)) == 0) {
            compact += character;
        }
    }
    if (compact.empty()) {
        return std::nullopt;
    }
    const auto refuse = [&](const std::string& why) -> ParameterError {
        return ParameterError("overscan", "\"" + std::string(text) + "\" " + why +
                                              "; the form is x,y,width,height of the image, then "
                                              "each region as source > target, separated by "
                                              "semicolons");
    };
    const auto rectangle = [&](std::string_view part) {
        std::array<std::size_t, 4> numbers{};
        std::size_t count = 0;
        std::size_t start = 0;
        while (start <= part.size()) {
            const std::size_t comma = std::min(part.find(',', start), part.size());
            const std::string_view number = part.substr(start, comma - start);
            if (count == 4 || number.empty() ||
                !std::all_of(number.begin(), number.end(),
                             [](char character) {
                                 return std::isdigit(static_cast<unsigned char>(character)) != 0;
                             }) ||
                number.size() > 9) {
                throw refuse("is not a list of rectangles of four whole numbers");
            }
            numbers[count++] = static_cast<std::size_t>(std::stoul(std::string(number)));
            start = comma + 1;
        }
        if (count != 4) {
            throw refuse("is not a list of rectangles of four whole numbers");
        }
        return CalibrationRectangle{numbers[0], numbers[1], numbers[2], numbers[3]};
    };
    std::vector<std::string_view> parts;
    const std::string_view all(compact);
    std::size_t start = 0;
    while (start <= all.size()) {
        const std::size_t end = std::min(all.find(';', start), all.size());
        parts.push_back(all.substr(start, end - start));
        start = end + 1;
    }
    Overscan overscan;
    overscan.image = rectangle(parts.front());
    for (std::size_t p = 1; p < parts.size(); ++p) {
        const std::size_t arrow = parts[p].find('>');
        if (arrow == std::string_view::npos) {
            throw refuse("has a region without \">\" between its source and its target");
        }
        overscan.regions.push_back(
            {rectangle(parts[p].substr(0, arrow)), rectangle(parts[p].substr(arrow + 1))});
    }
    check_overscan(overscan);
    return overscan;
}

std::string overscan_text(const std::optional<Overscan>& overscan) {
    if (!overscan) {
        return {};
    }
    const auto text = [](const CalibrationRectangle& rectangle) {
        return std::to_string(rectangle.x) + "," + std::to_string(rectangle.y) + "," +
               std::to_string(rectangle.width) + "," + std::to_string(rectangle.height);
    };
    std::string result = text(overscan->image);
    for (const OverscanRegion& region : overscan->regions) {
        result += "; " + text(region.source) + " > " + text(region.target);
    }
    return result;
}

std::optional<std::array<std::size_t, 2>> overscan_corrected_size(const Overscan& overscan,
                                                                  std::size_t width,
                                                                  std::size_t height,
                                                                  bool camera_raw) noexcept {
    // As CalibrationMasters and calibrate take a frame: overscan_done, else apply_overscan.
    if (overscan_done(overscan, width, height, camera_raw)) {
        return std::array<std::size_t, 2>{width, height};
    }
    if (!inside(overscan.image, width, height)) {
        return std::nullopt;
    }
    for (const OverscanRegion& region : overscan.regions) {
        if (!inside(region.source, width, height) || !inside(region.target, width, height)) {
            return std::nullopt;
        }
    }
    return std::array<std::size_t, 2>{overscan.image.width, overscan.image.height};
}

CfaPattern overscan_corrected_pattern(const Overscan& overscan, std::size_t width,
                                      std::size_t height, const CfaPattern& pattern,
                                      bool camera_raw) noexcept {
    // As CalibrationMasters and calibrate take a frame: cut out unless overscan_done.
    if (overscan_done(overscan, width, height, camera_raw)) {
        return pattern;
    }
    return pattern.shifted(overscan.image.x % 2, overscan.image.y % 2);
}

std::optional<double> dark_scaling_time(const ImageMetadata& metadata) {
    const detail::AcquisitionSettings settings = detail::acquisition_settings(metadata);
    return settings.dark_time ? settings.dark_time : settings.exposure;
}

std::optional<OutputPedestal> output_pedestal_from_identifier(std::string_view text) {
    return value_of(output_pedestals, text);
}

namespace detail {
namespace {
std::string overscan_field(std::size_t part) {
    return std::string("SBOV") + (part < 10 ? "0" : "") + std::to_string(part);
}
} // namespace

void record_master_overscan(ImageMetadata& metadata, const Overscan& overscan) {
    std::string text = overscan_text(overscan);
    std::erase(text, ' ');
    std::erase_if(metadata.keywords, [](const auto& k) {
        return k.name == "SBOVCNT" ||
               (k.name.starts_with("SBOV") && k.name.size() == 6 &&
                k.name.find_first_not_of("0123456789", 4) == std::string::npos);
    });
    constexpr std::size_t length = 56;
    const auto parts = (text.size() + length - 1) / length;
    metadata.keywords.push_back({"SBOVCNT", static_cast<std::int64_t>(parts), "overscan fields"});
    for (std::size_t i = 0; i < parts; ++i) {
        metadata.keywords.push_back({overscan_field(i), text.substr(i * length, length), {}});
    }
}

void check_master_overscan(const Image& image, const std::optional<Overscan>& requested) {
    const auto& keywords = image.metadata().keywords;
    if (std::ranges::none_of(keywords, [](const auto& k) { return k.name == "SBOVCNT"; })) {
        return;
    }
    const auto parts = numeric_keyword(image.metadata(), "SBOVCNT").value_or(0);
    if (!(parts >= 1 && parts <= 16 && parts == std::floor(parts))) {
        throw ProcessError("invalid overscan record in the master");
    }
    std::string text;
    for (std::size_t i = 0; i < static_cast<std::size_t>(parts); ++i) {
        const auto key = overscan_field(i);
        const auto field = std::ranges::find(keywords, key, &HeaderKeyword::name);
        if (field == keywords.end() || !std::holds_alternative<std::string>(field->value)) {
            throw ProcessError("incomplete overscan record in the master");
        }
        text += std::get<std::string>(field->value);
    }
    const auto recorded = parse_overscan(text);
    if (!recorded || !overscan_done(*recorded, image, false) ||
        (requested && overscan_text(recorded) != overscan_text(requested))) {
        throw ProcessError("the overscan recorded in the master does not match the correction");
    }
}

Image correct_master_frame(Image image, const Overscan& overscan,
                           const std::filesystem::path& path) {
    check_master_overscan(image, overscan);
    if (overscan_done(overscan, image, is_raw_file(path))) {
        return image;
    }
    std::vector<std::vector<double>> medians;
    return apply_overscan(image, overscan, 1.0, 0.0, path_text(path), medians);
}
} // namespace detail

CalibrationMasters::CalibrationMasters(CalibrationOptions options, const ExecutionContext& context)
    : options_(std::move(options)) {
    const auto check_between = [](double value, double lowest, double highest, const char* name) {
        if (!std::isfinite(value) || value < lowest || value > highest) {
            throw ParameterError(name, detail::number_text(value) + " is not a number from " +
                                           detail::number_text(lowest) + " to " +
                                           detail::number_text(highest));
        }
    };
    if (!std::isfinite(options_.minimum_flat) || !(options_.minimum_flat > 0.0)) {
        throw ParameterError("minimum_flat", detail::number_text(options_.minimum_flat) +
                                                 " is not a number above 0");
    }
    if (!std::isfinite(options_.flat_trim) || options_.flat_trim < 0.0 ||
        options_.flat_trim >= 0.5) {
        throw ParameterError("flat_trim", detail::number_text(options_.flat_trim) +
                                              " is not a share from 0 to below 0.5");
    }
    check_between(options_.input_pedestal_value, 0.0, pedestal_data_numbers,
                  "input_pedestal_value");
    check_between(options_.output_pedestal, 0.0, pedestal_data_numbers, "output_pedestal");
    check_between(options_.automatic_pedestal_limit, 0.0, 0.05, "automatic_pedestal_limit");
    if (options_.input_pedestal == InputPedestal::keyword &&
        options_.input_pedestal_keyword.empty()) {
        throw ParameterError("input_pedestal_keyword",
                             "the keyword of the input pedestal is empty");
    }
    // Whether the dark contains the bias, from its header where it tells; the medians below
    // decide where it does not.
    if (options_.detect_dark_bias && options_.master_dark) {
        if (const auto said =
                dark_bias_from_header(inspect_image_header(*options_.master_dark).metadata)) {
            options_.dark_includes_bias = *said;
            dark_evidence_ = DarkBiasEvidence::header;
        }
    }
    const bool by_exposure = options_.dark_scaling == DarkScaling::exposure_time;
    if (by_exposure && !options_.master_dark) {
        throw ParameterError("dark_scaling",
                             "scaling the dark by the exposure time needs a master dark");
    }
    if (by_exposure && options_.dark_includes_bias && !options_.master_bias) {
        throw ParameterError("dark_scaling",
                             "a master dark that contains the bias can only be scaled with a "
                             "master bias, which separates the bias from the dark current");
    }
    check_between(options_.dark_optimisation_threshold, 0.0, 10.0, "dark_optimisation_threshold");
    if (options_.overscan) {
        check_overscan(*options_.overscan);
    }
    if (options_.master_flat_dark && !options_.master_flat) {
        throw ParameterError("master_flat_dark", "a master flat-dark needs a master flat");
    }
    if (options_.defect_map || options_.detect_defects) {
        check_defect_correction(defect_correction_options(options_, options_.defect_neighbours));
    }
    if (options_.cosmetic_correction) {
        if (options_.defect_map || options_.detect_defects) {
            throw ParameterError("cosmetic_correction",
                                 "the cosmetic correction takes the place of the defect map and "
                                 "the detection of defects; give the map to it instead");
        }
        if (options_.series_defects) {
            throw ParameterError("series_defects",
                                 "the cosmetic correction has its own series; switch it there");
        }
        if (options_.cosmetic_correction->line_pattern) {
            throw ParameterError("cosmetic_correction", "the line pattern is removed by Cosmetic "
                                                        "Correction, not within the calibration");
        }
        check_cosmetic_correction(*options_.cosmetic_correction);
    }
    // The limits of a series, also where it is the only reader of them.
    if (series_wanted(options_)) {
        check_series_defects(series_options(options_));
    }
    if (options_.cosmetic_correction) {
        auto& sources = options_.cosmetic_correction->io;
        sources.images.insert(options_.io.images.begin(), options_.io.images.end());
        sources.row_orders.insert(options_.io.row_orders.begin(), options_.io.row_orders.end());
        check_cosmetic_sources(*options_.cosmetic_correction);
    }

    // Each master as an input: back from data numbers, its pedestal read. The pedestals of the
    // bias and the dark are subtracted in the arithmetic of every sample; those of the flat and
    // the flat-dark here.
    const ExecutionContext quiet = detail::reading_context(context);
    // Whether the dark is on the scale of another bit depth than the lights.
    const auto measure_bit_depth_step = [&](const Image& dark, double pedestal,
                                            const ExecutionContext& reading) {
        // By the headers alone: the lights of the settings of the dark first, then those of
        // uncertain ones.
        std::vector<std::filesystem::path> lights;
        std::vector<std::filesystem::path> uncertain;
        for (const std::filesystem::path& path : options_.scale_lights) {
            if (lights.size() == most_scale_lights) {
                break;
            }
            try {
                const SettingsMatch match =
                    settings_match(dark.metadata(), options_.io.inspect(path).metadata);
                if (match == SettingsMatch::same) {
                    lights.push_back(path);
                } else if (match == SettingsMatch::uncertain &&
                           uncertain.size() < most_scale_lights) {
                    uncertain.push_back(path);
                }
            } catch (const ImageIoError&) {
                continue; // Reported with its frame.
            }
        }
        lights.insert(lights.end(), uncertain.begin(), uncertain.end());
        BitDepthCheck check(dark, pedestal, reading);
        for (const std::filesystem::path& path : lights) {
            try {
                const ImageFileInfo info = options_.io.inspect(path);
                Image light = options_.io.load(path, reading);
                if (const double factor = data_number_factor(light, &info, reading);
                    factor != 1.0) {
                    multiply(light, factor);
                }
                if (check.look_at(light, input_pedestal_of(light.metadata(), options_).samples)) {
                    break;
                }
            } catch (const ImageIoError&) {
                continue; // Reported with its frame.
            }
        }
        return check.step();
    };
    // The factor the dark was taken to the scale of the lights with.
    double dark_step = 1.0;
    const auto load = [&](const std::optional<std::filesystem::path>& path, const char* kind,
                          double* pedestal, std::optional<CfaPattern>* pattern,
                          std::optional<Image>& target) {
        if (!path) {
            return;
        }
        const ImageFileInfo info = options_.io.inspect(*path);
        // Samples that cannot be what the file declares, said before anything else of it.
        ExecutionContext file_reading = quiet;
        file_reading.cautions = [&](std::string_view caution) {
            warnings_.push_back(std::string("the ") + kind + " " + std::string(caution));
        };
        Image image = options_.io.load(*path, file_reading);
        detail::check_master_overscan(image, options_.overscan);
        const std::string name = std::string("the ") + kind + " " + detail::path_text(*path);
        std::vector<std::string> notes;
        if (options_.detect_data_numbers) {
            // A flat has a level of its own; its median shows the unit.
            const double factor = std::string_view(kind) == "master flat"
                                      ? data_number_factor(image, &info, quiet)
                                      : dark_level_factor(image, &info, quiet);
            check_range(image, factor, name, quiet);
            if (factor != 1.0) {
                multiply(image, factor);
                warnings_.push_back(name + " was in data numbers; its samples were multiplied by " +
                                    detail::number_text(factor));
                notes.push_back("in data numbers, multiplied by " + detail::number_text(factor));
            }
        }
        if (const auto order = options_.io.row_orders.find(*path);
            order != options_.io.row_orders.end() && order->second == RowOrder::bottom_up) {
            notes.emplace_back("rows read from the bottom up");
        }
        PedestalReading reading = input_pedestal_of(image.metadata(), options_);
        if (options_.detect_data_numbers && !options_.scale_lights.empty() &&
            std::string_view(kind) == "master dark") {
            if (const auto step = measure_bit_depth_step(image, reading.samples, quiet)) {
                const std::string measured = "for the same exposure its hot pixels are " +
                                             three_digits_text(step->strength.ratio) + " +- " +
                                             error_text(step->strength.error) +
                                             " times as strong in the lights";
                if (step->certain) {
                    dark_step = step->factor;
                    multiply(image, step->factor);
                    reading.samples *= step->factor;
                    warnings_.push_back(name + " is on the scale of another bit depth, as " +
                                        measured + "; its samples were multiplied by " +
                                        detail::number_text(step->factor));
                    notes.push_back("on the scale of another bit depth, multiplied by " +
                                    detail::number_text(step->factor));
                } else {
                    warnings_.push_back(name + " may be on the scale of another bit depth, as " +
                                        measured +
                                        "; it is subtracted as it is, because that is certain only "
                                        "with the same exposure, "
                                        "temperature and gain in both headers and a dark that then "
                                        "lies no higher than the "
                                        "lights");
                }
            }
        }
        if (reading.samples != 0.0) {
            notes.push_back("input pedestal " + pedestal_text(reading) + " subtracted");
        }
        // Overscan: a master of the raw size is corrected and cropped (its pedestal taken off
        // first); one of the image rectangle's size was corrected when it was made.
        std::optional<CfaPattern> raw_pattern;
        if (pattern != nullptr) {
            raw_pattern =
                read_cfa_pattern(image.metadata(), image.channels(), image.height(), &info).pattern;
        }
        double kept_pedestal = reading.samples;
        const bool camera_raw = info.format == FileFormat::raw;
        if (options_.overscan && raw_pattern) {
            raw_pattern = overscan_corrected_pattern(*options_.overscan, image.width(),
                                                     image.height(), *raw_pattern, camera_raw);
        }
        if (options_.overscan && !overscan_done(*options_.overscan, image, camera_raw)) {
            std::vector<std::vector<double>> medians;
            image = apply_overscan(image, *options_.overscan, 1.0, reading.samples, name, medians);
            kept_pedestal = 0.0;
            notes.push_back("overscan subtracted (" + medians_text(medians) + "), cropped to " +
                            rectangle_text(options_.overscan->image));
        }
        if (pedestal != nullptr) {
            *pedestal = kept_pedestal;
        } else if (kept_pedestal != 0.0) {
            add_to_samples(image, -kept_pedestal);
        }
        for (const std::string& note : notes) {
            master_history_.push_back(std::string(kind) + " " + file_name(*path) + ": " + note);
        }
        if (pattern != nullptr) {
            *pattern = raw_pattern;
        }
        target = std::move(image);
    };
    load(options_.master_bias, "master bias", &bias_pedestal_, &bias_pattern_, bias_);
    load(options_.master_dark, "master dark", &dark_pedestal_, &dark_pattern_, dark_);
    load(options_.master_flat, "master flat", nullptr, &flat_pattern_, flat_);
    if (dark_step != 1.0 && bias_) {
        // A bias of the same program is on the same scale. Its level tells where the dark contains
        // the bias: it then lies no higher than the dark, and by less than half a step below it, as
        // the dark was before or as it is now. A dark without its bias tells nothing of it.
        const std::string name = "the master bias " + detail::path_text(*options_.master_bias);
        const double half_step = std::sqrt(std::max(dark_step, 1.0 / dark_step));
        const double level = median_of(*bias_) - bias_pedestal_;
        const double now = median_of(*dark_) - dark_pedestal_;
        const auto on_scale_of = [&](double dark_level) {
            return options_.dark_includes_bias && level > 0.0 &&
                   level <= bias_above_dark * dark_level && dark_level < half_step * level;
        };
        if (on_scale_of(now / dark_step)) {
            multiply(*bias_, dark_step);
            bias_pedestal_ *= dark_step;
            warnings_.push_back(name +
                                " is on the scale on which the master dark was; its samples "
                                "were multiplied by " +
                                detail::number_text(dark_step) + " too");
            master_history_.push_back("master bias " + file_name(*options_.master_bias) +
                                      ": on the scale of the master dark, multiplied by " +
                                      detail::number_text(dark_step));
        } else if (!on_scale_of(now)) {
            warnings_.push_back(name + " is taken as it is: its level does not tell whether it is "
                                       "on the scale on which the master dark was");
        }
    }
    std::optional<Image> flat_dark;
    load(options_.master_flat_dark, "master flat-dark", nullptr, nullptr, flat_dark);
    if (options_.defect_map) {
        defect_map_ = options_.io.load(*options_.defect_map, quiet);
    }

    // All masters have the size of the first one.
    const std::array<std::pair<const std::optional<Image>*, const char*>, 4> masters{{
        {&bias_, "master bias"},
        {&dark_, "master dark"},
        {&flat_, "master flat"},
        {&flat_dark, "master flat-dark"},
    }};
    const Image* first = nullptr;
    std::string first_name;
    for (const auto& [master, name] : masters) {
        if (!*master) {
            continue;
        }
        const Image& image = **master;
        if (first == nullptr) {
            first = &image;
            first_name = name;
        } else if (image.width() != first->width() || image.height() != first->height() ||
                   image.channels() != first->channels()) {
            throw ProcessError(
                std::string("the ") + name + " is " +
                detail::size_text(image.width(), image.height(), image.channels()) + ", but the " +
                first_name + " is " +
                detail::size_text(first->width(), first->height(), first->channels()));
        }
    }
    if (defect_map_) {
        const Image& map = *defect_map_;
        if (first != nullptr && (map.width() != first->width() || map.height() != first->height() ||
                                 (map.channels() != 1 && map.channels() != first->channels()))) {
            throw ProcessError(
                "the defect map is " +
                detail::size_text(map.width(), map.height(), map.channels()) + ", but the " +
                first_name + " is " +
                detail::size_text(first->width(), first->height(), first->channels()) +
                "; a map needs the masters' size and one channel or theirs");
        }
        // A sensor has some defects in ten thousand pixels; a map that marks far more was
        // probably made with limits too low, or from a frame that is not a dark.
        for (std::size_t c = 0; c < map.channels(); ++c) {
            const auto plane = map.plane(c);
            const auto marked = static_cast<std::uint64_t>(std::count_if(
                plane.begin(), plane.end(), [](float sample) { return sample >= 0.25F; }));
            if (static_cast<double>(marked) > 0.01 * static_cast<double>(plane.size())) {
                warnings_.push_back(
                    "the defect map " + detail::path_text(*options_.defect_map) + " marks " +
                    detail::number_text(100.0 * static_cast<double>(marked) /
                                        static_cast<double>(plane.size())) +
                    " % of the pixels" +
                    (map.channels() == 1 ? std::string() : " of channel " + std::to_string(c + 1)) +
                    "; is it a defect map?");
            }
        }
    }

    if (options_.cosmetic_correction) {
        prepare_cosmetic_correction(first, quiet);
    }

    if (flat_ && flat_dark) {
        // The flat minus the flat-dark, each sample in double precision and rounded once.
        const auto flat_samples = flat_->samples();
        const auto dark_samples = flat_dark->samples();
        for (std::size_t i = 0; i < flat_samples.size(); ++i) {
            flat_samples[i] = static_cast<float>(static_cast<double>(flat_samples[i]) -
                                                 static_cast<double>(dark_samples[i]));
        }
        if (history_contains(flat_->metadata(), "subtracted from every frame")) {
            warnings_.emplace_back("the master flat had a master subtracted from its frames when "
                                   "it was made, and the master flat-dark is subtracted again");
        }
        master_history_.push_back("master flat " + file_name(*options_.master_flat) +
                                  ": master flat-dark " + file_name(*options_.master_flat_dark) +
                                  " subtracted");
    }

    if (flat_) {
        normalisation_ = options_.flat_normalisation;
        if (normalisation_ == FlatNormalisation::automatic) {
            if (flat_->channels() != 1) {
                normalisation_ = FlatNormalisation::per_channel;
            } else if (flat_pattern_) {
                normalisation_ = FlatNormalisation::per_cfa_colour;
            } else if (has_keyword(flat_->metadata(), "BAYERPAT")) {
                normalisation_ = FlatNormalisation::per_cfa_site;
            } else {
                normalisation_ = FlatNormalisation::per_channel;
            }
        }
        if ((normalisation_ == FlatNormalisation::per_cfa_site ||
             normalisation_ == FlatNormalisation::per_cfa_colour) &&
            (flat_->channels() != 1 || flat_->width() < 2 || flat_->height() < 2)) {
            throw ProcessError(
                "normalising the flat per CFA site or colour needs a single-channel flat of "
                "at least 2 x 2 pixels, but the master flat is " +
                detail::size_text(flat_->width(), flat_->height(), flat_->channels()));
        }
        if (normalisation_ == FlatNormalisation::per_cfa_colour && !flat_pattern_) {
            throw ProcessError("normalising the flat per CFA colour needs its Bayer pattern "
                               "(BAYERPAT, or the colour filter array of an XISF file), but the "
                               "master flat " +
                               detail::path_text(*options_.master_flat) + " records none");
        }
        flat_means_ = means_of_flat(*flat_, normalisation_, flat_pattern_, options_.flat_trim);
        for (const double mean : flat_means_) {
            if (!(mean > 0.0)) {
                throw ProcessError("the master flat " + detail::path_text(*options_.master_flat) +
                                   " has the mean " + detail::number_text(mean) +
                                   " (in a channel or CFA site); it must be above 0");
            }
        }
        // The mean each sample's flat is divided by, which depends on the channel and the place
        // of the sample in the 2 x 2 cell only: per channel, row parity and column parity.
        flat_row_means_.resize(flat_->channels());
        for (std::size_t c = 0; c < flat_->channels(); ++c) {
            for (std::size_t place = 0; place < 4; ++place) {
                std::size_t group = c;
                if (normalisation_ == FlatNormalisation::per_cfa_site) {
                    group = place;
                } else if (normalisation_ == FlatNormalisation::per_cfa_colour) {
                    group = flat_pattern_->colour_index(place);
                }
                flat_row_means_[c][place] = flat_means_[group];
            }
        }
    }

    // The medians decide where the header of the dark did not: a dark whose level lies above
    // half the bias's holds it.
    if (options_.detect_dark_bias && dark_ && bias_ && dark_evidence_ == DarkBiasEvidence::given) {
        const double bias_level = median_of(*bias_) - bias_pedestal_;
        if (bias_level > 0.0) {
            options_.dark_includes_bias = median_of(*dark_) - dark_pedestal_ > 0.5 * bias_level;
            dark_evidence_ = DarkBiasEvidence::medians;
        }
    }

    // Automatic measures the factor for every light, also where it does not apply it.
    optimisable_ = dark_ &&
                   (options_.dark_scaling == DarkScaling::optimise ||
                    options_.dark_scaling == DarkScaling::automatic) &&
                   (!options_.dark_includes_bias || bias_);
    scaled_dark_ = dark_ && (by_exposure || optimisable_);
    if (optimisable_) {
        prepare_optimisation();
    }

    if (bias_ && dark_ && options_.dark_includes_bias && !scaled_dark_) {
        warnings_.emplace_back("the master bias is not used: the master dark contains the bias "
                               "and is subtracted as it is");
    }
    if (dark_ && !options_.dark_includes_bias && !bias_) {
        warnings_.emplace_back("the master dark does not contain the bias and there is no master "
                               "bias: the bias stays in the results");
    }
    if (flat_ && !bias_ && !dark_) {
        warnings_.emplace_back("there is neither a master bias nor a master dark: the flat "
                               "divides the bias with the light, which leaves the vignetting "
                               "partly in the results");
    }
    // Only where the lights lose their bias: where it stays in them, the warnings above say so. A
    // pedestal given for every input and an overscan correction here take a level off the flat.
    const bool flat_level_taken =
        flat_dark || options_.overscan ||
        (options_.input_pedestal == InputPedestal::literal && options_.input_pedestal_value > 0.0);
    if (flat_ && !flat_level_taken && (bias_ || (dark_ && options_.dark_includes_bias)) &&
        combined_with_bias(flat_->metadata())) {
        warnings_.emplace_back("the HISTORY of the master flat says that nothing was subtracted "
                               "from its frames when it was made, and there is no master "
                               "flat-dark: the flat still holds its bias and corrects the "
                               "vignetting too little");
    }

    // The bias subtracted twice: a dark that lost its bias already but is taken as containing
    // it, or one that holds it but is taken as dark current only.
    if (bias_) {
        bias_median_ = median_of(*bias_) - bias_pedestal_;
    }
    if (bias_ && dark_ && bias_median_ > 0.0) {
        const double dark_median = median_of(*dark_) - dark_pedestal_;
        const std::string medians = " (median " + detail::number_text(dark_median) + " against " +
                                    detail::number_text(bias_median_) + " of the master bias)";
        if (options_.dark_includes_bias && dark_median - bias_median_ < -0.5 * bias_median_) {
            // Taken as containing the bias, the dark adds back the bias (times the dark's scale).
            warnings_.push_back("the master dark seems to hold no bias" + medians +
                                (scaled_dark_
                                     ? ": taken as containing it, part of the bias stays in the "
                                       "results"
                                     : ": taken as containing it, the bias stays in the results"));
        }
        if (!options_.dark_includes_bias && dark_median > 0.5 * bias_median_) {
            warnings_.push_back("the master dark seems to contain the bias" + medians +
                                ": taken as dark current only, the bias is subtracted twice");
        }
    }
    if (dark_ && options_.dark_includes_bias && scaled_dark_ &&
        (history_contains(dark_->metadata(), "subtracted master bias") ||
         history_contains(dark_->metadata(), "subtracted from every frame"))) {
        warnings_.emplace_back("the HISTORY of the master dark says a master was subtracted from "
                               "it when it was made; taken as containing the bias, the bias may "
                               "be subtracted twice");
    }

    // Masters of other CFA patterns than the flat's.
    const std::array<std::pair<const std::optional<CfaPattern>*, const char*>, 2> others{{
        {&bias_pattern_, "master bias"},
        {&dark_pattern_, "master dark"},
    }};
    for (const auto& [pattern, name] : others) {
        if (flat_pattern_ && *pattern && **pattern != *flat_pattern_) {
            warnings_.push_back(std::string("the CFA pattern of the ") + name + " (" +
                                (*pattern)->text() + ") differs from that of the master flat (" +
                                flat_pattern_->text() + ")");
        }
    }
}

void CalibrationMasters::prepare_cosmetic_correction(const Image* first,
                                                     const ExecutionContext& context) {
    const CosmeticCorrectionOptions& cosmetic = *options_.cosmetic_correction;
    if (!cosmetic.master_dark && !cosmetic.defect_map && !cosmetic.defect_list) {
        cosmetic_sources_ = CosmeticDefects{};
        return;
    }
    // The calibration's own master dark is taken as it was loaded for the calibration.
    const auto same_file = [](const std::filesystem::path& a, const std::filesystem::path& b) {
        std::error_code error;
        if (std::filesystem::exists(a, error) && std::filesystem::exists(b, error)) {
            const bool equivalent = std::filesystem::equivalent(a, b, error);
            if (!error) {
                return equivalent;
            }
        }
        return std::filesystem::absolute(a, error).lexically_normal() ==
               std::filesystem::absolute(b, error).lexically_normal();
    };
    const Image* own_dark = cosmetic.master_dark && dark_ && options_.master_dark &&
                                    same_file(*cosmetic.master_dark, *options_.master_dark)
                                ? &*dark_
                                : nullptr;
    // The size of the calibrated frames: that of the masters, else that of a source.
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t channels = 0;
    if (first != nullptr) {
        width = first->width();
        height = first->height();
        channels = first->channels();
    } else {
        for (const auto* source : {&cosmetic.master_dark, &cosmetic.defect_map}) {
            if (*source) {
                ImageFileInfo info;
                try {
                    info = cosmetic.io.inspect(**source);
                } catch (const ImageIoError& error) {
                    throw ProcessError("cannot read " + detail::path_text(**source) + ": " +
                                       error.what());
                }
                width = info.width;
                height = info.height;
                channels = info.channels;
                break;
            }
        }
        if (width == 0) {
            throw ProcessError("the defect list of the cosmetic correction needs a master, or a "
                               "master dark or defect map of the lights' size, to give the size "
                               "of the frames");
        }
    }
    CosmeticDefects sources =
        cosmetic_defects(cosmetic, width, height, channels, context, own_dark);
    cosmetic_map_ = std::move(sources.map);
    sources.map = Image();
    for (const std::string& warning : sources.warnings) {
        warnings_.push_back("cosmetic correction: " + warning);
    }
    cosmetic_sources_ = std::move(sources);
}

void CalibrationMasters::prepare_optimisation() {
    const Image& dark = *dark_;
    const std::size_t width = dark.width();
    const std::size_t height = dark.height();
    const std::size_t plane = width * height;
    const std::size_t side = options_.dark_optimisation_window;
    const std::size_t window_width = side == 0 ? width : std::min(side, width);
    const std::size_t window_height = side == 0 ? height : std::min(side, height);
    const std::size_t left = (width - window_width) / 2;
    const std::size_t top = (height - window_height) / 2;
    const bool minus_bias = options_.dark_includes_bias;
    const auto current_at = [&](std::size_t c, std::size_t i) {
        double value = static_cast<double>(dark.plane(c)[i]) - dark_pedestal_;
        if (minus_bias) {
            value -= static_cast<double>(bias_->plane(c)[i]) - bias_pedestal_;
        }
        return value;
    };
    // The samples of strong dark current, over the whole frame (the neighbours may lie outside
    // the window), and those of them within the window.
    std::vector<bool> strong(dark.sample_count(), false);
    std::vector<std::size_t> selected;
    for (std::size_t c = 0; c < dark.channels(); ++c) {
        std::vector<double> values;
        values.reserve(window_width * window_height);
        for (std::size_t y = top; y < top + window_height; ++y) {
            for (std::size_t x = left; x < left + window_width; ++x) {
                const double value = current_at(c, y * width + x);
                if (std::isfinite(value)) {
                    values.push_back(value);
                }
            }
        }
        const double centre = values.empty() ? 0.0 : middle_value(values);
        for (double& value : values) {
            value = std::abs(value - centre);
        }
        const double spread = values.empty() ? 0.0 : 1.482602218505602 * middle_value(values);
        const double limit = centre + options_.dark_optimisation_threshold * spread;
        for (std::size_t i = 0; i < plane; ++i) {
            const double value = current_at(c, i);
            if (std::isfinite(value) && value > limit) {
                strong[c * plane + i] = true;
            }
        }
        for (std::size_t y = top; y < top + window_height; ++y) {
            for (std::size_t x = left; x < left + window_width; ++x) {
                if (strong[c * plane + y * width + x]) {
                    selected.push_back(c * plane + y * width + x);
                }
            }
        }
    }

    // The samples measured against the neighbours step pixels away.
    const auto measure = [&](std::size_t chosen_step) {
        OptimisationSamples result;
        result.step = chosen_step;
        result.selected = selected.size();
        // Each with the median of its neighbours of weak dark current: the dark current's
        // residual.
        struct Measured {
            double residual;
            std::size_t index;
            std::uint8_t neighbours;
        };
        std::vector<Measured> measured;
        const auto step = static_cast<std::ptrdiff_t>(chosen_step);
        for (const std::size_t index : selected) {
            const std::size_t c = index / plane;
            const std::size_t i = index % plane;
            const auto x = static_cast<std::ptrdiff_t>(i % width);
            const auto y = static_cast<std::ptrdiff_t>(i / width);
            std::array<double, 8> values{};
            std::size_t count = 0;
            std::uint8_t bits = 0;
            for (std::size_t b = 0; b < ring_offsets.size(); ++b) {
                const std::ptrdiff_t nx = x + ring_offsets[b][0] * step;
                const std::ptrdiff_t ny = y + ring_offsets[b][1] * step;
                if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(width) ||
                    ny >= static_cast<std::ptrdiff_t>(height)) {
                    continue;
                }
                const std::size_t j =
                    static_cast<std::size_t>(ny) * width + static_cast<std::size_t>(nx);
                const double value = current_at(c, j);
                if (strong[c * plane + j] || !std::isfinite(value)) {
                    continue;
                }
                values[count++] = value;
                bits = static_cast<std::uint8_t>(bits | (1U << b));
            }
            if (count >= fewest_optimisation_neighbours) {
                measured.push_back(
                    {current_at(c, i) - middle_value(std::span(values.data(), count)), index,
                     bits});
            }
        }
        if (measured.size() >= fewest_optimisation_samples) {
            result.samples.reserve(measured.size());
            result.current.reserve(measured.size());
            result.neighbours.reserve(measured.size());
            for (const Measured& sample : measured) {
                result.samples.push_back(sample.index);
                result.current.push_back(sample.residual);
                result.neighbours.push_back(sample.neighbours);
            }
            return result;
        }

        // Too few pixels of strong dark current to measure: all of the window, as they are.
        for (std::size_t c = 0; c < dark.channels(); ++c) {
            for (std::size_t y = top; y < top + window_height; ++y) {
                for (std::size_t x = left; x < left + window_width; ++x) {
                    const std::size_t i = y * width + x;
                    const double value = current_at(c, i);
                    if (std::isfinite(value)) {
                        result.samples.push_back(c * plane + i);
                        result.current.push_back(value);
                    }
                }
            }
        }
        double sum = 0.0;
        for (const double value : result.current) {
            sum += value;
        }
        result.mean =
            result.current.empty() ? 0.0 : sum / static_cast<double>(result.current.size());
        double squares = 0.0;
        for (const double value : result.current) {
            squares += (value - result.mean) * (value - result.mean);
        }
        result.squares = squares;
        return result;
    };
    // A master of one channel that records a CFA pattern: the neighbours of the same colour, 2
    // pixels away. Where none records one, a light may: the same for it as well, unless both
    // take every sample of the window, which needs no neighbours.
    const bool mosaic = dark.channels() == 1;
    const bool recorded = dark_pattern_ || flat_pattern_ || bias_pattern_;
    optimisation_ = measure(mosaic && recorded ? 2 : 1);
    if (mosaic && !recorded) {
        OptimisationSamples same_colour = measure(2);
        if (!same_colour.neighbours.empty() || !optimisation_.neighbours.empty()) {
            same_colour_optimisation_ = std::move(same_colour);
        }
    }
}

CalibrationMasters::DarkScaleFit
CalibrationMasters::optimised_dark_scale(const OptimisationSamples& chosen, const Image& light,
                                         double scale, double offset,
                                         const ExecutionContext& context) const {
    // light - bias against the dark current, before the flat divides the light: where the dark
    // is subtracted.
    const std::size_t width = light.width();
    const std::size_t plane_size = light.width() * light.height();
    const auto samples = light.samples();
    const auto light_at = [&](std::size_t index) {
        double value = static_cast<double>(samples[index]) * scale - offset;
        if (bias_) {
            const std::size_t c = index / plane_size;
            value -= static_cast<double>(bias_->plane(c)[index % plane_size]) - bias_pedestal_;
        }
        return value;
    };
    DarkScaleFit fit;
    // A fit without enough support has no error: too few usable samples, or too little spread
    // of the dark current among them.
    const auto unsupported = [&fit](DarkScaleSupport support) {
        fit.support = support;
        fit.error = std::numeric_limits<double>::quiet_NaN();
        return fit;
    };
    if (chosen.neighbours.empty()) {
        // All samples of the window: the least-squares slope with an intercept, constant
        // offsets cancel in it.
        if (!(chosen.squares > 0.0)) {
            for (const std::size_t index : chosen.samples) {
                fit.usable += std::isfinite(light_at(index)) ? 1U : 0U;
            }
            return unsupported(DarkScaleSupport::little_spread);
        }
        std::vector<double> current;
        std::vector<double> values;
        current.reserve(chosen.samples.size());
        values.reserve(chosen.samples.size());
        for (std::size_t n = 0; n < chosen.samples.size(); ++n) {
            const double value = light_at(chosen.samples[n]);
            if (std::isfinite(value)) {
                current.push_back(chosen.current[n]);
                values.push_back(value);
            }
        }
        fit.usable = current.size();
        const LineFit line = current.size() == chosen.samples.size()
                                 ? line_fit(current, values, chosen.mean, chosen.squares)
                                 : line_fit(current, values);
        if (line.count >= 2 && !(line.squares > 0.0)) {
            return unsupported(DarkScaleSupport::little_spread);
        }
        if (line.count < 2) {
            return unsupported(DarkScaleSupport::few_samples);
        }
        fit.factor = std::max(0.0, line.slope);
        fit.error = line.error;
        fit.kept = line.count;
        if (line.single) {
            return unsupported(DarkScaleSupport::little_spread);
        }
        if (!std::isfinite(line.error)) {
            return unsupported(DarkScaleSupport::few_samples);
        }
        return fit;
    }

    // The residual of the light at each sample: less the median of the neighbours the dark
    // current was measured against, so that sky, gradient, nebula and vignetting drop out; and
    // the range of those neighbours, which a star widens.
    const std::size_t count = chosen.samples.size();
    const auto step = static_cast<std::ptrdiff_t>(chosen.step);
    std::vector<double> residuals(count);
    std::vector<double> ranges(count);
    ExecutionContext quiet = context;
    quiet.progress = {};
    detail::parallel_for(count, 4096, quiet, [&](std::size_t begin, std::size_t end) {
        for (std::size_t n = begin; n < end; ++n) {
            const std::size_t index = chosen.samples[n];
            const std::size_t c = index / plane_size;
            const std::size_t i = index % plane_size;
            const auto x = static_cast<std::ptrdiff_t>(i % width);
            const auto y = static_cast<std::ptrdiff_t>(i / width);
            const double centre = light_at(index);
            std::array<double, 8> values{};
            std::size_t used = 0;
            bool finite = std::isfinite(centre);
            for (std::size_t b = 0; b < ring_offsets.size() && finite; ++b) {
                if ((chosen.neighbours[n] & (1U << b)) == 0) {
                    continue;
                }
                const std::ptrdiff_t j =
                    (y + ring_offsets[b][1] * step) * static_cast<std::ptrdiff_t>(width) + x +
                    ring_offsets[b][0] * step;
                const double value = light_at(c * plane_size + static_cast<std::size_t>(j));
                finite = std::isfinite(value);
                values[used++] = value;
            }
            if (!finite) {
                residuals[n] = std::numeric_limits<double>::quiet_NaN();
                ranges[n] = residuals[n];
                continue;
            }
            const auto [lowest, highest] = std::minmax_element(
                values.begin(), values.begin() + static_cast<std::ptrdiff_t>(used));
            ranges[n] = *highest - *lowest;
            residuals[n] = centre - middle_value(std::span(values.data(), used));
        }
    });

    // Stars left out: neighbours that spread more widely than optimisation_star_range times as
    // at the typical sample; all samples if too few remain.
    std::vector<double> scratch;
    scratch.reserve(count);
    for (std::size_t n = 0; n < count; ++n) {
        if (std::isfinite(residuals[n])) {
            scratch.push_back(ranges[n]);
        }
    }
    if (scratch.size() < 3) {
        fit.usable = scratch.size();
        return unsupported(DarkScaleSupport::few_samples);
    }
    const double typical_range = middle_value(scratch);
    std::vector<double> current;
    std::vector<double> values;
    current.reserve(count);
    values.reserve(count);
    for (const bool cut : {true, false}) {
        current.clear();
        values.clear();
        for (std::size_t n = 0; n < count; ++n) {
            if (std::isfinite(residuals[n]) &&
                (!cut || ranges[n] <= optimisation_star_range * typical_range)) {
                current.push_back(chosen.current[n]);
                values.push_back(residuals[n]);
            }
        }
        if (current.size() >= fewest_optimisation_samples) {
            break;
        }
    }
    const std::size_t measured = current.size();
    fit.usable = measured;
    // Freed, so that the fit holds no more than optimisation_frame_size counts.
    std::vector<double>().swap(residuals);
    std::vector<double>().swap(ranges);

    // A resistant start: the weighted median of the slopes from the medians of both to each
    // sample, weighted by the sample's distance from the median dark current, so that the
    // strong dark current decides and a minority of outliers does not; no sample's weight above
    // largest_slope_share of the sum, so that neither do a few samples of much stronger dark
    // current. Then least squares without the residuals beyond optimisation_rejection robust
    // standard deviations of the line, until none changes.
    scratch.assign(current.begin(), current.end());
    const double current_median = middle_value(scratch);
    scratch.assign(values.begin(), values.end());
    const double value_median = middle_value(scratch);
    std::vector<WeightedSlope> slopes;
    slopes.reserve(measured);
    for (std::size_t n = 0; n < measured; ++n) {
        const double distance = current[n] - current_median;
        if (distance != 0.0) {
            slopes.push_back({(values[n] - value_median) / distance, std::abs(distance), n});
        }
    }
    // The samples that give a slope are those whose dark current differs from the median: with
    // fewer than fewest_varying_samples no sample can be held to largest_slope_share. Too few
    // usable samples, unless the dark current varies at at most one of them (no spread but
    // that one sample's).
    const std::size_t varying = slopes.size();
    std::optional<DarkScaleSupport> support;
    if (varying <= 1 || (measured >= fewest_varying_samples && varying < fewest_varying_samples)) {
        support = DarkScaleSupport::little_spread;
    } else if (measured < fewest_varying_samples) {
        support = DarkScaleSupport::few_samples;
    }
    std::vector<char> kept(measured, 1);
    LineFit line;
    if (!slopes.empty()) {
        cap_weights(slopes, largest_slope_share);
        line.slope = weighted_median(slopes);
        std::vector<WeightedSlope>().swap(slopes);
        scratch.resize(measured);
        for (std::size_t n = 0; n < measured; ++n) {
            scratch[n] = values[n] - line.slope * current[n];
        }
        line.intercept = middle_value(scratch);
        std::vector<char> next(measured);
        std::vector<double> kept_current;
        std::vector<double> kept_values;
        kept_current.reserve(measured);
        kept_values.reserve(measured);
        for (int pass = 0; pass < 50; ++pass) {
            scratch.resize(measured);
            for (std::size_t n = 0; n < measured; ++n) {
                scratch[n] = values[n] - line.intercept - line.slope * current[n];
            }
            const double centre = middle_value(scratch);
            for (std::size_t n = 0; n < measured; ++n) {
                scratch[n] =
                    std::abs(values[n] - line.intercept - line.slope * current[n] - centre);
            }
            const double limit = optimisation_rejection * 1.482602218505602 * middle_value(scratch);
            for (std::size_t n = 0; n < measured; ++n) {
                next[n] =
                    std::abs(values[n] - line.intercept - line.slope * current[n]) <= limit ? 1 : 0;
            }
            if (pass > 0 && next == kept) {
                break;
            }
            kept_current.clear();
            kept_values.clear();
            for (std::size_t n = 0; n < measured; ++n) {
                if (next[n] != 0) {
                    kept_current.push_back(current[n]);
                    kept_values.push_back(values[n]);
                }
            }
            const LineFit refit = line_fit(kept_current, kept_values);
            if (refit.count < 3 || !(refit.squares > 0.0)) {
                break;
            }
            line = refit;
            kept = next;
        }
    }
    if (line.count == 0) {
        // No spread of the dark current to fit, or nothing left after the first rejection:
        // least squares over all.
        line = line_fit(current, values);
        if (line.count < 2 || !(line.squares > 0.0)) {
            return unsupported(support.value_or(DarkScaleSupport::little_spread));
        }
    }
    fit.factor = std::max(0.0, line.slope);
    fit.error = line.error;
    fit.kept = line.count;
    if (!support && line.single) {
        support = DarkScaleSupport::little_spread;
    }
    if (!support && !std::isfinite(line.error)) {
        support = DarkScaleSupport::few_samples;
    }
    return support ? unsupported(*support) : fit;
}

void CalibrationMasters::add_series(const SeriesDefects& series) {
    series_ = series.report;
    if (series.map.empty()) {
        return;
    }
    if (options_.cosmetic_correction) {
        add_series_defects(cosmetic_map_, series.map);
        return;
    }
    // The defect map's marks with the series': a map of one channel for every channel.
    Image merged(series.map.width(), series.map.height(), series.map.channels());
    if (defect_map_ && defect_map_->width() == merged.width() &&
        defect_map_->height() == merged.height()) {
        for (std::size_t c = 0; c < merged.channels(); ++c) {
            const auto from = defect_map_->plane(defect_map_->channels() == 1 ? 0 : c);
            std::copy(from.begin(), from.end(), merged.plane(c).begin());
        }
    }
    add_series_defects(merged, series.map);
    series_map_ = std::move(merged);
}

std::size_t CalibrationMasters::memory_size() const noexcept {
    std::size_t bytes = 0;
    for (const auto* master : {&bias_, &dark_, &flat_, &defect_map_}) {
        if (*master) {
            bytes += (*master)->sample_count() * sizeof(float);
        }
    }
    const auto samples_size = [](const OptimisationSamples& samples) {
        return samples.samples.capacity() * sizeof(std::size_t) +
               samples.current.capacity() * sizeof(double) + samples.neighbours.capacity();
    };
    return bytes + (cosmetic_map_.sample_count() + series_map_.sample_count()) * sizeof(float) +
           samples_size(optimisation_) +
           (same_colour_optimisation_ ? samples_size(*same_colour_optimisation_) : 0);
}

std::size_t CalibrationMasters::optimisation_frame_size() const noexcept {
    // The light's values and the dark current at the samples; with the neighbours, the most
    // optimised_dark_scale holds at once: while the weights of the start are capped, the working
    // copy, the dark current and the light's residuals at the samples, the slopes, the copy of
    // their weights that the cap sorts and the marks (58 bytes a sample on 64-bit builds; before
    // it the residuals and the ranges of the neighbours make 5 doubles, during the refits, with
    // the slopes freed, 5 doubles and 2 marks). The larger of the two sets of samples where there
    // are two.
    const auto frame_size = [](const OptimisationSamples& samples) {
        return samples.samples.size() *
               (samples.neighbours.empty()
                    ? 2 * sizeof(double)
                    : 4 * sizeof(double) + sizeof(WeightedSlope) + 2 * sizeof(char));
    };
    return std::max(frame_size(optimisation_),
                    same_colour_optimisation_ ? frame_size(*same_colour_optimisation_) : 0);
}

std::size_t CalibrationMasters::frame_size() const noexcept {
    for (const auto* master : {&bias_, &dark_, &flat_}) {
        if (*master) {
            return (*master)->sample_count() * sizeof(float);
        }
    }
    return 0;
}

FrameCalibration CalibrationMasters::calibrate(Image& light, std::string_view light_name,
                                               const ExecutionContext& context,
                                               const ImageFileInfo* file) const {
    return calibrate_frame(light, light_name, context, file, false);
}

FrameCalibration CalibrationMasters::calibrate_frame(
    Image& light, std::string_view light_name, const ExecutionContext& context,
    const ImageFileInfo* file, bool in_place, const std::function<unsigned()>& evaluation_threads,
    SeriesDefectFinder* series, const std::function<bool()>& may_join) const {
    const auto check_size = [&](const Image& frame) {
        const Image* reference = bias_ ? &*bias_ : dark_ ? &*dark_ : flat_ ? &*flat_ : nullptr;
        if (reference != nullptr &&
            (frame.width() != reference->width() || frame.height() != reference->height() ||
             frame.channels() != reference->channels())) {
            const char* name = bias_ ? "master bias" : dark_ ? "master dark" : "master flat";
            throw ProcessError(
                std::string(light_name) + " is " +
                detail::size_text(frame.width(), frame.height(), frame.channels()) +
                (&frame == &light ? "" : " after the overscan correction") + ", but the " + name +
                " is " +
                detail::size_text(reference->width(), reference->height(), reference->channels()));
        }
        if (defect_map_ &&
            (frame.width() != defect_map_->width() || frame.height() != defect_map_->height() ||
             (defect_map_->channels() != 1 && defect_map_->channels() != frame.channels()))) {
            throw ProcessError(std::string(light_name) + " is " +
                               detail::size_text(frame.width(), frame.height(), frame.channels()) +
                               ", but the defect map is " +
                               detail::size_text(defect_map_->width(), defect_map_->height(),
                                                 defect_map_->channels()));
        }
        if (!cosmetic_map_.empty() &&
            (frame.width() != cosmetic_map_.width() || frame.height() != cosmetic_map_.height() ||
             frame.channels() != cosmetic_map_.channels())) {
            throw ProcessError(std::string(light_name) + " is " +
                               detail::size_text(frame.width(), frame.height(), frame.channels()) +
                               ", but the defect sources of the cosmetic correction are " +
                               detail::size_text(cosmetic_map_.width(), cosmetic_map_.height(),
                                                 cosmetic_map_.channels()));
        }
    };
    const bool camera_raw = file != nullptr && file->format == FileFormat::raw;
    const bool crop = options_.overscan && !overscan_done(*options_.overscan, light, camera_raw);
    if (!crop) {
        check_size(light);
    }

    FrameCalibration report;
    const std::string subject(light_name);
    // One pass finds whether the light is empty, in data numbers or above the range.
    std::optional<LightScan> scan;
    if (options_.detect_data_numbers) {
        scan = scan_light(light, file, context);
    }
    if (options_.skip_empty_frames && (scan ? scan->empty : is_empty(light))) {
        report.empty = true;
        report.dark_scale = std::numeric_limits<double>::quiet_NaN();
        report.warnings.push_back(subject + ": the frame is empty (all its samples are 0 "
                                            "or none is finite) and is left out");
        return report;
    }

    // The light as an input: back from data numbers, its pedestal taken off.
    double light_scale = 1.0;
    if (scan) {
        light_scale = scan->factor;
        if (scan->above_range) {
            throw_above_range(subject, light_scale);
        }
        if (light_scale != 1.0) {
            report.warnings.push_back(subject +
                                      ": the frame was in data numbers; its samples were "
                                      "multiplied by " +
                                      detail::number_text(light_scale));
        }
    }
    report.data_number_scale = light_scale;
    const PedestalReading light_pedestal = input_pedestal_of(light.metadata(), options_);
    report.input_pedestal = light_pedestal.data_numbers;

    // The CFA pattern, against the masters'.
    CfaReading cfa = read_cfa_pattern(light.metadata(), light.channels(), light.height(), file);

    // Overscan: the light corrected and cut out, in units of the samples with its pedestal taken
    // off; the results are written over the cut-out samples.
    std::optional<Image> cropped;
    std::vector<std::vector<double>> overscan_medians;
    double sample_scale = light_scale;
    double sample_offset = light_pedestal.samples;
    if (crop) {
        cropped = apply_overscan(light, *options_.overscan, light_scale, light_pedestal.samples,
                                 subject, overscan_medians);
        check_size(*cropped);
        sample_scale = 1.0;
        sample_offset = 0.0;
        if (cfa.pattern) {
            cfa.pattern = overscan_corrected_pattern(*options_.overscan, light.width(),
                                                     light.height(), *cfa.pattern, camera_raw);
        }
    }
    Image& source = cropped ? *cropped : light;
    report.cfa_pattern = cfa.pattern;
    const std::array<std::pair<const std::optional<CfaPattern>*, const char*>, 3> patterns{{
        {&bias_pattern_, "master bias"},
        {&dark_pattern_, "master dark"},
        {&flat_pattern_, "master flat"},
    }};
    for (const auto& [pattern, name] : patterns) {
        if (cfa.pattern && *pattern && **pattern != *cfa.pattern) {
            report.warnings.push_back(subject + ": its CFA pattern (" + cfa.pattern->text() +
                                      ") differs from that of the " + name + " (" +
                                      (*pattern)->text() + ")");
        }
    }
    if (normalisation_ == FlatNormalisation::per_cfa_colour && !cfa.pattern) {
        report.warnings.push_back(subject + ": it records no CFA pattern; that of the master "
                                            "flat is taken for it");
    }

    const CosmeticCorrectionOptions* cosmetic =
        options_.cosmetic_correction ? &*options_.cosmetic_correction : nullptr;
    // The series' map stands in for the defect map without the cosmetic correction; within the
    // pass for the series the results are left unclipped, as before a defect correction.
    const bool correct_defects_too = defect_map_ || options_.detect_defects ||
                                     cosmetic != nullptr || !series_map_.empty() ||
                                     series != nullptr;
    const DefectNeighbours chosen_neighbours =
        cosmetic != nullptr ? cosmetic->neighbours : options_.defect_neighbours;
    const DefectNeighbours neighbours =
        chosen_neighbours == DefectNeighbours::automatic && cfa.pattern
            ? DefectNeighbours::cfa
            : resolve_defect_neighbours(chosen_neighbours, source);

    const detail::AcquisitionSettings settings = detail::acquisition_settings(light.metadata());
    const auto add_warnings = [&](const std::optional<Image>& master, const char* name,
                                  const detail::SettingsToCompare& which) {
        if (!master) {
            return;
        }
        for (std::string& remark :
             detail::compare_settings(settings, detail::acquisition_settings(master->metadata()),
                                      subject, std::string("the ") + name, which)) {
            report.warnings.push_back(std::move(remark));
        }
    };
    add_warnings(dark_, "master dark", {.exposure = !scaled_dark_});
    add_warnings(bias_, "master bias", {.exposure = false, .temperature = false});
    add_warnings(flat_, "master flat",
                 {.exposure = false, .temperature = false, .gain = false, .offset = false});
    if (dark_ && !scaled_dark_) {
        const auto dark_exposure = detail::acquisition_settings(dark_->metadata()).exposure;
        if (!settings.exposure || !dark_exposure) {
            report.warnings.push_back(
                subject + ": " +
                (!settings.exposure ? std::string("it has") : std::string("the master dark has")) +
                " no exposure time (DIT, EXPTIME or EXPOSURE), so the two cannot be compared");
        }
    }
    if (history_contains(light.metadata(), "Starbench calibrate")) {
        report.warnings.push_back(subject + ": its HISTORY says it was calibrated already");
    }

    double scale = 1.0;
    std::string scale_source;
    DarkScaleFit fit;
    bool uncertain = false;
    // A light that records a CFA pattern is measured against neighbours of its own colour, also
    // where the masters record none; masters that record one decide for every light, whatever
    // pattern it records.
    const OptimisationSamples& optimisation =
        cfa.pattern && same_colour_optimisation_ ? *same_colour_optimisation_ : optimisation_;
    // Automatic: whether the dark fits this light, given or from the headers.
    bool measure_only = false;
    if (dark_ && options_.dark_scaling == DarkScaling::automatic) {
        report.dark_fits_given = options_.dark_fits.has_value();
        report.dark_fits = options_.dark_fits
                               ? *options_.dark_fits
                               : dark_fits_light(light.metadata(), dark_->metadata());
        measure_only = *report.dark_fits;
    }
    if (dark_ && options_.dark_scaling == DarkScaling::exposure_time) {
        const detail::AcquisitionSettings dark_settings =
            detail::acquisition_settings(dark_->metadata());
        const auto light_time = dark_scaling_time(light.metadata());
        const auto dark_time = dark_scaling_time(dark_->metadata());
        if (!light_time) {
            throw ProcessError("cannot scale the master dark: " + subject +
                               " has no exposure time (DARKTIME, else DIT, else EXPTIME or "
                               "EXPOSURE where no TEXPTIME is given)");
        }
        if (!dark_time || !(*dark_time > 0.0)) {
            throw ProcessError("cannot scale the master dark: it has no exposure time above 0 "
                               "(DARKTIME, else DIT, else EXPTIME or EXPOSURE where no TEXPTIME "
                               "is given)");
        }
        scale = *light_time / *dark_time;
        scale_source = settings.dark_time || dark_settings.dark_time ? "dark times" : "exposures";
        report.dark_scaling = DarkScaling::exposure_time;
    } else if (optimisable_ && measure_only) {
        // A dark that fits is subtracted as it is; its factor is measured all the same, so that
        // a dark that fits by its header only shows.
        ExecutionContext quiet = context;
        quiet.progress = {};
        fit = optimised_dark_scale(optimisation, source, sample_scale, sample_offset, quiet);
        if (fit.support == DarkScaleSupport::enough) {
            report.measured_dark_scale = fit.factor;
            report.measured_dark_scale_error = fit.error;
            if (dark_scale_differs_clearly(fit.factor, fit.error)) {
                report.warnings.push_back(
                    subject + ": the master dark fits it by " +
                    (report.dark_fits_given ? std::string("the assignment of masters")
                                            : std::string("the headers")) +
                    ", but the factor of its dark current measures " +
                    detail::number_text(fit.factor) + " +- " + error_text(fit.error) +
                    ", clearly not 1; the dark is subtracted as it is");
            }
        }
    } else if (optimisable_) {
        ExecutionContext quiet = context;
        quiet.progress = {};
        fit = optimised_dark_scale(optimisation, source, sample_scale, sample_offset, quiet);
        report.dark_scale_error = fit.error;
        // A factor without the support of enough samples or of enough spread of the dark
        // current among them (its error is then not known) is as uncertain as one whose error
        // is too large.
        uncertain = fit.support != DarkScaleSupport::enough ||
                    !(fit.error <= std::max(largest_relative_dark_scale_error * fit.factor,
                                            least_dark_scale_error_limit));
        if (uncertain) {
            // Too uncertain to use: the dark as it is, which is wrong by the ratio of the dark
            // times where they differ.
            std::string reason;
            switch (fit.support) {
            case DarkScaleSupport::enough:
                reason = " +- " + error_text(fit.error) + ", is too uncertain;";
                break;
            case DarkScaleSupport::few_samples:
                reason = ", is too uncertain: " + std::to_string(fit.usable) +
                         " usable samples are too few to estimate it;";
                break;
            case DarkScaleSupport::little_spread:
                reason = ", is too uncertain: the dark current varies too little among its " +
                         std::to_string(fit.usable) + " usable samples;";
                break;
            }
            std::string warning = subject + ": the optimised factor of the master dark, " +
                                  detail::number_text(fit.factor) + reason +
                                  " the dark is subtracted as it is";
            const auto light_time = dark_scaling_time(light.metadata());
            const auto dark_time = dark_scaling_time(dark_->metadata());
            if (!light_time || !dark_time) {
                warning += std::string(", though without ") +
                           (!light_time ? "its exposure time"
                                        : "the exposure time of the "
                                          "master dark") +
                           " it cannot be checked whether the dark current subtracted is wrong "
                           "by the ratio of the exposures";
            } else if (*light_time != *dark_time) {
                warning += ", although its exposure (" + detail::number_text(*light_time) +
                           " s) differs from that of the master dark (" +
                           detail::number_text(*dark_time) +
                           " s): the dark current subtracted is wrong by their ratio";
            }
            report.warnings.push_back(std::move(warning));
        } else {
            scale = fit.factor;
            report.dark_scaling = DarkScaling::optimise;
        }
    }
    report.dark_scale = dark_ ? scale : std::numeric_limits<double>::quiet_NaN();

    // The bias is subtracted on its own unless the master dark, subtracted as it is, holds it.
    const bool subtract_bias = bias_ && !(dark_ && options_.dark_includes_bias && !scaled_dark_);
    // The dark's own bias is taken out of the scaled dark current.
    const bool dark_minus_bias = dark_ && options_.dark_includes_bias && scaled_dark_;

    const bool automatic_pedestal = options_.output_pedestal_mode == OutputPedestal::automatic;
    const double literal_pedestal =
        automatic_pedestal ? 0.0 : options_.output_pedestal / pedestal_data_numbers;
    const double light_offset = sample_offset;

    const std::size_t width = source.width();
    const std::size_t height = source.height();
    const std::size_t channels = source.channels();
    const std::size_t blocks_per_channel = (height + rows_per_block - 1) / rows_per_block;
    // calibrate_frames writes the results over the light's samples; otherwise they go to an
    // image of their own, so that the light is left as it was if anything fails.
    Image result = in_place ? Image() : Image::uninitialized(width, height, channels);
    Image& target = in_place ? source : result;
    // With defect correction, an automatic pedestal or the noise measured the results are clipped
    // at the end, so that a replacement is the median of the values its neighbours had, and the
    // pedestal and the noise see them.
    const bool clip_here =
        options_.clip && !correct_defects_too && !automatic_pedestal && !options_.measure_noise;
    // The limits of the counts of the results: below 0, and below half the level of the bias
    // under the pedestal when a bias was subtracted (a median there says the bias was subtracted
    // twice).
    const bool check_bias = (subtract_bias || dark_minus_bias) && bias_median_ > 0.0;
    const auto result_limits = [&](double pedestal) {
        Limits limits;
        limits.lower[0] = 0.0;
        if (check_bias) {
            limits.lower[1] = pedestal - 0.5 * bias_median_;
        }
        return limits;
    };
    // Without defect correction and an automatic pedestal the results are final here, and are
    // counted as they are written.
    const bool count_here = !correct_defects_too && !automatic_pedestal;
    const Limits limits_here = result_limits(literal_pedestal);
    // One pass over the samples: the arithmetic of every sample (detail::CalibrationRow), the
    // limit to 0 to 1 and the counts, several samples side by side where the processor allows.
    detail::CalibrationRow row{};
    row.minimum_flat = options_.minimum_flat;
    row.sample_scale = sample_scale;
    row.scale_samples = sample_scale != 1.0;
    row.light_offset = light_offset;
    row.bias_pedestal = bias_pedestal_;
    row.dark_pedestal = dark_pedestal_;
    row.dark_scale = scale;
    row.literal_pedestal = literal_pedestal;
    row.lower[0] = limits_here.lower[0];
    row.lower[1] = limits_here.lower[1];
    row.subtract_bias = subtract_bias;
    row.dark_minus_bias = dark_minus_bias;
    row.clip = clip_here;
    row.count_results = count_here;
    const detail::CalibrationLanes lanes = detail::calibration_lanes();
    std::atomic<std::uint64_t> without_flat{0};
    TallyTotal counted_here;
    detail::parallel_for(
        channels * blocks_per_channel, 1, correct_defects_too ? context.part(0.0, 0.5) : context,
        [&](std::size_t begin, std::size_t end) {
            detail::CalibrationCounts counts{};
            detail::CalibrationRow part = row;
            for (std::size_t block = begin; block < end; ++block) {
                const std::size_t c = block / blocks_per_channel;
                const std::size_t first_row = (block % blocks_per_channel) * rows_per_block;
                const std::size_t last_row = std::min(height, first_row + rows_per_block);
                const float* input = source.plane(c).data();
                float* output = target.plane(c).data();
                const float* bias = bias_ ? bias_->plane(c).data() : nullptr;
                const float* dark = dark_ ? dark_->plane(c).data() : nullptr;
                const float* flat = flat_ ? flat_->plane(c).data() : nullptr;
                for (std::size_t y = first_row; y < last_row; ++y) {
                    const std::size_t i = y * width;
                    part.input = input + i;
                    part.output = output + i;
                    part.bias = bias != nullptr ? bias + i : nullptr;
                    part.dark = dark != nullptr ? dark + i : nullptr;
                    part.flat = flat != nullptr ? flat + i : nullptr;
                    part.count = width;
                    if (flat != nullptr) {
                        const std::array<double, 4>& means = flat_row_means_[c];
                        part.mean_even = means[2 * (y % 2)];
                        part.mean_odd = means[2 * (y % 2) + 1];
                    }
                    detail::calibrate_row(lanes, part, counts);
                }
            }
            without_flat.fetch_add(counts.missing, std::memory_order_relaxed);
            Tally tally{};
            tally.finite = counts.finite;
            tally.below[0] = counts.below[0];
            tally.below[1] = counts.below[1];
            counted_here.add(tally);
        });
    report.samples_without_flat = without_flat.load();
    if (series != nullptr) {
        // The pattern as calibration resolves it, on the pixel grid of the calibrated light.
        (void)series->add(target, neighbours, cfa.pattern, context.part(0.5, 1.0), may_join);
        return report;
    }

    // Defects are judged and replaced on the calibrated values: the dark has taken out the dark
    // current that it can, so only what it left counts, and the flat has taken out the
    // differences of sensitivity; and a replacement made before would be changed again by the
    // dark and the flat of the defective pixel.
    if (correct_defects_too) {
        const Image* map = cosmetic != nullptr ? (cosmetic_map_.empty() ? nullptr : &cosmetic_map_)
                           : !series_map_.empty() ? &series_map_
                           : defect_map_          ? &*defect_map_
                                                  : nullptr;
        const DefectCorrectionOptions correction =
            cosmetic != nullptr
                ? DefectCorrectionOptions{cosmetic->detect, cosmetic->detection, neighbours}
                : defect_correction_options(options_, neighbours);
        report.defects = correct_defects(target, map, correction, context.part(0.5, 1.0));
        if (!report.defects.star_width.warning.empty()) {
            report.warnings.push_back(subject + ": " + report.defects.star_width.warning);
        }
        if (static_cast<double>(report.defects.found) >
            0.01 * static_cast<double>(target.sample_count())) {
            report.warnings.push_back(
                subject + ": " + std::to_string(report.defects.found) +
                " defective pixels were found in the frame, more than 1 % of its samples; the "
                "limits may be too low or the star FWHM too high");
        }
    }

    // The automatic pedestal: the smallest whole number of data numbers that leaves at most the
    // limit's share of the finite samples below 0. The counts of the results come with the pass
    // that adds it, or with the one that looked for it.
    double pedestal = literal_pedestal;
    report.output_pedestal = automatic_pedestal ? 0.0 : options_.output_pedestal;
    bool pedestal_capped = false;
    Tally counts{};
    if (count_here) {
        counts = counted_here.total();
    } else if (!automatic_pedestal) {
        counts = tally_samples(target.samples(), limits_here, context);
    } else {
        counts = tally_samples(target.samples(), result_limits(pedestal), context);
        const auto allowed = static_cast<std::uint64_t>(
            std::floor(options_.automatic_pedestal_limit * static_cast<double>(counts.finite)));
        if (counts.below[0] > allowed) {
            ExecutionContext quiet = context;
            quiet.progress = {};
            const double lowest = detail::finite_sample_at_rank(
                target.samples(), static_cast<std::size_t>(counts.finite),
                static_cast<std::size_t>(allowed), quiet);
            double data_numbers = std::ceil(-lowest * pedestal_data_numbers);
            if (data_numbers > maximum_automatic_pedestal) {
                data_numbers = maximum_automatic_pedestal;
                pedestal_capped = true;
            }
            report.output_pedestal = data_numbers;
            pedestal = data_numbers / pedestal_data_numbers;
            counts = add_and_tally(target.samples(), pedestal, result_limits(pedestal), context);
        }
    }

    // What lies below 0, and a median far below 0 when a bias was subtracted.
    report.samples_below_zero = counts.below[0];
    if (pedestal_capped) {
        report.warnings.push_back(subject + ": the automatic pedestal is limited to " +
                                  data_numbers_text(maximum_automatic_pedestal) +
                                  ", which leaves " + std::to_string(counts.below[0]) +
                                  " samples below 0");
    }
    if (check_bias && 2 * counts.below[1] > counts.finite) {
        report.warnings.push_back(subject + ": the median of the calibrated frame lies more than "
                                            "half the level of the bias below 0; was the bias "
                                            "subtracted twice?");
    }

    // With the noise, the PSF signal (starbench/psf_signal.h) of frames that are not mosaics;
    // debayering measures it for those. Each on the threads evaluation_threads gives when it
    // starts.
    std::optional<PsfSignal> psf_signal;
    if (options_.measure_noise) {
        const auto evaluation = [&] {
            ExecutionContext part = context;
            part.progress = {};
            if (evaluation_threads) {
                part.thread_limit = evaluation_threads();
            }
            return part;
        };
        const bool cfa_planes = cfa.pattern || (channels == 1 && cfa.unrecognised);
        // The counts say whether every sample is finite.
        report.noise =
            frame_noise(target, cfa_planes, counts.finite == target.sample_count(), evaluation());
        if (!cfa_planes) {
            psf_signal = measure_psf_signal(target, {}, evaluation());
        }
    }

    if (options_.clip && !clip_here) {
        ExecutionContext quiet = context;
        quiet.progress = {};
        const auto samples = target.samples();
        detail::parallel_for(samples.size(), samples_per_count, quiet,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t i = begin; i < end; ++i) {
                                     if (!std::isnan(samples[i])) {
                                         samples[i] = std::clamp(samples[i], 0.0F, 1.0F);
                                     }
                                 }
                             });
    }

    // What was applied, for whoever reads the file.
    ImageMetadata metadata = light.metadata();
    std::erase_if(metadata.keywords, [&](const HeaderKeyword& keyword) {
        return keyword.name == "PEDESTAL" ||
               (!light_pedestal.keyword.empty() && keyword.name == light_pedestal.keyword) ||
               (options_.measure_noise &&
                (is_noise_keyword(keyword.name) || is_psf_signal_keyword(keyword.name))) ||
               (correct_defects_too && (keyword.name == "DEFHOT" || keyword.name == "DEFCOLD" ||
                                        keyword.name == "DEFNAN"));
    });
    // A pattern read from an XISF element, or moved by offsets or by a file stored bottom up, is
    // recorded as the pattern of the result, whose rows start at the top.
    if (cfa.pattern) {
        bool same = !has_keyword(metadata, "XBAYROFF") && !has_keyword(metadata, "YBAYROFF");
        const auto bayer =
            std::find_if(metadata.keywords.begin(), metadata.keywords.end(),
                         [](const HeaderKeyword& keyword) { return keyword.name == "BAYERPAT"; });
        const auto* text =
            bayer == metadata.keywords.end() ? nullptr : std::get_if<std::string>(&bayer->value);
        same = same && text != nullptr && parse_cfa_pattern(*text) == cfa.pattern;
        if (!same) {
            std::erase_if(metadata.keywords, [](const HeaderKeyword& keyword) {
                return keyword.name == "BAYERPAT" || keyword.name == "XBAYROFF" ||
                       keyword.name == "YBAYROFF";
            });
            metadata.keywords.push_back(
                {"BAYERPAT", cfa.pattern->text(), "CFA pattern from the top left pixel"});
        }
    }
    std::vector<std::string> history{"Starbench calibrate:"};
    if (light_scale != 1.0) {
        history.push_back("multiplied by " + detail::number_text(light_scale) +
                          ": the samples were in data numbers");
    }
    if (light_pedestal.samples != 0.0) {
        history.push_back("subtracted input pedestal " + pedestal_text(light_pedestal));
    }
    if (crop) {
        history.push_back("subtracted overscan (" + medians_text(overscan_medians) +
                          "), cropped to " + rectangle_text(options_.overscan->image));
    }
    for (const std::string& entry : master_history_) {
        history.push_back(entry);
    }
    if (subtract_bias) {
        history.push_back("subtracted master bias " + file_name(*options_.master_bias));
    }
    if (dark_) {
        std::string entry = "subtracted master dark " + file_name(*options_.master_dark);
        if (scaled_dark_) {
            entry += dark_minus_bias ? " minus its bias," : ",";
            if (optimisable_) {
                // What the optimisation measured, with the factor and its standard error: the
                // samples the fit used of those chosen.
                // Without enough support: why, and the samples the fit could use.
                const bool supported = fit.support == DarkScaleSupport::enough;
                std::string measured = supported ? "optimised over " : "";
                if (!supported) {
                    measured += std::to_string(fit.usable) + " of " +
                                std::to_string(optimisation.samples.size()) + " samples usable";
                } else if (optimisation.neighbours.empty() &&
                           fit.kept == optimisation.samples.size()) {
                    measured += "all " + std::to_string(optimisation.samples.size()) + " samples";
                } else {
                    measured += std::to_string(fit.kept) + " of " +
                                std::to_string(optimisation.samples.size()) + " samples";
                }
                if (options_.dark_optimisation_window != 0) {
                    measured += " of the central " +
                                std::to_string(options_.dark_optimisation_window) + " px square";
                }
                if (optimisation.neighbours.empty()) {
                    measured += ", " + std::to_string(optimisation.selected) +
                                " above the threshold: too few to measure on their own";
                }
                const std::string factor =
                    detail::number_text(fit.factor) +
                    (std::isfinite(fit.error) ? " +- " + error_text(fit.error) : std::string());
                const std::string reason =
                    fit.support == DarkScaleSupport::few_samples ? ": too few usable samples"
                    : fit.support == DarkScaleSupport::little_spread
                        ? ": the dark current varies too little among the usable samples"
                        : "";
                if (measure_only) {
                    entry += " not scaled: it fits the light by " +
                             std::string(report.dark_fits_given ? "the assignment of masters"
                                                                : "the headers");
                    entry += fit.support == DarkScaleSupport::enough
                                 ? " (factor measured " + factor + ", " + measured + ")"
                                 : " (factor not measured" + reason + ", " + measured + ")";
                } else {
                    entry += uncertain ? " not scaled: the optimised factor " + factor +
                                             " is too uncertain" + reason + " (" + measured + ")"
                                       : " scaled by " + factor + " (" + measured + ")";
                }
            } else {
                entry += " scaled by " + detail::number_text(scale) + " (" + scale_source + ")";
            }
        } else {
            entry += options_.dark_includes_bias ? " (with bias)" : " (dark current only)";
            if (measure_only) {
                entry += ", not scaled: it fits the light by " +
                         std::string(report.dark_fits_given ? "the assignment of masters"
                                                            : "the headers");
            } else if (options_.dark_scaling == DarkScaling::optimise ||
                       options_.dark_scaling == DarkScaling::automatic) {
                entry += ", not scaled: no master bias separates the dark current from the bias";
            }
        }
        history.push_back(std::move(entry));
    }
    if (flat_) {
        std::string entry = "divided by master flat " + file_name(*options_.master_flat) +
                            " normalised " +
                            std::string(flat_normalisation_identifier(normalisation_)) + " by ";
        entry += options_.flat_trim == 0.0
                     ? std::string("the mean")
                     : "the mean trimmed by " + detail::number_text(100.0 * options_.flat_trim) +
                           " % at each end";
        history.push_back(std::move(entry));
        std::string means = "flat means:";
        for (std::size_t g = 0; g < flat_means_.size(); ++g) {
            means += (g == 0 ? " " : ", ") + group_name(normalisation_, g) + " " +
                     detail::number_text(flat_means_[g]);
        }
        history.push_back(std::move(means));
        if (report.samples_without_flat > 0) {
            history.push_back("set " + std::to_string(report.samples_without_flat) +
                              " samples without a usable flat to NaN");
        }
    }
    if (automatic_pedestal) {
        history.push_back("added automatic pedestal " + data_numbers_text(report.output_pedestal) +
                          " (at most " +
                          detail::number_text(100.0 * options_.automatic_pedestal_limit) +
                          " % of the samples below 0)");
    } else if (options_.output_pedestal != 0.0) {
        history.push_back("added pedestal " + data_numbers_text(options_.output_pedestal));
    }
    if (report.output_pedestal != 0.0) {
        const double value = report.output_pedestal;
        HeaderKeyword keyword;
        keyword.name = "PEDESTAL";
        keyword.comment = "added after calibration, in 16-bit data numbers";
        if (value == std::floor(value)) {
            keyword.value.emplace<std::int64_t>(static_cast<std::int64_t>(value));
        } else {
            keyword.value.emplace<double>(value);
        }
        metadata.keywords.push_back(std::move(keyword));
    }
    if (cosmetic != nullptr) {
        // Entries short enough for one FITS record each.
        const DefectCorrection& defects = report.defects;
        history.push_back("cosmetic correction: repaired " +
                          std::to_string(defects.replaced + defects.without_neighbours) +
                          " samples (" + std::to_string(defects.hot) + " hot, " +
                          std::to_string(defects.cold) + " cold)");
        if (!cosmetic_map_.empty()) {
            history.push_back(std::to_string(defects.from_map) + " marked by the defect sources:");
            if (cosmetic->master_dark) {
                const DefectMapOptions& limits = cosmetic->dark;
                history.push_back("master dark " + file_name(*cosmetic->master_dark));
                std::string text = "dark limits: hot " + detail::number_text(limits.hot_sigma) +
                                   " sigma, cold " + detail::number_text(limits.cold_sigma) +
                                   " sigma";
                if (limits.hot_share > 0.0 || limits.cold_share > 0.0) {
                    text += ", worst " + detail::number_text(limits.hot_share) + " and " +
                            detail::number_text(limits.cold_share);
                }
                if (cosmetic->dark_hot_level) {
                    text += ", above " + detail::number_text(*cosmetic->dark_hot_level);
                }
                history.push_back(std::move(text));
            }
            if (cosmetic->defect_map) {
                history.push_back("defect map " + file_name(*cosmetic->defect_map));
            }
            if (cosmetic->defect_list) {
                history.push_back("defect list " + file_name(*cosmetic->defect_list));
            }
            if (series_ && series_->judged) {
                history.push_back(series_defects_text(*series_));
            }
            if (defects.kept_in_stars > 0) {
                history.push_back("kept " + std::to_string(defects.kept_in_stars) +
                                  " hot pixels of the sources in stars");
            }
        }
        if (cosmetic->detect) {
            const DefectDetectionOptions& detection = cosmetic->detection;
            history.push_back(std::to_string(defects.found) + " found in the frame: hot " +
                              detail::number_text(detection.hot_sigma) + " sigma, cold " +
                              detail::number_text(detection.cold_sigma) + " sigma");
        }
        if (defects.star_width.source != StarWidthSource::none) {
            history.push_back("sharpest stars kept: " + star_width_text(defects.star_width));
        }
        if (cosmetic->detect && cosmetic->detection.cfa_star_test &&
            neighbours == DefectNeighbours::cfa) {
            history.push_back("stars tested across the CFA colours");
        }
        history.push_back(std::string("replaced by the median of their ") +
                          (neighbours == DefectNeighbours::cfa ? "same-colour " : "") +
                          "neighbours");
        if (defects.without_neighbours > 0) {
            history.push_back("set " + std::to_string(defects.without_neighbours) +
                              " without a valid neighbour to NaN");
        }
    } else if (correct_defects_too) {
        const DefectCorrection& defects = report.defects;
        history.push_back("replaced " + std::to_string(defects.replaced) + " defective pixels (" +
                          std::to_string(defects.hot) + " hot, " + std::to_string(defects.cold) +
                          " cold) by the median of their " +
                          (neighbours == DefectNeighbours::cfa ? "same-colour " : "") +
                          "neighbours:");
        if (!series_map_.empty()) {
            history.push_back(
                std::to_string(defects.from_map) +
                (defect_map_ ? " from the defect map and the series:" : " from the series:"));
            if (defect_map_) {
                history.push_back("defect map " + file_name(*options_.defect_map));
            }
            history.push_back(series_defects_text(*series_));
            if (defects.kept_in_stars > 0) {
                history.push_back("kept " + std::to_string(defects.kept_in_stars) +
                                  " hot pixels of the map in stars");
            }
        } else if (defect_map_) {
            history.push_back(std::to_string(defects.from_map) + " from defect map " +
                              file_name(*options_.defect_map));
            if (defects.kept_in_stars > 0) {
                history.push_back("kept " + std::to_string(defects.kept_in_stars) +
                                  " hot pixels of the map in stars");
            }
        }
        if (options_.detect_defects) {
            const DefectDetectionOptions& detection = options_.defect_detection;
            history.push_back(std::to_string(defects.found) + " found in the frame: hot " +
                              detail::number_text(detection.hot_sigma) + " sigma, cold " +
                              detail::number_text(detection.cold_sigma) + " sigma");
        }
        if (defects.star_width.source != StarWidthSource::none) {
            history.push_back("sharpest stars kept: " + star_width_text(defects.star_width));
        }
        if (options_.detect_defects && options_.defect_detection.cfa_star_test &&
            neighbours == DefectNeighbours::cfa) {
            history.push_back("stars tested across the CFA colours");
        }
        if (defects.without_neighbours > 0) {
            history.push_back("set " + std::to_string(defects.without_neighbours) +
                              " defective pixels without a valid neighbour to NaN");
        }
    }
    if (correct_defects_too) {
        const DefectCorrection& defects = report.defects;
        metadata.keywords.push_back(
            {"DEFHOT", static_cast<std::int64_t>(defects.hot), "hot pixels replaced"});
        metadata.keywords.push_back(
            {"DEFCOLD", static_cast<std::int64_t>(defects.cold), "cold pixels replaced"});
        metadata.keywords.push_back({"DEFNAN",
                                     static_cast<std::int64_t>(defects.without_neighbours),
                                     "defective pixels without neighbours, set to NaN"});
    }
    for (std::size_t c = 0; c < report.noise.size(); ++c) {
        const std::string index = (c < 10 ? "0" : "") + std::to_string(c);
        metadata.keywords.push_back(
            {"NOISE" + index, report.noise[c],
             "noise sigma of channel " + std::to_string(c) + ", samples 0 to 1"});
    }
    if (psf_signal) {
        for (HeaderKeyword& keyword : psf_signal_keywords(*psf_signal)) {
            metadata.keywords.push_back(std::move(keyword));
        }
    }
    if (options_.measure_noise) {
        history.emplace_back("noise NOISEnn: multiresolution support");
    }
    if (psf_signal) {
        history.emplace_back("PSF signal PSFFLXnn, PSFMFLnn, PSFMSTnn, PSFNSTnn, PSFSGNnn");
    }
    if (options_.clip) {
        history.emplace_back("limited to 0 to 1");
    }
    for (std::string& entry : history) {
        metadata.keywords.push_back({"HISTORY", std::monostate{}, std::move(entry)});
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (in_place) {
        source.metadata() = std::move(metadata);
        if (cropped) {
            light = std::move(*cropped);
        }
    } else {
        result.metadata() = std::move(metadata);
        light = std::move(result);
    }
    return report;
}

std::filesystem::path calibration_result_path(const std::filesystem::path& input,
                                              const CalibrationOutput& output) {
    FileFormat format = FileFormat::fits;
    if (output.format) {
        format = *output.format;
    } else if (const auto from_input = format_from_extension(input);
               from_input && format_keeps_header(*from_input)) {
        format = *from_input;
    }
    // The suffix is UTF-8 text.
    std::u8string suffix;
    for (const char c : output.suffix) {
        suffix.push_back(static_cast<char8_t>(c));
    }
    std::filesystem::path name = input.stem();
    name += std::filesystem::path(suffix);
    name += format == FileFormat::xisf ? ".xisf" : ".fits";
    return output.directory / name;
}

namespace {

std::function<void(const std::filesystem::path&)>& result_hook() {
    static std::function<void(const std::filesystem::path&)> hook;
    return hook;
}

} // namespace

void detail::set_calibration_result_hook(std::function<void(const std::filesystem::path&)> hook) {
    result_hook() = std::move(hook);
}

namespace {

/// Whether two paths name the same file: the same file on disk if both exist, otherwise the same
/// absolute path.
bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    if (std::filesystem::exists(a, error) && std::filesystem::exists(b, error)) {
        const bool equivalent = std::filesystem::equivalent(a, b, error);
        if (!error) {
            return equivalent;
        }
    }
    const auto absolute_a = std::filesystem::absolute(a, error).lexically_normal();
    const auto absolute_b = std::filesystem::absolute(b, error).lexically_normal();
    return absolute_a == absolute_b;
}

/// Counts a frame of calibrate_frames as in progress while it lives.
class InProgress {
  public:
    explicit InProgress(std::atomic<unsigned>& count) : count_(count) {
        count_.fetch_add(1, std::memory_order_relaxed);
    }
    ~InProgress() { count_.fetch_sub(1, std::memory_order_relaxed); }
    InProgress(const InProgress&) = delete;
    InProgress& operator=(const InProgress&) = delete;
    InProgress(InProgress&&) = delete;
    InProgress& operator=(InProgress&&) = delete;

  private:
    std::atomic<unsigned>& count_;
};

/// Bytes in MiB, rounded up, for messages.
std::string mebibytes_text(std::size_t bytes) {
    constexpr std::size_t mebibyte = std::size_t{1} << 20U;
    return std::to_string((bytes + mebibyte - 1) / mebibyte) + " MiB";
}

std::string sample_format_text(SampleFormat format) {
    switch (format) {
    case SampleFormat::uint16:
        return "16-bit unsigned integers";
    case SampleFormat::uint32:
        return "32-bit unsigned integers";
    default:
        return "32-bit floating point";
    }
}

/// Settles in which order the rows of the masters are read whose files do not record it (FITS files
/// without ROWORDER, as some programs write them), in options.io.row_orders, and says so in
/// warnings where it is not from the top. A master the wrong way up subtracts its hot pixels and
/// divides by its dust shadows at mirrored places. The hot pixels of the dark decide, looked up in
/// the first light that can be read (row_order_by_hot_pixels); the other masters without a record
/// follow it, as they are most likely of the same program. Where they do not tell, the masters are
/// taken to be stored as the lights are: a program that does not know the keyword combines the
/// rows as they come. lights are those that will be calibrated.
void settle_row_orders(CalibrationOptions& options, std::span<const std::filesystem::path> lights,
                       std::vector<std::string>& warnings, const ExecutionContext& context) {
    std::vector<std::filesystem::path> unrecorded;
    const auto look_at = [&](const std::optional<std::filesystem::path>& path) {
        if (!path || options.io.row_orders.contains(*path) ||
            std::find(unrecorded.begin(), unrecorded.end(), *path) != unrecorded.end()) {
            return false;
        }
        try {
            if (options.io.inspect(*path).row_order) {
                return false;
            }
        } catch (const ImageIoError&) {
            return false; // Loading the master says what is wrong with it.
        }
        unrecorded.push_back(*path);
        return true;
    };
    const bool dark_unrecorded = look_at(options.master_dark);
    for (const auto* master : {&options.master_bias, &options.master_flat,
                               &options.master_flat_dark, &options.defect_map}) {
        look_at(*master);
    }
    if (options.cosmetic_correction) {
        look_at(options.cosmetic_correction->master_dark);
        look_at(options.cosmetic_correction->defect_map);
    }
    if (unrecorded.empty()) {
        return;
    }
    const ExecutionContext quiet = detail::reading_context(context);
    std::optional<Image> dark;
    if (dark_unrecorded) {
        try {
            dark = options.io.load(*options.master_dark, quiet);
        } catch (const ImageIoError&) {
            return; // Loading the masters says what is wrong with it.
        }
    }
    for (const std::filesystem::path& light : lights) {
        std::optional<RowOrder> stored;
        std::optional<RowOrder> measured;
        try {
            stored = options.io.inspect(light).row_order;
            if (dark) {
                Image frame;
                measured = detail::row_order_by_hot_pixels(
                    *dark, options.io.read(light, frame, quiet), quiet);
            }
        } catch (const ImageIoError&) {
            continue; // Reported with its frame.
        }
        const RowOrder order = measured.value_or(stored.value_or(RowOrder::top_down));
        for (const std::filesystem::path& path : unrecorded) {
            options.io.row_orders[path] = order;
            if (order == RowOrder::bottom_up) {
                warnings.push_back(
                    "the rows of " + detail::path_text(path) + " are read from the bottom up" +
                    (measured ? ", as the hot pixels of the master dark lie in the lights"
                              : ", as those of the lights are stored") +
                    ": the file does not record their order (ROWORDER)");
            }
        }
        return;
    }
}

} // namespace

std::size_t calibration_memory_budget(std::size_t physical_memory) noexcept {
    return frame_memory_budget(physical_memory);
}

std::size_t default_calibration_memory_budget() noexcept {
    return calibration_memory_budget(physical_memory());
}

CalibrationReport
calibrate_frames(std::span<const std::filesystem::path> lights, const CalibrationOptions& options,
                 const CalibrationOutput& output, const ExecutionContext& context,
                 const std::function<void(std::size_t, const CalibratedFrame&)>& frame_done) {
    if (lights.empty()) {
        throw ProcessError("the list of frames is empty");
    }
    if (output.suffix.empty() || output.suffix.find_first_of("/\\") != std::string::npos) {
        throw ProcessError("the suffix of the results must not be empty and must not contain a "
                           "path separator");
    }
    if (output.format && !format_keeps_header(*output.format)) {
        throw ProcessError("results are written as FITS or XISF, not " +
                           std::string(format_name(*output.format)));
    }
    const bool integer_output = output.sample_format == SampleFormat::uint16 ||
                                output.sample_format == SampleFormat::uint32;
    if (!integer_output && output.sample_format != SampleFormat::float32) {
        throw ProcessError("results are written as 32-bit floating point or as 16-bit or 32-bit "
                           "unsigned integers, not as " +
                           std::string(sample_format_name(output.sample_format)));
    }
    const FrameIO& io = options.io;
    io.check_destination();
    if (io.write_files && output.directory.empty()) {
        throw ProcessError("no folder for the results is given");
    }

    CalibrationReport report;
    report.frames.resize(lights.size());
    for (std::size_t i = 0; i < lights.size(); ++i) {
        report.frames[i].input = lights[i];
        if (io.write_files) {
            report.frames[i].output = calibration_result_path(lights[i], output);
        }
    }
    // No result may replace an input, a master or the result of another input.
    std::vector<std::filesystem::path> master_files;
    for (const auto* master : {&options.master_bias, &options.master_dark, &options.master_flat,
                               &options.master_flat_dark, &options.defect_map}) {
        if (*master) {
            master_files.push_back(**master);
        }
    }
    std::map<std::filesystem::path, std::size_t> outputs;
    for (std::size_t i = 0; io.write_files && i < lights.size(); ++i) {
        const auto& result = report.frames[i].output;
        const auto [entry, inserted] = outputs.emplace(result.lexically_normal(), i);
        if (!inserted) {
            throw ProcessError("the inputs " + detail::path_text(lights[entry->second]) + " and " +
                               detail::path_text(lights[i]) + " would both be written to " +
                               detail::path_text(result));
        }
        const auto refuse = [&](std::span<const std::filesystem::path> kept) {
            for (const auto& input : kept) {
                if (!io.images.contains(input) && same_file(result, input)) {
                    throw ProcessError("the result of " + detail::path_text(lights[i]) +
                                       " would be written over the input " +
                                       detail::path_text(input) +
                                       "; choose another folder or suffix");
                }
            }
        };
        refuse(lights);
        refuse(master_files);
        refuse(output.protected_files);
    }

    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    CalibrationOptions prepared = options;
    const bool choose_scale_lights = prepared.scale_lights.empty();
    std::vector<std::filesystem::path> to_calibrate;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        // A light whose result is kept is not opened.
        std::error_code ignored;
        if (!io.write_files || output.existing == ExistingResults::replace ||
            !std::filesystem::exists(report.frames[i].output, ignored)) {
            if (choose_scale_lights) {
                prepared.scale_lights.push_back(lights[i]);
            }
            to_calibrate.push_back(lights[i]);
        }
    }
    settle_row_orders(prepared, to_calibrate, report.warnings, context);
    CalibrationMasters masters(std::move(prepared), context);
    report.flat_normalisation = masters.flat_normalisation();
    report.flat_means = masters.flat_means();
    report.warnings.insert(report.warnings.end(), masters.warnings().begin(),
                           masters.warnings().end());
    report.cosmetic_sources = masters.cosmetic_sources();
    report.dark_includes_bias = masters.dark_includes_bias();
    report.dark_bias_evidence = masters.dark_bias_evidence();

    if (io.write_files) {
        std::error_code error;
        std::filesystem::create_directories(output.directory, error);
        if (error || !std::filesystem::is_directory(output.directory)) {
            throw ProcessError("cannot make the folder " + detail::path_text(output.directory) +
                               " for the results" + (error ? ": " + error.message() : std::string()));
        }
    }
    // The results that exist, looked at once before any frame is read: their lights are not
    // opened, not even for the memory below. One that appears before work on its light begins
    // keeps the light unopened as well, and one that appears later is not replaced either (the
    // write below).
    std::vector<char> existed(lights.size(), 0);
    if (io.write_files && output.existing != ExistingResults::replace) {
        for (std::size_t i = 0; i < lights.size(); ++i) {
            std::error_code ignored;
            existed[i] = std::filesystem::exists(report.frames[i].output, ignored) ? 1 : 0;
        }
    }

    // Frames at once (frames/frame_memory.h): as many as the budget holds besides the masters,
    // each with its frame and the most it needs besides at one time: that of the light
    // that needs the most, since the lights of a run may differ in size or in being mosaics. Each
    // frame takes an equal share of the threads, and its noise and PSF signal the share of the
    // frames in progress as they start: the last frames take the threads of those that are done.
    detail::CalibrationFrameShape shape;
    shape.frame_bytes = masters.frame_size();
    shape.noise = options.measure_noise;
    const bool series_on = series_wanted(options);
    shape.defects =
        options.defect_map || options.detect_defects || options.cosmetic_correction || series_on;
    const unsigned threads = context.thread_count();
    shape.threads = threads;
    // A light that cannot be read is reported with its frame.
    std::size_t frame_memory = 0;
    // The most a light holds in the series' pass: its calibration without the noise, or the
    // frame with what measuring it for the series holds.
    std::size_t series_frame_memory = 0;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        if (existed[i] != 0) {
            continue;
        }
        ImageFileInfo info;
        try {
            info = io.inspect(lights[i]);
        } catch (const ImageIoError&) {
            continue;
        }
        shape.width = info.width;
        shape.height = info.height;
        shape.channels = std::max<std::size_t>(info.channels, 1);
        const std::size_t raw_bytes = info.width * info.height * shape.channels * sizeof(float);
        if (options.overscan) {
            const CalibrationRectangle& cut = options.overscan->image;
            shape.width = cut.width;
            shape.height = cut.height;
            shape.frame_bytes = raw_bytes + cut.width * cut.height * shape.channels * sizeof(float);
        } else {
            shape.frame_bytes = raw_bytes;
        }
        const CfaReading cfa = read_cfa_pattern(info.metadata, info.channels, info.height, &info);
        shape.cfa = cfa.pattern.has_value() || (shape.channels == 1 && cfa.unrecognised);
        frame_memory = std::max(frame_memory, detail::calibration_frame_memory(shape));
        if (series_on) {
            detail::CalibrationFrameShape calibrated_only = shape;
            calibrated_only.noise = false;
            series_frame_memory =
                std::max({series_frame_memory, detail::calibration_frame_memory(calibrated_only),
                          shape.frame_bytes + series_measuring_bytes(shape.width, shape.height,
                                                                     shape.channels, shape.cfa)});
        }
    }
    if (frame_memory == 0) {
        frame_memory = detail::calibration_frame_memory(shape);
    }
    frame_memory += masters.optimisation_frame_size();
    series_frame_memory =
        std::max(series_frame_memory + masters.optimisation_frame_size(), frame_memory);

    // The series: every light to calibrate, calibrated without its defects, once more before.
    // The lights whose results exist now take no part (they are kept, or fail without replace);
    // this stays so for the run.
    // A light that cannot join the series fails; the others go on, unless stop_on_error: then
    // no light starts after the first that fails, and the lights that joined before it are
    // calibrated, as frames that had started.
    std::vector<std::string> series_failures(lights.size());
    // Lights that joined the series, and whether a failure stopped its pass.
    std::vector<char> joined(lights.size(), 0);
    bool series_ran = false;
    bool series_stop = false;
    double main_start = 0.0;
    if (series_on) {
        std::vector<std::size_t> series_lights;
        for (std::size_t i = 0; i < lights.size(); ++i) {
            if (existed[i] == 0) {
                series_lights.push_back(i);
            }
        }
        if (series_lights.size() >= fewest_series_frames) {
            series_ran = true;
            SeriesDefectFinder finder(series_options(options));
            // With stop_on_error a light joins, or fails, only once the lights before it are
            // decided, and not after one of them failed: which lights join does not depend on
            // the threads.
            detail::FirstFailure run(series_lights.size(), output.stop_on_error);
            // The k-th light of the series.
            const auto add_light = [&](std::size_t k, const ExecutionContext& inner) {
                if (run.failed_before(k)) {
                    run.decide(k, false);
                    return;
                }
                detail::FirstFailure::Turn turn(run, k);
                bool waited = false;
                bool admitted = false;
                const std::size_t i = series_lights[k];
                const std::string name = detail::path_text(lights[i]);
                try {
                    const ImageFileInfo info = io.inspect(lights[i]);
                    Image light = io.load(lights[i], inner);
                    (void)masters.calibrate_frame(light, name, inner, &info, true, {}, &finder,
                                                  [&] {
                                                      waited = true;
                                                      admitted = run.wait_turn(k, inner);
                                                      return admitted;
                                                  });
                    joined[i] = admitted ? 1 : 0;
                    turn.decide(false);
                    return;
                } catch (const ProcessCancelled&) {
                    throw;
                } catch (const std::bad_alloc&) {
                    series_failures[i] = name + ": not enough memory";
                } catch (const std::exception& failure) {
                    const std::string message = failure.what();
                    series_failures[i] =
                        message.find(name) != std::string::npos ? message : name + ": " + message;
                }
                // A failure counts only where the light's turn has come without an earlier one.
                if (!waited && !run.wait_turn(k, inner)) {
                    series_failures[i].clear();
                    turn.decide(false);
                    return;
                }
                turn.decide(true);
            };
            // The first light that joins sets the series' size and pattern, the same with any
            // number of threads; it is calibrated alone, with all the threads.
            ExecutionContext alone;
            alone.cancel = context.cancel;
            alone.thread_limit = threads;
            std::size_t first = 0;
            while (first < series_lights.size() && finder.frames() == 0 &&
                   !run.failed_before(first)) {
                add_light(first, alone);
                ++first;
            }
            // The others as many at once as the budget holds besides the masters and the
            // series.
            const std::size_t held = masters.memory_size() + finder.memory_size();
            const std::size_t series_needed = std::max(
                held + series_frame_memory, masters.memory_size() + finder.finishing_memory_size());
            if (finder.frames() > 0 && output.memory_budget < series_needed) {
                report.warnings.push_back(
                    "the memory budget of " + mebibytes_text(output.memory_budget) +
                    " is less than the series of defects needs with the masters (" +
                    mebibytes_text(series_needed) + "); its lights are calibrated one at a time");
            }
            const std::size_t series_at_once =
                detail::calibration_frames_at_once(output.memory_budget, held, series_frame_memory,
                                                   threads, series_lights.size() - first);
            ExecutionContext series_inner;
            series_inner.cancel = context.cancel;
            series_inner.thread_limit =
                std::max(1U, threads / static_cast<unsigned>(series_at_once));
            ExecutionContext series_outer = context.part(0.0, 0.3);
            series_outer.thread_limit = static_cast<unsigned>(series_at_once);
            detail::parallel_for(series_lights.size() - first, 1, series_outer,
                                 [&](std::size_t begin, std::size_t end) {
                                     for (std::size_t k = begin; k < end; ++k) {
                                         add_light(first + k, series_inner);
                                     }
                                 });
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            series_stop = run.failed_before(series_lights.size());
            const SeriesDefects series = finder.finish(context.part(0.3, 0.35));
            masters.add_series(series);
            report.series = series.report;
            main_start = 0.35;
        } else if (series_lights.size() > 1) {
            // Too few lights: said so. A single light is no series, and nothing is said.
            SeriesDefects series;
            series.report.frames = series_lights.size();
            masters.add_series(series);
            report.series = series.report;
        }
    }
    const std::size_t masters_memory = masters.memory_size();
    const std::size_t at_once = detail::calibration_frames_at_once(
        output.memory_budget, masters_memory, frame_memory, threads, lights.size());
    if (output.memory_budget < masters_memory + frame_memory) {
        report.warnings.push_back("the memory budget of " + mebibytes_text(output.memory_budget) +
                                  " is less than the masters and one frame need (" +
                                  mebibytes_text(masters_memory + frame_memory) +
                                  "); the frames are calibrated one at a time");
    }
    // The threads of one frame's measurements: those of the run by the frames that are worked
    // on at once, counting the frames still to start as long as they fill the places, so that
    // the first frame does not take the threads of those about to start, and the last frames
    // take the threads of those that are done.
    std::atomic<unsigned> in_progress{0};
    std::atomic<std::size_t> started{0};
    const auto share = [&] {
        const std::size_t waiting = lights.size() - started.load(std::memory_order_relaxed);
        const std::size_t together =
            std::min<std::size_t>(at_once, in_progress.load(std::memory_order_relaxed) + waiting);
        return std::max(1U, threads / static_cast<unsigned>(std::max<std::size_t>(1, together)));
    };
    ExecutionContext outer = context.part(main_start, 1.0);
    outer.thread_limit = static_cast<unsigned>(at_once);

    SaveOptions save_options;
    save_options.sample_format = output.sample_format;
    // With stop_on_error a light is written, kept, skipped or fails only once the lights before
    // it are decided, and not after one of them failed here: the results do not depend on the
    // threads. The lights the series' pass left out count as decided, not as failures.
    detail::FirstFailure run(lights.size(), output.stop_on_error);
    // The lights the series' pass leaves to this one: all but those that failed in it, and after
    // a failure that stopped it only those that had joined it and those kept before it.
    std::vector<char> taken(lights.size(), 1);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        if (!series_failures[i].empty()) {
            report.frames[i].status = CalibratedFrame::Status::failed;
            report.frames[i].error = series_failures[i];
            taken[i] = 0;
            started.fetch_add(1, std::memory_order_relaxed);
            if (frame_done) {
                frame_done(i, report.frames[i]);
            }
        } else if (series_stop && joined[i] == 0 && existed[i] == 0) {
            taken[i] = 0;
            started.fetch_add(1, std::memory_order_relaxed);
        }
    }
    context.report_progress(main_start);
    // An existing result that is not to be replaced: the light is kept, or fails.
    const auto keep_existing = [&](CalibratedFrame& frame) {
        if (output.existing == ExistingResults::skip) {
            frame.status = CalibratedFrame::Status::kept;
            frame.calibration = {};
            return;
        }
        throw ProcessError("the result " + detail::path_text(frame.output) +
                           " exists already, and existing results fail rather than being "
                           "replaced or kept");
    };
    // One frame: its status and error, or ProcessCancelled.
    // in_series: the light took part in the series, so whether its result is kept was decided
    // before the series' pass and stays so. may_write is asked before the result is written:
    // false leaves the frame not started.
    const auto calibrate_one = [&](std::size_t index, CalibratedFrame& frame,
                                   bool result_existed, bool in_series,
                                   const ExecutionContext& inner,
                                   const std::function<bool()>& may_write) {
        try {
            std::error_code missing;
            if (result_existed || (io.write_files && !in_series &&
                                   output.existing != ExistingResults::replace &&
                                   std::filesystem::exists(frame.output, missing))) {
                keep_existing(frame);
                return;
            }
            const ImageFileInfo info = io.inspect(frame.input);
            // Samples that cannot be what the file declares: the light's first remark. The pass
            // of the series reads the light without them, so that it is said once.
            std::vector<std::string> read_cautions;
            ExecutionContext reading = inner;
            reading.cautions = [&](std::string_view caution) {
                read_cautions.emplace_back(caution);
            };
            Image light = io.load(frame.input, reading);
            frame.calibration = masters.calibrate_frame(light, detail::path_text(frame.input),
                                                        inner, &info, true, share);
            frame.calibration.warnings.insert(frame.calibration.warnings.begin(),
                                              read_cautions.begin(), read_cautions.end());
            if (frame.calibration.empty) {
                frame.status = CalibratedFrame::Status::skipped;
                frame.error = detail::path_text(frame.input) +
                              ": the frame is empty (all its samples are 0 or none is finite)";
                return;
            }
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            // What the sample format does with values outside 0 to 1.
            std::string entry;
            if (io.write_files && integer_output) {
                entry = "stored as " + sample_format_text(output.sample_format) +
                        ": values limited to 0 to 1, NaN stored as 0";
            } else if (io.write_files && !options.clip) {
                entry = "stored as " + sample_format_text(output.sample_format) +
                        ": values below 0 kept";
            }
            if (!entry.empty()) {
                light.metadata().keywords.push_back(
                    {"HISTORY", std::monostate{}, std::move(entry)});
            }
            SaveOptions options_for_frame = save_options;
            options_for_frame.format =
                frame.output.extension() == ".xisf" ? FileFormat::xisf : FileFormat::fits;
            // A result that appeared since the results were looked at is not replaced either.
            options_for_frame.replace_existing = output.existing == ExistingResults::replace;
            if (!may_write()) {
                frame.calibration = {};
                return;
            }
            if (!io.write_files) {
                io.receive(index, calibration_result_path(frame.input, output), std::move(light));
                frame.status = CalibratedFrame::Status::calibrated;
                return;
            }
            if (const auto& hook = result_hook()) {
                hook(frame.output);
            }
            try {
                frame.limited = detail::save_frame(output.before_publish, light, frame.output,
                                                   options_for_frame)
                                    .limited;
            } catch (const ImageIoError&) {
                std::error_code ignored;
                if (options_for_frame.replace_existing ||
                    !std::filesystem::exists(frame.output, ignored)) {
                    throw;
                }
                if (in_series) {
                    throw ProcessError("the result " + detail::path_text(frame.output) +
                                       " appeared during the run and is not replaced; the "
                                       "light took part in the series of defects, so it fails "
                                       "rather than being kept");
                }
                keep_existing(frame);
                return;
            }
            if (io.receive) {
                io.receive(index, frame.output, std::move(light));
            }
            frame.status = CalibratedFrame::Status::calibrated;
        } catch (const ProcessCancelled&) {
            throw;
        } catch (const std::bad_alloc&) {
            frame.status = CalibratedFrame::Status::failed;
            frame.error = detail::path_text(frame.input) + ": not enough memory";
        } catch (const std::exception& failure) {
            frame.status = CalibratedFrame::Status::failed;
            frame.error = failure.what();
        }
    };
    detail::parallel_for(lights.size(), 1, outer, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            CalibratedFrame& frame = report.frames[i];
            if (run.failed_before(i) || taken[i] == 0) {
                run.decide(i, false);
                continue;
            }
            detail::FirstFailure::Turn turn(run, i);
            bool waited = false;
            const InProgress counted(in_progress);
            started.fetch_add(1, std::memory_order_relaxed);
            ExecutionContext inner;
            inner.cancel = context.cancel;
            inner.thread_limit = std::max(1U, threads / static_cast<unsigned>(at_once));
            calibrate_one(i, frame, existed[i] != 0, series_ran && joined[i] != 0, inner, [&] {
                waited = true;
                return run.wait_turn(i, context);
            });
            // An outcome without a result written counts only where the light's turn has come
            // without an earlier failure.
            if (!waited && !run.wait_turn(i, context)) {
                frame.status = CalibratedFrame::Status::not_started;
                frame.error.clear();
                frame.calibration = {};
            }
            turn.decide(frame.status == CalibratedFrame::Status::failed);
            // The frame's entry, now final, to the caller.
            if (frame_done && frame.status != CalibratedFrame::Status::not_started) {
                frame_done(i, frame);
            }
        }
    });
    for (const CalibratedFrame& frame : report.frames) {
        report.calibrated += frame.status == CalibratedFrame::Status::calibrated ? 1U : 0U;
        report.failed += frame.status == CalibratedFrame::Status::failed ? 1U : 0U;
        report.skipped += frame.status == CalibratedFrame::Status::skipped ? 1U : 0U;
        report.kept += frame.status == CalibratedFrame::Status::kept ? 1U : 0U;
    }
    return report;
}

namespace {

// The forms of calibration_message_forms, in the order of the code that writes them.
constexpr auto message_forms = std::to_array<std::string_view>({
    // The masters before they are loaded.
    "the rows of {1} are read from the bottom up, as the hot pixels of the master dark lie in the "
    "lights: the file does not record their order (ROWORDER)",
    "the rows of {1} are read from the bottom up, as those of the lights are stored: the file does "
    "not record their order (ROWORDER)",
    // The masters as they are loaded.
    "the master bias {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the bounds "
    "of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be damaged and "
    "should be written again",
    "the master dark {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the bounds "
    "of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be damaged and "
    "should be written again",
    "the master flat {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the bounds "
    "of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be damaged and "
    "should be written again",
    "the master flat-dark {1}: {2} of {3} samples ({4} %) are infinite or lie far outside the "
    "bounds of the file ({5} to {6}), and the samples range from {7} to {8}; the file may be "
    "damaged and should be written again",
    "the master bias {1} was in data numbers; its samples were multiplied by {2}",
    "the master dark {1} was in data numbers; its samples were multiplied by {2}",
    "the master flat {1} was in data numbers; its samples were multiplied by {2}",
    "the master flat-dark {1} was in data numbers; its samples were multiplied by {2}",
    "the master dark {1} is on the scale of another bit depth, as for the same exposure its hot "
    "pixels are {2} +- {3} times as strong in the lights; its samples were multiplied by {4}",
    "the master dark {1} may be on the scale of another bit depth, as for the same exposure its "
    "hot "
    "pixels are {2} +- {3} times as strong in the lights; it is subtracted as it is, because that "
    "is "
    "certain only with the same exposure, temperature and gain in both headers and a dark that "
    "then "
    "lies no higher than the lights",
    "the master bias {1} is on the scale on which the master dark was; its samples were multiplied "
    "by {2} too",
    "the master bias {1} is taken as it is: its level does not tell whether it is on the scale on "
    "which the master dark was",
    "the defect map {1} marks {2} % of the pixels; is it a defect map?",
    "the defect map {1} marks {2} % of the pixels of channel {3}; is it a defect map?",
    "the master flat had a master subtracted from its frames when it was made, and the master "
    "flat-dark is subtracted again",
    "the master bias is not used: the master dark contains the bias and is subtracted as it is",
    "the master dark does not contain the bias and there is no master bias: the bias stays in "
    "the results",
    "there is neither a master bias nor a master dark: the flat divides the bias with the light, "
    "which leaves the vignetting partly in the results",
    "the HISTORY of the master flat says that nothing was subtracted from its frames when it was "
    "made, and there is no master flat-dark: the flat still holds its bias and corrects the "
    "vignetting too little",
    "the master dark seems to hold no bias (median {1} against {2} of the master bias): taken as "
    "containing it, part of the bias stays in the results",
    "the master dark seems to hold no bias (median {1} against {2} of the master bias): taken as "
    "containing it, the bias stays in the results",
    "the master dark seems to contain the bias (median {1} against {2} of the master bias): taken "
    "as dark current only, the bias is subtracted twice",
    "the HISTORY of the master dark says a master was subtracted from it when it was made; taken "
    "as containing the bias, the bias may be subtracted twice",
    "the CFA pattern of the master bias ({1}) differs from that of the master flat ({2})",
    "the CFA pattern of the master dark ({1}) differs from that of the master flat ({2})",
    "cosmetic correction: {1}",
    // The run.
    "the memory budget of {1} is less than the masters and one frame need ({2}); the frames are "
    "calibrated one at a time",
    "the memory budget of {1} is less than the series of defects needs with the masters ({2}); its "
    "lights are calibrated one at a time",
    // A frame's remarks.
    "{1} of {2} samples ({3} %) are infinite or lie far outside the bounds of the file ({4} to "
    "{5}), and the samples range from {6} to {7}; the file may be damaged and should be written "
    "again",
    "the frame is empty (all its samples are 0 or none is finite) and is left out",
    "the frame was in data numbers; its samples were multiplied by {1}",
    "its CFA pattern ({1}) differs from that of the master bias ({2})",
    "its CFA pattern ({1}) differs from that of the master dark ({2})",
    "its CFA pattern ({1}) differs from that of the master flat ({2})",
    "it records no CFA pattern; that of the master flat is taken for it",
    "its exposure ({1} s) differs from that of the master dark ({2} s)",
    "its temperature ({1} degrees C) differs from that of the master dark ({2} degrees C)",
    "its gain ({1}) differs from that of the master dark ({2})",
    "its offset ({1}) differs from that of the master dark ({2})",
    "its horizontal binning ({1}) differs from that of the master dark ({2})",
    "its vertical binning ({1}) differs from that of the master dark ({2})",
    "its gain ({1}) differs from that of the master bias ({2})",
    "its offset ({1}) differs from that of the master bias ({2})",
    "its horizontal binning ({1}) differs from that of the master bias ({2})",
    "its vertical binning ({1}) differs from that of the master bias ({2})",
    "its horizontal binning ({1}) differs from that of the master flat ({2})",
    "its vertical binning ({1}) differs from that of the master flat ({2})",
    "it has no exposure time (DIT, EXPTIME or EXPOSURE), so the two cannot be compared",
    "the master dark has no exposure time (DIT, EXPTIME or EXPOSURE), so the two cannot be "
    "compared",
    "its HISTORY says it was calibrated already",
    "the master dark fits it by the assignment of masters, but the factor of its dark current "
    "measures {1} +- {2}, clearly not 1; the dark is subtracted as it is",
    "the master dark fits it by the headers, but the factor of its dark current measures {1} +- "
    "{2}, clearly not 1; the dark is subtracted as it is",
    "the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
    "subtracted as it is",
    "the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
    "subtracted as it is, although its exposure ({3} s) differs from that of the master dark "
    "({4} s): the dark current subtracted is wrong by their ratio",
    "the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
    "subtracted as it is, though without its exposure time it cannot be checked whether the dark "
    "current subtracted is wrong by the ratio of the exposures",
    "the optimised factor of the master dark, {1} +- {2}, is too uncertain; the dark is "
    "subtracted as it is, though without the exposure time of the master dark it cannot be "
    "checked whether the dark current subtracted is wrong by the ratio of the exposures",
    "the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
    "few to estimate it; the dark is subtracted as it is",
    "the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
    "few to estimate it; the dark is subtracted as it is, although its exposure ({3} s) differs "
    "from that of the master dark ({4} s): the dark current subtracted is wrong by their ratio",
    "the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
    "few to estimate it; the dark is subtracted as it is, though without its exposure time it "
    "cannot be checked whether the dark current subtracted is wrong by the ratio of the "
    "exposures",
    "the optimised factor of the master dark, {1}, is too uncertain: {2} usable samples are too "
    "few to estimate it; the dark is subtracted as it is, though without the exposure time of "
    "the master dark it cannot be checked whether the dark current subtracted is wrong by the "
    "ratio of the exposures",
    "the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
    "little among its {2} usable samples; the dark is subtracted as it is",
    "the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
    "little among its {2} usable samples; the dark is subtracted as it is, although its exposure "
    "({3} s) differs from that of the master dark ({4} s): the dark current subtracted is wrong "
    "by their ratio",
    "the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
    "little among its {2} usable samples; the dark is subtracted as it is, though without its "
    "exposure time it cannot be checked whether the dark current subtracted is wrong by the "
    "ratio of the exposures",
    "the optimised factor of the master dark, {1}, is too uncertain: the dark current varies too "
    "little among its {2} usable samples; the dark is subtracted as it is, though without the "
    "exposure time of the master dark it cannot be checked whether the dark current subtracted "
    "is wrong by the ratio of the exposures",
    "{1} defective pixels were found in the frame, more than 1 % of its samples; the limits may "
    "be too low or the star FWHM too high",
    "the automatic pedestal is limited to {1}, which leaves {2} samples below 0",
    "the median of the calibrated frame lies more than half the level of the bias below 0; was "
    "the bias subtracted twice?",
    // A frame's failures.
    "the result {1} exists already, and existing results fail rather than being replaced or kept",
    "the result {1} appeared during the run and is not replaced; the light took part in the "
    "series of defects, so it fails rather than being kept",
    "the frame is empty (all its samples are 0 or none is finite)",
    "not enough memory",
    "is {1}, but the master bias is {2}",
    "is {1}, but the master dark is {2}",
    "is {1}, but the master flat is {2}",
    "is {1} after the overscan correction, but the master bias is {2}",
    "is {1} after the overscan correction, but the master dark is {2}",
    "is {1} after the overscan correction, but the master flat is {2}",
    "is {1}, but the defect map is {2}",
    "is {1}, but the defect sources of the cosmetic correction are {2}",
    "cannot scale the master dark: {1} has no exposure time (DARKTIME, else DIT, else EXPTIME or "
    "EXPOSURE where no TEXPTIME is given)",
    "cannot scale the master dark: it has no exposure time above 0 (DARKTIME, else DIT, else "
    "EXPTIME or EXPOSURE where no TEXPTIME is given)",
    "has a median above 1: it is above the range of the samples",
    "has a median above 1 even taken as 16-bit data numbers: it is above the range of the "
    "samples",
});

} // namespace

std::span<const std::string_view> calibration_message_forms() { return message_forms; }

namespace detail {

std::size_t calibration_frame_memory(const CalibrationFrameShape& shape) noexcept {
    const std::size_t channels = std::max<std::size_t>(shape.channels, 1);
    const std::size_t plane = shape.width * shape.height;
    const std::size_t frame =
        shape.frame_bytes != 0 ? shape.frame_bytes : plane * channels * sizeof(float);
    // Reading the file and writing the result: as much again as the frame.
    std::size_t besides = frame;
    if (shape.defects) {
        // The differences and the kinds of the samples of a plane (frames/defects.cpp), and the
        // lists of the defects.
        besides = std::max(besides, plane * (sizeof(float) + 1) + plane / 4);
    }
    if (shape.noise) {
        // frame_noise: each plane, or a copy of each place of the CFA, with its mask.
        const bool quarters = shape.cfa && channels == 1 && shape.width >= 2 && shape.height >= 2;
        const PlaneSize size = quarters ? PlaneSize{(shape.width + 1) / 2, (shape.height + 1) / 2}
                                        : PlaneSize{shape.width, shape.height};
        const std::size_t noise = (quarters ? size.count() * sizeof(float) : 0) + size.count() +
                                  noise_support_memory(size, true, shape.threads);
        besides = std::max(besides, noise);
        if (!shape.cfa) {
            besides = std::max(besides, psf_signal_memory(shape.width, shape.height, channels, true,
                                                          shape.threads));
        }
    }
    return frame + besides;
}

std::size_t calibration_frames_at_once(std::size_t budget, std::size_t masters,
                                       std::size_t frame_memory, unsigned threads,
                                       std::size_t frames) noexcept {
    const std::size_t room = budget > masters ? budget - masters : 0;
    return std::clamp<std::size_t>(
        room / std::max<std::size_t>(frame_memory, 1), 1,
        std::max<std::size_t>(std::min<std::size_t>(std::max(threads, 1U), frames), 1));
}

namespace {

/// The path set by use_calibration_lanes, or -1 for the fastest.
std::atomic<int> lanes_in_use{-1};

CalibrationLanes fastest_lanes() noexcept {
#if STARBENCH_CALIBRATION_AVX2
    if (__builtin_cpu_supports("avx2")) {
        return CalibrationLanes::avx2;
    }
#endif
#if STARBENCH_CALIBRATION_LANES2
    return CalibrationLanes::lanes2;
#else
    return CalibrationLanes::scalar;
#endif
}

/// The row sample after sample: the reference of the vector paths (calibration_lanes.h).
void calibrate_row_scalar(const CalibrationRow& row, CalibrationCounts& counts) {
    for (std::size_t x = 0; x < row.count; ++x) {
        double value = row.input[x];
        if (row.scale_samples) {
            value *= row.sample_scale;
        }
        value -= row.light_offset;
        if (row.subtract_bias) {
            value -= static_cast<double>(row.bias[x]) - row.bias_pedestal;
        }
        if (row.dark != nullptr) {
            double current = static_cast<double>(row.dark[x]) - row.dark_pedestal;
            if (row.dark_minus_bias) {
                current -= static_cast<double>(row.bias[x]) - row.bias_pedestal;
            }
            value -= row.dark_scale * current;
        }
        if (row.flat != nullptr) {
            const double flat_value =
                static_cast<double>(row.flat[x]) / (x % 2 == 0 ? row.mean_even : row.mean_odd);
            if (!(flat_value >= row.minimum_flat) || !std::isfinite(flat_value)) {
                row.output[x] = std::numeric_limits<float>::quiet_NaN();
                ++counts.missing;
                continue;
            }
            value /= flat_value;
        }
        value += row.literal_pedestal;
        // Counted before the clipping, as where the results are clipped at the end.
        const auto unclipped = static_cast<float>(value);
        if (row.clip && !std::isnan(value)) {
            value = std::clamp(value, 0.0, 1.0);
        }
        row.output[x] = std::isinf(unclipped) ? std::numeric_limits<float>::quiet_NaN()
                                              : static_cast<float>(value);
        if (row.count_results) {
            const double counted = unclipped;
            if (std::isfinite(counted)) {
                ++counts.finite;
                counts.below[0] += counted < row.lower[0] ? 1U : 0U;
                counts.below[1] += counted < row.lower[1] ? 1U : 0U;
            }
        }
    }
}

/// The counts sample after sample: in double precision, the finite samples only.
void count_block_scalar(const CountedSamples& samples, SampleCounts& counts) {
    for (std::size_t i = 0; i < samples.count; ++i) {
        const double value = samples.samples[i];
        if (!std::isfinite(value)) {
            continue;
        }
        ++counts.finite;
        counts.nonzero += value != 0.0 ? 1U : 0U;
        for (std::size_t k = 0; k < 2; ++k) {
            counts.below[k] += value < samples.lower[k] ? 1U : 0U;
        }
        for (std::size_t k = 0; k < 4; ++k) {
            counts.above[k] += value > samples.upper[k] ? 1U : 0U;
        }
    }
}

/// The samples of a path's whole groups of lanes, which start at even samples; 0 for scalar.
std::size_t in_groups(CalibrationLanes path, std::size_t count) {
    switch (path) {
    case CalibrationLanes::lanes2:
        return count - count % 2;
    case CalibrationLanes::avx2:
        return count - count % 4;
    default:
        return 0;
    }
}

} // namespace

bool calibration_lanes_available(CalibrationLanes path) noexcept {
    switch (path) {
    case CalibrationLanes::scalar:
        return true;
    case CalibrationLanes::lanes2:
#if STARBENCH_CALIBRATION_LANES2
        return true;
#else
        return false;
#endif
    case CalibrationLanes::avx2:
#if STARBENCH_CALIBRATION_AVX2
        return __builtin_cpu_supports("avx2") != 0;
#else
        return false;
#endif
    }
    return false;
}

CalibrationLanes calibration_lanes() noexcept {
    static const CalibrationLanes fastest = fastest_lanes();
    const int set = lanes_in_use.load();
    return set < 0 ? fastest : static_cast<CalibrationLanes>(set);
}

void use_calibration_lanes(CalibrationLanes path, bool fastest) noexcept {
    lanes_in_use.store(fastest ? -1 : static_cast<int>(path));
}

void calibrate_row(CalibrationLanes path, const CalibrationRow& row, CalibrationCounts& counts) {
    CalibrationRow head = row;
    head.count = in_groups(path, row.count);
    switch (path) {
#if STARBENCH_CALIBRATION_LANES2
    case CalibrationLanes::lanes2:
        calibrate_row_lanes2(head, counts);
        break;
#endif
#if STARBENCH_CALIBRATION_AVX2
    case CalibrationLanes::avx2:
        calibrate_row_avx2(head, counts);
        break;
#endif
    case CalibrationLanes::scalar:
    default:
        head.count = 0; // a path this build lacks: the scalar row
        break;
    }
    // The rest, from an even sample on, as the scalar code computes it.
    const std::size_t done = head.count;
    CalibrationRow rest = row;
    rest.input += done;
    rest.output += done;
    rest.bias = row.bias != nullptr ? row.bias + done : nullptr;
    rest.dark = row.dark != nullptr ? row.dark + done : nullptr;
    rest.flat = row.flat != nullptr ? row.flat + done : nullptr;
    rest.count = row.count - done;
    calibrate_row_scalar(rest, counts);
}

void count_block(CalibrationLanes path, const CountedSamples& samples, SampleCounts& counts) {
    CountedSamples head = samples;
    head.count = in_groups(path, samples.count);
    switch (path) {
#if STARBENCH_CALIBRATION_LANES2
    case CalibrationLanes::lanes2:
        count_block_lanes2(head, counts);
        break;
#endif
#if STARBENCH_CALIBRATION_AVX2
    case CalibrationLanes::avx2:
        count_block_avx2(head, counts);
        break;
#endif
    case CalibrationLanes::scalar:
    default:
        head.count = 0;
        break;
    }
    CountedSamples rest = samples;
    rest.samples += head.count;
    rest.count -= head.count;
    count_block_scalar(rest, counts);
}

} // namespace detail

} // namespace starbench
