// SPDX-License-Identifier: GPL-3.0-or-later

// Exact order statistics by radix selection, for the statistics of an image (statistics.cpp) and
// for processes that need the median of values computed from the samples (linear_fit.cpp).
//
// The values are mapped to unsigned integer keys whose order is the order of the values; a
// histogram of the top 16 bits of the keys tells in which bin the wanted rank lies, the next pass
// looks only at keys in that bin, and so on, until few enough keys are left to collect them and
// select the rank among them directly. The histograms are counted in parallel and hold integers,
// so their sum does not depend on the order in which blocks are done; the result is therefore the
// same with any number of threads. Each pass computes the keys again from the indices, so that no
// buffer of keys is needed.

#pragma once

#include "process/parallel.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace starbench::detail {

/// Indices per block of the parallel passes.
inline constexpr std::size_t selection_block_size = std::size_t{1} << 16U;

/// Bits of a key examined per histogram pass, and the number of bins of the histogram.
inline constexpr unsigned selection_digit_bits = 16;
inline constexpr std::size_t selection_bin_count = std::size_t{1} << selection_digit_bits;

/// When at most this many keys are left, they are collected and the rank is selected among them
/// with std::nth_element instead of another histogram pass.
inline constexpr std::size_t selection_collect_limit = std::size_t{1} << 18U;

using SelectionHistogram = std::array<std::uint64_t, selection_bin_count>;

/// The most memory select_ranks holds on threads threads, in bytes, for keys of up to 8 bytes:
/// a histogram for each thread and their sum, and the keys it collects, twice.
[[nodiscard]] constexpr std::size_t selection_memory(unsigned threads) noexcept {
    return (std::size_t{threads > 0 ? threads : 1U} + 1) * sizeof(SelectionHistogram) +
           2 * selection_collect_limit * sizeof(std::uint64_t);
}

/// Histograms for the blocks of one parallel pass. A block takes a histogram that no running
/// block uses, adds its counts and gives it back, so there are at most as many histograms as
/// threads. Counts are integers, so the total does not depend on which block used which
/// histogram.
class HistogramPool {
  public:
    std::unique_ptr<SelectionHistogram> take() {
        {
            const std::lock_guard lock(mutex_);
            if (!free_.empty()) {
                auto histogram = std::move(free_.back());
                free_.pop_back();
                return histogram;
            }
        }
        return std::make_unique<SelectionHistogram>(); // value-initialised: all zero
    }

    void give_back(std::unique_ptr<SelectionHistogram> histogram) {
        const std::lock_guard lock(mutex_);
        free_.push_back(std::move(histogram));
    }

    /// The sum of all histograms; call when no block runs any more.
    std::vector<std::uint64_t> total(const ExecutionContext& context) const {
        std::vector<std::uint64_t> sum(selection_bin_count, 0);
        parallel_for(selection_bin_count, 4096, context, [&](std::size_t begin, std::size_t end) {
            for (const auto& histogram : free_) {
                for (std::size_t bin = begin; bin < end; ++bin) {
                    sum[bin] += (*histogram)[bin];
                }
            }
        });
        return sum;
    }

  private:
    std::mutex mutex_;
    std::vector<std::unique_ptr<SelectionHistogram>> free_;
};

/// The values at two neighbouring ranks (or twice the value at one rank).
template <typename Key> struct KeyPair {
    Key at_rank;
    Key at_next_rank;
};

/// The keys at rank and, if with_next, at rank + 1 (counted from 0 in ascending order) among the
/// keys of the indices 0 to count - 1. key_at(index, key) sets the key of an index and returns
/// true, or returns false for an index without a key; it is called from several threads at once.
/// key_count is the number of indices with a key and must be above rank (above rank + 1 if
/// with_next). The context's thread limit, cancellation flag (ProcessCancelled is thrown) and
/// progress callback are honoured; the last progress report is 1.
template <typename Key, typename KeyAt>
KeyPair<Key> select_ranks(std::size_t count, std::size_t key_count, std::size_t rank,
                          bool with_next, const KeyAt& key_at, const ExecutionContext& context) {
    constexpr unsigned key_bits = std::numeric_limits<Key>::digits;
    constexpr unsigned digit_bits = selection_digit_bits;
    constexpr std::size_t bin_count = selection_bin_count;
    constexpr std::size_t block_size = selection_block_size;
    // k histogram passes (k at most one per digit), then a pass that collects the keys if k is
    // below the number of digits, then a pass for the next key above the range if needed: at
    // most one pass per digit and one more. Each gets an equal share of the progress range; a
    // selection that ends early jumps to the end.
    constexpr unsigned most_passes = key_bits / digit_bits + 1;
    unsigned pass = 0;
    const auto pass_context = [&] {
        const double begin = static_cast<double>(pass) / most_passes;
        ++pass;
        return context.part(begin, static_cast<double>(pass) / most_passes);
    };
    constexpr Key max_key = std::numeric_limits<Key>::max();
    ExecutionContext quiet = context;
    quiet.progress = nullptr;

    // The rank lies among the keys from low to high (inclusive): below keys are less than low,
    // in_range keys lie between low and high.
    Key low = 0;
    Key high = std::numeric_limits<Key>::max();
    std::size_t below = 0;
    std::size_t in_range = key_count;
    unsigned shift = key_bits;

    while (shift > 0 && in_range > selection_collect_limit) {
        shift -= digit_bits;
        HistogramPool pool;
        parallel_for(count, block_size, pass_context(), [&](std::size_t begin, std::size_t end) {
            auto histogram = pool.take();
            // Local copies, so that the compiler need not reload them after every count.
            std::uint64_t* const counts = histogram->data();
            const Key range_low = low;
            const Key range_width = high - low;
            const unsigned digit_shift = shift;
            for (std::size_t i = begin; i < end; ++i) {
                Key key = 0;
                // One comparison for low <= key <= high.
                if (key_at(i, key) && static_cast<Key>(key - range_low) <= range_width) {
                    ++counts[static_cast<std::size_t>((key >> digit_shift) & (bin_count - 1))];
                }
            }
            pool.give_back(std::move(histogram));
        });
        const std::vector<std::uint64_t> counts = pool.total(quiet);
        std::size_t bin = 0;
        while (bin + 1 < bin_count && below + counts[bin] <= rank) {
            below += static_cast<std::size_t>(counts[bin]);
            ++bin;
        }
        in_range = static_cast<std::size_t>(counts[bin]);
        low = static_cast<Key>(low | (static_cast<Key>(bin) << shift));
        high = static_cast<Key>(low | ((static_cast<Key>(1) << shift) - 1));
    }

    // The smallest key above high, for the next rank when it lies outside the range. Whether a
    // key lies above high changes randomly from index to index (for deviations, about half do),
    // so the minimum is taken with a mask rather than a branch that would be mispredicted.
    const auto smallest_above_high = [&](const ExecutionContext& pass_progress) {
        Key smallest = max_key;
        std::mutex mutex;
        parallel_for(count, block_size, pass_progress, [&](std::size_t begin, std::size_t end) {
            Key block_smallest = max_key;
            const Key top = high;
            for (std::size_t i = begin; i < end; ++i) {
                Key key = 0;
                const bool above = key_at(i, key) && key > top;
                const auto keep = static_cast<Key>(Key{0} - static_cast<Key>(above));
                block_smallest =
                    std::min(block_smallest, static_cast<Key>((key & keep) | (max_key & ~keep)));
            }
            const std::lock_guard lock(mutex);
            smallest = std::min(smallest, block_smallest);
        });
        return smallest;
    };

    KeyPair<Key> result{};
    const std::size_t position = rank - below;
    // Whether the next rank lies above the range, where the passes so far have not looked.
    const bool next_above = with_next && position + 1 == in_range;
    if (shift == 0) {
        // Every bit is decided: all keys in the range are equal to low.
        result.at_rank = low;
    } else {
        // Few keys are left: collect them. The order in which blocks append their keys does not
        // matter for the selection.
        std::vector<Key> keys;
        keys.reserve(in_range);
        std::mutex mutex;
        parallel_for(count, block_size, pass_context(), [&](std::size_t begin, std::size_t end) {
            std::vector<Key> block_keys;
            const Key range_low = low;
            const Key range_width = high - low;
            for (std::size_t i = begin; i < end; ++i) {
                Key key = 0;
                // One comparison for low <= key <= high.
                if (key_at(i, key) && static_cast<Key>(key - range_low) <= range_width) {
                    block_keys.push_back(key);
                }
            }
            const std::lock_guard lock(mutex);
            keys.insert(keys.end(), block_keys.begin(), block_keys.end());
        });
        const auto nth = keys.begin() + static_cast<std::ptrdiff_t>(position);
        std::nth_element(keys.begin(), nth, keys.end());
        result.at_rank = *nth;
        if (with_next && !next_above) {
            result.at_next_rank = *std::min_element(nth + 1, keys.end());
        }
    }
    if (!with_next) {
        result.at_next_rank = result.at_rank;
    } else if (next_above) {
        result.at_next_rank = smallest_above_high(pass_context());
    } else if (shift == 0) {
        result.at_next_rank = low;
    }
    context.report_progress(1.0);
    return result;
}

} // namespace starbench::detail
