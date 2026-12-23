// SPDX-License-Identifier: GPL-3.0-or-later

// The flexible surface of gradient_removal: a smooth surface through values on a grid of cells,
// fitted by penalised least squares, and its interpolation to every pixel. The method and the
// choices made are described at the top of processes/gradient_removal.cpp; this header gives the
// two numerical parts, which the tests check against plain reference computations.
//
// The cells lie in columns and rows at the positions x_i and y_j (their centres, in the unit of
// length of lambda; nearly but not always evenly spaced, as the pixels do not always divide
// evenly). The surface z on the grid minimises
//
//     sum w (v - z)^2 + lambda * Q(z),
//
// Q(z) = sum ex_i ey_j (D_xx z)^2 + sum 2 dx dy (D_xy z)^2 + sum ex_i ey_j (D_yy z)^2,
//
// where D_xx z and D_yy z are the second divided differences along a row and a column (the
// second derivative of the parabola through three neighbouring cells), D_xy z the mixed divided
// difference (z(i, j) - z(i+1, j) - z(i, j+1) + z(i+1, j+1)) / (dx dy) of each block of 2 x 2
// cells with the spacings dx and dy, and ex_i, ey_j the lengths a cell stands for along x and y
// (half the distance between its neighbours; at an end the distance to its one neighbour). Q is the
// discrete form of the thin-plate energy, the integral of z_xx^2 + 2 z_xy^2 + z_yy^2 over the area:
// on an even grid of spacing h it is sum (z(i-1) - 2 z(i) + z(i+1))^2 / h^2 + ..., its Fourier
// symbol is lambda (wx^2 + wy^2)^2 for small frequencies, the same in every direction, and on any
// spacing it is zero exactly for planes. With the mixed term left out, a surface z = a x y would
// cost nothing and the penalty would prefer the axes of the grid. This is the two-dimensional form
// of the Whittaker smoother of P. H. C. Eilers, "A perfect smoother", Analytical Chemistry 75
// (2003), 3631-3636 (penalised least squares with differences of order 2 and weights; its section
// on two dimensions), with divided differences for uneven spacing.
//
// The minimum solves (W + lambda P) z = W v with P = sum c_k D_k^T D_k: a symmetric matrix with
// n = columns x rows unknowns, positive definite when the cells of positive weight do not all
// lie on one line. Its unknowns are numbered along the shorter side of the grid first, so that
// its nonzero entries lie within 2 x (cells along the shorter side) of the diagonal, and it is
// solved by the Cholesky factorisation of the band (G. H. Golub and C. F. Van Loan, "Matrix
// Computations", 4th ed., 2013, section 4.3, band Cholesky) and two triangular solves, in double
// precision and in one fixed order of operations, so the result does not depend on the threads.

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace starbench::detail {

/// The positions of the columns and the rows of cells, each rising strictly, in the unit of length
/// of lambda.
struct SurfaceGrid {
    std::vector<double> x;
    std::vector<double> y;
};

/// The surface z (row after row, x.size() x y.size() values) that minimises the sum at the top of
/// this file, for the values v and the weights w (both row after row, weights at least 0; a value
/// of weight 0 is not read). Nothing if the cells of positive weight do not fix the surface (fewer
/// than three, or all on one line).
[[nodiscard]] std::optional<std::vector<double>> smooth_surface(std::span<const double> values,
                                                                std::span<const double> weights,
                                                                const SurfaceGrid& grid,
                                                                double lambda);

/// smooth_surface for several sets of values with the same weights, the matrix factorised once:
/// the surfaces in the order of the sets, each the one smooth_surface gives for it, bit for bit.
/// With transpose, apply W (W + lambda P)^-1 to each set instead, reading even entries of
/// weight zero. This gives the influence of each measurement on a linear combination of nodes.
[[nodiscard]] std::optional<std::vector<std::vector<double>>>
smooth_surfaces(std::span<const std::span<const double>> values_list,
                std::span<const double> weights, const SurfaceGrid& grid, double lambda,
                bool transpose = false);

/// The interpolating natural cubic spline through points (t_k, v_k) with rising t, continued as a
/// straight line with the spline's slope beyond the first and the last point (W. H. Press, S. A.
/// Teukolsky, W. T. Vetterling and B. P. Flannery, "Numerical Recipes", 3rd ed., 2007, section
/// 3.3: the second derivatives from a tridiagonal system with zero second derivatives at the ends,
/// solved by elimination without pivoting). It reproduces straight lines exactly, apart from
/// rounding. One point gives a constant, two a straight line. The book is the source of the method
/// only; none of its code is used.
class NaturalSpline {
  public:
    /// The spline through the points. positions must rise strictly; both have the same size, at
    /// least 1.
    NaturalSpline(std::span<const double> positions, std::span<const double> values);

    /// The second derivatives at the points for other values at the same positions, into
    /// second (the size of the positions).
    void second_derivatives(std::span<const double> values, std::span<double> second) const;

    /// The value at t of the spline through values with the given second derivatives.
    [[nodiscard]] double value(std::span<const double> values, std::span<const double> second,
                               double t) const;

    /// The value at t of the spline given to the constructor.
    [[nodiscard]] double operator()(double t) const { return value(values_, second_, t); }

    /// Where t lies: the index k of the piece from point k to point k + 1 (0 before the first
    /// point, the last piece beyond the last point) and the weights of the evaluation.
    struct Piece {
        std::size_t index = 0;
        /// Value = a v_k + b v_k+1 + c M_k + d M_k+1.
        double a = 0.0;
        double b = 0.0;
        double c = 0.0;
        double d = 0.0;
    };
    [[nodiscard]] Piece piece(double t) const;

  private:
    std::vector<double> positions_;
    std::vector<double> values_;
    std::vector<double> second_;
    /// The elimination of the tridiagonal system: the modified diagonal of each row.
    std::vector<double> pivots_;
};

/// A surface given at the nodes of a grid (columns at the positions x, rows at y, in pixels of
/// an image; the values row after row) brought to every pixel of an image of the width by the
/// tensor product of natural cubic splines (NaturalSpline): along each row of nodes at the pixel
/// centres, then along each column of pixels, continued as a straight line beyond the outer
/// nodes (step 7 at the top of processes/gradient_removal.cpp). Planes come out exactly, apart
/// from rounding. One row of nodes gives the splines along the rows alone.
class PixelSurface {
  public:
    PixelSurface(std::span<const double> x, std::span<const double> y,
                 std::span<const double> values, std::size_t width);

    /// The surface at the pixel centres of the pixel row y, into values (width of them), in
    /// one fixed order of operations.
    void row(std::size_t y, std::span<double> values) const;

  private:
    std::size_t width_;
    NaturalSpline along_y_;
    /// rows x width: the spline through each row of nodes at the pixel centres.
    std::vector<double> rows_at_pixels_;
    /// rows x width: second derivatives of the splines along the columns of pixels.
    std::vector<double> second_along_columns_;
};

} // namespace starbench::detail
