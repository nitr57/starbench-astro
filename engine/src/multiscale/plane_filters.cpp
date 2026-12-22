// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/plane_filters.h"

#include "multiscale/fourier.h"
#include "process/float_result.h"
#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace starbench::detail {

namespace {

/// Rows per block of the row passes.
constexpr std::size_t rows_per_block = 8;

/// Columns per strip of the column passes: a strip of all rows is copied into working memory,
/// filtered there and written back. 64 columns keep the strip of a tall image within a few
/// megabytes, and each row of the strip long enough for vector instructions.
constexpr std::size_t strip_width = 64;

std::size_t strip_count(std::size_t width) { return (width + strip_width - 1) / strip_width; }

/// Samples per block of the whole-plane helpers.
constexpr std::size_t samples_per_block = std::size_t{1} << 16U;

/// The context without its progress callback, for the whole-plane helpers.
ExecutionContext quiet(const ExecutionContext& context) {
    ExecutionContext result = context;
    result.progress = {};
    return result;
}

/// Positions of the samples of a line extended by reach samples on each side.
std::vector<std::size_t> extended_positions(std::size_t n, std::size_t reach) {
    std::vector<std::size_t> positions(n + 2 * reach);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        positions[i] =
            mirror_index(static_cast<std::ptrdiff_t>(i) - static_cast<std::ptrdiff_t>(reach), n);
    }
    return positions;
}

/// One pass of the kernel over a line of length n held in the extended buffer values of length
/// n + 2 reach, sample i of the line at position i + reach. Adds the weighted sums into sums (of
/// length n), which the caller has set to 0. The certainties of normalised convolution are summed
/// in the same way, by a call of their own.
void convolve_line(const SymmetricKernel& kernel, std::size_t reach, std::size_t n,
                   const float* values, double* sums) {
    const std::size_t spacing = kernel.spacing;
    const double* w = kernel.weights.data();
    {
        const double centre = w[0];
        const float* v = values + reach;
        for (std::size_t i = 0; i < n; ++i) {
            sums[i] += centre * static_cast<double>(v[i]);
        }
    }
    for (std::size_t k = 1; k < kernel.weights.size(); ++k) {
        const double weight = w[k];
        const float* before = values + reach - k * spacing;
        const float* after = values + reach + k * spacing;
        for (std::size_t i = 0; i < n; ++i) {
            sums[i] += weight * (static_cast<double>(before[i]) + static_cast<double>(after[i]));
        }
    }
}

/// convolve_line for a kernel of three weights (that of the starlet transform among them), for n
/// samples side by side, sample i of the line at values[i] and its neighbours at multiples of
/// step on either side: the sums in one pass, with the additions of convolve_line in its order,
/// so the same bits.
void convolve_three(const double* w, std::size_t spacing, std::size_t step, std::size_t n,
                    const float* values, double* sums) {
    const auto near = static_cast<std::ptrdiff_t>(spacing * step);
    const auto far = 2 * near;
    for (std::size_t i = 0; i < n; ++i) {
        const float* v = values + i;
        double sum = 0.0;
        sum += w[0] * static_cast<double>(v[0]);
        sum += w[1] * (static_cast<double>(v[-near]) + static_cast<double>(v[near]));
        sum += w[2] * (static_cast<double>(v[-far]) + static_cast<double>(v[far]));
        sums[i] = sum;
    }
}

/// A row read into the extended buffers of convolve_line at the positions columns (from
/// extended_positions): with a mask, its unusable samples as 0 and the certainties 1 and 0;
/// without, the row itself is copied as it is between the reach on either side.
void extend_row(const float* row, const std::uint8_t* mask, const std::vector<std::size_t>& columns,
                std::size_t reach, std::vector<float>& values, std::vector<float>& certainties) {
    const std::size_t width = values.size() - 2 * reach;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const std::size_t x = columns[i];
        if (mask != nullptr) {
            const bool use = mask[x] != 0;
            values[i] = use ? row[x] : 0.0F;
            certainties[i] = use ? 1.0F : 0.0F;
        } else if (i == reach) {
            std::copy_n(row, width, values.data() + reach);
            i += width - 1;
        } else {
            values[i] = row[x];
        }
    }
}

/// The sums of n samples of a row held in the extended buffer of convolve_line: by
/// convolve_three for a kernel of three weights, else by convolve_line.
void convolve_row(const SymmetricKernel& kernel, std::size_t reach, std::size_t n,
                  const float* values, double* sums) {
    if (kernel.weights.size() == 3) {
        convolve_three(kernel.weights.data(), kernel.spacing, 1, n, values + reach, sums);
        return;
    }
    std::fill_n(sums, n, 0.0);
    convolve_line(kernel, reach, n, values, sums);
}

/// The samples begin to end - 1 of a row; none where end is not above begin.
struct Stretch {
    std::size_t begin = 0;
    std::size_t end = 0;
};

/// The sums of the weights of a row whose certainties the extended buffer holds, as floats: full
/// where every sample within the reach is usable, and summed only around the unusable ones. Only
/// the stretch returned is written to out; the sums before and after it are full.
Stretch row_weights(const SymmetricKernel& kernel, std::size_t reach, std::size_t n, float full,
                    const std::vector<float>& certainties, std::vector<double>& sums, float* out) {
    // The certainty at position i of the buffer takes part in the results i - 2 reach .. i. The
    // stretches of results that an unusable sample takes part in, joined where they meet.
    Stretch written;
    Stretch current;
    const auto sum_current = [&] {
        if (current.begin >= current.end) {
            return;
        }
        if (written.begin >= written.end) {
            written.begin = current.begin;
        } else {
            std::fill(out + written.end, out + current.begin, full);
        }
        convolve_row(kernel, reach, current.end - current.begin,
                     certainties.data() + current.begin, sums.data());
        for (std::size_t x = current.begin; x < current.end; ++x) {
            out[x] = static_cast<float>(sums[x - current.begin]);
        }
        written.end = current.end;
    };
    for (std::size_t i = 0; i < certainties.size(); ++i) {
        if (certainties[i] != 0.0F) {
            continue;
        }
        const std::size_t first = i > 2 * reach ? i - 2 * reach : 0;
        if (first > current.end) {
            sum_current();
            current.begin = first;
        }
        current.end = std::min(i + 1, n);
    }
    sum_current();
    return written;
}

/// Columns per strip of the column pass of wide kernels: a strip holds 16 columns of all rows (64
/// bytes of each row, read and written whole), copied out of the plane and back.
constexpr std::size_t wide_strip_width = 16;

/// Line pairs per block of the row pass of wide kernels.
constexpr std::size_t pairs_per_block = 4;

/// The width of a range of magnitudes of the Fourier path, in binary orders: samples whose
/// exponents (std::ilogb) lie in one range of this many are transformed together. 8 where the
/// transform of the kernel is computed with a 64-bit significand (long double of the x86
/// compilers), 3 where long double is double (the compilers for Windows and for ARM macOS): the
/// error of the transform is then larger, and narrower ranges keep the bound of WideLines.
constexpr int magnitude_bits = std::numeric_limits<long double>::digits >= 64 ? 8 : 3;

/// The exponent added before dividing by magnitude_bits, so that every exponent of a double
/// gives a range from 0.
constexpr int magnitude_offset = 1100;

/// The number of ranges of magnitudes of finite samples.
constexpr std::size_t magnitude_ranges = (2 * magnitude_offset) / magnitude_bits + 1;

/// The range of infinite and NaN samples (which a pass can meet where a kernel sums finite
/// samples beyond the largest float): always added tap by tap, as the direct sums add them.
constexpr std::size_t nonfinite_range = magnitude_ranges;

/// The range of magnitudes of a sample other than 0.
std::size_t magnitude_range(double value) {
    if (!std::isfinite(value)) {
        return nonfinite_range;
    }
    return static_cast<std::size_t>((std::ilogb(value) + magnitude_offset) / magnitude_bits);
}

/// Working memory of WideLines, one per thread.
struct WideScratch {
    std::array<std::vector<double>, 2> extended;
    std::array<std::vector<std::uint16_t>, 2> ranges;
    std::array<std::vector<std::uint32_t>, 2> prefix;
    std::array<std::vector<std::uint32_t>, 2> counts;
    std::vector<ComplexSample> line;
};

/// The sums of a wide kernel along lines of n samples, extended by the mirror rule: smooth_plane
/// beyond largest_direct_taps. Two ways, chosen by their cost for the line's length:
///
/// - Folded sums. The extended line repeats with the period P = 2 (n - 1) (1 for n = 1), so the
///   weights of the taps that fall on one position of a period are added first (the folded
///   kernel, P weights) and each result is a direct sum of P terms, whose cost does not grow
///   with the reach. Used where P is below the kernel's 2 K + 1 taps and 2 n P operations (a
///   product and a sum per term) cost no more than a transform's 5 N log2 N: at sigma 101 for
///   lines up to 113 samples, at sigma 5000 up to 1145; a longer line shorter than the kernel is
///   transformed.
/// - The Fourier transform (multiscale/fourier.h), two lines at a time, the samples taken in
///   ranges of magnitudes of 2^b each (b = magnitude_bits): the samples of one range form a line
///   of their own, the others 0, and its convolution is kept only for the results with a sample
///   of that range within their reach (counted exactly), so that a sample far brighter than a
///   result's own neighbourhood does not reach it through the rounding of the transform. A range
///   with so few samples that adding their taps one by one costs less than the transform pair is
///   added so, as the direct sums do: below 3 N log2 N / (2 K + 1) samples of both lines. (The
///   model of 5 N log2 N operations each way against 2 (2 K + 1) per sample would put the
///   threshold at 5 N log2 N / (2 K + 1); measured, the transforms are relatively faster, the
///   crossover lying at 0.6 to 0.73 of that for sigma 101 to 5000.) Infinite and NaN samples
///   are added so too. The bound of multiscale/fourier.h for a range whose samples are below 2^b
///   times the largest sample M within a result's reach, summed over that range and the lower
///   ones (2^b + 1 + 2^-b + ... = 2^b / (1 - 2^-b) times M), puts each result within
///   2^b / (1 - 2^-b) B M of the exact sum, B the bound of fourier.h per largest sample: for
///   extended lines of up to 2^20 samples below 2.93e-8 M with b = 8 and a 64-bit significand,
///   below 2.32e-8 M with b = 3 and the spectrum in double; within 3e-8 M either way. The bound
///   grows with the length beyond (at 2^25: 2.2e-7 M, and 9e-7 M with the spectrum in double).
class WideLines {
  public:
    WideLines(const SymmetricKernel& kernel, std::size_t n)
        : kernel_(kernel), n_(n), taps_(kernel.weights.size() - 1), reach_(kernel.reach()) {
        smallest_ = kernel.weights.front();
        total_ = kernel.weights.front();
        for (std::size_t k = 1; k < kernel.weights.size(); ++k) {
            smallest_ = std::min(smallest_, kernel.weights[k]);
            total_ += 2.0 * kernel.weights[k];
        }
        period_ = n > 1 ? 2 * (n - 1) : 1;
        const std::size_t length = fourier_length(n + 2 * reach_);
        const auto log_length = static_cast<double>(std::countr_zero(length));
        // Operations per line pair: a transform, about 5 N log2 N, against P products and
        // additions per result of the line.
        const double transform_cost = 5.0 * static_cast<double>(length) * log_length;
        const double folded_cost = 2.0 * static_cast<double>(n) * static_cast<double>(period_);
        folded_ = period_ < 2 * reach_ + 1 && folded_cost <= transform_cost;
        if (folded_) {
            folded_weights_.assign(period_, 0.0);
            // Tap k reaches position (i + k spacing) mod P of the period; the weight of each
            // position of the period is the sum of the weights of the taps that fall on it, in the
            // order of k from -K to K.
            const auto period = static_cast<std::ptrdiff_t>(period_);
            for (std::ptrdiff_t k = -static_cast<std::ptrdiff_t>(taps_);
                 k <= static_cast<std::ptrdiff_t>(taps_); ++k) {
                std::ptrdiff_t d = (k * static_cast<std::ptrdiff_t>(kernel.spacing)) % period;
                if (d < 0) {
                    d += period;
                }
                folded_weights_[static_cast<std::size_t>(d)] +=
                    kernel.weights[static_cast<std::size_t>(std::abs(k))];
            }
            positions_.resize(2 * period_);
            for (std::size_t t = 0; t < positions_.size(); ++t) {
                positions_[t] = mirror_index(static_cast<std::ptrdiff_t>(t), n);
            }
            return;
        }
        positions_ = extended_positions(n, reach_);
        convolution_.emplace(kernel, length);
        // A range of at most this many samples (of both lines) is added tap by tap (see above).
        direct_samples_ =
            static_cast<std::size_t>(0.6 * transform_cost / static_cast<double>(2 * taps_ + 1));
    }

    [[nodiscard]] double smallest_weight() const noexcept { return smallest_; }
    [[nodiscard]] double total_weight() const noexcept { return total_; }

    /// The sums of the taps of the n samples of one or two lines (sample i of a line from
    /// first(i), second(i)), into sums[0] and, with two, sums[1] (n values each, overwritten).
    template <typename First, typename Second>
    void sums(WideScratch& scratch, bool two, First first, Second second,
              std::array<double*, 2> sums) const {
        const std::size_t lines = two ? 2 : 1;
        for (std::size_t l = 0; l < lines; ++l) {
            std::vector<double>& extended = scratch.extended[l];
            extended.resize(positions_.size());
            for (std::size_t i = 0; i < positions_.size(); ++i) {
                extended[i] = l == 0 ? first(positions_[i]) : second(positions_[i]);
            }
        }
        if (folded_) {
            for (std::size_t l = 0; l < lines; ++l) {
                const double* extended = scratch.extended[l].data();
                for (std::size_t x = 0; x < n_; ++x) {
                    double sum = 0.0;
                    for (std::size_t d = 0; d < period_; ++d) {
                        sum += folded_weights_[d] * extended[x + d];
                    }
                    sums[l][x] = sum;
                }
            }
            return;
        }
        transformed_sums(scratch, lines, sums);
    }

  private:
    void transformed_sums(WideScratch& scratch, std::size_t lines,
                          std::array<double*, 2> sums) const {
        const std::size_t extended = positions_.size();
        std::array<std::size_t, magnitude_ranges + 1> occupied{};
        for (std::size_t l = 0; l < lines; ++l) {
            std::vector<std::uint16_t>& ranges = scratch.ranges[l];
            ranges.resize(extended);
            for (std::size_t i = 0; i < extended; ++i) {
                const double v = scratch.extended[l][i];
                ranges[i] = v == 0.0 ? std::uint16_t{0xFFFF}
                                     : static_cast<std::uint16_t>(magnitude_range(v));
                if (v != 0.0) {
                    ++occupied[ranges[i]];
                }
            }
            std::fill_n(sums[l], n_, 0.0);
        }
        const auto taps = static_cast<std::ptrdiff_t>(taps_);
        const auto spacing = static_cast<std::ptrdiff_t>(kernel_.spacing);
        const auto reach = static_cast<std::ptrdiff_t>(reach_);
        const auto n = static_cast<std::ptrdiff_t>(n_);
        for (std::size_t r = 0; r <= magnitude_ranges; ++r) {
            if (occupied[r] == 0) {
                continue;
            }
            if (occupied[r] <= direct_samples_ || r == nonfinite_range) {
                // Tap by tap: the sample at position p of the extended line is tap k of the
                // result x = p - reach - k spacing.
                for (std::size_t l = 0; l < lines; ++l) {
                    for (std::size_t i = 0; i < extended; ++i) {
                        if (scratch.ranges[l][i] != r) {
                            continue;
                        }
                        const double v = scratch.extended[l][i];
                        const auto p = static_cast<std::ptrdiff_t>(i) - reach;
                        for (std::ptrdiff_t k = -taps; k <= taps; ++k) {
                            const std::ptrdiff_t x = p - k * spacing;
                            if (x >= 0 && x < n) {
                                sums[l][x] +=
                                    kernel_.weights[static_cast<std::size_t>(std::abs(k))] * v;
                            }
                        }
                    }
                }
                continue;
            }
            std::vector<ComplexSample>& line = scratch.line;
            line.assign(convolution_->length(), ComplexSample{});
            for (std::size_t i = 0; i < extended; ++i) {
                if (scratch.ranges[0][i] == r) {
                    line[i].re = scratch.extended[0][i];
                }
                if (lines == 2 && scratch.ranges[1][i] == r) {
                    line[i].im = scratch.extended[1][i];
                }
            }
            convolution_->apply(line);
            for (std::size_t l = 0; l < lines; ++l) {
                count(scratch.prefix[l], scratch.counts[l], scratch.ranges[l], r);
                for (std::size_t x = 0; x < n_; ++x) {
                    if (scratch.counts[l][x] != 0) {
                        const ComplexSample sum = line[x + reach_];
                        sums[l][x] += l == 0 ? sum.re : sum.im;
                    }
                }
            }
        }
    }

    /// The number of samples of the range r within the reach of each result, exactly, into
    /// counts (n values), from the ranges of the extended line.
    void count(std::vector<std::uint32_t>& prefix, std::vector<std::uint32_t>& counts,
               const std::vector<std::uint16_t>& ranges, std::size_t r) const {
        // Sums along each residue class of the spacing: prefix[i] = flag(i) + prefix[i - s].
        const std::size_t s = kernel_.spacing;
        prefix.resize(ranges.size());
        for (std::size_t i = 0; i < ranges.size(); ++i) {
            prefix[i] = (ranges[i] == r ? 1U : 0U) + (i >= s ? prefix[i - s] : 0U);
        }
        counts.resize(n_);
        // The taps of result x lie at x, x + s, ..., x + 2 reach of the extended line.
        for (std::size_t x = 0; x < n_; ++x) {
            counts[x] = prefix[x + 2 * reach_] - (x >= s ? prefix[x - s] : 0U);
        }
    }

    const SymmetricKernel& kernel_;
    std::size_t n_;
    std::size_t taps_;
    std::size_t reach_;
    std::size_t period_ = 1;
    bool folded_ = false;
    std::vector<double> folded_weights_;
    /// Folded: the positions of two periods; transformed: those of the extended line.
    std::vector<std::size_t> positions_;
    std::optional<SymmetricConvolution> convolution_;
    std::size_t direct_samples_ = 0;
    double smallest_ = 0.0;
    double total_ = 0.0;
};

/// The smallest and the largest usable sample of a plane (0 and 0 if there is none).
std::array<double, 2> plane_range(std::span<const float> plane,
                                  std::span<const std::uint8_t> usable,
                                  const ExecutionContext& context) {
    std::mutex mutex;
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    parallel_for(plane.size(), samples_per_block, quiet(context),
                 [&](std::size_t begin, std::size_t end) {
                     double l = std::numeric_limits<double>::infinity();
                     double h = -std::numeric_limits<double>::infinity();
                     for (std::size_t i = begin; i < end; ++i) {
                         if (usable.empty() || usable[i] != 0) {
                             l = std::min(l, static_cast<double>(plane[i]));
                             h = std::max(h, static_cast<double>(plane[i]));
                         }
                     }
                     const std::lock_guard lock(mutex);
                     low = std::min(low, l);
                     high = std::max(high, h);
                 });
    return low <= high ? std::array<double, 2>{low, high} : std::array<double, 2>{0.0, 0.0};
}

/// smooth_plane for a kernel beyond largest_direct_taps, by WideLines; the arguments are checked,
/// and the plane is not empty.
void smooth_plane_wide(std::span<const float> source, std::span<float> target, PlaneSize size,
                       const SymmetricKernel& kernel, std::span<const std::uint8_t> usable,
                       std::vector<float>& denominators, const ExecutionContext& context) {
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    const bool masked = !usable.empty();
    // The exact sums of positive weights stay within the range of the samples they add: the row
    // sums within total times it, the results (and the weighted means of normalised convolution)
    // within the range of what they add. Results are kept within these ranges against rounding.
    const bool positive = std::all_of(kernel.weights.begin(), kernel.weights.end(),
                                      [](double w) { return w >= 0.0; });
    const std::array<double, 2> source_range = plane_range(source, usable, context);

    // Row pass: source -> target (and the sums of the weights -> denominators), rows y and y + 1
    // together. Both rows are read before either is written, so target may be source.
    const WideLines rows(kernel, width);
    const double row_low = rows.total_weight() * source_range[0];
    const double row_high = rows.total_weight() * source_range[1];
    parallel_for(
        (height + 1) / 2, pairs_per_block, context.part(0.0, 0.5),
        [&](std::size_t begin, std::size_t end) {
            WideScratch scratch;
            std::array<std::vector<double>, 2> values{std::vector<double>(width),
                                                      std::vector<double>(width)};
            std::array<std::vector<double>, 2> weights;
            if (masked) {
                weights = {std::vector<double>(width), std::vector<double>(width)};
            }
            for (std::size_t pair = begin; pair < end; ++pair) {
                const std::size_t y = 2 * pair;
                const bool two = y + 1 < height;
                const float* row0 = source.data() + y * width;
                const float* row1 = two ? row0 + width : row0;
                const std::uint8_t* mask0 = masked ? usable.data() + y * width : nullptr;
                const std::uint8_t* mask1 = masked && two ? mask0 + width : mask0;
                const auto value = [](const float* row, const std::uint8_t* mask) {
                    return [=](std::size_t x) {
                        return mask == nullptr || mask[x] != 0 ? static_cast<double>(row[x]) : 0.0;
                    };
                };
                rows.sums(scratch, two, value(row0, mask0), value(row1, mask1),
                          {values[0].data(), values[1].data()});
                if (masked) {
                    const auto certainty = [](const std::uint8_t* mask) {
                        return [=](std::size_t x) { return mask[x] != 0 ? 1.0 : 0.0; };
                    };
                    rows.sums(scratch, two, certainty(mask0), certainty(mask1),
                              {weights[0].data(), weights[1].data()});
                }
                for (std::size_t line = 0; line < (two ? 2U : 1U); ++line) {
                    float* out = target.data() + (y + line) * width;
                    float* den = masked ? denominators.data() + (y + line) * width : nullptr;
                    for (std::size_t x = 0; x < width; ++x) {
                        double s = values[line][x];
                        if (masked) {
                            // 0 exactly where no usable sample lies within the reach (the sums
                            // above keep no rounding there), otherwise, for weights of at least
                            // 0, at least the smallest weight.
                            double w = weights[line][x];
                            if (w != 0.0 && positive) {
                                w = std::clamp(w, rows.smallest_weight(), rows.total_weight());
                            }
                            den[x] = static_cast<float>(w);
                        } else if (positive) {
                            s = std::clamp(s, row_low, row_high);
                        }
                        out[x] = float_result(s);
                    }
                }
            }
        });

    // Column pass, in place in target, over strips of columns: a strip of all rows is copied into
    // working memory, its columns summed two at a time, and the strip written back.
    const WideLines columns(kernel, height);
    const std::array<double, 2> row_range =
        masked ? source_range : plane_range(target, {}, context);
    const double low = masked ? row_range[0] : columns.total_weight() * row_range[0];
    const double high = masked ? row_range[1] : columns.total_weight() * row_range[1];
    const double least_weight = 0.5 * columns.smallest_weight() * columns.smallest_weight();
    const std::size_t strips = (width + wide_strip_width - 1) / wide_strip_width;
    parallel_for(strips, 1, context.part(0.5, 1.0), [&](std::size_t begin, std::size_t end) {
        WideScratch scratch;
        std::vector<float> strip;
        std::vector<float> strip_weights;
        std::array<std::vector<double>, 2> values{std::vector<double>(height),
                                                  std::vector<double>(height)};
        std::array<std::vector<double>, 2> weights;
        if (masked) {
            weights = {std::vector<double>(height), std::vector<double>(height)};
        }
        for (std::size_t s = begin; s < end; ++s) {
            const std::size_t x0 = s * wide_strip_width;
            const std::size_t n = std::min(wide_strip_width, width - x0);
            strip.resize(height * n);
            if (masked) {
                strip_weights.resize(height * n);
            }
            for (std::size_t y = 0; y < height; ++y) {
                std::copy_n(target.data() + y * width + x0, n, strip.data() + y * n);
                if (masked) {
                    std::copy_n(denominators.data() + y * width + x0, n,
                                strip_weights.data() + y * n);
                }
            }
            for (std::size_t j = 0; j < n; j += 2) {
                const bool two = j + 1 < n;
                const std::size_t j1 = two ? j + 1 : j;
                const auto column = [n](const std::vector<float>& from, std::size_t c) {
                    return [&from, c, n](std::size_t y) {
                        return static_cast<double>(from[y * n + c]);
                    };
                };
                columns.sums(scratch, two, column(strip, j), column(strip, j1),
                             {values[0].data(), values[1].data()});
                if (masked) {
                    columns.sums(scratch, two, column(strip_weights, j), column(strip_weights, j1),
                                 {weights[0].data(), weights[1].data()});
                }
                // Each column's own samples are read above; the results go to the same places.
                for (std::size_t line = 0; line < (two ? 2U : 1U); ++line) {
                    const std::size_t c = j + line;
                    for (std::size_t y = 0; y < height; ++y) {
                        const double v = values[line][y];
                        if (!masked) {
                            strip[y * n + c] =
                                float_result(positive ? std::clamp(v, low, high) : v);
                            continue;
                        }
                        // The sum of the weights is 0 exactly where no usable sample lies within
                        // the reach of the result. Other kernels as the direct sums treat them.
                        const double w = weights[line][y];
                        if (!positive) {
                            strip[y * n + c] = w > 0.0 ? float_result(v / w) : 0.0F;
                            continue;
                        }
                        strip[y * n + c] =
                            w == 0.0 ? 0.0F
                                     : float_result(
                                           std::clamp(v / std::max(w, least_weight), low, high));
                    }
                }
            }
            for (std::size_t y = 0; y < height; ++y) {
                std::copy_n(strip.data() + y * n, n, target.data() + y * width + x0);
            }
        }
    });
}

} // namespace

bool smooths_directly(const SymmetricKernel& kernel) noexcept {
    return kernel.weights.size() <= largest_direct_taps + 1;
}

std::size_t mirror_index(std::ptrdiff_t i, std::size_t n) noexcept {
    if (n <= 1) {
        return 0;
    }
    const auto period = static_cast<std::ptrdiff_t>(2 * (n - 1));
    std::ptrdiff_t r = i % period;
    if (r < 0) {
        r += period;
    }
    const auto last = static_cast<std::ptrdiff_t>(n - 1);
    return static_cast<std::size_t>(r <= last ? r : period - r);
}

std::size_t SymmetricKernel::reach() const noexcept {
    return weights.empty() ? 0 : (weights.size() - 1) * spacing;
}

FullWeights full_weights(const SymmetricKernel& kernel) noexcept {
    // The additions of the direct sums, in their order.
    const auto sum = [&kernel](double certainty) {
        double total = 0.0;
        total += kernel.weights.front() * certainty;
        for (std::size_t k = 1; k < kernel.weights.size(); ++k) {
            total += kernel.weights[k] * (certainty + certainty);
        }
        return total;
    };
    const auto row = static_cast<float>(sum(1.0));
    return FullWeights{.row = row, .column = sum(static_cast<double>(row))};
}

bool all_finite(std::span<const float> plane) noexcept {
    return std::all_of(plane.begin(), plane.end(), [](float v) { return std::isfinite(v); });
}

std::vector<std::uint8_t> finite_mask(std::span<const float> plane) {
    if (all_finite(plane)) {
        return {};
    }
    std::vector<std::uint8_t> mask(plane.size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        mask[i] = std::isfinite(plane[i]) ? 1 : 0;
    }
    return mask;
}

bool all_finite(std::span<const float> plane, const ExecutionContext& context) {
    std::atomic<bool> finite{true};
    parallel_for(plane.size(), samples_per_block, quiet(context),
                 [&](std::size_t begin, std::size_t end) {
                     if (!all_finite(plane.subspan(begin, end - begin))) {
                         finite.store(false, std::memory_order_relaxed);
                     }
                 });
    return finite.load(std::memory_order_relaxed);
}

std::vector<std::uint8_t> finite_mask(std::span<const std::span<const float>> planes,
                                      const ExecutionContext& context) {
    const std::size_t count = planes.empty() ? 0 : planes.front().size();
    for (const auto plane : planes) {
        if (plane.size() != count) {
            throw std::invalid_argument("finite_mask: the planes differ in size");
        }
    }
    if (std::all_of(planes.begin(), planes.end(),
                    [&](std::span<const float> plane) { return all_finite(plane, context); })) {
        return {};
    }
    std::vector<std::uint8_t> mask(count);
    parallel_for(count, samples_per_block, quiet(context), [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            bool finite = true;
            for (const auto plane : planes) {
                finite = finite && std::isfinite(plane[i]);
            }
            mask[i] = finite ? 1 : 0;
        }
    });
    return mask;
}

void copy_plane(std::span<const float> source, std::span<float> target,
                const ExecutionContext& context) {
    if (source.size() != target.size()) {
        throw std::invalid_argument("copy_plane: sizes do not fit");
    }
    parallel_for(source.size(), samples_per_block, quiet(context),
                 [&](std::size_t begin, std::size_t end) {
                     std::copy(source.begin() + static_cast<std::ptrdiff_t>(begin),
                               source.begin() + static_cast<std::ptrdiff_t>(end),
                               target.begin() + static_cast<std::ptrdiff_t>(begin));
                 });
}

void fill_plane(std::span<float> target, float value, const ExecutionContext& context) {
    parallel_for(target.size(), samples_per_block, quiet(context),
                 [&](std::size_t begin, std::size_t end) {
                     std::fill(target.begin() + static_cast<std::ptrdiff_t>(begin),
                               target.begin() + static_cast<std::ptrdiff_t>(end), value);
                 });
}

void smooth_plane(std::span<const float> source, std::span<float> target, PlaneSize size,
                  const SymmetricKernel& kernel, std::span<const std::uint8_t> usable,
                  std::vector<float>& denominators, const ExecutionContext& context) {
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    if (source.size() != size.count() || target.size() != size.count() ||
        (!usable.empty() && usable.size() != size.count()) || kernel.weights.empty() ||
        kernel.spacing == 0) {
        throw std::invalid_argument("smooth_plane: sizes or kernel do not fit");
    }
    if (size.count() == 0) {
        return;
    }
    const bool masked = !usable.empty();
    if (!smooths_directly(kernel)) {
        if (masked) {
            denominators.resize(size.count());
        }
        smooth_plane_wide(source, target, size, kernel, usable, denominators, context);
        return;
    }
    const std::size_t reach = kernel.reach();
    const bool three = kernel.weights.size() == 3;
    // Where every sample within the reach is usable, the sums of the weights are these.
    const FullWeights full = full_weights(kernel);
    // The sums of the weights of each row that differ from the full one lie within its stretch of
    // partial; only there does row_sums hold them, so that the rest of its memory is not touched.
    std::vector<Stretch> partial(masked ? height : 0);
    PlaneBuffer row_sums(masked ? size.count() : 0);

    // Row pass: source -> target (and the sums of the weights -> row_sums). Each row is read into
    // an extended buffer first, so target may be source.
    const std::vector<std::size_t> columns = extended_positions(width, reach);
    parallel_for(
        height, rows_per_block, context.part(0.0, 0.5), [&](std::size_t begin, std::size_t end) {
            std::vector<float> values(width + 2 * reach);
            std::vector<float> certainties(masked ? width + 2 * reach : 0);
            std::vector<double> sums(width);
            for (std::size_t y = begin; y < end; ++y) {
                const float* row = source.data() + y * width;
                const std::uint8_t* mask = masked ? usable.data() + y * width : nullptr;
                // A row without an unusable sample is summed as one without a mask.
                const bool whole = !masked || std::memchr(mask, 0, width) == nullptr;
                extend_row(row, whole ? nullptr : mask, columns, reach, values, certainties);
                convolve_row(kernel, reach, width, values.data(), sums.data());
                float* out = target.data() + y * width;
                for (std::size_t x = 0; x < width; ++x) {
                    out[x] = float_result(sums[x]);
                }
                if (!whole) {
                    partial[y] = row_weights(kernel, reach, width, full.row, certainties, sums,
                                             row_sums.data() + y * width);
                }
            }
        });

    // Column pass, in place in target, over strips of columns. A strip of all rows is copied into
    // working memory with the rows extended by the mirror rule (as positions), then filtered row
    // by row of the strip.
    const std::vector<std::size_t> rows = extended_positions(height, reach);
    parallel_for(
        strip_count(width), 1, context.part(0.5, 1.0), [&](std::size_t begin, std::size_t end) {
            std::vector<float> strip;
            std::vector<float> strip_weights;
            // How many of the first i extended rows have a stretch of partial within the strip.
            std::vector<std::size_t> partial_rows(masked ? rows.size() + 1 : 0);
            std::vector<double> sums(strip_width);
            std::vector<double> weights(strip_width);
            // The sums of the rows of the strip around centre, n side by side.
            const auto convolve = [&](const float* centre, std::size_t n, double* out) {
                const double* w = kernel.weights.data();
                if (three) {
                    convolve_three(w, kernel.spacing, n, n, centre, out);
                    return;
                }
                std::fill_n(out, n, 0.0);
                const double middle = w[0];
                for (std::size_t i = 0; i < n; ++i) {
                    out[i] += middle * static_cast<double>(centre[i]);
                }
                for (std::size_t k = 1; k < kernel.weights.size(); ++k) {
                    const double weight = w[k];
                    const float* before = centre - k * kernel.spacing * n;
                    const float* after = centre + k * kernel.spacing * n;
                    for (std::size_t i = 0; i < n; ++i) {
                        out[i] += weight *
                                  (static_cast<double>(before[i]) + static_cast<double>(after[i]));
                    }
                }
            };
            for (std::size_t s = begin; s < end; ++s) {
                const std::size_t x0 = s * strip_width;
                const std::size_t n = std::min(strip_width, width - x0);
                const std::size_t extended = height + 2 * reach;
                strip.resize(extended * n);
                if (masked) {
                    strip_weights.resize(extended * n);
                }
                for (std::size_t i = 0; i < extended; ++i) {
                    const std::size_t y = rows[i];
                    std::copy_n(target.data() + y * width + x0, n, strip.data() + i * n);
                }
                if (masked) {
                    const auto within = [&](const Stretch& row) {
                        return Stretch{.begin = std::clamp(row.begin, x0, x0 + n),
                                       .end = std::clamp(row.end, x0, x0 + n)};
                    };
                    for (std::size_t i = 0; i < rows.size(); ++i) {
                        const Stretch part = within(partial[rows[i]]);
                        partial_rows[i + 1] = partial_rows[i] + (part.begin < part.end ? 1 : 0);
                    }
                    if (partial_rows.back() != 0) {
                        std::fill(strip_weights.begin(), strip_weights.end(), full.row);
                        for (std::size_t i = 0; i < rows.size(); ++i) {
                            const Stretch part = within(partial[rows[i]]);
                            if (part.begin < part.end) {
                                std::copy_n(row_sums.data() + rows[i] * width + part.begin,
                                            part.end - part.begin,
                                            strip_weights.data() + i * n + (part.begin - x0));
                            }
                        }
                    }
                }
                for (std::size_t y = 0; y < height; ++y) {
                    float* out = target.data() + y * width + x0;
                    convolve(strip.data() + (y + reach) * n, n, sums.data());
                    if (!masked) {
                        for (std::size_t i = 0; i < n; ++i) {
                            out[i] = float_result(sums[i]);
                        }
                        continue;
                    }
                    if (partial_rows[y + 2 * reach + 1] == partial_rows[y]) {
                        std::fill_n(weights.begin(), n, full.column);
                    } else {
                        convolve(strip_weights.data() + (y + reach) * n, n, weights.data());
                    }
                    for (std::size_t i = 0; i < n; ++i) {
                        out[i] = weights[i] > 0.0 ? float_result(sums[i] / weights[i]) : 0.0F;
                    }
                }
            }
        });
}

namespace {

/// local_minimum (Maximum false) and local_maximum (Maximum true), with the same steps: only the
/// comparison and the value beyond the plane differ.
template <bool Maximum>
void local_extreme(std::span<float> plane, PlaneSize size, std::size_t radius,
                   std::span<const std::uint8_t> usable, const ExecutionContext& context,
                   const char* name) {
    const std::size_t width = size.width;
    const std::size_t height = size.height;
    if (plane.size() != size.count() || (!usable.empty() && usable.size() != size.count())) {
        throw std::invalid_argument(std::string(name) + ": sizes do not fit");
    }
    if (size.count() == 0) {
        return;
    }
    // The value beyond the plane and of unusable samples, which no comparison picks.
    constexpr float outside =
        Maximum ? -std::numeric_limits<float>::infinity() : std::numeric_limits<float>::infinity();
    // The smaller (larger) of two samples, the first where they are equal (std::min, std::max).
    const auto pick = [](float a, float b) { return Maximum ? std::max(a, b) : std::min(a, b); };
    // Windows are clipped to the plane: the extension beyond it holds +infinity (-infinity for
    // the maximum). Each pass runs the minimum (maximum) over windows of 2 radius + 1 lines with
    // three comparisons per sample, whatever the radius (M. van Herk, Pattern Recognition
    // Letters 13 (1992), 517-521; J. Gil and M. Werman, IEEE Transactions on Pattern Analysis
    // and Machine Intelligence 15 (1993), 504-507): the extended line is cut into blocks of the
    // window's length; ahead holds the minimum from the start of a sample's block up to the sample,
    // behind the minimum from the sample to the end of its block. A window starting at e covers the
    // end of one block and the start of the next (or exactly one block), so its minimum is
    // min(behind[e], ahead[e + 2 radius]). Each element of the lines below is a group of n samples
    // side by side: one for the rows, a strip of columns for the columns.
    const std::size_t window = 2 * radius + 1;
    const auto window_minimum = [window, radius, pick](std::size_t lines, std::size_t n,
                                                       float* values, float* ahead, float* out,
                                                       std::size_t stride) {
        // values: lines + 2 radius groups of n, overwritten with behind. The result for line e
        // goes to out + e stride.
        const std::size_t extended = lines + 2 * radius;
        for (std::size_t e = 0; e < extended; ++e) {
            const float* v = values + e * n;
            float* a = ahead + e * n;
            if (e % window == 0) {
                std::copy_n(v, n, a);
            } else {
                const float* previous = a - n;
                for (std::size_t i = 0; i < n; ++i) {
                    a[i] = pick(previous[i], v[i]);
                }
            }
        }
        for (std::size_t e = extended - 1; e-- > 0;) {
            if (e % window != window - 1) {
                float* v = values + e * n;
                const float* next = v + n;
                for (std::size_t i = 0; i < n; ++i) {
                    v[i] = pick(v[i], next[i]);
                }
            }
        }
        for (std::size_t e = 0; e < lines; ++e) {
            const float* behind = values + e * n;
            const float* a = ahead + (e + 2 * radius) * n;
            float* o = out + e * stride;
            for (std::size_t i = 0; i < n; ++i) {
                o[i] = pick(behind[i], a[i]);
            }
        }
    };
    parallel_for(height, rows_per_block, context.part(0.0, 0.5),
                 [&](std::size_t begin, std::size_t end) {
                     std::vector<float> values(width + 2 * radius);
                     std::vector<float> ahead(width + 2 * radius);
                     for (std::size_t y = begin; y < end; ++y) {
                         float* row = plane.data() + y * width;
                         std::fill(values.begin(), values.end(), outside);
                         for (std::size_t x = 0; x < width; ++x) {
                             const bool use = usable.empty() || usable[y * width + x] != 0;
                             values[x + radius] = use ? row[x] : outside;
                         }
                         window_minimum(width, 1, values.data(), ahead.data(), row, 1);
                     }
                 });
    parallel_for(
        strip_count(width), 1, context.part(0.5, 1.0), [&](std::size_t begin, std::size_t end) {
            std::vector<float> strip;
            std::vector<float> ahead;
            for (std::size_t s = begin; s < end; ++s) {
                const std::size_t x0 = s * strip_width;
                const std::size_t n = std::min(strip_width, width - x0);
                strip.assign((height + 2 * radius) * n, outside);
                ahead.resize(strip.size());
                for (std::size_t y = 0; y < height; ++y) {
                    std::copy_n(plane.data() + y * width + x0, n, strip.data() + (y + radius) * n);
                }
                window_minimum(height, n, strip.data(), ahead.data(), plane.data() + x0, width);
            }
        });
}

} // namespace

void local_minimum(std::span<float> plane, PlaneSize size, std::size_t radius,
                   std::span<const std::uint8_t> usable, const ExecutionContext& context) {
    local_extreme<false>(plane, size, radius, usable, context, "local_minimum");
}

void local_maximum(std::span<float> plane, PlaneSize size, std::size_t radius,
                   std::span<const std::uint8_t> usable, const ExecutionContext& context) {
    local_extreme<true>(plane, size, radius, usable, context, "local_maximum");
}

SymmetricKernel gaussian_kernel(double sigma) {
    if (!(sigma > 0.0) || !std::isfinite(sigma)) {
        throw std::invalid_argument("gaussian_kernel: sigma must be above 0");
    }
    const auto reach = static_cast<std::size_t>(std::ceil(4.0 * sigma));
    SymmetricKernel kernel;
    kernel.spacing = 1;
    kernel.weights.resize(reach + 1);
    double total = 0.0;
    for (std::size_t k = 0; k <= reach; ++k) {
        const auto d = static_cast<double>(k);
        kernel.weights[k] = std::exp(-0.5 * d * d / (sigma * sigma));
        total += k == 0 ? kernel.weights[k] : 2.0 * kernel.weights[k];
    }
    for (double& weight : kernel.weights) {
        weight /= total;
    }
    return kernel;
}

} // namespace starbench::detail
