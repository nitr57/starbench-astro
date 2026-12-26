// SPDX-License-Identifier: GPL-3.0-or-later

// The median of samples that lie on a GPU device, found there: only a few hundred counts come
// back, not the samples.

#pragma once

#include <starbench/gpu.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace starbench::detail {

/// The median of the finite samples of the buffers, the first count samples of each, all taken
/// together: exactly what range_statistics (statistics_range.h) gives for them with the range of
/// all finite floats, the value at rank (n - 1) / 2 of the n finite samples, or for an even n the
/// mean of the values at ranks n / 2 - 1 and n / 2. NaN if no sample is finite. Every buffer must
/// hold at least count samples, at most 2^31, and all of them together fewer than 2^32. Checks for
/// cancellation (ProcessCancelled) between its runs; reports no progress. Runs gpu/median.comp:
/// four passes over the samples for the key of the median, 8 bits at a time, and a fifth for the
/// next key of an even number of samples when it differs.
[[nodiscard]] double device_median(GpuDevice& device, std::span<GpuBuffer* const> buffers,
                                   std::size_t count, const ExecutionContext& context);

/// The value at rank n / 2 of the n finite samples of the buffers, as device_median takes them:
/// the median for an odd n, the upper of the two middle values for an even n, exactly what
/// finite_sample_at_rank (statistics_range.h) gives for that rank. NaN if no sample is finite.
/// Four passes over the samples.
[[nodiscard]] double device_upper_median(GpuDevice& device, std::span<GpuBuffer* const> buffers,
                                         std::size_t count, const ExecutionContext& context);

/// The number of finite samples in the first count samples of each buffer, all taken together,
/// under the conditions of device_median. One pass over the samples.
[[nodiscard]] std::uint64_t device_finite_count(GpuDevice& device,
                                                std::span<GpuBuffer* const> buffers,
                                                std::size_t count, const ExecutionContext& context);

} // namespace starbench::detail
