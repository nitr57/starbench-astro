// SPDX-License-Identifier: GPL-3.0-or-later

// Clone strokes (Document::clone_stroke, Cloning in starbench/brush.h): exact copies of the source
// under a hard brush at opacity 1, mixing at lower opacity and at soft edges by the weights of
// brush_stroke_weights, the source read as it was before the stroke where the stroke runs over its
// own source, both sources (the layer, and the composite up to the target layer), sources outside
// the image, the selection, refusals that leave the document as it was, the history (also on
// disk), independence of the number of threads, and the time for an image of 6000 x 4000 pixels.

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
#include <cstdint>
#include <cstring>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Brush;
using starbench::brush_stroke_weights;
using starbench::BrushStroke;
using starbench::CloneSource;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::HistorySettings;
using starbench::HistoryStorage;
using starbench::Image;
using starbench::LayerId;
using starbench::PixelOffset;
using starbench::ShapePoint;
using starbench::StepKind;
using starbench::Target;
using starbench::TargetPart;
using starbench::test::identical;
using starbench::test::reference_mix;

namespace {

BrushStroke stroke_of(std::vector<ShapePoint> points, double diameter, double hardness,
                      double opacity = 1.0, double flow = 1.0) {
    return BrushStroke{
        .points = std::move(points),
        .brush =
            Brush{.diameter = diameter, .hardness = hardness, .opacity = opacity, .flow = flow}};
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

/// An image whose every sample differs from its neighbours, with finite values only, so that a
/// sample taken from the wrong place shows.
Image distinct(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = static_cast<float>(0.001 * static_cast<double>(x) +
                                                       0.1 * static_cast<double>(y) +
                                                       10.0 * static_cast<double>(c));
            }
        }
    }
    return image;
}

bool same_bits(float a, float b) { return std::memcmp(&a, &b, sizeof(float)) == 0; }

/// Checks a clone of source into before with the weights w (of brush_stroke_weights, without a
/// selection) and the offset against after: every sample is v + (s - v) w, exact where w is 0 or
/// the moved pixel lies outside, within the rounding of w elsewhere, and bit for bit the source's
/// sample where full is true for the pixel (inside a hard footprint at opacity 1). Returns the
/// number of pixels that were painted.
std::size_t check_clone(const Image& before, const Image& source, const Image& after,
                        const Image& w, PixelOffset offset,
                        const std::function<bool(std::size_t, std::size_t)>& full = {}) {
    REQUIRE(after.width() == before.width());
    REQUIRE(after.height() == before.height());
    const auto columns = static_cast<std::int64_t>(before.width());
    const auto rows = static_cast<std::int64_t>(before.height());
    std::size_t painted = 0;
    for (std::size_t y = 0; y < before.height(); ++y) {
        for (std::size_t x = 0; x < before.width(); ++x) {
            const std::int64_t sx = static_cast<std::int64_t>(x) + offset.x;
            const std::int64_t sy = static_cast<std::int64_t>(y) + offset.y;
            const bool inside = sx >= 0 && sy >= 0 && sx < columns && sy < rows;
            const float weight = w.at(x, y);
            for (std::size_t c = 0; c < before.channels(); ++c) {
                CAPTURE(x, y, c, weight);
                if (!inside || weight == 0.0F) {
                    REQUIRE(same_bits(after.at(x, y, c), before.at(x, y, c)));
                    continue;
                }
                const float taken =
                    source.at(static_cast<std::size_t>(sx), static_cast<std::size_t>(sy), c);
                if (full && full(x, y)) {
                    REQUIRE(same_bits(after.at(x, y, c), taken));
                    continue;
                }
                const float expected = reference_mix(before.at(x, y, c), taken, weight);
                if (!std::isfinite(expected)) {
                    // Decided without arithmetic, as the mixing rule says.
                    REQUIRE(same_bits(after.at(x, y, c), expected));
                    continue;
                }
                REQUIRE(std::abs(after.at(x, y, c) - expected) <=
                        1e-6F * std::max(1.0F, std::abs(expected)));
            }
            painted += inside && weight > 0.0F ? 1U : 0U;
        }
    }
    return painted;
}

/// Whether the centre of pixel (x, y) lies within distance of a point.
bool within(std::size_t x, std::size_t y, ShapePoint point, double distance) {
    const double dx = static_cast<double>(x) + 0.5 - point.x;
    const double dy = static_cast<double>(y) + 0.5 - point.y;
    return dx * dx + dy * dy <= distance * distance;
}

} // namespace

TEST_CASE("a hard clone stroke at opacity 1 copies the source bit for bit", "[document][clone]") {
    const Image base = starbench::test::varied_image(80, 60, 3, 5);
    Document document(base);
    const LayerId layer = document.active_layer();
    const ShapePoint centre{30.5, 30.5};
    // Diameter 15, hard: the edge zone runs from 7 to 8 pixels from the centre.
    const BrushStroke dab = stroke_of({centre}, 15.0, 1.0);
    const PixelOffset offset{20, -10};
    REQUIRE(
        document.clone_stroke(dab, offset, CloneSource::layer, Target{layer, TargetPart::pixels}));
    const Image w = brush_stroke_weights(dab, 80, 60);
    const std::size_t painted =
        check_clone(base, base, *document.layer(layer).pixels(), w, offset,
                    [&](std::size_t x, std::size_t y) { return within(x, y, centre, 6.999); });
    // Copied bit for bit, NaN and infinities of the source too.
    CHECK(painted > 150);
    const auto& step = document.history().back();
    CHECK(step.kind == StepKind::paint);
    CHECK(step.description == "Clone stroke on 'Image' from itself, offset (20, -10)");
    CHECK(step.target == Target{layer, TargetPart::pixels});
    CHECK_FALSE(step.replayable);
    CHECK_FALSE(step.process.has_value());
    CHECK(document.process_sequence().steps.empty());
}

TEST_CASE("clone strokes mix at lower opacity, at soft edges and with flow", "[document][clone]") {
    const Image base = distinct(120, 90, 3);
    Document document(base);
    const LayerId layer = document.active_layer();
    for (const double hardness : {0.0, 0.4, 1.0}) {
        CAPTURE(hardness);
        const BrushStroke stroke =
            stroke_of(wavy_path(10.0, 100.0, 45.0, 20.0, 60), 17.0, hardness, 0.65, 0.45);
        const PixelOffset offset{-7, 13};
        const Image before = *document.layer(layer).pixels();
        REQUIRE(document.clone_stroke(stroke, offset, CloneSource::layer,
                                      Target{layer, TargetPart::pixels}));
        const Image w = brush_stroke_weights(stroke, 120, 90);
        CHECK(check_clone(before, before, *document.layer(layer).pixels(), w, offset) > 1000);
    }
}

TEST_CASE("a clone stroke takes its source as it was before the stroke", "[document][clone]") {
    const Image base = distinct(100, 40, 1);
    Document document(base);
    const LayerId layer = document.active_layer();
    // Along a row, taking from 5 pixels further on: the source of most pixels lies on the path
    // itself, ahead of the brush. Reading what was just painted would carry the samples of the
    // start along the whole row.
    const BrushStroke stroke = stroke_of({{10.0, 20.5}, {80.0, 20.5}}, 9.0, 1.0);
    const PixelOffset offset{5, 0};
    REQUIRE(document.clone_stroke(stroke, offset, CloneSource::layer,
                                  Target{layer, TargetPart::pixels}));
    const Image& after = *document.layer(layer).pixels();
    for (std::size_t x = 10; x <= 80; ++x) {
        CAPTURE(x);
        CHECK(same_bits(after.at(x, 20), base.at(x + 5, 20)));
    }
    // Backwards, the same holds: the source lies behind the brush, on what it painted.
    Document backwards(base);
    const BrushStroke back = stroke_of({{80.0, 20.5}, {10.0, 20.5}}, 9.0, 1.0);
    REQUIRE(
        backwards.clone_stroke(back, PixelOffset{-5, 0}, CloneSource::layer, backwards.target()));
    for (std::size_t x = 10; x <= 80; ++x) {
        CAPTURE(x);
        CHECK(same_bits(backwards.layer(layer).pixels()->at(x, 20), base.at(x - 5, 20)));
    }
}

TEST_CASE("clone strokes take from the layer or from the composite up to it", "[document][clone]") {
    const starbench::Process& stretch = *starbench::find_process("midtone_stretch");
    starbench::ParameterSet brighter = stretch.default_parameters();
    brighter.set("midtone", 0.2);
    const Image bottom_pixels = distinct(90, 70, 3);
    Image retouch_pixels(90, 70, 3);
    std::fill(retouch_pixels.samples().begin(), retouch_pixels.samples().end(), 0.05F);
    Image half(90, 70, 1);
    std::fill(half.samples().begin(), half.samples().end(), 0.5F);

    // Image, a stretch above it, a retouch layer at half through its mask, and a stretch above
    // all, which the source leaves out.
    Document document(bottom_pixels);
    const LayerId image = document.active_layer();
    document.add_adjustment_layer(stretch, brighter, "Stretch", 1);
    const LayerId retouch = document.add_pixel_layer(retouch_pixels, "Retouch", 2);
    document.set_layer_mask(retouch, half);
    const LayerId above = document.add_adjustment_layer(stretch, brighter, "Above", 3);
    (void)document.render();

    // The composite up to the retouch layer, rendered from a copy without the layer above.
    Document up_to = document;
    up_to.remove_layer(above);
    const Image composite = *up_to.render();
    REQUIRE_FALSE(identical(composite, retouch_pixels));

    const ShapePoint centre{40.5, 30.5};
    const BrushStroke dab = stroke_of({centre}, 21.0, 1.0);
    const Image w = brush_stroke_weights(dab, 90, 70);
    const PixelOffset offset{12, 9};
    const auto full = [&](std::size_t x, std::size_t y) { return within(x, y, centre, 9.999); };
    Document from_image = document;
    const std::size_t render_cache = from_image.render_cache_memory();
    REQUIRE(from_image.clone_stroke(dab, offset, CloneSource::image,
                                    Target{retouch, TargetPart::pixels}));
    CHECK(check_clone(retouch_pixels, composite, *from_image.layer(retouch).pixels(), w, offset,
                      full) > 250);
    CHECK(from_image.history().back().description ==
          "Clone stroke on 'Retouch' from the image, offset (12, 9)");
    // The other layers are shared, not copied; the render cache was not changed.
    CHECK(from_image.layer(image).pixels() == document.layer(image).pixels());
    CHECK(from_image.layer(retouch).mask() == document.layer(retouch).mask());
    CHECK(from_image.render_cache_memory() == render_cache);

    Document from_layer = document;
    REQUIRE(from_layer.clone_stroke(dab, offset, CloneSource::layer,
                                    Target{retouch, TargetPart::pixels}));
    CHECK(check_clone(retouch_pixels, retouch_pixels, *from_layer.layer(retouch).pixels(), w,
                      offset, full) > 250);
    CHECK(from_layer.history().back().description ==
          "Clone stroke on 'Retouch' from itself, offset (12, 9)");

    // On the bottom layer the composite up to it is the layer itself (it covers everything):
    // both sources give the same, also in a document of more layers.
    Document bottom_image = document;
    Document bottom_layer = document;
    REQUIRE(bottom_image.clone_stroke(dab, offset, CloneSource::image,
                                      Target{image, TargetPart::pixels}));
    REQUIRE(bottom_layer.clone_stroke(dab, offset, CloneSource::layer,
                                      Target{image, TargetPart::pixels}));
    CHECK(identical(*bottom_image.layer(image).pixels(), *bottom_layer.layer(image).pixels()));

    // A hidden layer below takes no part in the composite: with the stretch hidden, the
    // composite up to the retouch layer is the image mixed with the retouch layer at half.
    Document hidden = document;
    hidden.set_layer_visible(hidden.layer_ids()[1], false);
    REQUIRE(
        hidden.clone_stroke(dab, offset, CloneSource::image, Target{retouch, TargetPart::pixels}));
    Image mixed(90, 70, 3);
    for (std::size_t i = 0; i < mixed.sample_count(); ++i) {
        mixed.samples()[i] = reference_mix(bottom_pixels.samples()[i], 0.05F, 0.5);
    }
    CHECK(check_clone(retouch_pixels, mixed, *hidden.layer(retouch).pixels(), w, offset, full) >
          250);
}

TEST_CASE("a clone stroke paints nothing where its source lies outside the image",
          "[document][clone]") {
    const Image base = distinct(60, 40, 3);
    const BrushStroke stroke = stroke_of({{2.0, 20.5}, {30.0, 20.5}}, 11.0, 0.7, 0.9);
    const Image w = brush_stroke_weights(stroke, 60, 40);

    // Partly outside: the pixels whose source lies left of the image keep their samples.
    Document partly(base);
    const PixelOffset left{-10, 0};
    REQUIRE(partly.clone_stroke(stroke, left, CloneSource::layer, partly.target()));
    const Image& after = *partly.layer(partly.active_layer()).pixels();
    CHECK(check_clone(base, base, after, w, left) > 100);
    CHECK(same_bits(after.at(5, 20, 0), base.at(5, 20, 0)));
    CHECK_FALSE(same_bits(after.at(20, 20, 0), base.at(20, 20, 0)));

    // Wholly outside, also far away: nothing is painted, no step is made.
    for (const PixelOffset away :
         {PixelOffset{-100, 0}, PixelOffset{0, 40},
          PixelOffset{starbench::largest_clone_offset, -starbench::largest_clone_offset}}) {
        Document document(base);
        const auto pixels = document.layer(document.active_layer()).pixels();
        for (const CloneSource source : {CloneSource::layer, CloneSource::image}) {
            CHECK_FALSE(document.clone_stroke(stroke, away, source, document.target()));
        }
        CHECK(document.history().empty());
        CHECK(document.layer(document.active_layer()).pixels() == pixels);
    }

    // A stroke outside the image paints nothing either.
    Document beside(base);
    CHECK_FALSE(beside.clone_stroke(stroke_of({{-50.0, -50.0}}, 11.0, 0.5), PixelOffset{60, 60},
                                    CloneSource::layer, beside.target()));
    CHECK(beside.history().empty());
}

TEST_CASE("a clone stroke is limited by the selection", "[document][clone]") {
    const Image base = distinct(40, 30, 1);
    const BrushStroke stroke = stroke_of({{0.0, 15.0}, {40.0, 15.0}}, 20.0, 1.0);
    const PixelOffset offset{0, -8};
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
    REQUIRE(document.clone_stroke(stroke, offset, CloneSource::layer, target));
    const Image& painted = *document.layer(target.layer).pixels();
    CHECK(same_bits(painted.at(5, 15), base.at(5, 7)));
    CHECK(painted.at(20, 15) == reference_mix(base.at(20, 15), base.at(20, 7), 0.5));
    CHECK(same_bits(painted.at(30, 15), base.at(30, 15)));

    // A selection that is switched off does not limit the stroke.
    Document off(base);
    off.set_selection(Image(40, 30, 1));
    off.set_selection_enabled(false);
    REQUIRE(off.clone_stroke(stroke, offset, CloneSource::image, off.target()));
    CHECK(same_bits(off.layer(off.active_layer()).pixels()->at(30, 15), base.at(30, 7)));

    // A selection that excludes the whole stroke: nothing is painted, no step is made.
    Document excluded(base);
    excluded.set_selection(Image(40, 30, 1));
    const std::size_t steps = excluded.history().size();
    CHECK_FALSE(excluded.clone_stroke(stroke, offset, CloneSource::layer, excluded.target()));
    CHECK(excluded.history().size() == steps);
}

TEST_CASE("clone strokes that cannot be painted are refused and change nothing",
          "[document][clone]") {
    Document document(starbench::test::varied_image(30, 20, 3, 2));
    const LayerId bottom = document.active_layer();
    const starbench::Process& stretch = *starbench::find_process("midtone_stretch");
    const LayerId adjustment =
        document.add_adjustment_layer(stretch, stretch.default_parameters(), "Stretch", 1);
    Image white(30, 20, 1);
    std::fill(white.samples().begin(), white.samples().end(), 1.0F);
    document.set_layer_mask(bottom, white);
    const auto before = document.history().size();
    const auto pixels = document.layer(bottom).pixels();
    const auto mask = document.layer(bottom).mask();
    const BrushStroke good = stroke_of({{5.0, 5.0}, {20.0, 10.0}}, 6.0, 0.5);
    const auto refused = [&](auto&& call, const char* part) {
        INFO(part);
        CHECK_THROWS_MATCHES(call(), DocumentError,
                             Catch::Matchers::MessageMatches(ContainsSubstring(part)));
        CHECK(document.history().size() == before);
        CHECK(document.layer(bottom).pixels() == pixels);
        CHECK(document.layer(bottom).mask() == mask);
    };
    const PixelOffset offset{3, 2};
    refused(
        [&] {
            document.clone_stroke(good, offset, CloneSource::layer,
                                  Target{adjustment, TargetPart::pixels});
        },
        "adjustment layer");
    refused(
        [&] {
            document.clone_stroke(good, offset, CloneSource::layer,
                                  Target{bottom, TargetPart::mask});
        },
        "not a mask");
    refused(
        [&] {
            document.clone_stroke(good, offset, CloneSource::image,
                                  Target{LayerId{999}, TargetPart::pixels});
        },
        "");
    for (const PixelOffset far : {PixelOffset{starbench::largest_clone_offset + 1, 0},
                                  PixelOffset{0, -starbench::largest_clone_offset - 1}}) {
        refused(
            [&] {
                document.clone_stroke(good, far, CloneSource::layer,
                                      Target{bottom, TargetPart::pixels});
            },
            "offset");
    }
    refused(
        [&] {
            document.clone_stroke(good, offset, static_cast<CloneSource>(7),
                                  Target{bottom, TargetPart::pixels});
        },
        "source");
    for (const BrushStroke& bad : {stroke_of({}, 6.0, 0.5), stroke_of({{1.0, 1.0}}, 0.5, 0.5),
                                   stroke_of({{1.0, std::nan("")}}, 6.0, 0.5),
                                   stroke_of({{1.0, 1.0}}, 6.0, 0.5, 1.0, -1.0)}) {
        refused(
            [&] {
                document.clone_stroke(bad, offset, CloneSource::layer,
                                      Target{bottom, TargetPart::pixels});
            },
            "");
    }

    // Cancelled before it starts: nothing changes.
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    for (const CloneSource source : {CloneSource::layer, CloneSource::image}) {
        CHECK_THROWS_AS(document.clone_stroke(good, offset, source,
                                              Target{bottom, TargetPart::pixels}, context),
                        starbench::ProcessCancelled);
        CHECK(document.history().size() == before);
        CHECK(document.layer(bottom).pixels() == pixels);
    }
}

TEST_CASE("clone strokes are steps that undo and redo restore exactly", "[document][clone]") {
    for (const bool on_disk : {false, true}) {
        INFO((on_disk ? "on disk" : "in memory"));
        HistorySettings settings;
        settings.memory_budget = on_disk ? 0 : std::size_t{1} << 40U;
        settings.directory = starbench::test::fresh_directory(on_disk ? "clone_history_disk"
                                                                      : "clone_history_memory");
        settings.recompute_limit = -1.0;
        const HistoryStorage storage(settings);
        Document document(starbench::test::varied_image(64, 48, 3, 9), storage);
        const LayerId bottom = document.active_layer();
        const LayerId top =
            document.add_pixel_layer(starbench::test::varied_image(64, 48, 3, 11), "Retouch", 1);
        const auto bottom_pixels = document.layer(bottom).pixels();
        const Image first = *document.layer(top).pixels();
        REQUIRE(document.clone_stroke(stroke_of(wavy_path(2, 60, 24, 10, 40), 7.0, 0.6, 1.0, 0.6),
                                      PixelOffset{-4, 6}, CloneSource::layer,
                                      Target{top, TargetPart::pixels}));
        CHECK(document.layer(bottom).pixels() == bottom_pixels);
        const Image second = *document.layer(top).pixels();
        REQUIRE(document.clone_stroke(stroke_of({{32.0, 0.0}, {32.0, 48.0}}, 5.0, 0.2),
                                      PixelOffset{9, 0}, CloneSource::image,
                                      Target{top, TargetPart::pixels}));
        const Image third = *document.layer(top).pixels();
        storage.wait_until_idle();
        if (on_disk) {
            CHECK(document.history_disk() > 0);
        }
        document.undo();
        CHECK(identical(*document.layer(top).pixels(), second));
        document.undo();
        CHECK(identical(*document.layer(top).pixels(), first));
        document.redo();
        CHECK(identical(*document.layer(top).pixels(), second));
        document.redo();
        CHECK(identical(*document.layer(top).pixels(), third));
        CHECK(document.layer(bottom).pixels() == bottom_pixels);
    }
}

TEST_CASE("clone strokes do not depend on the number of threads", "[document][clone]") {
    const std::vector<ShapePoint> path = wavy_path(-20.0, 520.0, 150.0, 120.0, 300);
    for (const double flow : {1.0, 0.35}) {
        for (const CloneSource source : {CloneSource::layer, CloneSource::image}) {
            const BrushStroke stroke = stroke_of(path, 37.0, 0.3, 0.9, flow);
            ExecutionContext one;
            one.thread_limit = 1;
            ExecutionContext three;
            three.thread_limit = 3;
            Document single(starbench::test::varied_image(500, 300, 3, 4));
            Document few(starbench::test::varied_image(500, 300, 3, 4));
            Document many(starbench::test::varied_image(500, 300, 3, 4));
            const PixelOffset offset{31, -17};
            REQUIRE(single.clone_stroke(stroke, offset, source, single.target(), one));
            REQUIRE(few.clone_stroke(stroke, offset, source, few.target(), three));
            REQUIRE(many.clone_stroke(stroke, offset, source, many.target()));
            CHECK(identical(*single.layer(single.active_layer()).pixels(),
                            *few.layer(few.active_layer()).pixels()));
            CHECK(identical(*single.layer(single.active_layer()).pixels(),
                            *many.layer(many.active_layer()).pixels()));
        }
    }
}

TEST_CASE("clone strokes on an image of 6000 x 4000 pixels are quick", "[document][clone]") {
    // Every stroke keeps an image of the target's size in the history, in memory here.
    HistorySettings settings;
    settings.memory_budget = std::size_t{1} << 40U;
    const HistoryStorage storage(settings);
    Document document(starbench::test::varied_image(6000, 4000, 3, 3), storage);
    const LayerId bottom = document.active_layer();
    // A retouch layer, a copy of the image at half opacity above a stretch of it: the composite
    // up to it is computed.
    const LayerId retouch =
        document.add_pixel_layer(*document.layer(bottom).pixels(), "Retouch", 1);
    document.set_layer_opacity(retouch, 0.5);
    const starbench::Process& stretch = *starbench::find_process("midtone_stretch");
    document.add_adjustment_layer(stretch, stretch.default_parameters(), "Stretch", 1);
    const struct {
        const char* name;
        BrushStroke stroke;
        LayerId layer;
        CloneSource source;
    } runs[] = {
        {"a click of 100 px from the layer", stroke_of({{3000.0, 2000.0}}, 100.0, 0.8), bottom,
         CloneSource::layer},
        {"a stroke of 100 px across the image from the layer",
         stroke_of(wavy_path(-50.0, 6050.0, 2000.0, 1500.0, 2000), 100.0, 0.8), bottom,
         CloneSource::layer},
        {"a stroke of 500 px, flow 0.3, from the layer",
         stroke_of(wavy_path(0.0, 6000.0, 2000.0, 1200.0, 3000), 500.0, 0.2, 1.0, 0.3), bottom,
         CloneSource::layer},
        {"a stroke of 100 px on the retouch layer from the image, with an adjustment layer "
         "below, rendered",
         stroke_of(wavy_path(-50.0, 6050.0, 2000.0, 1500.0, 2000), 100.0, 0.8), retouch,
         CloneSource::image},
    };
    for (const auto& run : runs) {
        const auto start = std::chrono::steady_clock::now();
        const bool painted = document.clone_stroke(run.stroke, PixelOffset{150, -90}, run.source,
                                                   Target{run.layer, TargetPart::pixels});
        const double seconds = seconds_since(start);
        WARN(run.name << " on 6000 x 4000 RGB pixels: " << seconds << " s");
        CHECK(painted);
        CHECK(seconds < stroke_time_limit);
    }
    // From the image of a retouch layer that covers what lies below: the composite is the
    // layer itself.
    document.set_layer_opacity(retouch, 1.0);
    const auto start = std::chrono::steady_clock::now();
    CHECK(document.clone_stroke(
        stroke_of(wavy_path(-50.0, 6050.0, 2000.0, 1500.0, 2000), 100.0, 0.8),
        PixelOffset{-150, 90}, CloneSource::image, Target{retouch, TargetPart::pixels}));
    const double seconds = seconds_since(start);
    WARN("the same from the image of a retouch layer that covers what lies below: " << seconds
                                                                                    << " s");
    CHECK(seconds < stroke_time_limit);
}

TEST_CASE("spot healing restores a textured colour gradient and ignores nearby stars",
          "[document][clone]") {
    Image clean(81, 81, 3);
    for (std::size_t c = 0; c < clean.channels(); ++c) {
        for (std::size_t y = 0; y < clean.height(); ++y) {
            for (std::size_t x = 0; x < clean.width(); ++x) {
                // Binary fractions, with a different slope in each channel. Only matching
                // the texture as well as the background restores the original exactly.
                clean.at(x, y, c) =
                    static_cast<float>((c + 1) * x + 2 * y + 32 * ((x + y) % 2)) / 256.0F - 0.5F;
            }
        }
        clean.at(50, 40, c) = 20.0F;
    }
    Image damaged = clean;
    for (std::size_t c = 0; c < clean.channels(); ++c) {
        for (std::size_t y = 38; y <= 42; ++y) {
            for (std::size_t x = 38; x <= 42; ++x) {
                damaged.at(x, y, c) = -5.0F;
            }
        }
    }
    Document doc(damaged);
    const auto layer = doc.active_layer();
    const auto dab = stroke_of({{40.5, 40.5}}, 9.0, 1.0);
    REQUIRE(doc.clone_stroke(dab, {}, CloneSource::layer, doc.target(), {},
                             starbench::CloneMode::spot_heal));
    CHECK(identical(*doc.layer(layer).pixels(), clean));
    REQUIRE(doc.history().size() == 1);
    CHECK(doc.history().back().description == "Spot healing stroke on 'Image' from itself");
    doc.undo();
    CHECK(identical(*doc.layer(layer).pixels(), damaged));
    doc.redo();
    CHECK(identical(*doc.layer(layer).pixels(), clean));
}

TEST_CASE("spot healing excludes the full trail across tiles and respects fractional selections",
          "[document][clone]") {
    Image damaged(197, 50, 1);
    Image selection(197, 50, 1);
    for (std::size_t x = 0; x < damaged.width(); ++x) {
        damaged.at(x, 0) = 8.0F;
        selection.at(x, 0) = x < 128 ? 1.0F : x == 128 ? 0.5F : 0.0F;
    }
    const auto trail = stroke_of({{0.5, 0.5}, {196.5, 0.5}}, 7.0, 1.0, 0.75);
    for (const unsigned threads : {1U, 3U}) {
        ExecutionContext context;
        context.thread_limit = threads;
        Document doc(damaged);
        doc.set_selection(selection);
        REQUIRE(doc.clone_stroke(trail, {}, CloneSource::image, doc.target(), context,
                                 starbench::CloneMode::spot_heal));
        const auto& result = *doc.layer(doc.active_layer()).pixels();
        for (std::size_t x = 0; x < damaged.width(); ++x) {
            REQUIRE(result.at(x, 0) == 8.0F - 6.0F * selection.at(x, 0));
        }
    }
}

TEST_CASE("spot healing needs finite surroundings and a pixel target", "[document][clone]") {
    Image image(7, 7, 1);
    image.at(3, 3) = 4.0F;
    Document doc(image);
    const auto dab = stroke_of({{3.5, 3.5}}, 5.0, 1.0);
    const auto mode = starbench::CloneMode::spot_heal;
    CHECK_FALSE(doc.clone_stroke(stroke_of({{3.5, 3.5}}, 20.0, 1.0), {}, CloneSource::layer,
                                 doc.target(), {}, mode));
    CHECK_THROWS_AS(doc.clone_stroke(dab, {}, CloneSource::layer,
                                     Target{doc.active_layer(), TargetPart::mask}, {}, mode),
                    DocumentError);
    CHECK_THROWS_AS(doc.clone_stroke(dab, {1, 0}, CloneSource::layer, doc.target(), {}, mode),
                    DocumentError);
    CHECK(doc.history().empty());
    REQUIRE(doc.clone_stroke(dab, {}, CloneSource::layer, doc.target(), {}, mode));
    CHECK(doc.layer(doc.active_layer()).pixels()->at(3, 3) == 0.0F);

    std::fill(image.samples().begin(), image.samples().end(), std::nanf(""));
    image.at(3, 3) = 4.0F;
    Document invalid(image);
    CHECK_FALSE(invalid.clone_stroke(dab, {}, CloneSource::layer, invalid.target(), {}, mode));
    CHECK(invalid.history().empty());
    CHECK(invalid.layer(invalid.active_layer()).pixels()->at(3, 3) == 4.0F);
}

TEST_CASE("spot healing a crossing stroke is deterministic and cancellable", "[document][clone]") {
    const auto base = starbench::test::varied_image(256, 200, 3, 4);
    const auto stroke = stroke_of({{15.0, 15.0}, {240.0, 190.0}, {240.0, 15.0}, {15.0, 190.0}},
                                  13.0, 0.8, 0.9, 0.7);
    Document single(base);
    Document multi(base);
    ExecutionContext context;
    context.thread_limit = 1;
    const auto mode = starbench::CloneMode::spot_heal;
    REQUIRE(single.clone_stroke(stroke, {}, CloneSource::layer, single.target(), context, mode));
    context.thread_limit = 3;
    REQUIRE(multi.clone_stroke(stroke, {}, CloneSource::layer, multi.target(), context, mode));
    CHECK(identical(*single.layer(single.active_layer()).pixels(),
                    *multi.layer(multi.active_layer()).pixels()));

    std::atomic<bool> cancel{true};
    context.cancel = &cancel;
    Document cancelled(base);
    const auto before = cancelled.layer(cancelled.active_layer()).pixels();
    CHECK_THROWS_AS(
        cancelled.clone_stroke(stroke, {}, CloneSource::layer, cancelled.target(), context, mode),
        starbench::ProcessCancelled);
    CHECK(cancelled.history().empty());
    CHECK(cancelled.layer(cancelled.active_layer()).pixels() == before);
}

TEST_CASE("a broad spot healing stroke has no seams on a smooth background", "[document][clone]") {
    Image image(700, 640, 1);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double u = static_cast<double>(x);
            const double v = static_cast<double>(y);
            const double background = 0.5 + 0.15 * std::sin(u / 90.0) + 0.1 * std::cos(v / 80.0) +
                                      0.1 * std::sin((u + v) / 100.0);
            image.at(x, y) =
                within(x, y, {350.5, 320.5}, 105.0) ? 2.0F : static_cast<float>(background);
        }
    }
    Document doc(image);
    const auto dab = stroke_of({{350.5, 320.5}}, 256.0, 1.0);
    REQUIRE(doc.clone_stroke(dab, {}, CloneSource::layer, doc.target(), {},
                             starbench::CloneMode::spot_heal));
    const auto& result = *doc.layer(doc.active_layer()).pixels();
    // The undamaged background changes by less than 0.003 per pixel along either axis.
    // Allow twice that even across the worker boundaries in the middle of the dab.
    double largest = 0.0;
    for (std::size_t y = 240; y < 400; ++y) {
        for (std::size_t x = 270; x < 430; ++x) {
            const double v = result.at(x, y);
            REQUIRE(v >= 0.0);
            REQUIRE(v < 1.0);
            largest = std::max(
                {largest, std::abs(v - result.at(x + 1, y)), std::abs(v - result.at(x, y + 1))});
        }
    }
    CHECK(largest < 0.006);
}

TEST_CASE("wide spot healing preserves intact structure beside a compact spot or trail",
          "[document][clone]") {
    const auto mode = starbench::CloneMode::spot_heal;
    for (const bool trail : {false, true}) {
        Image image(480, 360, 3);
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                const double u = static_cast<double>(x) - 240.0;
                const double v = static_cast<double>(y) - 180.0;
                const bool defect =
                    trail ? (std::abs(u) <= 90 && std::abs(v) <= 3) : std::hypot(u, v) <= 12;
                for (std::size_t c = 0; c < 3; ++c) {
                    const double background =
                        0.3 + 0.03 * std::sin((u + 2 * v) / 9.0) + 0.01 * static_cast<double>(c);
                    image.at(x, y, c) =
                        defect ? (trail ? -2.0F : 3.0F) : static_cast<float>(background);
                }
            }
        }
        Document doc(image);
        const auto stroke = trail ? stroke_of({{150.5, 180.5}, {330.5, 180.5}}, 128.0, 1.0)
                                  : stroke_of({{240.5, 180.5}}, 128.0, 1.0);
        REQUIRE(doc.clone_stroke(stroke, {}, CloneSource::layer, doc.target(), {}, mode));
        const auto& result = *doc.layer(doc.active_layer()).pixels();
        for (std::size_t c = 0; c < 3; ++c) {
            // The defect is repaired through its edges, while the nearby ridge inside
            // the hard brush remains bit for bit what it was in the original.
            for (std::size_t x = trail ? 150 : 228; x <= (trail ? 330 : 252); ++x) {
                REQUIRE(std::abs(result.at(x, 180, c) - 0.3F) < 0.12F);
                REQUIRE(same_bits(result.at(x, 205, c), image.at(x, 205, c)));
            }
        }
    }
}

TEST_CASE("spot healing keeps single-pixel sensitivity with a 512 px brush", "[document][clone]") {
    Image image(600, 600, 1);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const auto t = static_cast<double>(x + 2 * y);
            image.at(x, y) = static_cast<float>(0.3 + 0.02 * std::sin(t / 9.0));
        }
    }
    image.at(300, 300) = 2.0F;
    Document doc(image);
    // Click between four pixel centres, only one of which is defective.
    const auto dab = stroke_of({{300.0, 300.0}}, 512.0, 1.0);
    REQUIRE(doc.clone_stroke(dab, {}, CloneSource::layer, doc.target(), {},
                             starbench::CloneMode::spot_heal));
    const auto& result = *doc.layer(doc.active_layer()).pixels();
    CHECK(std::abs(result.at(300, 300) - 0.3F) < 0.05F);
    for (std::size_t x = 200; x <= 400; ++x) {
        REQUIRE(same_bits(result.at(x, 310), image.at(x, 310)));
    }
}

TEST_CASE("spot healing continues matching light and dark filaments across a broad defect",
          "[document][clone]") {
    // The entire middle is missing. Both sides of the rim still record the profiles.
    Image image(760, 760, 1);
    const auto scene = [](double x, double y) {
        const double t = std::sin(0.38) * x + std::cos(0.38) * y;
        const double light = (t - 20.0) / 12.0;
        const double dark = (t + 34.0) / 17.0;
        return 0.3 + 0.1 * std::exp(-light * light) - 0.08 * std::exp(-dark * dark) + x * 0.0002 +
               y * 0.0001;
    };
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double u = static_cast<double>(x) - 380.0;
            const double v = static_cast<double>(y) - 380.0;
            image.at(x, y) = std::hypot(u, v) < 105.0 ? 2.0F : static_cast<float>(scene(u, v));
        }
    }
    Document doc(image);
    const auto dab = stroke_of({{380.5, 380.5}}, 256.0, 1.0);
    REQUIRE(doc.clone_stroke(dab, {}, CloneSource::layer, doc.target(), {},
                             starbench::CloneMode::spot_heal));
    const auto& result = *doc.layer(doc.active_layer()).pixels();
    double error = 0.0;
    std::size_t count = 0;
    for (std::size_t y = 275; y <= 485; ++y) {
        for (std::size_t x = 275; x <= 485; ++x) {
            const double u = static_cast<double>(x) - 380.0;
            const double v = static_cast<double>(y) - 380.0;
            if (std::hypot(u, v) < 105.0) {
                error += std::abs(result.at(x, y) - scene(u, v));
                ++count;
            }
        }
    }
    CHECK(error / static_cast<double>(count) < 0.017);
    CHECK(result.at(380, 402) > 0.36F);
    CHECK(result.at(380, 343) < 0.26F);
}
