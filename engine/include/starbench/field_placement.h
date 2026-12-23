// SPDX-License-Identifier: GPL-3.0-or-later

// The refinement of where the fields of a mosaic land on their sky grid (starbench/sky_mosaic.h)
// from the stars of their overlaps: one correction per field (PlacementCorrection), found by one
// joint solution over all overlaps, which Reproject to Sky Grid takes into its map from the grid
// into the field, so that each field is resampled once. docs/methods/mosaic-placement.md describes
// the method and its sources.
//
// Every overlap of two fields is put onto the grid twice, once from each field by its solution
// alone, and the stars found in both give pairs of positions, P_a and P_b, where the two
// solutions put the same star. The corrections D_a and D_b of the fields must bring them
// together: D_a(P_a) - D_b(P_b) = P_b - P_a, along each axis. A weighted, iteratively reweighted
// least squares over all pairs of all overlaps solves the terms of every field together, so
// that errors do not grow along a chain of fields. The model of each field: a shift, an affine
// correction (shift, scale, rotation and shear) or a second-degree one; what its overlaps cannot
// pin is held at 0: a slope along which its stars do not lie on both sides of its centre, a
// curvature without stars across its middle, the whole correction of a field with fewer than
// three pairs. The gauge (a correction common to all fields leaves the pairs as they are): the
// corrections average to none, or the field with the most star pairs in its overlaps keeps its
// solution; groups that hang together through no overlap are solved each on its own. A field that
// lies on the grid already is not resampled again: it keeps its place and the others are measured
// against it.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// What a field's correction may hold.
enum class PlacementModel {
    /// A shift.
    shift,
    /// A shift and the slopes along both axes: scale, rotation and shear.
    affine,
    /// With the second-degree terms as well, for a distortion that the solutions left.
    second_degree,
};

/// Which correction is none in each group of fields.
enum class PlacementGauge {
    /// The mean of the corrections is none: their mean shift, and their mean slope and curvature
    /// where every field of the group has them free.
    mean,
    /// The field with the most star pairs in its overlaps keeps its solution.
    most_connected,
};

/// The unit in which the distance of a star pair from the fit is measured where its weight is
/// found. The scatter s of the pairs is taken along one axis; the distance goes over both.
enum class PlacementScatter {
    /// sqrt(2) s, the scatter in both directions together: pairs that scatter as the others do
    /// keep nearly their full weight.
    both_axes,
    /// s: every pair counts as further off, so that pairs far off lose their weight sooner.
    one_axis,
};

/// How refine_placement solves.
struct PlacementOptions {
    PlacementModel model = PlacementModel::affine;
    PlacementGauge gauge = PlacementGauge::mean;
    PlacementScatter scatter = PlacementScatter::both_axes;
    /// The interpolation with which the overlaps are put onto the grid to find the stars: that of
    /// the fields later. The ringing limit is always the default (ReprojectionOptions).
    Interpolation interpolation = default_interpolation;
};

/// The fewest star pairs in its overlaps for a field's correction to be measured; a field with
/// fewer keeps its solution.
inline constexpr std::size_t placement_pair_minimum = 3;

/// The fewest star pairs on each side of a field's centre (beyond a third of the way to its edge)
/// for a slope along that axis to be measured, and in the middle third for a curvature.
inline constexpr std::size_t placement_side_minimum = 5;

/// How far apart the solutions may put a star for it to be paired, in pixels of the grid: plate
/// solutions agree far better; a larger difference means a wrong solution.
inline constexpr double placement_search_radius = 12.0;

/// One field's correction and what it rests on.
struct PlacedField {
    std::string name;
    /// The correction; its box is the field's box by its solution alone.
    PlacementCorrection correction;
    /// The standard error of the shift at the centre of the box along x and y, in pixels of the
    /// grid; 0 for a field that keeps its solution.
    double error_x = 0.0;
    double error_y = 0.0;
    /// The largest displacement over the box, in pixels of the grid.
    double largest = 0.0;
    /// Star pairs in its overlaps (after the rejection of outliers).
    std::size_t pairs = 0;
    /// The field keeps its solution: it lies on the grid already, it is the reference, or its
    /// overlaps gave too few pairs.
    bool on_grid = false;
    bool reference = false;
    bool too_few = false;
    /// What its overlaps could not pin and stays 0, besides the model's own limits.
    bool slope_x_held = false;
    bool slope_y_held = false;
    bool curvature_held = false;
    /// The group of fields it hangs together with (from 0).
    std::size_t group = 0;
};

/// One overlap and how well the corrections bring its stars together.
struct PlacedOverlap {
    /// The two fields by their index in the report.
    std::size_t first = 0;
    std::size_t second = 0;
    /// The star pairs used, and those rejected as outliers.
    std::size_t pairs = 0;
    std::size_t rejected = 0;
    /// The root mean square distance of the pairs on the grid before and after the corrections,
    /// in pixels of the grid (as Match Fields gives it over its own pairs, which can be others) and
    /// in arcseconds.
    double rms_before = 0.0;
    double rms_after = 0.0;
    double rms_before_arcsec = 0.0;
    double rms_after_arcsec = 0.0;
    /// The pairs still lie further apart than the others: the two fields' stars do not agree
    /// (a wrong solution, a distortion the model lacks, or different seeing).
    bool disagrees = false;
};

/// What refine_placement found.
struct PlacementReport {
    SkyGrid grid;
    PlacementModel model = PlacementModel::affine;
    PlacementGauge gauge = PlacementGauge::mean;
    std::vector<PlacedField> fields;
    std::vector<PlacedOverlap> overlaps;
    /// The number of groups of fields that hang together through overlaps with stars.
    std::size_t groups = 0;
    /// The scatter of one pair's distance along an axis after the corrections, pixels of the grid.
    double scatter = 0.0;
    std::vector<std::string> cautions;
};

/// The corrections of all fields and the report.
struct FieldPlacement {
    std::vector<PlacementCorrection> corrections;
    PlacementReport report;

    /// The correction of the field whose box by its solution alone is the box; null for none.
    [[nodiscard]] const PlacementCorrection* find(const GridBox& box) const noexcept;
};

/// Refines the placement of the fields (plate-solved images, on the grid already or not) on the
/// grid. Throws ProcessError (with what to do) for fewer than two fields, a field without a
/// solution or with a grid box the grid does not reach, and ProcessCancelled.
[[nodiscard]] FieldPlacement refine_placement(std::span<const FieldImage> fields,
                                              const SkyGrid& grid, const PlacementOptions& options,
                                              const ExecutionContext& context = {});

/// The report as lines of text: every field's correction with its error and what was held, every
/// overlap's distance before and after.
[[nodiscard]] std::vector<std::string> placement_report_lines(const PlacementReport& report);

/// The one-line summary of a field's correction: the shift at its centre and the largest
/// displacement, in pixels of the grid.
[[nodiscard]] std::string placement_correction_line(const PlacementCorrection& correction);

/// The corrections as the text of the parameter that records them, a line per field: "grid" with
/// the grid's centre RA and Dec, scale and rotation, then "field" with the box (left, top, width,
/// height), the six terms along x, the six along y and the name. Exact: the numbers are written
/// as the shortest text that reads back as the same double.
[[nodiscard]] std::string placement_solution_text(const SkyGrid& grid,
                                                  std::span<const PlacementCorrection> fields);

/// The corrections a text of placement_solution_text holds, and the grid they belong to; empty
/// with the problem (and where it lies, as an offset into the text) where it cannot be read.
struct RecordedPlacement {
    SkyGrid grid;
    std::vector<PlacementCorrection> corrections;

    [[nodiscard]] const PlacementCorrection* find(const GridBox& box) const noexcept;
};
[[nodiscard]] std::optional<RecordedPlacement>
parse_placement_solution(std::string_view text, std::string& problem, std::size_t* where = nullptr);

} // namespace starbench
