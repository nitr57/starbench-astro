// SPDX-License-Identifier: GPL-3.0-or-later

#include "processes/gaussian_smoothing.h"

#include "gpu/tiled_kernel.h"
#include "kernels/gaussian_smoothing.comp.h"
#include "kernels/gaussian_smoothing_fast.comp.h"

#include <bit>
#include <cstddef>
#include <cstdint>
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
    // smooth_plane uses the normalised convolution exactly for the channels with a sample that
    // is not finite, so the kernel must know which they are before it starts.
    std::vector<std::vector<std::byte>> blocks;
    bool any_normalised = false;
    const ExecutionContext scanning = context.part(0.0, scanning_share);
    for (std::size_t c = 0; c < input.channels(); ++c) {
        KernelParameters parameters;
        parameters.mode = unsharp ? 1 : 0;
        parameters.normalised = all_finite(input.plane(c), scanning) ? 0 : 1;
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
