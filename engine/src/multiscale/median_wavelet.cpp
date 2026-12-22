// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/median_wavelet.h"

#include "multiscale/median_transform.h"
#include "multiscale/starlet.h"
#include "process/float_result.h"
#include "process/parallel.h"
#include "statistics_range.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace starbench::detail {

namespace {

/// Samples per block of the loops over whole planes.
constexpr std::size_t samples_per_block = 1 << 16;

/// Width of the clipping of the noise measurement of the median residual, in noise widths.
constexpr double clip_widths = 3.0;

/// The share of a layer's own progress (without the visitor's) that each step ends at, as
/// fractions of 0.8: the median, the residual, its noise, the plane to be smoothed, the smoothing.
constexpr double median_end = 0.6;
constexpr double residual_end = 0.62;
constexpr double noise_end = 0.7;
constexpr double kept_end = 0.72;
constexpr double own_end = 0.8;

void throw_if_cancelled(const ExecutionContext& context) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
}

} // namespace

void for_each_median_layer(std::span<const float> plane, PlaneSize size,
                           MedianDecomposition decomposition, std::size_t layers,
                           std::span<const std::uint8_t> usable, const ExecutionContext& context,
                           double visitor_share, const MedianLayerVisitor& visit,
                           MedianDiscs disc_choice, DeviceMedian* device) {
    const std::size_t count = size.count();
    if (layers == 0 || layers > max_median_layers(decomposition) || plane.size() != count ||
        (!usable.empty() && usable.size() != count) || !(visitor_share >= 0.0) ||
        !(visitor_share <= 1.0)) {
        throw std::invalid_argument("for_each_median_layer: invalid arguments");
    }
    const bool hybrid = decomposition == MedianDecomposition::median_wavelet;
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    for (std::size_t i = 0; device != nullptr && i < layers; ++i) {
        device->prepare(median_layer_radius(decomposition, i), disc_choice, context);
    }
    std::vector<double> finer(count);
    std::vector<double> coarser(count);
    parallel_for(count, samples_per_block, context.part(0.0, 0.0),
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t i = begin; i < end; ++i) {
                         // A sample that takes no part must not be finite for the median.
                         finer[i] = taken(i) ? static_cast<double>(plane[i])
                                             : std::numeric_limits<double>::quiet_NaN();
                     }
                 });
    PlaneBuffer layer(count);
    PlaneBuffer kept;
    std::vector<float> denominators;
    std::vector<std::uint8_t> bright;
    if (hybrid) {
        kept.resize(count);
        bright.resize(count);
    }
    // Progress: each layer by the cost of its median, about 8 r + 4 updates, and of the rest.
    std::vector<double> shares(layers);
    double total = 0.0;
    for (std::size_t i = 0; i < layers; ++i) {
        shares[i] = static_cast<double>(median_layer_radius(decomposition, i)) + 8.0;
        total += shares[i];
    }
    // The steps of a layer at fractions of 0.8 of its own share (1 - visitor_share).
    const double own = (1.0 - visitor_share) / own_end;
    double done = 0.0;
    for (std::size_t i = 0; i < layers; ++i) {
        const ExecutionContext part = context.part(done / total, (done + shares[i]) / total);
        done += shares[i];
        const std::size_t radius = median_layer_radius(decomposition, i);
        const ExecutionContext medians = part.part(0.0, own * median_end);
        const bool on_device = device != nullptr && device_takes_median_radius(radius);
        if (!on_device || !device->scale(finer, radius, coarser, medians, disc_choice)) {
            // After a device that gave up, the progress it reported stands.
            if (on_device) {
                context.report_processor();
            }
            median_scale(finer, size, radius, coarser,
                         median_scratch_bytes(size, radius, median_layer_bytes_per_pixel,
                                              context.thread_count()),
                         on_device ? medians.part(1.0, 1.0) : medians, disc_choice);
        }
        if (hybrid) {
            // The median residual, its noise, and the plane without its significant part,
            // smoothed with the B3 spline at scale i.
            parallel_for(count, samples_per_block, part.part(own * median_end, own * residual_end),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t s = begin; s < end; ++s) {
                                 layer[s] = float_result(finer[s] - coarser[s]);
                             }
                         });
            const std::optional<ClippedBackground> residual =
                clipped_background(layer, clip_widths, std::numeric_limits<float>::max(),
                                   part.part(own * residual_end, own * noise_end));
            const double limit = residual ? median_residual_significance * residual->noise : 0.0;
            parallel_for(count, samples_per_block, part.part(own * noise_end, own * kept_end),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t s = begin; s < end; ++s) {
                                 if (!taken(s)) {
                                     kept[s] = 0.0F;
                                     continue;
                                 }
                                 const double m = finer[s] - coarser[s];
                                 // A significant residual stays out of the smoothing; one above
                                 // marks a bright sample.
                                 bright[s] = m > limit ? 1 : 0;
                                 kept[s] =
                                     float_result(std::abs(m) > limit ? finer[s] - m : finer[s]);
                             }
                         });
            smooth_plane(kept, kept, size, starlet_kernel(i), usable, denominators,
                         part.part(own * kept_end, own * own_end));
            parallel_for(count, samples_per_block, part.part(own * own_end, own * own_end),
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t s = begin; s < end; ++s) {
                                 coarser[s] = taken(s) ? static_cast<double>(kept[s])
                                                       : std::numeric_limits<double>::quiet_NaN();
                             }
                         });
        }
        // A loop that ends returns even where its last report asked for cancellation: no layer
        // is handed on, and none taken up, once it has been asked for.
        throw_if_cancelled(context);
        visit(
            MedianLayer{
                .layer = i, .finer = finer, .coarser = coarser, .bright = bright, .scratch = layer},
            part.part(own * own_end, 1.0));
        throw_if_cancelled(context);
        std::swap(finer, coarser);
    }
}

std::size_t median_layer_working_bytes(PlaneSize size, MedianDecomposition decomposition,
                                       std::size_t layers, bool with_unusable,
                                       unsigned threads) noexcept {
    const bool hybrid = decomposition == MedianDecomposition::median_wavelet;
    std::size_t per_pixel = 2 * sizeof(double) + sizeof(float);
    if (hybrid) {
        per_pixel += sizeof(float) + sizeof(std::uint8_t);
        if (with_unusable) {
            per_pixel += sizeof(float);
        }
    }
    std::size_t medians = 0;
    for (std::size_t i = 0; i < layers; ++i) {
        medians =
            std::max(medians, median_scratch_bytes(size, median_layer_radius(decomposition, i),
                                                   median_layer_bytes_per_pixel, threads));
    }
    return per_pixel * size.count() + medians;
}

MedianLayers median_decompose(std::span<const float> plane, PlaneSize size,
                              MedianDecomposition decomposition, std::size_t layers,
                              std::span<const std::uint8_t> usable, const ExecutionContext& context,
                              MedianDiscs disc_choice) {
    MedianLayers result;
    result.size = size;
    result.details.resize(layers);
    if (decomposition == MedianDecomposition::median_wavelet) {
        result.bright.resize(layers);
    }
    for_each_median_layer(
        plane, size, decomposition, layers, usable, context, 0.2,
        [&](const MedianLayer& layer, const ExecutionContext& part) {
            auto& detail = result.details[layer.layer];
            detail.resize(size.count());
            parallel_for(size.count(), samples_per_block, part,
                         [&](std::size_t begin, std::size_t end) {
                             for (std::size_t s = begin; s < end; ++s) {
                                 detail[s] = layer.finer[s] - layer.coarser[s];
                             }
                         });
            if (!layer.bright.empty()) {
                result.bright[layer.layer].assign(layer.bright.begin(), layer.bright.end());
            }
            if (layer.layer + 1 == layers) {
                result.residual.assign(layer.coarser.begin(), layer.coarser.end());
            }
        },
        disc_choice);
    return result;
}

} // namespace starbench::detail
