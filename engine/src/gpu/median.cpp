// SPDX-License-Identifier: GPL-3.0-or-later

#include "gpu/median.h"

#include "gpu/gpu_common.h"
#include "gpu/tiled_kernel.h"
#include "kernels/median.comp.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace starbench::detail {

namespace {

/// The parameters of gpu/median.comp, member for member.
struct MedianParameters {
    std::uint32_t operation = 0;
    std::uint32_t count = 0;
    std::uint32_t prefix = 0;
    std::uint32_t shift = 0;
    std::uint32_t threshold = 0;
};

enum class MedianOperation : std::uint32_t { clear, count, above };

constexpr std::size_t bin_count = 256;
constexpr std::uint32_t group_size = 64;
/// Most work groups of one run: enough to keep a device busy, few enough that gathering the
/// counts of the groups costs little.
constexpr std::uint32_t most_groups = 1024;

/// The value of a key (sample_from_key of statistics.cpp).
double value_of(std::uint32_t key) {
    const std::uint32_t bits = (key & 0x80000000U) != 0 ? (key & 0x7FFFFFFFU) : ~key;
    float sample = 0.0F;
    std::memcpy(&sample, &bits, sizeof(sample));
    return static_cast<double>(sample);
}

class Selection {
  public:
    Selection(GpuDevice& device, std::span<GpuBuffer* const> buffers, std::size_t count)
        : device_(device),
          kernel_(device.create_kernel("median", tile_kernel_source(kernels::median))),
          state_(device.create_buffer(bin_count + 1)), buffers_(buffers),
          count_(static_cast<std::uint32_t>(count)) {}

    /// Sets the counts to 0 and the least key to the largest.
    void clear() {
        MedianParameters parameters;
        parameters.operation = static_cast<std::uint32_t>(MedianOperation::clear);
        submit({buffers_.front(), &state_}, parameters, gpu_group_count(bin_count + 1, group_size));
    }

    /// The counts of the keys with the bits of prefix above shift + 8, by their 8 bits from shift.
    std::array<std::uint32_t, bin_count> counts(std::uint32_t prefix, std::uint32_t shift) {
        clear();
        MedianParameters parameters;
        parameters.operation = static_cast<std::uint32_t>(MedianOperation::count);
        parameters.prefix = prefix;
        parameters.shift = shift;
        run_on_each(parameters);
        std::array<std::uint32_t, bin_count> result{};
        read_buffer(state_, 0, bin_count,
                    [&result](std::size_t first, std::span<const float> part) {
                        std::memcpy(result.data() + first, part.data(), part.size_bytes());
                    });
        return result;
    }

    /// The least key above threshold; there must be one.
    std::uint32_t least_above(std::uint32_t threshold) {
        clear();
        MedianParameters parameters;
        parameters.operation = static_cast<std::uint32_t>(MedianOperation::above);
        parameters.threshold = threshold;
        run_on_each(parameters);
        std::uint32_t result = 0;
        read_buffer(state_, bin_count, 1, [&result](std::size_t, std::span<const float> part) {
            std::memcpy(&result, part.data(), sizeof(result));
        });
        return result;
    }

  private:
    void run_on_each(MedianParameters parameters) {
        parameters.count = count_;
        const std::uint32_t groups = std::min(
            {gpu_group_count(count_, group_size), most_groups, device_.info().max_work_groups[0]});
        for (GpuBuffer* buffer : buffers_) {
            submit({buffer, &state_}, parameters, groups);
        }
    }

    /// Submits one run without waiting for it: reading state_ waits for the runs before.
    void submit(const std::array<GpuBuffer*, 2>& buffers, const MedianParameters& parameters,
                std::uint32_t groups) {
        submit_kernel(kernel_, buffers, gpu_parameter_bytes(parameters),
                      GpuWorkGroups{.x = groups, .y = 1, .z = 1});
    }

    GpuDevice& device_;
    GpuKernel kernel_;
    GpuBuffer state_;
    std::span<GpuBuffer* const> buffers_;
    std::uint32_t count_;
};

/// Throws std::invalid_argument for more samples than the kernel can count.
void check_sample_count(std::span<GpuBuffer* const> buffers, std::size_t count) {
    if (count > (std::size_t{1} << 31U) ||
        buffers.size() * count > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument("device_median: too many samples");
    }
}

/// The median of device_median, or with upper the value at rank n / 2 of device_upper_median.
double selected(GpuDevice& device, std::span<GpuBuffer* const> buffers, std::size_t count,
                const ExecutionContext& context, bool upper) {
    constexpr double none = std::numeric_limits<double>::quiet_NaN();
    if (buffers.empty() || count == 0) {
        return none;
    }
    check_sample_count(buffers, count);
    Selection selection(device, buffers, count);
    std::uint32_t prefix = 0;
    std::uint64_t rank = 0;
    std::uint64_t target = 0;
    std::uint64_t below = 0;
    std::uint64_t equal = 0;
    bool even = false;
    for (std::uint32_t pass = 0; pass < 4; ++pass) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const std::uint32_t shift = 24 - 8 * pass;
        const auto counts = selection.counts(prefix, shift);
        if (pass == 0) {
            const auto total = std::accumulate(counts.begin(), counts.end(), std::uint64_t{0});
            if (total == 0) {
                return none;
            }
            rank = upper ? total / 2 : (total - 1) / 2;
            even = !upper && total % 2 == 0;
            target = rank;
        }
        // The bin of the sample at the rank among those that agree with the prefix.
        std::uint64_t before = 0;
        std::uint32_t bin = 0;
        while (before + counts[bin] <= target) {
            before += counts[bin];
            if (++bin == bin_count) {
                throw GpuError("The GPU device " + device.info().name +
                               " counted the samples inconsistently.");
            }
        }
        target -= before;
        below += before;
        prefix |= bin << shift;
        equal = counts[bin];
    }
    // below samples have a smaller key than the median's, equal the same key.
    const std::uint32_t key = prefix;
    if (!even) {
        return value_of(key);
    }
    const std::uint32_t next = below + equal > rank + 1 ? key : selection.least_above(key);
    return (value_of(key) + value_of(next)) * 0.5;
}

} // namespace

double device_median(GpuDevice& device, std::span<GpuBuffer* const> buffers, std::size_t count,
                     const ExecutionContext& context) {
    return selected(device, buffers, count, context, false);
}

double device_upper_median(GpuDevice& device, std::span<GpuBuffer* const> buffers,
                           std::size_t count, const ExecutionContext& context) {
    return selected(device, buffers, count, context, true);
}

std::uint64_t device_finite_count(GpuDevice& device, std::span<GpuBuffer* const> buffers,
                                  std::size_t count, const ExecutionContext& context) {
    if (buffers.empty() || count == 0) {
        return 0;
    }
    check_sample_count(buffers, count);
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    // The first pass of a selection counts every finite sample, by the upper 8 bits of its key.
    Selection selection(device, buffers, count);
    const auto counts = selection.counts(0, 24);
    return std::accumulate(counts.begin(), counts.end(), std::uint64_t{0});
}

} // namespace starbench::detail
