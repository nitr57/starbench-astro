// SPDX-License-Identifier: GPL-3.0-or-later

// The refinement of the placement of the fields of a mosaic on their sky grid from the stars of
// their overlaps (starbench/field_placement.h). docs/methods/mosaic-placement.md describes the
// method.
//
// The pairs. Each overlap of two boxes is put onto the grid from both fields by their solutions
// alone (detail::grid_crop); pixels where either lacks data are filled with the crop's median
// and no star near them counts. The stars are found in the first crop (measure_stars) and
// measured at their places in both (measure_star_fluxes), as Match Fields pairs them, but within
// other limits, since only the positions count: an aperture of 1.5 FWHM and an annulus of 2 to 3
// instead of at least 2 and 3 to 5, so that stars near the edges of a narrow overlap are measured
// too; a search radius of placement_search_radius in the second crop instead of 3 pixels; and no
// limit of Match Fields' kind on the distance of a pair. So the distances before the refinement are
// close to those Match Fields reports for the same overlap, but rest on other pairs. Within each
// overlap the differences of the pairs are fitted by an affine map with Huber's and then Tukey's
// weights; pairs that the fit rejects (a star taken for another) are dropped.
//
// The solution. Every pair gives along each axis D_a(P_a) - D_b(P_b) = P_b - P_a, with D the
// field's correction in the coordinates of its box (as field_background's); one weighted least
// squares over all pairs, reweighted as above with the weight of a pair shared by both axes,
// solves the free terms of all fields. The weight comes from the pair's distance from the fit over
// the scatter of the pairs: that in both directions, sqrt(2) times the scatter along one axis, or
// that along one axis alone (PlacementScatter). A weak prior (1000 pixels) keeps the system
// definite; the gauge of each group is the reference field's terms held at 0, or, for the mean, a
// constraint row of a large weight per correction that all fields of the group have free (a
// shift, a slope, a curvature): the sum over the fields of that term, in pixels of the grid per
// pixel of the grid, is 0. The errors come from the diagonal of the inverse times the scatter of
// the pairs.
//
// Sources:
// - M. Brown and D. G. Lowe, "Automatic panoramic image stitching using invariant features",
//   International Journal of Computer Vision 74 (2007), 59-73: the joint adjustment of all
//   images from the matches of their overlaps, so that errors do not grow along a chain.
// - The weights: P. J. Huber (1964) and A. E. Beaton and J. W. Tukey (1974), as
//   mosaic/least_squares.h cites them.
// Read for the study, nothing taken: Seti Astro Suite Pro (Franklin Marek, GPL-3.0,
// https://github.com/setiastro/setiastrosuitepro), src/setiastro/saspro/mosaic_master.py, which
// aligns the stars of each panel with the mosaic built so far; here all fields are solved together.

#include <starbench/field_placement.h>
#include <starbench/star_measurement.h>
#include <starbench/star_photometry.h>

#include "mosaic/least_squares.h"
#include "mosaic/overlap_step.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numbers>
#include <numeric>
#include <string>
#include <utility>

namespace starbench {

namespace {

using detail::solve::basis;
using detail::solve::median_of;
using detail::solve::Normal;
using detail::solve::reweighting_rounds;
using detail::solve::robust_scale;
using detail::solve::robust_weight;
using detail::solve::solve;
using detail::solve::Solved;

constexpr std::size_t none = std::numeric_limits<std::size_t>::max();

/// The shortest side of an overlap box that is measured.
constexpr std::size_t least_overlap_side = 16;
/// The prior of every term, in pixels of the grid.
constexpr double prior_sigma = 1000.0;
/// The weight of a gauge constraint relative to the largest weight of the data.
constexpr double gauge_weight = 1e8;
/// The scatter below which the rejection of outliers does not go, in pixels of the grid.
constexpr double least_scatter = 0.05;
/// How much more than the median an overlap's distance after the refinement must be to count as
/// a disagreement, and at least.
constexpr double disagreement_factor = 3.0;
constexpr double disagreement_least = 0.25;

/// The terms of the model; the terms each global correction of a group moves (a global term of
/// that degree changes the field's terms of it and of lower degrees); their scale per field.
std::size_t model_terms(PlacementModel model) {
    switch (model) {
    case PlacementModel::shift:
        return 1;
    case PlacementModel::affine:
        return 3;
    case PlacementModel::second_degree:
        return 6;
    }
    return 1;
}

constexpr std::array<std::array<bool, 6>, 6> moved_terms{{
    {true, false, false, false, false, false},
    {true, true, false, false, false, false},
    {true, false, true, false, false, false},
    {true, true, false, true, false, false},
    {true, true, true, false, true, false},
    {true, false, true, false, false, true},
}};

double term_scale(std::size_t term, const GridBox& box) {
    const double sx = 2.0 / static_cast<double>(box.width);
    const double sy = 2.0 / static_cast<double>(box.height);
    const std::array<double, 6> scales{1.0, sx, sy, sx * sx, sx * sy, sy * sy};
    return scales[term];
}

std::string rounded(double value, int decimals) {
    const double factor = std::pow(10.0, decimals);
    const double r = std::round(value * factor) / factor;
    return detail::shortest_real_text(r == 0.0 ? 0.0 : r);
}

/// The coordinates u, w of a place of the grid in a box, from -1 to 1.
std::array<double, 2> box_coordinates(const GridBox& box, double x, double y) {
    const double hx = static_cast<double>(box.width) / 2.0;
    const double hy = static_cast<double>(box.height) / 2.0;
    return {(x - static_cast<double>(box.left) - hx) / hx,
            (y - static_cast<double>(box.top) - hy) / hy};
}

struct Field {
    std::string name;
    std::shared_ptr<const Image> image;
    FieldOutline outline;
    GridBox box;
    bool on_grid = false;
};

/// A star where the two solutions put it, in pixels of the grid.
struct Pair {
    double ax = 0.0;
    double ay = 0.0;
    double bx = 0.0;
    double by = 0.0;
    double weight = 1.0;
};

struct Overlap {
    std::size_t a = 0;
    std::size_t b = 0;
    GridBox common;
    std::vector<Pair> pairs;
    std::size_t rejected = 0;
};

/// Fills the samples without data with the median of the channel; marks them.
void fill_missing(Image& crop, std::vector<std::uint8_t>& lacking) {
    const std::size_t size = crop.width() * crop.height();
    for (std::size_t c = 0; c < crop.channels(); ++c) {
        std::span<float> plane = crop.plane(c);
        std::vector<double> sample;
        const std::size_t stride = std::max<std::size_t>(1, size / 65536);
        for (std::size_t i = 0; i < size; i += stride) {
            if (std::isfinite(plane[i])) {
                sample.push_back(plane[i]);
            }
        }
        const auto level = static_cast<float>(sample.empty() ? 0.0 : median_of(sample));
        for (std::size_t i = 0; i < size; ++i) {
            if (!std::isfinite(plane[i])) {
                plane[i] = level;
                lacking[i] = 1;
            }
        }
    }
}

bool disc_lacks_data(const std::vector<std::uint8_t>& lacking, const GridBox& box, double x,
                     double y, double radius) {
    const auto left = static_cast<std::int64_t>(std::floor(x - radius));
    const auto right = static_cast<std::int64_t>(std::ceil(x + radius));
    const auto top = static_cast<std::int64_t>(std::floor(y - radius));
    const auto bottom = static_cast<std::int64_t>(std::ceil(y + radius));
    if (left < 0 || top < 0 || right > static_cast<std::int64_t>(box.width) ||
        bottom > static_cast<std::int64_t>(box.height)) {
        return true;
    }
    for (std::int64_t j = top; j < bottom; ++j) {
        for (std::int64_t i = left; i < right; ++i) {
            if (lacking[static_cast<std::size_t>(j) * box.width + static_cast<std::size_t>(i)] !=
                0) {
                return true;
            }
        }
    }
    return false;
}

/// The distance that counts as one in the weight of a pair, from the scatter along one axis.
double distance_unit(double scatter, PlacementScatter unit) {
    return unit == PlacementScatter::both_axes ? std::numbers::sqrt2 * scatter : scatter;
}

/// Drops the pairs that an affine map of the differences over the overlap rejects.
void reject_outliers(Overlap& overlap, PlacementScatter unit) {
    std::vector<Pair>& pairs = overlap.pairs;
    if (pairs.empty()) {
        return;
    }
    const std::size_t terms = pairs.size() >= 6 ? 3 : 1;
    std::vector<double> weight(pairs.size(), 1.0);
    std::vector<double> residual(pairs.size(), 0.0);
    for (std::size_t round = 0; round <= reweighting_rounds; ++round) {
        std::array<std::vector<double>, 2> fitted;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            Normal normal(terms);
            for (std::size_t k = 0; k < terms; ++k) {
                const std::array<std::size_t, 1> column{k};
                const std::array<double, 1> one{1.0};
                normal.add(column, one, 0.0, 1e-9);
            }
            for (std::size_t p = 0; p < pairs.size(); ++p) {
                const auto [u, w] = box_coordinates(overlap.common, pairs[p].ax, pairs[p].ay);
                const std::array<std::size_t, 3> columns{0, 1, 2};
                const std::array<double, 3> coefficients{1.0, u, w};
                const double d = axis == 0 ? pairs[p].bx - pairs[p].ax : pairs[p].by - pairs[p].ay;
                normal.add(std::span(columns).first(terms), std::span(coefficients).first(terms), d,
                           weight[p]);
            }
            fitted[axis] = solve(normal, false).x;
            if (fitted[axis].empty()) {
                return;
            }
        }
        std::vector<double> components;
        for (std::size_t p = 0; p < pairs.size(); ++p) {
            const auto [u, w] = box_coordinates(overlap.common, pairs[p].ax, pairs[p].ay);
            std::array<double, 2> r{};
            for (std::size_t axis = 0; axis < 2; ++axis) {
                const std::array<double, 3> coefficients{1.0, u, w};
                double model = 0.0;
                for (std::size_t k = 0; k < terms; ++k) {
                    model += fitted[axis][k] * coefficients[k];
                }
                const double d = axis == 0 ? pairs[p].bx - pairs[p].ax : pairs[p].by - pairs[p].ay;
                r[axis] = d - model;
                components.push_back(r[axis]);
            }
            residual[p] = std::hypot(r[0], r[1]);
        }
        const double scale =
            distance_unit(std::max(robust_scale(components), 2.0 * least_scatter), unit);
        if (round == reweighting_rounds) {
            break;
        }
        for (std::size_t p = 0; p < pairs.size(); ++p) {
            weight[p] = robust_weight(residual[p] / scale, round);
        }
    }
    std::vector<Pair> kept;
    for (std::size_t p = 0; p < pairs.size(); ++p) {
        if (weight[p] > 0.0) {
            kept.push_back(pairs[p]);
        }
    }
    overlap.rejected += pairs.size() - kept.size();
    pairs = std::move(kept);
}

/// The star pairs of an overlap.
void measure_overlap(Overlap& overlap, const std::vector<Field>& fields, const SkyGrid& grid,
                     const PlacementOptions& options, const ExecutionContext& context) {
    const Interpolation interpolation = options.interpolation;
    const Field& a = fields[overlap.a];
    const Field& b = fields[overlap.b];
    const GridBox& common = overlap.common;
    Image crop_a = detail::grid_crop(*a.image, a.outline, grid, common, interpolation,
                                     context.part(0.0, 0.25));
    Image crop_b = detail::grid_crop(*b.image, b.outline, grid, common, interpolation,
                                     context.part(0.25, 0.5));
    std::vector<std::uint8_t> lacking(common.width * common.height, 0);
    fill_missing(crop_a, lacking);
    fill_missing(crop_b, lacking);
    if (std::count(lacking.begin(), lacking.end(), std::uint8_t{0}) <
        static_cast<std::ptrdiff_t>(least_overlap_side * least_overlap_side)) {
        return;
    }
    const StarMeasurement found = measure_stars(crop_a, {}, context.part(0.5, 0.7));
    std::vector<StarPosition> positions;
    positions.reserve(found.stars.size());
    for (const MeasuredStar& star : found.stars) {
        positions.push_back(StarPosition{star.x, star.y});
    }
    if (positions.empty()) {
        return;
    }
    // Positions only: a small aperture and annulus, so that stars near the edges of a narrow
    // overlap count.
    StarPhotometryOptions near;
    near.aperture = 1.5;
    near.annulus_inner = 2.0;
    near.annulus_outer = 3.0;
    const StarPhotometryResult in_a =
        measure_star_fluxes(crop_a, positions, near, context.part(0.7, 0.85));
    StarPhotometryOptions searching = near;
    searching.search_radius = placement_search_radius;
    const StarPhotometryResult in_b =
        measure_star_fluxes(crop_b, positions, searching, context.part(0.85, 1.0));
    const double reach = std::max(in_a.annulus_outer, in_b.annulus_outer);
    const auto left = static_cast<double>(common.left);
    const auto top = static_cast<double>(common.top);
    for (std::size_t s = 0; s < positions.size(); ++s) {
        const StarPhotometry& first = in_a.stars[s];
        const StarPhotometry& second = in_b.stars[s];
        if (!first.usable() || !second.usable() ||
            disc_lacks_data(lacking, common, first.x, first.y, reach) ||
            disc_lacks_data(lacking, common, second.x, second.y, reach)) {
            continue;
        }
        overlap.pairs.push_back(
            Pair{first.x + left, first.y + top, second.x + left, second.y + top, 1.0});
    }
    reject_outliers(overlap, options.scatter);
}

/// The groups of fields that the overlaps tie together.
std::vector<std::size_t> groups_of(std::size_t count, const std::vector<Overlap>& overlaps) {
    std::vector<std::size_t> parent(count);
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    const auto root = [&parent](std::size_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    for (const Overlap& overlap : overlaps) {
        parent[root(overlap.a)] = root(overlap.b);
    }
    std::vector<std::size_t> group(count, none);
    std::size_t next = 0;
    std::vector<std::size_t> numbered(count, none);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t r = root(i);
        if (numbered[r] == none) {
            numbered[r] = next++;
        }
        group[i] = numbered[r];
    }
    return group;
}

/// The displacement of a field at a place of the grid by its terms.
PixelPosition displaced(const PlacementCorrection& correction, double x, double y) {
    return correction.displacement(x, y);
}

const char* model_text(PlacementModel model) {
    switch (model) {
    case PlacementModel::shift:
        return "shift";
    case PlacementModel::affine:
        return "affine";
    case PlacementModel::second_degree:
        return "second-degree";
    }
    return "affine";
}

} // namespace

const PlacementCorrection* FieldPlacement::find(const GridBox& box) const noexcept {
    for (const PlacementCorrection& correction : corrections) {
        if (correction.box == box) {
            return &correction;
        }
    }
    return nullptr;
}

const PlacementCorrection* RecordedPlacement::find(const GridBox& box) const noexcept {
    for (const PlacementCorrection& correction : corrections) {
        if (correction.box == box) {
            return &correction;
        }
    }
    return nullptr;
}

FieldPlacement refine_placement(std::span<const FieldImage> given, const SkyGrid& grid,
                                const PlacementOptions& options, const ExecutionContext& context) {
    if (given.size() < 2) {
        throw ProcessError("The placement is refined from the overlaps of two fields or more: "
                           "choose the fields of the mosaic.");
    }
    if (!grid.valid()) {
        throw ParameterError("the sky grid is not valid: its centre, scale or rotation is out of "
                             "range");
    }
    std::vector<Field> fields;
    for (const FieldImage& field : given) {
        const ImageMetadata& header = field.header ? *field.header : field.image->metadata();
        Field f;
        f.name = field.name;
        f.image = field.image;
        f.outline = field_outline(field.name, header, field.image->width(), field.image->height());
        f.box = field_box(grid, f.outline);
        f.on_grid = f.outline.placement && f.outline.placement->grid.same_as(grid);
        fields.push_back(std::move(f));
    }
    const std::size_t count = fields.size();

    // The overlaps and their pairs.
    std::vector<Overlap> overlaps;
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t j = i + 1; j < count; ++j) {
            const GridBox common = intersected(fields[i].box, fields[j].box);
            if (common.width >= least_overlap_side && common.height >= least_overlap_side) {
                overlaps.push_back(Overlap{i, j, common, {}, 0});
            }
        }
    }
    for (std::size_t o = 0; o < overlaps.size(); ++o) {
        const double share = 0.9 / static_cast<double>(overlaps.size());
        measure_overlap(
            overlaps[o], fields, grid, options,
            context.part(share * static_cast<double>(o), share * static_cast<double>(o + 1)));
    }
    context.report_progress(0.9);

    // The overlaps that tie their fields together, and what each field's pairs pin.
    std::vector<Overlap> used;
    for (const Overlap& overlap : overlaps) {
        if (overlap.pairs.size() >= placement_pair_minimum) {
            used.push_back(overlap);
        }
    }
    std::vector<std::size_t> pairs_of(count, 0);
    std::vector<std::array<std::size_t, 6>> sides(count, std::array<std::size_t, 6>{});
    for (const Overlap& overlap : used) {
        for (const Pair& pair : overlap.pairs) {
            for (const std::size_t f : {overlap.a, overlap.b}) {
                const bool first = f == overlap.a;
                const auto [u, w] = box_coordinates(fields[f].box, first ? pair.ax : pair.bx,
                                                    first ? pair.ay : pair.by);
                ++pairs_of[f];
                std::array<std::size_t, 6>& s = sides[f];
                s[0] += u < -1.0 / 3.0 ? std::size_t{1} : std::size_t{0};
                s[1] += u > 1.0 / 3.0 ? std::size_t{1} : std::size_t{0};
                s[2] += std::abs(u) <= 1.0 / 3.0 ? std::size_t{1} : std::size_t{0};
                s[3] += w < -1.0 / 3.0 ? std::size_t{1} : std::size_t{0};
                s[4] += w > 1.0 / 3.0 ? std::size_t{1} : std::size_t{0};
                s[5] += std::abs(w) <= 1.0 / 3.0 ? std::size_t{1} : std::size_t{0};
            }
        }
    }
    const std::vector<std::size_t> group = groups_of(count, used);
    const std::size_t groups = count == 0 ? 0 : *std::max_element(group.begin(), group.end()) + 1;

    FieldPlacement placement;
    PlacementReport& report = placement.report;
    report.grid = grid;
    report.model = options.model;
    report.gauge = options.gauge;
    report.groups = groups;
    const std::size_t terms = model_terms(options.model);
    for (std::size_t f = 0; f < count; ++f) {
        PlacedField placed;
        placed.name = fields[f].name;
        placed.correction.name = fields[f].name;
        placed.correction.box = fields[f].box;
        placed.pairs = pairs_of[f];
        placed.on_grid = fields[f].on_grid;
        placed.too_few = !placed.on_grid && pairs_of[f] < placement_pair_minimum;
        placed.group = group[f];
        const std::array<std::size_t, 6>& s = sides[f];
        const bool slope_x = s[0] >= placement_side_minimum && s[1] >= placement_side_minimum;
        const bool slope_y = s[3] >= placement_side_minimum && s[4] >= placement_side_minimum;
        if (terms > 1 && !placed.on_grid && !placed.too_few) {
            placed.slope_x_held = !slope_x;
            placed.slope_y_held = !slope_y;
        }
        if (terms > 3 && !placed.on_grid && !placed.too_few) {
            placed.curvature_held = !(slope_x && slope_y && s[2] >= placement_side_minimum &&
                                      s[5] >= placement_side_minimum);
        }
        report.fields.push_back(std::move(placed));
    }
    // The reference of each group without a field on the grid already.
    if (options.gauge == PlacementGauge::most_connected) {
        for (std::size_t g = 0; g < groups; ++g) {
            std::size_t best = none;
            bool anchored = false;
            for (std::size_t f = 0; f < count; ++f) {
                const PlacedField& field = report.fields[f];
                if (field.group != g) {
                    continue;
                }
                anchored = anchored || field.on_grid;
                if (!field.on_grid && !field.too_few &&
                    (best == none || field.pairs > report.fields[best].pairs)) {
                    best = f;
                }
            }
            if (!anchored && best != none) {
                report.fields[best].reference = true;
            }
        }
    }

    // The unknowns: per field, axis and term, a column, or none where the term is held.
    std::vector<std::array<std::array<std::size_t, 6>, 2>> column(count);
    std::size_t unknowns = 0;
    for (std::size_t f = 0; f < count; ++f) {
        const PlacedField& field = report.fields[f];
        const bool held = field.on_grid || field.too_few || field.reference;
        const std::array<std::size_t, 6>& s = sides[f];
        const bool slope_x = !field.slope_x_held;
        const bool slope_y = !field.slope_y_held;
        const std::array<bool, 6> free{true,
                                       slope_x,
                                       slope_y,
                                       slope_x && s[2] >= placement_side_minimum,
                                       slope_x && slope_y,
                                       slope_y && s[5] >= placement_side_minimum};
        for (std::size_t axis = 0; axis < 2; ++axis) {
            for (std::size_t t = 0; t < 6; ++t) {
                column[f][axis][t] = !held && t < terms && free[t] ? unknowns++ : none;
            }
        }
    }

    // The gauge constraints of the mean: per group, axis and term that every field of the group
    // has free with the terms it moves.
    struct Constraint {
        std::vector<std::size_t> columns;
        std::vector<double> coefficients;
    };
    std::vector<Constraint> constraints;
    if (options.gauge == PlacementGauge::mean) {
        for (std::size_t g = 0; g < groups; ++g) {
            for (std::size_t axis = 0; axis < 2; ++axis) {
                for (std::size_t t = 0; t < terms; ++t) {
                    Constraint constraint;
                    bool all = true;
                    for (std::size_t f = 0; f < count && all; ++f) {
                        if (report.fields[f].group != g) {
                            continue;
                        }
                        for (std::size_t k = 0; k < 6; ++k) {
                            if (moved_terms[t][k] && column[f][axis][k] == none) {
                                all = false;
                            }
                        }
                        if (all) {
                            constraint.columns.push_back(column[f][axis][t]);
                            constraint.coefficients.push_back(term_scale(t, fields[f].box));
                        }
                    }
                    if (all && !constraint.columns.empty()) {
                        // Relative to the largest, so that the weight holds for wide fields too:
                        // the scale of a curvature falls with the square of the width.
                        const double largest = *std::max_element(constraint.coefficients.begin(),
                                                                 constraint.coefficients.end());
                        for (double& coefficient : constraint.coefficients) {
                            coefficient /= largest;
                        }
                        constraints.push_back(std::move(constraint));
                    }
                }
            }
        }
    }

    // The rows of the pairs: along each axis the columns and coefficients of both fields.
    struct Row {
        std::size_t overlap = 0;
        std::size_t pair = 0;
        std::vector<std::size_t> columns;
        std::array<std::vector<double>, 1> coefficients;
        std::array<double, 2> target{};
    };
    std::vector<Row> rows;
    std::vector<std::array<std::vector<std::size_t>, 2>> row_columns;
    for (std::size_t o = 0; o < used.size(); ++o) {
        const Overlap& overlap = used[o];
        for (std::size_t p = 0; p < overlap.pairs.size(); ++p) {
            const Pair& pair = overlap.pairs[p];
            Row row;
            row.overlap = o;
            row.pair = p;
            const auto [ua, wa] = box_coordinates(fields[overlap.a].box, pair.ax, pair.ay);
            const auto [ub, wb] = box_coordinates(fields[overlap.b].box, pair.bx, pair.by);
            const std::array<double, 6> ba = basis(ua, wa);
            const std::array<double, 6> bb = basis(ub, wb);
            // The columns of the x axis; those of the y axis follow from them.
            std::array<std::vector<std::size_t>, 2> columns;
            for (std::size_t axis = 0; axis < 2; ++axis) {
                for (std::size_t t = 0; t < 6; ++t) {
                    if (column[overlap.a][axis][t] != none) {
                        columns[axis].push_back(column[overlap.a][axis][t]);
                        if (axis == 0) {
                            row.coefficients[0].push_back(ba[t]);
                        }
                    }
                }
                for (std::size_t t = 0; t < 6; ++t) {
                    if (column[overlap.b][axis][t] != none) {
                        columns[axis].push_back(column[overlap.b][axis][t]);
                        if (axis == 0) {
                            row.coefficients[0].push_back(-bb[t]);
                        }
                    }
                }
            }
            row.target = {pair.bx - pair.ax, pair.by - pair.ay};
            rows.push_back(std::move(row));
            row_columns.push_back(std::move(columns));
        }
    }

    // The reweighted solution.
    std::vector<double> weight(rows.size(), 1.0);
    Solved solved;
    double scatter = 0.0;
    const auto residuals = [&](const std::vector<double>& x) {
        std::vector<std::array<double, 2>> r(rows.size());
        for (std::size_t k = 0; k < rows.size(); ++k) {
            for (std::size_t axis = 0; axis < 2; ++axis) {
                double model = 0.0;
                for (std::size_t i = 0; i < row_columns[k][axis].size(); ++i) {
                    model += rows[k].coefficients[0][i] * x[row_columns[k][axis][i]];
                }
                r[k][axis] = model - rows[k].target[axis];
            }
        }
        return r;
    };
    if (unknowns > 0) {
        for (std::size_t round = 0; round <= reweighting_rounds; ++round) {
            Normal normal(unknowns);
            for (std::size_t u = 0; u < unknowns; ++u) {
                const std::array<std::size_t, 1> c{u};
                const std::array<double, 1> one{1.0};
                normal.add(c, one, 0.0, 1.0 / (prior_sigma * prior_sigma));
            }
            for (std::size_t k = 0; k < rows.size(); ++k) {
                for (std::size_t axis = 0; axis < 2; ++axis) {
                    if (!row_columns[k][axis].empty()) {
                        normal.add(row_columns[k][axis], rows[k].coefficients[0],
                                   rows[k].target[axis], weight[k]);
                    }
                }
            }
            double largest = 1.0;
            for (std::size_t u = 0; u < unknowns; ++u) {
                largest = std::max(largest, normal.a[u * unknowns + u]);
            }
            for (const Constraint& constraint : constraints) {
                normal.add(constraint.columns, constraint.coefficients, 0.0,
                           gauge_weight * largest);
            }
            solved = solve(normal, round == reweighting_rounds);
            if (solved.x.empty()) {
                throw ProcessError("The placement of the fields could not be solved from the "
                                   "stars of their overlaps. Reproject them as solved.");
            }
            const auto r = residuals(solved.x);
            std::vector<double> components;
            for (std::size_t k = 0; k < rows.size(); ++k) {
                if (weight[k] > 0.0) {
                    components.push_back(r[k][0]);
                    components.push_back(r[k][1]);
                }
            }
            scatter = components.empty() ? 0.0 : robust_scale(components);
            if (round == reweighting_rounds) {
                break;
            }
            const double scale = distance_unit(std::max(scatter, least_scatter), options.scatter);
            for (std::size_t k = 0; k < rows.size(); ++k) {
                weight[k] = robust_weight(std::hypot(r[k][0], r[k][1]) / scale, round);
            }
        }
    }
    report.scatter = scatter;
    context.report_progress(0.95);

    // The corrections, their errors and the largest displacement over each box.
    for (std::size_t f = 0; f < count; ++f) {
        PlacedField& field = report.fields[f];
        for (std::size_t axis = 0; axis < 2; ++axis) {
            std::array<double, 6>& target = axis == 0 ? field.correction.x : field.correction.y;
            for (std::size_t t = 0; t < 6; ++t) {
                const std::size_t c = column[f][axis][t];
                target[t] = c == none ? 0.0 : solved.x[c];
            }
            const std::size_t c0 = column[f][axis][0];
            const double error = c0 == none || solved.variance.empty()
                                     ? 0.0
                                     : scatter * std::sqrt(std::max(0.0, solved.variance[c0]));
            (axis == 0 ? field.error_x : field.error_y) = error;
        }
        const GridBox& box = field.correction.box;
        for (int j = 0; j <= 4; ++j) {
            for (int i = 0; i <= 4; ++i) {
                const PixelPosition d = displaced(
                    field.correction,
                    static_cast<double>(box.left) + static_cast<double>(box.width) * i / 4.0,
                    static_cast<double>(box.top) + static_cast<double>(box.height) * j / 4.0);
                field.largest = std::max(field.largest, std::hypot(d.x, d.y));
            }
        }
        placement.corrections.push_back(field.correction);
    }

    // The overlaps before and after.
    std::size_t row = 0;
    std::vector<double> afters;
    for (const Overlap& overlap : overlaps) {
        PlacedOverlap placed;
        placed.first = overlap.a;
        placed.second = overlap.b;
        placed.rejected = overlap.rejected;
        const bool in_use = overlap.pairs.size() >= placement_pair_minimum;
        double before = 0.0;
        double after = 0.0;
        for (std::size_t p = 0; p < overlap.pairs.size(); ++p) {
            const bool kept = !in_use || weight[row + p] > 0.0;
            if (!kept) {
                ++placed.rejected;
                continue;
            }
            const Pair& pair = overlap.pairs[p];
            const PixelPosition da =
                displaced(report.fields[overlap.a].correction, pair.ax, pair.ay);
            const PixelPosition db =
                displaced(report.fields[overlap.b].correction, pair.bx, pair.by);
            before += (pair.bx - pair.ax) * (pair.bx - pair.ax) +
                      (pair.by - pair.ay) * (pair.by - pair.ay);
            const double ex = pair.bx + db.x - pair.ax - da.x;
            const double ey = pair.by + db.y - pair.ay - da.y;
            after += ex * ex + ey * ey;
            ++placed.pairs;
        }
        if (in_use) {
            row += overlap.pairs.size();
        }
        if (placed.pairs > 0) {
            placed.rms_before = std::sqrt(before / static_cast<double>(placed.pairs));
            placed.rms_after = std::sqrt(after / static_cast<double>(placed.pairs));
            afters.push_back(placed.rms_after);
        } else {
            placed.rms_before = std::numeric_limits<double>::quiet_NaN();
            placed.rms_after = std::numeric_limits<double>::quiet_NaN();
        }
        placed.rms_before_arcsec = placed.rms_before * grid.scale;
        placed.rms_after_arcsec = placed.rms_after * grid.scale;
        report.overlaps.push_back(placed);
    }
    const double typical = afters.empty() ? 0.0 : median_of(afters);
    for (PlacedOverlap& overlap : report.overlaps) {
        overlap.disagrees = overlap.pairs >= placement_pair_minimum &&
                            overlap.rms_after > disagreement_least &&
                            overlap.rms_after > disagreement_factor * typical;
    }

    // The cautions.
    for (const PlacedField& field : report.fields) {
        if (field.on_grid) {
            report.cautions.push_back(
                field.name +
                " lies on this sky grid already: it keeps its place and is copied, not "
                "resampled again, and the other fields are placed against it. To refine its "
                "placement too, undo its reprojection and reproject all fields together.");
        } else if (field.too_few) {
            report.cautions.push_back(
                field.name + ": its overlaps give " + std::to_string(field.pairs) +
                (field.pairs == 1 ? " star pair" : " star pairs") +
                ", too few to measure its placement (at least " +
                std::to_string(placement_pair_minimum) + "); it keeps its solution.");
        }
    }
    if (groups > 1) {
        report.cautions.push_back(
            "The fields fall into " + std::to_string(groups) +
            " groups that no overlap with stars ties together: each group is placed on its own, "
            "and the groups keep the errors of their solutions against each other.");
    }
    for (const PlacedOverlap& overlap : report.overlaps) {
        if (overlap.disagrees) {
            report.cautions.push_back(
                "The stars of " + report.fields[overlap.first].name + " and " +
                report.fields[overlap.second].name + " still lie " + rounded(overlap.rms_after, 2) +
                " px apart after the refinement (typically " + rounded(typical, 2) +
                " px): check their solutions, or choose the second-degree model for a distortion "
                "they lack.");
        }
    }
    context.report_progress(1.0);
    return placement;
}

std::string placement_correction_line(const PlacementCorrection& correction) {
    const GridBox& box = correction.box;
    const PixelPosition centre =
        correction.displacement(static_cast<double>(box.left) + static_cast<double>(box.width) / 2,
                                static_cast<double>(box.top) + static_cast<double>(box.height) / 2);
    double largest = 0.0;
    for (int j = 0; j <= 4; ++j) {
        for (int i = 0; i <= 4; ++i) {
            const PixelPosition d = correction.displacement(
                static_cast<double>(box.left) + static_cast<double>(box.width) * i / 4.0,
                static_cast<double>(box.top) + static_cast<double>(box.height) * j / 4.0);
            largest = std::max(largest, std::hypot(d.x, d.y));
        }
    }
    return correction.name + " moved by " + rounded(centre.x, 3) + ", " + rounded(centre.y, 3) +
           " px at the centre, at most " + rounded(largest, 3) + " px";
}

std::vector<std::string> placement_report_lines(const PlacementReport& report) {
    std::vector<std::string> lines;
    std::size_t measured = 0;
    for (const PlacedOverlap& overlap : report.overlaps) {
        measured += overlap.pairs >= placement_pair_minimum ? std::size_t{1} : std::size_t{0};
    }
    lines.push_back(std::string(sky_grid_label) + ": placement refined from the stars of " +
                    std::to_string(measured) + (measured == 1 ? " overlap" : " overlaps") + " (" +
                    model_text(report.model) + " model, " +
                    (report.gauge == PlacementGauge::mean ? "mean of the fields as the gauge"
                                                          : "the most connected field as the "
                                                            "gauge") +
                    "); scatter of a pair " + rounded(report.scatter, 3) + " px.");
    for (const PlacedField& field : report.fields) {
        std::string line = field.name + ": ";
        if (field.on_grid) {
            line += "on the grid already, keeps its place";
        } else if (field.too_few) {
            line += "too few star pairs, keeps its solution";
        } else if (field.reference) {
            line += "reference, keeps its solution";
        } else {
            const GridBox& box = field.correction.box;
            const PixelPosition centre = field.correction.displacement(
                static_cast<double>(box.left) + static_cast<double>(box.width) / 2,
                static_cast<double>(box.top) + static_cast<double>(box.height) / 2);
            line += "moved by " + rounded(centre.x, 3) + ", " + rounded(centre.y, 3) +
                    " px at the centre (error " + rounded(field.error_x, 3) + ", " +
                    rounded(field.error_y, 3) + " px), at most " + rounded(field.largest, 3) +
                    " px";
            std::vector<std::string> held;
            if (field.slope_x_held) {
                held.emplace_back("the slopes along x");
            }
            if (field.slope_y_held) {
                held.emplace_back("the slopes along y");
            }
            if (field.curvature_held && !(field.slope_x_held && field.slope_y_held)) {
                held.emplace_back("curvature");
            }
            if (!held.empty()) {
                line += "; held: ";
                for (std::size_t i = 0; i < held.size(); ++i) {
                    line += (i == 0 ? "" : i + 1 == held.size() ? " and " : ", ") + held[i];
                }
            }
        }
        line += "; " + std::to_string(field.pairs) +
                (field.pairs == 1 ? " star pair." : " star pairs.");
        lines.push_back(std::move(line));
    }
    for (const PlacedOverlap& overlap : report.overlaps) {
        std::string line =
            report.fields[overlap.first].name + " and " + report.fields[overlap.second].name + ": ";
        if (overlap.pairs == 0) {
            line += "no star pairs.";
        } else {
            line += std::to_string(overlap.pairs) +
                    (overlap.pairs == 1 ? " star pair " : " star pairs ") +
                    rounded(overlap.rms_before, 3) + " px (" +
                    rounded(overlap.rms_before_arcsec, 2) + " arcsec) apart before, " +
                    rounded(overlap.rms_after, 3) + " px (" + rounded(overlap.rms_after_arcsec, 2) +
                    " arcsec) after (root mean square)";
            if (overlap.rejected > 0) {
                line += ", " + std::to_string(overlap.rejected) + " rejected";
            }
            line += overlap.disagrees ? "; disagree." : ".";
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::string placement_solution_text(const SkyGrid& grid,
                                    std::span<const PlacementCorrection> fields) {
    const auto number = [](double value) { return detail::shortest_real_text(value); };
    std::string text = "grid " + number(grid.centre.ra) + " " + number(grid.centre.dec) + " " +
                       number(grid.scale) + " " + number(grid.rotation);
    for (const PlacementCorrection& field : fields) {
        text += "\nfield " + detail::integer_text(field.box.left) + " " +
                detail::integer_text(field.box.top) + " " + std::to_string(field.box.width) + " " +
                std::to_string(field.box.height);
        for (const double term : field.x) {
            text += " " + number(term);
        }
        for (const double term : field.y) {
            text += " " + number(term);
        }
        text += " " + field.name;
    }
    return text;
}

std::optional<RecordedPlacement>
parse_placement_solution(std::string_view text, std::string& problem, std::size_t* where) {
    RecordedPlacement recorded;
    std::size_t offset = 0;
    bool first = true;
    const auto fail = [&](std::string message) -> std::optional<RecordedPlacement> {
        problem = std::move(message);
        if (where != nullptr) {
            *where = offset;
        }
        return std::nullopt;
    };
    while (offset <= text.size()) {
        const std::size_t end = std::min(text.find('\n', offset), text.size());
        std::string_view line = text.substr(offset, end - offset);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        std::size_t at = 0;
        const auto word = [&line, &at]() -> std::string_view {
            while (at < line.size() && line[at] == ' ') {
                ++at;
            }
            const std::size_t start = at;
            while (at < line.size() && line[at] != ' ') {
                ++at;
            }
            return line.substr(start, at - start);
        };
        const auto real = [&]() -> std::optional<double> { return detail::parse_real(word()); };
        if (line.find_first_not_of(' ') == std::string_view::npos) {
            if (end >= text.size()) {
                break;
            }
            offset = end + 1;
            continue;
        }
        const std::string_view kind = word();
        if (first) {
            if (kind != "grid") {
                return fail("The corrections begin with their grid: grid <RA> <Dec> <scale> "
                            "<rotation>.");
            }
            const auto ra = real();
            const auto dec = real();
            const auto scale = real();
            const auto rotation = real();
            if (!ra || !dec || !scale || !rotation) {
                return fail("The grid line needs four numbers: RA, Dec, scale and rotation.");
            }
            recorded.grid = SkyGrid{{*ra, *dec}, *scale, *rotation};
            if (!recorded.grid.valid()) {
                return fail("The grid of the corrections is not valid.");
            }
            first = false;
        } else {
            if (kind != "field") {
                return fail("Each line after the grid describes a field: field <left> <top> "
                            "<width> <height>, six terms along x, six along y, and its name.");
            }
            PlacementCorrection field;
            const auto left = detail::parse_integer(word());
            const auto top = detail::parse_integer(word());
            const auto width = detail::parse_integer(word());
            const auto height = detail::parse_integer(word());
            if (!left || !top || !width || !height || *width <= 0 || *height <= 0) {
                return fail("A field line needs its box: left, top, width and height.");
            }
            field.box = GridBox{*left, *top, static_cast<std::size_t>(*width),
                                static_cast<std::size_t>(*height)};
            for (std::array<double, 6>* terms : {&field.x, &field.y}) {
                for (double& term : *terms) {
                    const auto value = real();
                    if (!value || std::abs(*value) > 1e6) {
                        return fail("A field line needs six terms along x and six along y, in "
                                    "pixels of the grid.");
                    }
                    term = *value;
                }
            }
            while (at < line.size() && line[at] == ' ') {
                ++at;
            }
            field.name = std::string(line.substr(at));
            if (recorded.find(field.box) != nullptr) {
                return fail("Two fields of the corrections have the same box.");
            }
            recorded.corrections.push_back(std::move(field));
        }
        if (end >= text.size()) {
            break;
        }
        offset = end + 1;
    }
    if (first) {
        offset = 0;
        return fail("The corrections are empty: apply the step with the placement refined from "
                    "the stars of the overlaps.");
    }
    return recorded;
}

} // namespace starbench
