// SPDX-License-Identifier: GPL-3.0-or-later

#include "processes/channel_scale.h"

#include "gpu/tiled_kernel.h"
#include "kernels/channel_scale.comp.h"
#include "kernels/channel_scale_fast.comp.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// The kernel's own parameters, member for member as in channel_scale.comp.
struct KernelParameters {
    std::uint32_t form = 0;
    Float64Words factor;
    Float64Words offset;
};

/// The fast kernel's own parameters, member for member as in channel_scale_fast.comp.
struct FastKernelParameters {
    std::uint32_t form = 0;
    float factor = 1.0F;
    float offset = 0.0F;
};

/// The largest factor and offset the error bound of channel_scale_fast.comp covers.
constexpr double largest_fast_factor = 4.0;
constexpr double largest_fast_offset = 1.0;

} // namespace

Image scale_channels_on_gpu(const Image& input, std::span<const ChannelScale> scales,
                            const ExecutionContext& context) {
    if (scales.size() != input.channels()) {
        throw std::invalid_argument("scale_channels_on_gpu: one scale per channel is needed");
    }
    const auto step = channel_scale_operation(scales);
    return run_tile_kernel(input, step.kernel, step.parameters, context);
}

TileOperation channel_scale_operation(std::span<const ChannelScale> scales) {
    std::vector<std::vector<std::byte>> blocks;
    for (const ChannelScale& scale : scales) {
        KernelParameters parameters;
        parameters.form = static_cast<std::uint32_t>(scale.form);
        parameters.factor = float64_words(scale.factor);
        parameters.offset = float64_words(scale.offset);
        blocks.push_back(tile_parameters(parameters));
    }
    const TileKernel kernel{.name = "channel_scale", .source = kernels::channel_scale, .margin = 0};
    return {kernel, std::move(blocks)};
}

Image fast_scale_channels_on_gpu(const Image& input, std::span<const ChannelScale> scales,
                                 const ExecutionContext& context) {
    if (scales.size() != input.channels()) {
        throw std::invalid_argument("fast_scale_channels_on_gpu: one scale per channel is needed");
    }
    const bool covered = std::all_of(scales.begin(), scales.end(), [](const ChannelScale& scale) {
        return scale.form == ChannelScale::Form::copy ||
               (std::abs(scale.factor) <= largest_fast_factor &&
                std::abs(scale.offset) <= largest_fast_offset);
    });
    if (!covered) {
        return scale_channels_on_gpu(input, scales, context);
    }
    std::vector<std::vector<std::byte>> blocks;
    for (const ChannelScale& scale : scales) {
        FastKernelParameters parameters;
        parameters.form = static_cast<std::uint32_t>(scale.form);
        parameters.factor = static_cast<float>(scale.factor);
        parameters.offset = static_cast<float>(scale.offset);
        blocks.push_back(tile_parameters(parameters));
    }
    const TileKernel kernel{
        .name = "channel_scale_fast", .source = kernels::channel_scale_fast, .margin = 0};
    return run_tile_kernel(input, kernel, blocks, context);
}

} // namespace starbench::detail
