// SPDX-License-Identifier: GPL-3.0-or-later

// The contour lines of the map of Star Measurement as data: the levels at round steps and the
// flat rule, the lines' geometry on maps whose lines are known, and the labels' values and
// places for boxes of a size given here, so that nothing depends on fonts.

#include "field_contours.h"

#include <starbench/star_field.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

using starbench::FieldMap;
using starbench::app::contour_levels;
using starbench::app::contour_lines;
using starbench::app::ContourLabel;
using starbench::app::ContourLine;
using starbench::app::place_contour_labels;
using starbench::app::round_step;
using starbench::app::step_decimals;

namespace {

/// A map of columns x rows cells whose value at the centre of a cell is value(column, row).
template <typename Value> FieldMap made_map(std::size_t columns, std::size_t rows, Value value) {
    FieldMap map;
    map.columns = columns;
    map.rows = rows;
    for (std::size_t row = 0; row < rows; ++row) {
        for (std::size_t column = 0; column < columns; ++column) {
            map.values.push_back(value(static_cast<double>(column), static_cast<double>(row)));
        }
    }
    map.minimum = *std::min_element(map.values.begin(), map.values.end());
    map.maximum = *std::max_element(map.values.begin(), map.values.end());
    map.neighbours = 9;
    map.scatter = 0.0;
    return map;
}

/// Labels of 8 units a character and 14 high.
QSizeF box_of(const QString& text) { return {8.0 * static_cast<double>(text.size()) + 8.0, 14.0}; }

/// A vertical line at x from top to bottom, with a point every step.
ContourLine vertical(double level, double x, double top, double bottom, double step = 5.0) {
    ContourLine line;
    line.level = level;
    for (double y = top; y <= bottom + 1e-9; y += step) {
        line.points.emplace_back(x, y);
    }
    return line;
}

bool overlap(const std::vector<ContourLabel>& labels) {
    for (std::size_t i = 0; i < labels.size(); ++i) {
        for (std::size_t j = i + 1; j < labels.size(); ++j) {
            if (labels[i].box.intersects(labels[j].box)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST_CASE("contours: round steps and their decimals", "[app][field_contours]") {
    CHECK(round_step(0.07) == Catch::Approx(0.1));
    CHECK(round_step(0.1) == Catch::Approx(0.1));
    CHECK(round_step(0.3 / 3.0) == Catch::Approx(0.1));
    CHECK(round_step(0.11) == Catch::Approx(0.2));
    CHECK(round_step(0.25) == Catch::Approx(0.5));
    CHECK(round_step(0.0042) == Catch::Approx(0.005));
    CHECK(round_step(3.0) == Catch::Approx(5.0));
    CHECK(round_step(6.0) == Catch::Approx(10.0));
    CHECK(step_decimals(0.1) == 1);
    CHECK(step_decimals(0.2) == 1);
    CHECK(step_decimals(0.05) == 2);
    CHECK(step_decimals(0.005) == 3);
    CHECK(step_decimals(2.0) == 0);
    CHECK(step_decimals(50.0) == 0);
}

TEST_CASE("contours: up to fifteen levels at round values, none for a flat map",
          "[app][field_contours]") {
    // The owner's examples: FWHM from 1.17 to 1.73, eccentricity from 0.43 to 0.72.
    auto levels = contour_levels(1.17, 1.73, 0.01);
    CHECK_FALSE(levels.flat);
    CHECK(levels.step == Catch::Approx(0.05));
    CHECK(levels.decimals == 2);
    REQUIRE(levels.levels.size() == 11);
    for (std::size_t i = 0; i < 11; ++i) {
        CHECK(levels.levels[i] == Catch::Approx(1.2 + 0.05 * static_cast<double>(i)));
    }
    levels = contour_levels(0.43, 0.72, 0.005);
    CHECK(levels.step == Catch::Approx(0.02));
    CHECK(levels.decimals == 2);
    REQUIRE(levels.levels.size() == 14);
    CHECK(levels.levels.front() == Catch::Approx(0.44));
    CHECK(levels.levels.back() == Catch::Approx(0.70));

    // Never closer than the scatter of a value.
    levels = contour_levels(1.0, 2.0, 0.1);
    CHECK(levels.step == Catch::Approx(0.1));
    REQUIRE(levels.levels.size() == 9);
    CHECK(levels.levels.front() == Catch::Approx(1.1));
    levels = contour_levels(1.0, 2.0, 0.12);
    CHECK(levels.step == Catch::Approx(0.2));
    REQUIRE(levels.levels.size() == 4);
    CHECK(levels.levels.front() == Catch::Approx(1.2));
    // No level at the extremes themselves.
    levels = contour_levels(1.0, 1.6, 0.0);
    CHECK(levels.step == Catch::Approx(0.05));
    CHECK(levels.levels.size() == 11);

    // Flat: a range within 6.5 times the scatter, no range, or none known.
    CHECK(contour_levels(2.0, 2.05, 0.01).flat);
    CHECK(contour_levels(2.0, 2.05, 0.01).levels.empty());
    CHECK_FALSE(contour_levels(2.0, 2.07, 0.01).flat);
    CHECK(contour_levels(2.0, 2.0, 0.0).flat);
    CHECK(contour_levels(std::nan(""), 2.0, 0.0).flat);
    // A scatter that is not known does not hold the lines back.
    CHECK(contour_levels(1.0, 2.0, std::nan("")).levels.size() == 9);

    // At most fifteen, and at least one, for any range beyond the flat rule.
    for (double range = 0.0101; range < 1000.0; range *= 1.37) {
        for (const double scatter : {0.0, range / 20.0, range / 6.6}) {
            const auto found = contour_levels(3.21, 3.21 + range, scatter);
            CAPTURE(range, scatter);
            CHECK_FALSE(found.flat);
            CHECK(found.levels.size() >= 1);
            CHECK(found.levels.size() <= starbench::app::most_contour_lines);
            CHECK(found.step >= scatter);
        }
    }
}

TEST_CASE("contours: lines follow the map's values", "[app][field_contours]") {
    // Values growing to the right: 1.0, 1.1, 1.2, 1.3 at the centres of four columns of an image
    // of 400 x 300 pixels, at x 50, 150, 250, 350.
    const FieldMap ramp = made_map(4, 3, [](double column, double) { return 1.0 + 0.1 * column; });
    std::vector<ContourLine> lines = contour_lines(ramp, 400, 300, {1.15});
    REQUIRE(lines.size() == 1);
    CHECK_FALSE(lines[0].closed);
    CHECK(lines[0].level == 1.15);
    for (const QPointF& point : lines[0].points) {
        CHECK(point.x() == Catch::Approx(200.0));
    }
    // From border to border.
    const double first = lines[0].points.front().y();
    const double last = lines[0].points.back().y();
    CHECK(std::min(first, last) == Catch::Approx(0.0).margin(1e-9));
    CHECK(std::max(first, last) == Catch::Approx(300.0));
    // In the units shown: the same line for the level times the factor.
    lines = contour_lines(ramp, 400, 300, {2.3}, 2.0);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].points.front().x() == Catch::Approx(200.0));
    // Beyond the outermost centres the map is held: a level there has no line, nor one outside.
    CHECK(contour_lines(ramp, 400, 300, {1.0, 1.31, 0.9}).empty());

    // A peak: closed lines around it, every point at the level.
    const FieldMap peak = made_map(7, 5, [](double column, double row) {
        return 2.0 - 0.1 * ((column - 3.0) * (column - 3.0) + (row - 2.0) * (row - 2.0));
    });
    lines = contour_lines(peak, 700, 500, {1.85, 1.65});
    REQUIRE(lines.size() == 2);
    for (const ContourLine& line : lines) {
        CAPTURE(line.level);
        CHECK(line.closed);
        CHECK(line.points.size() > 8);
        for (const QPointF& point : line.points) {
            CHECK(peak.value_at(point.x(), point.y(), 700, 500) ==
                  Catch::Approx(line.level).epsilon(1e-9));
        }
    }

    // A saddle: values high at two opposite corners. Every line ends at the border or closes,
    // and every point lies at its level.
    const FieldMap saddle =
        made_map(2, 2, [](double column, double row) { return column == row ? 1.0 : 0.0; });
    lines = contour_lines(saddle, 200, 200, {0.25, 0.5, 0.75});
    CHECK(lines.size() >= 3);
    for (const ContourLine& line : lines) {
        for (const QPointF& point : line.points) {
            CHECK(saddle.value_at(point.x(), point.y(), 200, 200) ==
                  Catch::Approx(line.level).epsilon(1e-9));
        }
        if (!line.closed) {
            for (const QPointF& end : {line.points.front(), line.points.back()}) {
                const bool at_border = end.x() < 1e-9 || end.y() < 1e-9 || end.x() > 200.0 - 1e-9 ||
                                       end.y() > 200.0 - 1e-9;
                CHECK(at_border);
            }
        }
    }
    // An empty map has no line.
    CHECK(contour_lines(FieldMap{}, 400, 300, {1.0}).empty());
}

TEST_CASE("contours: labels carry the values where there is room", "[app][field_contours]") {
    const QRectF area(0.0, 0.0, 400.0, 300.0);
    // One line down the middle: its value at its middle.
    std::vector<ContourLabel> labels =
        place_contour_labels({vertical(1.2, 200.0, 0.0, 300.0)}, 1, area, box_of);
    REQUIRE(labels.size() == 1);
    CHECK(labels[0].text == QStringLiteral("1.2"));
    CHECK(labels[0].level == 1.2);
    CHECK(labels[0].box == QRectF(200.0 - 16.0, 150.0 - 7.0, 32.0, 14.0));

    // The marked star in the way: the label moves along the line, clear of it.
    const QRectF star(189.0, 139.0, 22.0, 22.0);
    labels = place_contour_labels({vertical(1.2, 200.0, 0.0, 300.0)}, 1, area, box_of, {star});
    REQUIRE(labels.size() == 1);
    CHECK_FALSE(labels[0].box.intersects(star));
    CHECK(labels[0].box.center().x() == Catch::Approx(200.0));
    CHECK(labels[0].box.center().y() == Catch::Approx(120.0));

    // Two lines close together: both labelled, and the labels do not overlap.
    labels = place_contour_labels(
        {vertical(1.2, 200.0, 0.0, 300.0), vertical(1.3, 212.0, 0.0, 300.0)}, 1, area, box_of);
    REQUIRE(labels.size() == 2);
    CHECK_FALSE(overlap(labels));
    QStringList texts;
    for (const ContourLabel& label : labels) {
        texts << label.text;
        CHECK(area.contains(label.box));
    }
    texts.sort();
    CHECK(texts == QStringList{QStringLiteral("1.2"), QStringLiteral("1.3")});

    // Two lines apart: each at its middle, clear of the other line.
    labels = place_contour_labels(
        {vertical(0.45, 100.0, 0.0, 300.0), vertical(0.5, 300.0, 0.0, 300.0)}, 2, area, box_of);
    REQUIRE(labels.size() == 2);
    for (const ContourLabel& label : labels) {
        CHECK(label.box.center().y() == Catch::Approx(150.0));
    }
    CHECK(labels[0].text == QStringLiteral("0.45"));

    // A long line, back and forth across the map: up to three labels, far apart.
    ContourLine winding;
    winding.level = 2.0;
    for (double y = 20.0; y <= 280.0; y += 5.0) {
        winding.points.emplace_back(20.0, y);
    }
    for (double x = 25.0; x <= 380.0; x += 5.0) {
        winding.points.emplace_back(x, 280.0);
    }
    for (double y = 275.0; y >= 20.0; y -= 5.0) {
        winding.points.emplace_back(380.0, y);
    }
    labels = place_contour_labels({winding}, 0, area, box_of);
    CHECK(labels.size() >= 2);
    CHECK(labels.size() <= 3);
    CHECK_FALSE(overlap(labels));
    for (const ContourLabel& label : labels) {
        CHECK(label.text == QStringLiteral("2"));
    }

    // A line too short to carry its value, and one that leaves no room inside the area.
    CHECK(place_contour_labels({vertical(1.0, 200.0, 140.0, 160.0)}, 1, area, box_of).empty());
    CHECK(place_contour_labels({vertical(1.0, 2.0, 0.0, 300.0)}, 1, area, box_of).empty());
}
