// SPDX-License-Identifier: GPL-3.0-or-later

// The device's way of adaptive_histogram_equalisation.cpp (top of that file): equalisation_buffers
// uploads the image and builds the constant buffer of the sample kernel on the device, with the
// places of the columns and rows and the node tables bit for bit as the CPU makes them, in
// submissions bounded by the plan. The low-memory way (tables from the CPU) and the CPU
// fallback are chosen in adaptive_histogram_equalisation.cpp.

#include "processes/adaptive_histogram_equalisation_device.h"

#include "gpu/tiled_kernel.h"
#include "kernels/equalisation_blocks.comp.h"
#include "kernels/equalisation_nodes.comp.h"
#include "kernels/equalisation_places.comp.h"
#include "kernels/equalisation_sums.comp.h"
#include "kernels/equalisation_tables.comp.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstring>

namespace starbench::detail {

namespace {

thread_local EqualisationProfile* profile = nullptr;

void poll(const ExecutionContext& context) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
}

using Clock = std::chrono::steady_clock;

template <class Function> void measure(double EqualisationProfile::*field, Function run) {
    if (!profile) {
        run();
        return;
    }
    const auto start = Clock::now();
    run();
    profile->*field += std::chrono::duration<double>(Clock::now() - start).count();
}

// The first word is the global block or node index, including the plane. All word offsets fit
// since every storage buffer is smaller than 2^32 bytes.
struct BlockParameters {
    std::uint32_t first;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t step;
    std::uint32_t bins;
    std::uint32_t blocks_x;
    std::uint32_t plane_blocks;
    std::uint32_t brightness;
};

struct NodeParameters {
    std::uint32_t first;
    std::uint32_t bins;
    std::uint32_t tables;
    std::uint32_t blocks_x;
    std::uint32_t blocks_y;
    std::uint32_t plane_nodes;
    Float64Words limit;
};

struct TableParameters {
    std::uint32_t first;
    std::uint32_t bins;
    std::uint32_t tables;
    std::uint32_t nodes;
};

std::uint32_t word(std::size_t value) { return static_cast<std::uint32_t>(value); }

std::vector<std::uint32_t> read_words(const GpuBuffer& buffer, std::size_t offset,
                                      std::size_t count) {
    std::vector<std::uint32_t> words(count);
    read_buffer(buffer, offset, count, [&](std::size_t first, std::span<const float> part) {
        std::memcpy(words.data() + first, part.data(), part.size_bytes());
    });
    return words;
}

} // namespace

EqualisationProfile::EqualisationProfile(bool read_back) : previous(profile), readback(read_back) {
    profile = this;
}

EqualisationProfile::~EqualisationProfile() { profile = previous; }

EqualisationBuffers equalisation_buffers(const Image& input, const EqualisationPlan& plan,
                                         std::size_t planes, std::size_t step, std::size_t bins,
                                         double limit, std::size_t table_offset,
                                         const ExecutionContext& context) {
    GpuDevice& device = *context.gpu.device;
    poll(context);
    const auto places =
        create_tile_kernel(device, "equalisation_places", kernels::equalisation_places);
    const auto blocks =
        create_tile_kernel(device, "equalisation_blocks", kernels::equalisation_blocks);
    const auto nodes =
        create_tile_kernel(device, "equalisation_nodes", kernels::equalisation_nodes);
    const auto sums = create_tile_kernel(device, "equalisation_sums", kernels::equalisation_sums);
    const auto tables =
        create_tile_kernel(device, "equalisation_tables", kernels::equalisation_tables);
    poll(context);
    GpuBuffer image = create_upload_buffer(device, input.sample_count());
    GpuBuffer constants = device.create_buffer(plan.tables / sizeof(float));
    GpuBuffer counts = device.create_buffer(plan.blocks / sizeof(float));
    GpuBuffer scratch = device.create_buffer(plan.scratch / sizeof(float));
    measure(&EqualisationProfile::upload, [&] { image.write(0, input.samples()); });
    context.report_progress(0.08);
    const auto length = input.width() + input.height();
    for (std::size_t first = 0; first < length; first += plan.place_batch) {
        poll(context);
        const auto count = std::min(plan.place_batch, length - first);
        const std::array p{word(first), word(input.width()), word(step), word(count)};
        measure(&EqualisationProfile::places, [&] {
            places.run({&constants}, gpu_parameter_bytes(p), {gpu_group_count(count, 128)});
        });
    }
    context.report_progress(0.1);

    const auto bx = (input.width() + step - 1) / step;
    const auto by = (input.height() + step - 1) / step;
    const auto block_count = bx * by * planes;
    const auto node_count = (bx + 3) * (by + 3) * planes;
    const auto brightness = planes == input.channels() ? 0U : 1U;
    const auto counting = context.part(0.1, 0.3);
    for (std::size_t first = 0; first < block_count; first += plan.block_batch) {
        poll(context);
        const auto count = std::min(plan.block_batch, block_count - first);
        const BlockParameters p{word(first),   word(input.width()), word(input.height()),
                                word(step),    word(bins),          word(bx),
                                word(bx * by), brightness};
        measure(&EqualisationProfile::blocks,
                [&] { blocks.run({&image, &counts}, gpu_parameter_bytes(p), {word(count)}); });
        counting.report_progress(static_cast<double>(first + count) /
                                 static_cast<double>(block_count));
    }

    // A run waits for completion. The next submission sees its writes, including when a batch
    // reuses scratch. The intermediate counts and sums never cross the bus.
    const auto building = context.part(0.3, 1.0);
    const auto fraction = [node_count](std::size_t node) {
        return static_cast<double>(node) / static_cast<double>(node_count);
    };
    for (std::size_t first = 0; first < node_count; first += plan.node_batch) {
        const auto count = std::min(plan.node_batch, node_count - first);
        const auto batch = building.part(fraction(first), fraction(first + count));
        const NodeParameters n{word(first),
                               word(bins),
                               word(table_offset),
                               word(bx),
                               word(by),
                               word((bx + 3) * (by + 3)),
                               float64_words(limit)};
        const TableParameters t{word(first), word(bins), word(table_offset), word(count)};
        poll(context);
        measure(&EqualisationProfile::nodes, [&] {
            nodes.run({&counts, &constants, &scratch}, gpu_parameter_bytes(n), {word(count)});
        });
        batch.report_progress(0.4);
        poll(context);
        measure(&EqualisationProfile::sums, [&] {
            sums.run({&constants, &scratch}, gpu_parameter_bytes(t), {gpu_group_count(count, 64)});
        });
        batch.report_progress(0.7);
        poll(context);
        measure(&EqualisationProfile::tables,
                [&] { tables.run({&constants, &scratch}, gpu_parameter_bytes(t), {word(count)}); });
        if (profile) {
            ++profile->batches;
            if (profile->readback) {
                const auto state = read_words(scratch, 0, count * (bins + 4));
                for (std::size_t i = 0; i < count; ++i) {
                    const auto k = i * (bins + 4) + 1;
                    const auto bits = state[k] | (std::uint64_t{state[k + 1]} << 32U);
                    profile->clips.push_back(std::bit_cast<double>(bits));
                }
            }
        }
        batch.report_progress(1.0);
    }
    if (profile && profile->readback) {
        profile->words = read_words(constants, table_offset, constants.size() - table_offset);
    }
    return {std::move(image), std::move(constants)};
}

} // namespace starbench::detail
