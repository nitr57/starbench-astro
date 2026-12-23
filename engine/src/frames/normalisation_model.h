// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of local normalisation (starbench/local_normalisation.h), each a small function of its
// own with its parameter, so that each can be tested alone and changed alone when measurements
// pin down what the documented method leaves open. See docs/methods/normalisation-model.md for
// the method and the sources, and docs/procedures/local_normalisation.md for the parameters.
//
// The large-scale background of a plane at the normalisation scale s is made on two grids of
// cells that cover the plane: fine cells of the fill spacing (32 pixels) and node cells of s /
// samples_per_scale (128 pixels for 1024 and 8). In order:
//
// 1. usable samples: finite and inside the range limits (UsableRange);
// 2. the median of the usable samples of each fine cell, without the outliers of step 4
//    (cell_medians); a cell with less than half its samples usable is a hole;
// 3. holes filled from their neighbours (fill_cells);
// 4. outliers of a frame (outlier_mask): samples that stand out above the frame's background,
//    also after a median filter of the hot-pixel radius, where the reference does not;
// 5. the node values, medians of the fine cells in each node cell (gather_nodes);
// 6. the multiscale median on the nodes (multiscale_median_background): the plane of a robust
//    fit taken off, median filters of radius 1, 2, 4, ... nodes up to the scale, the plane added
//    back;
// 7. the offsets at the nodes, the reference's background less the frame's times its scale
//    (offset_nodes), interpolated per pixel by a cubic B-spline (BSplineSurface).
//
// The brightness scale is the mean ratio of star fluxes after robust Chauvenet rejection
// (robust_chauvenet_mean), or the plane of the ratios over the frame (robust_chauvenet_plane)
// where scale_plane_applies.
//
// Every function computes each value from its inputs alone in a fixed order, so no number of
// threads changes a bit of a result.

#pragma once

#include "multiscale/plane_filters.h"

#include <starbench/process.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace starbench {
struct LocalNormalisationData;
} // namespace starbench

namespace starbench::detail {

// --- Scales -----------------------------------------------------------------------------------

/// The scales the normalisation offers, in pixels: the powers of two and three times the powers
/// of two from 32 to 8192 (32, 48, 64, 96, ..., 6144, 8192).
[[nodiscard]] std::span<const std::size_t> normalisation_scales();

/// The offered scale nearest to the one asked for; of two equally near the smaller. Values
/// outside 32 to 8192 give the nearest end.
[[nodiscard]] std::size_t snap_normalisation_scale(double requested);

/// The median filters of the multiscale median on the nodes: radii 1, 2, 4, ... nodes while the
/// window of 2 r + 1 nodes reaches no further than samples_per_scale + 1 nodes, the scale and
/// one node (3 for 8 samples per scale, a window of 9 nodes; 0 for 1).
[[nodiscard]] std::size_t median_layers(std::size_t samples_per_scale);

// --- Grids of cells ---------------------------------------------------------------------------

/// columns x rows cells of equal size that cover a plane of width x height pixels: pixel column
/// x lies in cell column x * columns / width (rounded down), row y in y * rows / height. The
/// centre of cell column i is at (i + 0.5) width / columns in pixel coordinates, where the centre
/// of pixel column x is at x + 0.5.
struct CellGrid {
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t columns = 1;
    std::size_t rows = 1;

    /// Cells of at most spacing pixels each way: ceil(width / spacing) columns, at least 1.
    [[nodiscard]] static CellGrid with_spacing(std::size_t width, std::size_t height,
                                               double spacing);

    [[nodiscard]] std::size_t count() const noexcept { return columns * rows; }
    [[nodiscard]] double spacing_x() const noexcept {
        return static_cast<double>(width) / static_cast<double>(columns);
    }
    [[nodiscard]] double spacing_y() const noexcept {
        return static_cast<double>(height) / static_cast<double>(rows);
    }
    [[nodiscard]] std::size_t column_of(std::size_t x) const noexcept {
        return x * columns / width;
    }
    [[nodiscard]] std::size_t row_of(std::size_t y) const noexcept { return y * rows / height; }
    /// The first pixel column of cell column i (i may be columns: the end).
    [[nodiscard]] std::size_t first_x(std::size_t column) const noexcept {
        return (column * width + columns - 1) / columns;
    }
    [[nodiscard]] std::size_t first_y(std::size_t row) const noexcept {
        return (row * height + rows - 1) / rows;
    }

    friend bool operator==(const CellGrid&, const CellGrid&) = default;
};

/// One value per cell, row after row, and which cells hold one.
struct CellValues {
    CellGrid grid;
    std::vector<double> values;
    std::vector<std::uint8_t> valid;
};

// --- Steps 1 to 5 -----------------------------------------------------------------------------

/// Step 1: a sample is usable when it is finite and lies above lowest and below highest (the
/// clipping levels; 4.5e-5 and 0.85 by default): the empty borders of registered frames, dead
/// pixels and saturated stars are left out of the model.
struct UsableRange {
    double lowest = 4.5e-5;
    double highest = 0.85;

    [[nodiscard]] bool keeps(float sample) const noexcept {
        const auto value = static_cast<double>(sample);
        return std::isfinite(value) && value > lowest && value < highest;
    }
};

/// A fine cell with fewer than this share of its samples usable is a hole (step 2).
inline constexpr double least_usable_share = 0.5;

/// Step 2: the median of the usable samples of each cell of grid (the mean of the two middle
/// ones for an even count), leaving out the samples excluded marks (nonzero; empty for none).
/// A cell with fewer than least_share of its pixels left is not valid.
[[nodiscard]] CellValues cell_medians(std::span<const float> plane, const CellGrid& grid,
                                      const UsableRange& range,
                                      std::span<const std::uint8_t> excluded, double least_share,
                                      const ExecutionContext& context);

/// Step 3: fills the cells that are not valid, in rounds: in each round every cell that is not
/// valid but has a valid one among its eight neighbours takes the mean of those (as they were
/// before the round), until all are valid. Returns false, changing nothing, if no cell is valid.
bool fill_cells(CellValues& cells);

/// Step 4: what counts as an outlier of a frame.
struct OutlierTest {
    /// The frame's sample stands more than this many noise widths above its background.
    double frame_threshold = 3.2;
    /// The reference stands less than this many noise widths above its own background there.
    double reference_threshold = 3.0;
    /// The median of the frame's usable samples within this radius (a square of 2 r + 1 pixels)
    /// must stand above frame_threshold too, so that a hot pixel or a cosmic-ray hit, which is
    /// too small to move a median, does not count; 0 tests the sample alone.
    std::size_t hot_pixel_radius = 2;
};

/// The planes and backgrounds the outlier test compares: per fine cell the background of the
/// frame and of the reference at the cell's centre, and the noise of each.
struct OutlierPlanes {
    std::span<const float> frame;
    std::span<const float> reference;
    PlaneSize size;
    CellGrid cells;
    std::span<const double> frame_background;
    std::span<const double> reference_background;
    double frame_noise = 0.0;
    double reference_noise = 0.0;
};

/// Step 4: 1 for each usable sample of the frame that the test finds an outlier, else 0; and the
/// number of them.
[[nodiscard]] std::vector<std::uint8_t>
outlier_mask(const OutlierPlanes& planes, const OutlierTest& test, const UsableRange& range,
             std::size_t& outliers, const ExecutionContext& context);

/// Step 5: the value of each node cell, the median of the values of the fine cells whose centres
/// lie in it. fine must be valid everywhere. A node cell without a fine cell is not valid (only
/// where the nodes are closer than the fine cells, which the callers avoid).
[[nodiscard]] CellValues gather_nodes(const CellValues& fine, const CellGrid& nodes);

// --- Step 6 -----------------------------------------------------------------------------------

/// A plane z = a + b u + c v over the node indices u (column) and v (row).
struct GridPlane {
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;

    [[nodiscard]] double at(double u, double v) const noexcept { return a + b * u + c * v; }
};

/// Rounds of the robust plane fit, and the clipping limit in standard deviations (1.4826 times
/// the median of the absolute residuals, taken from the plane and not from their own median).
inline constexpr int plane_fit_rounds = 5;
inline constexpr double plane_fit_clip = 3.0;

/// The least-squares plane of the values, refitted without the values whose residual lies beyond
/// plane_fit_clip standard deviations, until nothing changes or for plane_fit_rounds rounds. A
/// grid of one column or row fits no slope across it.
[[nodiscard]] GridPlane robust_plane(std::span<const double> values, std::size_t columns,
                                     std::size_t rows);

/// The median of each (2 radius + 1)^2 window of the grid, the grid extended beyond its edges
/// point-symmetrically about the edge nodes (v(-k) = 2 v(0) - v(k), first across the rows, then
/// along them), so that a value that rises towards an edge keeps rising beyond it; a mirror
/// would fold it back and pull the medians at the edge down.
[[nodiscard]] std::vector<double> median_filter_grid(std::span<const double> values,
                                                     std::size_t columns, std::size_t rows,
                                                     std::size_t radius);

/// Step 6: the background at the nodes: the robust plane of the values taken off, median filters
/// of radius 1, 2, ..., 2^(layers - 1) nodes applied one after the other (the residual of the
/// multiscale median transform), the plane added back. A plane passes unchanged; taking it off
/// first keeps the point-symmetric extension from doubling the noise of the edge nodes into a
/// slope that the plane already accounts for.
[[nodiscard]] std::vector<double> multiscale_median_background(std::span<const double> values,
                                                               std::size_t columns,
                                                               std::size_t rows,
                                                               std::size_t layers);

// --- Step 7 -----------------------------------------------------------------------------------

/// Step 7: the offset at each node, reference - scale x frame, with the scale at each node.
[[nodiscard]] std::vector<double> offset_nodes(std::span<const double> reference,
                                               std::span<const double> frame,
                                               std::span<const double> node_scales);

/// The position of pixel column (or row) i from the middle of a plane of size pixels,
/// i + 0.5 - size / 2: where the brightness scale of local normalisation is evaluated. Exact in
/// double precision.
[[nodiscard]] inline double from_middle(std::size_t i, std::size_t size) noexcept {
    return (static_cast<double>(i) + 0.5) - 0.5 * static_cast<double>(size);
}

/// The coefficients of the interpolating cubic B-spline of the samples, with the natural
/// condition at both ends (no curvature at the end nodes): c_0 = g_0, c_{n-1} = g_{n-1} and
/// c_{k-1} + 4 c_k + c_{k+1} = 6 g_k between, solved exactly (M. Unser, "Splines: a perfect fit
/// for signal and image processing", IEEE Signal Processing Magazine 16 (1999), 22-38, for the
/// interpolating B-spline). Beyond the ends the spline continues point-symmetrically, so that a
/// linear sequence is reproduced everywhere.
[[nodiscard]] std::vector<double> natural_spline_coefficients(std::span<const double> samples);

/// The cubic B-spline surface through the values at the centres of the cells of a grid, for
/// evaluation at any pixel, also between the outer node centres and the edges of the plane.
class BSplineSurface {
  public:
    /// Which coefficients and weights a position takes: four from first on.
    struct Taps {
        std::ptrdiff_t first = 0;
        std::array<double, 4> weights{};
    };

    BSplineSurface() = default;
    /// values: one per cell of grid, row after row.
    BSplineSurface(std::span<const double> values, const CellGrid& grid);

    [[nodiscard]] const CellGrid& grid() const noexcept { return grid_; }

    /// The value at the point (x, y) in pixel coordinates (the centre of pixel column i is at
    /// i + 0.5).
    [[nodiscard]] double at(double x, double y) const;

    /// The taps of pixel column x and pixel row y.
    [[nodiscard]] Taps column_taps(std::size_t x) const;
    [[nodiscard]] Taps row_taps(std::size_t y) const;

    /// The coefficients of a row of pixels, interpolated between the coefficient rows: one per
    /// extended column (columns + 4). evaluate then takes four of them per pixel.
    [[nodiscard]] std::size_t row_length() const noexcept { return grid_.columns + 4; }
    void row_coefficients(const Taps& row, std::span<double> out) const;
    [[nodiscard]] static double evaluate(std::span<const double> row, const Taps& column) {
        const auto first = static_cast<std::size_t>(column.first);
        return column.weights[0] * row[first] + column.weights[1] * row[first + 1] +
               column.weights[2] * row[first + 2] + column.weights[3] * row[first + 3];
    }

  private:
    [[nodiscard]] static Taps taps(double position, double spacing);

    CellGrid grid_;
    /// The coefficients extended by two on each side: (rows + 4) x (columns + 4).
    std::vector<double> coefficients_;
};

// --- The brightness scale ----------------------------------------------------------------------

/// What robust_chauvenet_mean kept.
struct ChauvenetMean {
    double mean = 0.0;
    std::size_t kept = 0;
    std::vector<std::uint8_t> keep;
};

/// Above this many samples every sample that fails the test in a round is rejected at once;
/// below, only the one that lies furthest out.
inline constexpr std::size_t chauvenet_bulk_samples = 20000;

/// The mean of the values after robust Chauvenet rejection (M. P. Maples, D. E. Reichart et al.,
/// "Robust Chauvenet Outlier Rejection", ApJS 238 (2018), 2): first with the median as the centre
/// and the 68.27th percentile of the absolute deviations from it as the width, then with the mean
/// and the standard deviation, each until nothing more is rejected, a value being rejected when n
/// erfc(|x - centre| / (width sqrt 2)) < limit (Chauvenet's criterion has 0.5). Fewer than 3
/// values are kept as they are.
///
/// Starbench's choice, simpler than the paper: the width is the deviation of rank ceil(0.6827 n)
/// as it is, where the paper (sections 2.2 and 2.3) takes the rank 0.683 n + 0.317 and a correction
/// factor for few values, and the more robust pass the paper recommends before is left out.
[[nodiscard]] ChauvenetMean robust_chauvenet_mean(std::span<const double> values, double limit);

/// The flux ratio of a star, the reference's over the frame's, at its position in pixel
/// coordinates.
struct StarRatio {
    double x = 0.0;
    double y = 0.0;
    double value = 0.0;
};

/// A brightness scale that changes across a frame of width x height pixels:
/// k(x, y) = centre + slope_x (x - width / 2) + slope_y (y - height / 2), in pixel coordinates.
struct ScalePlane {
    double centre = 0.0;
    double slope_x = 0.0;
    double slope_y = 0.0;
    /// How far the slopes stand out from their own errors: s^T C^-1 s for the slopes s and
    /// their covariance C (the variance of robust_chauvenet_plane times the block of the slopes
    /// in the inverse of the normal matrix); about chi-square with two degrees of freedom where
    /// the scale is constant.
    double significance = 0.0;
    /// The ratios kept, and the standard deviation of their positions as shares of the width
    /// and the height (0.29 for positions spread evenly over the frame).
    std::size_t kept = 0;
    double spread_x = 0.0;
    double spread_y = 0.0;
    /// How well the kept positions fix k at the corners of the frame: the largest over the four
    /// corners p of (p - c)^T S^-1 (p - c), with c the mean and S the covariance of the positions
    /// in shares of the width and the height. The variance of the plane's k at a corner is that
    /// of the mean of the ratios times 1 + corner_leverage: 6 for positions spread evenly over
    /// the frame, 22.2 for positions centred on it with a standard deviation of 0.15 of it each
    /// way, about 54 for four groups at the corners of a third of the frame each way.
    double corner_leverage = 0.0;
    /// Whether a plane was fitted: at least four ratios whose positions do not lie on one line
    /// (least_plane_line_spread).
    bool fitted = false;
};

/// The smallest standard deviation of the positions of the kept ratios, in any direction and as
/// a share of the frame (the minor axis of their spread), for which robust_chauvenet_plane fits a
/// plane. Below it the stars lie on one line as far as the arithmetic can tell: the normal
/// equations, whose condition number is then at least 1 / this squared (1e8), lose more than
/// half of the 16 digits of a double, and the slope across the line is noise.
inline constexpr double least_plane_line_spread = 1e-4;

/// The least-squares plane of the ratios over their positions, after robust Chauvenet rejection
/// on its residuals as robust_chauvenet_mean does on the values (the plane fitted again after
/// every rejection), with the same limit. Ratios or positions that are not finite are left out.
/// The variance in the significance is the larger of the kept ratios' residual variance and the
/// square of the 68.27th percentile of the absolute deviations of all ratios' residuals from
/// their median, so that the rejection, which trims the tails, does not make a slope look more
/// certain than the stars allow. Not fitted where the kept positions lie on one line
/// (least_plane_line_spread).
[[nodiscard]] ScalePlane robust_chauvenet_plane(std::span<const StarRatio> ratios,
                                                std::size_t width, std::size_t height,
                                                double limit);

/// When the plane takes the place of the mean (local_normalisation.cpp; see
/// docs/developer/recorded-figures.md, "Normalisation, weights and integration", for the
/// measurements behind the numbers): at least this many ratios kept,
inline constexpr std::size_t least_plane_stars = 10;
/// positions spread over at least this share of the frame each way (standard deviation),
inline constexpr double least_plane_spread = 0.15;
/// and fixing k at every corner at least as well as positions centred on the frame with that
/// spread each way: a corner_leverage of at most 2 (0.5 / least_plane_spread)^2 (22.2), which
/// keeps out stars on or near one line in any direction and stars in groups that leave most of
/// the frame empty, such as four groups at the corners of a third of it,
inline constexpr double most_corner_leverage =
    2.0 * (0.5 / least_plane_spread) * (0.5 / least_plane_spread);
/// slopes whose significance reaches plane_significance_limit for this false-alarm
/// probability,
inline constexpr double plane_false_alarm = 1e-3;
/// and a change across the frame, (|slope_x| width + |slope_y| height) / centre, of at least
/// this share of k: below it the plane would differ from the mean by less than the scale can be
/// measured, as for a frame that is the reference itself, whose ratios are 1 but for rounding.
inline constexpr double least_plane_change = 1e-3;

/// The significance the slopes must reach with kept ratios: m (p^(-2/m) - 1) with m = kept - 3
/// and p = plane_false_alarm, twice the critical value of Fisher's F with 2 and m degrees of
/// freedom (whose tail is (1 + 2 f / m)^(-m/2)); it falls to -2 ln p (13.8) for many ratios.
/// Infinite for 3 ratios or fewer.
[[nodiscard]] double plane_significance_limit(std::size_t kept);

/// Whether the plane takes the place of the mean of the ratios for a frame of width x height
/// pixels: fitted from at least max(least_stars, least_plane_stars) kept ratios whose positions
/// spread over least_plane_spread of the frame each way with a corner_leverage of at most
/// most_corner_leverage, with slopes whose significance reaches
/// plane_significance_limit, a change across the frame of at least least_plane_change, and k at
/// every corner of the frame within limits (the range of a measured scale).
[[nodiscard]] bool scale_plane_applies(const ScalePlane& plane, std::size_t least_stars,
                                       std::size_t width, std::size_t height,
                                       std::array<double, 2> limits);

/// The brightness scale must lie within these limits to count as measured, at every corner of the
/// frame for a plane.
inline constexpr double least_brightness = 0.05;
inline constexpr double most_brightness = 20.0;

/// The brightness scale of a channel measured from the star ratios: k at the middle of the frame
/// and its slopes per pixel (0 for the mean), and the ratios it came from; NaN with a reason in
/// words if it cannot be measured.
struct MeasuredScale {
    double value = std::numeric_limits<double>::quiet_NaN();
    double slope_x = 0.0;
    double slope_y = 0.0;
    std::size_t stars = 0;
    std::string problem;
};

/// The brightness scale from at least least_stars ratios over a frame of width x height pixels:
/// the plane of robust_chauvenet_plane, fitted on all of them, where scale_plane_applies with
/// the limits least_brightness and most_brightness; otherwise the mean of
/// robust_chauvenet_mean, which must keep least_stars ratios and lie within those limits. The
/// mean's rejection, which takes a change across the frame for outliers, does not decide whether
/// the plane applies.
[[nodiscard]] MeasuredScale measure_brightness_scale(std::span<const StarRatio> ratios,
                                                     std::size_t least_stars, double limit,
                                                     std::size_t width, std::size_t height);

// --- The data of a frame -----------------------------------------------------------------------

/// What is wrong with the numbers of local normalisation data, in words that follow "the data of
/// <frame>" ("do not hold one value per channel"); empty if nothing: the brightness scale, the
/// bias and the offsets one per channel (the offsets one per node), the slopes none or one per
/// channel each way, all finite, and k above 0 everywhere in the frame. Defined in
/// local_normalisation.cpp; save_local_normalisation, apply_local_normalisation and
/// integrate_frames refuse data that fail it.
[[nodiscard]] std::string local_data_problem(const LocalNormalisationData& data);

/// The digest of a frame that LocalNormalisationData::frame_fingerprint holds: of its size and of
/// the samples of the rows integration_statistics_rows gives, the k-th of them of channel c being
/// row(c, k). The format of the data files fixes both (docs/formats/local-normalisation.md), so
/// other rows for the statistics would need another way to these. Defined in
/// local_normalisation.cpp.
[[nodiscard]] std::string local_frame_fingerprint(
    std::size_t width, std::size_t height, std::size_t channels,
    const std::function<std::span<const float>(std::size_t c, std::size_t k)>& row);

// --- The background of the PSF signal ----------------------------------------------------------

/// The distances b - v of the samples v of a plane with 0 < v < b, b the large-scale background
/// of the plane at the scale of 256 pixels (steps 1 to 3, 5 and 6, with every finite sample
/// usable; b constant over each fine cell), in the order of the samples. Empty if the plane has
/// no usable sample. Defined in local_normalisation.cpp beside the star signal, whose background
/// it shares; starbench/psf_signal.h takes M* and N* from it.
[[nodiscard]] std::vector<float> below_background_distances(std::span<const float> plane,
                                                            PlaneSize size,
                                                            const ExecutionContext& context);

// --- Noise ------------------------------------------------------------------------------------

/// The noise of a plane: the starlet estimate of starlet.h on a band of rows in its middle of at
/// most 2^22 samples (at least 32 rows), over the samples the range keeps; 0 without any.
[[nodiscard]] double band_noise(std::span<const float> plane, PlaneSize size,
                                const UsableRange& range, const ExecutionContext& context);

} // namespace starbench::detail
