// SPDX-License-Identifier: GPL-3.0-or-later

// The quick pass of previews in an image whose adjustment layers measure the image or scale
// (ImageSession, "Quick pass"): the stack of a stretched image with its luminance and stars, each
// with its stretch clipped to it, built small; a preview on each of its six layers uses the quick
// pass, which is the exact result at the grid's pixels where it says it is exact (stride 1), the
// result of the blocks' means with the kept measurements at a larger stride, and marked where it
// is an approximation; an adjustment layer that scales makes the quick result one that
// scales; a layer that measures without a kept measurement holds the quick pass back; a preview
// of all layers has one too; and the exact result replaces the quick one when it comes. The
// passes are driven by holding the exact pass back, never by waiting for a time.

#include "app_test_support.h"
#include "compute_devices.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "quick_preview.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QGuiApplication>
#include <QLabel>
#include <QObject>
#include <QSemaphore>
#include <QTest>
#include <QWidget>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using starbench::BlendMode;
using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::NewPixelLayer;
using starbench::ParameterSet;
using starbench::PointList;
using starbench::Process;
using starbench::ReducedPreview;
using starbench::app::ComputeChoice;
using starbench::app::ImageSession;
using starbench::app::QuickPreview;
using starbench::app::RenderedDocument;
using starbench::app::Rendition;
using starbench::app::ViewArea;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

const Process& curves() { return starbench::app::test::process("curves"); }
const Process& statistical_stretch() {
    return starbench::app::test::process("statistical_stretch");
}
const Process& star_stretch() { return starbench::app::test::process("star_stretch"); }
const Process& blur() { return starbench::app::test::process("gaussian_blur"); }

ParameterSet curve(double middle) {
    ParameterSet parameters = curves().default_parameters();
    parameters.set("points", PointList{{0.0, 0.0}, {0.3, middle}, {1.0, 1.0}});
    return parameters;
}

ParameterSet stretch_with(const char* channels, double target = 0.25) {
    ParameterSet parameters = statistical_stretch().default_parameters();
    parameters.set("channels", std::string(channels));
    parameters.set("background_target", target);
    return parameters;
}

ParameterSet star_stretch_with(double amount) {
    ParameterSet parameters = star_stretch().default_parameters();
    parameters.set("amount", amount);
    return parameters;
}

const ComputeChoice cpu{std::nullopt, QStringLiteral("CPU")};

/// An image for a layer: no metadata of its own.
Image layer_image(Image image) {
    image.metadata() = {};
    return image;
}

/// A grey linear image in three equal channels, as a luminance layer is.
Image grey_linear(std::size_t width, std::size_t height, unsigned seed) {
    const Image grey = starbench::app::test::linear_image(width, height, 1, seed);
    Image image(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(grey.plane(0).begin(), grey.plane(0).end(), image.plane(c).begin());
    }
    return image;
}

NewPixelLayer luminosity_layer() {
    NewPixelLayer settings;
    settings.blend_mode = BlendMode::luminosity;
    return settings;
}

NewPixelLayer screen_layer() {
    NewPixelLayer settings;
    settings.blend_mode = BlendMode::screen;
    return settings;
}

/// The stack of a stretched image, from the bottom: Image (pixels), Statistical Stretch
/// (adjustment, clipped), L (pixels, Luminosity), Statistical Stretch 2 (adjustment, clipped),
/// Stars (pixels, Screen), Star Stretch (adjustment, clipped).
struct Stack {
    std::unique_ptr<ImageSession> session;
    LayerId image{};
    LayerId stretch{};
    LayerId luminance{};
    LayerId stretch_two{};
    LayerId stars{};
    LayerId star_stretch{};
    /// What the layers that measure measured when the session was opened.
    std::vector<starbench::app::LayerMeasurement> measured;
};

/// The document of the stack.
Document stack_document(std::size_t width, std::size_t height, Stack& ids) {
    Document document(starbench::app::test::linear_image(width, height, 3, 1));
    ids.image = document.active_layer();
    ids.stretch = document.add_adjustment_layer(statistical_stretch(), stretch_with("linked"),
                                                "Statistical Stretch", 1, true);
    ids.luminance = document.add_pixel_layer(layer_image(grey_linear(width, height, 2)), "L", 2,
                                             luminosity_layer());
    ids.stretch_two = document.add_adjustment_layer(statistical_stretch(), stretch_with("each"),
                                                    "Statistical Stretch 2", 3, true);
    Image stars = starbench::app::test::linear_image(width, height, 3, 3);
    for (float& sample : stars.samples()) {
        sample = sample > 0.5F ? sample : 0.0F;
    }
    ids.stars = document.add_pixel_layer(layer_image(std::move(stars)), "Stars", 4, screen_layer());
    ids.star_stretch = document.add_adjustment_layer(star_stretch(), star_stretch_with(4.0),
                                                     "Star Stretch", 5, true);
    return document;
}

/// A session of the stack, opened as a file would be: its first render computes every layer,
/// and the layers that measure report what they measured. With from_cache, the first render takes
/// the composites from the render cache of an earlier one and measures nothing.
Stack owners_stack(SessionEnvironment& environment, std::size_t width, std::size_t height,
                   bool from_cache = false) {
    Stack stack;
    auto document = std::make_shared<Document>(stack_document(width, height, stack));
    if (from_cache) {
        static_cast<void>(document->render());
    }
    Rendition rendition = starbench::app::render_document(*document, {});
    CHECK(rendition.measurements.size() == (from_cache ? 0U : 2U));
    stack.measured = rendition.measurements;
    stack.session = std::make_unique<ImageSession>(
        QStringLiteral("stack.xisf"), RenderedDocument{document, std::move(rendition)},
        environment.devices, environment.pool, environment.log);
    return stack;
}

/// Records the quick results a session shows.
struct QuickRecorder {
    explicit QuickRecorder(ImageSession& session) {
        QObject::connect(&session, &ImageSession::quick_preview_changed, &context,
                         [this, &session] {
                             if (auto quick = session.quick_preview()) {
                                 results.push_back(std::move(quick));
                             }
                         });
    }
    QObject context;
    std::vector<std::shared_ptr<const QuickPreview>> results;
};

/// Waits for a new quick result and returns it.
std::shared_ptr<const QuickPreview> next_quick(QuickRecorder& recorder, std::size_t before) {
    REQUIRE(wait_until([&] { return recorder.results.size() > before; }));
    return recorder.results.back();
}

/// Runs a step of the session and waits for its end.
void run(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    bool done = false;
    QObject::connect(&session, &ImageSession::step_finished, &owner,
                     [&](QObject* from, const starbench::app::StepResult& /*result*/) {
                         done = done || from == &owner;
                     });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return done && !session.busy(); }));
}

/// Waits until the exact result of the latest request is shown.
void wait_for_exact(ImageSession& session) {
    REQUIRE(wait_until([&] {
        return session.shown().preview_result && !session.preview_busy() && !session.shown().quick;
    }));
}

/// Waits until the preview shows a result without a quick pass.
void wait_for_exact_alone(ImageSession& session) {
    REQUIRE(wait_until([&] { return session.shown().preview_result && !session.preview_busy(); }));
}

/// The pixels of the quick result's grid of an image.
Image on_grid(const Image& image, const QuickPreview& quick) {
    return starbench::app::pick_pixels(image, quick.grid.columns, quick.grid.rows);
}

/// Whether the samples of two images are bit-identical (metadata is not compared).
bool same_samples(Image a, Image b) {
    a.metadata() = {};
    b.metadata() = {};
    return identical(a, b);
}

/// New settings for an adjustment layer of the stack: a stronger Star Stretch, or a Statistical
/// Stretch with another target and black point in the mode it has, which its measurement serves;
/// another for each variant.
ParameterSet changed_settings(const Document& document, LayerId layer, int variant = 0) {
    const starbench::Layer& adjustment = document.layer(layer);
    if (adjustment.process() == &star_stretch()) {
        return star_stretch_with(6.0 + variant);
    }
    ParameterSet parameters = *adjustment.parameters();
    parameters.set("background_target", 0.18 + 0.02 * variant);
    parameters.set("shadow_clipping", 3.0);
    return parameters;
}

/// The curve of the previews on pixel layers; another for each variant.
ParameterSet pixels_curve(int variant) { return curve(0.42 + 0.04 * variant); }

/// Asks for a preview on the layer: Curves on a pixel layer, new settings of an adjustment
/// layer.
void preview_on(ImageSession& session, QObject& owner, LayerId layer, int variant = 0) {
    if (session.document().layer(layer).kind() == starbench::LayerKind::adjustment) {
        session.show_adjustment_preview(&owner, layer,
                                        changed_settings(session.document(), layer, variant), cpu);
        return;
    }
    REQUIRE(session.set_active_layer(nullptr, layer));
    session.show_preview(&owner, curves(), pixels_curve(variant), cpu);
}

/// The measurements the layers that measure take from their inputs in the session's document as
/// it is: those a render of it anew reports, which are what the session keeps.
starbench::LayerMeasurements measurements_now(const ImageSession& session) {
    auto copy = std::make_shared<Document>(session.document().copy_of_current_state());
    copy->drop_render_cache();
    starbench::LayerMeasurements given;
    for (const starbench::app::LayerMeasurement& kept :
         starbench::app::render_document(*copy, {}).measurements) {
        given.layers[kept.layer] = kept.measurement;
    }
    return given;
}

/// What the quick pass gives where it is computed independently: the document reduced to the
/// grid's blocks (its pixels at stride 1), the change on it, rendered with the measurements the
/// layers that measure take from the document as it is.
Image quick_expected(const ImageSession& session, const std::function<void(Document&)>& change,
                     const QuickPreview& quick, bool adjustment = false) {
    std::vector<float> fractions;
    Document reduced =
        adjustment ? starbench::app::split_adjustment_blocks(session.document(), quick.grid,
                                                             starbench::HistoryStorage::shared(),
                                                             *session.image(), fractions)
                   : starbench::app::test::reduced_to_blocks(session.document(), quick.grid);
    change(reduced);
    starbench::ExecutionContext with_measured;
    with_measured.measured = measurements_now(session);
    const auto rendered = reduced.render(with_measured);
    return adjustment ? starbench::app::combine_adjustment_blocks(*rendered, fractions) : *rendered;
}

/// The change of preview_on, on a document.
std::function<void(Document&)> change_on(LayerId layer) {
    return [layer](Document& document) {
        if (document.layer(layer).kind() == starbench::LayerKind::adjustment) {
            document.set_adjustment_parameters(layer, changed_settings(document, layer));
        } else {
            document.set_active_layer(layer);
            document.apply(curves(), pixels_curve(0));
        }
    };
}

/// The exact result of preview_on: the request on a copy of the document, rendered.
Image exact_on(const ImageSession& session, LayerId layer) {
    Document copy = session.document();
    if (copy.layer(layer).kind() == starbench::LayerKind::adjustment) {
        copy.set_adjustment_parameters(layer, changed_settings(copy, layer));
    } else {
        copy.set_active_layer(layer);
        copy.apply(curves(), pixels_curve(0));
    }
    return *copy.render();
}

const ViewArea fitted{0.0, 0.0, 0.3, 60, 45};
const ViewArea one_to_one{10.0, 5.0, 1.0, 100, 80};

} // namespace

TEST_CASE("quick preview of layers: Statistical Stretch keeps a bright pixel in proportion",
          "[app][quick_preview][quick_layers]") {
    SessionEnvironment environment;
    Image image(95, 71, 3);
    std::ranges::fill(image.samples(), 0.0001F);
    for (std::size_t c = 0; c < 3; ++c) {
        image.at(17, 9, c) = 1.0F;
    }
    // A red peak in the last, partial block beside several ordinary pixels.
    image.at(94, 70, 0) = 1.0F;
    auto session = environment.session(image);
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, statistical_stretch(), stretch_with("linked"));
    });
    const LayerId layer = session->document().active_layer();
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    for (const std::size_t k : {3U, 4U, 8U}) {
        CAPTURE(k);
        session->show_view_area({0.0, 0.0, 1.0 / static_cast<double>(k), 96 / k, 72 / k});
        for (const double target : {0.15, 0.35}) {
            const ParameterSet parameters = stretch_with("linked", target);
            const auto before = recorder.results.size();
            session->show_adjustment_preview(&owner, layer, parameters, cpu);
            const auto quick = next_quick(recorder, before);
            REQUIRE(quick->grid.stride == k);
            Document exact = session->document();
            exact.set_adjustment_parameters(layer, parameters);
            const Image expected = starbench::app::block_means(*exact.render(), quick->grid.columns,
                                                               quick->grid.rows, k);
            for (std::size_t c = 0; c < 3; ++c) {
                CHECK(std::abs(quick->result->at(17 / k, 9 / k, c) -
                               expected.at(17 / k, 9 / k, c)) < 1.0F / 255.0F);
                CHECK(std::abs(quick->result->at(94 / k, 70 / k, c) -
                               expected.at(94 / k, 70 / k, c)) < 1.0F / 255.0F);
                CHECK(quick->result->at(0, 0, c) == expected.at(0, 0, c));
            }
        }
    }
}

TEST_CASE("quick preview of layers: storing the settings keeps the quick picture until adoption",
          "[app][quick_preview][quick_layers]") {
    SessionEnvironment environment;
    environment.pool.setMaxThreadCount(1);
    auto session = environment.session(starbench::app::test::linear_image(120, 90, 3, 1));
    run(*session, [&](QObject* owner) {
        return session->add_adjustment_layer(owner, statistical_stretch(), stretch_with("linked"));
    });
    const LayerId layer = session->document().active_layer();
    const auto original = session->image();
    const auto parameters = stretch_with("linked", 0.4);
    QObject owner;
    session->set_exact_preview_delay(std::chrono::milliseconds(0));
    session->set_full_preview_budget(std::chrono::milliseconds(0));
    session->show_view_area(fitted);
    session->show_adjustment_preview(&owner, layer, parameters, cpu);
    REQUIRE(wait_until([&] { return session->full_preview_on_request(); }));
    REQUIRE(session->shown().quick);

    bool reverted = false;
    const auto check_picture = [&] {
        const auto shown = session->shown();
        reverted |= !shown.quick && shown.image == original;
    };
    QObject::connect(session.get(), &ImageSession::quick_preview_changed, &owner, check_picture);
    QObject::connect(session.get(), &ImageSession::shown_changed, &owner, check_picture);
    // Queue the exact pass and the store in order. The store cancels the exact pass before
    // either can finish, just as when the form settles during a long render.
    auto gate = std::make_shared<QSemaphore>();
    environment.pool.start([gate] { gate->acquire(); });
    session->compute_full_preview(&owner);
    const bool started = session->set_adjustment_parameters(&owner, layer, parameters);
    gate->release();
    REQUIRE(started);
    SECTION("The settings are still those being stored") {
        REQUIRE(wait_until([&] { return !session->busy(); }));
        CHECK_FALSE(session->shown().preview);
    }
    SECTION("The slider moves again before the store completes") {
        const auto next = stretch_with("linked", 0.3);
        session->show_adjustment_preview(&owner, layer, next, cpu);
        REQUIRE(wait_until([&] { return !session->busy() && session->full_preview_on_request(); }));
        session->compute_full_preview(&owner);
        wait_for_exact(*session);
        Document expected = session->document();
        expected.set_adjustment_parameters(layer, next);
        CHECK(identical(*session->shown().image, *expected.render()));
    }
    CHECK_FALSE(reverted);
    CHECK(*session->document().layer(layer).parameters() == parameters);
}

TEST_CASE("quick preview of layers: every layer of a stretched stack is previewed quickly",
          "[app][quick_preview][quick_layers]") {
    SessionEnvironment environment;
    struct Case {
        const char* name;
        LayerId Stack::*layer;
        /// Whether a layer that measures lies above what the preview changes, so that the
        /// quick result is an approximation.
        bool approximate;
    };
    const std::vector<Case> cases{
        {"Curves on Image, below Statistical Stretch", &Stack::image, true},
        {"the settings of Statistical Stretch", &Stack::stretch, false},
        {"Curves on L, below Statistical Stretch 2", &Stack::luminance, true},
        {"the settings of Statistical Stretch 2", &Stack::stretch_two, false},
        {"Curves on Stars, below the pointwise Star Stretch", &Stack::stars, false},
        {"the settings of Star Stretch", &Stack::star_stretch, false},
    };
    for (const Case& test : cases) {
        CAPTURE(test.name);
        for (const ViewArea& area : {fitted, one_to_one}) {
            CAPTURE(area.scale);
            Stack stack = owners_stack(environment, 200, 150);
            ImageSession& session = *stack.session;
            const LayerId layer = stack.*test.layer;
            QuickRecorder recorder(session);
            QObject owner;
            session.hold_exact_preview(true);
            session.set_exact_preview_delay(std::chrono::milliseconds(0));
            session.show_view_area(area);
            preview_on(session, owner, layer);
            const auto quick = next_quick(recorder, 0);
            CHECK(session.shown().quick);
            CHECK(quick->kind == ReducedPreview::exact);
            CHECK(quick->approximate == test.approximate);
            CHECK(quick->reduced() == test.approximate);
            const Image exact = exact_on(session, layer);
            if (test.approximate) {
                CHECK_FALSE(quick->exact_on_screen());
                // The approximation, computed independently: the document reduced to the grid,
                // Curves on the layer, rendered with what the layers that measure measured when
                // the session was opened.
                Document reduced =
                    starbench::app::test::reduced_to_blocks(session.document(), quick->grid);
                reduced.set_active_layer(layer);
                reduced.apply(curves(), pixels_curve(0));
                starbench::LayerMeasurements given;
                for (const starbench::app::LayerMeasurement& kept : stack.measured) {
                    given.layers[kept.layer] = kept.measurement;
                }
                REQUIRE(given.layers.size() == 2);
                starbench::ExecutionContext with_measured;
                with_measured.measured = given;
                CHECK(same_samples(*quick->result, *reduced.render(with_measured)));
                // Not the reduced copy measured anew.
                Document measuring = reduced.copy_of_current_state();
                measuring.drop_render_cache();
                CHECK_FALSE(same_samples(*quick->result, *measuring.render()));
            } else if (quick->grid.stride == 1) {
                // Bit for bit at the grid's pixels, as for a pointwise stack.
                CHECK(identical(*quick->result, on_grid(exact, *quick)));
                CHECK(quick->exact_on_screen());
            } else {
                // The blocks' means of every layer, the change on them, and the layers that
                // measure with what they measured on the whole image, not on the blocks.
                const bool adjustment =
                    session.document().layer(layer).kind() == starbench::LayerKind::adjustment;
                CHECK(same_samples(*quick->result,
                                   quick_expected(session, change_on(layer), *quick, adjustment)));
                CHECK_FALSE(quick->exact_on_screen());
            }
            // The exact result replaces it.
            session.hold_exact_preview(false);
            wait_for_exact(session);
            CHECK_FALSE(session.quick_preview());
            CHECK(identical(*session.shown().image, exact));
            session.end_preview(&owner);
        }
    }
}

TEST_CASE("quick preview of layers: a layer that measures and does not run in the render holds "
          "nothing back",
          "[app][quick_preview][quick_layers]") {
    // Auto Stretch, clipped to a hidden base,
    // or below a pixel layer that covers everything below it, the render does not run it, so a
    // preview of Curves elsewhere has a quick pass, exact at the grid's pixels.
    SessionEnvironment environment;
    const Process& auto_stretch = starbench::app::test::process("auto_stretch");
    for (const bool covered : {false, true}) {
        CAPTURE(covered);
        Document document(starbench::app::test::linear_image(120, 90, 3, 1));
        LayerId previewed = document.active_layer();
        LayerId stretch{};
        if (covered) {
            stretch = document.add_adjustment_layer(auto_stretch, auto_stretch.default_parameters(),
                                                    "Auto Stretch", 1);
            previewed = document.add_pixel_layer(
                layer_image(starbench::app::test::linear_image(120, 90, 3, 2)), "Cover", 2);
        } else {
            const LayerId hidden = document.add_pixel_layer(
                layer_image(starbench::app::test::linear_image(120, 90, 3, 2)), "Hidden", 1);
            stretch = document.add_adjustment_layer(auto_stretch, auto_stretch.default_parameters(),
                                                    "Auto Stretch", 2, true);
            document.set_layer_visible(hidden, false);
        }
        const std::size_t position = document.position_of(stretch);
        // The layer itself is visible, in no hidden group: it takes part, but does not run.
        REQUIRE(document.layer_takes_part(position));
        CHECK_FALSE(document.adjustment_runs_in_render(position));
        auto shared = std::make_shared<Document>(std::move(document));
        Rendition rendition = starbench::app::render_document(*shared, {});
        ImageSession session(QStringLiteral("layers.xisf"),
                             RenderedDocument{shared, std::move(rendition)}, environment.devices,
                             environment.pool, environment.log);
        QuickRecorder recorder(session);
        QObject owner;
        session.hold_exact_preview(true);
        session.set_exact_preview_delay(std::chrono::milliseconds(0));
        session.show_view_area(fitted);
        preview_on(session, owner, previewed);
        const auto quick = next_quick(recorder, 0);
        CHECK(quick->kind == ReducedPreview::exact);
        CHECK_FALSE(quick->approximate);
        CHECK(same_samples(*quick->result, quick_expected(session, change_on(previewed), *quick)));
        session.hold_exact_preview(false);
        wait_for_exact(session);
        session.end_preview(&owner);
    }
    // Shown, Auto Stretch runs and can supply its measurement for a quick pass.
    Document document(starbench::app::test::linear_image(40, 30, 3, 1));
    const LayerId stretch = document.add_adjustment_layer(
        auto_stretch, auto_stretch.default_parameters(), "Auto Stretch", 1);
    CHECK(document.adjustment_runs_in_render(document.position_of(stretch)));
    CHECK_FALSE(document.adjustment_runs_in_render(0));
}

TEST_CASE("quick preview of layers: a quick result that is an approximation is marked",
          "[app][quick_preview][quick_layers]") {
    SessionEnvironment environment;
    Stack stack = owners_stack(environment, 160, 120);
    ImageSession* session = stack.session.get();
    REQUIRE(session->set_active_layer(nullptr, stack.image));
    starbench::app::ImageWindow window(stack.session.release());
    window.resize(400, 300);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    starbench::app::ComputeDevices devices;
    starbench::app::ProcessWindow process_window(curves(), devices);
    process_window.show();
    process_window.set_active_session(session);
    session->hold_exact_preview(true);
    process_window.form().set_parameters(pixels_curve(0));
    process_window.set_preview(true);
    REQUIRE(wait_until([&] { return session->shown().quick; }));
    const auto quick = session->quick_preview();
    REQUIRE(quick);
    CHECK(quick->approximate);
    REQUIRE(wait_until([&] {
        return process_window.message_label()->text().contains(QStringLiteral("approximate"));
    }));
    // The readout does not give the values as the step's.
    const QPoint point = window.view().rect().center();
    QTest::mouseMove(&window.view(), point);
    REQUIRE(wait_until([&] { return window.pointer_text().startsWith(QStringLiteral("x ")); }));
    CHECK(window.pointer_text().contains(QStringLiteral("reduced preview")));

    session->hold_exact_preview(false);
    wait_for_exact(*session);
    CHECK_FALSE(process_window.message_label()->text().contains(QStringLiteral("approximate")));
    QTest::mouseMove(&window.view(), point + QPoint(1, 0));
    REQUIRE(wait_until([&] { return !window.pointer_text().contains(QStringLiteral("reduced")); }));
    process_window.set_preview(false);
}

TEST_CASE("quick preview of layers: an adjustment layer that scales makes the quick result scale",
          "[app][quick_preview][quick_layers]") {
    SessionEnvironment environment;
    const Image image = starbench::test::varied_image(150, 120, 3, 5);
    auto session = environment.session(image);
    ParameterSet radius = blur().default_parameters();
    radius.set("radius", 6.0);
    run(*session,
        [&](QObject* owner) { return session->add_adjustment_layer(owner, blur(), radius); });
    const LayerId bottom = session->document().layer_ids().front();
    REQUIRE(session->set_active_layer(nullptr, bottom));
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(fitted);
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    const auto quick = next_quick(recorder, 0);
    CHECK(quick->kind == ReducedPreview::scaled);
    CHECK(quick->reduced());
    CHECK_FALSE(quick->approximate);
    const std::size_t stride = starbench::app::quick_stride(fitted.scale);
    REQUIRE(quick->grid.stride == stride);
    // The means of the blocks, Curves on them, and the blur with its radius scaled alike.
    Document reduced(
        starbench::app::block_means(image, quick->grid.columns, quick->grid.rows, stride));
    reduced.apply(curves(), curve(0.6));
    reduced.add_adjustment_layer(
        blur(), starbench::reduced_parameters(radius, static_cast<double>(stride)), "Blur", 1);
    CHECK(identical(*quick->result, *reduced.render()));
    session->hold_exact_preview(false);
    wait_for_exact(*session);
    Document copy = session->document();
    copy.apply(curves(), curve(0.6));
    CHECK(identical(*session->shown().image, *copy.render()));
    session->end_preview(&owner);

    // At 1:1 nothing is reduced: the exact preview alone.
    session->hold_exact_preview(true);
    session->show_view_area(one_to_one);
    const std::size_t before = recorder.results.size();
    session->show_preview(&owner, curves(), curve(0.7), cpu);
    wait_for_exact_alone(*session);
    CHECK(recorder.results.size() == before);
    session->end_preview(&owner);
}

TEST_CASE("quick preview of layers: Unsharp Mask with Brightness only scales like Each channel",
          "[app][quick_preview][quick_layers][brightness_guard]") {
    // Brightness only measures the sky noise of the image it treats, on a reduced copy the
    // copy's: it scales as Each channel does, for its own preview on three channels and on one,
    // and as an adjustment layer above a pixel layer that another preview changes. The exact
    // pass is held back until the quick result arrives. A budget of an hour then lets it
    // follow on its own, however long the quick pass took.
    const Process& sharpen = starbench::app::test::process("unsharp_mask");
    ParameterSet brightness = sharpen.default_parameters();
    brightness.set("radius", 6.0);
    brightness.set("amount", 1.0);
    brightness.set_from_text("colour", "brightness");
    CHECK(starbench::reduced_preview_with(brightness) == ReducedPreview::scaled);

    // A button another test left held (a double click that closed its window) would hold the
    // exact pass back as a slider held does (ImageSession::start_exact).
    QWidget surface;
    surface.show();
    for (const Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton, Qt::MiddleButton}) {
        if (QGuiApplication::mouseButtons().testFlag(button)) {
            QTest::mouseRelease(&surface, button, Qt::NoModifier, QPoint(1, 1));
        }
    }
    REQUIRE(QGuiApplication::mouseButtons() == Qt::NoButton);
    SessionEnvironment environment;
    const std::size_t stride = starbench::app::quick_stride(fitted.scale);
    {
        const Image mono = starbench::test::varied_image(150, 120, 1, 6);
        auto session = environment.session(mono);
        session->set_full_preview_budget(std::chrono::hours(1));
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        session->show_view_area(fitted);
        session->show_preview(&owner, sharpen, brightness, cpu);
        const auto own = next_quick(recorder, 0);
        CHECK(own->kind == ReducedPreview::scaled);
        REQUIRE(own->grid.stride == stride);
        Image copy = starbench::app::block_means(mono, own->grid.columns, own->grid.rows, stride);
        sharpen.apply(copy, starbench::reduced_parameters(brightness, static_cast<double>(stride)));
        CHECK(same_samples(*own->result, copy));
        session->hold_exact_preview(false);
        wait_for_exact(*session);
        session->end_preview(&owner);
    }
    const Image image = starbench::test::varied_image(150, 120, 3, 5);
    auto session = environment.session(image);
    session->set_full_preview_budget(std::chrono::hours(1));
    QuickRecorder recorder(*session);
    QObject owner;
    session->hold_exact_preview(true);
    session->show_view_area(fitted);
    session->show_preview(&owner, sharpen, brightness, cpu);
    const auto own = next_quick(recorder, 0);
    CHECK(own->kind == ReducedPreview::scaled);
    REQUIRE(own->grid.stride == stride);
    Image copy = starbench::app::block_means(image, own->grid.columns, own->grid.rows, stride);
    sharpen.apply(copy, starbench::reduced_parameters(brightness, static_cast<double>(stride)));
    CHECK(same_samples(*own->result, copy));
    session->hold_exact_preview(false);
    wait_for_exact(*session);
    session->end_preview(&owner);

    run(*session,
        [&](QObject* step) { return session->add_adjustment_layer(step, sharpen, brightness); });
    const LayerId bottom = session->document().layer_ids().front();
    REQUIRE(session->set_active_layer(nullptr, bottom));
    session->hold_exact_preview(true);
    const std::size_t before = recorder.results.size();
    session->show_preview(&owner, curves(), curve(0.6), cpu);
    const auto below = next_quick(recorder, before);
    CHECK(below->kind == ReducedPreview::scaled);
    REQUIRE(below->grid.stride == stride);
    Document reduced(
        starbench::app::block_means(image, below->grid.columns, below->grid.rows, stride));
    reduced.apply(curves(), curve(0.6));
    reduced.add_adjustment_layer(
        sharpen, starbench::reduced_parameters(brightness, static_cast<double>(stride)),
        "Unsharp Mask", 1);
    CHECK(identical(*below->result, *reduced.render()));
    session->hold_exact_preview(false);
    wait_for_exact(*session);
    session->end_preview(&owner);
}

TEST_CASE("quick preview of layers: a layer that measures without a kept measurement holds it "
          "back",
          "[app][quick_preview][quick_layers]") {
    SessionEnvironment environment;
    // Opened from composites already computed: nothing was measured.
    Stack stack = owners_stack(environment, 120, 90, true);
    ImageSession& session = *stack.session;
    QuickRecorder recorder(session);
    QObject owner;
    session.hold_exact_preview(true);
    session.show_view_area(fitted);
    preview_on(session, owner, stack.stars);
    wait_for_exact_alone(session);
    CHECK(recorder.results.empty());
    CHECK_FALSE(session.shown().quick);
    CHECK(identical(*session.shown().image, exact_on(session, stack.stars)));
    session.end_preview(&owner);

    // New settings of both stretches, stored: the renders measure them, and the quick pass
    // serves from then on.
    for (const LayerId layer : {stack.stretch, stack.stretch_two}) {
        const ParameterSet settings = changed_settings(session.document(), layer);
        run(session, [&](QObject* step) {
            return session.set_adjustment_parameters(step, layer, settings);
        });
    }
    preview_on(session, owner, stack.stars);
    const auto quick = next_quick(recorder, 0);
    CHECK_FALSE(quick->approximate);
    CHECK(same_samples(*quick->result, quick_expected(session, change_on(stack.stars), *quick)));
    session.end_preview(&owner);

    // A layer whose process cannot run with a measurement holds it back as before.
    const Process& noise = starbench::app::test::process("wavelet_noise_reduction");
    run(session, [&](QObject* step) {
        return session.add_adjustment_layer(step, noise, noise.default_parameters());
    });
    const std::size_t before = recorder.results.size();
    preview_on(session, owner, stack.stars);
    wait_for_exact_alone(session);
    CHECK(recorder.results.size() == before);
    session.end_preview(&owner);
}

TEST_CASE("quick preview of layers: a preview of all layers has a quick pass",
          "[app][quick_preview][quick_layers]") {
    SessionEnvironment environment;
    const auto exact_of = [](const ImageSession& session, const Process& process,
                             const ParameterSet& parameters) {
        Document copy = session.document();
        copy.apply_to_all_layers(process, parameters);
        return *copy.render();
    };
    {
        // Pixel layers and a pointwise adjustment layer: exact at the grid's pixels.
        auto session = environment.session(starbench::test::varied_image(150, 110, 3, 7));
        run(*session, [&](QObject* owner) { return session->add_pixel_layer(owner, false); });
        run(*session, [&](QObject* owner) {
            return session->set_layer_blend_mode(owner, session->document().active_layer(),
                                                 BlendMode::screen);
        });
        run(*session, [&](QObject* owner) {
            return session->add_adjustment_layer(owner, curves(), curve(0.35));
        });
        QuickRecorder recorder(*session);
        QObject owner;
        session->hold_exact_preview(true);
        session->set_exact_preview_delay(std::chrono::milliseconds(0));
        session->show_view_area(fitted);
        session->show_preview(&owner, curves(), curve(0.6), cpu,
                              starbench::SelectionCombination::replace, true);
        const auto quick = next_quick(recorder, 0);
        CHECK(quick->kind == ReducedPreview::exact);
        CHECK_FALSE(quick->approximate);
        const Image exact = exact_of(*session, curves(), curve(0.6));
        CHECK(same_samples(
            *quick->result,
            quick_expected(
                *session,
                [](Document& document) { document.apply_to_all_layers(curves(), curve(0.6)); },
                *quick)));
        session->hold_exact_preview(false);
        wait_for_exact(*session);
        CHECK(identical(*session->shown().image, exact));
        session->end_preview(&owner);

        // A process that scales acts on the blocks of each layer.
        session->hold_exact_preview(true);
        ParameterSet radius = blur().default_parameters();
        radius.set("radius", 4.0);
        const std::size_t before = recorder.results.size();
        session->show_preview(&owner, blur(), radius, cpu, starbench::SelectionCombination::replace,
                              true);
        CHECK(next_quick(recorder, before)->kind == ReducedPreview::scaled);
        session->hold_exact_preview(false);
        wait_for_exact(*session);
        CHECK(identical(*session->shown().image, exact_of(*session, blur(), radius)));
        session->end_preview(&owner);
    }
    {
        // The stack: the stretches lie above pixel layers the process changes, so the quick
        // result is an approximation; a process that measures stays on the exact pass.
        Stack stack = owners_stack(environment, 120, 90);
        ImageSession& session = *stack.session;
        QuickRecorder recorder(session);
        QObject owner;
        session.hold_exact_preview(true);
        session.show_view_area(fitted);
        session.show_preview(&owner, curves(), curve(0.6), cpu,
                             starbench::SelectionCombination::replace, true);
        const auto quick = next_quick(recorder, 0);
        CHECK(quick->approximate);
        CHECK(quick->reduced());
        session.hold_exact_preview(false);
        wait_for_exact(session);
        CHECK(identical(*session.shown().image, exact_of(session, curves(), curve(0.6))));
        session.end_preview(&owner);

        session.hold_exact_preview(true);
        const std::size_t before = recorder.results.size();
        session.show_preview(&owner, statistical_stretch(), stretch_with("each"), cpu,
                             starbench::SelectionCombination::replace, true);
        wait_for_exact_alone(session);
        CHECK(recorder.results.size() == before);
        session.end_preview(&owner);
    }
}

TEST_CASE("quick preview of layers: the time of the quick and the exact pass on a large stack",
          "[.][quick_layers_timing]") {
    // For a report, not a check: a stack like the owner's of 4000 x 3000 pixels, a view of
    // 1000 x 750 output pixels showing the whole image; each layer twice, the second time with
    // the reduced copy kept from the first.
    using Clock = std::chrono::steady_clock;
    SessionEnvironment environment;
    auto start = Clock::now();
    Stack stack = owners_stack(environment, 4000, 3000);
    // Whole milliseconds, free of the locale's decimal mark.
    const auto milliseconds = [](Clock::time_point from, Clock::time_point to) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
    };
    WARN("opening render " + std::to_string(milliseconds(start, Clock::now())) + " ms");
    ImageSession& session = *stack.session;
    QObject owner;
    std::optional<Clock::time_point> quick_at;
    std::optional<Clock::time_point> exact_at;
    QObject::connect(&session, &ImageSession::quick_preview_changed, &owner, [&] {
        if (session.quick_preview() && !quick_at) {
            quick_at = Clock::now();
        }
    });
    QObject::connect(&session, &ImageSession::shown_changed, &owner, [&] {
        if (session.shown().preview_result && !session.shown().quick && !exact_at) {
            exact_at = Clock::now();
        }
    });
    session.hold_exact_preview(true);
    session.set_exact_preview_delay(std::chrono::milliseconds(0));
    session.show_view_area(ViewArea{0.0, 0.0, 0.25, 1000, 750});
    for (LayerId Stack::*const layer : {&Stack::image, &Stack::stretch, &Stack::luminance,
                                        &Stack::stretch_two, &Stack::stars, &Stack::star_stretch}) {
        std::string times;
        for (int round = 0; round < 2; ++round) {
            quick_at.reset();
            exact_at.reset();
            start = Clock::now();
            preview_on(session, owner, stack.*layer, round + 1);
            REQUIRE(
                wait_until([&] { return quick_at.has_value(); }, std::chrono::milliseconds(60000)));
            const auto quick = session.quick_preview();
            REQUIRE(quick);
            const auto released = Clock::now();
            session.hold_exact_preview(false);
            REQUIRE(wait_until([&] { return exact_at.has_value(); },
                               std::chrono::milliseconds(120000)));
            times += " quick " + std::to_string(milliseconds(start, *quick_at)) + " ms (1/" +
                     std::to_string(quick->grid.stride) +
                     (quick->approximate ? ", approximate" : "") + "), exact " +
                     std::to_string(milliseconds(released, *exact_at)) + " ms;";
            wait_for_exact(session);
            session.hold_exact_preview(true);
        }
        session.end_preview(&owner);
        WARN(session.document().layer(stack.*layer).name() + ":" + times);
    }
}
