// SPDX-License-Identifier: GPL-3.0-or-later

// Tile plans and the copying of tiles.
//
// Each axis of the image is split into parts whose sizes differ by at most one, the larger parts
// first: with extent e and n parts, q = e / n and r = e % n, parts 0 to r - 1 have q + 1 pixels and
// the others q, and part i begins at i q + min(i, r). A part grown by the margin m on both sides
// and clipped to [0, e) is its padded range. A tile's padded rectangle is the product of the
// padded ranges of its column and its row, so everything the planner needs can be computed per
// axis: the largest padded length and the sum of the padded lengths of a split.
//
// A margin larger than the extent of an axis is clipped away completely on that axis, so it
// changes nothing to use min(m, e) as the margin there. That also keeps every sum below within
// range.

#include "tiling/tile_plan.h"

#include "process/parallel.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>

namespace starbench::detail {

namespace {

constexpr std::uint64_t uint64_max = std::numeric_limits<std::uint64_t>::max();

std::uint64_t saturating_add(std::uint64_t a, std::uint64_t b) noexcept {
    return a > uint64_max - b ? uint64_max : a + b;
}

std::uint64_t saturating_multiply(std::uint64_t a, std::uint64_t b) noexcept {
    return a != 0 && b > uint64_max / a ? uint64_max : a * b;
}

std::size_t ceil_divide(std::size_t a, std::size_t b) noexcept {
    return a / b + (a % b != 0 ? 1 : 0);
}

// --- One axis --------------------------------------------------------------------------------

/// An axis of extent pixels split into parts (1 <= parts <= extent), with the margin of the
/// request already reduced to at most extent.
struct AxisSplit {
    std::size_t extent;
    std::size_t parts;
    std::size_t margin;

    /// First pixel of part index (0 <= index <= parts); index * (extent / parts) <= extent, so
    /// nothing overflows.
    [[nodiscard]] std::size_t begin(std::size_t index) const noexcept {
        return index * (extent / parts) + std::min(index, extent % parts);
    }

    [[nodiscard]] std::size_t padded_begin(std::size_t index) const noexcept {
        const std::size_t start = begin(index);
        return start > margin ? start - margin : 0;
    }

    [[nodiscard]] std::size_t padded_end(std::size_t index) const noexcept {
        const std::size_t end = begin(index + 1);
        return extent - end > margin ? end + margin : extent;
    }

    [[nodiscard]] std::size_t padded_length(std::size_t index) const noexcept {
        return padded_end(index) - padded_begin(index);
    }

    /// The smallest index in [0, parts] whose part begins at or after pixel position
    /// (position <= extent; part parts "begins" at extent).
    [[nodiscard]] std::size_t first_beginning_at(std::size_t position) const noexcept {
        if (position == 0) {
            return 0;
        }
        const std::size_t small = extent / parts; // at least 1, as parts <= extent
        const std::size_t larger = extent % parts;
        // Parts 0 to larger - 1 have small + 1 pixels, so part i <= larger begins at
        // i (small + 1); larger (small + 1) <= extent.
        if (larger * (small + 1) >= position) {
            return ceil_divide(position, small + 1);
        }
        // Beyond that, part i begins at i small + larger.
        return ceil_divide(position - larger, small);
    }

    /// The largest padded length of all parts.
    ///
    /// Let k be the first part that begins at or after the margin. Parts before k are clipped at
    /// the start: their padded range is [0, min(end + margin, extent)), which grows with the
    /// index, so part k - 1 has the longest. From part k on nothing is clipped at the start; the
    /// padded length is the part size plus twice the margin, less what is clipped at the end.
    /// Sizes do not grow along the axis and the clipping at the end only grows, so part k has the
    /// longest of those.
    [[nodiscard]] std::size_t largest_padded_length() const noexcept {
        const std::size_t first_unclipped = first_beginning_at(margin);
        std::size_t largest = 0;
        if (first_unclipped > 0) {
            largest = padded_length(first_unclipped - 1);
        }
        if (first_unclipped < parts) {
            largest = std::max(largest, padded_length(first_unclipped));
        }
        return largest;
    }

    /// The sum of the padded lengths of all parts.
    ///
    /// Every boundary b between two parts adds min(margin, b) to the part after it and
    /// min(margin, extent - b) to the part before it; so the sum is extent plus, per boundary,
    /// 2 margin, less the clipping of boundaries closer than the margin to an end of the axis.
    /// Only those boundaries are visited, so the time depends on margin / part size, not on the
    /// number of parts.
    [[nodiscard]] std::uint64_t padded_length_sum() const noexcept {
        std::uint64_t sum = extent;
        if (margin == 0 || parts == 1) {
            return sum;
        }
        // Boundaries are the beginnings of parts 1 to parts - 1. Those before near_start begin
        // closer than the margin to the start, those from near_end on closer than the margin to
        // the end (margin >= 1, so near_start >= 1).
        const std::size_t near_start = first_beginning_at(margin);
        const std::size_t near_end = first_beginning_at(extent - margin + 1);
        // Each term added in the loops is at most extent, so it does not overflow.
        for (std::size_t k = 1; k < near_start; ++k) {
            const std::size_t boundary = begin(k);
            sum = saturating_add(sum, boundary + std::min(margin, extent - boundary));
        }
        const std::size_t clipped_at_end = std::max(near_start, near_end);
        for (std::size_t k = clipped_at_end; k < parts; ++k) {
            sum = saturating_add(sum, margin + (extent - begin(k)));
        }
        const std::uint64_t unclipped = clipped_at_end - near_start;
        return saturating_add(
            sum, saturating_multiply(unclipped, saturating_multiply(2, std::uint64_t{margin})));
    }
};

/// The smallest possible largest padded length on an axis, reached with one-pixel parts:
/// min(2 margin + 1, extent), computed without overflow.
std::size_t smallest_padded_length(std::size_t extent, std::size_t margin) noexcept {
    return margin >= extent / 2 ? extent : 2 * margin + 1;
}

/// A part count of an axis with the largest padded length it gives.
struct Split {
    std::size_t parts;
    std::size_t largest;
};

/// The part counts of an axis whose largest padded length is smaller than that of every smaller
/// count, in increasing order. The list ends at the first count whose largest padded length is
/// at most enough, or at the smallest possible largest padded length; no count after that can
/// help.
std::vector<Split> shrinking_splits(std::size_t extent, std::size_t margin, std::size_t enough) {
    const std::size_t smallest = smallest_padded_length(extent, margin);
    std::vector<Split> splits;
    std::size_t record = std::numeric_limits<std::size_t>::max();
    for (std::size_t parts = 1; parts <= extent; ++parts) {
        const std::size_t largest = AxisSplit{extent, parts, margin}.largest_padded_length();
        if (largest < record) {
            record = largest;
            splits.push_back({parts, largest});
            if (largest <= enough || largest <= smallest) {
                break;
            }
        }
    }
    return splits;
}

/// The smallest part count among splits whose largest padded length is at most limit, or 0 if
/// there is none. The largest padded lengths fall along the list.
std::size_t fewest_parts(const std::vector<Split>& splits, std::size_t limit) {
    const auto found = std::partition_point(
        splits.begin(), splits.end(), [&](const Split& split) { return split.largest > limit; });
    return found == splits.end() ? 0 : found->parts;
}

// --- Plans -----------------------------------------------------------------------------------

struct Grid {
    std::size_t columns = 0;
    std::size_t rows = 0;
    std::uint64_t copied = 0;
    std::uint64_t tiles = 0;
};

/// Whether value is at most an eighth (rounded down) more than reference.
bool at_most_an_eighth_more(std::uint64_t value, std::uint64_t reference) noexcept {
    return value <= reference || value - reference <= reference / 8;
}

std::string rect_text(const TileRect& rect) {
    return "(x " + std::to_string(rect.x) + ", y " + std::to_string(rect.y) + ", " +
           std::to_string(rect.width) + "x" + std::to_string(rect.height) + ")";
}

// --- Copying ---------------------------------------------------------------------------------

/// Most threads a copy uses. Copying is limited by memory bandwidth, which a few threads use
/// almost fully. Measured on a 32-core workstation with tiles of 300 MB: one thread copied 9 to
/// 13 GB/s, four threads 19 to 22 GB/s, and eight to sixty-four threads at most about a tenth
/// more than four, while taking cores from other work and costing more to start.
constexpr unsigned copy_thread_limit = 4;

/// Floats per block of the parallel copy loop (4 MiB): large enough that handing out blocks costs
/// nothing noticeable, small enough that four threads share a large tile evenly. A copy of at
/// most one block runs on the calling thread alone, without starting threads.
constexpr std::size_t copy_block_floats = std::size_t{1} << 20U;

/// Planar samples in memory: the first sample, the distance from one plane to the next and from
/// one row to the next.
template <typename Sample> struct PlanarLayout {
    Sample* first;
    std::size_t plane_stride;
    std::size_t row_stride;
};

/// Copies channels planes of height rows of width samples each.
void copy_planes(PlanarLayout<const float> source, PlanarLayout<float> destination,
                 std::size_t width, std::size_t height, std::size_t channels,
                 const ExecutionContext& context) {
    // When both sides store rows without gaps, the rows of one plane form one contiguous block.
    const bool contiguous = source.row_stride == width && destination.row_stride == width;
    const std::size_t rows_per_block = std::max<std::size_t>(copy_block_floats / width, 1);

    ExecutionContext copy_context;
    copy_context.thread_limit = std::min(context.thread_count(), copy_thread_limit);
    parallel_for(channels * height, rows_per_block, copy_context,
                 [&](std::size_t begin, std::size_t end) {
                     // Rows of all planes are numbered one after the other; a block may span the
                     // end of one plane and the start of the next.
                     while (begin < end) {
                         const std::size_t channel = begin / height;
                         const std::size_t row = begin % height;
                         const std::size_t count = std::min(end - begin, height - row);
                         const float* from =
                             source.first + channel * source.plane_stride + row * source.row_stride;
                         float* to = destination.first + channel * destination.plane_stride +
                                     row * destination.row_stride;
                         if (contiguous) {
                             std::memcpy(to, from, count * width * sizeof(float));
                         } else {
                             for (std::size_t i = 0; i < count; ++i) {
                                 std::memcpy(to + i * destination.row_stride,
                                             from + i * source.row_stride, width * sizeof(float));
                             }
                         }
                         begin += count;
                     }
                 });
}

bool inside(const TileRect& rect, std::size_t width, std::size_t height) noexcept {
    return rect.width > 0 && rect.height > 0 && rect.x < width && rect.width <= width - rect.x &&
           rect.y < height && rect.height <= height - rect.y;
}

void check_inside_image(const char* function, const char* name, const TileRect& rect,
                        const Image& image) {
    if (rect.width == 0 || rect.height == 0) {
        throw std::invalid_argument(std::string(function) + ": " + name + " " + rect_text(rect) +
                                    " is empty");
    }
    if (!inside(rect, image.width(), image.height())) {
        throw std::invalid_argument(std::string(function) + ": " + name + " " + rect_text(rect) +
                                    " is not inside the " + std::to_string(image.width()) + "x" +
                                    std::to_string(image.height()) + " image");
    }
}

void check_buffer(const char* function, const TileRect& rect, std::size_t buffer_size,
                  const float* buffer, const Image& image) {
    // rect is inside the image, so this cannot overflow.
    const std::size_t expected = image.channels() * rect.width * rect.height;
    if (buffer_size != expected) {
        throw std::invalid_argument(std::string(function) + ": the buffer holds " +
                                    std::to_string(buffer_size) + " floats, but the rectangle " +
                                    rect_text(rect) + " of " + std::to_string(image.channels()) +
                                    " channel(s) needs " + std::to_string(expected));
    }
    // std::less gives a total order also on pointers into different arrays.
    const auto samples = image.samples();
    const std::less<const float*> before;
    if (before(buffer, samples.data() + samples.size()) &&
        before(samples.data(), buffer + buffer_size)) {
        throw std::invalid_argument(std::string(function) +
                                    ": the buffer overlaps the samples of the image");
    }
}

} // namespace

// --- TilePlan --------------------------------------------------------------------------------

Tile TilePlan::tile(std::size_t index) const {
    if (index >= size()) {
        throw std::out_of_range("tile " + std::to_string(index) + " of a plan with " +
                                std::to_string(size()) + " tiles");
    }
    const AxisSplit horizontal{request_.width, columns_, std::min(request_.margin, request_.width)};
    const AxisSplit vertical{request_.height, rows_, std::min(request_.margin, request_.height)};
    const std::size_t column = index % columns_;
    const std::size_t row = index / columns_;
    Tile tile;
    tile.core.x = horizontal.begin(column);
    tile.core.y = vertical.begin(row);
    tile.core.width = horizontal.begin(column + 1) - tile.core.x;
    tile.core.height = vertical.begin(row + 1) - tile.core.y;
    tile.padded.x = horizontal.padded_begin(column);
    tile.padded.y = vertical.padded_begin(row);
    tile.padded.width = horizontal.padded_length(column);
    tile.padded.height = vertical.padded_length(row);
    return tile;
}

std::vector<Tile> TilePlan::tiles() const {
    std::vector<Tile> all;
    all.reserve(size());
    for (std::size_t index = 0; index < size(); ++index) {
        all.push_back(tile(index));
    }
    return all;
}

std::size_t TilePlan::largest_padded_pixels() const noexcept {
    const AxisSplit horizontal{request_.width, columns_, std::min(request_.margin, request_.width)};
    const AxisSplit vertical{request_.height, rows_, std::min(request_.margin, request_.height)};
    // At most max_padded_pixels, so the product does not overflow.
    return horizontal.largest_padded_length() * vertical.largest_padded_length();
}

std::uint64_t TilePlan::copied_pixels() const noexcept {
    const AxisSplit horizontal{request_.width, columns_, std::min(request_.margin, request_.width)};
    const AxisSplit vertical{request_.height, rows_, std::min(request_.margin, request_.height)};
    // The sum over all tiles of padded width × padded height is the product of the sums.
    return saturating_multiply(horizontal.padded_length_sum(), vertical.padded_length_sum());
}

// --- Planning --------------------------------------------------------------------------------

std::uint64_t smallest_tile_limit(std::size_t width, std::size_t height,
                                  std::size_t margin) noexcept {
    return saturating_multiply(smallest_padded_length(width, std::min(margin, width)),
                               smallest_padded_length(height, std::min(margin, height)));
}

TilePlan plan_tiles(const TilePlanRequest& request) {
    const std::size_t width = request.width;
    const std::size_t height = request.height;
    const std::size_t limit = request.max_padded_pixels;
    if (width == 0 || height == 0) {
        throw std::invalid_argument("tile plan: the image must have at least one pixel, got " +
                                    std::to_string(width) + "x" + std::to_string(height));
    }
    if (limit == 0) {
        throw std::invalid_argument("tile plan: the pixel limit per tile must be at least 1");
    }
    if (width > std::numeric_limits<std::size_t>::max() / height) {
        throw std::length_error("tile plan: an image of " + std::to_string(width) + "x" +
                                std::to_string(height) + " pixels is too large");
    }
    const std::uint64_t needed = smallest_tile_limit(width, height, request.margin);
    if (limit < needed) {
        throw std::invalid_argument(
            "tile plan: a limit of " + std::to_string(limit) +
            " pixels per tile is too small for a margin of " + std::to_string(request.margin) +
            " pixels; a one-pixel core with its margins needs " +
            (needed == uint64_max ? std::string("more than that") : std::to_string(needed)));
    }

    const std::size_t width_margin = std::min(request.margin, width);
    const std::size_t height_margin = std::min(request.margin, height);
    // The column counts end at the first one whose padded width allows a single row of tiles
    // (rule 2 of the header). The padded width is at most width, so no query below asks for a
    // padded height under limit / width.
    const std::vector<Split> column_splits = shrinking_splits(width, width_margin, limit / height);
    const std::vector<Split> row_splits = shrinking_splits(height, height_margin, limit / width);

    const auto grid_for = [&](const Split& columns) {
        Grid grid;
        grid.rows = fewest_parts(row_splits, limit / columns.largest);
        if (grid.rows == 0) {
            return grid;
        }
        grid.columns = columns.parts;
        // Both counts are at most the image dimensions, whose product fits.
        grid.tiles = static_cast<std::uint64_t>(grid.columns) * grid.rows;
        grid.copied =
            saturating_multiply(AxisSplit{width, grid.columns, width_margin}.padded_length_sum(),
                                AxisSplit{height, grid.rows, height_margin}.padded_length_sum());
        return grid;
    };

    Grid best;
    for (const Split& columns : column_splits) {
        const Grid grid = grid_for(columns);
        if (grid.rows == 0) {
            continue;
        }
        // The columns grow along the list, so on a tie the grid found first has fewer.
        if (best.rows == 0 || grid.copied < best.copied ||
            (grid.copied == best.copied && grid.tiles < best.tiles)) {
            best = grid;
        }
    }
    // The limit is at least smallest_tile_limit, so the last column count of the list, whose
    // padded width is the smallest possible or allows a single row, has a feasible grid.

    const Grid strips = grid_for(column_splits.front());
    if (strips.rows != 0 && at_most_an_eighth_more(strips.copied, best.copied) &&
        at_most_an_eighth_more(strips.tiles, best.tiles)) {
        best = strips;
    }
    return TilePlan(request, best.columns, best.rows);
}

std::size_t tile_buffer_size(const TileRect& rect, std::size_t channels) {
    const std::size_t maximum = std::numeric_limits<std::size_t>::max();
    if (rect.width != 0 && rect.height > maximum / rect.width) {
        throw std::length_error("tile buffer: the rectangle " + rect_text(rect) + " is too large");
    }
    const std::size_t pixels = rect.width * rect.height;
    if (pixels != 0 && channels > maximum / pixels) {
        throw std::length_error("tile buffer: " + std::to_string(channels) +
                                " channels of the rectangle " + rect_text(rect) + " are too large");
    }
    return channels * pixels;
}

// --- Copying ---------------------------------------------------------------------------------

void gather_tile(const Image& image, const TileRect& rect, std::span<float> buffer,
                 const ExecutionContext& context) {
    check_inside_image("gather_tile", "the rectangle", rect, image);
    check_buffer("gather_tile", rect, buffer.size(), buffer.data(), image);
    const std::size_t image_width = image.width();
    const PlanarLayout<const float> source{image.samples().data() + rect.y * image_width + rect.x,
                                           image.plane_size(), image_width};
    const PlanarLayout<float> destination{buffer.data(), rect.width * rect.height, rect.width};
    copy_planes(source, destination, rect.width, rect.height, image.channels(), context);
}

void scatter_tile(std::span<const float> buffer, const TileRect& buffer_rect, const TileRect& rect,
                  Image& image, const ExecutionContext& context) {
    check_inside_image("scatter_tile", "the buffer rectangle", buffer_rect, image);
    // Both rectangles are inside the image, so the sums below do not overflow.
    if (rect.width == 0 || rect.height == 0 || rect.x < buffer_rect.x || rect.y < buffer_rect.y ||
        rect.x + rect.width > buffer_rect.x + buffer_rect.width ||
        rect.y + rect.height > buffer_rect.y + buffer_rect.height) {
        throw std::invalid_argument(
            "scatter_tile: the rectangle " + rect_text(rect) +
            (rect.width == 0 || rect.height == 0
                 ? std::string(" is empty")
                 : " is not inside the buffer rectangle " + rect_text(buffer_rect)));
    }
    check_buffer("scatter_tile", buffer_rect, buffer.size(), buffer.data(), image);
    const std::size_t image_width = image.width();
    const PlanarLayout<const float> source{
        buffer.data() + (rect.y - buffer_rect.y) * buffer_rect.width + (rect.x - buffer_rect.x),
        buffer_rect.width * buffer_rect.height, buffer_rect.width};
    const PlanarLayout<float> destination{image.samples().data() + rect.y * image_width + rect.x,
                                          image.plane_size(), image_width};
    copy_planes(source, destination, rect.width, rect.height, image.channels(), context);
}

namespace {

/// Calls copy(at, image_offset, count) for the runs of the samples [first, first + count) of the
/// buffer of the rectangle rect that are contiguous both in the buffer and in the image's samples:
/// the part of a row, or of several whole rows where the rectangle spans the image's width. at
/// counts from first.
template <typename Copy>
void for_each_run(const Image& image, const TileRect& rect, std::size_t first, std::size_t count,
                  const char* function, Copy copy) {
    check_inside_image(function, "the rectangle", rect, image);
    // rect is inside the image, so these cannot overflow.
    const std::size_t plane = rect.width * rect.height;
    const std::size_t total = image.channels() * plane;
    if (first > total || count > total - first) {
        throw std::invalid_argument(std::string(function) + ": the samples from " +
                                    std::to_string(first) + " on, " + std::to_string(count) +
                                    " of them, are not inside the buffer of the rectangle " +
                                    rect_text(rect) + ", which holds " + std::to_string(total));
    }
    const std::size_t image_width = image.width();
    const bool whole_rows = rect.width == image_width;
    std::size_t done = 0;
    while (done < count) {
        const std::size_t sample = first + done;
        const std::size_t channel = sample / plane;
        const std::size_t in_plane = sample % plane;
        const std::size_t row = in_plane / rect.width;
        const std::size_t column = in_plane % rect.width;
        const std::size_t available = whole_rows ? plane - in_plane : rect.width - column;
        const std::size_t run = std::min(available, count - done);
        copy(done, channel * image.plane_size() + (rect.y + row) * image_width + rect.x + column,
             run);
        done += run;
    }
}

} // namespace

void gather_tile_part(const Image& image, const TileRect& rect, std::size_t first,
                      std::span<float> part) {
    const float* samples = image.samples().data();
    for_each_run(image, rect, first, part.size(), "gather_tile_part",
                 [&](std::size_t at, std::size_t image_offset, std::size_t count) {
                     std::memcpy(part.data() + at, samples + image_offset, count * sizeof(float));
                 });
}

void scatter_tile_part(std::span<const float> part, std::size_t first, const TileRect& rect,
                       Image& image) {
    float* samples = image.samples().data();
    for_each_run(image, rect, first, part.size(), "scatter_tile_part",
                 [&](std::size_t at, std::size_t image_offset, std::size_t count) {
                     std::memcpy(samples + image_offset, part.data() + at, count * sizeof(float));
                 });
}

} // namespace starbench::detail
