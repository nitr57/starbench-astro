// SPDX-License-Identifier: GPL-3.0-or-later

// Division of an image into tiles that are processed one at a time, for example on a graphics
// card, and the copying of tiles between an image and flat buffers.
//
// A tile has a core, the part of the image whose result it produces, and a padded rectangle, the
// input it needs: the core grown by a margin on every side and clipped to the image. What a
// process needs beyond the edge of the image is the process's business, not the plan's. The cores
// of a plan cover every pixel of the image exactly once, so a process gathers each tile's padded
// rectangle into a buffer, computes the tile, and scatters the core of the result back into the
// image.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// A rectangle of pixels: the column and row of its top left pixel, counted from the left and
/// from the top of the image, and its size.
struct TileRect {
    std::size_t x = 0;
    std::size_t y = 0;
    std::size_t width = 0;
    std::size_t height = 0;

    [[nodiscard]] std::size_t pixel_count() const noexcept { return width * height; }

    friend bool operator==(const TileRect&, const TileRect&) = default;
};

/// One tile of a plan.
struct Tile {
    /// The part of the image whose result this tile produces.
    TileRect core;
    /// The input the tile needs: core grown by the margin on every side, clipped to the image.
    TileRect padded;

    friend bool operator==(const Tile&, const Tile&) = default;
};

/// What a tile plan is made for.
struct TilePlanRequest {
    std::size_t width = 0;
    std::size_t height = 0;
    /// Pixels of input the process needs on every side of a pixel it computes.
    std::size_t margin = 0;
    /// Most pixels of one padded rectangle, counted per channel.
    std::size_t max_padded_pixels = 0;
};

/// A division of an image into tiles: a grid of columns × rows.
///
/// The image width is split into columns and the height into rows; the sizes of the parts of one
/// axis differ by at most one pixel, the larger parts first. Tiles are numbered from top to
/// bottom and, within a row, from left to right. A plan stores only the grid, so it is small
/// however many tiles it has; tiles are computed when asked for.
class TilePlan {
  public:
    [[nodiscard]] const TilePlanRequest& request() const noexcept { return request_; }

    [[nodiscard]] std::size_t columns() const noexcept { return columns_; }
    [[nodiscard]] std::size_t rows() const noexcept { return rows_; }

    /// Number of tiles (columns × rows).
    [[nodiscard]] std::size_t size() const noexcept { return columns_ * rows_; }

    /// The tile with the given number. Throws std::out_of_range if index >= size().
    [[nodiscard]] Tile tile(std::size_t index) const;

    /// All tiles in order.
    [[nodiscard]] std::vector<Tile> tiles() const;

    /// Pixels of the largest padded rectangle; never more than max_padded_pixels.
    [[nodiscard]] std::size_t largest_padded_pixels() const noexcept;

    /// Pixels of all padded rectangles together, counted per channel: the amount copied to and
    /// processed on the card. Saturates at the largest value of std::uint64_t.
    [[nodiscard]] std::uint64_t copied_pixels() const noexcept;

  private:
    friend TilePlan plan_tiles(const TilePlanRequest& request);

    TilePlan(const TilePlanRequest& request, std::size_t columns, std::size_t rows) noexcept
        : request_(request), columns_(columns), rows_(rows) {}

    TilePlanRequest request_;
    std::size_t columns_;
    std::size_t rows_;
};

/// Plans the tiles for a request. The plan depends only on the request.
///
/// A grid is feasible when its largest padded rectangle has at most max_padded_pixels pixels.
/// Every padded rectangle is the product of the padded range of its column and that of its row,
/// so the largest one is the largest padded width times the largest padded height. The plan is
/// chosen as follows:
///
/// 1. For each axis, only part counts that make the largest padded length smaller than every
///    smaller count does are considered; another count would give tiles that are no smaller,
///    but more of them and more margins to copy.
/// 2. For each such number of columns, in increasing order up to the first one that needs only
///    one row of tiles, the number of rows is the smallest feasible one. Of these grids the best
///    copies the fewest pixels in total (copied_pixels), then has the fewest tiles, then the
///    fewest columns.
/// 3. Full-width strips (one column, the smallest feasible number of rows) are used instead of
///    the best grid when they are feasible, copy at most an eighth more pixels and have at most an
///    eighth more tiles. The rows of a full-width strip are contiguous in memory, so each channel
///    is copied in one piece. The tolerance is small, so that thin strips whose margins dominate
///    lose to a grid that copies much less.
///
/// When the whole image fits the limit, this gives one tile covering it.
///
/// Planning takes time linear in width + height at most, and usually far less.
///
/// Throws std::invalid_argument if width or height is 0, if max_padded_pixels is 0, or if
/// max_padded_pixels is smaller than smallest_tile_limit(width, height, margin). Throws
/// std::length_error if width × height cannot be represented in std::size_t.
[[nodiscard]] TilePlan plan_tiles(const TilePlanRequest& request);

/// The smallest max_padded_pixels for which an image of the given size can be planned with the
/// given margin: a one-pixel core with its margins, clipped to the image, min(2 margin + 1,
/// width) × min(2 margin + 1, height). Saturates at the largest value of std::uint64_t.
[[nodiscard]] std::uint64_t smallest_tile_limit(std::size_t width, std::size_t height,
                                                std::size_t margin) noexcept;

/// Number of floats in a buffer that holds a rectangle of all channels of an image:
/// channels × width × height. Throws std::length_error if it cannot be represented.
[[nodiscard]] std::size_t tile_buffer_size(const TileRect& rect, std::size_t channels);

// Copying between an image and a buffer. A buffer holds a rectangle of all channels of an image,
// planar like the image: channel after channel, each row by row from the top, each row from left
// to right. Samples are copied as raw bits, so every value, NaN payloads included, arrives
// unchanged. The buffer must not overlap the samples of the image.
//
// Large copies run on up to four threads, fewer if the context's thread limit says so: copying
// is limited by memory bandwidth, which a few threads use almost fully. Progress and cancellation
// of the context are not used, as a copy takes milliseconds.

/// Copies the rectangle rect of the image into buffer, which must hold exactly
/// tile_buffer_size(rect, image.channels()) floats.
///
/// Throws std::invalid_argument if rect is empty or not inside the image, if the buffer has the
/// wrong size or if it overlaps the image's samples.
void gather_tile(const Image& image, const TileRect& rect, std::span<float> buffer,
                 const ExecutionContext& context = {});

/// Copies the part rect of a buffer that holds the rectangle buffer_rect of the image into the
/// image at rect's position. The rest of the buffer is not read; the rest of the image is not
/// changed.
///
/// Throws std::invalid_argument if buffer_rect is empty or not inside the image, if rect is empty
/// or not inside buffer_rect, if the buffer does not hold exactly
/// tile_buffer_size(buffer_rect, image.channels()) floats, or if it overlaps the image's samples.
void scatter_tile(std::span<const float> buffer, const TileRect& buffer_rect, const TileRect& rect,
                  Image& image, const ExecutionContext& context = {});

// Copying part of a tile, on the calling thread, for copies that several threads share: part
// holds the samples first to first + part.size() - 1 of the buffer that gather_tile fills for the
// rectangle rect (all channels, planar, as above). Parts of one rectangle that do not overlap may
// be copied at the same time.

/// Copies that part of the rectangle rect of the image into part. Throws std::invalid_argument
/// if rect is empty or not inside the image, or if the part is not inside the buffer.
void gather_tile_part(const Image& image, const TileRect& rect, std::size_t first,
                      std::span<float> part);

/// Copies part into that part of the rectangle rect of the image. Throws like gather_tile_part.
void scatter_tile_part(std::span<const float> part, std::size_t first, const TileRect& rect,
                       Image& image);

} // namespace starbench::detail
