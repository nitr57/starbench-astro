// SPDX-License-Identifier: GPL-3.0-or-later

// Brush strokes (starbench/brush.h), Document::paint_stroke and Document::erase_stroke: the
// weights of clicks and strokes against values computed by hand from the formulas, the opacity
// as a ceiling of strokes that cross themselves, hardness, flow and its build-up, independence
// of how densely the points lie, clipping at the image's edges, the selection,
// strokes on pixels and on masks, the eraser on every kind of layer, the history (also on disk),
// refusals that leave the document as it was, independence of the number of threads, and the
// time for an image of 6000 x 4000 pixels.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/brush.h>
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
#include <chrono>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Brush;
using starbench::brush_stroke_weights;
using starbench::BrushStroke;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::ShapePoint;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::identical;
using starbench::test::reference_mix;

namespace {

/// The smoothstep of the footprint, written out.
double smoothstep(double t) { return t * t * (3.0 - 2.0 * t); }

BrushStroke stroke_of(std::vector<ShapePoint> points, double diameter, double hardness,
                      double opacity = 1.0, double flow = 1.0) {
    return BrushStroke{
        .points = std::move(points),
        .brush =
            Brush{.diameter = diameter, .hardness = hardness, .opacity = opacity, .flow = flow}};
}

/// The largest difference between two images of the same size.
double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.sample_count() == b.sample_count());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
    }
    return largest;
}

/// What the strokes of the timing test may take. The times are printed; on a desktop computer the
/// slowest takes a few tenths of a second. The limit is wide because the test also runs on
/// shared machines with few and slow cores: it catches a stroke that takes many times too long,
/// not one that got a little slower.
constexpr double stroke_time_limit = 60.0;

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

/// A wavy path of many points, as a hand on a mouse draws it.
std::vector<ShapePoint> wavy_path(double x0, double x1, double y, double amplitude,
                                  std::size_t count) {
    std::vector<ShapePoint> points;
    for (std::size_t i = 0; i < count; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(count - 1);
        points.push_back(
            ShapePoint{x0 + (x1 - x0) * u, y + amplitude * std::sin(u * 6.0 * std::numbers::pi)});
    }
    return points;
}

/// A smooth image of ordinary values.
Image ramp(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = static_cast<float>(0.01 * static_cast<double>(x + 2 * y + c));
            }
        }
    }
    return image;
}

/// The parameters of a midtone stretch that brightens.
starbench::ParameterSet brightening(const starbench::Process& stretch) {
    starbench::ParameterSet parameters = stretch.default_parameters();
    parameters.set("midtone", 0.1);
    return parameters;
}

/// A layer of one value in every sample.
Image filled(std::size_t width, std::size_t height, std::size_t channels, float value) {
    Image image(width, height, channels);
    std::fill(image.samples().begin(), image.samples().end(), value);
    return image;
}

} // namespace

TEST_CASE("the weights of a click follow the footprint, computed by hand", "[document][paint]") {
    SECTION("a hard brush: an anti-aliased edge one pixel wide with its half value at R") {
        // Diameter 4: R = 2, the edge zone widened to 1.5 .. 2.5.
        const Image w = brush_stroke_weights(stroke_of({{10.5, 10.5}}, 4.0, 1.0), 21, 21);
        CHECK(w.at(10, 10) == 1.0F);
        CHECK(w.at(11, 10) == 1.0F);                        // r = 1
        CHECK(w.at(11, 11) == 1.0F);                        // r = 1.41
        CHECK(w.at(12, 10) == 0.5F);                        // r = 2: S(0.5)
        CHECK(w.at(10, 8) == 0.5F);                         // r = 2 upwards
        CHECK(std::abs(w.at(12, 11) - 0.1722093F) < 1e-6F); // r = sqrt 5: S(2.5 - 2.2360680)
        CHECK(w.at(13, 10) == 0.0F);                        // r = 3
        CHECK(w.at(0, 0) == 0.0F);
        // About the area of the circle, pi R^2.
        double sum = 0.0;
        for (const float value : w.samples()) {
            sum += value;
        }
        CHECK(std::abs(sum - std::numbers::pi * 4.0) < 0.5);
    }
    SECTION("a soft brush falls off from the centre with the smoothstep") {
        // Diameter 10, hardness 0: f(r) = S((5 - r) / 5).
        const Image w = brush_stroke_weights(stroke_of({{10.5, 10.5}}, 10.0, 0.0), 21, 21);
        CHECK(w.at(10, 10) == 1.0F);
        CHECK(std::abs(w.at(13, 10) - 0.352F) < 1e-6F);
        CHECK(std::abs(w.at(10, 14) - 0.104F) < 1e-6F);
        CHECK(std::abs(w.at(11, 11) - 0.8052548F) < 1e-6F); // r = sqrt 2
        CHECK(w.at(15, 10) == 0.0F);
        CHECK(w.at(13, 14) == 0.0F); // r = 5
    }
    SECTION("hardness sets where the falloff starts") {
        // Diameter 20, hardness 0.5: 1 up to r = 5, then S((10 - r) / 5).
        const Image w = brush_stroke_weights(stroke_of({{20.5, 20.5}}, 20.0, 0.5), 41, 41);
        CHECK(w.at(25, 20) == 1.0F);
        CHECK(std::abs(w.at(27, 20) - static_cast<float>(smoothstep(0.6))) < 1e-6F);
        CHECK(std::abs(w.at(28, 20) - static_cast<float>(smoothstep(0.4))) < 1e-6F);
        CHECK(w.at(30, 20) == 0.0F);
        const Image harder = brush_stroke_weights(stroke_of({{20.5, 20.5}}, 20.0, 0.9), 41, 41);
        CHECK(harder.at(28, 20) == 1.0F);
        CHECK(harder.at(28, 20) > w.at(28, 20));
    }
    SECTION("opacity scales the weights") {
        const Image w = brush_stroke_weights(stroke_of({{10.5, 10.5}}, 10.0, 0.0, 0.6), 21, 21);
        CHECK(std::abs(w.at(10, 10) - 0.6F) < 1e-7F);
        CHECK(std::abs(w.at(13, 10) - static_cast<float>(0.6 * 0.352)) < 1e-6F);
    }
}

TEST_CASE("a stroke paints by the exact distance to its path", "[document][paint]") {
    // A hard brush of diameter 6 (edge zone 2.5 .. 3.5) along row 10 from x = 5 to 45.
    const Image w = brush_stroke_weights(
        stroke_of({{5.0, 10.5}, {25.25, 10.5}, {45.0, 10.5}}, 6.0, 1.0), 60, 30);
    for (std::size_t x = 5; x < 45; ++x) {
        INFO("x " << x);
        CHECK(w.at(x, 10) == 1.0F);
        CHECK(w.at(x, 12) == 1.0F); // D = 2
        CHECK(w.at(x, 13) == 0.5F); // D = 3
        CHECK(w.at(x, 7) == 0.5F);
        CHECK(w.at(x, 14) == 0.0F); // D = 4
    }
    // Round ends: the centre of pixel 47 is 2.5 from the end, that of pixel 48 3.5; the
    // centres of pixels 2 and 1 lie as far before the start.
    CHECK(w.at(47, 10) == 1.0F);
    CHECK(w.at(48, 10) == 0.0F);
    CHECK(w.at(2, 10) == 1.0F);
    CHECK(w.at(1, 10) == 0.0F);
    // Beside an end, at the distance 3 from it: the half value.
    CHECK(std::abs(w.at(45, 13) - smoothstep(3.5 - std::hypot(0.5, 3.0))) < 1e-6);
}

TEST_CASE("opacity is a ceiling however often a stroke crosses itself", "[document][paint]") {
    // A zigzag that crosses the middle row many times, and back again over itself.
    std::vector<ShapePoint> zigzag;
    for (int i = 0; i <= 12; ++i) {
        zigzag.push_back(ShapePoint{10.0 + 5.0 * i, i % 2 == 0 ? 10.0 : 40.0});
    }
    for (int i = 12; i >= 0; --i) {
        zigzag.push_back(ShapePoint{12.0 + 5.0 * i, i % 2 == 0 ? 40.0 : 10.0});
    }
    for (const double flow : {1.0, 0.5, 0.1}) {
        for (const double hardness : {0.0, 0.7, 1.0}) {
            INFO("flow " << flow << ", hardness " << hardness);
            const Image w =
                brush_stroke_weights(stroke_of(zigzag, 12.0, hardness, 0.4, flow), 90, 50);
            const float largest = *std::max_element(w.samples().begin(), w.samples().end());
            CHECK(largest <= 0.4F);
            if (flow == 1.0) {
                CHECK(largest == 0.4F);
            }
        }
    }
    // With full flow a crossing adds nothing: a pixel where the stroke crosses has the weight
    // that one pass over it gives.
    const Image crossing = brush_stroke_weights(
        stroke_of({{5.0, 20.5}, {35.0, 20.5}, {20.5, 5.0}, {20.5, 35.0}}, 8.0, 0.3), 40, 40);
    const Image single =
        brush_stroke_weights(stroke_of({{5.0, 20.5}, {35.0, 20.5}}, 8.0, 0.3), 40, 40);
    CHECK(crossing.at(20, 20) == single.at(20, 20));
    CHECK(crossing.at(17, 20) == single.at(17, 20));
}

TEST_CASE("flow builds up within a stroke, up to the opacity", "[document][paint]") {
    SECTION("one straight pass leaves the flow on its centre line, for any hardness") {
        for (const double hardness : {0.0, 0.5, 1.0}) {
            INFO("hardness " << hardness);
            const Image w = brush_stroke_weights(
                stroke_of({{2.0, 30.5}, {198.0, 30.5}}, 20.0, hardness, 1.0, 0.5), 200, 61);
            CHECK(std::abs(w.at(100, 30) - 0.5F) < 2e-3F);
            CHECK(w.at(100, 36) < w.at(100, 30));
        }
    }
    SECTION("a click leaves the flow at its centre") {
        const Image w = brush_stroke_weights(stroke_of({{10.5, 10.5}}, 8.0, 0.0, 0.8, 0.3), 21, 21);
        CHECK(std::abs(w.at(10, 10) - 0.8F * 0.3F) < 1e-6F);
    }
    SECTION("passing again builds up towards the opacity") {
        const std::vector<ShapePoint> once{{2.0, 20.5}, {98.0, 20.5}};
        const std::vector<ShapePoint> twice{{2.0, 20.5}, {98.0, 20.5}, {2.0, 20.5}};
        const std::vector<ShapePoint> thrice{{2.0, 20.5}, {98.0, 20.5}, {2.0, 20.5}, {98.0, 20.5}};
        const auto at = [](const std::vector<ShapePoint>& path) {
            return brush_stroke_weights(stroke_of(path, 10.0, 1.0, 0.9, 0.5), 100, 41).at(50, 20);
        };
        CHECK(std::abs(at(once) - 0.9F * 0.5F) < 2e-3F);
        CHECK(std::abs(at(twice) - 0.9F * 0.75F) < 2e-3F);
        CHECK(std::abs(at(thrice) - 0.9F * 0.875F) < 2e-3F);
    }
    SECTION("no flow, or no opacity, paints nothing") {
        for (const auto& [opacity, flow] : {std::pair{0.0, 1.0}, std::pair{1.0, 0.0}}) {
            const Image w = brush_stroke_weights(
                stroke_of({{2.0, 10.5}, {30.0, 10.5}}, 8.0, 0.5, opacity, flow), 40, 21);
            CHECK(*std::max_element(w.samples().begin(), w.samples().end()) == 0.0F);
        }
    }
}

TEST_CASE("how densely the points lie does not change a stroke", "[document][paint]") {
    // The same polyline given by its corners and with every segment cut into pieces at uneven
    // places: the same weights up to rounding, for every brush.
    const std::vector<ShapePoint> corners = wavy_path(10.0, 290.0, 60.0, 30.0, 25);
    std::vector<ShapePoint> dense;
    for (std::size_t i = 0; i + 1 < corners.size(); ++i) {
        const ShapePoint a = corners[i];
        const ShapePoint b = corners[i + 1];
        for (const double u : {0.0, 0.13, 0.2, 0.5, 0.51, 0.77, 0.9}) {
            dense.push_back(ShapePoint{a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u});
        }
    }
    dense.push_back(corners.back());
    for (const double diameter : {1.0, 3.0, 12.0, 40.0}) {
        for (const double hardness : {0.0, 0.6, 1.0}) {
            for (const double flow : {1.0, 0.7, 0.3, 0.05}) {
                INFO("diameter " << diameter << ", hardness " << hardness << ", flow " << flow);
                const Image sparse_weights = brush_stroke_weights(
                    stroke_of(corners, diameter, hardness, 1.0, flow), 300, 120);
                const Image dense_weights =
                    brush_stroke_weights(stroke_of(dense, diameter, hardness, 1.0, flow), 300, 120);
                CHECK(largest_difference(sparse_weights, dense_weights) < 1e-6);
            }
        }
    }
    // A circle drawn with 200 and with 2000 points, as a hand draws it zoomed out and zoomed in:
    // the polygons differ by at most r (1 - cos(pi / 200)) = 0.006 pixels, and so do the weights
    // by little.
    const auto circle = [](std::size_t count) {
        std::vector<ShapePoint> points;
        for (std::size_t i = 0; i <= count; ++i) {
            const double angle =
                2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(count);
            points.push_back(
                ShapePoint{60.0 + 50.0 * std::cos(angle), 60.0 + 50.0 * std::sin(angle)});
        }
        return points;
    };
    for (const double flow : {1.0, 0.4}) {
        INFO("flow " << flow);
        const Image coarse =
            brush_stroke_weights(stroke_of(circle(200), 9.0, 1.0, 1.0, flow), 120, 120);
        const Image fine =
            brush_stroke_weights(stroke_of(circle(2000), 9.0, 1.0, 1.0, flow), 120, 120);
        CHECK(largest_difference(coarse, fine) < 0.02);
    }
}
TEST_CASE("strokes are clipped at the edges of the image", "[document][paint]") {
    // The same stroke on a small image and, moved by (16, 16), on a large one: the small image
    // is the part of the large one it covers. Coordinates in quarters, exact when moved.
    const std::vector<ShapePoint> path{{-6.25, 5.5}, {12.75, 20.25}, {30.5, -4.0}, {41.25, 30.75}};
    for (const double flow : {1.0, 0.4}) {
        INFO("flow " << flow);
        BrushStroke stroke = stroke_of(path, 9.0, 0.4, 0.9, flow);
        const Image small = brush_stroke_weights(stroke, 36, 28);
        for (ShapePoint& point : stroke.points) {
            point.x += 16.0;
            point.y += 16.0;
        }
        const Image large = brush_stroke_weights(stroke, 80, 70);
        double largest = 0.0;
        for (std::size_t y = 0; y < 28; ++y) {
            for (std::size_t x = 0; x < 36; ++x) {
                largest = std::max(largest, std::abs(static_cast<double>(small.at(x, y)) -
                                                     large.at(x + 16, y + 16)));
            }
        }
        CHECK(largest < 1e-6);
        CHECK(small.at(0, 9) > 0.3F);
        CHECK(large.at(40 + 16, 27 + 16) > 0.3F);
    }
    // A stroke wholly outside paints nothing and makes no step.
    Document document(filled(30, 20, 1, 0.25F));
    const BrushStroke outside = stroke_of({{-40.0, -40.0}, {-10.0, 50.0}}, 10.0, 1.0);
    const Image w = brush_stroke_weights(outside, 30, 20);
    CHECK(*std::max_element(w.samples().begin(), w.samples().end()) == 0.0F);
    const double paint[] = {1.0};
    CHECK_FALSE(document.paint_stroke(outside, paint, document.target()));
    CHECK(document.history().empty());
}

TEST_CASE("a stroke paints pixels and masks by the mixing rule", "[document][paint]") {
    const Image base = ramp(64, 48, 3);
    Document document(base);
    const LayerId bottom = document.active_layer();
    const BrushStroke stroke = stroke_of({{8.0, 8.0}, {50.5, 30.25}, {20.0, 40.0}}, 11.0, 0.5, 0.8);
    const Image w = brush_stroke_weights(stroke, 64, 48);
    const double paint[] = {0.1, 0.2, 0.3};
    REQUIRE(document.paint_stroke(stroke, paint, Target{bottom, TargetPart::pixels}));
    const Image& painted = *document.layer(bottom).pixels();
    std::size_t changed = 0;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 48; ++y) {
            for (std::size_t x = 0; x < 64; ++x) {
                // The document mixes with the weight in double precision; w holds it rounded.
                const float expected =
                    reference_mix(base.at(x, y, c), static_cast<float>(paint[c]), w.at(x, y));
                REQUIRE(std::abs(painted.at(x, y, c) - expected) <= 1e-6F);
                if (w.at(x, y) == 0.0F) {
                    REQUIRE(painted.at(x, y, c) == base.at(x, y, c));
                }
                changed += w.at(x, y) > 0.0F ? 1U : 0U;
            }
        }
    }
    CHECK(changed > 500);
    const auto& step = document.history().back();
    CHECK(step.kind == StepKind::paint);
    CHECK(step.description == "Brush stroke on 'Image'");
    CHECK(step.target == Target{bottom, TargetPart::pixels});
    CHECK_FALSE(step.replayable);
    CHECK_FALSE(step.process.has_value());
    CHECK(document.process_sequence().steps.empty());

    // At full weight the paint value itself, bit for bit.
    const BrushStroke hard = stroke_of({{32.5, 24.5}}, 9.0, 1.0);
    const double grey[] = {0.75, 0.75, 0.75};
    document.paint_stroke(hard, grey, Target{bottom, TargetPart::pixels});
    CHECK(document.layer(bottom).pixels()->at(32, 24, 1) == 0.75F);

    // The mask of a layer: one grey value from 0 to 1.
    const LayerId top = document.add_pixel_layer(filled(64, 48, 3, 0.5F), "Stars", 1);
    document.set_layer_mask(top, filled(64, 48, 1, 1.0F));
    const Image mask_before = *document.layer(top).mask();
    const double half[] = {0.25};
    REQUIRE(document.paint_stroke(stroke, half, Target{top, TargetPart::mask}));
    CHECK(document.history().back().description == "Brush stroke on the mask of 'Stars'");
    CHECK(document.history().back().target == Target{top, TargetPart::mask});
    const Image& mask = *document.layer(top).mask();
    for (std::size_t i = 0; i < mask.sample_count(); ++i) {
        REQUIRE(std::abs(mask.samples()[i] -
                         reference_mix(mask_before.samples()[i], 0.25F, w.samples()[i])) <= 1e-6F);
    }
    // The pixels of the layer were not touched, and are shared with the state before.
    CHECK(document.layer(top).pixels()->at(0, 0, 0) == 0.5F);
}

TEST_CASE("a stroke is limited by the selection", "[document][paint]") {
    const Image base = filled(40, 30, 1, 0.2F);
    const BrushStroke stroke = stroke_of({{0.0, 15.0}, {40.0, 15.0}}, 20.0, 1.0);
    const double paint[] = {1.0};
    Document document(base);
    const Target target = document.target();
    // Selected on the left, half on column 20, not on the right.
    Image weights(40, 30, 1);
    for (std::size_t y = 0; y < 30; ++y) {
        for (std::size_t x = 0; x < 40; ++x) {
            weights.at(x, y) = x < 20 ? 1.0F : x == 20 ? 0.5F : 0.0F;
        }
    }
    document.set_selection(weights);
    REQUIRE(document.paint_stroke(stroke, paint, target));
    const Image& painted = *document.layer(target.layer).pixels();
    CHECK(painted.at(5, 15) == 1.0F);
    CHECK(painted.at(20, 15) == reference_mix(0.2F, 1.0F, 0.5));
    CHECK(painted.at(30, 15) == 0.2F);

    document.invert_selection();
    REQUIRE(document.paint_stroke(stroke, paint, target));
    CHECK(document.layer(target.layer).pixels()->at(30, 15) == 1.0F);

    // A selection that is switched off does not limit the stroke.
    Document off(base);
    off.set_selection(Image(40, 30, 1));
    off.set_selection_enabled(false);
    REQUIRE(off.paint_stroke(stroke, paint, off.target()));
    CHECK(off.layer(off.active_layer()).pixels()->at(30, 15) == 1.0F);

    // A selection that excludes the whole stroke: nothing is painted, no step is made.
    Document excluded(base);
    excluded.set_selection(Image(40, 30, 1));
    const std::size_t steps = excluded.history().size();
    CHECK_FALSE(excluded.paint_stroke(stroke, paint, excluded.target()));
    CHECK(excluded.history().size() == steps);
}

TEST_CASE("the eraser hides: on masks, on layers through their masks, never at the bottom",
          "[document][paint]") {
    const Image below = filled(50, 40, 3, 0.1F);
    const Image above = filled(50, 40, 3, 0.9F);
    const BrushStroke stroke = stroke_of({{10.0, 20.5}, {40.0, 20.5}}, 8.0, 1.0);
    const Image w = brush_stroke_weights(stroke, 50, 40);

    SECTION("a layer without a mask gets one that hides where the stroke goes") {
        Document document(below);
        const LayerId top = document.add_pixel_layer(above, "Stars", 1);
        const auto pixels = document.layer(top).pixels();
        REQUIRE(document.erase_stroke(stroke, Target{top, TargetPart::pixels}));
        CHECK(document.history().size() == 2);
        const auto& step = document.history().back();
        CHECK(step.kind == StepKind::paint);
        CHECK(step.description == "Eraser stroke on 'Stars' (adds a mask)");
        CHECK(step.target == Target{top, TargetPart::mask});
        REQUIRE(document.layer(top).mask() != nullptr);
        const Image& mask = *document.layer(top).mask();
        for (std::size_t i = 0; i < mask.sample_count(); ++i) {
            REQUIRE(std::abs(mask.samples()[i] - (1.0F - w.samples()[i])) <= 1e-6F);
        }
        // The pixels stay as they are; what is below shows through.
        CHECK(document.layer(top).pixels() == pixels);
        CHECK_FALSE(document.mask_selected());
        const auto composite = document.render();
        CHECK(composite->at(25, 20, 0) == 0.1F);
        CHECK(composite->at(25, 5, 0) == 0.9F);

        // A second stroke paints into the mask it has now.
        REQUIRE(document.erase_stroke(stroke_of({{25.5, 2.0}, {25.5, 38.0}}, 4.0, 1.0),
                                      Target{top, TargetPart::pixels}));
        CHECK(document.history().back().description == "Eraser stroke on 'Stars'");
        CHECK(document.render()->at(25, 5, 0) == 0.1F);
    }
    SECTION("on a mask it paints 0, also for the bottom layer") {
        Document document(below);
        const LayerId bottom = document.active_layer();
        document.set_layer_mask(bottom, filled(50, 40, 1, 0.8F));
        REQUIRE(document.erase_stroke(stroke, Target{bottom, TargetPart::mask}));
        CHECK(document.history().back().description == "Eraser stroke on the mask of 'Image'");
        CHECK(document.layer(bottom).mask()->at(25, 20) == 0.0F);
        CHECK(document.layer(bottom).mask()->at(25, 5) == 0.8F);
    }
    SECTION("an adjustment layer stops acting where the stroke goes") {
        Document document(below);
        const starbench::Process& stretch = *starbench::find_process("midtone_stretch");
        const LayerId adjustment =
            document.add_adjustment_layer(stretch, brightening(stretch), "Stretch", 1);
        REQUIRE(document.erase_stroke(stroke, Target{adjustment, TargetPart::pixels}));
        CHECK(document.history().back().description == "Eraser stroke on 'Stretch' (adds a mask)");
        CHECK(document.render()->at(25, 20, 0) == 0.1F);
        CHECK(document.render()->at(25, 5, 0) != 0.1F);
    }
    SECTION("the bottom layer is refused, and nothing changes") {
        Document document(below);
        const LayerId bottom = document.active_layer();
        CHECK_THROWS_MATCHES(
            document.erase_stroke(stroke, Target{bottom, TargetPart::pixels}), DocumentError,
            Catch::Matchers::MessageMatches(ContainsSubstring("is the bottom layer") &&
                                            ContainsSubstring("no transparency")));
        CHECK(document.history().empty());
        CHECK(document.layer(bottom).mask() == nullptr);
        // Also a layer moved to the bottom.
        const LayerId top = document.add_pixel_layer(above, "Stars", 1);
        document.move_layer(top, 0);
        CHECK_THROWS_AS(document.erase_stroke(stroke, Target{top, TargetPart::pixels}),
                        DocumentError);
    }
    SECTION("a stroke outside the image adds no mask and no step") {
        Document document(below);
        const LayerId top = document.add_pixel_layer(above, "Stars", 1);
        CHECK_FALSE(document.erase_stroke(stroke_of({{-30.0, -30.0}}, 8.0, 1.0),
                                          Target{top, TargetPart::pixels}));
        CHECK(document.layer(top).mask() == nullptr);
        CHECK(document.history().size() == 1);
    }
}

TEST_CASE("strokes that cannot be painted are refused and change nothing", "[document][paint]") {
    Document document(starbench::test::varied_image(30, 20, 3, 2));
    const LayerId bottom = document.active_layer();
    const starbench::Process& stretch = *starbench::find_process("midtone_stretch");
    const LayerId adjustment =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "Stretch", 1);
    const auto before = document.history().size();
    const auto pixels = document.layer(bottom).pixels();
    const BrushStroke good = stroke_of({{5.0, 5.0}, {20.0, 10.0}}, 6.0, 0.5);
    const double rgb[] = {0.1, 0.2, 0.3};
    const double grey[] = {0.5};
    const auto refused = [&](auto&& call, const char* part) {
        INFO(part);
        CHECK_THROWS_MATCHES(call(), DocumentError,
                             Catch::Matchers::MessageMatches(ContainsSubstring(part)));
        CHECK(document.history().size() == before);
        CHECK(document.layer(bottom).pixels() == pixels);
    };
    refused([&] { document.paint_stroke(good, rgb, Target{adjustment, TargetPart::pixels}); },
            "adjustment layer");
    refused([&] { document.paint_stroke(good, grey, Target{bottom, TargetPart::mask}); },
            "has no mask");
    refused([&] { document.paint_stroke(good, grey, Target{bottom, TargetPart::pixels}); },
            "needs 3 paint values");
    refused([&] { document.erase_stroke(good, Target{bottom, TargetPart::mask}); }, "no mask");
    const double nan[] = {0.1, std::nan(""), 0.3};
    refused([&] { document.paint_stroke(good, nan, Target{bottom, TargetPart::pixels}); },
            "not a finite number");
    document.set_layer_mask(adjustment, filled(30, 20, 1, 1.0F));
    const auto masked = document.history().size();
    const double bright[] = {1.5};
    CHECK_THROWS_AS(document.paint_stroke(good, bright, Target{adjustment, TargetPart::mask}),
                    DocumentError);
    CHECK(document.history().size() == masked);

    struct Case {
        BrushStroke stroke;
        const char* part;
    };
    const Case cases[] = {
        {stroke_of({}, 6.0, 0.5), "at least one point"},
        {stroke_of({{1.0, std::nan("")}}, 6.0, 0.5), "coordinate"},
        {stroke_of({{2e9, 1.0}}, 6.0, 0.5), "coordinate"},
        {stroke_of({{1.0, 1.0}}, 0.5, 0.5), "diameter"},
        {stroke_of({{1.0, 1.0}}, 6000.0, 0.5), "diameter"},
        {stroke_of({{1.0, 1.0}}, 6.0, 1.5), "hardness"},
        {stroke_of({{1.0, 1.0}}, 6.0, 0.5, -0.1), "opacity"},
        {stroke_of({{1.0, 1.0}}, 6.0, 0.5, 1.0, std::nan("")), "flow"},
    };
    for (const Case& entry : cases) {
        INFO(entry.part);
        REQUIRE(starbench::brush_stroke_problem(entry.stroke).has_value());
        CHECK_THAT(*starbench::brush_stroke_problem(entry.stroke), ContainsSubstring(entry.part));
        CHECK_THROWS_AS(
            document.paint_stroke(entry.stroke, rgb, Target{bottom, TargetPart::pixels}),
            DocumentError);
        CHECK_THROWS_AS(brush_stroke_weights(entry.stroke, 10, 10), std::invalid_argument);
    }
    CHECK(document.history().size() == masked);

    // Cancelled before it starts: nothing changes.
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(document.paint_stroke(good, rgb, Target{bottom, TargetPart::pixels}, context),
                    starbench::ProcessCancelled);
    CHECK(document.history().size() == masked);
    CHECK(document.layer(bottom).pixels() == pixels);
}

TEST_CASE("strokes are steps that undo and redo restore exactly", "[document][paint]") {
    for (const bool on_disk : {false, true}) {
        INFO((on_disk ? "on disk" : "in memory"));
        HistorySettings settings;
        settings.memory_budget = on_disk ? 0 : std::size_t{1} << 40U;
        settings.directory = starbench::test::fresh_directory(on_disk ? "paint_history_disk"
                                                                      : "paint_history_memory");
        settings.recompute_limit = -1.0;
        const HistoryStorage storage(settings);
        Document document(starbench::test::varied_image(64, 48, 3, 9), storage);
        const LayerId bottom = document.active_layer();
        const LayerId top = document.add_pixel_layer(filled(64, 48, 3, 0.3F), "Stars", 1);
        const auto bottom_pixels = document.layer(bottom).pixels();
        const Image first = *document.layer(top).pixels();
        const double paint[] = {0.9, 0.8, 0.7};
        REQUIRE(document.paint_stroke(stroke_of(wavy_path(2, 60, 24, 10, 40), 7.0, 0.6, 1.0, 0.6),
                                      paint, Target{top, TargetPart::pixels}));
        // The other layer is shared, not copied.
        CHECK(document.layer(bottom).pixels() == bottom_pixels);
        const Image second = *document.layer(top).pixels();
        REQUIRE(document.erase_stroke(stroke_of({{32.0, 0.0}, {32.0, 48.0}}, 5.0, 0.2),
                                      Target{top, TargetPart::pixels}));
        const Image mask = *document.layer(top).mask();
        storage.wait_until_idle();
        if (on_disk) {
            CHECK(document.history_disk() > 0);
        }
        document.undo();
        CHECK(document.layer(top).mask() == nullptr);
        CHECK(identical(*document.layer(top).pixels(), second));
        document.undo();
        CHECK(identical(*document.layer(top).pixels(), first));
        document.redo();
        CHECK(identical(*document.layer(top).pixels(), second));
        document.redo();
        CHECK(identical(*document.layer(top).mask(), mask));
        CHECK(document.layer(bottom).pixels() == bottom_pixels);
    }
}

TEST_CASE("stroke weights do not depend on the number of threads", "[document][paint]") {
    const std::vector<ShapePoint> path = wavy_path(-20.0, 520.0, 150.0, 120.0, 300);
    for (const double flow : {1.0, 0.35}) {
        const BrushStroke stroke = stroke_of(path, 37.0, 0.3, 0.9, flow);
        ExecutionContext one;
        one.thread_limit = 1;
        ExecutionContext three;
        three.thread_limit = 3;
        const Image a = brush_stroke_weights(stroke, 500, 300, one);
        CHECK(identical(a, brush_stroke_weights(stroke, 500, 300, three)));
        CHECK(identical(a, brush_stroke_weights(stroke, 500, 300)));
        const double paint[] = {0.5};
        Document single(starbench::test::varied_image(500, 300, 1, 4));
        Document many(starbench::test::varied_image(500, 300, 1, 4));
        single.paint_stroke(stroke, paint, single.target(), one);
        many.paint_stroke(stroke, paint, many.target());
        CHECK(identical(*single.layer(single.active_layer()).pixels(),
                        *many.layer(many.active_layer()).pixels()));
    }
}

TEST_CASE("strokes on an image of 6000 x 4000 pixels are quick", "[document][paint]") {
    // Every stroke keeps an image of the target's size in the history, in memory here.
    HistorySettings settings;
    settings.memory_budget = std::size_t{1} << 40U;
    const HistoryStorage storage(settings);
    Document document(Image(6000, 4000, 3), storage);
    const LayerId bottom = document.active_layer();
    const LayerId top = document.add_pixel_layer(Image(6000, 4000, 3), "Stars", 1);
    const double paint[] = {0.2, 0.3, 0.4};
    const struct {
        const char* name;
        BrushStroke stroke;
        bool erase;
    } runs[] = {
        {"a click of 100 px", stroke_of({{3000.0, 2000.0}}, 100.0, 0.8), false},
        {"a stroke of 100 px across the image",
         stroke_of(wavy_path(-50.0, 6050.0, 2000.0, 1500.0, 2000), 100.0, 0.8), false},
        {"the same with flow 0.5",
         stroke_of(wavy_path(-50.0, 6050.0, 2000.0, 1500.0, 2000), 100.0, 0.8, 1.0, 0.5), false},
        {"a stroke of 500 px, flow 0.3",
         stroke_of(wavy_path(0.0, 6000.0, 2000.0, 1200.0, 3000), 500.0, 0.2, 1.0, 0.3), false},
        {"an eraser stroke of 300 px that adds a mask",
         stroke_of(wavy_path(0.0, 6000.0, 2000.0, 1500.0, 2000), 300.0, 0.5), true},
    };
    for (const auto& run : runs) {
        const auto start = std::chrono::steady_clock::now();
        const bool painted =
            run.erase
                ? document.erase_stroke(run.stroke, Target{top, TargetPart::pixels})
                : document.paint_stroke(run.stroke, paint, Target{bottom, TargetPart::pixels});
        const double seconds = seconds_since(start);
        WARN(run.name << " on 6000 x 4000 RGB pixels: " << seconds << " s");
        CHECK(painted);
        CHECK(seconds < stroke_time_limit);
    }
}
