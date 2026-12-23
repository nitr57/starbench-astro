// SPDX-License-Identifier: GPL-3.0-or-later

#include "processes/gaussian_smoothing.h"

#include "gpu/tiled_kernel.h"
#include "kernels/gaussian_smoothing.comp.h"
#include "kernels/gaussian_smoothing_fast.comp.h"
#include "process/parallel.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace starbench::detail {

namespace {

/// The kernel's own parameters, member for member as in gaussian_smoothing.comp.
struct KernelParameters {
    std::uint32_t mode = 0;
    std::uint32_t normalised = 0;
    std::uint32_t weight_count = 0;
    Float64Words amount;
    Float64Words threshold;
};

/// The fast kernel's own parameters, member for member as in gaussian_smoothing_fast.comp.
struct FastKernelParameters {
    std::uint32_t mode = 0;
    std::uint32_t normalised = 0;
    std::uint32_t weight_count = 0;
    float amount = 0.0F;
    float threshold = 0.0F;
};

/// Share of the progress range for finding the channels with special values.
constexpr double scanning_share = 0.02;

/// The side in pixels of the blocks of whole_blocks; block_side of gaussian_smoothing.comp.
constexpr std::size_t whole_block_side = 32;

/// One bit for each block of whole_block_side pixels of a plane, row after row, the lowest bit of
/// each word first: 1 where every sample within reach (along both axes) of a pixel of the block
/// is finite. The mirror rule leads to no other samples: it brings a position beyond the border
/// back to one within the reach.
std::vector<std::uint32_t> whole_blocks(std::span<const float> plane, std::size_t width,
                                        std::size_t height, std::size_t reach,
                                        const ExecutionContext& context) {
    const std::size_t across = (width + whole_block_side - 1) / whole_block_side;
    const std::size_t down = (height + whole_block_side - 1) / whole_block_side;
    std::vector<std::uint8_t> special(across * down);
    ExecutionContext quiet = context;
    quiet.progress = {};
    parallel_for(down, 1, quiet, [&](std::size_t begin, std::size_t end) {
        for (std::size_t y = begin * whole_block_side;
             y < std::min(end * whole_block_side, height); ++y) {
            const auto row = plane.subspan(y * width, width);
            std::uint8_t* const blocks = special.data() + y / whole_block_side * across;
            for (std::size_t b = 0; b < across; ++b) {
                const std::size_t x = b * whole_block_side;
                if (!all_finite(row.subspan(x, std::min(whole_block_side, width - x)))) {
                    blocks[b] = 1;
                }
            }
        }
    });
    // The number of special blocks in the rectangle from the first block up to column i and row j
    // (both left out), for the number in any rectangle.
    std::vector<std::uint32_t> counts((across + 1) * (down + 1));
    const auto count = [&](std::size_t i, std::size_t j) -> std::uint32_t& {
        return counts[j * (across + 1) + i];
    };
    for (std::size_t j = 0; j < down; ++j) {
        std::uint32_t in_row = 0;
        for (std::size_t i = 0; i < across; ++i) {
            in_row += special[j * across + i];
            count(i + 1, j + 1) = count(i + 1, j) + in_row;
        }
    }
    // The blocks within the reach of block b: first to last (left out).
    const auto first = [reach](std::size_t b) {
        const std::size_t start = b * whole_block_side;
        return start > reach ? (start - reach) / whole_block_side : 0;
    };
    const auto last = [reach](std::size_t b, std::size_t blocks) {
        return std::min(((b + 1) * whole_block_side - 1 + reach) / whole_block_side + 1, blocks);
    };
    std::vector<std::uint32_t> bits((across * down + 31) / 32);
    for (std::size_t j = 0; j < down; ++j) {
        const std::size_t top = first(j);
        const std::size_t bottom = last(j, down);
        for (std::size_t i = 0; i < across; ++i) {
            const std::size_t left = first(i);
            const std::size_t right = last(i, across);
            if (count(right, bottom) + count(left, top) ==
                count(left, bottom) + count(right, top)) {
                const std::size_t block = j * across + i;
                bits[block / 32] |= std::uint32_t{1} << (block % 32);
            }
        }
    }
    return bits;
}

} // namespace

Image gaussian_smoothing_on_gpu(const Image& input, const SymmetricKernel& kernel,
                                const std::optional<UnsharpSettings>& unsharp,
                                const ExecutionContext& context) {
    if (kernel.spacing != 1 || kernel.weights.empty() || !smooths_directly(kernel)) {
        throw std::invalid_argument("gaussian_smoothing_on_gpu: the kernel must have spacing 1 "
                                    "and at most largest_direct_taps weights beyond the centre");
    }
    std::vector<std::uint32_t> constants;
    for (const double weight : kernel.weights) {
        const Float64Words words = float64_words(weight);
        constants.push_back(words.low);
        constants.push_back(words.high);
    }
    const FullWeights full = full_weights(kernel);
    const Float64Words column = float64_words(full.column);
    constants.insert(constants.end(),
                     {column.low, column.high, std::bit_cast<std::uint32_t>(full.row)});
    // smooth_plane uses the normalised convolution exactly for the channels with a sample that
    // is not finite, so the kernel must know which they are before it starts.
    std::vector<std::vector<std::byte>> blocks;
    bool any_normalised = false;
    const ExecutionContext scanning = context.part(0.0, scanning_share);
    for (std::size_t c = 0; c < input.channels(); ++c) {
        KernelParameters parameters;
        parameters.mode = unsharp ? 1 : 0;
        if (!all_finite(input.plane(c), scanning)) {
            parameters.normalised = static_cast<std::uint32_t>(constants.size());
            const std::vector<std::uint32_t> blocks_of_channel = whole_blocks(
                input.plane(c), input.width(), input.height(), kernel.reach(), scanning);
            constants.insert(constants.end(), blocks_of_channel.begin(), blocks_of_channel.end());
        }
        parameters.weight_count = static_cast<std::uint32_t>(kernel.weights.size());
        parameters.amount = float64_words(unsharp ? unsharp->amount : 0.0);
        parameters.threshold = float64_words(unsharp ? unsharp->threshold : 0.0);
        any_normalised = any_normalised || parameters.normalised != 0;
        blocks.push_back(tile_parameters(parameters));
    }
    scanning.report_progress(1.0);
    const TileKernel tile_kernel{.name = "gaussian_smoothing",
                                 .source = kernels::gaussian_smoothing,
                                 .margin = kernel.reach(),
                                 .passes = 2,
                                 .scratch_planes = any_normalised ? 2U : 1U,
                                 .constants = constants};
    return run_tile_kernel(input, tile_kernel, blocks, context.part(scanning_share, 1.0));
}

Image fast_gaussian_smoothing_on_gpu(const Image& input, const SymmetricKernel& kernel,
                                     const std::optional<UnsharpSettings>& unsharp,
                                     const ExecutionContext& context) {
    if (kernel.spacing != 1 || kernel.weights.empty() || !smooths_directly(kernel)) {
        throw std::invalid_argument(
            "fast_gaussian_smoothing_on_gpu: the kernel must have spacing 1 and at most "
            "largest_direct_taps weights beyond the centre");
    }
    std::vector<std::uint32_t> constants;
    for (const double weight : kernel.weights) {
        constants.push_back(std::bit_cast<std::uint32_t>(static_cast<float>(weight)));
    }
    std::vector<std::vector<std::byte>> blocks;
    bool any_normalised = false;
    const ExecutionContext scanning = context.part(0.0, scanning_share);
    for (std::size_t c = 0; c < input.channels(); ++c) {
        FastKernelParameters parameters;
        parameters.mode = unsharp ? 1 : 0;
        parameters.normalised = all_finite(input.plane(c), scanning) ? 0 : 1;
        parameters.weight_count = static_cast<std::uint32_t>(kernel.weights.size());
        parameters.amount = static_cast<float>(unsharp ? unsharp->amount : 0.0);
        parameters.threshold = static_cast<float>(unsharp ? unsharp->threshold : 0.0);
        any_normalised = any_normalised || parameters.normalised != 0;
        blocks.push_back(tile_parameters(parameters));
    }
    scanning.report_progress(1.0);
    const TileKernel tile_kernel{.name = "gaussian_smoothing_fast",
                                 .source = kernels::gaussian_smoothing_fast,
                                 .margin = kernel.reach(),
                                 .passes = 2,
                                 .scratch_planes = any_normalised ? 2U : 1U,
                                 .constants = constants};
    return run_tile_kernel(input, tile_kernel, blocks, context.part(scanning_share, 1.0));
}

} // namespace starbench::detail
