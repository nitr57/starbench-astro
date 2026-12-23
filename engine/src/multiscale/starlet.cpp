// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/starlet.h"

#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace starbench::detail {

namespace {

/// Samples per block of the loops that copy or combine whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// The one-dimensional impulse responses of c_0 .. c_count, centred, each of length
/// 2 starlet_reach(count) + 1.
std::vector<std::vector<double>> impulse_responses(std::size_t count) {
    const std::size_t reach = starlet_reach(count);
    const std::size_t n = 2 * reach + 1;
    std::vector<std::vector<double>> responses;
    std::vector<double> current(n, 0.0);
    current[reach] = 1.0;
    responses.push_back(current);
    constexpr std::array<double, 3> h{6.0 / 16.0, 4.0 / 16.0, 1.0 / 16.0};
    for (std::size_t j = 0; j < count; ++j) {
        const auto spacing = static_cast<std::ptrdiff_t>(std::size_t{1} << j);
        std::vector<double> next(n, 0.0);
        for (std::size_t i = 0; i < n; ++i) {
            double sum = 0.0;
            for (std::ptrdiff_t k = -2; k <= 2; ++k) {
                const std::ptrdiff_t source = static_cast<std::ptrdiff_t>(i) + k * spacing;
                if (source >= 0 && source < static_cast<std::ptrdiff_t>(n)) {
                    sum += h[static_cast<std::size_t>(k < 0 ? -k : k)] *
                           current[static_cast<std::size_t>(source)];
                }
            }
            next[i] = sum;
        }
        current.swap(next);
        responses.push_back(current);
    }
    return responses;
}

/// The noise of the difference of two smoothed planes with the impulse responses a and b.
double noise_of_difference(const std::vector<double>& a, const std::vector<double>& b) {
    double aa = 0.0;
    double ab = 0.0;
    double bb = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        aa += a[i] * a[i];
        ab += a[i] * b[i];
        bb += b[i] * b[i];
    }
    return std::sqrt(aa * aa - 2.0 * ab * ab + bb * bb);
}

std::array<double, max_starlet_layers> compute_noise_factors() {
    // The responses are long enough that nothing reaches their ends, so the sums are exact up
    // to rounding.
    const auto responses = impulse_responses(max_starlet_layers);
    std::array<double, max_starlet_layers> factors{};
    for (std::size_t j = 0; j < max_starlet_layers; ++j) {
        factors[j] = noise_of_difference(responses[j], responses[j + 1]);
    }
    return factors;
}

} // namespace

SymmetricKernel starlet_kernel(std::size_t scale) {
    if (scale >= max_starlet_layers) {
        throw std::invalid_argument("starlet_kernel: scale out of range");
    }
    return SymmetricKernel{.weights = {6.0 / 16.0, 4.0 / 16.0, 1.0 / 16.0},
                           .spacing = std::size_t{1} << scale};
}

std::size_t starlet_reach(std::size_t layers) { return 2 * ((std::size_t{1} << layers) - 1); }

double starlet_noise_factor(std::size_t layer) {
    static const std::array<double, max_starlet_layers> factors = compute_noise_factors();
    if (layer >= max_starlet_layers) {
        throw std::invalid_argument("starlet_noise_factor: layer out of range");
    }
    return factors[layer];
}

double starlet_band_noise_factor(std::size_t first, std::size_t last) {
    if (first >= last || last > max_starlet_layers) {
        throw std::invalid_argument("starlet_band_noise_factor: layers out of range");
    }
    const auto responses = impulse_responses(last);
    return noise_of_difference(responses[first], responses[last]);
}

void for_each_starlet_layer(std::span<const float> plane, PlaneSize size, std::size_t layers,
                            std::span<const std::uint8_t> usable, const ExecutionContext& context,
                            double visitor_share, const StarletVisitor& visit) {
    if (layers == 0 || layers > max_starlet_layers || plane.size() != size.count() ||
        (!usable.empty() && usable.size() != size.count()) || !(visitor_share >= 0.0) ||
        !(visitor_share <= 1.0)) {
        throw std::invalid_argument("for_each_starlet_layer: invalid arguments");
    }
    // smooth_plane writes every sample of coarser.
    PlaneBuffer finer(size.count());
    PlaneBuffer coarser(size.count());
    copy_plane(plane, finer, context);
    std::vector<float> denominators;
    const double share = 1.0 / static_cast<double>(layers);
    for (std::size_t j = 0; j < layers; ++j) {
        const double begin = share * static_cast<double>(j);
        const double middle = begin + share * (1.0 - visitor_share);
        const double end = j + 1 == layers ? 1.0 : share * static_cast<double>(j + 1);
        smooth_plane(finer, coarser, size, starlet_kernel(j), usable, denominators,
                     context.part(begin, middle));
        visit(j, finer, coarser, context.part(middle, end));
        std::swap(finer, coarser);
    }
}

StarletLayers starlet_decompose(std::span<const float> plane, PlaneSize size, std::size_t layers,
                                std::span<const std::uint8_t> usable,
                                const ExecutionContext& context) {
    StarletLayers result;
    result.size = size;
    result.details.resize(layers);
    for_each_starlet_layer(plane, size, layers, usable, context, 0.2,
                           [&](std::size_t layer, std::span<const float> finer,
                               std::span<const float> coarser, const ExecutionContext& part) {
                               auto& detail = result.details[layer];
                               detail.resize(size.count());
                               parallel_for(size.count(), samples_per_block, part,
                                            [&](std::size_t begin, std::size_t end) {
                                                for (std::size_t i = begin; i < end; ++i) {
                                                    detail[i] = float_result(
                                                        static_cast<double>(finer[i]) -
                                                        static_cast<double>(coarser[i]));
                                                }
                                            });
                               if (layer + 1 == layers) {
                                   result.residual.assign(coarser.begin(), coarser.end());
                               }
                           });
    return result;
}

std::vector<float> starlet_reconstruct(const StarletLayers& layers) {
    std::vector<float> plane(layers.residual.size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        double sum = 0.0;
        for (const auto& detail : layers.details) {
            sum += static_cast<double>(detail[i]);
        }
        sum += static_cast<double>(layers.residual[i]);
        plane[i] = float_result(sum);
    }
    return plane;
}

double estimate_noise(std::span<const float> finer, std::span<const float> coarser,
                      std::span<const std::uint8_t> usable, std::span<float> scratch,
                      const ExecutionContext& context) {
    if (finer.size() != coarser.size() || scratch.size() < finer.size() ||
        (!usable.empty() && usable.size() != finer.size())) {
        throw std::invalid_argument("estimate_noise: sizes do not fit");
    }
    std::size_t count = 0;
    if (usable.empty()) {
        count = finer.size();
        parallel_for(count, samples_per_block, context.part(0.0, 0.1),
                     [&](std::size_t begin, std::size_t end) {
                         for (std::size_t i = begin; i < end; ++i) {
                             scratch[i] = float_result(static_cast<double>(finer[i]) -
                                                       static_cast<double>(coarser[i]));
                         }
                     });
    } else {
        // The usable details in the order of the samples: each block counts its usable samples,
        // and writes its details after those of the blocks before it.
        const std::size_t blocks = (finer.size() + samples_per_block - 1) / samples_per_block;
        std::vector<std::size_t> offsets(blocks + 1, 0);
        ExecutionContext quiet = context;
        quiet.progress = {};
        parallel_for(finer.size(), samples_per_block, quiet,
                     [&](std::size_t begin, std::size_t end) {
                         offsets[begin / samples_per_block + 1] = static_cast<std::size_t>(
                             std::count_if(usable.begin() + static_cast<std::ptrdiff_t>(begin),
                                           usable.begin() + static_cast<std::ptrdiff_t>(end),
                                           [](std::uint8_t use) { return use != 0; }));
                     });
        for (std::size_t block = 0; block < blocks; ++block) {
            offsets[block + 1] += offsets[block];
        }
        count = offsets[blocks];
        parallel_for(finer.size(), samples_per_block, context.part(0.0, 0.1),
                     [&](std::size_t begin, std::size_t end) {
                         std::size_t out = offsets[begin / samples_per_block];
                         for (std::size_t i = begin; i < end; ++i) {
                             if (usable[i] != 0) {
                                 scratch[out++] = float_result(static_cast<double>(finer[i]) -
                                                               static_cast<double>(coarser[i]));
                             }
                         }
                     });
    }
    // Details that overflow to infinity are left out with the bounds.
    const RangeStatistics statistics =
        range_statistics(scratch.first(count), -std::numeric_limits<float>::max(),
                         std::numeric_limits<float>::max(), context.part(0.1, 1.0));
    if (statistics.count == 0) {
        return 0.0;
    }
    return mad_to_standard_deviation * statistics.mad / starlet_noise_factor(0);
}

} // namespace starbench::detail
