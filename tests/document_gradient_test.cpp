// SPDX-License-Identifier: GPL-3.0-or-later

// Gradients and fills (starbench/gradient.h, Document::paint_gradient, Document::fill): the
// values of linear and radial gradients against values computed by hand, their ends and the
// constant parts beyond them, the smooth ramp, opacity and the mixing rule, the selection
// (also inverted and switched off), pixels and masks, refusals that leave the document as it
// was, the history (also on disk), independence of the number of threads, and the time for an
// image of 6000 x 4000 pixels.

#include "document_test_support.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/gradient.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::DocumentError;
using starbench::ExecutionContext;
using starbench::Gradient;
using starbench::gradient_problem;
using starbench::gradient_ramp;
using starbench::GradientShape;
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

Image filled(std::size_t width, std::size_t height, std::size_t channels, float value) {
    Image image(width, height, channels);
    std::fill(image.samples().begin(), image.samples().end(), value);
    return image;
}

/// The image as a layer holds it: the document keeps the metadata, not its layers.
Image without_metadata(Image image) {
    image.metadata() = {};
    return image;
}

Gradient linear(ShapePoint start, ShapePoint end, double opacity = 1.0, bool smooth = false) {
    return Gradient{.shape = GradientShape::linear,
                    .start = start,
                    .end = end,
                    .smooth = smooth,
                    .opacity = opacity};
}

Gradient radial(ShapePoint centre, ShapePoint edge, double opacity = 1.0, bool smooth = false) {
    return Gradient{.shape = GradientShape::radial,
                    .start = centre,
                    .end = edge,
                    .smooth = smooth,
                    .opacity = opacity};
}

/// The gradient's sample from a to b at the ramp s, as starbench/gradient.h defines it, written
/// out: the values as the document takes them (32-bit), the ramp in double precision, rounded
/// once.
float gradient_sample(double a, double b, double s) {
    const double from = static_cast<float>(a);
    const double to = static_cast<float>(b);
    return static_cast<float>(
        std::clamp(from + (to - from) * s, std::min(from, to), std::max(from, to)));
}

/// What the timing test may take. The times are printed; on a desktop computer the slowest
/// takes a few tenths of a second. The limit is wide because the test also runs on shared
/// machines with few and slow cores: it catches a step that takes many times too long, not one
/// that got a little slower.
constexpr double time_limit = 60.0;

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

/// Expects that the call throws DocumentError with the words in its message and leaves the
/// history of document as it was.
void refused(const Document& document, const std::function<void()>& call, const char* words) {
    INFO(words);
    const std::size_t steps = document.history().size();
    try {
        call();
        FAIL("not refused");
    } catch (const DocumentError& error) {
        CHECK_THAT(error.what(), ContainsSubstring(words));
    }
    CHECK(document.history().size() == steps);
}

} // namespace

TEST_CASE("linear gradients take their values by hand at pixel centres", "[document][gradient]") {
    // Along x from 2 to 12: the centre of column i is at i + 0.5, so t = (i + 0.5 - 2) / 10.
    Document document(filled(16, 3, 1, 0.0F));
    const LayerId layer = document.active_layer();
    const double from[] = {0.2};
    const double to[] = {0.8};
    REQUIRE(document.paint_gradient(linear({2.0, 0.0}, {12.0, 0.0}), from, to,
                                    Target{layer, TargetPart::pixels}));
    const Image& result = *document.layer(layer).pixels();
    for (std::size_t y = 0; y < 3; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            INFO("x " << x << ", y " << y);
            const double t = std::clamp((static_cast<double>(x) + 0.5 - 2.0) / 10.0, 0.0, 1.0);
            CHECK(result.at(x, y) == gradient_sample(0.2, 0.8, t));
        }
    }
    // Before the start and after the end the gradient is constant: exactly the end values.
    CHECK(result.at(0, 0) == 0.2F);
    CHECK(result.at(1, 2) == 0.2F);
    CHECK(result.at(12, 1) == 0.8F);
    CHECK(result.at(15, 1) == 0.8F);
    // Column 7: t = 0.55, 0.2 + 0.6 x 0.55 = 0.53.
    CHECK(std::abs(result.at(7, 0) - 0.53) < 1e-6);

    // Diagonal, from (0, 0) to (10, 10): t = ((x + 0.5) + (y + 0.5)) / 20, constant across.
    const Gradient diagonal = linear({0.0, 0.0}, {10.0, 10.0});
    CHECK(gradient_ramp(diagonal, {3.5, 4.5}) == 0.4);
    CHECK(gradient_ramp(diagonal, {4.5, 3.5}) == 0.4);
    CHECK(gradient_ramp(diagonal, {-5.0, -5.0}) == 0.0);
    CHECK(gradient_ramp(diagonal, {50.0, 0.0}) == 1.0);
    // The direction counts: from the end back to the start the ramp turns round.
    CHECK(gradient_ramp(linear({10.0, 10.0}, {0.0, 0.0}), {3.5, 4.5}) == 0.6);
    // Smooth: the smoothstep of t, t^2 (3 - 2 t); 0.4 gives 0.352.
    Gradient smooth = diagonal;
    smooth.smooth = true;
    CHECK(std::abs(gradient_ramp(smooth, {3.5, 4.5}) - 0.352) < 1e-15);
    CHECK(gradient_ramp(smooth, {-1.0, -1.0}) == 0.0);
    CHECK(gradient_ramp(smooth, {11.0, 11.0}) == 1.0);
    CHECK(gradient_ramp(smooth, {5.0, 5.0}) == 0.5);
}

TEST_CASE("radial gradients run from the centre to the circle through the end",
          "[document][gradient]") {
    // Centre (8, 8), radius 6: t = |p - (8, 8)| / 6, and 1 outside the circle.
    const Gradient gradient = radial({8.0, 8.0}, {8.0, 2.0});
    CHECK(gradient_ramp(gradient, {8.0, 8.0}) == 0.0);
    CHECK(gradient_ramp(gradient, {11.0, 8.0}) == 0.5);
    CHECK(gradient_ramp(gradient, {8.0, 11.0}) == 0.5);
    CHECK(std::abs(gradient_ramp(gradient, {11.6, 12.8}) - 1.0) < 1e-15);
    CHECK(gradient_ramp(gradient, {30.0, 0.0}) == 1.0);
    Document document(filled(17, 17, 3, 0.5F));
    const LayerId layer = document.active_layer();
    const double from[] = {1.0, 0.5, 0.0};
    const double to[] = {0.0, 0.25, 2.5};
    REQUIRE(document.paint_gradient(gradient, from, to, Target{layer, TargetPart::pixels}));
    const Image& result = *document.layer(layer).pixels();
    for (std::size_t y = 0; y < 17; ++y) {
        for (std::size_t x = 0; x < 17; ++x) {
            const double t = std::min(1.0, std::hypot(static_cast<double>(x) + 0.5 - 8.0,
                                                      static_cast<double>(y) + 0.5 - 8.0) /
                                               6.0);
            for (std::size_t c = 0; c < 3; ++c) {
                INFO("x " << x << ", y " << y << ", channel " << c);
                CHECK(result.at(x, y, c) == gradient_sample(from[c], to[c], t));
            }
        }
    }
    // The corners lie outside the circle: the end values exactly.
    CHECK(result.at(0, 0, 0) == 0.0F);
    CHECK(result.at(16, 16, 1) == 0.25F);
    CHECK(result.at(0, 16, 2) == 2.5F);
    CHECK(document.history().back().description == "Radial gradient on 'Image'");
    CHECK(document.history().back().kind == StepKind::gradient);
    CHECK_FALSE(document.history().back().replayable);
    REQUIRE(document.history().back().target.has_value());
    CHECK(*document.history().back().target == Target{layer, TargetPart::pixels});
}

TEST_CASE("a gradient mixes by its opacity and is limited by the selection",
          "[document][gradient]") {
    const Image below = without_metadata(starbench::test::varied_image(40, 30, 3, 5));
    const Gradient gradient = linear({0.0, 0.0}, {40.0, 0.0}, 0.6, true);
    const double from[] = {0.0, 0.1, 0.2};
    const double to[] = {1.0, 0.9, 0.8};
    // Every pixel by the mixing rule, with the weight opacity x the selection's weight.
    const auto expect = [&](const Image& result,
                            const std::function<double(std::size_t, std::size_t)>& weight) {
        std::size_t wrong = 0;
        for (std::size_t y = 0; y < 30; ++y) {
            for (std::size_t x = 0; x < 40; ++x) {
                const double s = gradient_ramp(
                    gradient, {static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
                for (std::size_t c = 0; c < 3; ++c) {
                    const float expected = reference_mix(
                        below.at(x, y, c), gradient_sample(from[c], to[c], s), weight(x, y));
                    const float got = result.at(x, y, c);
                    const bool same = (std::isnan(expected) && std::isnan(got)) || expected == got;
                    wrong += same ? 0 : 1;
                }
            }
        }
        CHECK(wrong == 0);
    };

    {
        INFO("without a selection");
        Document document{Image(below)};
        const LayerId layer = document.active_layer();
        REQUIRE(document.paint_gradient(gradient, from, to, Target{layer, TargetPart::pixels}));
        expect(*document.layer(layer).pixels(), [](std::size_t, std::size_t) { return 0.6; });
    }
    {
        INFO("with a soft selection, inverted and switched off");
        Document document{Image(below)};
        const LayerId layer = document.active_layer();
        document.select_shape(SelectionShape::ellipse(5.0, 3.0, 30.0, 25.0), 2.0,
                              SelectionCombination::replace);
        const Image weights = *document.selection()->image();
        const Target target{layer, TargetPart::pixels};
        REQUIRE(document.paint_gradient(gradient, from, to, target));
        expect(*document.layer(layer).pixels(),
               [&](std::size_t x, std::size_t y) { return 0.6 * weights.at(x, y); });
        document.undo();
        document.invert_selection();
        REQUIRE(document.paint_gradient(gradient, from, to, target));
        expect(*document.layer(layer).pixels(), [&](std::size_t x, std::size_t y) {
            return 0.6 * (1.0 - static_cast<double>(weights.at(x, y)));
        });
        document.undo();
        document.set_selection_enabled(false);
        REQUIRE(document.paint_gradient(gradient, from, to, target));
        expect(*document.layer(layer).pixels(), [](std::size_t, std::size_t) { return 0.6; });
    }
    {
        INFO("a selection that excludes everything, and opacity 0, paint nothing");
        Document document{Image(below)};
        const LayerId layer = document.active_layer();
        document.select_shape(SelectionShape::rectangle(100.0, 100.0, 120.0, 120.0), 0.0,
                              SelectionCombination::replace);
        const std::size_t steps = document.history().size();
        CHECK_FALSE(document.paint_gradient(gradient, from, to, Target{layer, TargetPart::pixels}));
        document.clear_selection();
        CHECK_FALSE(document.paint_gradient(linear({0.0, 0.0}, {1.0, 0.0}, 0.0), from, to,
                                            Target{layer, TargetPart::pixels}));
        CHECK(document.history().size() == steps + 1);
        CHECK(identical(*document.layer(layer).pixels(), below));
    }
}

TEST_CASE("gradients go into masks, also of adjustment layers", "[document][gradient]") {
    const starbench::Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    Document document(starbench::test::varied_image(24, 20, 3, 2));
    const LayerId curves =
        document.add_adjustment_layer(*stretch, stretch->default_parameters(), "Curves", 1);
    document.set_layer_mask(curves, filled(24, 20, 1, 0.5F));
    const double white[] = {1.0};
    const double black[] = {0.0};
    REQUIRE(document.paint_gradient(linear({0.0, 10.0}, {24.0, 10.0}), white, black,
                                    Target{curves, TargetPart::mask}));
    CHECK(document.history().back().description == "Linear gradient on the mask of 'Curves'");
    CHECK(document.history().back().kind == StepKind::gradient);
    const Image& mask = *document.layer(curves).mask();
    for (std::size_t x = 0; x < 24; ++x) {
        const double t = (static_cast<double>(x) + 0.5) / 24.0;
        CHECK(mask.at(x, 7) == gradient_sample(1.0, 0.0, t));
        CHECK(mask.at(x, 7) >= 0.0F);
        CHECK(mask.at(x, 7) <= 1.0F);
    }
    // The values stay between the ends against rounding, so a mask always stays in 0..1.
    const double low[] = {0.1};
    const double high[] = {0.7};
    REQUIRE(document.paint_gradient(radial({3.3, 4.1}, {17.9, 13.7}, 1.0, true), high, low,
                                    Target{curves, TargetPart::mask}));
    for (const float value : document.layer(curves).mask()->samples()) {
        CHECK(value >= 0.1F);
        CHECK(value <= 0.7F);
    }
}

TEST_CASE("gradients that cannot be painted are refused and change nothing",
          "[document][gradient]") {
    const starbench::Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    Document document(starbench::test::varied_image(20, 10, 3, 1));
    const LayerId bottom = document.active_layer();
    const LayerId adjustment =
        document.add_adjustment_layer(*stretch, stretch->default_parameters(), "Stretch", 1);
    const Gradient good = linear({0.0, 0.0}, {20.0, 0.0});
    const double rgb[] = {0.1, 0.2, 0.3};
    const double grey[] = {0.5};
    const Target pixels{bottom, TargetPart::pixels};
    refused(
        document,
        [&] { document.paint_gradient(good, rgb, rgb, {adjustment, TargetPart::pixels}); },
        "adjustment layer");
    refused(
        document, [&] { document.paint_gradient(good, grey, grey, {bottom, TargetPart::mask}); },
        "no mask");
    refused(document, [&] { document.paint_gradient(good, grey, rgb, pixels); }, "3 values");
    refused(document, [&] { document.paint_gradient(good, rgb, grey, pixels); }, "end value");
    const double nan[] = {0.1, std::nan(""), 0.3};
    refused(
        document, [&] { document.paint_gradient(good, nan, rgb, pixels); }, "not a finite number");
    const double huge[] = {0.1, 1e300, 0.3};
    refused(
        document, [&] { document.paint_gradient(good, rgb, huge, pixels); }, "not a finite number");
    document.set_layer_mask(adjustment, filled(20, 10, 1, 1.0F));
    const double bright[] = {1.5};
    refused(
        document,
        [&] { document.paint_gradient(good, grey, bright, {adjustment, TargetPart::mask}); },
        "from 0 to 1");
    refused(
        document,
        [&] { document.paint_gradient(good, rgb, rgb, {LayerId{999}, TargetPart::pixels}); }, "");

    const struct {
        Gradient gradient;
        const char* words;
    } cases[] = {
        {linear({3.0, 4.0}, {3.0, 4.0}), "same point"},
        {radial({3.0, 4.0}, {3.0, 4.0}), "same point"},
        {linear({std::nan(""), 4.0}, {3.0, 4.0}), "coordinate"},
        {linear({3.0, 4.0}, {2e9, 4.0}), "coordinate"},
        {linear({3.0, 4.0}, {3.0, std::numeric_limits<double>::infinity()}), "coordinate"},
        {linear({0.0, 0.0}, {1.0, 0.0}, 1.5), "opacity"},
        {linear({0.0, 0.0}, {1.0, 0.0}, std::nan("")), "opacity"},
    };
    for (const auto& entry : cases) {
        REQUIRE(gradient_problem(entry.gradient).has_value());
        CHECK_THAT(*gradient_problem(entry.gradient), ContainsSubstring(entry.words));
        refused(
            document, [&] { document.paint_gradient(entry.gradient, rgb, rgb, pixels); },
            entry.words);
    }
    CHECK_FALSE(gradient_problem(good).has_value());

    // Cancelled: nothing changes.
    const Image before = *document.layer(bottom).pixels();
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    const std::size_t steps = document.history().size();
    CHECK_THROWS_AS(document.paint_gradient(good, rgb, rgb, pixels, cancelled),
                    starbench::ProcessCancelled);
    CHECK_THROWS_AS(document.fill(rgb, 1.0, pixels, cancelled), starbench::ProcessCancelled);
    CHECK(document.history().size() == steps);
    CHECK(identical(*document.layer(bottom).pixels(), before));
}

TEST_CASE("fills set every selected sample by the mixing rule", "[document][gradient][fill]") {
    const Image below = without_metadata(starbench::test::varied_image(30, 20, 3, 8));
    Document document{Image(below)};
    const LayerId bottom = document.active_layer();
    const LayerId stars = document.add_pixel_layer(Image(below), "Stars", 1);
    const double value[] = {0.25, -0.5, 3.0};
    // At opacity 1 without a selection every sample is the value, bit for bit, NaN or not.
    REQUIRE(document.fill(value, 1.0, Target{stars, TargetPart::pixels}));
    CHECK(document.history().back().description == "Fill 'Stars'");
    CHECK(document.history().back().kind == StepKind::fill);
    CHECK_FALSE(document.history().back().replayable);
    const Image& full = *document.layer(stars).pixels();
    for (std::size_t c = 0; c < 3; ++c) {
        for (const float sample : full.plane(c)) {
            CHECK(sample == static_cast<float>(value[c]));
        }
    }
    // The other layer is shared, not copied.
    CHECK(identical(*document.layer(bottom).pixels(), below));

    // With an opacity and a soft selection, by the mixing rule.
    document.undo();
    document.select_shape(SelectionShape::ellipse(2.0, 2.0, 25.0, 17.0), 1.5,
                          SelectionCombination::replace);
    const Image weights = *document.selection()->image();
    REQUIRE(document.fill(value, 0.4, Target{stars, TargetPart::pixels}));
    const Image& mixed = *document.layer(stars).pixels();
    std::size_t wrong = 0;
    for (std::size_t y = 0; y < 20; ++y) {
        for (std::size_t x = 0; x < 30; ++x) {
            for (std::size_t c = 0; c < 3; ++c) {
                const float expected = reference_mix(
                    below.at(x, y, c), static_cast<float>(value[c]), 0.4 * weights.at(x, y));
                const float got = mixed.at(x, y, c);
                wrong += (expected == got || (std::isnan(expected) && std::isnan(got))) ? 0U : 1U;
            }
        }
    }
    CHECK(wrong == 0);

    // A mask.
    document.set_layer_mask(stars, filled(30, 20, 1, 1.0F));
    document.clear_selection();
    const double black[] = {0.0};
    REQUIRE(document.fill(black, 1.0, Target{stars, TargetPart::mask}));
    CHECK(document.history().back().description == "Fill the mask of 'Stars'");
    for (const float sample : document.layer(stars).mask()->samples()) {
        CHECK(sample == 0.0F);
    }
    // Refusals.
    const double grey[] = {0.5};
    refused(
        document, [&] { document.fill(value, 1.5, Target{stars, TargetPart::pixels}); }, "opacity");
    refused(
        document, [&] { document.fill(value, -0.1, Target{stars, TargetPart::pixels}); },
        "opacity");
    refused(
        document, [&] { document.fill(grey, 1.0, Target{stars, TargetPart::pixels}); }, "3 values");
    const double bright[] = {1.5};
    refused(
        document, [&] { document.fill(bright, 1.0, Target{stars, TargetPart::mask}); },
        "from 0 to 1");
    refused(
        document, [&] { document.fill(grey, 1.0, Target{bottom, TargetPart::mask}); }, "no mask");
    // Opacity 0 fills nothing.
    const std::size_t steps = document.history().size();
    CHECK_FALSE(document.fill(grey, 0.0, Target{stars, TargetPart::mask}));
    CHECK(document.history().size() == steps);
}

TEST_CASE("gradients and fills are steps that undo and redo restore exactly",
          "[document][gradient][fill]") {
    for (const bool on_disk : {false, true}) {
        INFO((on_disk ? "on disk" : "in memory"));
        HistorySettings settings;
        settings.memory_budget = on_disk ? 0 : std::size_t{1} << 40U;
        settings.directory = starbench::test::fresh_directory(on_disk ? "gradient_history_disk"
                                                                      : "gradient_history_memory");
        settings.recompute_limit = -1.0;
        const HistoryStorage storage(settings);
        Document document(starbench::test::varied_image(64, 48, 3, 9), storage);
        const LayerId bottom = document.active_layer();
        const LayerId top = document.add_pixel_layer(filled(64, 48, 3, 0.3F), "Stars", 1);
        document.set_layer_mask(top, filled(64, 48, 1, 1.0F));
        const auto bottom_pixels = document.layer(bottom).pixels();
        const Image first = *document.layer(top).pixels();
        const Image first_mask = *document.layer(top).mask();
        const double from[] = {0.9, 0.8, 0.7};
        const double to[] = {0.0, 0.1, 0.2};
        REQUIRE(document.paint_gradient(radial({32.0, 24.0}, {50.0, 24.0}, 0.8), from, to,
                                        Target{top, TargetPart::pixels}));
        const Image second = *document.layer(top).pixels();
        const double white[] = {1.0};
        const double black[] = {0.0};
        REQUIRE(document.paint_gradient(linear({0.0, 0.0}, {0.0, 48.0}, 1.0, true), white, black,
                                        Target{top, TargetPart::mask}));
        const Image mask = *document.layer(top).mask();
        const double grey[] = {0.25};
        REQUIRE(document.fill(grey, 0.5, Target{top, TargetPart::mask}));
        const Image filled_mask = *document.layer(top).mask();
        storage.wait_until_idle();
        if (on_disk) {
            CHECK(document.history_disk() > 0);
        }
        document.undo();
        CHECK(identical(*document.layer(top).mask(), mask));
        document.undo();
        CHECK(identical(*document.layer(top).mask(), first_mask));
        CHECK(identical(*document.layer(top).pixels(), second));
        document.undo();
        CHECK(identical(*document.layer(top).pixels(), first));
        document.redo();
        document.redo();
        document.redo();
        CHECK(identical(*document.layer(top).pixels(), second));
        CHECK(identical(*document.layer(top).mask(), filled_mask));
        CHECK(document.layer(bottom).pixels() == bottom_pixels);
    }
}

TEST_CASE("gradients and fills do not depend on the number of threads",
          "[document][gradient][fill]") {
    ExecutionContext one;
    one.thread_limit = 1;
    ExecutionContext three;
    three.thread_limit = 3;
    const double from[] = {0.1, 0.7, 0.3};
    const double to[] = {0.9, 0.2, 1.3};
    const auto paint = [&](const ExecutionContext& context, bool fill) {
        Document document(starbench::test::varied_image(301, 203, 3, 4));
        document.select_shape(SelectionShape::ellipse(10.0, 10.0, 290.0, 190.0), 3.0,
                              SelectionCombination::replace);
        const Target target = document.target();
        if (fill) {
            document.fill(from, 0.7, target, context);
        } else {
            document.paint_gradient(radial({140.3, 90.7}, {10.0, 30.0}, 0.9, true), from, to,
                                    target, context);
        }
        return *document.layer(target.layer).pixels();
    };
    for (const bool fill : {false, true}) {
        INFO((fill ? "fill" : "gradient"));
        const Image single = paint(one, fill);
        CHECK(identical(single, paint(three, fill)));
        CHECK(identical(single, paint(ExecutionContext{}, fill)));
    }
}

TEST_CASE("gradients and fills on an image of 6000 x 4000 pixels are quick",
          "[document][gradient][fill]") {
    HistorySettings settings;
    settings.memory_budget = std::size_t{1} << 40U;
    const HistoryStorage storage(settings);
    Document document(Image(6000, 4000, 3), storage);
    const LayerId layer = document.active_layer();
    document.set_layer_mask(layer, filled(6000, 4000, 1, 1.0F));
    const double from[] = {0.2, 0.3, 0.4};
    const double to[] = {0.8, 0.1, 0.0};
    const double white[] = {1.0};
    const double black[] = {0.0};
    const struct {
        const char* name;
        std::function<bool()> run;
    } runs[] = {
        {"a linear gradient on the RGB pixels",
         [&] {
             return document.paint_gradient(linear({0.0, 0.0}, {6000.0, 4000.0}), from, to,
                                            Target{layer, TargetPart::pixels});
         }},
        {"a smooth radial gradient on the mask",
         [&] {
             return document.paint_gradient(radial({3000.0, 2000.0}, {5000.0, 2000.0}, 1.0, true),
                                            white, black, Target{layer, TargetPart::mask});
         }},
        {"a fill of the RGB pixels at 50 %",
         [&] { return document.fill(from, 0.5, Target{layer, TargetPart::pixels}); }},
    };
    for (const auto& run : runs) {
        const auto start = std::chrono::steady_clock::now();
        const bool painted = run.run();
        const double seconds = seconds_since(start);
        WARN(run.name << " on 6000 x 4000 pixels: " << seconds << " s");
        CHECK(painted);
        CHECK(seconds < time_limit);
    }
}
