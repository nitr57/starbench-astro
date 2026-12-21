// SPDX-License-Identifier: GPL-3.0-or-later

// Contour lines of a map of a quantity over the field (FieldMap, starbench/star_field.h), as the
// map of Star Measurement draws them: lines at round values, each carrying its value where there
// is room.
//
// Levels. The lines lie at the multiples of the smallest step of 1, 2 or 5 times a power of ten
// that gives at most fifteen lines within the map's range, and never closer than the scatter of
// a map value (FieldMap::scatter): lines closer than that would trace the scatter of the stars. A
// map whose range is within what that scatter alone gives is flat and has no line: in maps of
// pure noise, made as field_map makes them, the range is about 5 times the scatter and seldom
// above 6.5 times, so a range below 6.5 times the scatter is called flat.
//
// Lines. Marching squares on a grid four times finer than the map's cells, over the whole image,
// whose nodes take the map's values as FieldMap::value_at interpolates them (bilinearly between
// the cell centres, held beyond the outermost ones); a crossing lies where the values of a
// cell's side, interpolated linearly, reach the level. A cell whose corners alternate above and
// below the level is split by its centre value, the mean of its corners. The segments are joined
// into lines, open ones from border to border and closed ones.
//
// Labels. Each line carries its value at one place, a long one at up to three, where a box of the
// label's size centred on the line lies within the map and clear of every other label and of the
// obstacles given (the marked star), and where it can, of the other lines. The places tried are
// spread along the line from its middle outwards; a line shorter than one and a half labels, or
// with no such place, carries none. The size of a label is given by the caller, so that the
// placement does not depend on fonts in tests.

#pragma once

#include <starbench/star_field.h>

#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <cstddef>
#include <functional>
#include <vector>

namespace starbench::app {

/// The flat rule: a range below this many times the scatter of a map value is flat.
inline constexpr double flat_range_in_scatters = 6.5;
/// Lines are at least this many times the scatter of a map value apart: a band is never
/// narrower than what one value of the map is known to.
inline constexpr double least_step_in_scatters = 1.0;
/// At most this many lines. With steps of 1, 2 and 5 a map beyond the flat rule whose scatter
/// does not hold the lines back gets between 6 and 15.
inline constexpr std::size_t most_contour_lines = 15;

/// The smallest of 1, 2 and 5 times a power of ten at or above value (positive and finite).
[[nodiscard]] double round_step(double value);

/// The decimals that write the multiples of a step exactly: 1 for 0.1 and 0.2, 2 for 0.05.
[[nodiscard]] int step_decimals(double step);

/// The levels of the lines of a map with the range and scatter given (all in one unit).
struct ContourLevels {
    /// From the lowest; empty for a flat map.
    std::vector<double> levels;
    /// The step between them; 0 for a flat map.
    double step = 0.0;
    /// The decimals of the labels.
    int decimals = 0;
    /// Whether the range is within the scatter (flat_range_in_scatters).
    bool flat = true;
};

/// The levels strictly between minimum and maximum. A range that is not finite or not above 0 is
/// flat; a scatter that is not finite counts as 0.
[[nodiscard]] ContourLevels contour_levels(double minimum, double maximum, double scatter);

/// One contour line: its level and its points in pixels of the image, a closed line without its
/// first point repeated.
struct ContourLine {
    double level = 0.0;
    std::vector<QPointF> points;
    bool closed = false;
};

/// The lines of the map of an image of width x height pixels at the levels, which are in the
/// map's units times factor (the scale for widths in arcseconds).
[[nodiscard]] std::vector<ContourLine> contour_lines(const FieldMap& map, std::size_t width,
                                                     std::size_t height,
                                                     const std::vector<double>& levels,
                                                     double factor = 1.0);

/// The levels and the lines of a map, the values times factor.
struct FieldContours {
    ContourLevels levels;
    std::vector<ContourLine> lines;
    /// The map's range and scatter, times factor.
    double minimum = 0.0;
    double maximum = 0.0;
    double scatter = 0.0;
};

[[nodiscard]] FieldContours field_contours(const FieldMap& map, std::size_t width,
                                           std::size_t height, double factor = 1.0);

/// A label of a line: its value as written and its box.
struct ContourLabel {
    double level = 0.0;
    QString text;
    QRectF box;
};

/// The labels of lines whose points are already where they are drawn (in the coordinates of
/// area); size_of gives the size of a label's box for its text; obstacles are kept clear.
[[nodiscard]] std::vector<ContourLabel>
place_contour_labels(const std::vector<ContourLine>& lines, int decimals, const QRectF& area,
                     const std::function<QSizeF(const QString&)>& size_of,
                     const std::vector<QRectF>& obstacles = {});

} // namespace starbench::app
