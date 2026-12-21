// SPDX-License-Identifier: GPL-3.0-or-later

// Shapes of selections (starbench/selection_shape.h) and Document::select_shape: the coverage of
// rectangles (exact), ellipses and polygons against a brute-force count of many points per
// pixel, symmetry, clipping at the image's edges, self-crossing polygons by the non-zero rule,
// degenerate shapes, large polygons, thread independence; the selection steps with every
// combination, feathering, the history (also on disk), the refusals and the descriptions; and
// the time for an image of 6000 x 4000 pixels.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::shape_coverage;
using starbench::ShapeKind;
using starbench::ShapePoint;
using starbench::StepKind;
using starbench::test::identical;
using starbench::test::reference_mix;
using starbench::test::weight_image;

namespace {

/// How far a coverage may be from the true area: half a step of the sub-scanlines per nearly
/// horizontal edge through a pixel, here at most two, and a little for the reference's own
/// sampling.
constexpr double sampled_tolerance = 2.0 / (2.0 * starbench::shape_sub_scanlines) + 0.01;

double sum_of(const Image& image) {
    double sum = 0.0;
    for (const float sample : image.samples()) {
        sum += sample;
    }
    return sum;
}

/// Whether a point is inside the polygon by the non-zero winding rule, counted straightforwardly
/// from the signed crossings of a ray to the right.
bool inside_polygon(const std::vector<ShapePoint>& points, double x, double y) {
    int winding = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const ShapePoint& a = points[i];
        const ShapePoint& b = points[(i + 1) % points.size()];
        if ((a.y <= y) == (b.y <= y)) {
            continue;
        }
        const double cross_x = a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y);
        if (cross_x > x) {
            winding += b.y > a.y ? 1 : -1;
        }
    }
    return winding != 0;
}

/// The coverage of every pixel counted with n x n points per pixel.
template <typename Inside>
Image reference_coverage(std::size_t width, std::size_t height, const Inside& inside,
                         std::size_t n = 48) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            std::size_t count = 0;
            for (std::size_t j = 0; j < n; ++j) {
                for (std::size_t i = 0; i < n; ++i) {
                    const double px = static_cast<double>(x) +
                                      (static_cast<double>(i) + 0.5) / static_cast<double>(n);
                    const double py = static_cast<double>(y) +
                                      (static_cast<double>(j) + 0.5) / static_cast<double>(n);
                    count += inside(px, py) ? 1U : 0U;
                }
            }
            image.at(x, y) =
                static_cast<float>(static_cast<double>(count) / static_cast<double>(n * n));
        }
    }
    return image;
}

/// The largest difference between two single-channel images of one size.
double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.width() == b.width());
    REQUIRE(a.height() == b.height());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.samples().size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
    }
    return largest;
}

bool all_zero(const Image& image) {
    return std::all_of(image.samples().begin(), image.samples().end(),
                       [](float sample) { return sample == 0.0F; });
}

bool same_samples(std::span<const float> a, std::span<const float> b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](float x, float y) {
               return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
           });
}

std::vector<ShapePoint> regular_polygon(double cx, double cy, double radius, std::size_t corners,
                                        double turn = 0.0) {
    std::vector<ShapePoint> points;
    for (std::size_t i = 0; i < corners; ++i) {
        const double angle =
            turn + 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(corners);
        points.push_back({cx + radius * std::cos(angle), cy + radius * std::sin(angle)});
    }
    return points;
}

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

TEST_CASE("a rectangle covers each pixel by the exact area of the overlap", "[selection][shape]") {
    const Image coverage = shape_coverage(SelectionShape::rectangle(2.25, 1.5, 5.75, 4.0), 8, 6);
    REQUIRE(coverage.channels() == 1);
    REQUIRE(coverage.width() == 8);
    REQUIRE(coverage.height() == 6);
    CHECK(coverage.at(2, 1) == 0.375F); // 0.75 x 0.5
    CHECK(coverage.at(3, 1) == 0.5F);
    CHECK(coverage.at(5, 1) == 0.375F);
    CHECK(coverage.at(2, 2) == 0.75F);
    CHECK(coverage.at(3, 2) == 1.0F);
    CHECK(coverage.at(4, 3) == 1.0F);
    CHECK(coverage.at(5, 3) == 0.75F);
    CHECK(coverage.at(3, 4) == 0.0F); // the bottom edge lies on the row's top
    CHECK(coverage.at(1, 2) == 0.0F);
    CHECK(coverage.at(6, 2) == 0.0F);
    CHECK(coverage.at(0, 0) == 0.0F);
    CHECK(std::abs(sum_of(coverage) - 3.5 * 2.5) < 1e-5);

    // The corners in any order.
    CHECK(
        identical(coverage, shape_coverage(SelectionShape::rectangle(5.75, 4.0, 2.25, 1.5), 8, 6)));
    CHECK(
        identical(coverage, shape_coverage(SelectionShape::rectangle(2.25, 4.0, 5.75, 1.5), 8, 6)));

    // Within one pixel.
    const Image small = shape_coverage(SelectionShape::rectangle(1.2, 1.1, 1.7, 1.5), 3, 3);
    CHECK(std::abs(small.at(1, 1) - 0.2F) < 1e-6F);
    CHECK(std::abs(sum_of(small) - 0.2) < 1e-6);

    // The whole image, exactly 1 everywhere.
    const Image whole = shape_coverage(SelectionShape::rectangle(0, 0, 8, 6), 8, 6);
    CHECK(std::all_of(whole.samples().begin(), whole.samples().end(),
                      [](float sample) { return sample == 1.0F; }));
}

TEST_CASE("a rotated rectangle keeps its centre and clips its corners at the image edge",
          "[selection][shape]") {
    auto shape = SelectionShape::rectangle(34, 24, 6, 16);
    for (double degrees : {-38.0, 15.0, 90.0, 180.0}) {
        CAPTURE(degrees);
        shape.rotation = degrees;
        const double angle = degrees * std::numbers::pi / 180;
        const auto inside = [&](double x, double y) {
            const double u = (x - 20) * std::cos(angle) + (y - 20) * std::sin(angle);
            const double v = (y - 20) * std::cos(angle) - (x - 20) * std::sin(angle);
            return std::abs(u) < 14 && std::abs(v) < 4;
        };
        const auto actual = shape_coverage(shape, 40, 40);
        CHECK(std::abs(sum_of(actual) - 224) < 0.1);
        CHECK(largest_difference(actual, reference_coverage(40, 40, inside)) <= sampled_tolerance);
        CHECK(largest_difference(shape_coverage(shape, 24, 23),
                                 reference_coverage(24, 23, inside)) <= sampled_tolerance);
    }
    auto fractional = SelectionShape::rectangle(3.125, 4.25, 8.875, 5.75);
    fractional.rotation = -90;
    CHECK(identical(shape_coverage(fractional, 12, 12),
                    shape_coverage(SelectionShape::rectangle(5.25, 2.125, 6.75, 7.875), 12, 12)));
    shape.rotation = std::numeric_limits<double>::quiet_NaN();
    CHECK(starbench::shape_problem(shape));
    auto line = SelectionShape::rectangle(1, 2, 1, 25);
    line.rotation = 37;
    CHECK(sum_of(shape_coverage(line, 40, 40)) == 0.0);
}

TEST_CASE("an ellipse covers each pixel by its area, sampled along y", "[selection][shape]") {
    // A circle of radius 10 at (20, 20).
    const Image circle = shape_coverage(SelectionShape::ellipse(10, 10, 30, 30), 40, 40);
    CHECK(std::abs(sum_of(circle) - std::numbers::pi * 100.0) < 0.05);
    CHECK(circle.at(20, 20) == 1.0F);
    CHECK(circle.at(13, 20) == 1.0F);
    CHECK(circle.at(0, 0) == 0.0F);
    CHECK(circle.at(9, 20) == 0.0F);
    const Image reference = reference_coverage(40, 40, [](double x, double y) {
        return (x - 20.0) * (x - 20.0) + (y - 20.0) * (y - 20.0) < 100.0;
    });
    CHECK(largest_difference(circle, reference) <= sampled_tolerance);

    // Mirror symmetry about both axes through the centre, and the transpose within the
    // sampling along y.
    double mirrored = 0.0;
    double transposed = 0.0;
    for (std::size_t y = 0; y < 40; ++y) {
        for (std::size_t x = 0; x < 40; ++x) {
            mirrored = std::max(
                mirrored, std::abs(static_cast<double>(circle.at(x, y)) - circle.at(39 - x, y)));
            mirrored = std::max(
                mirrored, std::abs(static_cast<double>(circle.at(x, y)) - circle.at(x, 39 - y)));
            transposed = std::max(transposed,
                                  std::abs(static_cast<double>(circle.at(x, y)) - circle.at(y, x)));
        }
    }
    CHECK(mirrored < 1e-6);
    CHECK(transposed <= sampled_tolerance);

    // An ellipse wider than high, off the pixel grid.
    const Image wide = shape_coverage(SelectionShape::ellipse(3.3, 5.6, 41.9, 21.2), 48, 30);
    const Image wide_reference = reference_coverage(48, 30, [](double x, double y) {
        const double u = (x - 22.6) / 19.3;
        const double v = (y - 13.4) / 7.8;
        return u * u + v * v < 1.0;
    });
    CHECK(largest_difference(wide, wide_reference) <= sampled_tolerance);
    CHECK(std::abs(sum_of(wide) - std::numbers::pi * 19.3 * 7.8) < 0.1);
}

TEST_CASE("a rotated ellipse follows its local axes, including across the image edge",
          "[selection][shape]") {
    for (double degrees : {-45.0, 27.0, 90.0}) {
        const double angle = degrees * std::numbers::pi / 180.0;
        for (double centre : {20.0, 2.0}) {
            CAPTURE(degrees, centre);
            const auto shape = SelectionShape::ellipse(6, centre - 4, 34, centre + 4, degrees);
            const Image actual = shape_coverage(shape, 40, 40);
            const Image reference = reference_coverage(40, 40, [&](double x, double y) {
                const double u = ((x - 20) * std::cos(angle) + (y - centre) * std::sin(angle)) / 14;
                const double v = ((y - centre) * std::cos(angle) - (x - 20) * std::sin(angle)) / 4;
                return u * u + v * v < 1.0;
            });
            CHECK(largest_difference(actual, reference) <= sampled_tolerance);
            if (centre == 20.0) {
                CHECK(std::abs(sum_of(actual) - 56 * std::numbers::pi) < 0.1);
            }
            if (degrees == 90.0) {
                const auto upright = SelectionShape::ellipse(16, centre - 14, 24, centre + 14);
                CHECK(identical(actual, shape_coverage(upright, 40, 40)));
            }
        }
    }
    const auto invalid =
        SelectionShape::ellipse(0, 0, 6, 4, std::numeric_limits<double>::infinity());
    CHECK(starbench::shape_problem(invalid));
}

TEST_CASE("a polygon covers each pixel by its area, inside by the non-zero rule",
          "[selection][shape]") {
    // A square with edges on multiples of 1/16 gives exactly the rectangle's coverage.
    const std::vector<ShapePoint> square{{2.25, 1.5}, {5.75, 1.5}, {5.75, 4.0}, {2.25, 4.0}};
    const Image rectangle = shape_coverage(SelectionShape::rectangle(2.25, 1.5, 5.75, 4.0), 8, 6);
    CHECK(largest_difference(shape_coverage(SelectionShape::polygon(square), 8, 6), rectangle) <
          1e-6);
    // In the other direction, and as a lasso.
    const std::vector<ShapePoint> reversed(square.rbegin(), square.rend());
    CHECK(identical(shape_coverage(SelectionShape::polygon(square), 8, 6),
                    shape_coverage(SelectionShape::polygon(reversed), 8, 6)));
    CHECK(identical(shape_coverage(SelectionShape::polygon(square), 8, 6),
                    shape_coverage(SelectionShape::lasso(square), 8, 6)));

    // A triangle off the grid against the reference, and its area.
    const std::vector<ShapePoint> triangle{{3.3, 2.7}, {27.1, 9.4}, {11.8, 22.6}};
    const Image covered = shape_coverage(SelectionShape::polygon(triangle), 32, 26);
    const Image reference = reference_coverage(
        32, 26, [&](double x, double y) { return inside_polygon(triangle, x, y); });
    CHECK(largest_difference(covered, reference) <= sampled_tolerance);
    const double area = 0.5 * std::abs((27.1 - 3.3) * (22.6 - 2.7) - (11.8 - 3.3) * (9.4 - 2.7));
    CHECK(std::abs(sum_of(covered) - area) < 0.05);

    // Twice around the same square selects it once.
    std::vector<ShapePoint> twice = square;
    twice.insert(twice.end(), square.begin(), square.end());
    CHECK(largest_difference(shape_coverage(SelectionShape::polygon(twice), 8, 6), rectangle) <
          1e-6);

    // A figure eight selects both loops; a pentagram also its centre, where it winds twice.
    const std::vector<ShapePoint> eight{{2, 2}, {14, 14}, {14, 2}, {2, 14}};
    const Image bow = shape_coverage(SelectionShape::polygon(eight), 16, 16);
    CHECK(bow.at(3, 8) == 1.0F);
    CHECK(bow.at(12, 8) == 1.0F);
    CHECK(bow.at(8, 3) == 0.0F);
    CHECK(largest_difference(bow, reference_coverage(16, 16, [&](double x, double y) {
                                 return inside_polygon(eight, x, y);
                             })) <= sampled_tolerance);
    std::vector<ShapePoint> star;
    for (std::size_t i = 0; i < 5; ++i) {
        const double angle =
            -std::numbers::pi / 2.0 + 4.0 * std::numbers::pi * static_cast<double>(i) / 5.0;
        star.push_back({20.0 + 15.0 * std::cos(angle), 20.0 + 15.0 * std::sin(angle)});
    }
    const Image pentagram = shape_coverage(SelectionShape::polygon(star), 40, 40);
    CHECK(pentagram.at(20, 20) == 1.0F);
    CHECK(largest_difference(pentagram, reference_coverage(40, 40, [&](double x, double y) {
                                 return inside_polygon(star, x, y);
                             })) <= sampled_tolerance);
}

TEST_CASE("shapes are clipped at the edges of the image", "[selection][shape]") {
    // Partly outside: what is inside is covered as if the image went on.
    const Image corner = shape_coverage(SelectionShape::rectangle(-5, -5, 3.5, 2.5), 6, 5);
    CHECK(corner.at(0, 0) == 1.0F);
    CHECK(corner.at(3, 0) == 0.5F);
    CHECK(corner.at(3, 2) == 0.25F);
    CHECK(corner.at(4, 0) == 0.0F);
    CHECK(std::abs(sum_of(corner) - 3.5 * 2.5) < 1e-6);

    const Image disk = shape_coverage(SelectionShape::ellipse(-12, -8, 12, 16), 20, 20);
    const Image disk_reference = reference_coverage(
        20, 20, [](double x, double y) { return x * x + (y - 4.0) * (y - 4.0) < 144.0; });
    CHECK(largest_difference(disk, disk_reference) <= sampled_tolerance);

    // A polygon reaching far out on every side.
    const std::vector<ShapePoint> wide{{-1000, 5.5}, {12.3, -800}, {900, 9.25}, {7.7, 2000}};
    const Image clipped = shape_coverage(SelectionShape::polygon(wide), 24, 18);
    CHECK(largest_difference(clipped, reference_coverage(24, 18, [&](double x, double y) {
                                 return inside_polygon(wide, x, y);
                             })) <= sampled_tolerance);

    // Wholly outside, also just beyond each edge.
    for (const SelectionShape& outside :
         {SelectionShape::rectangle(-10, -10, -1, -1), SelectionShape::rectangle(6, 0, 9, 5),
          SelectionShape::rectangle(0, 5, 6, 9), SelectionShape::ellipse(-4, 0, 0, 5),
          SelectionShape::ellipse(0, 5, 6, 8), SelectionShape::polygon({{7, 1}, {9, 1}, {8, 4}}),
          SelectionShape::polygon({{-3, -3}, {-1, -3}, {-2, -1}})}) {
        CAPTURE(static_cast<int>(outside.kind));
        CHECK(all_zero(shape_coverage(outside, 6, 5)));
    }
    // An image wholly inside a shape.
    const Image inside = shape_coverage(SelectionShape::ellipse(-100, -100, 106, 105), 6, 5);
    CHECK(std::all_of(inside.samples().begin(), inside.samples().end(),
                      [](float sample) { return sample == 1.0F; }));
}

TEST_CASE("degenerate shapes cover nothing, and invalid ones are refused", "[selection][shape]") {
    for (const SelectionShape& empty :
         {SelectionShape::rectangle(2, 1, 2, 4), SelectionShape::rectangle(1, 3, 5, 3),
          SelectionShape::rectangle(3, 3, 3, 3), SelectionShape::ellipse(2, 1, 2, 4),
          SelectionShape::ellipse(1, 3, 5, 3), SelectionShape::polygon({}),
          SelectionShape::polygon({{1, 1}}), SelectionShape::polygon({{1, 1}, {4, 4}}),
          SelectionShape::polygon({{1, 1}, {2, 2}, {4, 4}}),
          SelectionShape::polygon({{1, 1}, {5, 1}, {3, 1}}),
          SelectionShape::lasso({{2, 2}, {2, 2}, {2, 2}, {2, 2}})}) {
        CAPTURE(static_cast<int>(empty.kind), empty.points.size());
        CHECK_FALSE(starbench::shape_problem(empty));
        CHECK(all_zero(shape_coverage(empty, 6, 5)));
    }

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    CHECK_THAT(*starbench::shape_problem(SelectionShape{ShapeKind::rectangle, {{1, 1}}}),
               ContainsSubstring("two opposite corners"));
    CHECK(starbench::shape_problem(SelectionShape{ShapeKind::ellipse, {{1, 1}, {2, 2}, {3, 3}}}));
    CHECK_THAT(*starbench::shape_problem(SelectionShape::polygon({{1, 1}, {nan, 2}, {3, 1}})),
               ContainsSubstring("Point 2"));
    CHECK(starbench::shape_problem(SelectionShape::rectangle(0, 0, infinity, 2)));
    CHECK(starbench::shape_problem(SelectionShape::lasso({{1, 1}, {2e9, 2}, {3, 1}})));
    CHECK_THROWS_AS(shape_coverage(SelectionShape::rectangle(0, 0, nan, 2), 4, 4),
                    std::invalid_argument);
    CHECK_THROWS_AS(shape_coverage(SelectionShape::rectangle(0, 0, 2, 2), 0, 4),
                    std::invalid_argument);

    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(shape_coverage(SelectionShape::ellipse(0, 0, 4, 4), 8, 8, cancelled),
                    starbench::ProcessCancelled);
}

TEST_CASE("large polygons, and results that do not depend on the threads", "[selection][shape]") {
    // A regular polygon of 200000 corners on a circle of radius 1000 is the circle to within
    // a millionth of a pixel.
    const auto start = std::chrono::steady_clock::now();
    const Image polygon = shape_coverage(
        SelectionShape::lasso(regular_polygon(1050.5, 1040.25, 1000.0, 200000)), 2100, 2090);
    const double polygon_seconds = seconds_since(start);
    const Image circle =
        shape_coverage(SelectionShape::ellipse(50.5, 40.25, 2050.5, 2040.25), 2100, 2090);
    CHECK(largest_difference(polygon, circle) < 1e-4);
    WARN("200000 corners on 2100 x 2090 pixels: " << polygon_seconds << " s");
    CHECK(polygon_seconds < 10.0);

    // A star of many spikes that cross many rows.
    const std::vector<ShapePoint> spikes = [] {
        std::vector<ShapePoint> points;
        for (std::size_t i = 0; i < 2000; ++i) {
            const double angle = 2.0 * std::numbers::pi * static_cast<double>(i) / 2000.0;
            const double radius = i % 2 == 0 ? 300.0 : 40.0;
            points.push_back({320.0 + radius * std::cos(angle), 310.0 + radius * std::sin(angle)});
        }
        return points;
    }();
    ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    ExecutionContext many_threads;
    many_threads.thread_limit = 7;
    for (const SelectionShape& shape :
         {SelectionShape::polygon(spikes), SelectionShape::ellipse(13.3, 17.1, 600.2, 590.9),
          SelectionShape::rectangle(13.3, 17.1, 600.2, 590.9)}) {
        CAPTURE(static_cast<int>(shape.kind));
        CHECK(identical(shape_coverage(shape, 640, 620, one_thread),
                        shape_coverage(shape, 640, 620, many_threads)));
    }
}

TEST_CASE("select_shape makes the selection as a step of the history",
          "[document][selection][shape]") {
    const Image image = starbench::test::varied_image(40, 30, 3, 5);
    const SelectionShape shape = SelectionShape::ellipse(4.5, 3.25, 31.75, 26.0);
    const Image coverage = shape_coverage(shape, 40, 30);

    Document document(image);
    document.select_shape(shape, 0.0, SelectionCombination::replace);
    REQUIRE(document.selection().has_value());
    CHECK(document.selection()->enabled());
    CHECK_FALSE(document.selection()->inverted());
    CHECK(identical(*document.selection()->image(), coverage));
    REQUIRE(document.history().size() == 1);
    const starbench::HistoryStep& step = document.history()[0];
    CHECK(step.kind == StepKind::set_selection);
    CHECK(step.description == "Ellipse selection");
    CHECK_FALSE(step.replayable);
    CHECK_FALSE(step.process.has_value());
    CHECK(document.process_sequence().steps.empty());
    // The pixels do not change.
    CHECK(same_samples(document.render()->samples(), image.samples()));

    document.undo();
    CHECK_FALSE(document.selection().has_value());
    document.redo();
    REQUIRE(document.selection().has_value());
    CHECK(identical(*document.selection()->image(), coverage));

    // Every combination, against the mixing rule, with a selection that is inverted or not,
    // switched on or off.
    const Image stored = weight_image(40, 30, 9);
    for (const SelectionCombination combination :
         {SelectionCombination::replace, SelectionCombination::add, SelectionCombination::subtract,
          SelectionCombination::intersect}) {
        for (const bool inverted : {false, true}) {
            for (const bool enabled : {true, false}) {
                CAPTURE(static_cast<int>(combination), inverted, enabled);
                Document combined(image);
                combined.set_selection(stored);
                if (inverted) {
                    combined.invert_selection();
                }
                combined.set_selection_enabled(enabled);
                combined.select_shape(shape, 0.0, combination);
                const auto& selection = combined.selection();
                REQUIRE(selection.has_value());
                CHECK(selection->enabled());
                if (combination == SelectionCombination::replace) {
                    CHECK_FALSE(selection->inverted());
                    CHECK(identical(*selection->image(), coverage));
                    continue;
                }
                CHECK(selection->inverted() == inverted);
                const bool to_one = (combination == SelectionCombination::add) != inverted;
                const bool complement = combination == SelectionCombination::intersect;
                std::vector<float> expected(stored.samples().size());
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    const auto r = static_cast<double>(coverage.samples()[i]);
                    expected[i] = reference_mix(stored.samples()[i], to_one ? 1.0F : 0.0F,
                                                complement ? 1.0 - r : r);
                }
                CHECK(same_samples(selection->image()->samples(), expected));
                // The weights are the set operations on the weights w before and r.
                for (std::size_t y = 0; y < 30; ++y) {
                    for (std::size_t x = 0; x < 40; ++x) {
                        const double s = stored.at(x, y);
                        const double w = inverted ? 1.0 - s : s;
                        const double r = coverage.at(x, y);
                        const double want =
                            combination == SelectionCombination::add        ? w + (1.0 - w) * r
                            : combination == SelectionCombination::subtract ? w * (1.0 - r)
                                                                            : w * r;
                        CAPTURE(x, y);
                        REQUIRE(std::abs(selection->weight(x, y) - want) <= 1e-6);
                    }
                }
                combined.undo();
                CHECK(identical(*combined.selection()->image(), stored));
                CHECK(combined.selection()->inverted() == inverted);
                CHECK(combined.selection()->enabled() == enabled);
            }
        }
    }

    // Without a selection: subtract takes the shape away from everything.
    for (const SelectionCombination combination :
         {SelectionCombination::add, SelectionCombination::subtract,
          SelectionCombination::intersect}) {
        CAPTURE(static_cast<int>(combination));
        Document fresh(image);
        fresh.select_shape(shape, 0.0, combination);
        REQUIRE(fresh.selection().has_value());
        CHECK(identical(*fresh.selection()->image(), coverage));
        CHECK(fresh.selection()->inverted() == (combination == SelectionCombination::subtract));
    }
}

TEST_CASE("select_shape feathers, describes its steps and refuses what it cannot do",
          "[document][selection][shape]") {
    const Image image = starbench::test::varied_image(48, 36, 1, 3);
    const SelectionShape shape = SelectionShape::rectangle(8.5, 6.5, 30.25, 25.75);

    // Feathering is gaussian_blur of the coverage, limited to 0..1.
    Document document(image);
    document.select_shape(shape, 2.5, SelectionCombination::replace);
    Image blurred = shape_coverage(shape, 48, 36);
    const starbench::Process& blur = *starbench::find_process("gaussian_blur");
    starbench::ParameterSet parameters = blur.default_parameters();
    parameters.set("radius", 2.5);
    blur.apply(blurred, parameters);
    for (float& sample : blurred.samples()) {
        sample = std::clamp(sample, 0.0F, 1.0F);
    }
    blurred.metadata() = {};
    CHECK(identical(*document.selection()->image(), blurred));
    CHECK(document.history().back().description == "Rectangle selection (feather 2.5 px)");

    // The words of each kind and combination.
    const struct {
        SelectionShape shape;
        SelectionCombination combination;
        const char* description;
    } steps[] = {
        {SelectionShape::polygon({{1, 1}, {9, 2}, {4, 8}}), SelectionCombination::replace,
         "Polygon selection"},
        {SelectionShape::lasso({{1, 1}, {9, 2}, {4, 8}}), SelectionCombination::replace,
         "Lasso selection"},
        {SelectionShape::rectangle(1, 1, 5, 5), SelectionCombination::add,
         "Add a rectangle to the selection"},
        {SelectionShape::ellipse(1, 1, 5, 5), SelectionCombination::subtract,
         "Subtract an ellipse from the selection"},
        {SelectionShape::polygon({{1, 1}, {9, 2}, {4, 8}}), SelectionCombination::intersect,
         "Intersect the selection with a polygon"},
        {SelectionShape::lasso({{1, 1}, {9, 2}, {4, 8}}), SelectionCombination::add,
         "Add a lasso shape to the selection"},
    };
    for (const auto& entry : steps) {
        document.select_shape(entry.shape, 0.0, entry.combination);
        CHECK(document.history().back().description == entry.description);
        CHECK(document.history().back().kind == StepKind::set_selection);
    }

    // An empty shape: replace selects nothing, add keeps the weights.
    const Image before = *document.selection()->image();
    document.select_shape(SelectionShape::rectangle(60, 60, 70, 70), 0.0,
                          SelectionCombination::add);
    CHECK(identical(*document.selection()->image(), before));
    document.select_shape(SelectionShape::rectangle(60, 60, 70, 70), 0.0,
                          SelectionCombination::replace);
    CHECK(all_zero(*document.selection()->image()));

    // Refusals leave the document as it was.
    const std::size_t steps_before = document.history().size();
    const Image kept = *document.selection()->image();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const double feather : {0.1, -1.0, 5000.5, nan}) {
        CAPTURE(feather);
        CHECK_THROWS_MATCHES(document.select_shape(shape, feather, SelectionCombination::replace),
                             DocumentError,
                             Catch::Matchers::MessageMatches(ContainsSubstring("feather")));
    }
    CHECK_THROWS_AS(document.select_shape(SelectionShape::polygon({{1, 1}, {nan, 2}, {3, 4}}), 0.0,
                                          SelectionCombination::replace),
                    DocumentError);
    CHECK_THROWS_AS(document.select_shape(SelectionShape{ShapeKind::rectangle, {{1, 2}}}, 0.0,
                                          SelectionCombination::replace),
                    DocumentError);
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(document.select_shape(shape, 3.0, SelectionCombination::add, cancelled),
                    starbench::ProcessCancelled);
    CHECK(document.history().size() == steps_before);
    CHECK(identical(*document.selection()->image(), kept));
}

TEST_CASE("shape selections come back from disk exactly", "[document][selection][shape]") {
    HistorySettings settings;
    settings.memory_budget = 0;
    settings.directory = starbench::test::fresh_directory("selection_shape_disk");
    settings.recompute_limit = -1.0;
    const HistoryStorage storage(settings);
    Document document(starbench::test::varied_image(64, 48, 3, 2), storage);
    document.select_shape(SelectionShape::ellipse(3, 4, 50, 40), 1.5,
                          SelectionCombination::replace);
    const Image first = *document.selection()->image();
    document.select_shape(SelectionShape::lasso({{10, 10}, {60, 12}, {33, 47}, {5, 30}}), 0.0,
                          SelectionCombination::subtract);
    const Image second = *document.selection()->image();
    document.select_shape(SelectionShape::rectangle(0, 0, 32, 48), 0.0,
                          SelectionCombination::intersect);
    const Image third = *document.selection()->image();
    storage.wait_until_idle();
    REQUIRE(document.history_disk() > 0);
    CHECK(document.state_info(1).location == starbench::StateLocation::disk);
    document.undo();
    CHECK(identical(*document.selection()->image(), second));
    document.undo();
    CHECK(identical(*document.selection()->image(), first));
    document.undo();
    CHECK_FALSE(document.selection().has_value());
    document.move_to(3);
    CHECK(identical(*document.selection()->image(), third));
}

TEST_CASE("shape selections of an image of 6000 x 4000 pixels are quick",
          "[document][selection][shape]") {
    Document document(Image(6000, 4000, 1));
    const std::vector<ShapePoint> lasso = regular_polygon(3000.0, 2000.0, 1800.0, 5000, 0.3);
    const struct {
        const char* name;
        SelectionShape shape;
        double feather;
        SelectionCombination combination;
    } runs[] = {
        {"rectangle", SelectionShape::rectangle(100.5, 200.25, 5900.75, 3800.5), 0.0,
         SelectionCombination::replace},
        {"ellipse", SelectionShape::ellipse(100.5, 200.25, 5900.75, 3800.5), 0.0,
         SelectionCombination::add},
        {"lasso of 5000 points", SelectionShape::lasso(lasso), 0.0, SelectionCombination::subtract},
        {"ellipse feathered by 5 px", SelectionShape::ellipse(500, 400, 5500, 3600), 5.0,
         SelectionCombination::intersect},
    };
    for (const auto& run : runs) {
        const auto start = std::chrono::steady_clock::now();
        document.select_shape(run.shape, run.feather, run.combination);
        const double seconds = seconds_since(start);
        WARN(run.name << " on 6000 x 4000 pixels: " << seconds << " s");
        CHECK(seconds < 5.0);
    }
    const auto start = std::chrono::steady_clock::now();
    const Image coverage = shape_coverage(SelectionShape::lasso(lasso), 6000, 4000);
    const double seconds = seconds_since(start);
    WARN("coverage of a lasso of 5000 points on 6000 x 4000 pixels: " << seconds << " s");
    CHECK(seconds < 3.0);
    CHECK(coverage.at(3000, 2000) == 1.0F);
}

TEST_CASE("select_shape feathers beyond radius 100 as Gaussian Blur does",
          "[document][selection][shape]") {
    // A small rectangle on a wide image: at 101 the coverage blurred beyond radius 100 (by the
    // wide sums) and limited to 0..1, the samples beyond the reach 0 exactly; at 5000 the same.
    const Image image = starbench::test::varied_image(1200, 40, 1, 4);
    const SelectionShape shape = SelectionShape::rectangle(10.5, 5.5, 20.25, 30.75);
    const starbench::Process& blur = *starbench::find_process("gaussian_blur");
    for (const double feather : {101.0, 5000.0}) {
        CAPTURE(feather);
        Document document(image);
        document.select_shape(shape, feather, SelectionCombination::replace);
        Image blurred = shape_coverage(shape, 1200, 40);
        starbench::ParameterSet parameters = blur.default_parameters();
        parameters.set("radius", feather);
        blur.apply(blurred, parameters);
        for (float& sample : blurred.samples()) {
            sample = std::clamp(sample, 0.0F, 1.0F);
        }
        blurred.metadata() = {};
        const Image& weights = *document.selection()->image();
        CHECK(identical(weights, blurred));
        if (feather == 101.0) {
            for (std::size_t y = 0; y < 40; ++y) {
                for (std::size_t x = 21 + 404; x < 1200; ++x) {
                    CHECK(std::bit_cast<std::uint32_t>(weights.plane(0)[y * 1200 + x]) == 0U);
                }
            }
        }
    }
}
