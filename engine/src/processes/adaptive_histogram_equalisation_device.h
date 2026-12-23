// SPDX-License-Identifier: GPL-3.0-or-later

// adaptive_histogram_equalisation on a GPU device (adaptive_histogram_equalisation.cpp): what it
// needs there and when it leaves the work to the CPU, open to the tests.

#pragma once

#include "gpu/gpu_common.h"

#include <starbench/gpu.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace starbench::detail {

/// Bytes of the constant buffer of the kernel for an image of width x height pixels, of which the
/// process equalises planes planes (one with Brightness on three channels), with the region size
/// region (a multiple of 4 from 64 to 4096): the place of each column and of each row among the
/// nodes (9 words each) and the node tables of every plane, (ceil(width / D) + 3)
/// (ceil(height / D) + 3) nodes of n + 1 floats per plane. The largest number of bytes where the
/// count does not fit 64 bits.
[[nodiscard]] std::uint64_t adaptive_histogram_equalisation_device_bytes(std::size_t width,
                                                                        std::size_t height,
                                                                        std::size_t planes,
                                                                        std::size_t region);

/// Why the process runs on the CPU on a device of this description with this memory allowance
/// (gpu_memory_allowance in gpu/gpu_common.h), as the message it reports: the constant buffer
/// (adaptive_histogram_equalisation_device_bytes) does not fit the device's largest buffer, or it
/// does not fit the allowance together with the buffers of a tile of one pixel of the image's
/// channels channels (what the tile loop needs at the least). Nothing where it runs on the
/// device.
[[nodiscard]] std::optional<std::string> adaptive_histogram_equalisation_on_processor(
    const GpuDeviceInfo& info, const GpuMemoryAllowance& allowance, std::size_t width,
    std::size_t height, std::size_t channels, std::size_t planes, std::size_t region);

/// Device storage in bytes. The input and tables live throughout. Block counts and scratch
/// (one batch of nodes) go away before the output tiles. The batch sizes bound the work per
/// submission: columns and rows, blocks, and nodes (with at most 16 bisections and one sequential
/// double sum per node). Tests may lower them to split small images into many submissions; the
/// scratch is sized for min(nodes, node_batch) nodes, so node_batch may only be lowered.
struct EqualisationPlan {
    std::uint64_t image;
    std::uint64_t tables;
    std::uint64_t blocks;
    std::uint64_t scratch;
    std::uint64_t least;
    std::uint64_t wanted;
    std::size_t block_batch;
    std::size_t node_batch;
    std::size_t place_batch;

    [[nodiscard]] bool fits(const GpuDeviceInfo& device, const GpuMemoryAllowance& allowance) const;
};

[[nodiscard]] EqualisationPlan equalisation_plan(std::size_t width, std::size_t height,
                                                 std::size_t channels, std::size_t planes,
                                                 std::size_t region, std::size_t tile_limit);

/// The uploaded image and the finished constants for the sample kernel.
struct EqualisationBuffers {
    GpuBuffer image;
    GpuBuffer tables;
};

/// The plan must fit and the caller must hold its reservation.
[[nodiscard]] EqualisationBuffers
equalisation_buffers(const Image& input, const EqualisationPlan& plan, std::size_t planes,
                     std::size_t step, std::size_t bins, double limit, std::size_t table_offset,
                     const ExecutionContext& context);

/// Measurements for engine_benchmark and the word comparisons. Scoped to this thread.
/// Times in seconds. Only the tests request a copy of the tables and thresholds.
struct EqualisationProfile {
    explicit EqualisationProfile(bool read_back = false);
    ~EqualisationProfile();
    EqualisationProfile(const EqualisationProfile&) = delete;
    EqualisationProfile& operator=(const EqualisationProfile&) = delete;

    EqualisationProfile* previous;
    bool readback;
    double upload = 0;
    double places = 0;
    double blocks = 0;
    double nodes = 0;
    double sums = 0;
    double tables = 0;
    std::size_t batches = 0;
    std::vector<std::uint32_t> words;
    std::vector<double> clips;
};

/// The CPU reference's table words for tests, in plane order.
[[nodiscard]] std::vector<std::uint32_t>
equalisation_cpu_tables(const Image& input, std::size_t region, double limit, bool brightness);

/// The CPU reference's words of the whole constant buffer for tests: the places of the columns,
/// then of the rows, then the tables in plane order, as equalisation_buffers lays them out.
[[nodiscard]] std::vector<std::uint32_t>
equalisation_cpu_constants(const Image& input, std::size_t region, double limit, bool brightness);

/// The most samples one tile of the kernel equalises: 2^24 pixels of three channels. On a
/// desktop graphics card the kernel takes about 14 ms for them with native doubles (its share of a
/// run over 1.5 * 10^8 pixels); with the emulation the kernel and the copies of such a tile
/// together took 45 to 55 ms there. So a device many times slower still ends each submission long
/// before a driver may reset it (seconds, convolution_gpu.cpp).
inline constexpr std::uint64_t adaptive_histogram_equalisation_tile_samples =
    std::uint64_t{3} << 24U;

/// The tile limit (ExecutionContext::gpu.max_tile_pixels) for a run that equalises planes planes
/// (one with Brightness on three channels; the invocations of the other channels of a pixel do
/// nothing then) with the tile limit requested (0 for the device's choice):
/// adaptive_histogram_equalisation_tile_samples / planes pixels where the request is above that,
/// or where it is 0 and that is below preferred_tile_pixels (gpu/tiled_kernel.h); otherwise the
/// request.
[[nodiscard]] std::size_t adaptive_histogram_equalisation_tile_limit(std::size_t planes,
                                                                    std::size_t requested);

} // namespace starbench::detail
