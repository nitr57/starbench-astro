// SPDX-License-Identifier: GPL-3.0-or-later

#include "processes/convolution_gpu.h"

#include "gpu/tiled_kernel.h"
#include "kernels/convolution.comp.h"
#include "kernels/convolution_fast.comp.h"
#include "multiscale/plane_filters.h"
#include "process/float_result.h"
#include "tiling/tile_plan.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace starbench::detail {

namespace {

/// The kernel's own parameters, member for member as in convolution.comp.
struct KernelParameters {
    std::uint32_t first_tap = 0;
    std::uint32_t tap_count = 0;
    std::uint32_t reach_left = 0;
    std::uint32_t reach_right = 0;
    std::uint32_t reach_top = 0;
    std::uint32_t reach_bottom = 0;
    std::uint32_t masked = 0;
    std::uint32_t negative = 0;
    std::uint32_t scale = 0;
    Float64Words total;
};

/// The fast kernel's own parameters, member for member as in convolution_fast.comp.
struct FastKernelParameters {
    std::uint32_t first_tap = 0;
    std::uint32_t tap_count = 0;
    std::uint32_t reach_left = 0;
    std::uint32_t reach_right = 0;
    std::uint32_t reach_top = 0;
    std::uint32_t reach_bottom = 0;
    std::uint32_t masked = 0;
    std::uint32_t negative = 0;
    std::uint32_t scale = 0;
    float total = 0.0F;
};

/// Share of the progress range for finding the channels with special values.
constexpr double scanning_share = 0.02;

/// The most taps times pixels per channel of the work of one tile, so that one submission takes
/// no longer than one of the widest Gaussian of gaussian_smoothing.comp: its two passes add
/// largest_direct_taps + 1 terms each (a weight times a pair of samples, the work of one tap
/// here) for each pixel of a tile of preferred_tile_pixels. A submission that runs for seconds
/// can make the driver reset the device: a kernel of 3969 taps over tiles of 2^24 pixels of three
/// channels took more than two seconds per tile in the emulation on a large discrete card.
constexpr double tile_work =
    2.0 * static_cast<double>(largest_direct_taps + 1) * static_cast<double>(preferred_tile_pixels);

/// Appends the taps of a kernel to the constant words in the order of convolve_direct: rows from
/// the top, in each the weights other than 0 from the left; dx and dy are the offsets of the
/// sample a tap weighs, followed by the weight as a double (two words, low first) or, for the
/// fast kernel, as a float.
void append_taps(const Kernel2d& kernel, bool fast, std::vector<std::uint32_t>& words) {
    for (std::size_t j = 0; j < kernel.height; ++j) {
        for (std::size_t i = 0; i < kernel.width; ++i) {
            const double w = kernel.at(i, j);
            if (w == 0.0) {
                continue;
            }
            const auto dx =
                static_cast<std::int32_t>(kernel.centre_x) - static_cast<std::int32_t>(i);
            const auto dy =
                static_cast<std::int32_t>(kernel.centre_y) - static_cast<std::int32_t>(j);
            words.push_back(std::bit_cast<std::uint32_t>(dx));
            words.push_back(std::bit_cast<std::uint32_t>(dy));
            if (fast) {
                words.push_back(std::bit_cast<std::uint32_t>(float_result(w)));
            } else {
                const Float64Words weight = float64_words(w);
                words.push_back(weight.low);
                words.push_back(weight.high);
            }
        }
    }
}

/// Runs convolution.comp, or with fast convolution_fast.comp, over input.
Image run_convolution(const Image& input, std::span<const Kernel2d> kernels, bool fast,
                      const ExecutionContext& context) {
    const std::size_t channels = input.channels();
    if (kernels.empty() || (kernels.size() != 1 && kernels.size() != channels)) {
        throw std::invalid_argument("convolution_on_gpu: one kernel, or one for each channel");
    }
    if (!device_takes_image(input.width(), input.height())) {
        throw std::invalid_argument("convolution_on_gpu: the image is too large for the device");
    }
    const std::size_t words_per_tap = fast ? 3 : 4;
    std::vector<std::uint32_t> words;
    std::vector<KernelParameters> of_kernels;
    std::vector<double> totals;
    std::size_t margin = 0;
    for (const Kernel2d& kernel : kernels) {
        const std::size_t taps = nonzero_tap_count(kernel);
        if (kernel.width == 0 || kernel.height == 0 ||
            kernel.weights.size() != kernel.width * kernel.height ||
            kernel.centre_x >= kernel.width || kernel.centre_y >= kernel.height ||
            taps > largest_device_taps) {
            throw std::invalid_argument("convolution_on_gpu: a kernel does not fit");
        }
        KernelParameters parameters;
        parameters.first_tap = static_cast<std::uint32_t>(words.size() / words_per_tap);
        parameters.tap_count = static_cast<std::uint32_t>(taps);
        append_taps(kernel, fast, words);
        parameters.reach_left = static_cast<std::uint32_t>(kernel.width - 1 - kernel.centre_x);
        parameters.reach_right = static_cast<std::uint32_t>(kernel.centre_x);
        parameters.reach_top = static_cast<std::uint32_t>(kernel.height - 1 - kernel.centre_y);
        parameters.reach_bottom = static_cast<std::uint32_t>(kernel.centre_y);
        const std::size_t reach =
            std::max<std::size_t>({parameters.reach_left, parameters.reach_right,
                                   parameters.reach_top, parameters.reach_bottom});
        if (reach > largest_kernel_reach) {
            throw std::invalid_argument("convolution_on_gpu: a kernel reaches too far");
        }
        margin = std::max(margin, reach);
        parameters.negative = has_negative_weight(kernel) ? 1 : 0;
        // The sum of all weights, in the order of convolve_direct's weight_sums.
        double total = 0.0;
        for (const double w : kernel.weights) {
            total += w;
        }
        parameters.scale = kernel.divided_by_sum ? 0 : 1;
        parameters.total = float64_words(total);
        of_kernels.push_back(parameters);
        totals.push_back(total);
    }
    // Kernels without a weight other than 0 have no taps, and their results are 0 as on the
    // CPU; the buffer of the taps is never empty.
    if (words.empty()) {
        words.assign(words_per_tap, 0U);
    }
    // convolve_direct takes the rules for samples without a value exactly for the channels with
    // such a sample, so the kernel must know which they are before it starts.
    std::vector<std::vector<std::byte>> blocks;
    const ExecutionContext scanning = context.part(0.0, scanning_share);
    for (std::size_t c = 0; c < channels; ++c) {
        const std::size_t k = kernels.size() == 1 ? 0 : c;
        KernelParameters parameters = of_kernels[k];
        parameters.masked = all_finite(input.plane(c), scanning) ? 0 : 1;
        if (fast) {
            const FastKernelParameters fast_parameters{.first_tap = parameters.first_tap,
                                                       .tap_count = parameters.tap_count,
                                                       .reach_left = parameters.reach_left,
                                                       .reach_right = parameters.reach_right,
                                                       .reach_top = parameters.reach_top,
                                                       .reach_bottom = parameters.reach_bottom,
                                                       .masked = parameters.masked,
                                                       .negative = parameters.negative,
                                                       .scale = parameters.scale,
                                                       .total = float_result(totals[k])};
            blocks.push_back(tile_parameters(fast_parameters));
        } else {
            blocks.push_back(tile_parameters(parameters));
        }
    }
    scanning.report_progress(1.0);
    // Tiles of at most tile_work / taps pixels, but never fewer than a tile with a one-pixel core
    // needs; a tile limit of the context stays where it is lower, and one above it is lowered
    // to it.
    std::size_t most_taps = 1;
    for (const KernelParameters& parameters : of_kernels) {
        most_taps = std::max<std::size_t>(most_taps, parameters.tap_count);
    }
    const auto by_work =
        std::max(static_cast<std::uint64_t>(tile_work / static_cast<double>(most_taps)),
                 smallest_tile_limit(input.width(), input.height(), margin));
    ExecutionContext running = context.part(scanning_share, 1.0);
    const std::size_t requested = running.gpu.max_tile_pixels;
    if (requested != 0 ? requested > by_work : by_work < preferred_tile_pixels) {
        running.gpu.max_tile_pixels = static_cast<std::size_t>(by_work);
    }
    const TileKernel tile_kernel{.name = fast ? "convolution_fast" : "convolution",
                                 .source = fast ? kernels::convolution_fast : kernels::convolution,
                                 .margin = margin,
                                 .passes = 1,
                                 .scratch_planes = 0,
                                 .constants = words};
    return run_tile_kernel(input, tile_kernel, blocks, running);
}

} // namespace

std::size_t nonzero_tap_count(const Kernel2d& kernel) noexcept {
    return static_cast<std::size_t>(std::count_if(kernel.weights.begin(), kernel.weights.end(),
                                                  [](double w) { return w != 0.0; }));
}

Image convolution_on_gpu(const Image& input, std::span<const Kernel2d> kernels,
                         const ExecutionContext& context) {
    return run_convolution(input, kernels, false, context);
}

bool device_takes_image(std::size_t width, std::size_t height) noexcept {
    return width <= largest_device_side && height <= largest_device_side;
}

double fast_convolution_bound(std::size_t taps, double magnitudes, bool tiled) {
    constexpr double u = 0x1p-24;
    const auto additions = static_cast<double>(16 + (taps + 15) / 16);
    const double e = (2.0 * additions + 4.0) * u;
    return (2.0 * e + 9.5 * u + (tiled ? 4e-8 : 0x1p-40)) * magnitudes + 0x1p-110;
}

Image fast_convolution_on_gpu(const Image& input, std::span<const Kernel2d> kernels,
                              const ExecutionContext& context) {
    return run_convolution(input, kernels, true, context);
}

} // namespace starbench::detail
