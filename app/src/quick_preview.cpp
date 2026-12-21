// SPDX-License-Identifier: GPL-3.0-or-later

#include "quick_preview.h"

#include <starbench/display.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

/// Rounding margin of quick_stride: at a whole ratio of the view (1:3, 1:4) 1 / scale may fall
/// short of the whole number by a few units in the last place.
constexpr double stride_margin = 1e-6;

/// Least ratio of the view's stride to a stride that does not divide it (limited_stride).
constexpr std::size_t spans_per_block = 5;

/// Most threads of the loops below, and the least work items of each.
constexpr unsigned most_threads = 16;
constexpr std::size_t least_items_per_thread = 64;

/// Runs work(begin, end) over [0, count) in contiguous blocks on several threads; the result
/// does not depend on their number, since every item is computed on its own.
void for_blocks(std::size_t count, std::size_t cost_per_item,
                const std::function<void(std::size_t, std::size_t)>& work) {
    const std::size_t by_work =
        std::max<std::size_t>(1, count * cost_per_item / (least_items_per_thread * 1024));
    const auto threads = static_cast<std::size_t>(std::min<std::size_t>(
        {std::max(1U, std::thread::hardware_concurrency()), most_threads, by_work, count}));
    if (threads <= 1) {
        work(0, count);
        return;
    }
    std::vector<std::thread> workers;
    workers.reserve(threads - 1);
    const std::size_t block = (count + threads - 1) / threads;
    for (std::size_t t = 1; t < threads; ++t) {
        const std::size_t begin = std::min(count, t * block);
        const std::size_t end = std::min(count, begin + block);
        if (begin < end) {
            workers.emplace_back([&work, begin, end] { work(begin, end); });
        }
    }
    work(0, std::min(count, block));
    for (std::thread& worker : workers) {
        worker.join();
    }
}

// The spans of starbench/display.h, computed as render_display computes them.

std::int64_t clipped_floor(double value, std::size_t limit) {
    const double floored = std::floor(value);
    const auto high = static_cast<double>(limit) + 1.0;
    if (!(floored > -1.0)) {
        return -1;
    }
    if (floored > high) {
        return static_cast<std::int64_t>(limit) + 1;
    }
    return static_cast<std::int64_t>(floored);
}

PixelSpan clip(std::int64_t begin, std::int64_t end, std::size_t limit) {
    const auto size = static_cast<std::int64_t>(limit);
    begin = std::clamp<std::int64_t>(begin, 0, size);
    end = std::clamp<std::int64_t>(end, 0, size);
    if (begin >= end) {
        return {};
    }
    return {static_cast<std::size_t>(begin), static_cast<std::size_t>(end)};
}

/// The first pixels of the blocks of stride pixels along one axis that hold a pixel of
/// [first, end): the multiples of stride from the one at or before first.
std::vector<std::size_t> block_axis(std::size_t first, std::size_t end, std::size_t stride) {
    std::vector<std::size_t> values;
    for (std::size_t value = first / stride * stride; value < end; value += stride) {
        values.push_back(value);
    }
    return values;
}

/// The part [low, high) of an axis of limit pixels that count output pixels from origin show at
/// scale, widened by an eighth of it on each side; empty if they show nothing.
std::pair<std::size_t, std::size_t> shown_range(double origin, std::size_t count, double scale,
                                                std::size_t limit) {
    const double extent = static_cast<double>(limit);
    const double low = std::clamp(origin, 0.0, extent);
    const double high = std::clamp(origin + static_cast<double>(count) / scale, 0.0, extent);
    if (!(high > low)) {
        return {0, 0};
    }
    const double margin = (high - low) / 8.0;
    return {static_cast<std::size_t>(std::floor(std::max(0.0, low - margin))),
            static_cast<std::size_t>(std::ceil(std::min(extent, high + margin)))};
}

/// Whether every span that shows the image lies within [low, high).
bool spans_within(const std::vector<PixelSpan>& spans, std::size_t low, std::size_t high) {
    return std::all_of(spans.begin(), spans.end(), [&](const PixelSpan& span) {
        return span.empty() || (span.begin >= low && span.end <= high);
    });
}

/// The grid indices of each span; empty for a span outside the image or beyond the grid.
struct GridRange {
    std::size_t begin = 0;
    std::size_t end = 0;
    /// The span shows the image.
    bool on_image = false;

    [[nodiscard]] bool covered() const noexcept { return begin < end; }
};

std::vector<GridRange> grid_ranges(const std::vector<PixelSpan>& spans,
                                   const std::vector<std::size_t>& values, std::size_t low,
                                   std::size_t high) {
    std::vector<GridRange> ranges(spans.size());
    for (std::size_t i = 0; i < spans.size(); ++i) {
        const PixelSpan& span = spans[i];
        if (span.empty()) {
            continue;
        }
        ranges[i].on_image = true;
        if (span.begin < low || span.end > high) {
            continue;
        }
        const auto begin = std::lower_bound(values.begin(), values.end(), span.begin);
        const auto end = std::lower_bound(begin, values.end(), span.end);
        ranges[i].begin = static_cast<std::size_t>(begin - values.begin());
        ranges[i].end = static_cast<std::size_t>(end - values.begin());
        if (ranges[i].begin == ranges[i].end && !values.empty()) {
            // A grid sparser than the view's spans: the grid's sample before the span, as an
            // enlarged reduced image shows it.
            ranges[i].begin = ranges[i].begin == 0 ? 0 : ranges[i].begin - 1;
            ranges[i].end = ranges[i].begin + 1;
        }
    }
    return ranges;
}

/// The value of a sample without a transfer, as render_display takes it: clipped to 0..1, NaN
/// kept.
float clipped(float sample) {
    if (sample <= 0.0F) {
        return 0.0F;
    }
    if (sample >= 1.0F) {
        return 1.0F;
    }
    return sample;
}

std::uint32_t to_8_bits(double value) { return static_cast<std::uint32_t>(value * 255.0 + 0.5); }

} // namespace

std::vector<PixelSpan> quick_spans(const std::vector<PixelSpan>& spans,
                                   const std::vector<std::size_t>& values, std::size_t low,
                                   std::size_t high) {
    std::vector<PixelSpan> result;
    result.reserve(spans.size());
    for (const auto& range : grid_ranges(spans, values, low, high)) {
        result.push_back({range.begin, range.end});
    }
    return result;
}

std::vector<PixelSpan> view_spans(std::size_t count, double origin, double scale,
                                  std::size_t limit) {
    std::vector<PixelSpan> result(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto position = static_cast<double>(i);
        if (scale >= 1.0) {
            const std::int64_t pixel = clipped_floor(origin + (position + 0.5) / scale, limit);
            result[i] = clip(pixel, pixel + 1, limit);
        } else {
            result[i] = clip(clipped_floor(origin + position / scale, limit),
                             clipped_floor(origin + (position + 1.0) / scale, limit), limit);
        }
    }
    return result;
}

std::size_t reduced_stride(PreviewResolution resolution, double scale) {
    return std::max(resolution_stride(resolution), quick_stride(scale));
}

std::size_t limited_stride(std::size_t stride, double largest) {
    if (!(largest < static_cast<double>(stride))) {
        return stride;
    }
    if (!(largest >= 2.0)) {
        return largest >= 1.0 ? 1 : 0;
    }
    const auto allowed = static_cast<std::size_t>(std::floor(largest));
    // With a divisor of the view's stride and a view whose origin lies on the blocks' grid (the
    // multiples of the stride), each span of the view holds whole blocks, and their mean is that
    // of the span. Other blocks reach across the spans' edges and blur what the view shows: at
    // blocks of 2 in spans of 3 a fine sharpening showed 0.83 to 0.88 of its effect, and in
    // spans of 5 or more pixels a block at most a fifth of the span still showed 0.95 or more.
    // At an origin off the grid each span shows the blocks that start in it (convert_quick),
    // shifted by up to a block less one pixel: in spans of 4 and blocks of 2 the fine sharpening
    // showed 0.53 to 0.94 of its effect, so the quick picture of a fine effect is then only an
    // approximation, and the exact pass replaces it.
    for (std::size_t divisor = allowed; divisor >= 2; --divisor) {
        if (stride % divisor == 0) {
            return divisor;
        }
    }
    return std::min(allowed, stride / spans_per_block);
}

std::size_t quick_stride(double scale) {
    if (!(scale > 0.0) || scale >= 0.5) {
        return 1;
    }
    return std::max<std::size_t>(2,
                                 static_cast<std::size_t>(std::floor(1.0 / scale + stride_margin)));
}

QuickGrid quick_grid(const ViewArea& area, std::size_t width, std::size_t height,
                     std::size_t stride) {
    if (area.width == 0 || area.height == 0 || width == 0 || height == 0 || !(area.scale > 0.0)) {
        return {};
    }
    const auto [left, right] = shown_range(area.left, area.width, area.scale, width);
    const auto [top, bottom] = shown_range(area.top, area.height, area.scale, height);
    if (left >= right || top >= bottom) {
        return {};
    }
    QuickGrid grid;
    grid.stride = stride == 0 ? quick_stride(area.scale) : stride;
    grid.columns = block_axis(left, right, grid.stride);
    grid.rows = block_axis(top, bottom, grid.stride);
    // The rectangle the blocks cover, cut at the image's edges.
    grid.left = grid.columns.front();
    grid.right = std::min(width, grid.columns.back() + grid.stride);
    grid.top = grid.rows.front();
    grid.bottom = std::min(height, grid.rows.back() + grid.stride);
    return grid;
}

QuickGrid block_grid(std::size_t width, std::size_t height, std::size_t stride) {
    QuickGrid grid;
    if (width == 0 || height == 0 || stride == 0) {
        return grid;
    }
    grid.stride = stride;
    grid.right = width;
    grid.bottom = height;
    grid.columns = block_axis(0, width, stride);
    grid.rows = block_axis(0, height, stride);
    return grid;
}

bool grid_serves(const QuickGrid& grid, const ViewArea& area, std::size_t width, std::size_t height,
                 std::size_t stride) {
    if (stride == 0) {
        stride = quick_stride(area.scale);
    }
    if (grid.empty() || grid.stride != stride || !(area.scale > 0.0)) {
        return false;
    }
    return spans_within(view_spans(area.width, area.left, area.scale, width), grid.left,
                        grid.right) &&
           spans_within(view_spans(area.height, area.top, area.scale, height), grid.top,
                        grid.bottom);
}

Image pick_pixels(const Image& image, std::span<const std::size_t> columns,
                  std::span<const std::size_t> rows, const ExecutionContext& context) {
    if (context.cancel_requested())
        throw ProcessCancelled();
    Image picked = Image::uninitialized(columns.size(), rows.size(), image.channels());
    picked.metadata() = image.metadata();
    const std::size_t width = image.width();
    for_blocks(rows.size(), columns.size() * image.channels(),
               [&](std::size_t begin, std::size_t end) {
                   for (std::size_t c = 0; c < image.channels(); ++c) {
                       const float* const in = image.plane(c).data();
                       float* const out = picked.plane(c).data();
                       for (std::size_t v = begin; v < end; ++v) {
                           if (context.cancel_requested())
                               return;
                           const float* const row = in + rows[v] * width;
                           float* const target = out + v * columns.size();
                           for (std::size_t u = 0; u < columns.size(); ++u) {
                               target[u] = row[columns[u]];
                           }
                       }
                   }
               });
    if (context.cancel_requested())
        throw ProcessCancelled();
    return picked;
}

namespace {

/// For a pointwise adjustment, split each block into two sets of pixels using the current
/// render as a guide. The same pixels must go together in every layer, channel and mask.
/// Only the proportions are needed again when the slider moves.
std::vector<unsigned char> split_blocks(const Image& guide, const QuickGrid& grid,
                                        const ExecutionContext& context) {
    if (context.cancel_requested())
        throw ProcessCancelled();
    const std::size_t width = grid.right - grid.left;
    std::vector<unsigned char> bright(width * (grid.bottom - grid.top));
    const auto red = guide.plane(0);
    const auto green = guide.channels() >= 3 ? guide.plane(1) : red;
    const auto blue = guide.channels() >= 3 ? guide.plane(2) : red;
    for_blocks(grid.rows.size(), grid.columns.size() * grid.stride * grid.stride,
               [&](std::size_t begin, std::size_t end) {
                   std::vector<float> levels;
                   for (std::size_t v = begin; v < end; ++v) {
                       if (context.cancel_requested())
                           return;
                       const auto top = grid.rows[v];
                       const auto bottom = std::min(grid.bottom, top + grid.stride);
                       for (std::size_t u = 0; u < grid.columns.size(); ++u) {
                           const auto left = grid.columns[u];
                           const auto right = std::min(grid.right, left + grid.stride);
                           levels.clear();
                           double sum = 0.0;
                           std::size_t valid = 0;
                           for (auto y = top; y < bottom; ++y) {
                               if (grid.stride >= 64 && context.cancel_requested())
                                   return;
                               for (auto x = left; x < right; ++x) {
                                   const auto i = y * guide.width() + x;
                                   // A star may stand out in just one channel.
                                   if (std::isnan(red[i]) && std::isnan(green[i]) &&
                                       std::isnan(blue[i])) {
                                       levels.push_back(std::numeric_limits<float>::quiet_NaN());
                                       continue;
                                   }
                                   ++valid;
                                   const float level =
                                       std::min(1.0F, std::max({0.0F, red[i], green[i], blue[i]}));
                                   levels.push_back(level);
                                   sum += level;
                               }
                           }
                           const double mean = valid ? sum / static_cast<double>(valid) : 0.0;
                           std::size_t i = 0;
                           for (auto y = top; y < bottom; ++y) {
                               if (grid.stride >= 64 && context.cancel_requested())
                                   return;
                               for (auto x = left; x < right; ++x) {
                                   const float level = levels[i++];
                                   bright[(y - grid.top) * width + x - grid.left] =
                                       std::isnan(level) ? 2 : (level > mean ? 1 : 0);
                               }
                           }
                       }
                   }
               });
    if (context.cancel_requested())
        throw ProcessCancelled();
    return bright;
}

Image means_of(const Image& image, std::span<const std::size_t> columns,
               std::span<const std::size_t> rows, std::size_t stride,
               const ExecutionContext& context, std::span<const unsigned char> bright = {},
               std::span<float> fractions = {}) {
    if (context.cancel_requested())
        throw ProcessCancelled();
    const std::size_t groups = bright.empty() ? 1 : 2;
    const std::size_t across = columns.size() * groups;
    const std::size_t pitch =
        bright.empty() ? 0 : std::min(image.width(), columns.back() + stride) - columns.front();
    Image means = Image::uninitialized(across, rows.size(), image.channels());
    means.metadata() = image.metadata();
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    for_blocks(rows.size(), columns.size() * image.channels() * stride * stride,
               [&](std::size_t begin, std::size_t end) {
                   std::vector<double> sums(across);
                   std::vector<std::size_t> counts(across);
                   for (std::size_t c = 0; c < image.channels(); ++c) {
                       const float* const in = image.plane(c).data();
                       float* const out = means.plane(c).data();
                       for (std::size_t v = begin; v < end; ++v) {
                           if (context.cancel_requested())
                               return;
                           std::fill(sums.begin(), sums.end(), 0.0);
                           std::fill(counts.begin(), counts.end(), std::size_t{0});
                           const std::size_t bottom = std::min(height, rows[v] + stride);
                           for (std::size_t y = rows[v]; y < bottom; ++y) {
                               if (context.cancel_requested())
                                   return;
                               const float* const row = in + y * width;
                               const auto labels =
                                   bright.subspan((y - rows.front()) * pitch, pitch);
                               for (std::size_t u = 0; u < columns.size(); ++u) {
                                   const std::size_t right = std::min(width, columns[u] + stride);
                                   for (std::size_t x = columns[u]; x < right; ++x) {
                                       if (!std::isnan(row[x])) {
                                           const std::size_t group =
                                               labels.empty() ? 0U : labels[x - columns.front()];
                                           if (group == 2) {
                                               continue;
                                           }
                                           const auto i = u * groups + group;
                                           sums[i] += static_cast<double>(row[x]);
                                           ++counts[i];
                                       }
                                   }
                               }
                           }
                           if (!fractions.empty()) {
                               for (std::size_t u = 0; u < columns.size(); ++u) {
                                   const auto high = counts[2 * u + 1];
                                   const auto total = counts[2 * u] + high;
                                   fractions[(c * rows.size() + v) * columns.size() + u] =
                                       total == 0 ? 0.0F
                                                  : static_cast<float>(static_cast<double>(high) /
                                                                       static_cast<double>(total));
                               }
                           }
                           float* const target = out + v * across;
                           for (std::size_t u = 0; u < across; ++u) {
                               // Repeat the other mean in an empty half of a uniform block.
                               const auto i = groups == 2 && counts[u] == 0 ? u ^ 1U : u;
                               target[u] = counts[i] == 0
                                               ? std::numeric_limits<float>::quiet_NaN()
                                               : static_cast<float>(sums[i] /
                                                                    static_cast<double>(counts[i]));
                           }
                       }
                   }
               });
    if (context.cancel_requested())
        throw ProcessCancelled();
    return means;
}

} // namespace

Image block_means(const Image& image, std::span<const std::size_t> columns,
                  std::span<const std::size_t> rows, std::size_t stride,
                  const ExecutionContext& context) {
    return means_of(image, columns, rows, stride, context);
}

Document split_adjustment_blocks(const Document& document, const QuickGrid& grid,
                                 const HistoryStorage& storage, const Image& guide,
                                 std::vector<float>& fractions, const ExecutionContext& context) {
    const auto bright = split_blocks(guide, grid, context);
    fractions.resize(document.channels() * grid.rows.size() * grid.columns.size());
    // A single pixel layer supplies the samples, even if the guide fills holes. For a
    // stack the composite guide describes which samples survive the mixing of layers.
    const auto layers = document.pixel_layers();
    const auto* source =
        layers.size() == 1 ? document.layer(layers.front()).pixels().get() : nullptr;
    if (!source) {
        static_cast<void>(
            means_of(guide, grid.columns, grid.rows, grid.stride, context, bright, fractions));
    }
    return document.reduced_copy(
        grid.columns.size() * 2, grid.rows.size(),
        [&](const Image& image) {
            return means_of(image, grid.columns, grid.rows, grid.stride, context, bright,
                            &image == source ? std::span<float>(fractions) : std::span<float>{});
        },
        storage);
}

Image combine_adjustment_blocks(const Image& rendered, std::span<const float> fractions,
                                const ExecutionContext& context) {
    if (context.cancel_requested())
        throw ProcessCancelled();
    Image result =
        Image::uninitialized(rendered.width() / 2, rendered.height(), rendered.channels());
    result.metadata() = rendered.metadata();
    for_blocks(result.plane_size(), result.channels(), [&](std::size_t begin, std::size_t end) {
        for (std::size_t c = 0; c < result.channels(); ++c) {
            const auto in = rendered.plane(c);
            const auto out = result.plane(c);
            for (std::size_t i = begin; i < end; ++i) {
                if ((i & 4095U) == 0 && context.cancel_requested())
                    return;
                const float low = in[2 * i];
                const float high = in[2 * i + 1];
                const float fraction = fractions[c * result.plane_size() + i];
                if (fraction == 0.0F || std::isnan(high)) {
                    out[i] = low;
                } else if (std::isnan(low)) {
                    out[i] = high;
                } else {
                    out[i] = std::lerp(low, high, fraction);
                }
            }
        }
    });
    if (context.cancel_requested())
        throw ProcessCancelled();
    return result;
}

bool QuickSource::same(const Document& other) const {
    if (!document) {
        return false;
    }
    const Document& own = *document;
    if (own.layer_count() != other.layer_count() || &own.metadata() != &other.metadata() ||
        own.active_layer() != other.active_layer() ||
        own.mask_selected() != other.mask_selected()) {
        return false;
    }
    for (std::size_t i = 0; i < own.layer_count(); ++i) {
        if (&own.layer_at(i) != &other.layer_at(i)) {
            return false;
        }
    }
    const auto& mine = own.selection();
    const auto& theirs = other.selection();
    if (mine.has_value() != theirs.has_value()) {
        return false;
    }
    return !mine || (mine->image() == theirs->image() && mine->inverted() == theirs->inverted() &&
                     mine->enabled() == theirs->enabled());
}

std::shared_ptr<const Document> quick_document(const QuickSource& source, const QuickGrid& grid,
                                               const HistoryStorage& storage,
                                               const ExecutionContext& context) {
    const std::span<const std::size_t> columns = grid.columns;
    const std::span<const std::size_t> rows = grid.rows;
    const std::size_t stride = grid.stride;
    // At stride 1 a block is its pixel: picked, which is the same and quicker.
    const bool means = stride >= 2;
    Document reduced = source.document->reduced_copy(
        columns.size(), rows.size(),
        [&](const Image& image) {
            return means ? block_means(image, columns, rows, stride, context)
                         : pick_pixels(image, columns, rows, context);
        },
        storage);
    if (means) {
        // The adjustment layers that scale act on the blocks with their lengths scaled alike.
        for (std::size_t i = 0; i < reduced.layer_count(); ++i) {
            const Layer& layer = reduced.layer_at(i);
            if (layer.kind() == LayerKind::adjustment && layer.parameters() &&
                reduced_preview_with(*layer.parameters()) == ReducedPreview::scaled) {
                reduced.set_adjustment_parameters(
                    layer.id(),
                    reduced_parameters(*layer.parameters(), static_cast<double>(stride)));
            }
        }
    }
    return std::make_shared<const Document>(std::move(reduced));
}

std::shared_ptr<const Document> quick_document(const QuickSource& source,
                                               std::span<const std::size_t> columns,
                                               std::span<const std::size_t> rows,
                                               const HistoryStorage& storage) {
    return std::make_shared<const Document>(source.document->reduced_copy(
        columns.size(), rows.size(),
        [&](const Image& image) { return pick_pixels(image, columns, rows); }, storage));
}

std::shared_ptr<const Image> quick_result(Document& document, const Process& process,
                                          const ParameterSet& parameters,
                                          const QuickRequest& request,
                                          const ExecutionContext& context) {
    if (request.adjustment) {
        document.set_adjustment_parameters(*request.adjustment, parameters);
    } else if (request.all_layers) {
        document.apply_to_all_layers(process, parameters, context);
    } else {
        document.apply(process, parameters, context);
    }
    if (request.measured == nullptr) {
        return document.render(context);
    }
    ExecutionContext rendering = context;
    rendering.measured = *request.measured;
    return document.render(rendering);
}

std::size_t quick_document_memory(const Document& document) {
    std::vector<const Image*> counted;
    std::size_t bytes = 0;
    const auto count = [&](const std::shared_ptr<const Image>& image) {
        if (image && std::find(counted.begin(), counted.end(), image.get()) == counted.end()) {
            counted.push_back(image.get());
            bytes += image->sample_count() * sizeof(float);
        }
    };
    for (std::size_t i = 0; i < document.layer_count(); ++i) {
        count(document.layer_at(i).pixels());
        count(document.layer_at(i).mask());
    }
    if (const auto& selection = document.selection()) {
        count(selection->image());
    }
    return bytes;
}

std::size_t convert_quick(const QuickPreview& quick, const ViewArea& area,
                          std::span<std::uint32_t> pixels, std::size_t stride,
                          std::span<const DisplayTransfer> transfers) {
    if (!quick.result || quick.grid.empty() || area.width == 0 || area.height == 0 ||
        stride < area.width || pixels.size() < (area.height - 1) * stride + area.width ||
        (!transfers.empty() && transfers.size() != display_channel_count(*quick.result))) {
        return area.width * area.height;
    }
    const QuickGrid& grid = quick.grid;
    const Image& result = *quick.result;
    const std::vector<GridRange> columns =
        grid_ranges(view_spans(area.width, area.left, area.scale, quick.width), grid.columns,
                    grid.left, grid.right);
    const std::vector<GridRange> rows =
        grid_ranges(view_spans(area.height, area.top, area.scale, quick.height), grid.rows,
                    grid.top, grid.bottom);
    const std::size_t shown = display_channel_count(result);
    // With transfers, the grid's samples are transferred first, as render_display transfers
    // each sample before it averages; the values lie in 0..1, which clipping leaves alone.
    std::vector<std::vector<float>> transferred(transfers.size());
    std::vector<const float*> planes;
    for (std::size_t c = 0; c < shown; ++c) {
        if (transfers.empty()) {
            planes.push_back(result.plane(c).data());
        } else {
            transferred[c].resize(result.plane(c).size());
            display_values(transfers[c], result.plane(c), transferred[c]);
            planes.push_back(transferred[c].data());
        }
    }
    const std::size_t grid_width = result.width();
    const bool averaging = area.scale < 1.0;
    std::atomic<std::size_t> missed{0};
    for_blocks(area.height, area.width * shown, [&](std::size_t first, std::size_t last) {
        std::size_t missed_here = 0;
        for (std::size_t j = first; j < last; ++j) {
            const GridRange& row = rows[j];
            if (!row.on_image) {
                continue;
            }
            std::uint32_t* const out = pixels.data() + j * stride;
            for (std::size_t i = 0; i < area.width; ++i) {
                const GridRange& column = columns[i];
                if (!column.on_image) {
                    continue;
                }
                if (!row.covered() || !column.covered()) {
                    ++missed_here;
                    continue;
                }
                std::uint32_t pixel = 0xFF000000U;
                bool no_value = false;
                for (std::size_t c = 0; c < shown && !no_value; ++c) {
                    double value = 0.0;
                    if (!averaging) {
                        const float sample = planes[c][row.begin * grid_width + column.begin];
                        if (std::isnan(sample)) {
                            no_value = true;
                            break;
                        }
                        value = static_cast<double>(clipped(sample));
                    } else {
                        // As render_display: the samples of each row summed first, then added.
                        double sum = 0.0;
                        std::size_t count = 0;
                        for (std::size_t v = row.begin; v < row.end; ++v) {
                            const float* const samples = planes[c] + v * grid_width;
                            double row_sum = 0.0;
                            std::size_t row_count = 0;
                            for (std::size_t u = column.begin; u < column.end; ++u) {
                                const float sample = clipped(samples[u]);
                                if (!std::isnan(sample)) {
                                    row_sum += static_cast<double>(sample);
                                    ++row_count;
                                }
                            }
                            sum += row_sum;
                            count += row_count;
                        }
                        no_value = count == 0;
                        value = no_value ? 0.0 : sum / static_cast<double>(count);
                    }
                    const std::uint32_t level = to_8_bits(value);
                    pixel |= shown == 1 ? level * 0x010101U : level << (16U - 8U * c);
                }
                out[i] = no_value ? display_no_value_colour : pixel;
            }
        }
        missed += missed_here;
    });
    return missed.load();
}

bool full_preview_waits(double seconds, double budget, bool asked) noexcept {
    return seconds > (asked ? budget / 4.0 : budget);
}

} // namespace starbench::app
