// SPDX-License-Identifier: GPL-3.0-or-later

#include "processes/flexible_surface.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// A symmetric band matrix: the entries (i, j) with i - half_width <= j <= i, row after row.
class BandMatrix {
  public:
    BandMatrix(std::size_t size, std::size_t half_width)
        : size_(size), half_width_(half_width), entries_(size * (half_width + 1), 0.0) {}

    [[nodiscard]] std::size_t size() const { return size_; }
    [[nodiscard]] std::size_t half_width() const { return half_width_; }

    /// Entry (i, j) for j <= i <= j + half_width.
    double& at(std::size_t i, std::size_t j) {
        return entries_[i * (half_width_ + 1) + (half_width_ - (i - j))];
    }
    [[nodiscard]] double at(std::size_t i, std::size_t j) const {
        return entries_[i * (half_width_ + 1) + (half_width_ - (i - j))];
    }

    /// Adds value to the entry (i, j) of the symmetric matrix, i and j in any order.
    void add(std::size_t i, std::size_t j, double value) {
        if (i < j) {
            std::swap(i, j);
        }
        at(i, j) += value;
    }

  private:
    std::size_t size_;
    std::size_t half_width_;
    std::vector<double> entries_;
};

/// Replaces the matrix by its Cholesky factor L (lower triangle, A = L L^T). False if a pivot is
/// not clearly positive: the matrix is singular or nearly so.
bool factorise(BandMatrix& matrix) {
    const std::size_t n = matrix.size();
    const std::size_t b = matrix.half_width();
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t first = i > b ? i - b : 0;
        for (std::size_t j = first; j <= i; ++j) {
            const std::size_t start = std::max(first, j > b ? j - b : 0);
            double sum = matrix.at(i, j);
            for (std::size_t k = start; k < j; ++k) {
                sum -= matrix.at(i, k) * matrix.at(j, k);
            }
            if (j == i) {
                // A pivot that lost all but a few digits to cancellation belongs to a direction
                // that the matrix does not fix.
                if (!(sum > 1e-11 * matrix.at(i, i))) {
                    return false;
                }
                matrix.at(i, i) = std::sqrt(sum);
            } else {
                matrix.at(i, j) = sum / matrix.at(j, j);
            }
        }
    }
    return true;
}

/// Solves L L^T x = right with the factor of factorise; right becomes x.
void solve(const BandMatrix& factor, std::vector<double>& right) {
    const std::size_t n = factor.size();
    const std::size_t b = factor.half_width();
    for (std::size_t i = 0; i < n; ++i) {
        double sum = right[i];
        for (std::size_t k = i > b ? i - b : 0; k < i; ++k) {
            sum -= factor.at(i, k) * right[k];
        }
        right[i] = sum / factor.at(i, i);
    }
    for (std::size_t i = n; i-- > 0;) {
        double sum = right[i];
        for (std::size_t k = i + 1; k < std::min(n, i + b + 1); ++k) {
            sum -= factor.at(k, i) * right[k];
        }
        right[i] = sum / factor.at(i, i);
    }
}

/// The length along one axis that the point k of the positions stands for: half the distance
/// between its neighbours, the distance to the one neighbour at an end, 1 without neighbours.
double extent(std::span<const double> positions, std::size_t k) {
    const std::size_t n = positions.size();
    if (n == 1) {
        return 1.0;
    }
    if (k == 0) {
        return positions[1] - positions[0];
    }
    if (k + 1 == n) {
        return positions[n - 1] - positions[n - 2];
    }
    return 0.5 * (positions[k + 1] - positions[k - 1]);
}

/// The second divided difference at point k (between 1 and n - 2) of the positions: the
/// coefficients of the values at k - 1, k and k + 1 that give the second derivative of the
/// parabola through the three points.
std::array<double, 3> second_difference(std::span<const double> positions, std::size_t k) {
    const double left = positions[k] - positions[k - 1];
    const double right = positions[k + 1] - positions[k];
    const double sum = left + right;
    return {2.0 / (left * sum), -2.0 / (left * right), 2.0 / (right * sum)};
}

} // namespace

std::optional<std::vector<double>> smooth_surface(std::span<const double> values,
                                                  std::span<const double> weights,
                                                  const SurfaceGrid& grid, double lambda) {
    const std::span<const double> list[] = {values};
    std::optional<std::vector<std::vector<double>>> surfaces =
        smooth_surfaces(list, weights, grid, lambda);
    if (!surfaces) {
        return std::nullopt;
    }
    return std::move(surfaces->front());
}

std::optional<std::vector<std::vector<double>>>
smooth_surfaces(std::span<const std::span<const double>> values_list,
                std::span<const double> weights, const SurfaceGrid& grid, double lambda,
                bool transpose) {
    const std::span<const double> xs(grid.x);
    const std::span<const double> ys(grid.y);
    const std::size_t columns = xs.size();
    const std::size_t rows = ys.size();
    const std::size_t n = columns * rows;
    assert(weights.size() == n);
    if (n == 0) {
        return std::nullopt;
    }
    // Unknowns along the shorter side first: the index of cell (x, y).
    const bool by_column = columns >= rows;
    const std::size_t fast = by_column ? rows : columns;
    const auto index = [&](std::size_t x, std::size_t y) {
        return by_column ? x * rows + y : y * columns + x;
    };
    BandMatrix matrix(n, std::min(n - 1, 2 * fast));

    // Each difference d = sum a_p z_p with the factor c adds c a_p a_q to the entries (p, q).
    const auto add_difference = [&](const std::size_t* cells, const double* coefficients,
                                    std::size_t count, double c) {
        for (std::size_t p = 0; p < count; ++p) {
            // The pairs (p, q) and (q, p) share one stored entry.
            for (std::size_t q = 0; q <= p; ++q) {
                matrix.add(cells[p], cells[q], c * coefficients[p] * coefficients[q]);
            }
        }
    };
    for (std::size_t x = 1; x + 1 < columns; ++x) {
        const std::array<double, 3> second = second_difference(xs, x);
        for (std::size_t y = 0; y < rows; ++y) {
            const std::size_t cells[] = {index(x - 1, y), index(x, y), index(x + 1, y)};
            add_difference(cells, second.data(), 3, lambda * extent(xs, x) * extent(ys, y));
        }
    }
    for (std::size_t y = 1; y + 1 < rows; ++y) {
        const std::array<double, 3> second = second_difference(ys, y);
        for (std::size_t x = 0; x < columns; ++x) {
            const std::size_t cells[] = {index(x, y - 1), index(x, y), index(x, y + 1)};
            add_difference(cells, second.data(), 3, lambda * extent(xs, x) * extent(ys, y));
        }
    }
    for (std::size_t y = 0; y + 1 < rows; ++y) {
        const double dy = ys[y + 1] - ys[y];
        for (std::size_t x = 0; x + 1 < columns; ++x) {
            const double dx = xs[x + 1] - xs[x];
            const double mixed[] = {1.0 / (dx * dy), -1.0 / (dx * dy), -1.0 / (dx * dy),
                                    1.0 / (dx * dy)};
            const std::size_t cells[] = {index(x, y), index(x + 1, y), index(x, y + 1),
                                         index(x + 1, y + 1)};
            add_difference(cells, mixed, 4, lambda * 2.0 * dx * dy);
        }
    }

    std::size_t weighted = 0;
    for (std::size_t y = 0; y < rows; ++y) {
        for (std::size_t x = 0; x < columns; ++x) {
            const double w = weights[y * columns + x];
            if (w > 0.0) {
                const std::size_t i = index(x, y);
                matrix.at(i, i) += w;
                ++weighted;
            }
        }
    }
    if (weighted < 3 || !factorise(matrix)) {
        return std::nullopt;
    }
    // One factorisation for every right-hand side.
    std::vector<std::vector<double>> surfaces;
    for (const std::span<const double> values : values_list) {
        assert(values.size() == n);
        std::vector<double> right(n, 0.0);
        for (std::size_t y = 0; y < rows; ++y) {
            for (std::size_t x = 0; x < columns; ++x) {
                const double w = weights[y * columns + x];
                if (transpose) {
                    right[index(x, y)] = values[y * columns + x];
                } else if (w > 0.0) {
                    right[index(x, y)] = w * values[y * columns + x];
                }
            }
        }
        solve(matrix, right);
        std::vector<double> surface(n);
        for (std::size_t y = 0; y < rows; ++y) {
            for (std::size_t x = 0; x < columns; ++x) {
                surface[y * columns + x] = right[index(x, y)];
                if (transpose) {
                    surface[y * columns + x] *= weights[y * columns + x];
                }
            }
        }
        surfaces.push_back(std::move(surface));
    }
    return surfaces;
}

NaturalSpline::NaturalSpline(std::span<const double> positions, std::span<const double> values)
    : positions_(positions.begin(), positions.end()), values_(values.begin(), values.end()),
      second_(positions.size(), 0.0), pivots_(positions.size(), 0.0) {
    assert(!positions.empty() && positions.size() == values.size());
    const std::size_t n = positions_.size();
    // Row i (1 to n - 2): h(i-1) M(i-1) + 2 (h(i-1) + h(i)) M(i) + h(i) M(i+1) = r(i).
    for (std::size_t i = 1; i + 1 < n; ++i) {
        const double left = positions_[i] - positions_[i - 1];
        const double right = positions_[i + 1] - positions_[i];
        double diagonal = 2.0 * (left + right);
        if (i > 1) {
            diagonal -= left / pivots_[i - 1] * left;
        }
        pivots_[i] = diagonal;
    }
    second_derivatives(values_, second_);
}

void NaturalSpline::second_derivatives(std::span<const double> values,
                                       std::span<double> second) const {
    const std::size_t n = positions_.size();
    std::fill(second.begin(), second.end(), 0.0);
    if (n < 3) {
        return;
    }
    // Forward elimination of the right-hand sides, then back substitution.
    for (std::size_t i = 1; i + 1 < n; ++i) {
        const double left = positions_[i] - positions_[i - 1];
        const double right = positions_[i + 1] - positions_[i];
        double r = 6.0 * ((values[i + 1] - values[i]) / right - (values[i] - values[i - 1]) / left);
        if (i > 1) {
            r -= left / pivots_[i - 1] * second[i - 1];
        }
        second[i] = r;
    }
    for (std::size_t i = n - 1; i-- > 1;) {
        double r = second[i];
        if (i + 2 < n) {
            r -= (positions_[i + 1] - positions_[i]) * second[i + 1];
        }
        second[i] = r / pivots_[i];
    }
}

NaturalSpline::Piece NaturalSpline::piece(double t) const {
    const std::size_t n = positions_.size();
    if (n == 1) {
        return Piece{.index = 0, .a = 1.0, .b = 0.0, .c = 0.0, .d = 0.0};
    }
    if (t < positions_.front()) {
        const double h = positions_[1] - positions_[0];
        const double d = t - positions_[0];
        // v0 + d (slope at the first point), slope (v1 - v0) / h - h (2 M0 + M1) / 6.
        return Piece{
            .index = 0, .a = 1.0 - d / h, .b = d / h, .c = -d * h / 3.0, .d = -d * h / 6.0};
    }
    if (t > positions_.back()) {
        const double h = positions_[n - 1] - positions_[n - 2];
        const double d = t - positions_[n - 1];
        // v(n-1) + d (slope at the last point), slope (v(n-1) - v(n-2)) / h + h (M(n-2) +
        // 2 M(n-1)) / 6.
        return Piece{
            .index = n - 2, .a = -d / h, .b = 1.0 + d / h, .c = d * h / 6.0, .d = d * h / 3.0};
    }
    const auto upper = std::upper_bound(positions_.begin(), positions_.end(), t);
    const auto k = std::min(static_cast<std::size_t>(upper - positions_.begin()), n - 1) - 1;
    const double h = positions_[k + 1] - positions_[k];
    const double a = (positions_[k + 1] - t) / h;
    const double b = (t - positions_[k]) / h;
    return Piece{.index = k,
                 .a = a,
                 .b = b,
                 .c = (a * a * a - a) * h * h / 6.0,
                 .d = (b * b * b - b) * h * h / 6.0};
}

double NaturalSpline::value(std::span<const double> values, std::span<const double> second,
                            double t) const {
    if (positions_.size() == 1) {
        return values[0];
    }
    const Piece p = piece(t);
    return p.a * values[p.index] + p.b * values[p.index + 1] + p.c * second[p.index] +
           p.d * second[p.index + 1];
}

PixelSurface::PixelSurface(std::span<const double> x, std::span<const double> y,
                           std::span<const double> values, std::size_t width)
    : width_(width), along_y_(y, std::vector<double>(y.size(), 0.0)) {
    const std::size_t columns = x.size();
    const std::size_t rows = y.size();
    assert(columns >= 1 && rows >= 1 && values.size() == columns * rows);
    // Each row of nodes along x at the pixel centres, then the second derivatives along every
    // column of pixels.
    const NaturalSpline along_x(x, std::vector<double>(columns, 0.0));
    rows_at_pixels_.assign(rows * width, 0.0);
    second_along_columns_.assign(rows * width, 0.0);
    std::vector<double> second(std::max(columns, rows));
    for (std::size_t r = 0; r < rows; ++r) {
        const std::span<const double> row(&values[r * columns], columns);
        along_x.second_derivatives(row, std::span<double>(second.data(), columns));
        for (std::size_t p = 0; p < width; ++p) {
            rows_at_pixels_[r * width + p] = along_x.value(
                row, std::span<const double>(second.data(), columns), static_cast<double>(p) + 0.5);
        }
    }
    std::vector<double> column(rows);
    for (std::size_t p = 0; p < width; ++p) {
        for (std::size_t r = 0; r < rows; ++r) {
            column[r] = rows_at_pixels_[r * width + p];
        }
        along_y_.second_derivatives(column, std::span<double>(second.data(), rows));
        for (std::size_t r = 0; r < rows; ++r) {
            second_along_columns_[r * width + p] = second[r];
        }
    }
}

void PixelSurface::row(std::size_t y, std::span<double> values) const {
    assert(values.size() == width_);
    const std::size_t rows = rows_at_pixels_.size() / std::max<std::size_t>(width_, 1);
    const NaturalSpline::Piece piece = along_y_.piece(static_cast<double>(y) + 0.5);
    const double* at = &rows_at_pixels_[piece.index * width_];
    const double* second = &second_along_columns_[piece.index * width_];
    for (std::size_t x = 0; x < width_; ++x) {
        values[x] = rows == 1 ? at[x]
                              : piece.a * at[x] + piece.b * at[x + width_] + piece.c * second[x] +
                                    piece.d * second[x + width_];
    }
}

} // namespace starbench::detail
