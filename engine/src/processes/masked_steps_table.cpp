// SPDX-License-Identifier: GPL-3.0-or-later

// masked_steps_by_value: the steps of masked_stretch for a one-channel image, each distinct
// sample once (see masked_steps_table.h).
//
// The table. All threads collect the bit patterns of the samples into one hash table of open
// addressing with atomic slots, at most masked_table_largest of them (and at most a quarter of
// the pixels), which keeps the table small enough for the caches of the processor; once it is
// full, no further pattern is added. Each pattern in it goes through masked_steps_pixels along the
// caller's path, as a pixel of an image of the patterns, so that its result is the steps' bit for
// bit (every path gives the scalar steps' bits, masked_stretch.cpp). Every pixel whose pattern is
// in the table takes its result; the pixels whose pattern did not fit are computed one by one, in
// small images of their own, along the same path. Neither depends on the order in which the
// threads fill the table, so the result is the same with any number of threads.
//
// The decision. Computing the pixels one by one costs about N c_step per pixel for N steps, with
// c_step the time of one step of one sample along the processor's path. The table costs about
// c_table per pixel (finding its pattern twice: to collect it and to take its result) and saves the
// steps of every pixel whose pattern another pixel has already. An evenly spaced sample of the
// pixels (sorted) gives the share r of the pixels whose pattern occurs more than once in it; the
// table is taken when r N c_step >= 2 c_table, so that the steps it saves are at least twice what
// it costs, and the pixels are computed one by one otherwise. Data of 8 or 16 bits gives r near 1;
// floating-point data with nearly every pixel distinct gives r near 0, and then costs only the
// sample, a fraction of a millisecond. The constants were measured on a 26-megapixel image with
// all threads and with eight.

#include "processes/masked_steps_table.h"

#include "process/parallel.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace starbench::detail {

namespace {

/// Nanoseconds of one step of one sample on one thread along each path (MaskedStepsPath order).
constexpr std::array<double, 4> step_cost{13.0, 1.1, 0.65, 0.4};
/// Nanoseconds per pixel on one thread for collecting the patterns and taking the results.
constexpr double table_cost = 9.0;
/// Images with fewer pixels are computed pixel by pixel: the table cannot save much.
constexpr std::size_t smallest_image = 4096;
/// Pixels per block of the loops over the image.
constexpr std::size_t pixel_block = std::size_t{1} << 16U;
/// New patterns a thread finds before it adds them to the shared count.
constexpr std::size_t count_batch = 256;
/// Samples times steps per block of the loop over the patterns, as in masked_stretch.cpp.
constexpr std::size_t work_per_block = std::size_t{1} << 21U;

constexpr std::size_t absent = std::numeric_limits<std::size_t>::max();

std::atomic<int> last_choice{static_cast<int>(MaskedTableChoice::not_tried)};

bool decided(MaskedTableChoice choice, bool taken) {
    last_choice.store(static_cast<int>(choice));
    return taken;
}

/// The share of the pixels of an evenly spaced sample whose pattern occurs more than once in it.
double repeated_share(std::span<const float> samples) {
    const std::size_t count = std::min(samples.size(), masked_table_sample);
    std::vector<std::uint32_t> sample(count);
    for (std::size_t i = 0; i < count; ++i) {
        sample[i] = std::bit_cast<std::uint32_t>(samples[i * samples.size() / count]);
    }
    std::sort(sample.begin(), sample.end());
    std::size_t once = 0;
    for (std::size_t i = 0; i < count;) {
        std::size_t j = i + 1;
        while (j < count && sample[j] == sample[i]) {
            ++j;
        }
        once += j - i == 1 ? 1 : 0;
        i = j;
    }
    return 1.0 - static_cast<double>(once) / static_cast<double>(count);
}

/// A hash table of 32-bit patterns with open addressing, filled by several threads at once. A slot
/// holds 0 while empty, else 2^32 plus the pattern. It must never be filled completely.
class PatternTable {
  public:
    explicit PatternTable(std::size_t capacity)
        : slots_(capacity), shift_(64 - std::countr_zero(capacity)), mask_(capacity - 1) {}

    [[nodiscard]] std::size_t capacity() const noexcept { return slots_.size(); }

    /// Adds the pattern; true if it was not there before.
    bool insert(std::uint32_t pattern) {
        const std::uint64_t entry = marked(pattern);
        for (std::size_t slot = home(pattern);; slot = (slot + 1) & mask_) {
            std::uint64_t held = slots_[slot].load(std::memory_order_relaxed);
            if (held == entry) {
                return false;
            }
            if (held == 0) {
                if (slots_[slot].compare_exchange_strong(held, entry, std::memory_order_relaxed)) {
                    return true;
                }
                if (held == entry) {
                    return false;
                }
            }
        }
    }

    /// The slot of the pattern, or absent.
    [[nodiscard]] std::size_t find(std::uint32_t pattern) const {
        const std::uint64_t entry = marked(pattern);
        for (std::size_t slot = home(pattern);; slot = (slot + 1) & mask_) {
            const std::uint64_t held = slots_[slot].load(std::memory_order_relaxed);
            if (held == entry) {
                return slot;
            }
            if (held == 0) {
                return absent;
            }
        }
    }

    /// Whether the slot holds a pattern, and which.
    [[nodiscard]] bool held(std::size_t slot, std::uint32_t& pattern) const {
        const std::uint64_t entry = slots_[slot].load(std::memory_order_relaxed);
        pattern = static_cast<std::uint32_t>(entry);
        return entry != 0;
    }

  private:
    static std::uint64_t marked(std::uint32_t pattern) noexcept {
        return (std::uint64_t{1} << 32U) | pattern;
    }
    [[nodiscard]] std::size_t home(std::uint32_t pattern) const noexcept {
        return static_cast<std::size_t>((pattern * std::uint64_t{0x9E3779B97F4A7C15U}) >> shift_);
    }

    std::vector<std::atomic<std::uint64_t>> slots_;
    int shift_;
    std::size_t mask_;
};

} // namespace

MaskedTableChoice last_masked_table_choice() noexcept {
    return static_cast<MaskedTableChoice>(last_choice.load());
}

bool masked_steps_by_value(const MaskedChain& chain, const Image& input, Image& output,
                           MaskedStepsPath path, const ExecutionContext& context) {
    const std::size_t pixels = input.plane_size();
    if (input.channels() != 1 || pixels < smallest_image) {
        return decided(MaskedTableChoice::not_tried, false);
    }
    const std::span<const float> source = input.samples();
    const auto steps = static_cast<double>(chain.steps);
    const double cost = step_cost.at(static_cast<std::size_t>(path));
    if (steps * cost < 2.0 * table_cost) {
        // Too few steps for the table to pay even if every pixel repeated a value.
        return decided(MaskedTableChoice::not_tried, false);
    }
    const double repeated = repeated_share(source);
    if (repeated * steps * cost < 2.0 * table_cost) {
        return decided(MaskedTableChoice::sample_refused, false);
    }

    // The patterns, collected by all threads until the table holds as many as it may (a thread
    // may add up to count_batch more before it sees that, which the capacity allows for). Without
    // progress reports: the steps of the patterns and of the pixels report it.
    const std::size_t most = std::min(masked_table_largest, pixels / 4);
    const std::size_t overshoot = 2 * count_batch * std::max(context.thread_count(), 1U);
    PatternTable table(std::bit_ceil(2 * (most + overshoot)));
    std::atomic<std::size_t> found{0};
    ExecutionContext quiet = context;
    quiet.progress = {};
    detail::parallel_for(pixels, pixel_block, quiet, [&](std::size_t begin, std::size_t end) {
        std::size_t pending = 0;
        bool full = found.load(std::memory_order_relaxed) >= most;
        for (std::size_t i = begin; i < end && !full; ++i) {
            if (table.insert(std::bit_cast<std::uint32_t>(source[i])) && ++pending == count_batch) {
                full = found.fetch_add(pending, std::memory_order_relaxed) + pending >= most;
                pending = 0;
            }
        }
        found.fetch_add(pending, std::memory_order_relaxed);
    });

    // The steps of each pattern, as the pixels of an image of the patterns.
    std::vector<std::size_t> slots;
    slots.reserve(found.load());
    Image patterns = Image::uninitialized(found.load(), 1, 1);
    for (std::size_t slot = 0; slot < table.capacity(); ++slot) {
        std::uint32_t pattern = 0;
        if (table.held(slot, pattern)) {
            patterns.samples()[slots.size()] = std::bit_cast<float>(pattern);
            slots.push_back(slot);
        }
    }
    const double pattern_work = static_cast<double>(slots.size()) * steps * cost;
    const double pixel_work =
        static_cast<double>(pixels) * (table_cost + (1.0 - repeated) * steps * cost);
    const double share = pattern_work / (pattern_work + pixel_work);
    Image results = Image::uninitialized(slots.size(), 1, 1);
    detail::parallel_for(slots.size(), std::max<std::size_t>(1, work_per_block / chain.steps),
                         context.part(0.0, share), [&](std::size_t begin, std::size_t end) {
                             masked_steps_pixels(chain, patterns, results, begin, end, path);
                         });
    std::vector<float> by_slot(table.capacity());
    for (std::size_t k = 0; k < slots.size(); ++k) {
        by_slot[slots[k]] = results.samples()[k];
    }

    // Every pixel takes the result of its pattern; those whose pattern is not in the table are
    // computed one by one.
    const std::span<float> target = output.samples();
    std::atomic<bool> rest{false};
    detail::parallel_for(
        pixels, pixel_block, context.part(share, 1.0), [&](std::size_t begin, std::size_t end) {
            std::vector<std::size_t> missing;
            for (std::size_t i = begin; i < end; ++i) {
                const std::size_t slot = table.find(std::bit_cast<std::uint32_t>(source[i]));
                if (slot == absent) {
                    missing.push_back(i);
                } else {
                    target[i] = by_slot[slot];
                }
            }
            if (missing.empty()) {
                return;
            }
            rest.store(true, std::memory_order_relaxed);
            Image own = Image::uninitialized(missing.size(), 1, 1);
            for (std::size_t k = 0; k < missing.size(); ++k) {
                own.samples()[k] = source[missing[k]];
            }
            Image computed = Image::uninitialized(missing.size(), 1, 1);
            masked_steps_pixels(chain, own, computed, 0, missing.size(), path);
            for (std::size_t k = 0; k < missing.size(); ++k) {
                target[missing[k]] = computed.samples()[k];
            }
        });
    return decided(rest.load() ? MaskedTableChoice::taken_with_rest : MaskedTableChoice::taken,
                   true);
}

} // namespace starbench::detail
