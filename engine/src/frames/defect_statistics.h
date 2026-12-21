// SPDX-License-Identifier: GPL-3.0-or-later

// The measurements on which defective pixels are judged (defects.cpp): the difference of each
// pixel from the median of its neighbours, and the robust spread of these differences over a
// whole plane and in tiles. Internal to the engine; tests/defect_statistics_test.cpp compares
// them with a plain implementation bit for bit.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace starbench::detail {

/// One plane of a channel, or one place of the 2 x 2 cell of a colour filter array, as a view of
/// the channel's samples: pixel (x, y) of the view is pixel (x0 + step x, y0 + step y) of the
/// channel.
struct DefectPlaneView {
    std::size_t image_width = 0;
    std::size_t x0 = 0;
    std::size_t y0 = 0;
    std::size_t step = 1;
    std::size_t width = 0;
    std::size_t height = 0;

    [[nodiscard]] std::size_t index(std::size_t x, std::size_t y) const {
        return (y0 + step * y) * image_width + x0 + step * x;
    }
    [[nodiscard]] std::size_t size() const { return width * height; }
};

/// Side of the square tiles in which the spread of the differences is measured, in pixels of a
/// plane.
inline constexpr std::size_t defect_tile_size = 64;
/// A tile with fewer finite differences takes the spread of the whole plane.
inline constexpr std::size_t minimum_defect_tile_samples = 32;
/// A pixel is judged only if at least this many of its neighbours are valid.
inline constexpr std::size_t minimum_defect_neighbours = 3;

/// A plane of differences, made without writing its samples first.
using DifferencePlane = std::vector<float, DefaultInitAllocator<float>>;

/// The median of few values, which it sorts (insertion sort): the middle value, or the mean of
/// the two middle values in double precision.
[[nodiscard]] double median_of_few(float* values, std::size_t count);

/// For every pixel of the view that is valid (its kind, one byte per pixel of the view, is 0,
/// and its sample is finite) and has at least minimum_defect_neighbours valid ones among its
/// eight neighbours: its sample minus the median of those neighbours (median_of_few, with the
/// neighbours taken row by row from the top left), rounded to float. NaN for the other pixels.
/// Pixels inside the plane whose neighbours are all valid take a sorting network for the two
/// middle values, several at once; the result has the same bits. The same with any number of
/// threads.
[[nodiscard]] DifferencePlane neighbour_differences(const float* samples,
                                                    const DefectPlaneView& view,
                                                    std::span<const std::uint8_t> kinds,
                                                    const ExecutionContext& context);

/// 1.4826 times the MAD of the values (which it reorders and overwrites), the deviations from
/// the median rounded to float; their population standard deviation if the MAD is 0 (more than
/// half of them equal); NaN for none. The values must be finite.
[[nodiscard]] double robust_spread(std::vector<float>& values);

/// robust_spread of the finite differences of a plane, with the same bits, but by parallel exact
/// selection; it collects the values only if the MAD is 0.
[[nodiscard]] double plane_spread(std::span<const float> differences,
                                  const ExecutionContext& context);

/// robust_spread of the finite differences in each tile of defect_tile_size, row of tiles after
/// row of tiles; whole for a tile with fewer than minimum_defect_tile_samples of them.
[[nodiscard]] std::vector<double> tile_spreads(std::span<const float> differences,
                                               std::size_t width, std::size_t height, double whole,
                                               const ExecutionContext& context);

} // namespace starbench::detail
