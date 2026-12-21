// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/support_estimate.h"

#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace starbench::detail {

namespace {

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

static_assert(support_estimate_layers <= 8, "the support of a sample is one byte");

} // namespace

void support_estimate(std::span<const float> plane, PlaneSize size,
                      std::span<const std::uint8_t> usable, std::span<const double> layer_noise,
                      std::span<const float> factor, std::span<float> estimate,
                      const ExecutionContext& context) {
    const std::size_t count = size.count();
    if (plane.size() != count || estimate.size() != count ||
        (!usable.empty() && usable.size() != count) ||
        layer_noise.size() < support_estimate_layers ||
        (!factor.empty() && factor.size() != count)) {
        throw std::invalid_argument("support_estimate: invalid arguments");
    }
    if (count == 0) {
        context.report_progress(1.0);
        return;
    }
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    const auto local = [&](std::size_t s) {
        return factor.empty() ? 1.0 : static_cast<double>(factor[s]);
    };
    constexpr std::size_t layers = support_estimate_layers;
    const double share = 1.0 / static_cast<double>(support_estimate_rounds + 1);

    // The support, the supported coefficients and c_J of the plane, and the floor.
    std::vector<std::uint8_t> support(count, 0);
    PlaneBuffer supported(count);
    PlaneBuffer coarse(count);
    const std::size_t blocks = (count + samples_per_block - 1) / samples_per_block;
    std::vector<double> lowest(blocks, std::numeric_limits<double>::infinity());
    for_each_starlet_layer(
        plane, size, layers, usable, context.part(0.0, share), 0.2,
        [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
            const ExecutionContext& part) {
            const double threshold = support_estimate_significance * layer_noise[layer];
            const auto bit = static_cast<std::uint8_t>(1U << layer);
            parallel_for(count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
                double low = std::numeric_limits<double>::infinity();
                for (std::size_t s = begin; s < end; ++s) {
                    if (layer == 0) {
                        supported[s] = 0.0F;
                    }
                    if (!taken(s)) {
                        continue;
                    }
                    const double w =
                        static_cast<double>(finer[s]) - static_cast<double>(coarser[s]);
                    if (std::abs(w) >= threshold * local(s)) {
                        support[s] = static_cast<std::uint8_t>(support[s] | bit);
                        supported[s] = float_result(static_cast<double>(supported[s]) + w);
                    }
                    if (layer == 1) {
                        low = std::min(low, static_cast<double>(coarser[s]));
                    }
                    if (layer + 1 == layers) {
                        coarse[s] = coarser[s];
                    }
                }
                if (layer == 1) {
                    lowest[begin / samples_per_block] = low;
                }
            });
        });
    // Without a usable sample there is no floor (and nothing to estimate).
    const double lowest_sample = *std::min_element(lowest.begin(), lowest.end());
    const double floor =
        std::isfinite(lowest_sample) ? lowest_sample : -std::numeric_limits<double>::infinity();
    parallel_for(count, samples_per_block, context.part(share, share),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t s = begin; s < end; ++s) {
                         estimate[s] = taken(s) ? float_result(static_cast<double>(coarse[s]) +
                                                               static_cast<double>(supported[s]))
                                                : plane[s];
                     }
                 });

    // The rounds: the supported coefficients of the residual and its c_J are added.
    PlaneBuffer taken_back(count);
    for (std::size_t round = 0; round < support_estimate_rounds; ++round) {
        for_each_starlet_layer(
            estimate, size, layers, usable,
            context.part(share * static_cast<double>(round + 1),
                         share * static_cast<double>(round + 2)),
            0.2,
            [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
                const ExecutionContext& part) {
                const auto bit = static_cast<std::uint8_t>(1U << layer);
                parallel_for(
                    count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
                        for (std::size_t s = begin; s < end; ++s) {
                            if (layer == 0) {
                                taken_back[s] = 0.0F;
                            }
                            if (!taken(s)) {
                                continue;
                            }
                            if ((support[s] & bit) != 0) {
                                taken_back[s] = float_result(static_cast<double>(taken_back[s]) +
                                                             (static_cast<double>(finer[s]) -
                                                              static_cast<double>(coarser[s])));
                            }
                            if (layer + 1 == layers) {
                                // The transform holds its own copy of the estimate, which may
                                // change now.
                                const double next = static_cast<double>(estimate[s]) +
                                                    (static_cast<double>(coarse[s]) -
                                                     static_cast<double>(coarser[s])) +
                                                    (static_cast<double>(supported[s]) -
                                                     static_cast<double>(taken_back[s]));
                                estimate[s] = float_result(std::max(next, floor));
                            }
                        }
                    });
            });
    }
}

} // namespace starbench::detail
