// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/compact_sources.h"

#include "multiscale/median_wavelet.h"
#include "multiscale/morphology.h"
#include "multiscale/starlet.h"
#include "multiscale/support_estimate.h"
#include "process/float_result.h"
#include "process/parallel.h"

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

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// Rows per block of the painting of the window; centres per block of the profiles.
constexpr std::size_t rows_per_block = 32;
constexpr std::size_t centres_per_block = 64;

/// The starlet layers of the detection: 2 and 4 pixels.
constexpr std::size_t first_detection_layer = 1;
constexpr std::size_t last_detection_layer = 2;

/// The offsets of each ring of 1 pixel about a centre: the samples within the largest radius
/// along each axis whose distance rounds to the ring's radius.
struct Offset {
    std::ptrdiff_t dx = 0;
    std::ptrdiff_t dy = 0;
};
std::vector<std::vector<Offset>> ring_offsets() {
    constexpr auto reach = static_cast<std::ptrdiff_t>(compact_source_largest_radius);
    std::vector<std::vector<Offset>> rings(compact_source_largest_radius + 1);
    for (std::ptrdiff_t dy = -reach; dy <= reach; ++dy) {
        for (std::ptrdiff_t dx = -reach; dx <= reach; ++dx) {
            // A distance is never halfway between two whole numbers (k + 1/2 squared is no
            // whole number), so rounding is plain.
            const auto ring = static_cast<std::size_t>(
                std::lround(std::sqrt(static_cast<double>(dx * dx + dy * dy))));
            if (ring < rings.size()) {
                rings[ring].push_back(Offset{.dx = dx, .dy = dy});
            }
        }
    }
    return rings;
}

} // namespace

CompactSourceModel compact_source_model(std::span<const float> plane, PlaneSize size,
                                        std::span<const std::uint8_t> usable,
                                        std::span<const double> layer_noise, double sample_noise,
                                        std::span<const float> factor,
                                        const ExecutionContext& context, DeviceMedian* device) {
    const std::size_t count = size.count();
    if (plane.size() != count || (!usable.empty() && usable.size() != count) ||
        layer_noise.size() < support_estimate_layers || !(sample_noise >= 0.0) ||
        (!factor.empty() && factor.size() != count)) {
        throw std::invalid_argument("compact_source_model: invalid arguments");
    }
    if (count == 0) {
        context.report_progress(1.0);
        return {};
    }
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    const auto local = [&](std::size_t s) {
        return factor.empty() ? 1.0 : static_cast<double>(factor[s]);
    };
    const double sigma = sample_noise;

    // The centres (step 3).
    std::vector<std::uint8_t> centres(count, 0);
    {
        PlaneBuffer details(count);
        PlaneBuffer maxima(count);
        for_each_starlet_layer(
            plane, size, last_detection_layer + 1, usable, context.part(0.0, 0.1), 0.6,
            [&](std::size_t layer, std::span<const float> finer, std::span<const float> coarser,
                const ExecutionContext& part) {
                if (layer < first_detection_layer) {
                    return;
                }
                parallel_for(count, samples_per_block, part.part(0.0, 0.2),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t s = begin; s < end; ++s) {
                                     details[s] = float_result(static_cast<double>(finer[s]) -
                                                               static_cast<double>(coarser[s]));
                                     maxima[s] = details[s];
                                 }
                             });
                local_maximum(maxima, size, 1, usable, part.part(0.2, 0.8));
                const double limit = compact_source_detection * layer_noise[layer];
                parallel_for(count, samples_per_block, part.part(0.8, 1.0),
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t s = begin; s < end; ++s) {
                                     const auto w = static_cast<double>(details[s]);
                                     if (taken(s) && w >= static_cast<double>(maxima[s]) &&
                                         w > limit * local(s)) {
                                         centres[s] = 1;
                                     }
                                 }
                             });
            });
    }

    // The estimate (step 1), then S0 in its place (step 2).
    PlaneBuffer bright(count);
    support_estimate(plane, size, usable, layer_noise, factor, bright, context.part(0.1, 0.45));
    for_each_median_layer(
        bright, size, MedianDecomposition::median, compact_source_median_layers, usable,
        context.part(0.45, 0.75), 0.05,
        [&](const MedianLayer& layer, const ExecutionContext& part) {
            if (layer.layer + 1 != compact_source_median_layers) {
                return;
            }
            // The transform holds its own copy of the estimate.
            const std::span<const double> coarser = layer.coarser;
            parallel_for(count, samples_per_block, part, [&](std::size_t begin, std::size_t end) {
                for (std::size_t s = begin; s < end; ++s) {
                    bright[s] = taken(s) ? float_result(std::max(
                                               static_cast<double>(bright[s]) - coarser[s], 0.0))
                                         : 0.0F;
                }
            });
        },
        MedianDiscs::one, device);

    // The radius of each source (step 4). The centres in row order, a block of rows at a time
    // between the checks for a cancellation.
    std::vector<std::size_t> found;
    for (std::size_t row = 0; row < size.height; row += rows_per_block) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        const std::size_t end = std::min(size.height, row + rows_per_block) * size.width;
        for (std::size_t s = row * size.width; s < end; ++s) {
            if (centres[s] != 0) {
                found.push_back(s);
            }
        }
    }
    CompactSourceModel result;
    result.sources = found.size();
    const std::vector<std::vector<Offset>> rings = ring_offsets();
    std::vector<std::size_t> radii(found.size(), compact_source_largest_radius);
    const auto width = static_cast<std::ptrdiff_t>(size.width);
    const auto height = static_cast<std::ptrdiff_t>(size.height);
    parallel_for(found.size(), centres_per_block, context.part(0.75, 0.8),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t c = begin; c < end; ++c) {
                         const std::size_t s = found[c];
                         const auto x = static_cast<std::ptrdiff_t>(s % size.width);
                         const auto y = static_cast<std::ptrdiff_t>(s / size.width);
                         const double floor = compact_source_profile_floor * sigma * local(s);
                         double inside = static_cast<double>(bright[s]);
                         for (std::size_t ring = 1; ring < rings.size(); ++ring) {
                             double sum = 0.0;
                             std::size_t n = 0;
                             for (const Offset& offset : rings[ring]) {
                                 const std::ptrdiff_t px = x + offset.dx;
                                 const std::ptrdiff_t py = y + offset.dy;
                                 if (px < 0 || py < 0 || px >= width || py >= height) {
                                     continue;
                                 }
                                 const auto at = static_cast<std::size_t>(py * width + px);
                                 if (taken(at)) {
                                     sum += static_cast<double>(bright[at]);
                                     ++n;
                                 }
                             }
                             const double mean = n > 0 ? sum / static_cast<double>(n) : 0.0;
                             if (n == 0 || mean < floor || mean > inside) {
                                 radii[c] = ring;
                                 break;
                             }
                             inside = mean;
                         }
                     }
                 });

    // The window: the discs, then the smoothing.
    PlaneBuffer window(count);
    parallel_for(
        size.height, rows_per_block, context.part(0.8, 0.82),
        [&](std::size_t begin, std::size_t end) {
            for (std::size_t s = begin * size.width; s < end * size.width; ++s) {
                window[s] = 0.0F;
            }
            constexpr auto reach =
                static_cast<std::ptrdiff_t>(compact_source_largest_radius + compact_source_margin);
            // The centres in row order whose discs reach these rows.
            const auto first_row = static_cast<std::ptrdiff_t>(begin) - reach;
            const std::size_t first =
                first_row <= 0 ? 0 : static_cast<std::size_t>(first_row) * size.width;
            auto c = static_cast<std::size_t>(std::lower_bound(found.begin(), found.end(), first) -
                                              found.begin());
            for (; c < found.size(); ++c) {
                const auto y = static_cast<std::ptrdiff_t>(found[c] / size.width);
                if (y - reach >= static_cast<std::ptrdiff_t>(end)) {
                    break;
                }
                const auto x = static_cast<std::ptrdiff_t>(found[c] % size.width);
                const auto r = static_cast<std::ptrdiff_t>(radii[c] + compact_source_margin);
                const std::ptrdiff_t top = std::max(y - r, static_cast<std::ptrdiff_t>(begin));
                const std::ptrdiff_t bottom = std::min(y + r, static_cast<std::ptrdiff_t>(end) - 1);
                for (std::ptrdiff_t py = top; py <= bottom; ++py) {
                    const std::ptrdiff_t dy = py - y;
                    const auto half = static_cast<std::ptrdiff_t>(
                        std::floor(std::sqrt(static_cast<double>(r * r - dy * dy))));
                    const std::ptrdiff_t left = std::max(x - half, std::ptrdiff_t{0});
                    const std::ptrdiff_t right = std::min(x + half, width - 1);
                    for (std::ptrdiff_t px = left; px <= right; ++px) {
                        window[static_cast<std::size_t>(py * width + px)] = 1.0F;
                    }
                }
            }
        });
    std::vector<float> denominators;
    smooth_plane(window, window, size, starlet_kernel(0), {}, denominators,
                 context.part(0.82, 0.85));

    // S1 in the place of S0, Ss beside it (step 5).
    parallel_for(count, samples_per_block, context.part(0.85, 0.86),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t s = begin; s < end; ++s) {
                         bright[s] = float_result(static_cast<double>(bright[s]) *
                                                  static_cast<double>(window[s]));
                     }
                 });
    result.model.resize(count);
    smooth_plane(bright, result.model, size, starlet_kernel(0), usable, denominators,
                 context.part(0.86, 0.9));
    const NearestPixels nearest = nearest_set_pixels(centres, size, context.part(0.9, 0.97));
    result.core.swap(window);
    const double spread = 2.0 * compact_source_core * compact_source_core;
    parallel_for(count, samples_per_block, context.part(0.97, 1.0),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t s = begin; s < end; ++s) {
                         if (!taken(s)) {
                             result.model[s] = 0.0F;
                             result.core[s] = 0.0F;
                             continue;
                         }
                         const double kappa =
                             std::exp(-static_cast<double>(nearest.squared_distance[s]) / spread);
                         const auto sharp = static_cast<double>(bright[s]);
                         const auto smooth = static_cast<double>(result.model[s]);
                         const double scale = compact_source_blend * sigma * local(s);
                         const double share = scale > 0.0 ? std::clamp(smooth / scale, 0.0, 1.0)
                                                          : (smooth > 0.0 ? 1.0 : 0.0);
                         const double a = std::max(share, kappa);
                         result.model[s] = float_result(a * sharp + (1.0 - a) * smooth);
                         result.core[s] = static_cast<float>(kappa);
                     }
                 });
    return result;
}

} // namespace starbench::detail
