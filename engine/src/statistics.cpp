// SPDX-License-Identifier: GPL-3.0-or-later

// Statistics of the samples of an image, per channel.
//
// Count, minimum, maximum (and how many samples equal each), mean and standard deviation come from
// one pass over the samples. The
// median and the MAD are exact order statistics, found by radix selection: the samples (or their
// deviations from the median) are mapped to unsigned integer keys whose order is the order of the
// values; a histogram of the top 16 bits of the keys tells in which bin the wanted rank lies, the
// next pass looks only at keys in that bin, and so on, until few enough keys are left to collect
// them and select the rank among them directly. The histograms are counted in parallel and hold
// integers, so their sum does not depend on the order in which blocks are done; the result is
// therefore the same with any number of threads.
//
// The median and MAD of the samples within a range of values (statistics_range.h) use the same
// selection with keys only for the samples in the range.
//
// With options (a region, a mask, a range), the same functions run on the samples of the region:
// in place where the region is whole rows of the plane and there is no mask, otherwise on a copy
// of the chosen samples in row-major order; samples outside the range get no key and add nothing
// to the sums. The average deviation and the biweight midvariance are sums per block, added in
// block order. The positions of the extremes are found in a pass over the region after the
// values are known; the noise works on the region as a plane of its own.

#include "starbench/statistics.h"

#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "process/parallel.h"
#include "processes/brightness.h"
#include "radix_selection.h"
#include "statistics_range.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// Samples per block of the parallel loops. Also the unit in which sums are accumulated before
/// they are combined in a fixed order.
constexpr std::size_t block_size = std::size_t{1} << 16U;

// --- Count, minimum, maximum, mean and standard deviation -------------------------------------

/// Moments of a set of samples: the number of finite samples, their extremes and how many
/// samples equal each, their mean and the sum of their squared deviations from the mean.
struct Moments {
    std::size_t count = 0;
    std::size_t non_finite = 0;
    std::size_t out_of_range = 0;
    float minimum = std::numeric_limits<float>::infinity();
    float maximum = -std::numeric_limits<float>::infinity();
    std::size_t minimum_count = 0;
    std::size_t maximum_count = 0;
    double mean = 0.0;
    double squared_deviations = 0.0;
};

// --- Which samples count ----------------------------------------------------------------------

/// Every finite sample counts.
struct WholeRange {
    bool operator()(float /*sample*/) const { return true; }
};

/// A finite sample counts if it lies strictly between low and high.
struct OpenRange {
    double low;
    double high;
    bool operator()(float sample) const {
        const double value = sample;
        return value > low && value < high;
    }
};

/// Moments of one block, in two passes over the block (which is in the cache for the second): the
/// mean first, then the squared deviations from it, which avoids the cancellation of the
/// one-pass formula sum(x^2) - n mean^2. Finite samples outside the range are counted apart.
template <typename InRange>
Moments block_moments(std::span<const float> samples, const InRange& in_range) {
    Moments moments;
    double sum = 0.0;
    for (const float sample : samples) {
        if (std::isfinite(sample)) {
            if (in_range(sample)) {
                ++moments.count;
                sum += static_cast<double>(sample);
                // A new extreme starts its count anew; -0 and +0 are equal and the first stays.
                // Most samples are neither, so one comparison each passes them by.
                if (sample <= moments.minimum) {
                    if (sample < moments.minimum) {
                        moments.minimum = sample;
                        moments.minimum_count = 0;
                    }
                    ++moments.minimum_count;
                }
                if (sample >= moments.maximum) {
                    if (sample > moments.maximum) {
                        moments.maximum = sample;
                        moments.maximum_count = 0;
                    }
                    ++moments.maximum_count;
                }
            } else {
                ++moments.out_of_range;
            }
        } else {
            ++moments.non_finite;
        }
    }
    if (moments.count == 0) {
        return moments;
    }
    moments.mean = sum / static_cast<double>(moments.count);
    double squares = 0.0;
    for (const float sample : samples) {
        if (std::isfinite(sample) && in_range(sample)) {
            const double deviation = static_cast<double>(sample) - moments.mean;
            squares += deviation * deviation;
        }
    }
    moments.squared_deviations = squares;
    return moments;
}

/// Adds the moments of another set of samples to total. Mean and squared deviations are combined
/// with the pairwise update of T. F. Chan, G. H. Golub and R. J. LeVeque, "Algorithms for
/// computing the sample variance: analysis and recommendations", The American Statistician 37
/// (1983), 242-247: for parts a and b with n = n_a + n_b and d = mean_b - mean_a,
///
///     mean = mean_a + d n_b / n,    S = S_a + S_b + d^2 n_a n_b / n.
void add_moments(Moments& total, const Moments& part) {
    const std::size_t non_finite = total.non_finite + part.non_finite;
    const std::size_t out_of_range = total.out_of_range + part.out_of_range;
    if (part.count == 0) {
        total.non_finite = non_finite;
        total.out_of_range = out_of_range;
        return;
    }
    if (total.count == 0) {
        total = part;
        total.non_finite = non_finite;
        total.out_of_range = out_of_range;
        return;
    }
    const std::size_t count = total.count + part.count;
    const double n = static_cast<double>(count);
    const double n_a = static_cast<double>(total.count);
    const double n_b = static_cast<double>(part.count);
    const double difference = part.mean - total.mean;
    total.mean += difference * (n_b / n);
    total.squared_deviations += part.squared_deviations + difference * difference * (n_a * n_b / n);
    total.count = count;
    total.non_finite = non_finite;
    total.out_of_range = out_of_range;
    // The extremes and their counts as one pass over both parts in order would find them.
    if (part.minimum < total.minimum) {
        total.minimum = part.minimum;
        total.minimum_count = part.minimum_count;
    } else if (part.minimum == total.minimum) {
        total.minimum_count += part.minimum_count;
    }
    if (part.maximum > total.maximum) {
        total.maximum = part.maximum;
        total.maximum_count = part.maximum_count;
    } else if (part.maximum == total.maximum) {
        total.maximum_count += part.maximum_count;
    }
}

template <typename InRange>
Moments channel_moments(std::span<const float> samples, const InRange& in_range,
                        const ExecutionContext& context) {
    const std::size_t blocks = (samples.size() + block_size - 1) / block_size;
    std::vector<Moments> parts(blocks);
    detail::parallel_for(samples.size(), block_size, context,
                         [&](std::size_t begin, std::size_t end) {
                             parts[begin / block_size] =
                                 block_moments(samples.subspan(begin, end - begin), in_range);
                         });
    // Combined in block order, whichever thread did which block.
    Moments total;
    for (const Moments& part : parts) {
        add_moments(total, part);
    }
    return total;
}

// --- Exact order statistics by radix selection ------------------------------------------------

/// Key of a finite float sample: an unsigned integer whose order is the order of the values.
/// Positive values (sign bit clear) get the sign bit set, so they sort above all negative values;
/// negative values get all bits inverted, so that larger magnitudes sort lower.
bool sample_key(float sample, std::uint32_t& key) {
    if (!std::isfinite(sample)) {
        return false;
    }
    std::uint32_t bits = 0;
    std::memcpy(&bits, &sample, sizeof(bits));
    key = (bits & 0x80000000U) != 0 ? ~bits : (bits | 0x80000000U);
    return true;
}

double sample_from_key(std::uint32_t key) {
    const std::uint32_t bits = (key & 0x80000000U) != 0 ? (key & 0x7FFFFFFFU) : ~key;
    float sample = 0.0F;
    std::memcpy(&sample, &bits, sizeof(sample));
    return static_cast<double>(sample);
}

/// Key of a deviation, a double at or above 0: its bits, whose order is the order of the values
/// for non-negative doubles.
std::uint64_t deviation_key(double deviation) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &deviation, sizeof(bits));
    return bits;
}

double deviation_from_key(std::uint64_t key) {
    double deviation = 0.0;
    std::memcpy(&deviation, &key, sizeof(deviation));
    return deviation;
}

/// The keys at rank and, if with_next, at rank + 1 among the keys of the samples, by
/// detail::select_ranks (radix_selection.h); key_of(sample, key) sets the key of a sample and
/// returns true, or returns false for a sample without a key.
template <typename Key, typename KeyOf>
detail::KeyPair<Key> select_sample_ranks(std::span<const float> samples, std::size_t key_count,
                                         std::size_t rank, bool with_next, const KeyOf& key_of,
                                         const ExecutionContext& context) {
    return detail::select_ranks<Key>(
        samples.size(), key_count, rank, with_next,
        [&samples, &key_of](std::size_t i, Key& key) { return key_of(samples[i], key); }, context);
}

/// The parts of the work on one plane, each with a share of the progress range by the time it
/// takes roughly; next() gives the context of the next part, in the order of the weights.
class ProgressSteps {
  public:
    ProgressSteps(const ExecutionContext& context, const std::vector<double>& weights)
        : context_(context) {
        double total = 0.0;
        for (const double weight : weights) {
            total += weight;
            ends_.push_back(total);
        }
        for (double& end : ends_) {
            end /= total;
        }
    }

    ExecutionContext next() {
        const double begin = step_ == 0 ? 0.0 : ends_[step_ - 1];
        const double end = step_ < ends_.size() ? ends_[step_] : 1.0;
        ++step_;
        return context_.part(begin, end);
    }

  private:
    const ExecutionContext& context_;
    std::vector<double> ends_;
    std::size_t step_ = 0;
};

/// The statistics to compute: those asked for and those they need.
struct Needs {
    bool median = false;
    bool mad = false;
    bool average_deviation = false;
    bool biweight = false;
    bool positions = false;
    bool noise = false;
};

Needs needs_of(const StatisticsSet& set) {
    Needs needs;
    needs.biweight = set.biweight_midvariance;
    needs.average_deviation = set.average_deviation;
    needs.mad = set.mad || needs.biweight;
    needs.median = set.median || needs.mad || needs.average_deviation;
    needs.positions = set.extreme_positions;
    needs.noise = set.noise;
    return needs;
}

/// The median from the values at two neighbouring ranks, or the value at one.
double middle(double at_rank, double at_next_rank, bool even) {
    return even ? (at_rank + at_next_rank) * 0.5 : at_rank;
}

/// The mean of |sample - median| over the samples that count, summed per block in double
/// precision and over the blocks in their order.
template <typename InRange>
double average_deviation(std::span<const float> samples, const InRange& in_range, double median,
                         std::size_t count, const ExecutionContext& context) {
    const std::size_t blocks = (samples.size() + block_size - 1) / block_size;
    std::vector<double> sums(blocks, 0.0);
    detail::parallel_for(samples.size(), block_size, context,
                         [&](std::size_t begin, std::size_t end) {
                             double sum = 0.0;
                             for (std::size_t i = begin; i < end; ++i) {
                                 const float sample = samples[i];
                                 if (std::isfinite(sample) && in_range(sample)) {
                                     sum += std::abs(static_cast<double>(sample) - median);
                                 }
                             }
                             sums[begin / block_size] = sum;
                         });
    double total = 0.0;
    for (const double sum : sums) {
        total += sum;
    }
    return total / static_cast<double>(count);
}

/// The biweight midvariance (ChannelStatistics::biweight_midvariance), its two sums taken per
/// block in double precision and over the blocks in their order.
template <typename InRange>
double biweight_midvariance(std::span<const float> samples, const InRange& in_range, double median,
                            double mad, std::size_t count, const ExecutionContext& context) {
    if (!(mad > 0.0)) {
        context.report_progress(1.0);
        return 0.0;
    }
    struct Sums {
        double numerator = 0.0;
        double denominator = 0.0;
    };
    const double scale = biweight_tuning_constant * mad;
    const std::size_t blocks = (samples.size() + block_size - 1) / block_size;
    std::vector<Sums> parts(blocks);
    detail::parallel_for(samples.size(), block_size, context,
                         [&](std::size_t begin, std::size_t end) {
                             Sums sums;
                             for (std::size_t i = begin; i < end; ++i) {
                                 const float sample = samples[i];
                                 if (!(std::isfinite(sample) && in_range(sample))) {
                                     continue;
                                 }
                                 const double deviation = static_cast<double>(sample) - median;
                                 const double u = deviation / scale;
                                 if (std::abs(u) < 1.0) {
                                     const double v = 1.0 - u * u;
                                     sums.numerator += deviation * deviation * v * v * v * v;
                                     sums.denominator += v * (1.0 - 5.0 * u * u);
                                 }
                             }
                             parts[begin / block_size] = sums;
                         });
    Sums total;
    for (const Sums& part : parts) {
        total.numerator += part.numerator;
        total.denominator += part.denominator;
    }
    if (total.denominator == 0.0) {
        return 0.0;
    }
    return static_cast<double>(count) * total.numerator / (total.denominator * total.denominator);
}

/// The statistics of the samples that count among samples, without the positions and the noise,
/// which need the pixels' places. steps gives the contexts of the moments, the median, the MAD,
/// the average deviation and the biweight midvariance, for those that are computed.
template <typename InRange>
ChannelStatistics span_statistics(std::span<const float> samples, const InRange& in_range,
                                  const Needs& needs, ProgressSteps& steps) {
    const Moments moments = channel_moments(samples, in_range, steps.next());
    ChannelStatistics statistics;
    statistics.finite_count = moments.count + moments.out_of_range;
    statistics.non_finite_count = moments.non_finite;
    statistics.out_of_range_count = moments.out_of_range;
    statistics.count = moments.count;
    if (moments.count == 0) {
        return statistics;
    }
    statistics.minimum = static_cast<double>(moments.minimum);
    statistics.maximum = static_cast<double>(moments.maximum);
    statistics.minimum_count = moments.minimum_count;
    statistics.maximum_count = moments.maximum_count;
    statistics.mean = moments.mean;
    statistics.variance = moments.squared_deviations / static_cast<double>(moments.count);
    statistics.standard_deviation = std::sqrt(statistics.variance);
    if (!needs.median) {
        return statistics;
    }

    // The median of an odd number of values is the value at rank (n - 1) / 2; of an even number,
    // the mean of the values at ranks n / 2 - 1 and n / 2, which is (n - 1) / 2 and the next.
    const std::size_t rank = (moments.count - 1) / 2;
    const bool even = moments.count % 2 == 0;

    // A lambda rather than the function itself, so that the call is inlined in the loops.
    const auto key_of_sample = [&in_range](float sample, std::uint32_t& key) {
        return sample_key(sample, key) && in_range(sample);
    };
    const auto median_keys = select_sample_ranks<std::uint32_t>(samples, moments.count, rank, even,
                                                                key_of_sample, steps.next());
    const double median = middle(sample_from_key(median_keys.at_rank),
                                 sample_from_key(median_keys.at_next_rank), even);
    statistics.median = median;

    if (needs.mad) {
        // Rounding the deviations to double is monotonic, so the order statistics of the rounded
        // deviations are the rounded order statistics of the exact ones.
        const auto deviation_of = [&in_range, median](float sample, std::uint64_t& key) {
            if (!(std::isfinite(sample) && in_range(sample))) {
                return false;
            }
            key = deviation_key(std::abs(static_cast<double>(sample) - median));
            return true;
        };
        const auto mad_keys = select_sample_ranks<std::uint64_t>(samples, moments.count, rank, even,
                                                                 deviation_of, steps.next());
        statistics.mad = middle(deviation_from_key(mad_keys.at_rank),
                                deviation_from_key(mad_keys.at_next_rank), even);
    }
    if (needs.average_deviation) {
        statistics.average_deviation =
            average_deviation(samples, in_range, median, moments.count, steps.next());
    }
    if (needs.biweight) {
        statistics.biweight_midvariance = biweight_midvariance(
            samples, in_range, median, statistics.mad, moments.count, steps.next());
    }
    return statistics;
}

/// The pixels of a plane that are measured: a rectangle, and within it those a mask chooses.
struct Domain {
    std::span<const float> plane;
    /// The width of the plane.
    std::size_t width = 0;
    PixelRectangle rectangle;
    std::span<const float> mask;
    bool inverted = false;

    /// Whether the mask chooses the pixel of the plane at index (every one without a mask).
    [[nodiscard]] bool chosen(std::size_t index) const {
        if (mask.empty()) {
            return true;
        }
        const float weight = mask[index];
        return inverted ? weight < 1.0F : weight > 0.0F;
    }

    /// Rows per block of the loops over the rectangle: about block_size samples.
    [[nodiscard]] std::size_t rows_per_block() const {
        return std::max<std::size_t>(1, block_size / rectangle.width);
    }
};

/// The samples of the domain in row-major order, in one buffer. Each block of rows counts its
/// chosen pixels first and then writes them after those of the blocks before it, so that the
/// order does not depend on the threads.
detail::PlaneBuffer gather(const Domain& domain, const ExecutionContext& context) {
    const PixelRectangle& area = domain.rectangle;
    const std::size_t rows = domain.rows_per_block();
    const std::size_t blocks = (area.height + rows - 1) / rows;
    std::vector<std::size_t> offsets(blocks + 1, 0);
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    if (domain.mask.empty()) {
        for (std::size_t block = 0; block < blocks; ++block) {
            offsets[block + 1] = std::min(rows, area.height - block * rows) * area.width;
        }
    } else {
        detail::parallel_for(area.height, rows, quiet, [&](std::size_t begin, std::size_t end) {
            std::size_t chosen = 0;
            for (std::size_t row = begin; row < end; ++row) {
                const std::size_t first = (area.y + row) * domain.width + area.x;
                for (std::size_t i = first; i < first + area.width; ++i) {
                    chosen += domain.chosen(i) ? 1U : 0U;
                }
            }
            offsets[begin / rows + 1] = chosen;
        });
    }
    for (std::size_t block = 0; block < blocks; ++block) {
        offsets[block + 1] += offsets[block];
    }
    detail::PlaneBuffer samples(offsets[blocks]);
    detail::parallel_for(area.height, rows, context, [&](std::size_t begin, std::size_t end) {
        std::size_t out = offsets[begin / rows];
        for (std::size_t row = begin; row < end; ++row) {
            const std::size_t first = (area.y + row) * domain.width + area.x;
            for (std::size_t i = first; i < first + area.width; ++i) {
                if (domain.chosen(i)) {
                    samples[out++] = domain.plane[i];
                }
            }
        }
    });
    return samples;
}

/// The first pixels of the domain in row-major order whose samples count and equal the minimum
/// and the maximum. Each block of rows finds its first ones; the first block with one gives it.
template <typename InRange>
void find_extremes(const Domain& domain, const InRange& in_range, ChannelStatistics& statistics,
                   const ExecutionContext& context) {
    const PixelRectangle& area = domain.rectangle;
    // Exactly the samples: the extremes are samples, held in double.
    const auto minimum = static_cast<float>(statistics.minimum);
    const auto maximum = static_cast<float>(statistics.maximum);
    const std::size_t rows = domain.rows_per_block();
    const std::size_t blocks = (area.height + rows - 1) / rows;
    std::vector<std::optional<PixelIndex>> lowest(blocks);
    std::vector<std::optional<PixelIndex>> highest(blocks);
    detail::parallel_for(area.height, rows, context, [&](std::size_t begin, std::size_t end) {
        std::optional<PixelIndex>& low = lowest[begin / rows];
        std::optional<PixelIndex>& high = highest[begin / rows];
        for (std::size_t row = begin; row < end && !(low && high); ++row) {
            const std::size_t y = area.y + row;
            for (std::size_t x = area.x; x < area.x + area.width; ++x) {
                const std::size_t i = y * domain.width + x;
                const float sample = domain.plane[i];
                // A sample equal to a finite value is finite.
                const bool is_low = sample == minimum && !low;
                const bool is_high = sample == maximum && !high;
                if ((is_low || is_high) && domain.chosen(i) && in_range(sample)) {
                    if (is_low) {
                        low = PixelIndex{x, y};
                    }
                    if (is_high) {
                        high = PixelIndex{x, y};
                    }
                }
            }
        }
    });
    const auto first = [](const std::vector<std::optional<PixelIndex>>& found) {
        for (const std::optional<PixelIndex>& position : found) {
            if (position) {
                return position;
            }
        }
        return std::optional<PixelIndex>();
    };
    statistics.minimum_position = first(lowest);
    statistics.maximum_position = first(highest);
}

/// The noise of the domain's samples that count (ChannelStatistics::noise): the rectangle as a
/// plane of its own, its other pixels unusable.
template <typename InRange>
double domain_noise(const Domain& domain, const InRange& in_range,
                    const ExecutionContext& context) {
    const PixelRectangle& area = domain.rectangle;
    const detail::PlaneSize size{area.width, area.height};
    const std::size_t rows = domain.rows_per_block();
    ExecutionContext quiet = context;
    quiet.progress = nullptr;
    detail::PlaneBuffer copy;
    std::span<const float> plane = domain.plane;
    if (size.count() != domain.plane.size()) {
        copy.resize(size.count());
        detail::parallel_for(area.height, rows, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t row = begin; row < end; ++row) {
                const auto source =
                    domain.plane.subspan((area.y + row) * domain.width + area.x, area.width);
                std::copy(source.begin(), source.end(),
                          copy.begin() + static_cast<std::ptrdiff_t>(row * area.width));
            }
        });
        plane = copy;
    }
    std::vector<std::uint8_t> usable(size.count());
    std::atomic<bool> all{true};
    detail::parallel_for(area.height, rows, quiet, [&](std::size_t begin, std::size_t end) {
        bool every = true;
        for (std::size_t row = begin; row < end; ++row) {
            for (std::size_t x = 0; x < area.width; ++x) {
                const std::size_t i = (area.y + row) * domain.width + area.x + x;
                const float sample = domain.plane[i];
                const bool use = domain.chosen(i) && std::isfinite(sample) && in_range(sample);
                usable[row * area.width + x] = use ? 1 : 0;
                every = every && use;
            }
        }
        if (!every) {
            all.store(false, std::memory_order_relaxed);
        }
    });
    if (all.load()) {
        usable.clear();
    }
    return detail::noise_sigma(plane, size, usable, context);
}

/// The statistics of the domain of a plane, as image_statistics gives them for one channel.
template <typename InRange>
ChannelStatistics domain_statistics(const Domain& domain, const InRange& in_range,
                                    const StatisticsSet& set, const ExecutionContext& context) {
    const Needs needs = needs_of(set);
    const PixelRectangle& area = domain.rectangle;
    // Whole rows without a mask lie in the plane one after the other: no copy is needed.
    const bool contiguous = domain.mask.empty() && area.width == domain.width;
    // Shares of the progress range, roughly by the time each part takes.
    std::vector<double> weights;
    if (!contiguous) {
        weights.push_back(1.0);
    }
    weights.push_back(2.0);
    for (const auto& [needed, weight] :
         {std::pair{needs.median, 3.0}, std::pair{needs.mad, 5.0},
          std::pair{needs.average_deviation, 1.0}, std::pair{needs.biweight, 1.0},
          std::pair{needs.positions, 1.0}, std::pair{needs.noise, 6.0}}) {
        if (needed) {
            weights.push_back(weight);
        }
    }
    ProgressSteps steps(context, weights);
    detail::PlaneBuffer gathered;
    std::span<const float> samples;
    if (contiguous) {
        samples = domain.plane.subspan(area.y * domain.width, area.height * domain.width);
    } else {
        gathered = gather(domain, steps.next());
        samples = gathered;
    }
    ChannelStatistics statistics = span_statistics(samples, in_range, needs, steps);
    if (statistics.count == 0) {
        context.report_progress(1.0);
        return statistics;
    }
    // The copy is not needed any more; the noise needs planes of its own.
    detail::PlaneBuffer().swap(gathered);
    if (needs.positions) {
        find_extremes(domain, in_range, statistics, steps.next());
    }
    if (needs.noise) {
        statistics.noise = domain_noise(domain, in_range, steps.next());
    }
    context.report_progress(1.0);
    return statistics;
}

/// Throws std::invalid_argument for options that do not fit an image of the size.
void check_options(std::size_t width, std::size_t height, const StatisticsOptions& options) {
    if (const auto& region = options.region) {
        if (region->width == 0 || region->height == 0) {
            throw std::invalid_argument("the region of the statistics is empty");
        }
        if (region->x > width || region->width > width - region->x || region->y > height ||
            region->height > height - region->y) {
            throw std::invalid_argument(
                "the region of the statistics does not lie within the image of " +
                std::to_string(width) + " x " + std::to_string(height) + " pixels");
        }
    }
    if (const auto& range = options.range) {
        if (!(std::isfinite(range->low) && std::isfinite(range->high) &&
              range->low < range->high)) {
            throw std::invalid_argument(
                "the range of the statistics needs finite limits, the low one below the high one");
        }
    }
    if (!options.mask.empty() && options.mask.size() != width * height) {
        throw std::invalid_argument("the mask of the statistics does not have the image's size");
    }
}

/// The statistics of one plane of width x height samples with the options, which were checked.
ChannelStatistics plane_statistics(std::span<const float> plane, std::size_t width,
                                   std::size_t height, const StatisticsOptions& options,
                                   const ExecutionContext& context) {
    Domain domain;
    domain.plane = plane;
    domain.width = width;
    domain.rectangle = options.region.value_or(PixelRectangle{0, 0, width, height});
    domain.mask = options.mask;
    domain.inverted = options.mask_inverted;
    if (const auto& range = options.range) {
        return domain_statistics(domain, OpenRange{range->low, range->high}, options.compute,
                                 context);
    }
    return domain_statistics(domain, WholeRange{}, options.compute, context);
}

/// Number of finite samples from lower to upper (inclusive), counted per block in parallel and
/// added in block order.
std::size_t count_in_range(std::span<const float> samples, double lower, double upper,
                           const ExecutionContext& context) {
    const std::size_t blocks = (samples.size() + block_size - 1) / block_size;
    std::vector<std::size_t> counts(blocks, 0);
    detail::parallel_for(samples.size(), block_size, context,
                         [&](std::size_t begin, std::size_t end) {
                             std::size_t count = 0;
                             for (std::size_t i = begin; i < end; ++i) {
                                 const double value = samples[i];
                                 // NaN fails both comparisons; infinities fail one of them, since
                                 // the bounds are finite.
                                 count += value >= lower && value <= upper ? 1U : 0U;
                             }
                             counts[begin / block_size] = count;
                         });
    std::size_t total = 0;
    for (const std::size_t count : counts) {
        total += count;
    }
    return total;
}

} // namespace

namespace detail {

RangeStatistics range_median(std::span<const float> samples, double lower, double upper,
                             const ExecutionContext& context) {
    RangeStatistics statistics;
    if (!(std::isfinite(lower) && std::isfinite(upper) && lower <= upper)) {
        context.report_progress(1.0);
        return statistics;
    }
    statistics.count = count_in_range(samples, lower, upper, context.part(0.0, 0.2));
    if (statistics.count == 0) {
        context.report_progress(1.0);
        return statistics;
    }
    const std::size_t rank = (statistics.count - 1) / 2;
    const bool even = statistics.count % 2 == 0;

    const auto key_of_sample = [lower, upper](float sample, std::uint32_t& key) {
        const double value = sample;
        return value >= lower && value <= upper && sample_key(sample, key);
    };
    const auto median_keys = select_sample_ranks<std::uint32_t>(
        samples, statistics.count, rank, even, key_of_sample, context.part(0.2, 1.0));
    statistics.median =
        even ? (sample_from_key(median_keys.at_rank) + sample_from_key(median_keys.at_next_rank)) *
                   0.5
             : sample_from_key(median_keys.at_rank);
    return statistics;
}

std::size_t range_count(std::span<const float> samples, double lower, double upper,
                        const ExecutionContext& context) {
    if (!(std::isfinite(lower) && std::isfinite(upper) && lower <= upper)) {
        return 0;
    }
    return count_in_range(samples, lower, upper, context);
}

RangeStatistics range_statistics(std::span<const float> samples, double lower, double upper,
                                 const ExecutionContext& context) {
    RangeStatistics statistics = range_median(samples, lower, upper, context.part(0.0, 0.5));
    if (statistics.count == 0) {
        context.report_progress(1.0);
        return statistics;
    }
    const std::size_t rank = (statistics.count - 1) / 2;
    const bool even = statistics.count % 2 == 0;
    const double median = statistics.median;

    const auto deviation_of = [lower, upper, median](float sample, std::uint64_t& key) {
        const double value = sample;
        if (!(value >= lower && value <= upper)) {
            return false;
        }
        key = deviation_key(std::abs(value - median));
        return true;
    };
    const auto mad_keys = select_sample_ranks<std::uint64_t>(samples, statistics.count, rank, even,
                                                             deviation_of, context.part(0.5, 1.0));
    statistics.mad =
        even ? (deviation_from_key(mad_keys.at_rank) + deviation_from_key(mad_keys.at_next_rank)) *
                   0.5
             : deviation_from_key(mad_keys.at_rank);
    return statistics;
}

std::size_t finite_count(std::span<const float> samples, const ExecutionContext& context) {
    return count_in_range(samples, -std::numeric_limits<float>::max(),
                          std::numeric_limits<float>::max(), context);
}

double finite_sample_at_rank(std::span<const float> samples, std::size_t count, std::size_t rank,
                             const ExecutionContext& context) {
    const auto key_of_sample = [](float sample, std::uint32_t& key) {
        return sample_key(sample, key);
    };
    return sample_from_key(
        select_sample_ranks<std::uint32_t>(samples, count, rank, false, key_of_sample, context)
            .at_rank);
}

RangeStatistics rounded_deviation_statistics(std::span<const float> samples, std::size_t count,
                                             const ExecutionContext& context) {
    RangeStatistics statistics;
    statistics.count = count;
    if (count == 0) {
        context.report_progress(1.0);
        return statistics;
    }
    const std::size_t rank = (count - 1) / 2;
    const bool even = count % 2 == 0;
    const auto key_of_sample = [](float sample, std::uint32_t& key) {
        return sample_key(sample, key);
    };
    const auto median_keys = select_sample_ranks<std::uint32_t>(
        samples, count, rank, even, key_of_sample, context.part(0.0, 0.5));
    const double median =
        even ? (sample_from_key(median_keys.at_rank) + sample_from_key(median_keys.at_next_rank)) *
                   0.5
             : sample_from_key(median_keys.at_rank);
    statistics.median = median;

    // The bits of a float at or above 0 (+infinity included) order as its values do.
    const auto deviation_of = [median](float sample, std::uint32_t& key) {
        if (!std::isfinite(sample)) {
            return false;
        }
        const auto deviation = static_cast<float>(std::abs(static_cast<double>(sample) - median));
        std::memcpy(&key, &deviation, sizeof(key));
        return true;
    };
    const auto deviation_value = [](std::uint32_t key) {
        float deviation = 0.0F;
        std::memcpy(&deviation, &key, sizeof(deviation));
        return static_cast<double>(deviation);
    };
    const auto mad_keys = select_sample_ranks<std::uint32_t>(samples, count, rank, even,
                                                             deviation_of, context.part(0.5, 1.0));
    statistics.mad =
        even ? (deviation_value(mad_keys.at_rank) + deviation_value(mad_keys.at_next_rank)) * 0.5
             : deviation_value(mad_keys.at_rank);
    return statistics;
}

std::optional<ClippedBackground> clipped_background(std::span<const float> samples,
                                                    double tolerance, double ceiling,
                                                    const ExecutionContext& context) {
    // The clipping stops after this many rounds, or when the level moves by at most this share
    // of the noise (as in neutral_background).
    constexpr int max_rounds = 10;
    constexpr double settled_fraction = 0.001;
    double lower = -std::numeric_limits<double>::max();
    double upper = ceiling;
    std::size_t count = 0;
    std::optional<ClippedBackground> found;
    for (int round = 0; round < max_rounds; ++round) {
        const ExecutionContext part = context.part(static_cast<double>(round) / max_rounds,
                                                   static_cast<double>(round + 1) / max_rounds);
        const RangeStatistics statistics = range_statistics(samples, lower, upper, part);
        if (statistics.count == 0) {
            break;
        }
        const double noise = mad_to_standard_deviation * statistics.mad;
        const bool settled =
            found && std::abs(statistics.median - found->level) <= settled_fraction * noise;
        found = ClippedBackground{.level = statistics.median, .noise = noise};
        if (statistics.count == count || settled) {
            break;
        }
        count = statistics.count;
        const double width = tolerance * noise;
        const double next_lower = statistics.median - width;
        const double next_upper = std::min(ceiling, statistics.median + width);
        if (next_lower == lower && next_upper == upper) {
            break;
        }
        lower = next_lower;
        upper = next_upper;
    }
    context.report_progress(1.0);
    return found;
}

} // namespace detail

std::vector<ChannelStatistics> image_statistics(const Image& image,
                                                const ExecutionContext& context) {
    return image_statistics(image, StatisticsOptions{}, context);
}

std::vector<ChannelStatistics> image_statistics(const Image& image,
                                                const StatisticsOptions& options,
                                                const ExecutionContext& context) {
    check_options(image.width(), image.height(), options);
    std::vector<ChannelStatistics> result;
    result.reserve(image.channels());
    const double channels = static_cast<double>(image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const double index = static_cast<double>(c);
        result.push_back(
            plane_statistics(image.plane(c), image.width(), image.height(), options,
                             context.part(index / channels, (index + 1.0) / channels)));
    }
    context.report_progress(1.0);
    return result;
}

ChannelStatistics luminance_statistics(const Image& image, const StatisticsOptions& options,
                                       const ExecutionContext& context) {
    if (image.channels() != 3) {
        throw ProcessError("The luminance needs an image of three channels, red, green and blue; "
                           "this one has " +
                           std::to_string(image.channels()) + ".");
    }
    check_options(image.width(), image.height(), options);
    const std::vector<float> luminance = detail::brightness_plane(image, context.part(0.0, 0.1));
    const ChannelStatistics statistics =
        plane_statistics(luminance, image.width(), image.height(), options, context.part(0.1, 1.0));
    context.report_progress(1.0);
    return statistics;
}

} // namespace starbench
