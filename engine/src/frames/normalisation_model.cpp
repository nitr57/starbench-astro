// SPDX-License-Identifier: GPL-3.0-or-later

// The steps of local normalisation (frames/normalisation_model.h).

#include "frames/normalisation_model.h"

#include "multiscale/noise_estimate.h"
#include "process/parallel.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace starbench::detail {

namespace {

constexpr std::array<std::size_t, 17> scales{32,  48,   64,   96,   128,  192,  256,  384, 512,
                                             768, 1024, 1536, 2048, 3072, 4096, 6144, 8192};

/// The median of values (reordered): the middle one, or the mean of the two middle ones.
double median_of(std::span<double> values) {
    const std::size_t n = values.size();
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(n / 2);
    std::nth_element(values.begin(), middle, values.end());
    if (n % 2 == 1) {
        return *middle;
    }
    const double upper = *middle;
    const double lower = *std::max_element(values.begin(), middle);
    return 0.5 * (lower + upper);
}

/// The value of a line of n values at position i by the point-symmetric rule: beyond the first
/// value v(-k) = 2 v(0) - v(k), beyond the last v(n - 1 + k) = 2 v(n - 1) - v(n - 1 - k).
double odd_extension(std::span<const double> line, std::ptrdiff_t i) {
    const auto n = static_cast<std::ptrdiff_t>(line.size());
    if (n < 2) {
        // One value extends as itself; a line without values has nothing to extend.
        return n == 1 ? line[0] : 0.0;
    }
    if (i < 0) {
        return 2.0 * line[0] - odd_extension(line, -i);
    }
    if (i >= n) {
        return 2.0 * line[static_cast<std::size_t>(n - 1)] - odd_extension(line, 2 * (n - 1) - i);
    }
    return line[static_cast<std::size_t>(i)];
}

/// The value of a grid at node (x, y), extended beyond its edges by the point-symmetric rule:
/// first across the rows, then along each row.
double odd_grid_value(std::span<const double> values, std::size_t columns, std::size_t rows,
                      std::ptrdiff_t x, std::ptrdiff_t y) {
    const auto n = static_cast<std::ptrdiff_t>(rows);
    if (n > 1 && y < 0) {
        return 2.0 * odd_grid_value(values, columns, rows, x, 0) -
               odd_grid_value(values, columns, rows, x, -y);
    }
    if (n > 1 && y >= n) {
        return 2.0 * odd_grid_value(values, columns, rows, x, n - 1) -
               odd_grid_value(values, columns, rows, x, 2 * (n - 1) - y);
    }
    const std::size_t row = n > 1 ? static_cast<std::size_t>(y) : 0;
    return odd_extension(values.subspan(row * columns, columns), x);
}

/// The cubic B-spline's weights at fraction t of the way from tap 1 to tap 2.
std::array<double, 4> cubic_weights(double t) {
    const double s = 1.0 - t;
    const double t2 = t * t;
    const double t3 = t2 * t;
    return {s * s * s / 6.0, (3.0 * t3 - 6.0 * t2 + 4.0) / 6.0,
            (-3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0) / 6.0, t3 / 6.0};
}

} // namespace

std::span<const std::size_t> normalisation_scales() { return scales; }

std::size_t snap_normalisation_scale(double requested) {
    if (!(requested > static_cast<double>(scales.front()))) {
        return scales.front();
    }
    std::size_t best = scales.front();
    double nearest = std::numeric_limits<double>::infinity();
    for (const std::size_t scale : scales) {
        const double distance = std::abs(static_cast<double>(scale) - requested);
        if (distance < nearest) {
            nearest = distance;
            best = scale;
        }
    }
    return best;
}

std::size_t median_layers(std::size_t samples_per_scale) {
    std::size_t layers = 0;
    while ((std::size_t{2} << layers) + 1 <= samples_per_scale + 1) {
        ++layers;
    }
    return layers;
}

CellGrid CellGrid::with_spacing(std::size_t width, std::size_t height, double spacing) {
    CellGrid grid;
    grid.width = width;
    grid.height = height;
    const auto count = [&](std::size_t length) {
        return std::max<std::size_t>(
            1, static_cast<std::size_t>(std::ceil(static_cast<double>(length) / spacing)));
    };
    grid.columns = std::min(count(width), std::max<std::size_t>(width, 1));
    grid.rows = std::min(count(height), std::max<std::size_t>(height, 1));
    return grid;
}

CellValues cell_medians(std::span<const float> plane, const CellGrid& grid,
                        const UsableRange& range, std::span<const std::uint8_t> excluded,
                        double least_share, const ExecutionContext& context) {
    CellValues cells;
    cells.grid = grid;
    cells.values.assign(grid.count(), 0.0);
    cells.valid.assign(grid.count(), 0);
    parallel_for(grid.rows, 1, context, [&](std::size_t begin, std::size_t end) {
        std::vector<std::vector<double>> samples(grid.columns);
        for (std::size_t row = begin; row < end; ++row) {
            for (auto& column : samples) {
                column.clear();
            }
            const std::size_t y0 = grid.first_y(row);
            const std::size_t y1 = grid.first_y(row + 1);
            for (std::size_t y = y0; y < y1; ++y) {
                for (std::size_t column = 0; column < grid.columns; ++column) {
                    std::vector<double>& into = samples[column];
                    const std::size_t x1 = grid.first_x(column + 1);
                    for (std::size_t x = grid.first_x(column); x < x1; ++x) {
                        const std::size_t index = y * grid.width + x;
                        if (range.keeps(plane[index]) &&
                            (excluded.empty() || excluded[index] == 0)) {
                            into.push_back(static_cast<double>(plane[index]));
                        }
                    }
                }
            }
            for (std::size_t column = 0; column < grid.columns; ++column) {
                const std::size_t pixels =
                    (y1 - y0) * (grid.first_x(column + 1) - grid.first_x(column));
                std::vector<double>& values = samples[column];
                const std::size_t cell = row * grid.columns + column;
                if (!values.empty() && static_cast<double>(values.size()) >=
                                           least_share * static_cast<double>(pixels)) {
                    cells.values[cell] = median_of(values);
                    cells.valid[cell] = 1;
                }
            }
        }
    });
    return cells;
}

bool fill_cells(CellValues& cells) {
    if (std::none_of(cells.valid.begin(), cells.valid.end(),
                     [](std::uint8_t valid) { return valid != 0; })) {
        return false;
    }
    const std::size_t columns = cells.grid.columns;
    const std::size_t rows = cells.grid.rows;
    while (std::any_of(cells.valid.begin(), cells.valid.end(),
                       [](std::uint8_t valid) { return valid == 0; })) {
        std::vector<double> values = cells.values;
        std::vector<std::uint8_t> valid = cells.valid;
        for (std::size_t row = 0; row < rows; ++row) {
            for (std::size_t column = 0; column < columns; ++column) {
                const std::size_t cell = row * columns + column;
                if (cells.valid[cell] != 0) {
                    continue;
                }
                double sum = 0.0;
                std::size_t count = 0;
                for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
                    for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
                        const auto r = static_cast<std::ptrdiff_t>(row) + dy;
                        const auto c = static_cast<std::ptrdiff_t>(column) + dx;
                        if ((dx == 0 && dy == 0) || r < 0 || c < 0 ||
                            r >= static_cast<std::ptrdiff_t>(rows) ||
                            c >= static_cast<std::ptrdiff_t>(columns)) {
                            continue;
                        }
                        const std::size_t other =
                            static_cast<std::size_t>(r) * columns + static_cast<std::size_t>(c);
                        if (cells.valid[other] != 0) {
                            sum += cells.values[other];
                            ++count;
                        }
                    }
                }
                if (count > 0) {
                    values[cell] = sum / static_cast<double>(count);
                    valid[cell] = 1;
                }
            }
        }
        cells.values = std::move(values);
        cells.valid = std::move(valid);
    }
    return true;
}

std::vector<std::uint8_t> outlier_mask(const OutlierPlanes& planes, const OutlierTest& test,
                                       const UsableRange& range, std::size_t& outliers,
                                       const ExecutionContext& context) {
    const std::size_t width = planes.size.width;
    const std::size_t height = planes.size.height;
    std::vector<std::uint8_t> mask(planes.size.count(), 0);
    std::atomic<std::size_t> total{0};
    const double frame_limit = test.frame_threshold * planes.frame_noise;
    const double reference_limit = test.reference_threshold * planes.reference_noise;
    const auto radius = static_cast<std::ptrdiff_t>(test.hot_pixel_radius);
    constexpr std::size_t rows_per_block = 16;
    parallel_for(height, rows_per_block, context, [&](std::size_t begin, std::size_t end) {
        std::vector<double> window;
        std::size_t found = 0;
        for (std::size_t y = begin; y < end; ++y) {
            const std::size_t cell_row = planes.cells.row_of(y) * planes.cells.columns;
            for (std::size_t x = 0; x < width; ++x) {
                const std::size_t index = y * width + x;
                const float sample = planes.frame[index];
                if (!range.keeps(sample)) {
                    continue;
                }
                const std::size_t cell = cell_row + planes.cells.column_of(x);
                const double background = planes.frame_background[cell];
                if (!(static_cast<double>(sample) - background > frame_limit)) {
                    continue;
                }
                const float reference = planes.reference[index];
                if (std::isfinite(reference) &&
                    !(static_cast<double>(reference) - planes.reference_background[cell] <
                      reference_limit)) {
                    continue;
                }
                if (radius > 0) {
                    window.clear();
                    const auto cx = static_cast<std::ptrdiff_t>(x);
                    const auto cy = static_cast<std::ptrdiff_t>(y);
                    for (std::ptrdiff_t wy = std::max<std::ptrdiff_t>(cy - radius, 0);
                         wy <= std::min<std::ptrdiff_t>(cy + radius,
                                                        static_cast<std::ptrdiff_t>(height) - 1);
                         ++wy) {
                        for (std::ptrdiff_t wx = std::max<std::ptrdiff_t>(cx - radius, 0);
                             wx <= std::min<std::ptrdiff_t>(cx + radius,
                                                            static_cast<std::ptrdiff_t>(width) - 1);
                             ++wx) {
                            const float value = planes.frame[static_cast<std::size_t>(wy) * width +
                                                             static_cast<std::size_t>(wx)];
                            if (range.keeps(value)) {
                                window.push_back(static_cast<double>(value));
                            }
                        }
                    }
                    if (!(median_of(window) - background > frame_limit)) {
                        continue;
                    }
                }
                mask[index] = 1;
                ++found;
            }
        }
        total.fetch_add(found, std::memory_order_relaxed);
    });
    outliers = total.load();
    return mask;
}

CellValues gather_nodes(const CellValues& fine, const CellGrid& nodes) {
    CellValues result;
    result.grid = nodes;
    result.values.assign(nodes.count(), 0.0);
    result.valid.assign(nodes.count(), 0);
    if (fine.grid == nodes) {
        result.values = fine.values;
        result.valid = fine.valid;
        return result;
    }
    std::vector<std::vector<double>> members(nodes.count());
    const CellGrid& f = fine.grid;
    for (std::size_t row = 0; row < f.rows; ++row) {
        // The node row of the fine cell's centre, (row + 0.5) height / f.rows.
        const std::size_t node_row =
            std::min(nodes.rows - 1, (2 * row + 1) * nodes.rows / (2 * f.rows));
        for (std::size_t column = 0; column < f.columns; ++column) {
            const std::size_t node_column =
                std::min(nodes.columns - 1, (2 * column + 1) * nodes.columns / (2 * f.columns));
            members[node_row * nodes.columns + node_column].push_back(
                fine.values[row * f.columns + column]);
        }
    }
    for (std::size_t node = 0; node < nodes.count(); ++node) {
        if (!members[node].empty()) {
            result.values[node] = median_of(members[node]);
            result.valid[node] = 1;
        }
    }
    return result;
}

GridPlane robust_plane(std::span<const double> values, std::size_t columns, std::size_t rows) {
    std::vector<std::uint8_t> used(values.size(), 1);
    GridPlane plane;
    const bool across = columns > 1;
    const bool down = rows > 1;
    for (int round = 0; round < plane_fit_rounds; ++round) {
        // The normal equations of a + b u + c v, in double precision, in the order of the nodes.
        std::array<std::array<double, 3>, 3> m{};
        std::array<double, 3> r{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (used[i] == 0) {
                continue;
            }
            const std::array<double, 3> basis{1.0, across ? static_cast<double>(i % columns) : 0.0,
                                              down ? static_cast<double>(i / columns) : 0.0};
            for (std::size_t p = 0; p < 3; ++p) {
                for (std::size_t q = 0; q < 3; ++q) {
                    m[p][q] += basis[p] * basis[q];
                }
                r[p] += basis[p] * values[i];
            }
        }
        // Unused slopes are fixed at 0.
        if (!across) {
            m[1] = {0.0, 1.0, 0.0};
            m[0][1] = m[2][1] = 0.0;
            r[1] = 0.0;
        }
        if (!down) {
            m[2] = {0.0, 0.0, 1.0};
            m[0][2] = m[1][2] = 0.0;
            r[2] = 0.0;
        }
        const auto determinant = [](const std::array<std::array<double, 3>, 3>& a) {
            return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
                   a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
                   a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
        };
        const double d = determinant(m);
        if (!(std::abs(d) > 0.0)) {
            break;
        }
        std::array<double, 3> solution{};
        for (std::size_t k = 0; k < 3; ++k) {
            auto replaced = m;
            for (std::size_t p = 0; p < 3; ++p) {
                replaced[p][k] = r[p];
            }
            solution[k] = determinant(replaced) / d;
        }
        plane = {solution[0], solution[1], solution[2]};
        // The residuals of all values, and those beyond the limit left out of the next round.
        std::vector<double> residuals;
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (used[i] != 0) {
                residuals.push_back(
                    std::abs(values[i] - plane.at(static_cast<double>(i % columns),
                                                  static_cast<double>(i / columns))));
            }
        }
        const double width = 1.4826 * median_of(residuals);
        if (!(width > 0.0)) {
            break;
        }
        bool changed = false;
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double residual =
                std::abs(values[i] - plane.at(static_cast<double>(i % columns),
                                              static_cast<double>(i / columns)));
            const std::uint8_t keep = residual <= plane_fit_clip * width ? 1 : 0;
            changed = changed || keep != used[i];
            used[i] = keep;
        }
        if (!changed) {
            break;
        }
    }
    if (!across) {
        plane.b = 0.0;
    }
    if (!down) {
        plane.c = 0.0;
    }
    return plane;
}

std::vector<double> median_filter_grid(std::span<const double> values, std::size_t columns,
                                       std::size_t rows, std::size_t radius) {
    std::vector<double> result(values.size());
    std::vector<double> window;
    const auto r = static_cast<std::ptrdiff_t>(radius);
    for (std::size_t row = 0; row < rows; ++row) {
        for (std::size_t column = 0; column < columns; ++column) {
            window.clear();
            for (std::ptrdiff_t dy = -r; dy <= r; ++dy) {
                const std::ptrdiff_t y = static_cast<std::ptrdiff_t>(row) + dy;
                for (std::ptrdiff_t dx = -r; dx <= r; ++dx) {
                    const std::ptrdiff_t x = static_cast<std::ptrdiff_t>(column) + dx;
                    window.push_back(odd_grid_value(values, columns, rows, x, y));
                }
            }
            result[row * columns + column] = median_of(window);
        }
    }
    return result;
}

std::vector<double> multiscale_median_background(std::span<const double> values,
                                                 std::size_t columns, std::size_t rows,
                                                 std::size_t layers) {
    const GridPlane plane = robust_plane(values, columns, rows);
    std::vector<double> residual(values.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        residual[i] = values[i] -
                      plane.at(static_cast<double>(i % columns), static_cast<double>(i / columns));
    }
    for (std::size_t layer = 0; layer < layers; ++layer) {
        residual = median_filter_grid(residual, columns, rows, std::size_t{1} << layer);
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        residual[i] += plane.at(static_cast<double>(i % columns), static_cast<double>(i / columns));
    }
    return residual;
}

std::vector<double> offset_nodes(std::span<const double> reference, std::span<const double> frame,
                                 std::span<const double> node_scales) {
    std::vector<double> offsets(reference.size());
    for (std::size_t i = 0; i < reference.size(); ++i) {
        offsets[i] = reference[i] - node_scales[i] * frame[i];
    }
    return offsets;
}

std::vector<double> natural_spline_coefficients(std::span<const double> samples) {
    const std::size_t n = samples.size();
    std::vector<double> c(samples.begin(), samples.end());
    if (n < 3) {
        return c;
    }
    // The interior equations c_{k-1} + 4 c_k + c_{k+1} = 6 g_k for k = 1 .. n - 2, with c_0 and
    // c_{n-1} known, by the Thomas algorithm.
    const std::size_t m = n - 2;
    std::vector<double> upper(m);
    std::vector<double> right(m);
    for (std::size_t i = 0; i < m; ++i) {
        double rhs = 6.0 * samples[i + 1];
        if (i == 0) {
            rhs -= samples[0];
        }
        if (i == m - 1) {
            rhs -= samples[n - 1];
        }
        const double diagonal = 4.0 - (i > 0 ? upper[i - 1] : 0.0);
        upper[i] = 1.0 / diagonal;
        right[i] = (rhs - (i > 0 ? right[i - 1] : 0.0)) / diagonal;
    }
    c[m] = right[m - 1];
    for (std::size_t i = m - 1; i-- > 0;) {
        c[i + 1] = right[i] - upper[i] * c[i + 2];
    }
    return c;
}

BSplineSurface::BSplineSurface(std::span<const double> values, const CellGrid& grid) : grid_(grid) {
    const std::size_t columns = grid.columns;
    const std::size_t rows = grid.rows;
    if (columns == 0 || rows == 0) {
        throw std::invalid_argument("BSplineSurface: a grid without cells");
    }
    if (values.size() != grid.count()) {
        throw std::invalid_argument("BSplineSurface: one value per cell");
    }
    // The coefficients along the rows, then along the columns.
    std::vector<double> along(values.size());
    for (std::size_t row = 0; row < rows; ++row) {
        const std::vector<double> line =
            natural_spline_coefficients(values.subspan(row * columns, columns));
        std::copy(line.begin(), line.end(),
                  along.begin() + static_cast<std::ptrdiff_t>(row * columns));
    }
    std::vector<double> both(values.size());
    std::vector<double> column_values(rows);
    for (std::size_t column = 0; column < columns; ++column) {
        for (std::size_t row = 0; row < rows; ++row) {
            column_values[row] = along[row * columns + column];
        }
        const std::vector<double> line = natural_spline_coefficients(column_values);
        for (std::size_t row = 0; row < rows; ++row) {
            both[row * columns + column] = line[row];
        }
    }
    // Extended by two on each side, point-symmetrically: first along the rows, then the columns.
    const std::size_t wide = columns + 4;
    std::vector<double> rows_extended(rows * wide);
    for (std::size_t row = 0; row < rows; ++row) {
        const std::span<const double> line(both.data() + row * columns, columns);
        for (std::size_t i = 0; i < wide; ++i) {
            rows_extended[row * wide + i] = odd_extension(line, static_cast<std::ptrdiff_t>(i) - 2);
        }
    }
    coefficients_.assign((rows + 4) * wide, 0.0);
    for (std::size_t i = 0; i < wide; ++i) {
        for (std::size_t row = 0; row < rows; ++row) {
            column_values[row] = rows_extended[row * wide + i];
        }
        for (std::size_t j = 0; j < rows + 4; ++j) {
            coefficients_[j * wide + i] =
                odd_extension(column_values, static_cast<std::ptrdiff_t>(j) - 2);
        }
    }
}

BSplineSurface::Taps BSplineSurface::taps(double position, double spacing) {
    // In node units, node k at the centre of cell k; tap 0 is node floor(u) - 1, which is
    // coefficient floor(u) + 1 of the extended line.
    const double u = position / spacing - 0.5;
    const double whole = std::floor(u);
    Taps result;
    result.first = static_cast<std::ptrdiff_t>(whole) + 1;
    result.weights = cubic_weights(u - whole);
    return result;
}

BSplineSurface::Taps BSplineSurface::column_taps(std::size_t x) const {
    Taps result = taps(static_cast<double>(x) + 0.5, grid_.spacing_x());
    result.first =
        std::clamp<std::ptrdiff_t>(result.first, 0, static_cast<std::ptrdiff_t>(grid_.columns));
    return result;
}

BSplineSurface::Taps BSplineSurface::row_taps(std::size_t y) const {
    Taps result = taps(static_cast<double>(y) + 0.5, grid_.spacing_y());
    result.first =
        std::clamp<std::ptrdiff_t>(result.first, 0, static_cast<std::ptrdiff_t>(grid_.rows));
    return result;
}

void BSplineSurface::row_coefficients(const Taps& row, std::span<double> out) const {
    const std::size_t wide = grid_.columns + 4;
    const auto first = static_cast<std::size_t>(row.first);
    for (std::size_t i = 0; i < wide; ++i) {
        out[i] = row.weights[0] * coefficients_[first * wide + i] +
                 row.weights[1] * coefficients_[(first + 1) * wide + i] +
                 row.weights[2] * coefficients_[(first + 2) * wide + i] +
                 row.weights[3] * coefficients_[(first + 3) * wide + i];
    }
}

double BSplineSurface::at(double x, double y) const {
    Taps column = taps(x, grid_.spacing_x());
    Taps row = taps(y, grid_.spacing_y());
    column.first =
        std::clamp<std::ptrdiff_t>(column.first, 0, static_cast<std::ptrdiff_t>(grid_.columns));
    row.first = std::clamp<std::ptrdiff_t>(row.first, 0, static_cast<std::ptrdiff_t>(grid_.rows));
    std::vector<double> line(row_length());
    row_coefficients(row, line);
    return evaluate(line, column);
}

ChauvenetMean robust_chauvenet_mean(std::span<const double> values, double limit) {
    ChauvenetMean result;
    const std::size_t n = values.size();
    result.keep.assign(n, 1);
    std::vector<double> scratch;
    const auto kept_values = [&] {
        scratch.clear();
        for (std::size_t i = 0; i < n; ++i) {
            if (result.keep[i] != 0) {
                scratch.push_back(values[i]);
            }
        }
        return scratch.size();
    };
    for (int estimators = 0; estimators < 2; ++estimators) {
        while (true) {
            const std::size_t count = kept_values();
            if (count < 3) {
                break;
            }
            double centre = 0.0;
            double width = 0.0;
            if (estimators == 0) {
                centre = median_of(scratch);
                for (double& value : scratch) {
                    value = std::abs(value - centre);
                }
                // The 68.27th percentile of the deviations, the order statistic of that rank as it
                // is (see robust_chauvenet_mean in the header).
                const auto rank = std::min<std::size_t>(
                    count - 1,
                    static_cast<std::size_t>(std::ceil(0.6827 * static_cast<double>(count))) - 1);
                std::nth_element(scratch.begin(),
                                 scratch.begin() + static_cast<std::ptrdiff_t>(rank),
                                 scratch.end());
                width = scratch[rank];
            } else {
                double sum = 0.0;
                for (const double value : scratch) {
                    sum += value;
                }
                centre = sum / static_cast<double>(count);
                double squares = 0.0;
                for (const double value : scratch) {
                    squares += (value - centre) * (value - centre);
                }
                width = std::sqrt(squares / static_cast<double>(count - 1));
            }
            if (!(width > 0.0)) {
                break;
            }
            const auto fails = [&](double value) {
                const double z = std::abs(value - centre) / (width * std::numbers::sqrt2);
                return static_cast<double>(count) * std::erfc(z) < limit;
            };
            if (count > chauvenet_bulk_samples) {
                bool rejected = false;
                for (std::size_t i = 0; i < n; ++i) {
                    if (result.keep[i] != 0 && fails(values[i])) {
                        result.keep[i] = 0;
                        rejected = true;
                    }
                }
                if (!rejected) {
                    break;
                }
                continue;
            }
            std::size_t furthest = n;
            double distance = -1.0;
            for (std::size_t i = 0; i < n; ++i) {
                if (result.keep[i] != 0 && std::abs(values[i] - centre) > distance) {
                    distance = std::abs(values[i] - centre);
                    furthest = i;
                }
            }
            if (furthest == n || !fails(values[furthest])) {
                break;
            }
            result.keep[furthest] = 0;
        }
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (result.keep[i] != 0) {
            sum += values[i];
            ++result.kept;
        }
    }
    result.mean = result.kept > 0 ? sum / static_cast<double>(result.kept)
                                  : std::numeric_limits<double>::quiet_NaN();
    return result;
}

double plane_significance_limit(std::size_t kept) {
    if (kept <= 3) {
        return std::numeric_limits<double>::infinity();
    }
    const auto m = static_cast<double>(kept - 3);
    return m * std::expm1(-2.0 / m * std::log(plane_false_alarm));
}

bool scale_plane_applies(const ScalePlane& plane, std::size_t least_stars, std::size_t width,
                         std::size_t height, std::array<double, 2> limits) {
    if (!plane.fitted || plane.kept < std::max(least_stars, least_plane_stars)) {
        return false;
    }
    if (!(plane.spread_x >= least_plane_spread) || !(plane.spread_y >= least_plane_spread) ||
        !(plane.corner_leverage <= most_corner_leverage)) {
        return false;
    }
    if (!(plane.significance >= plane_significance_limit(plane.kept))) {
        return false;
    }
    const double change = (std::abs(plane.slope_x) * static_cast<double>(width) +
                           std::abs(plane.slope_y) * static_cast<double>(height)) /
                          plane.centre;
    if (!(change >= least_plane_change)) {
        return false;
    }
    const double half_x = 0.5 * static_cast<double>(width);
    const double half_y = 0.5 * static_cast<double>(height);
    for (const double sx : {-half_x, half_x}) {
        for (const double sy : {-half_y, half_y}) {
            const double k = plane.centre + plane.slope_x * sx + plane.slope_y * sy;
            if (!(k >= limits[0] && k <= limits[1])) {
                return false;
            }
        }
    }
    return true;
}

namespace {

/// The inverse of a symmetric 3 x 3 matrix by its cofactors; nothing if it is singular.
std::optional<std::array<std::array<double, 3>, 3>>
inverse3(const std::array<std::array<double, 3>, 3>& m) {
    std::array<std::array<double, 3>, 3> cofactors{};
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t j = 0; j < 3; ++j) {
            const std::size_t i1 = (i + 1) % 3;
            const std::size_t i2 = (i + 2) % 3;
            const std::size_t j1 = (j + 1) % 3;
            const std::size_t j2 = (j + 2) % 3;
            cofactors[j][i] = m[i1][j1] * m[i2][j2] - m[i1][j2] * m[i2][j1];
        }
    }
    const double determinant =
        m[0][0] * cofactors[0][0] + m[0][1] * cofactors[1][0] + m[0][2] * cofactors[2][0];
    if (!(std::abs(determinant) > 0.0) || !std::isfinite(determinant)) {
        return std::nullopt;
    }
    for (auto& row : cofactors) {
        for (double& value : row) {
            value /= determinant;
        }
    }
    return cofactors;
}

} // namespace

ScalePlane robust_chauvenet_plane(std::span<const StarRatio> given, std::size_t width,
                                  std::size_t height, double limit) {
    ScalePlane result;
    // Ratios or positions that are not finite say nothing about the plane.
    const auto finite = [](const StarRatio& ratio) {
        return std::isfinite(ratio.x) && std::isfinite(ratio.y) && std::isfinite(ratio.value);
    };
    std::vector<StarRatio> finite_ratios;
    std::span<const StarRatio> ratios = given;
    if (!std::all_of(given.begin(), given.end(), finite)) {
        std::copy_if(given.begin(), given.end(), std::back_inserter(finite_ratios), finite);
        ratios = finite_ratios;
    }
    const std::size_t n = ratios.size();
    if (n < 4 || width == 0 || height == 0) {
        return result;
    }
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    // Positions as shares of the frame from its centre (-0.5 to 0.5), which keeps the normal
    // equations well conditioned.
    std::vector<std::array<double, 3>> basis(n);
    for (std::size_t i = 0; i < n; ++i) {
        basis[i] = {1.0, ratios[i].x / w - 0.5, ratios[i].y / h - 0.5};
    }
    std::vector<std::uint8_t> keep(n, 1);
    std::array<double, 3> c{};
    std::array<std::array<double, 3>, 3> inverse{};
    // The least-squares plane of the kept ratios; false if they fix none: fewer than four, or
    // positions on one line (the smallest eigenvalue of their covariance, from the sums of the
    // normal matrix, below least_plane_line_spread squared).
    const auto fit = [&] {
        std::array<std::array<double, 3>, 3> m{};
        std::array<double, 3> r{};
        std::size_t count = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (keep[i] == 0) {
                continue;
            }
            ++count;
            for (std::size_t p = 0; p < 3; ++p) {
                for (std::size_t q = 0; q < 3; ++q) {
                    m[p][q] += basis[i][p] * basis[i][q];
                }
                r[p] += basis[i][p] * ratios[i].value;
            }
        }
        if (count < 4) {
            return false;
        }
        const auto share = 1.0 / static_cast<double>(count);
        const double mean_u = m[0][1] * share;
        const double mean_v = m[0][2] * share;
        const double var_u = m[1][1] * share - mean_u * mean_u;
        const double var_v = m[2][2] * share - mean_v * mean_v;
        const double cov_uv = m[1][2] * share - mean_u * mean_v;
        const double least_variance =
            0.5 * (var_u + var_v) - std::hypot(0.5 * (var_u - var_v), cov_uv);
        if (!(least_variance >= least_plane_line_spread * least_plane_line_spread)) {
            return false;
        }
        const auto inverted = inverse3(m);
        if (!inverted) {
            return false;
        }
        inverse = *inverted;
        for (std::size_t p = 0; p < 3; ++p) {
            c[p] = inverse[p][0] * r[0] + inverse[p][1] * r[1] + inverse[p][2] * r[2];
        }
        return true;
    };
    const auto residual = [&](std::size_t i) {
        return ratios[i].value - (c[0] + c[1] * basis[i][1] + c[2] * basis[i][2]);
    };
    if (!fit()) {
        return result;
    }
    // Robust Chauvenet rejection as robust_chauvenet_mean, on the residuals of the plane, which
    // is fitted again after every rejection.
    std::vector<double> scratch;
    for (int estimators = 0; estimators < 2; ++estimators) {
        while (true) {
            scratch.clear();
            for (std::size_t i = 0; i < n; ++i) {
                if (keep[i] != 0) {
                    scratch.push_back(residual(i));
                }
            }
            const std::size_t count = scratch.size();
            if (count < 4) {
                break;
            }
            double centre = 0.0;
            double spread = 0.0;
            if (estimators == 0) {
                centre = median_of(scratch);
                for (double& value : scratch) {
                    value = std::abs(value - centre);
                }
                const auto rank = std::min<std::size_t>(
                    count - 1,
                    static_cast<std::size_t>(std::ceil(0.6827 * static_cast<double>(count))) - 1);
                std::nth_element(scratch.begin(),
                                 scratch.begin() + static_cast<std::ptrdiff_t>(rank),
                                 scratch.end());
                spread = scratch[rank];
            } else {
                double sum = 0.0;
                for (const double value : scratch) {
                    sum += value;
                }
                centre = sum / static_cast<double>(count);
                double squares = 0.0;
                for (const double value : scratch) {
                    squares += (value - centre) * (value - centre);
                }
                spread = std::sqrt(squares / static_cast<double>(count - 1));
            }
            if (!(spread > 0.0)) {
                break;
            }
            const auto fails = [&](double value) {
                const double z = std::abs(value - centre) / (spread * std::numbers::sqrt2);
                return static_cast<double>(count) * std::erfc(z) < limit;
            };
            bool rejected = false;
            if (count > chauvenet_bulk_samples) {
                for (std::size_t i = 0; i < n; ++i) {
                    if (keep[i] != 0 && fails(residual(i))) {
                        keep[i] = 0;
                        rejected = true;
                    }
                }
            } else {
                std::size_t furthest = n;
                double distance = -1.0;
                for (std::size_t i = 0; i < n; ++i) {
                    if (keep[i] != 0 && std::abs(residual(i) - centre) > distance) {
                        distance = std::abs(residual(i) - centre);
                        furthest = i;
                    }
                }
                if (furthest != n && fails(residual(furthest))) {
                    keep[furthest] = 0;
                    rejected = true;
                }
            }
            if (!rejected) {
                break;
            }
            if (!fit()) {
                return result;
            }
        }
    }
    // The kept stars: their residual variance, the slopes' covariance and the spread of their
    // positions.
    double squares = 0.0;
    double sum_u = 0.0;
    double sum_v = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (keep[i] != 0) {
            const double r = residual(i);
            squares += r * r;
            sum_u += basis[i][1];
            sum_v += basis[i][2];
            ++result.kept;
        }
    }
    const auto kept = static_cast<double>(result.kept);
    double spread_u = 0.0;
    double spread_v = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (keep[i] != 0) {
            spread_u += (basis[i][1] - sum_u / kept) * (basis[i][1] - sum_u / kept);
            spread_v += (basis[i][2] - sum_v / kept) * (basis[i][2] - sum_v / kept);
        }
    }
    result.spread_x = std::sqrt(spread_u / kept);
    result.spread_y = std::sqrt(spread_v / kept);
    // The variance: that of the kept residuals, at least the square of the robust width of all.
    scratch.clear();
    for (std::size_t i = 0; i < n; ++i) {
        scratch.push_back(residual(i));
    }
    const double middle = median_of(scratch);
    for (double& value : scratch) {
        value = std::abs(value - middle);
    }
    const auto rank = std::min<std::size_t>(
        n - 1, static_cast<std::size_t>(std::ceil(0.6827 * static_cast<double>(n))) - 1);
    std::nth_element(scratch.begin(), scratch.begin() + static_cast<std::ptrdiff_t>(rank),
                     scratch.end());
    const double width_all = scratch[rank];
    const double variance =
        result.kept > 3 ? std::max(squares / (kept - 3.0), width_all * width_all) : 0.0;
    // The 2 x 2 block of the slopes in (X^T X)^-1 and its inverse: chi-square = s^T C^-1 s with
    // C = variance times that block. The block is (kept S)^-1 for the covariance S of the
    // positions, positive definite where they do not lie on one line; a determinant that the
    // arithmetic makes 0 or less leaves no plane.
    const double a = inverse[1][1];
    const double b = inverse[1][2];
    const double d = inverse[2][2];
    const double determinant = a * d - b * b;
    if (!(determinant > 0.0) || !std::isfinite(determinant)) {
        return ScalePlane{};
    }
    if (variance > 0.0) {
        result.significance =
            (d * c[1] * c[1] - 2.0 * b * c[1] * c[2] + a * c[2] * c[2]) / (determinant * variance);
    } else {
        // The plane passes through every kept ratio: as significant as the slopes are not 0.
        result.significance =
            c[1] != 0.0 || c[2] != 0.0 ? std::numeric_limits<double>::infinity() : 0.0;
    }
    // The leverage of the corners: for a point p, [1 p] (X^T X)^-1 [1 p]^T is (1 + (p - c)^T
    // S^-1 (p - c)) / kept.
    for (const double u : {-0.5, 0.5}) {
        for (const double v : {-0.5, 0.5}) {
            const double at = inverse[0][0] + 2.0 * (inverse[0][1] * u + inverse[0][2] * v) +
                              inverse[1][1] * u * u + 2.0 * inverse[1][2] * u * v +
                              inverse[2][2] * v * v;
            result.corner_leverage = std::max(result.corner_leverage, kept * at - 1.0);
        }
    }
    result.centre = c[0];
    result.slope_x = c[1] / w;
    result.slope_y = c[2] / h;
    result.fitted = true;
    return result;
}

MeasuredScale measure_brightness_scale(std::span<const StarRatio> ratios, std::size_t least_stars,
                                       double limit, std::size_t width, std::size_t height) {
    MeasuredScale scale;
    // The plane where the ratios change across the frame.
    const ScalePlane plane = robust_chauvenet_plane(ratios, width, height, limit);
    if (scale_plane_applies(plane, least_stars, width, height,
                            {least_brightness, most_brightness})) {
        scale.value = plane.centre;
        scale.slope_x = plane.slope_x;
        scale.slope_y = plane.slope_y;
        scale.stars = plane.kept;
        return scale;
    }
    // The mean otherwise.
    std::vector<double> values(ratios.size());
    std::transform(ratios.begin(), ratios.end(), values.begin(),
                   [](const StarRatio& ratio) { return ratio.value; });
    const ChauvenetMean mean = robust_chauvenet_mean(values, limit);
    if (mean.kept < least_stars) {
        scale.problem = "only " + std::to_string(mean.kept) +
                        " star ratio(s) remain after the rejection, fewer than " +
                        std::to_string(least_stars);
        return scale;
    }
    if (!(mean.mean >= least_brightness && mean.mean <= most_brightness)) {
        scale.problem = "the scale " + shortest_real_text(mean.mean) + " lies outside 0.05 to 20";
        return scale;
    }
    scale.value = mean.mean;
    scale.stars = mean.kept;
    return scale;
}

double band_noise(std::span<const float> plane, PlaneSize size, const UsableRange& range,
                  const ExecutionContext& context) {
    constexpr std::size_t noise_samples = std::size_t{1} << 22U;
    constexpr std::size_t least_rows = 32;
    const std::size_t rows = std::min(
        size.height, std::max(least_rows, noise_samples / std::max<std::size_t>(size.width, 1)));
    const std::size_t first = (size.height - rows) / 2;
    const std::span<const float> band = plane.subspan(first * size.width, rows * size.width);
    const PlaneSize band_size{.width = size.width, .height = rows};
    std::vector<std::uint8_t> usable(band.size());
    std::size_t kept = 0;
    for (std::size_t i = 0; i < band.size(); ++i) {
        usable[i] = range.keeps(band[i]) ? 1 : 0;
        kept += usable[i];
    }
    if (kept == 0) {
        return 0.0;
    }
    return noise_sigma(band, band_size, usable, context);
}

} // namespace starbench::detail
