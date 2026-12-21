// SPDX-License-Identifier: GPL-3.0-or-later

// The background measurement on a grid of cells that Gradient Removal makes (step 1 at the top
// of processes/gradient_removal.cpp), for the other parts of the engine that measure the sky
// background the same way (Field Illumination, starbench/illumination.h): the grid of nearly
// square cells and the clipped median of the samples of one cell.

#pragma once

#include <cstddef>
#include <vector>

namespace starbench::detail {

/// A grid of cells over an image: the boundaries of the columns and the rows of cells, in pixels.
struct CellGrid {
    std::vector<std::size_t> x_edges; // columns + 1 boundaries
    std::vector<std::size_t> y_edges; // rows + 1 boundaries

    [[nodiscard]] std::size_t columns() const { return x_edges.size() - 1; }
    [[nodiscard]] std::size_t rows() const { return y_edges.size() - 1; }
    [[nodiscard]] std::size_t cells() const { return columns() * rows(); }
};

/// The grid of an image of width x height pixels with cells_across cells along the longer side
/// and as many along the shorter one as keep the cells as close to square as possible: each side
/// split into parts of nearly equal size, at least one and at most one per pixel.
[[nodiscard]] CellGrid cell_grid(std::size_t width, std::size_t height, std::size_t cells_across);

/// Most rounds of clipping within a cell.
inline constexpr int cell_clipping_rounds = 10;

/// The clipped median of the samples of a cell: the median of its finite samples after iterative
/// clipping at +-tolerance noise widths (1.4826 times the median absolute deviation) around the
/// median, until no sample is left out, the median moves by at most a thousandth of the noise
/// width, or cell_clipping_rounds rounds are done. NaN if fewer than half of the cell's pixels
/// survive. values holds the cell's finite samples and is used up; scratch is work space; pixels
/// is the number of pixels of the cell.
[[nodiscard]] double clipped_cell_level(std::vector<double>& values, std::vector<double>& scratch,
                                        std::size_t pixels, double tolerance);

/// The clipped median of a cell (clipped_cell_level), the noise width of the samples left after
/// the clipping (1.4826 times their median absolute deviation from their own median), both NaN
/// where the level is, and the number of those samples.
struct CellMeasure {
    double level = 0.0;
    double noise = 0.0;
    std::size_t samples = 0;
};

/// clipped_cell_level with the noise width of the cell.
[[nodiscard]] CellMeasure clipped_cell_measure(std::vector<double>& values,
                                               std::vector<double>& scratch, std::size_t pixels,
                                               double tolerance);

/// How far the darkest cells lie below a model: the median of used (the residuals, level less
/// model, of the cells a fit used) less the value at rank floor(0.05 (n - 1)) of all (the
/// residuals of all cells with a level). Both are reordered; 0 if either is empty.
[[nodiscard]] double model_depth(std::vector<double>& all, std::vector<double>& used);

} // namespace starbench::detail
