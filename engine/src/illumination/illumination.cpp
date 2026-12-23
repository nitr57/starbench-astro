// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination (starbench/illumination.h): the measurement.
//
// 1. Cells. The image is divided into a grid of cells, options.cells along the longer side, and
//    the level of each cell is the clipped median of its samples, exactly as Gradient Removal
//    measures it (processes/background_cells.h; gradient_removal.cpp names the source). Cells
//    are at least 8 pixels wide (of one place of a colour filter array). Each channel, and each
//    place of the 2 x 2 cells of a colour filter array, is measured on its own; the cells of a
//    raw colour frame have even edges, so that each holds as many samples of each place. "All
//    together" is the mean of the parts, each over its median. In a stack, samples of exactly 0
//    are left out as missing ones are (an edge that no frame covered, filled with 0).
//
// 2. Smooth background. A surface through the cells that follows shapes larger than a quarter of
//    the longer side and passes under stars, galaxies and nebulae: the flexible surface of
//    Gradient Removal (processes/flexible_surface.h, whose comment names its source), weighted
//    asymmetrically as Gradient Removal weights it (steps 5 and 6 at the top of
//    processes/gradient_removal.cpp). It
//    gives the map (as per cent of its value at the image centre), the reference level of the
//    profiles, and the background New Image opens. For the error, keep the original estimate
//    wherever the middle cell has a level, even on an even grid: the scatter of the cells about
//    the surface times the square root of that cell's own weight in its smoothed value. A
//    missing cell has zero weight, so there we estimate the error differently by propagating
//    the scatter through smoothing and interpolation at the image centre. The error sets a
//    lower limit on the spacing of the map's contour lines.
//
// 3. Falloff. The model of illumination/illumination_fit.h fitted to the cells that are not
//    objects, with rejection; the figures and their standard errors follow from it.
//
// 4. An object over the centre. A large galaxy or nebula in the middle of the field falls off
//    towards the edges like a falloff of the optics, and its halo is too smooth for the
//    rejection. The falloff is not judged when a quarter or more of the cells within a third of
//    the half diagonal of the centre are without a level, objects or rejected; or when the cells
//    there stand above the model fitted to the cells beyond half the half diagonal by more than
//    1 % and 3 standard errors (a falloff of the optics is smooth: the outer cells predict the
//    centre within a fraction of a per cent on the flats and synthetic frames of the tests).
//    Flats hold no objects and are not tested.
//
// 5. Dust shadows. A finer grid (128 cells along the longer side, at least 8 pixels each) is
//    measured the same way, each cell over the smooth background (2) at its centre, less the
//    median of the cells within 7 cells around it, so that what is left is what is smaller than
//    a few cells. A shadow is a group of neighbouring cells below the limit, at least one of them
//    below twice the limit, the limit being 2.5 times the robust scatter of these ratios and at
//    least 0.15 %; at least 3 cells, filling at least 30 % of the box around them, at most 3 times
//    as long as wide, not touching the edge of the image, and at most a fifth of the longer side
//    across. Its depth is that of its deepest cell. The limits were set on synthetic flats with
//    rings of 0.5 to 3 % and on real master flats (see
//    docs/developer/recorded-figures.md, "Illumination, halos and dark structures").
//
// 6. A patch brighter than the model. The median of (level / model - 1) over the cells of each
//    of the 3 x 3 tiles that are not objects; an outer tile more than 1 % and 4 standard errors
//    above is named, and so is one where the fit left out 15 % or more of the cells as too
//    bright and their median lies that far above. The fits are then repeated without it.
//
// 7. The correction test (starbench/illumination.h): the cells of the flat are measured on the
//    same grid, and the corrected image's cells are fitted against them (illumination_fit.h).
//    With an object over the centre, the cells within half the half diagonal are left out. The
//    flat's dust shadows (5) are looked for in the image: a group of the image's fine cells
//    within a shadow whose mean lies below or above its surroundings by more than 3 standard
//    errors and a third of the flat's depth.
//
// The cells are measured on the threads of the context, each cell from its samples alone; the
// fits run in one fixed order, so the report does not depend on the number of threads.

#include <starbench/illumination.h>

#include "illumination/illumination_fit.h"
#include "illumination/illumination_text.h"
#include "process/parallel.h"
#include "processes/background_cells.h"
#include "processes/flexible_surface.h"

#include <starbench/colour_filter_array.h>
#include <starbench/statistics.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench {

namespace {

using detail::median_value;

constexpr double nan = std::numeric_limits<double>::quiet_NaN();

/// The stiffness of the smooth background: a fraction of the longer side (as Stiffness in
/// Gradient Removal).
constexpr double background_stiffness = 0.25;
/// The weight of a cell taken for an object, the most reweighting rounds, and how far below its
/// surroundings a cell is left out too (as in Gradient Removal).
constexpr double object_weight = 0.001;
constexpr int most_background_rounds = 20;
constexpr double dark_factor = 2.0;

/// The zone of the centre, the share of its cells that may be without a level, and the outer
/// zone the centre is predicted from (in half diagonals).
constexpr double centre_zone = 1.0 / 3.0;
constexpr double covered_share = 0.25;
constexpr double outer_zone = 0.5;
constexpr double centre_excess = 0.01;

/// The fine grid of the dust shadows.
constexpr std::size_t dust_cells = 128;
constexpr std::size_t least_dust_cell = 8;
constexpr std::ptrdiff_t dust_window = 7;
constexpr double dust_widths = 2.5;
constexpr double least_dust_depth = 0.0015;
constexpr std::size_t least_dust_cells = 3;
constexpr double least_dust_fill = 0.3;
constexpr double most_dust_aspect = 3.0;
constexpr double most_dust_extent = 0.2;

/// The fewest pixels along a side of a cell of the coarse grid.
constexpr std::size_t least_cell_side = 8;

/// A brighter patch in a tile: at least this share and this many standard errors.
constexpr double least_excess = 0.01;
constexpr double excess_widths = 4.0;
/// The share of a tile's cells that the fit must leave out as too bright for them to count as a
/// brighter patch by themselves (a glow in one corner).
constexpr double least_bright_share = 0.15;

/// sqrt(pi / 2): the standard error of a median over that of a mean of normal values.
constexpr double median_error_factor = 1.2533;

/// Bins of the profiles.
constexpr std::size_t radial_bins = 20;
constexpr std::size_t diagonal_bins = 20;

/// How a part is taken from the image: a channel, or a place of the colour filter array of
/// channel 0.
struct PartSource {
    std::string name;
    std::size_t channel = 0;
    /// 0 to 3 (CfaPattern::place); -1 for every sample of the channel.
    int place = -1;
};

/// The geometry of the measurement.
struct Frame {
    std::size_t width = 0;
    std::size_t height = 0;
    double half_diagonal = 1.0;

    [[nodiscard]] double u(double x) const {
        return (x - 0.5 * static_cast<double>(width)) / half_diagonal;
    }
    [[nodiscard]] double v(double y) const {
        return (y - 0.5 * static_cast<double>(height)) / half_diagonal;
    }
};

std::vector<double> cell_centres(const std::vector<std::size_t>& edges) {
    std::vector<double> centres(edges.size() - 1);
    for (std::size_t i = 0; i < centres.size(); ++i) {
        centres[i] = 0.5 * static_cast<double>(edges[i] + edges[i + 1]);
    }
    return centres;
}

/// The grid: for a colour filter array, the grid of the half-size image with its edges doubled,
/// so that every cell starts on an even row and column.
detail::CellGrid make_grid(std::size_t width, std::size_t height, std::size_t across, bool cfa) {
    if (!cfa) {
        return detail::cell_grid(width, height, across);
    }
    detail::CellGrid grid = detail::cell_grid(width / 2, height / 2, across);
    for (std::size_t& edge : grid.x_edges) {
        edge *= 2;
    }
    for (std::size_t& edge : grid.y_edges) {
        edge *= 2;
    }
    return grid;
}

/// The levels of every cell of every part.
std::vector<std::vector<double>> measure_cells(const Image& image, const Image* offset,
                                               const std::vector<PartSource>& parts,
                                               const detail::CellGrid& grid, double tolerance,
                                               const ExecutionContext& context,
                                               bool zero_missing = false) {
    std::vector<std::vector<double>> levels(parts.size(), std::vector<double>(grid.cells(), nan));
    const std::size_t width = image.width();
    detail::parallel_for(grid.cells(), 1, context, [&](std::size_t begin, std::size_t end) {
        std::vector<double> values;
        std::vector<double> scratch;
        for (std::size_t cell = begin; cell < end; ++cell) {
            const std::size_t row = cell / grid.columns();
            const std::size_t column = cell % grid.columns();
            const std::size_t x0 = grid.x_edges[column];
            const std::size_t x1 = grid.x_edges[column + 1];
            const std::size_t y0 = grid.y_edges[row];
            const std::size_t y1 = grid.y_edges[row + 1];
            for (std::size_t p = 0; p < parts.size(); ++p) {
                const PartSource& part = parts[p];
                const auto samples = image.plane(part.channel);
                const std::span<const float> taken =
                    offset != nullptr ? offset->plane(part.channel) : std::span<const float>();
                const std::size_t step = part.place < 0 ? 1 : 2;
                const std::size_t dx =
                    part.place < 0 ? 0 : static_cast<std::size_t>(part.place) % 2;
                const std::size_t dy =
                    part.place < 0 ? 0 : static_cast<std::size_t>(part.place) / 2;
                values.clear();
                std::size_t pixels = 0;
                for (std::size_t y = y0 + dy; y < y1; y += step) {
                    for (std::size_t x = x0 + dx; x < x1; x += step) {
                        ++pixels;
                        const std::size_t i = y * width + x;
                        double sample = samples[i];
                        if (!taken.empty()) {
                            sample -= static_cast<double>(taken[i]);
                        }
                        // A sample of a stack at exactly 0 lies where no frame covered it, and
                        // counts as a missing one does.
                        if (std::isfinite(sample) && !(zero_missing && sample == 0.0)) {
                            values.push_back(sample);
                        }
                    }
                }
                levels[p][cell] =
                    pixels == 0 ? nan
                                : detail::clipped_cell_level(values, scratch, pixels, tolerance);
            }
        }
    });
    return levels;
}

/// The cells of all parts together: the mean of each part over its median, times the mean of the
/// medians.
std::vector<double> combined_cells(const std::vector<std::vector<double>>& levels,
                                   std::vector<double>& medians) {
    medians.clear();
    double mean_level = 0.0;
    for (const std::vector<double>& part : levels) {
        medians.push_back(median_value(part));
        mean_level += medians.back();
    }
    mean_level /= static_cast<double>(levels.size());
    if (levels.size() == 1) {
        return levels[0];
    }
    std::vector<double> combined(levels[0].size(), nan);
    for (std::size_t i = 0; i < combined.size(); ++i) {
        double sum = 0.0;
        bool all = true;
        for (std::size_t p = 0; p < levels.size(); ++p) {
            if (!std::isfinite(levels[p][i]) || !(medians[p] != 0.0)) {
                all = false;
                break;
            }
            sum += levels[p][i] / medians[p];
        }
        if (all) {
            combined[i] = sum / static_cast<double>(levels.size()) * mean_level;
        }
    }
    return combined;
}

/// The two nodes and the fraction between them for bilinear interpolation.
void locate(const std::vector<double>& centres, double t, std::size_t& index, double& weight) {
    if (centres.size() == 1 || t <= centres.front()) {
        index = 0;
        weight = 0.0;
        return;
    }
    if (t >= centres.back()) {
        index = centres.size() - 2;
        weight = 1.0;
        return;
    }
    index = static_cast<std::size_t>(std::upper_bound(centres.begin(), centres.end(), t) -
                                     centres.begin()) -
            1;
    weight = (t - centres[index]) / (centres[index + 1] - centres[index]);
}

/// The smooth background through the cells (step 2 at the top of this file).
struct SmoothBackground {
    std::vector<double> surface;
    std::vector<char> objects;
    /// The scatter of the cells of weight 1 about the surface.
    double scatter = nan;
    /// The middle cell's own weight in its smoothed value, or, if missing, the variance
    /// at the image centre in units of the cell variance.
    double centre_weight = nan;
};

SmoothBackground smooth_background(const detail::CellGrid& grid, const std::vector<double>& levels,
                                   std::size_t width, std::size_t height, double tolerance) {
    const std::size_t columns = grid.columns();
    const std::size_t rows = grid.rows();
    const std::size_t n = grid.cells();
    SmoothBackground result;
    result.surface.assign(n, nan);
    result.objects.assign(n, 0);
    std::vector<char> usable(n, 0);
    std::vector<double> values(n, 0.0);
    std::vector<double> weights(n, 0.0);
    double largest = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::isfinite(levels[i])) {
            usable[i] = 1;
            values[i] = levels[i];
            weights[i] = 1.0;
            largest = std::max(largest, std::abs(levels[i]));
            ++count;
        }
    }
    if (count < 3) {
        return result;
    }
    const std::size_t longer_cells = std::max(columns, rows);
    const double cell =
        static_cast<double>(std::max(width, height)) / static_cast<double>(longer_cells);
    detail::SurfaceGrid shape{.x = cell_centres(grid.x_edges), .y = cell_centres(grid.y_edges)};
    const std::size_t centre = (rows / 2) * columns + columns / 2;
    const double x_mid = 0.5 * static_cast<double>(width);
    const double y_mid = 0.5 * static_cast<double>(height);
    const bool measured = usable[centre] != 0;
    std::size_t c = 0;
    std::size_t r = 0;
    double tx = 0.0;
    double ty = 0.0;
    locate(shape.x, x_mid, c, tx);
    locate(shape.y, y_mid, r, ty);
    for (double& position : shape.x) {
        position /= cell;
    }
    for (double& position : shape.y) {
        position /= cell;
    }
    const double wavelength = background_stiffness * static_cast<double>(longer_cells);
    const double root = wavelength / (2.0 * std::numbers::pi);
    const double lambda = root * root * root * root;
    const auto reach =
        static_cast<std::ptrdiff_t>(std::max<long long>(2, std::llround(wavelength / 4.0)));
    const double floor =
        std::max(static_cast<double>(std::numeric_limits<float>::epsilon()) * largest, 1e-300);

    std::vector<double> surface;
    std::vector<double> residuals(n, 0.0);
    std::vector<double> local(n, 0.0);
    std::vector<double> window;
    std::vector<double> below;
    double scatter = floor;
    std::vector<double> last_weights;
    for (int round = 0; round < most_background_rounds; ++round) {
        std::optional<std::vector<double>> solved =
            detail::smooth_surface(values, weights, shape, lambda);
        if (!solved) {
            return result;
        }
        surface = std::move(*solved);
        for (std::size_t i = 0; i < n; ++i) {
            residuals[i] = usable[i] != 0 ? values[i] - surface[i] : 0.0;
        }
        below.clear();
        for (std::size_t y = 0; y < rows; ++y) {
            for (std::size_t x = 0; x < columns; ++x) {
                const std::size_t i = y * columns + x;
                if (usable[i] == 0) {
                    continue;
                }
                window.clear();
                const auto sy = static_cast<std::ptrdiff_t>(y);
                const auto sx = static_cast<std::ptrdiff_t>(x);
                for (std::ptrdiff_t wy = std::max<std::ptrdiff_t>(0, sy - reach);
                     wy <=
                     std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(rows) - 1, sy + reach);
                     ++wy) {
                    for (std::ptrdiff_t wx = std::max<std::ptrdiff_t>(0, sx - reach);
                         wx <= std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(columns) - 1,
                                                        sx + reach);
                         ++wx) {
                        const auto j =
                            static_cast<std::size_t>(wy) * columns + static_cast<std::size_t>(wx);
                        if (usable[j] != 0) {
                            window.push_back(residuals[j]);
                        }
                    }
                }
                local[i] = residuals[i] - median_value(window);
                if (local[i] < 0.0) {
                    below.push_back(-local[i]);
                }
            }
        }
        scatter = below.empty() ? floor
                                : std::max(mad_to_standard_deviation * median_value(below), floor);
        const double above = tolerance * scatter;
        const double dark = -dark_factor * tolerance * scatter;
        std::vector<double> next(n, 0.0);
        for (std::size_t y = 0; y < rows; ++y) {
            for (std::size_t x = 0; x < columns; ++x) {
                const std::size_t i = y * columns + x;
                if (usable[i] == 0) {
                    continue;
                }
                const auto stands_out = [&](std::size_t j) {
                    return usable[j] != 0 && local[j] > above;
                };
                bool object = local[i] > above || local[i] < dark;
                if (!object && local[i] > 0.0) {
                    object = (x > 0 && stands_out(i - 1)) ||
                             (x + 1 < columns && stands_out(i + 1)) ||
                             (y > 0 && stands_out(i - columns)) ||
                             (y + 1 < rows && stands_out(i + columns));
                }
                next[i] = object ? object_weight : 1.0;
            }
        }
        if (next == weights) {
            break;
        }
        if (!measured && round + 1 == most_background_rounds) {
            // The final classification may differ from the weights used in the last solve.
            last_weights = weights;
        }
        weights = std::move(next);
    }
    result.surface = surface;
    std::vector<double> spread;
    for (std::size_t i = 0; i < n; ++i) {
        result.objects[i] = usable[i] != 0 && weights[i] != 1.0 ? 1 : 0;
        if (usable[i] != 0 && weights[i] == 1.0) {
            spread.push_back(values[i] - surface[i]);
        }
    }
    const double middle = median_value(spread);
    for (double& value : spread) {
        value = std::abs(value - middle);
    }
    result.scatter = mad_to_standard_deviation * median_value(spread);
    std::vector<double> impulse(n, 0.0);
    if (measured) {
        // The middle cell's own weight in the surface there, from a single 1 at that cell.
        impulse[centre] = 1.0;
        if (const auto response = detail::smooth_surface(impulse, weights, shape, lambda)) {
            result.centre_weight = std::clamp((*response)[centre] * weights[centre], 0.0, 1.0);
        }
    } else {
        // Starbench's derivation. Hold the final fit weights fixed. For the bilinear
        // coefficients b of surface_at and cell levels v, the centre is b^T S v, where
        // S = (W + lambda P)^-1 W. Thus independent cell errors of common variance
        // scatter^2 give centre variance scatter^2 times the sum of squares of S^T b.
        // Multiplication by W last gives missing cells no influence even in a central gap.
        const std::size_t i = r * columns + c;
        impulse[i] = (1.0 - ty) * (1.0 - tx);
        impulse[i + 1] = (1.0 - ty) * tx;
        impulse[i + columns] = ty * (1.0 - tx);
        impulse[i + columns + 1] = ty * tx;
        const std::span<const double> list[] = {impulse};
        const auto& fitted = last_weights.empty() ? weights : last_weights;
        if (const auto influence = detail::smooth_surfaces(list, fitted, shape, lambda, true)) {
            double sum = 0.0;
            for (double coefficient : influence->front()) {
                sum += coefficient * coefficient;
            }
            result.centre_weight = sum;
        }
    }
    return result;
}

/// The value of a surface on the grid at a point, interpolated bilinearly between the cell
/// centres and held beyond the outermost ones.
double surface_at(const std::vector<double>& surface, const IlluminationGrid& grid, double x,
                  double y) {
    if (surface.empty() || grid.columns == 0 || grid.rows == 0) {
        return nan;
    }
    std::size_t c0 = 0;
    std::size_t r0 = 0;
    double tx = 0.0;
    double ty = 0.0;
    locate(grid.x, x, c0, tx);
    locate(grid.y, y, r0, ty);
    const std::size_t c1 = std::min(c0 + 1, grid.columns - 1);
    const std::size_t r1 = std::min(r0 + 1, grid.rows - 1);
    const auto at = [&](std::size_t c, std::size_t r) { return surface[r * grid.columns + c]; };
    return (1.0 - ty) * ((1.0 - tx) * at(c0, r0) + tx * at(c1, r0)) +
           ty * ((1.0 - tx) * at(c0, r1) + tx * at(c1, r1));
}

/// The figures of a fit (FalloffFit) for an image of the frame's size.
FalloffFit figures_of(const detail::FalloffSolution& solution, const Frame& frame, double scale,
                      std::size_t cells) {
    FalloffFit fit;
    fit.cells = cells;
    if (!solution.fitted) {
        return fit;
    }
    const detail::FalloffParameters& t = solution.parameters;
    fit.fitted = true;
    const double cu = 0.5 * static_cast<double>(frame.width) / frame.half_diagonal;
    const double cv = 0.5 * static_cast<double>(frame.height) / frame.half_diagonal;
    const std::array<std::array<double, 2>, 4> corners{
        {{-cu, -cv}, {cu, -cv}, {-cu, cv}, {cu, cv}}};
    fit.level = detail::falloff_model(t, 0.0, 0.0) * scale;
    fit.centre_x = 0.5 * static_cast<double>(frame.width) + t[3] * frame.half_diagonal;
    fit.centre_y = 0.5 * static_cast<double>(frame.height) + t[4] * frame.half_diagonal;
    const std::size_t np = detail::falloff_parameter_count;
    fit.centre_x_error =
        std::sqrt(std::max(solution.covariance[3 * np + 3], 0.0)) * frame.half_diagonal;
    fit.centre_y_error =
        std::sqrt(std::max(solution.covariance[4 * np + 4], 0.0)) * frame.half_diagonal;
    fit.curve2 = t[5];
    fit.curve4 = t[6];
    fit.slope_x = t[1];
    fit.slope_y = t[2];
    for (std::size_t k = 0; k < 4; ++k) {
        const auto share = [&, k](const detail::FalloffParameters& q) {
            return 1.0 - detail::falloff_model(q, corners[k][0], corners[k][1]) /
                             detail::falloff_model(q, 0.0, 0.0);
        };
        fit.corners[k] = share(t);
        fit.corner_errors[k] = detail::figure_error(solution, share);
    }
    const auto mean_share = [&](const detail::FalloffParameters& q) {
        double sum = 0.0;
        for (const auto& corner : corners) {
            sum += 1.0 - detail::falloff_model(q, corner[0], corner[1]) /
                             detail::falloff_model(q, 0.0, 0.0);
        }
        return 0.25 * sum;
    };
    fit.falloff = mean_share(t);
    fit.falloff_error = detail::figure_error(solution, mean_share);
    const auto tilt = [&](const detail::FalloffParameters& q) {
        double lowest = std::numeric_limits<double>::infinity();
        double highest = -lowest;
        for (const auto& corner : corners) {
            const double plane = 1.0 + q[1] * corner[0] + q[2] * corner[1];
            lowest = std::min(lowest, plane);
            highest = std::max(highest, plane);
        }
        return lowest > 0.0 ? highest / lowest - 1.0 : nan;
    };
    fit.tilt = tilt(t);
    fit.tilt_error = detail::figure_error(solution, tilt);
    fit.tilt_direction = std::atan2(t[2], t[1]) * 180.0 / std::numbers::pi;
    fit.centre_known = fit.falloff >= illumination_centre_falloff &&
                       std::max(fit.centre_x_error, fit.centre_y_error) <=
                           illumination_centre_error * frame.half_diagonal;
    fit.scatter = solution.scatter;
    fit.cells_used =
        static_cast<std::size_t>(std::count(solution.used.begin(), solution.used.end(), 1));
    return fit;
}

/// The cells of a part that the fit may use: with a level and not an object; and for each its
/// index.
struct FitCells {
    std::vector<detail::IlluminationPoint> points;
    std::vector<std::size_t> indices;
    double scale = nan;
};

FitCells fit_cells(const std::vector<double>& levels, const std::vector<char>& objects,
                   const IlluminationGrid& grid, const Frame& frame, double least_radius = 0.0) {
    FitCells cells;
    std::vector<double> chosen;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        if (!std::isfinite(levels[i]) || (!objects.empty() && objects[i] != 0)) {
            continue;
        }
        const double u = frame.u(grid.x[i % grid.columns]);
        const double v = frame.v(grid.y[i / grid.columns]);
        if (std::hypot(u, v) < least_radius) {
            continue;
        }
        cells.points.push_back({u, v, levels[i]});
        cells.indices.push_back(i);
        chosen.push_back(levels[i]);
    }
    cells.scale = median_value(chosen);
    if (!(std::isfinite(cells.scale) && cells.scale != 0.0)) {
        cells.points.clear();
        cells.indices.clear();
        return cells;
    }
    for (detail::IlluminationPoint& point : cells.points) {
        point.level /= cells.scale;
    }
    return cells;
}

/// The median of the cells (with a level, not objects) whose centres the predicate accepts.
template <typename Accept>
double median_where(const std::vector<double>& levels, const std::vector<char>& objects,
                    const IlluminationGrid& grid, const Accept& accept) {
    std::vector<double> chosen;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        if (!std::isfinite(levels[i]) || (!objects.empty() && objects[i] != 0)) {
            continue;
        }
        if (accept(grid.x[i % grid.columns], grid.y[i / grid.columns])) {
            chosen.push_back(levels[i]);
        }
    }
    return median_value(chosen);
}

/// The tiles and the profiles of a part (IlluminationPart).
void tiles_and_profiles(IlluminationPart& part, const IlluminationGrid& grid, const Frame& frame) {
    const std::vector<FieldZone> zones = grid_zones(frame.width, frame.height, 3);
    std::array<double, 9> medians{};
    for (std::size_t k = 0; k < 9; ++k) {
        const FieldZone& zone = zones[k];
        medians[k] = median_where(part.cells, part.objects, grid, [&](double x, double y) {
            return x >= zone.left && x < zone.left + zone.width && y >= zone.top &&
                   y < zone.top + zone.height;
        });
    }
    for (std::size_t k = 0; k < 9; ++k) {
        part.tiles[k] = medians[4] != 0.0 ? medians[k] / medians[4] : nan;
    }
    const double reference =
        surface_at(part.background, grid, 0.5 * static_cast<double>(frame.width),
                   0.5 * static_cast<double>(frame.height));
    const auto ratio = [reference](double value) {
        return std::isfinite(reference) && reference != 0.0 ? value / reference : nan;
    };
    part.radial = {};
    for (std::size_t b = 0; b < radial_bins; ++b) {
        const double from = static_cast<double>(b) / radial_bins;
        const double to = static_cast<double>(b + 1) / radial_bins;
        part.radial.positions.push_back(0.5 * (from + to));
        part.radial.values.push_back(
            ratio(median_where(part.cells, part.objects, grid, [&](double x, double y) {
                const double r = std::hypot(frame.u(x), frame.v(y));
                return r >= from && (r < to || (b + 1 == radial_bins && r <= 1.0));
            })));
    }
    const double cell_size =
        std::max(static_cast<double>(frame.width) / static_cast<double>(grid.columns),
                 static_cast<double>(frame.height) / static_cast<double>(grid.rows));
    const auto diagonal = [&](double dx, double dy) {
        IlluminationProfile profile;
        const double length = std::hypot(dx, dy);
        dx /= length;
        dy /= length;
        for (std::size_t b = 0; b < diagonal_bins; ++b) {
            const double from = -1.0 + 2.0 * static_cast<double>(b) / diagonal_bins;
            const double to = -1.0 + 2.0 * static_cast<double>(b + 1) / diagonal_bins;
            profile.positions.push_back(0.5 * (from + to));
            profile.values.push_back(
                ratio(median_where(part.cells, part.objects, grid, [&](double x, double y) {
                    const double rx = x - 0.5 * static_cast<double>(frame.width);
                    const double ry = y - 0.5 * static_cast<double>(frame.height);
                    const double along = (rx * dx + ry * dy) / frame.half_diagonal;
                    const double across = std::abs(rx * dy - ry * dx);
                    return across <= 0.75 * cell_size && along >= from && along < to;
                })));
        }
        return profile;
    };
    const auto w = static_cast<double>(frame.width);
    const auto h = static_cast<double>(frame.height);
    part.diagonal_down = diagonal(w, h);
    part.diagonal_up = diagonal(w, -h);
}

/// Fits the falloff of a part to its cells but those left out.
void fit_part(IlluminationPart& part, const IlluminationGrid& grid, const Frame& frame,
              IlluminationSituation situation, const std::vector<char>& left_out) {
    const FitCells fitting = fit_cells(part.cells, left_out, grid, frame);
    const detail::FalloffSolution solution = detail::fit_falloff(fitting.points);
    part.fit = figures_of(solution, frame, fitting.scale, fitting.points.size());
    FalloffFit& fit = part.fit;
    if (situation != IlluminationSituation::flat && fit.fitted && std::isfinite(fit.tilt) &&
        fit.tilt >= illumination_least_tilt &&
        fit.tilt >= illumination_significance * fit.tilt_error &&
        fit.tilt >= illumination_centre_slope * std::abs(fit.falloff)) {
        // The slope of the free fit trades with its centre and says little by itself; the slope
        // with the centre held at the image centre is the sky's as far as one image tells it.
        fit.centre_confounded = true;
        fit.centre_known = false;
        const detail::FalloffSolution held =
            detail::fit_falloff(fitting.points, detail::held_centre);
        if (held.fitted) {
            const FalloffFit slope = figures_of(held, frame, fitting.scale, fitting.points.size());
            fit.tilt = slope.tilt;
            fit.tilt_error = slope.tilt_error;
            fit.tilt_direction = slope.tilt_direction;
            fit.slope_x = slope.slope_x;
            fit.slope_y = slope.slope_y;
        }
    }
}

/// Fits the falloff of a part again without the tiles that hold a brighter patch, which would
/// otherwise pull the slope and the centre of the fit.
void fit_without_patches(IlluminationPart& part, const IlluminationGrid& grid, const Frame& frame,
                         IlluminationSituation situation, const std::vector<LocalExcess>& excess) {
    const std::vector<FieldZone> zones = grid_zones(frame.width, frame.height, 3);
    std::vector<char> left_out = part.objects;
    left_out.resize(part.cells.size(), 0);
    for (std::size_t i = 0; i < part.cells.size(); ++i) {
        const double x = grid.x[i % grid.columns];
        const double y = grid.y[i / grid.columns];
        for (const LocalExcess& patch : excess) {
            const FieldZone& zone = zones[patch.tile];
            if (x >= zone.left && x < zone.left + zone.width && y >= zone.top &&
                y < zone.top + zone.height) {
                left_out[i] = 1;
            }
        }
    }
    const FalloffFit before = part.fit;
    fit_part(part, grid, frame, situation, left_out);
    if (!part.fit.fitted) {
        part.fit = before;
    }
}

/// Measures a part: background, fit, tiles and profiles.
void complete_part(IlluminationPart& part, const IlluminationGrid& grid,
                   const detail::CellGrid& cells, const Frame& frame, double tolerance,
                   IlluminationSituation situation, SmoothBackground* smooth = nullptr) {
    part.level = median_value(part.cells);
    SmoothBackground background =
        smooth_background(cells, part.cells, frame.width, frame.height, tolerance);
    part.background = background.surface;
    part.objects = background.objects;
    fit_part(part, grid, frame, situation, part.objects);
    tiles_and_profiles(part, grid, frame);
    if (smooth != nullptr) {
        *smooth = std::move(background);
    }
}

/// The cells of the fine grid as shares of the smooth background less the median of their
/// surroundings (step 5 at the top of this file); NaN where none.
struct FineRatios {
    detail::CellGrid grid;
    std::vector<double> values;
    double scatter = nan;
};

FineRatios fine_ratios(const Image& image, const Image* offset,
                       const std::vector<PartSource>& sources,
                       const std::vector<IlluminationPart>& parts, const IlluminationGrid& grid,
                       bool cfa, double tolerance, const ExecutionContext& context,
                       bool zero_missing = false) {
    FineRatios fine;
    const std::size_t longer = std::max(image.width(), image.height());
    const std::size_t across = std::clamp<std::size_t>(longer / least_dust_cell, 1, dust_cells);
    fine.grid = make_grid(image.width(), image.height(), across, cfa);
    const std::vector<std::vector<double>> levels =
        measure_cells(image, offset, sources, fine.grid, tolerance, context, zero_missing);
    const std::vector<double> xs = cell_centres(fine.grid.x_edges);
    const std::vector<double> ys = cell_centres(fine.grid.y_edges);
    const std::size_t n = fine.grid.cells();
    std::vector<double> ratios(n, nan);
    for (std::size_t i = 0; i < n; ++i) {
        double sum = 0.0;
        bool all = true;
        for (std::size_t p = 0; p < parts.size(); ++p) {
            const double smooth = surface_at(parts[p].background, grid, xs[i % fine.grid.columns()],
                                             ys[i / fine.grid.columns()]);
            if (!std::isfinite(levels[p][i]) || !(smooth > 0.0)) {
                all = false;
                break;
            }
            sum += levels[p][i] / smooth;
        }
        if (all) {
            ratios[i] = sum / static_cast<double>(parts.size()) - 1.0;
        }
    }
    const std::size_t columns = fine.grid.columns();
    const std::size_t rows = fine.grid.rows();
    fine.values.assign(n, nan);
    std::vector<double> window;
    for (std::size_t y = 0; y < rows; ++y) {
        for (std::size_t x = 0; x < columns; ++x) {
            const std::size_t i = y * columns + x;
            if (!std::isfinite(ratios[i])) {
                continue;
            }
            window.clear();
            const auto sy = static_cast<std::ptrdiff_t>(y);
            const auto sx = static_cast<std::ptrdiff_t>(x);
            for (std::ptrdiff_t wy = std::max<std::ptrdiff_t>(0, sy - dust_window);
                 wy <=
                 std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(rows) - 1, sy + dust_window);
                 ++wy) {
                for (std::ptrdiff_t wx = std::max<std::ptrdiff_t>(0, sx - dust_window);
                     wx <= std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(columns) - 1,
                                                    sx + dust_window);
                     ++wx) {
                    const double value = ratios[static_cast<std::size_t>(wy) * columns +
                                                static_cast<std::size_t>(wx)];
                    if (std::isfinite(value)) {
                        window.push_back(value);
                    }
                }
            }
            fine.values[i] = ratios[i] - median_value(window);
        }
    }
    std::vector<double> spread;
    for (const double value : fine.values) {
        if (std::isfinite(value)) {
            spread.push_back(std::abs(value));
        }
    }
    fine.scatter = mad_to_standard_deviation * median_value(spread);
    return fine;
}

/// The dust shadows in the fine ratios (step 5 at the top of this file), deepest first.
std::vector<DustShadow> find_dust(const FineRatios& fine, double limit, std::size_t width,
                                  std::size_t height) {
    const std::size_t columns = fine.grid.columns();
    const std::size_t rows = fine.grid.rows();
    const std::size_t n = columns * rows;
    std::vector<char> seen(n, 0);
    std::vector<DustShadow> shadows;
    const std::size_t longer = std::max(width, height);
    for (std::size_t start = 0; start < n; ++start) {
        if (seen[start] != 0 || !(fine.values[start] < -2.0 * limit)) {
            continue;
        }
        // The group of neighbouring cells below the limit around a cell below twice the limit.
        std::vector<std::size_t> group{start};
        seen[start] = 1;
        bool edge = false;
        for (std::size_t k = 0; k < group.size(); ++k) {
            const std::size_t i = group[k];
            const std::size_t x = i % columns;
            const std::size_t y = i / columns;
            edge = edge || x == 0 || y == 0 || x + 1 == columns || y + 1 == rows;
            const auto visit = [&](std::size_t j) {
                if (seen[j] == 0 && fine.values[j] < -limit) {
                    seen[j] = 1;
                    group.push_back(j);
                }
            };
            if (x > 0) {
                visit(i - 1);
            }
            if (x + 1 < columns) {
                visit(i + 1);
            }
            if (y > 0) {
                visit(i - columns);
            }
            if (y + 1 < rows) {
                visit(i + columns);
            }
        }
        if (edge || group.size() < least_dust_cells) {
            continue;
        }
        std::size_t left = columns;
        std::size_t right = 0;
        std::size_t top = rows;
        std::size_t bottom = 0;
        double deepest = 0.0;
        for (const std::size_t i : group) {
            left = std::min(left, i % columns);
            right = std::max(right, i % columns);
            top = std::min(top, i / columns);
            bottom = std::max(bottom, i / columns);
            deepest = std::min(deepest, fine.values[i]);
        }
        const auto box_columns = static_cast<double>(right - left + 1);
        const auto box_rows = static_cast<double>(bottom - top + 1);
        const double x0 = static_cast<double>(fine.grid.x_edges[left]);
        const double x1 = static_cast<double>(fine.grid.x_edges[right + 1]);
        const double y0 = static_cast<double>(fine.grid.y_edges[top]);
        const double y1 = static_cast<double>(fine.grid.y_edges[bottom + 1]);
        const double extent = std::max(x1 - x0, y1 - y0);
        const double aspect =
            std::max(x1 - x0, y1 - y0) / std::max(1.0, std::min(x1 - x0, y1 - y0));
        if (static_cast<double>(group.size()) < least_dust_fill * box_columns * box_rows ||
            aspect > most_dust_aspect || extent > most_dust_extent * static_cast<double>(longer)) {
            continue;
        }
        shadows.push_back(
            {.x = 0.5 * (x0 + x1), .y = 0.5 * (y0 + y1), .diameter = extent, .depth = -deepest});
    }
    std::stable_sort(shadows.begin(), shadows.end(),
                     [](const DustShadow& a, const DustShadow& b) { return a.depth > b.depth; });
    return shadows;
}

double dust_limit_of(const FineRatios& fine) {
    return std::max(dust_widths * fine.scatter, least_dust_depth);
}

/// Whether an object covers the centre (step 4 at the top of this file).
bool centre_covered(const IlluminationPart& part, const IlluminationGrid& grid, const Frame& frame,
                    const detail::FalloffSolution& full, const FitCells& fitted) {
    std::size_t central = 0;
    std::size_t lost = 0;
    std::vector<char> rejected(part.cells.size(), 0);
    if (full.fitted) {
        for (std::size_t k = 0; k < fitted.indices.size(); ++k) {
            rejected[fitted.indices[k]] = full.used[k] == 0 ? 1 : 0;
        }
    }
    for (std::size_t i = 0; i < part.cells.size(); ++i) {
        const double u = frame.u(grid.x[i % grid.columns]);
        const double v = frame.v(grid.y[i / grid.columns]);
        if (std::hypot(u, v) >= centre_zone) {
            continue;
        }
        ++central;
        if (!std::isfinite(part.cells[i]) || part.objects[i] != 0 || rejected[i] != 0) {
            ++lost;
        }
    }
    if (central == 0) {
        return false;
    }
    if (static_cast<double>(lost) >= covered_share * static_cast<double>(central)) {
        return true;
    }
    // The centre against the model of the outer cells.
    const FitCells outer = fit_cells(part.cells, part.objects, grid, frame, outer_zone);
    const detail::FalloffSolution solution = detail::fit_falloff(outer.points);
    if (!solution.fitted) {
        return false;
    }
    std::vector<double> excess;
    for (std::size_t i = 0; i < part.cells.size(); ++i) {
        const double u = frame.u(grid.x[i % grid.columns]);
        const double v = frame.v(grid.y[i / grid.columns]);
        if (std::hypot(u, v) >= centre_zone || !std::isfinite(part.cells[i])) {
            continue;
        }
        excess.push_back(
            part.cells[i] / outer.scale / detail::falloff_model(solution.parameters, u, v) - 1.0);
    }
    const double middle = median_value(excess);
    const double error = median_error_factor * solution.scatter /
                         std::sqrt(static_cast<double>(std::max<std::size_t>(excess.size(), 1)));
    return middle > centre_excess && middle > illumination_significance * error;
}

/// The brighter patches of a part (step 6 at the top of this file).
std::vector<LocalExcess> local_excess(const IlluminationPart& part, const IlluminationGrid& grid,
                                      const Frame& frame, const detail::FalloffSolution& solution,
                                      const FitCells& fitted) {
    std::vector<LocalExcess> found;
    if (!solution.fitted) {
        return found;
    }
    const double scale = fitted.scale;
    // The cells the fit left out as too bright: a glow confined to a corner is mostly among
    // them, and the slope of the fit takes up the rest of it.
    std::vector<char> left_out(part.cells.size(), 0);
    for (std::size_t j = 0; j < fitted.indices.size(); ++j) {
        if (solution.used[j] == 0 &&
            fitted.points[j].level > detail::falloff_model(solution.parameters, fitted.points[j].u,
                                                           fitted.points[j].v)) {
            left_out[fitted.indices[j]] = 1;
        }
    }
    const std::vector<FieldZone> zones = grid_zones(frame.width, frame.height, 3);
    for (std::size_t k = 0; k < 9; ++k) {
        if (k == 4) {
            continue;
        }
        const FieldZone& zone = zones[k];
        std::vector<double> residuals;
        std::vector<double> bright;
        for (std::size_t i = 0; i < part.cells.size(); ++i) {
            const double x = grid.x[i % grid.columns];
            const double y = grid.y[i / grid.columns];
            if (!std::isfinite(part.cells[i]) || part.objects[i] != 0 || x < zone.left ||
                x >= zone.left + zone.width || y < zone.top || y >= zone.top + zone.height) {
                continue;
            }
            const double residual =
                part.cells[i] / scale /
                    detail::falloff_model(solution.parameters, frame.u(x), frame.v(y)) -
                1.0;
            residuals.push_back(residual);
            if (left_out[i] != 0) {
                bright.push_back(residual);
            }
        }
        if (residuals.empty()) {
            continue;
        }
        const double middle = median_value(residuals);
        const double error = median_error_factor * solution.scatter /
                             std::sqrt(static_cast<double>(residuals.size()));
        if (middle > least_excess && middle > excess_widths * error) {
            found.push_back({.tile = k, .size = middle, .error = error});
            continue;
        }
        // Or a part of the tile: enough of its cells left out as too bright.
        if (static_cast<double>(bright.size()) >=
            least_bright_share * static_cast<double>(residuals.size())) {
            const double size = median_value(bright);
            const double bright_error = median_error_factor * solution.scatter /
                                        std::sqrt(static_cast<double>(bright.size()));
            if (size > least_excess && size > excess_widths * bright_error) {
                found.push_back({.tile = k, .size = size, .error = bright_error});
            }
        }
    }
    return found;
}

/// The plane of the sky in the correction test: the brightest corner over the darkest.
double plane_tilt(double gx, double gy, const Frame& frame) {
    const double cu = 0.5 * static_cast<double>(frame.width) / frame.half_diagonal;
    const double cv = 0.5 * static_cast<double>(frame.height) / frame.half_diagonal;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -lowest;
    for (const double su : {-1.0, 1.0}) {
        for (const double sv : {-1.0, 1.0}) {
            const double plane = 1.0 + gx * su * cu + gy * sv * cv;
            lowest = std::min(lowest, plane);
            highest = std::max(highest, plane);
        }
    }
    return lowest > 0.0 ? highest / lowest - 1.0 : nan;
}

/// The places of a colour filter array as parts, named after their colours.
std::vector<PartSource> cfa_sources(const CfaPattern& pattern) {
    static const std::array<const char*, 3> colours{"red", "green", "blue"};
    std::vector<PartSource> sources;
    std::array<int, 3> seen{};
    std::array<int, 3> total{};
    for (std::size_t place = 0; place < 4; ++place) {
        ++total[pattern.colour_index(place)];
    }
    for (std::size_t place = 0; place < 4; ++place) {
        const std::size_t colour = pattern.colour_index(place);
        std::string name = colours[colour];
        if (total[colour] > 1) {
            name += " " + std::to_string(++seen[colour]);
        }
        sources.push_back(
            {.name = std::move(name), .channel = 0, .place = static_cast<int>(place)});
    }
    return sources;
}

/// The correction test (step 7 at the top of this file).
CorrectionTest correction_test(const IlluminationReport& report, const Image& flat,
                               const std::vector<PartSource>& sources,
                               const detail::CellGrid& cells, const Frame& frame, double tolerance,
                               const FineRatios* image_fine, const Image& image, bool cfa,
                               bool dust, const ExecutionContext& context) {
    CorrectionTest test;
    test.flat_width = flat.width();
    test.flat_height = flat.height();
    test.flat_channels = flat.channels();
    if (flat.width() != report.width || flat.height() != report.height ||
        flat.channels() != image.channels()) {
        test.problem =
            "the flat has " + std::to_string(flat.width()) + " x " + std::to_string(flat.height()) +
            " pixels in " + std::to_string(flat.channels()) +
            (flat.channels() == 1 ? " channel" : " channels") + ", the image " +
            std::to_string(report.width) + " x " + std::to_string(report.height) + " in " +
            std::to_string(image.channels()) + (image.channels() == 1 ? " channel" : " channels") +
            ": the test needs the image in the flat's pixel grid, which a crop, a "
            "drizzle or the registration onto another frame changes";
        test.reason = CorrectionProblem::size;
        return test;
    }
    test.tested = true;
    const std::vector<std::vector<double>> flat_levels =
        measure_cells(flat, nullptr, sources, cells, tolerance, context.part(0.0, 0.5));
    std::vector<double> medians;
    const std::vector<double> flat_cells = combined_cells(flat_levels, medians);
    const double flat_median = median_value(flat_cells);
    const IlluminationPart& part = report.overall;
    test.outer_only = report.centre_covered;
    std::vector<detail::CorrectionPoint> points;
    std::vector<double> levels;
    for (std::size_t i = 0; i < part.cells.size(); ++i) {
        if (!std::isfinite(part.cells[i]) || part.objects[i] != 0 ||
            !std::isfinite(flat_cells[i]) || !(flat_cells[i] > 0.0)) {
            continue;
        }
        const double u = frame.u(report.grid.x[i % report.grid.columns]);
        const double v = frame.v(report.grid.y[i / report.grid.columns]);
        if (test.outer_only && std::hypot(u, v) < outer_zone) {
            continue;
        }
        points.push_back(
            {.u = u, .v = v, .x = flat_median / flat_cells[i] - 1.0, .level = part.cells[i]});
        levels.push_back(part.cells[i]);
    }
    const double scale = median_value(levels);
    if (!(std::isfinite(scale) && scale > 0.0)) {
        test.reason = CorrectionProblem::too_few_cells;
        test.problem = "too few cells of the image have a background level above 0";
        return test;
    }
    for (detail::CorrectionPoint& point : points) {
        point.level /= scale;
    }
    const detail::CorrectionSolution solution = detail::fit_correction(points);
    if (!solution.fitted) {
        test.reason = CorrectionProblem::too_few_cells;
        test.problem = "too few cells of the image look like sky to fit the flat to them";
        return test;
    }
    std::vector<double> lifts;
    for (std::size_t k = 0; k < points.size(); ++k) {
        if (solution.used[k] != 0) {
            lifts.push_back(points[k].x);
        }
    }
    std::sort(lifts.begin(), lifts.end());
    test.cells_used = lifts.size();
    // The dimmest part of the flat: its first percentile, where it lifts more than this share of
    // the cells.
    constexpr double dimmest_share = 0.99;
    test.flat_falloff =
        lifts[std::min(lifts.size() - 1, static_cast<std::size_t>(
                                             dimmest_share * static_cast<double>(lifts.size())))];
    const double a = solution.coefficients[0];
    const double b = solution.coefficients[1];
    const auto& cov = solution.covariance;
    const double ratio = b / a;
    const double ratio_variance =
        cov[5] / (a * a) + b * b * cov[0] / (a * a * a * a) - 2.0 * b * cov[1] / (a * a * a);
    test.error = ratio * test.flat_falloff;
    test.error_error = std::sqrt(std::max(ratio_variance, 0.0)) * test.flat_falloff;
    test.offset = b * scale;
    test.offset_error = std::sqrt(std::max(cov[5], 0.0)) * scale;
    test.sky_tilt = plane_tilt(solution.coefficients[2] / a, solution.coefficients[3] / a, frame);
    test.sky_direction =
        std::atan2(solution.coefficients[3], solution.coefficients[2]) * 180.0 / std::numbers::pi;
    test.correlation = solution.correlation;
    if (test.flat_falloff < illumination_least_flat_falloff) {
        test.reason = CorrectionProblem::weak_flat;
        test.problem = "the flat lifts its dimmest part by only " +
                       detail::illumination_number(100.0 * test.flat_falloff, 1) +
                       " %, too little to tell an error of the correction from the sky";
    } else if (test.correlation > illumination_most_correlation) {
        test.reason = CorrectionProblem::degenerate;
        test.problem = "the flat's falloff and a gradient of the sky have nearly the same shape "
                       "here, so they cannot be told apart";
    } else {
        test.judged = true;
    }

    // The flat's dust shadows in the image.
    if (dust && image_fine != nullptr && !report.header.stack &&
        report.situation != IlluminationSituation::stack) {
        std::vector<IlluminationPart> flat_parts(sources.size());
        IlluminationGrid grid = report.grid;
        for (std::size_t p = 0; p < sources.size(); ++p) {
            flat_parts[p].cells = flat_levels[p];
            const SmoothBackground smooth =
                smooth_background(cells, flat_levels[p], frame.width, frame.height, tolerance);
            flat_parts[p].background = smooth.surface;
        }
        const FineRatios flat_fine = fine_ratios(flat, nullptr, sources, flat_parts, grid, cfa,
                                                 tolerance, context.part(0.5, 1.0));
        const std::vector<DustShadow> shadows =
            find_dust(flat_fine, dust_limit_of(flat_fine), frame.width, frame.height);
        const std::size_t columns = image_fine->grid.columns();
        const std::vector<double> xs = cell_centres(image_fine->grid.x_edges);
        const std::vector<double> ys = cell_centres(image_fine->grid.y_edges);
        for (const DustShadow& shadow : shadows) {
            double sum = 0.0;
            std::size_t count = 0;
            for (std::size_t i = 0; i < image_fine->values.size(); ++i) {
                const double value = image_fine->values[i];
                if (std::isfinite(value) &&
                    std::hypot(xs[i % columns] - shadow.x, ys[i / columns] - shadow.y) <=
                        0.5 * shadow.diameter) {
                    sum += value;
                    ++count;
                }
            }
            if (count == 0) {
                continue;
            }
            const double mean = sum / static_cast<double>(count);
            const double error = image_fine->scatter / std::sqrt(static_cast<double>(count));
            const double bound = std::max(illumination_significance * error, shadow.depth / 3.0);
            if (mean < -bound) {
                test.remaining_dust.push_back({shadow.x, shadow.y, shadow.diameter, -mean});
            } else if (mean > bound) {
                test.bright_dust.push_back({shadow.x, shadow.y, shadow.diameter, mean});
            }
        }
    }
    return test;
}

/// The surface of a part interpolated to every pixel (as Gradient Removal, step 7): the natural
/// cubic spline along each row of cells, then along each column of pixels.
class PixelSurface {
  public:
    PixelSurface(const std::vector<double>& surface, const IlluminationGrid& grid,
                 std::size_t width)
        : width_(width), rows_(grid.rows), along_y_(grid.y, std::vector<double>(grid.rows, 0.0)) {
        const detail::NaturalSpline along_x(grid.x, std::vector<double>(grid.columns, 0.0));
        at_pixels_.assign(rows_ * width, 0.0);
        second_.assign(rows_ * width, 0.0);
        std::vector<double> second(std::max(grid.columns, grid.rows));
        for (std::size_t y = 0; y < rows_; ++y) {
            const std::span<const double> row(&surface[y * grid.columns], grid.columns);
            along_x.second_derivatives(row, std::span<double>(second.data(), grid.columns));
            for (std::size_t x = 0; x < width; ++x) {
                at_pixels_[y * width + x] =
                    along_x.value(row, std::span<const double>(second.data(), grid.columns),
                                  static_cast<double>(x) + 0.5);
            }
        }
        std::vector<double> column(rows_);
        for (std::size_t x = 0; x < width; ++x) {
            for (std::size_t y = 0; y < rows_; ++y) {
                column[y] = at_pixels_[y * width + x];
            }
            along_y_.second_derivatives(column, std::span<double>(second.data(), rows_));
            for (std::size_t y = 0; y < rows_; ++y) {
                second_[y * width + x] = second[y];
            }
        }
    }

    /// The values of one pixel row.
    void row(std::size_t y, std::vector<double>& values) const {
        values.resize(width_);
        const detail::NaturalSpline::Piece piece = along_y_.piece(static_cast<double>(y) + 0.5);
        const double* v = &at_pixels_[piece.index * width_];
        const double* m = &second_[piece.index * width_];
        for (std::size_t x = 0; x < width_; ++x) {
            values[x] = rows_ == 1 ? v[x]
                                   : piece.a * v[x] + piece.b * v[x + width_] + piece.c * m[x] +
                                         piece.d * m[x + width_];
        }
    }

  private:
    std::size_t width_;
    std::size_t rows_;
    detail::NaturalSpline along_y_;
    std::vector<double> at_pixels_;
    std::vector<double> second_;
};

/// The image of the background of every part, or of the image divided by it.
Image background_image(const IlluminationReport& report, const Image* image, const Image* offset,
                       const ExecutionContext& context) {
    const std::vector<IlluminationPart>& parts =
        report.parts.empty() ? std::vector<IlluminationPart>{report.overall} : report.parts;
    const bool cfa = report.layout.rfind("colour filter array", 0) == 0;
    const std::size_t channels = cfa ? 1 : parts.size();
    const std::size_t width = report.width;
    const std::size_t height = report.height;
    for (const IlluminationPart& part : parts) {
        if (part.background.size() != report.grid.columns * report.grid.rows) {
            throw ProcessError("Field Illumination: the image has no smooth background to show");
        }
    }
    std::vector<PixelSurface> surfaces;
    std::vector<double> centres;
    for (const IlluminationPart& part : parts) {
        surfaces.emplace_back(part.background, report.grid, width);
        centres.push_back(surface_at(part.background, report.grid, 0.5 * static_cast<double>(width),
                                     0.5 * static_cast<double>(height)));
        if (image != nullptr && (!std::isfinite(centres.back()) || centres.back() <= 0.0)) {
            throw ProcessError("Field Illumination: flattening needs a positive finite background "
                               "at the centre");
        }
    }
    Image result = Image::uninitialized(width, height, channels);
    if (image != nullptr) {
        result.metadata() = image->metadata();
    }
    std::atomic<std::size_t> affected{0};
    detail::parallel_for(height, 16, context, [&](std::size_t begin, std::size_t end) {
        std::vector<double> values;
        std::vector<std::size_t> counted(width, height);
        std::size_t count = 0;
        for (std::size_t y = begin; y < end; ++y) {
            for (std::size_t p = 0; p < parts.size(); ++p) {
                surfaces[p].row(y, values);
                const std::size_t channel = cfa ? 0 : p;
                std::span<float> target = result.plane(channel).subspan(y * width, width);
                for (std::size_t x = 0; x < width; ++x) {
                    if (cfa && static_cast<std::size_t>(CfaPattern::place(x, y)) != p) {
                        continue;
                    }
                    if (image == nullptr) {
                        target[x] = static_cast<float>(values[x]);
                        continue;
                    }
                    double sample = image->plane(channel)[y * width + x];
                    if (offset != nullptr) {
                        sample -= static_cast<double>(offset->plane(channel)[y * width + x]);
                    }
                    const double divisor = values[x] / centres[p];
                    if (!std::isfinite(divisor) || divisor <= 0.0) {
                        target[x] = std::numeric_limits<float>::quiet_NaN();
                        if (counted[x] != y) {
                            counted[x] = y;
                            ++count;
                        }
                        continue;
                    }
                    target[x] = static_cast<float>(sample / divisor);
                }
            }
        }
        affected += count;
    });
    if (affected != 0) {
        context.report_caution("Field Illumination set samples to NaN at " +
                               std::to_string(affected.load()) +
                               (affected == 1 ? " pixel" : " pixels") +
                               " because the divisor was not positive and finite.");
    }
    return result;
}

} // namespace

std::string_view illumination_situation_identifier(IlluminationSituation situation) {
    switch (situation) {
    case IlluminationSituation::light:
        return "light";
    case IlluminationSituation::flat:
        return "flat";
    case IlluminationSituation::corrected:
        return "corrected";
    case IlluminationSituation::stack:
        break;
    }
    return "stack";
}

std::optional<IlluminationSituation>
illumination_situation_from_identifier(std::string_view identifier) {
    for (const IlluminationSituation situation :
         {IlluminationSituation::light, IlluminationSituation::flat,
          IlluminationSituation::corrected, IlluminationSituation::stack}) {
        if (illumination_situation_identifier(situation) == identifier) {
            return situation;
        }
    }
    return std::nullopt;
}

std::string_view illumination_finding_identifier(IlluminationFindingKind kind) {
    switch (kind) {
    case IlluminationFindingKind::falloff:
        return "falloff";
    case IlluminationFindingKind::centre:
        return "centre";
    case IlluminationFindingKind::tilt:
        return "tilt";
    case IlluminationFindingKind::colour:
        return "colour";
    case IlluminationFindingKind::dust:
        return "dust";
    case IlluminationFindingKind::local_excess:
        return "local_excess";
    case IlluminationFindingKind::over_corrected:
        return "over_corrected";
    case IlluminationFindingKind::under_corrected:
        return "under_corrected";
    case IlluminationFindingKind::correct:
        return "correct";
    case IlluminationFindingKind::remaining_dust:
        return "remaining_dust";
    case IlluminationFindingKind::offset_unknown:
        return "offset_unknown";
    case IlluminationFindingKind::flat_level:
        return "flat_level";
    case IlluminationFindingKind::cannot_judge:
        return "cannot_judge";
    case IlluminationFindingKind::stack:
        break;
    }
    return "stack";
}

IlluminationStrength illumination_strength(double falloff) noexcept {
    const double size = std::abs(falloff);
    if (size < illumination_slight) {
        return IlluminationStrength::even;
    }
    if (size < illumination_marked) {
        return IlluminationStrength::slight;
    }
    return size < illumination_strong ? IlluminationStrength::marked : IlluminationStrength::strong;
}

IlluminationReport inspect_illumination(const Image& image, const ImageMetadata& header,
                                        const IlluminationOptions& options,
                                        const ExecutionContext& context) {
    if (options.cells < 16 || options.cells > 128) {
        throw ParameterError("cells", std::to_string(options.cells) +
                                          " is outside the allowed range 16 to 128");
    }
    if (!(options.tolerance >= 2.0 && options.tolerance <= 10.0)) {
        throw ParameterError("tolerance", detail::illumination_number(options.tolerance, 2) +
                                              " is outside the allowed range 2 to 10");
    }
    if (options.offset != nullptr &&
        (options.offset->width() != image.width() || options.offset->height() != image.height() ||
         options.offset->channels() != image.channels())) {
        throw ParameterError(
            "offset", "the master bias or dark has " + std::to_string(options.offset->width()) +
                          " x " + std::to_string(options.offset->height()) + " pixels, the image " +
                          std::to_string(image.width()) + " x " + std::to_string(image.height()) +
                          "; they must be of one size and channels");
    }
    IlluminationReport report;
    report.header = read_illumination_header(header);
    report.situation_from_header = !options.situation.has_value();
    report.situation = options.situation.value_or(report.header.situation);
    const bool stack = report.situation == IlluminationSituation::stack;
    if (stack && options.offset != nullptr) {
        throw ParameterError("offset", "a master bias or dark is subtracted from a light frame, "
                                       "not from a stack, which is measured as it is");
    }
    // A stack's zero point is not known (starbench/illumination.h, "Stacks").
    report.offset_known = !stack && (options.offset != nullptr || report.header.offset_removed ||
                                     report.situation == IlluminationSituation::corrected);
    report.flat_source = options.flat != nullptr ? options.flat_source : std::nullopt;
    if (options.flat_search != nullptr) {
        report.flat_search = *options.flat_search;
    }
    // A mosaic of several fields has no single falloff.
    const bool mosaic = stack && report.header.mosaic;
    report.width = image.width();
    report.height = image.height();
    const Frame frame{.width = image.width(),
                      .height = image.height(),
                      .half_diagonal = 0.5 * std::hypot(static_cast<double>(image.width()),
                                                        static_cast<double>(image.height()))};

    // The parts.
    std::vector<PartSource> sources;
    bool cfa = false;
    if (image.channels() == 1) {
        const CfaReading reading = read_cfa_pattern(header, 1, image.height());
        if (options.cfa_places && reading.pattern && image.width() >= 4 && image.height() >= 4) {
            cfa = true;
            sources = cfa_sources(*reading.pattern);
            report.layout = "colour filter array " + reading.pattern->text();
        } else {
            sources.push_back({.name = "the image"});
            report.layout = "one channel";
        }
    } else {
        report.layout = std::to_string(image.channels()) + " channels";
        for (std::size_t c = 0; c < image.channels(); ++c) {
            static const std::array<const char*, 3> colours{"red", "green", "blue"};
            sources.push_back({.name = image.channels() == 3 ? std::string(colours[c])
                                                             : "channel " + std::to_string(c + 1),
                               .channel = c});
        }
    }

    // Cells of at least least_cell_side pixels (of one place of the colour filter array).
    const std::size_t longer = std::max(image.width(), image.height()) / (cfa ? 2 : 1);
    const detail::CellGrid cells = make_grid(
        image.width(), image.height(), std::min(options.cells, longer / least_cell_side), cfa);
    report.grid.columns = cells.columns();
    report.grid.rows = cells.rows();
    report.grid.x = cell_centres(cells.x_edges);
    report.grid.y = cell_centres(cells.y_edges);
    report.grid.x_edges = cells.x_edges;
    report.grid.y_edges = cells.y_edges;
    if (cells.columns() < 4 || cells.rows() < 4) {
        report.reason = IlluminationProblem::too_small;
        report.problem = "the image is too small to measure its illumination";
        detail::write_illumination_findings(report);
        return report;
    }

    const std::vector<std::vector<double>> levels = measure_cells(
        image, options.offset, sources, cells, options.tolerance, context.part(0.0, 0.35), stack);
    std::vector<double> medians;
    report.overall.name = sources.size() == 1 ? sources[0].name : "all together";
    report.overall.cells = combined_cells(levels, medians);
    SmoothBackground smooth;
    complete_part(report.overall, report.grid, cells, frame, options.tolerance, report.situation,
                  &smooth);
    if (sources.size() > 1) {
        for (std::size_t p = 0; p < sources.size(); ++p) {
            IlluminationPart part;
            part.name = sources[p].name;
            part.cells = levels[p];
            complete_part(part, report.grid, cells, frame, options.tolerance, report.situation);
            report.parts.push_back(std::move(part));
        }
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }

    // The falloff of all together, and what may keep it from being judged.
    const FitCells fitted =
        fit_cells(report.overall.cells, report.overall.objects, report.grid, frame);
    const detail::FalloffSolution solution = detail::fit_falloff(fitted.points);
    if (mosaic) {
        report.reason = IlluminationProblem::mosaic;
        report.problem = "it is a mosaic of several fields, each with its own falloff about its "
                         "own centre";
    } else if (!solution.fitted) {
        report.reason = IlluminationProblem::too_few_cells;
        report.problem = "too few cells of the image look like sky to fit a falloff to them";
    } else {
        report.centre_covered =
            report.situation != IlluminationSituation::flat &&
            centre_covered(report.overall, report.grid, frame, solution, fitted);
        if (report.centre_covered) {
            report.reason = IlluminationProblem::centre_covered;
            report.problem = "an object covers the centre, and its light falls off towards the "
                             "edges as a falloff of the optics does";
        } else {
            report.judged = true;
        }
        report.excess = local_excess(report.overall, report.grid, frame, solution, fitted);
        if (!report.excess.empty()) {
            fit_without_patches(report.overall, report.grid, frame, report.situation,
                                report.excess);
            for (IlluminationPart& part : report.parts) {
                fit_without_patches(part, report.grid, frame, report.situation, report.excess);
            }
        }
    }

    // The map: the smooth background as per cent of its value at the image centre.
    const double centre =
        surface_at(report.overall.background, report.grid, 0.5 * static_cast<double>(frame.width),
                   0.5 * static_cast<double>(frame.height));
    if (std::isfinite(centre) && centre != 0.0) {
        FieldMap& map = report.map;
        map.columns = report.grid.columns;
        map.rows = report.grid.rows;
        map.values.resize(report.overall.background.size());
        for (std::size_t i = 0; i < map.values.size(); ++i) {
            map.values[i] = 100.0 * report.overall.background[i] / centre;
        }
        map.minimum = *std::min_element(map.values.begin(), map.values.end());
        map.maximum = *std::max_element(map.values.begin(), map.values.end());
        map.scatter = 100.0 * smooth.scatter / std::abs(centre) * std::sqrt(smooth.centre_weight);
    }

    // Dust shadows.
    std::optional<FineRatios> fine;
    if (options.dust && !mosaic && report.overall.background.size() == cells.cells()) {
        const std::vector<IlluminationPart>& parts =
            report.parts.empty() ? std::vector<IlluminationPart>{report.overall} : report.parts;
        bool complete = true;
        for (const IlluminationPart& part : parts) {
            complete = complete && part.background.size() == cells.cells();
        }
        if (complete) {
            fine = fine_ratios(image, options.offset, sources, parts, report.grid, cfa,
                               options.tolerance, context.part(0.35, 0.75), stack);
            report.dust_searched = true;
            report.dust_limit = dust_limit_of(*fine);
            report.dust = find_dust(*fine, report.dust_limit, frame.width, frame.height);
        }
    }

    // The correction test.
    if ((report.situation == IlluminationSituation::corrected || (stack && !mosaic)) &&
        options.flat != nullptr) {
        report.correction = correction_test(report, *options.flat, sources, cells, frame,
                                            options.tolerance, fine ? &*fine : nullptr, image, cfa,
                                            options.dust, context.part(0.75, 1.0));
    }
    detail::write_illumination_findings(report);
    return report;
}

Image illumination_background(const IlluminationReport& report, const ExecutionContext& context) {
    return background_image(report, nullptr, nullptr, context);
}

Image illumination_flattened(const Image& image, const IlluminationReport& report,
                             const Image* offset, const ExecutionContext& context) {
    if (image.width() != report.width || image.height() != report.height) {
        throw ParameterError("image", "the image is not the one measured");
    }
    return background_image(report, &image, offset, context);
}

} // namespace starbench
