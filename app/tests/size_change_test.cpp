// SPDX-License-Identifier: GPL-3.0-or-later

// Steps and previews that change the size of the image (crop): where the view stands afterwards,
// the size in the status line, the pixel readout, the message of the step, parameters that do not
// fit the target's size in the process window, and previews that fail or cannot run.

#include "app_test_support.h"
#include "compute_devices.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/process.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTest>

#include <cmath>
#include <memory>
#include <vector>

using starbench::Image;
using starbench::ParameterSet;
using starbench::app::ComputeDevices;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::ProcessWindow;
using starbench::app::StepResult;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

std::unique_ptr<ImageWindow> window_for(std::unique_ptr<ImageSession> session, QSize size) {
    auto window = std::make_unique<ImageWindow>(session.release());
    window->resize(size);
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    return window;
}

const starbench::Process& crop() { return starbench::app::test::process("crop"); }

ParameterSet rectangle(int left, int top, int width, int height) {
    ParameterSet parameters = crop().default_parameters();
    parameters.set("left", static_cast<std::int64_t>(left));
    parameters.set("top", static_cast<std::int64_t>(top));
    parameters.set("width", static_cast<std::int64_t>(width));
    parameters.set("height", static_cast<std::int64_t>(height));
    return parameters;
}

starbench::app::ComputeChoice cpu() { return ComputeDevices::cpu(); }

QSize shown_size(const ImageSession& session) {
    const Image& image = *session.shown().image;
    return {static_cast<int>(image.width()), static_cast<int>(image.height())};
}

/// Runs a step of the session (apply, undo, redo) and waits for its end.
StepResult run(ImageSession& session, const std::function<bool(QObject*)>& start) {
    QObject owner;
    std::optional<StepResult> result;
    const QMetaObject::Connection connection = QObject::connect(
        &session, &ImageSession::step_finished, &owner,
        [&](QObject* /*owner*/, const StepResult& finished) { result = finished; });
    REQUIRE(start(&owner));
    REQUIRE(wait_until([&] { return result.has_value(); }));
    QObject::disconnect(connection);
    return *result;
}

StepResult apply_crop(ImageSession& session, const ParameterSet& parameters) {
    return run(session,
               [&](QObject* owner) { return session.apply(owner, crop(), parameters, cpu()); });
}

/// The view's zoom and position, to compare placements.
struct Placement {
    double scale;
    QPointF origin;
    bool fits;
};

Placement placement(const ImageView& view) { return {view.scale(), view.origin(), view.fits()}; }

void check_same(const Placement& actual, const Placement& expected) {
    CHECK(actual.scale == expected.scale);
    CHECK(std::abs(actual.origin.x() - expected.origin.x()) < 1e-9);
    CHECK(std::abs(actual.origin.y() - expected.origin.y()) < 1e-9);
    CHECK(actual.fits == expected.fits);
}

} // namespace

TEST_CASE("size change: each size gets back the view it had, an unknown size is fitted",
          "[app][view][size]") {
    SessionEnvironment environment;
    auto window = window_for(
        environment.session(starbench::app::test::linear_image(800, 600, 3, 4)), QSize(420, 340));
    ImageView& view = window->view();
    ImageSession& session = window->session();

    // Fit off: 1:1 on a point of the image away from the centre.
    view.zoom_actual_pixels();
    view.center_on(QPointF(600.0, 450.0));
    const Placement full = placement(view);
    REQUIRE_FALSE(full.fits);

    // The crop is a size the view never showed: it is fitted.
    QSignalSpy view_changed(&view, &ImageView::view_changed);
    const StepResult applied = apply_crop(session, rectangle(100, 50, 300, 200));
    REQUIRE(applied.kind == StepResult::Kind::applied);
    CHECK(applied.message.contains(QStringLiteral("The image is now 300 × 200 pixels; it was "
                                                  "800 × 600.")));
    REQUIRE(shown_size(session) == QSize(300, 200));
    CHECK(view.fits());
    CHECK(view_changed.count() >= 1);
    CHECK(view.image_pixel_at(QPointF(view.width() / 2.0, view.height() / 2.0)).has_value());
    CHECK(window->info_text().contains(QStringLiteral("300 × 200")));

    // Zoomed in on the crop, with fit off.
    view.zoom_actual_pixels();
    view.zoom_in();
    view.zoom_in();
    view.center_on(QPointF(80.0, 60.0));
    const Placement cropped = placement(view);
    REQUIRE_FALSE(cropped.fits);

    // Undo: the full size as it was shown; redo: the crop as it was shown.
    run(session, [&](QObject* owner) { return session.undo(owner); });
    REQUIRE(shown_size(session) == QSize(800, 600));
    check_same(placement(view), full);
    CHECK(window->info_text().contains(QStringLiteral("800 × 600")));
    run(session, [&](QObject* owner) { return session.redo(owner); });
    REQUIRE(shown_size(session) == QSize(300, 200));
    check_same(placement(view), cropped);

    // A jump over several steps: the same rule.
    run(session, [&](QObject* owner) { return session.move_to(owner, 0); });
    check_same(placement(view), full);
    run(session, [&](QObject* owner) { return session.move_to(owner, 1); });
    check_same(placement(view), cropped);
}

TEST_CASE("size change: a restored zoom at the limit stays in any window", "[app][view][size]") {
    SessionEnvironment environment;
    auto window = window_for(
        environment.session(starbench::app::test::linear_image(800, 600, 1, 5)), QSize(420, 340));
    ImageView& view = window->view();
    ImageSession& session = window->session();
    // As small as the view lets it be: 1:50, whatever the window.
    for (int i = 0; i < 80; ++i) {
        view.zoom_out();
    }
    const double small = view.scale();
    CHECK(small == 1.0 / 50.0);
    apply_crop(session, rectangle(0, 0, 200, 100));
    window->resize(1200, 1000);
    REQUIRE(wait_until([&] { return view.width() > 1000; }));
    run(session, [&](QObject* owner) { return session.undo(owner); });
    REQUIRE(shown_size(session) == QSize(800, 600));
    CHECK(view.scale() == small);
    CHECK_FALSE(view.fits());
}

TEST_CASE("size change: a drag goes on from where the pointer is", "[app][view][size]") {
    SessionEnvironment environment;
    auto window = window_for(
        environment.session(starbench::app::test::linear_image(800, 600, 1, 6)), QSize(420, 340));
    ImageView& view = window->view();
    ImageSession& session = window->session();
    view.zoom_actual_pixels();
    const Placement full = placement(view);
    apply_crop(session, rectangle(0, 0, 700, 500));
    view.zoom_actual_pixels();
    run(session, [&](QObject* owner) { return session.undo(owner); });
    check_same(placement(view), full);

    // A drag that is going on while the size changes (redo): the view does not jump when the
    // pointer moves on, and the image point under the pointer follows it from there.
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, QPoint(200, 150));
    QTest::mouseMove(&view, QPoint(190, 140));
    run(session, [&](QObject* owner) { return session.redo(owner); });
    REQUIRE(shown_size(session) == QSize(700, 500));
    const QPointF after_change = view.origin();
    const auto grabbed = view.image_pixel_at(QPointF(190.5, 140.5));
    REQUIRE(grabbed.has_value());
    QTest::mouseMove(&view, QPoint(170, 120));
    const auto moved = view.image_pixel_at(QPointF(170.5, 120.5));
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, QPoint(170, 120));
    REQUIRE(moved.has_value());
    CHECK(std::abs(moved->x() - grabbed->x()) <= 1);
    CHECK(std::abs(moved->y() - grabbed->y()) <= 1);
    // It moved by the 20 pixels of the pointer, not by the drag before the change.
    const double ratio = view.devicePixelRatioF();
    CHECK(std::abs((view.origin().x() - after_change.x()) - 20.0 * ratio / view.scale()) < 1.0);
}

TEST_CASE("size change: the readout reads the pixel under a pointer that stands still",
          "[app][view][size]") {
    SessionEnvironment environment;
    Image image(40, 30, 1);
    for (std::size_t y = 0; y < 30; ++y) {
        for (std::size_t x = 0; x < 40; ++x) {
            image.at(x, y, 0) = static_cast<float>(y * 40 + x) / 2000.0F;
        }
    }
    auto window = window_for(environment.session(image), QSize(400, 300));
    ImageView& view = window->view();
    ImageSession& session = window->session();
    view.zoom_to_fit();
    const QPoint point(view.width() / 2, view.height() / 2);
    QTest::mouseMove(&view, point);
    REQUIRE(wait_until([&] { return window->pointer_text().startsWith(QStringLiteral("x ")); }));
    const QString before = window->pointer_text();

    apply_crop(session, rectangle(10, 5, 12, 9));
    const auto pixel = view.image_pixel_at(QPointF(point) + QPointF(0.5, 0.5));
    REQUIRE(pixel.has_value());
    const QString expected = QStringLiteral("x %1  y %2  ").arg(pixel->x()).arg(pixel->y());
    INFO("before " << before.toStdString() << ", after " << window->pointer_text().toStdString());
    CHECK(window->pointer_text().startsWith(expected));
    const auto value = static_cast<double>(session.image()->at(
        static_cast<std::size_t>(pixel->x()), static_cast<std::size_t>(pixel->y()), 0));
    CHECK(window->pointer_text().endsWith(QString::number(value, 'g', 6)));
}

TEST_CASE("size change: a preview of a crop is calm and says its size", "[app][view][size]") {
    SessionEnvironment environment;
    auto window = window_for(
        environment.session(starbench::app::test::linear_image(800, 600, 3, 8)), QSize(420, 340));
    ImageView& view = window->view();
    ImageSession& session = window->session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(500.0, 300.0));
    const Placement full = placement(view);

    QObject owner;
    std::vector<QSize> sizes;
    QObject::connect(&session, &ImageSession::shown_changed, &owner,
                     [&] { sizes.push_back(shown_size(session)); });
    session.show_preview(&owner, crop(), rectangle(100, 100, 400, 300), cpu());
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    REQUIRE(shown_size(session) == QSize(400, 300));
    CHECK(view.fits());
    CHECK(window->info_text().contains(QStringLiteral("preview 400 × 300 of 800 × 600")));
    view.zoom_actual_pixels();
    const Placement preview = placement(view);

    // New parameters of the same size: the last result stays shown while the next is computed,
    // so the view never shows the full size in between.
    sizes.clear();
    session.show_preview(&owner, crop(), rectangle(120, 100, 400, 300), cpu());
    CHECK(session.shown().preview_result);
    CHECK(shown_size(session) == QSize(400, 300));
    REQUIRE(wait_until([&] { return !session.preview_busy(); }));
    for (const QSize& size : sizes) {
        CHECK(size == QSize(400, 300));
    }
    check_same(placement(view), preview);

    // The preview ends: the full size as it was.
    session.end_preview(&owner);
    REQUIRE(shown_size(session) == QSize(800, 600));
    check_same(placement(view), full);
    CHECK(window->info_text().contains(QStringLiteral("800 × 600")));
    CHECK_FALSE(window->info_text().contains(QStringLiteral("preview")));
}

TEST_CASE("size change: the mark of a crop's preview does not name the selection",
          "[app][view][size]") {
    SessionEnvironment environment;
    auto window = window_for(
        environment.session(starbench::app::test::linear_image(320, 240, 3, 8)), QSize(700, 500));
    ImageView& view = window->view();
    ImageSession& session = window->session();
    view.set_selection_overlay(starbench::app::SelectionOverlay::hidden);
    run(session, [&](QObject* owner) {
        return session.select_shape(owner, starbench::SelectionShape::rectangle(0, 0, 160, 240),
                                    0.0, starbench::SelectionCombination::replace);
    });
    // The mark alone, without the frame of the view and the line that names the last step.
    const auto top_of_preview = [&] {
        QObject owner;
        session.show_preview(&owner, crop(), rectangle(0, 0, 300, 200), cpu());
        REQUIRE(wait_until([&] {
            return session.shown().preview_result && !session.shown().quick &&
                   !session.preview_busy();
        }));
        const QImage top = view.grab(QRect(8, 8, 300, 22)).toImage();
        session.end_preview(&owner);
        return top;
    };
    const QImage selected = top_of_preview();
    run(session, [&](QObject* owner) { return session.set_selection_enabled(owner, false); });
    CHECK(top_of_preview() == selected);
}

TEST_CASE("size change: a preview that fails says so and why, until it is asked for again",
          "[app][session][size]") {
    SessionEnvironment environment;
    auto window = window_for(environment.session(starbench::app::test::linear_image(64, 48, 1, 9)),
                             QSize(400, 300));
    ImageSession& session = window->session();
    ImageView& view = window->view();
    const auto image = session.image();
    QObject owner;
    QSignalSpy failed(&session, &ImageSession::preview_failed);

    // A rectangle beyond the image: the process refuses it when it runs.
    session.show_preview(&owner, crop(), rectangle(100, 0, 0, 0), cpu());
    REQUIRE(wait_until([&] { return session.shown().preview_failed; }));
    CHECK(failed.count() == 1);
    CHECK(session.shown().preview);
    CHECK_FALSE(session.shown().preview_result);
    CHECK(session.shown().image == image);
    CHECK(session.shown().preview_problem ==
          QStringLiteral("Crop: the image is 64 x 48 pixels, so Left (100) must be below its "
                         "width, 64."));
    CHECK(view.toolTip().startsWith(QStringLiteral("The preview failed: Crop: the image is")));
    CHECK_FALSE(session.busy());

    // New parameters: the failure is gone at once.
    session.show_preview(&owner, crop(), rectangle(10, 0, 0, 0), cpu());
    CHECK_FALSE(session.shown().preview_failed);
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    CHECK(shown_size(session) == QSize(54, 48));
    CHECK(view.toolTip().isEmpty());

    // A preview that cannot run (the window found a problem): the same state, with that reason,
    // and nothing is computed. Saying it again changes nothing.
    QSignalSpy shown(&session, &ImageSession::shown_changed);
    session.refuse_preview(&owner, QStringLiteral("The rectangle does not fit."));
    CHECK(session.shown().preview_failed);
    CHECK(session.shown().preview_problem == QStringLiteral("The rectangle does not fit."));
    CHECK_FALSE(session.shown().preview_result);
    CHECK(session.shown().image == image);
    CHECK_FALSE(session.preview_busy());
    CHECK(session.preview_owner() == &owner);
    const auto changes = shown.count();
    session.refuse_preview(&owner, QStringLiteral("The rectangle does not fit."));
    CHECK(shown.count() == changes);

    // The preview ends: no failure any more.
    session.end_preview(&owner);
    CHECK_FALSE(session.shown().preview);
    CHECK_FALSE(session.shown().preview_failed);
    CHECK(session.shown().preview_problem.isEmpty());
}

TEST_CASE("size change: the process window checks parameters against the target's size",
          "[app][process_window][size]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 3, 10));
    ComputeDevices devices;
    ProcessWindow window(crop(), devices);
    window.resize(420, 600);
    window.show();
    window.set_active_session(session.get());
    auto* left = window.findChild<QSpinBox*>(QStringLiteral("left"));
    auto* width = window.findChild<QSpinBox*>(QStringLiteral("width"));
    REQUIRE(left != nullptr);
    REQUIRE(width != nullptr);
    CHECK(window.apply_button()->isEnabled());

    left->setValue(100);
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isVisible());
    CHECK(window.problem_label()->text() ==
          QStringLiteral("Cannot apply: Crop: the image is 64 x 48 pixels, so Left (100) must be "
                         "below its width, 64."));

    // With the preview on, the view says it cannot be computed, and the problem line says why.
    window.set_preview(true);
    CHECK(window.problem_label()->text().startsWith(
        QStringLiteral("Cannot apply or preview: Crop: the image is 64 x 48 pixels")));
    CHECK(session->shown().preview_failed);
    CHECK(session->shown().preview_problem.startsWith(QStringLiteral("Crop: the image is")));
    CHECK_FALSE(window.message_label()->text().contains(QStringLiteral("preview failed")));

    // Fitting parameters: the preview is computed.
    left->setValue(10);
    width->setValue(40);
    CHECK(window.problem_label()->isHidden());
    CHECK(window.apply_button()->isEnabled());
    REQUIRE(wait_until([&] { return session->shown().preview_result; }));
    CHECK(shown_size(*session) == QSize(40, 48));

    // Apply: the image is cropped, and the message says the new size. The same rectangle does
    // not fit the cropped image, so Apply cannot crop it again.
    window.apply();
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().width() == 40);
    CHECK(window.message_label()->text().contains(
        QStringLiteral("The image is now 40 × 48 pixels; it was 64 × 48.")));
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->text().contains(QStringLiteral("the image is 40 x 48 pixels")));
    // The step ended the preview; switched on again, it cannot run.
    CHECK_FALSE(window.preview_on());
    window.set_preview(true);
    CHECK(session->shown().preview_failed);
    CHECK_FALSE(session->shown().preview_result);

    // Undo: the rectangle fits again, and the preview is computed again.
    QObject owner;
    REQUIRE(session->undo(&owner));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(window.shows_done());
    CHECK(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isHidden());
    REQUIRE(wait_until([&] { return session->shown().preview_result; }));
    CHECK_FALSE(session->shown().preview_failed);

    // The preview switched off: nothing failed any more.
    left->setValue(100);
    CHECK(session->shown().preview_failed);
    window.set_preview(false);
    CHECK_FALSE(session->shown().preview);
    CHECK_FALSE(session->shown().preview_failed);
}

TEST_CASE("size change: a preview that fails is explained in the process window",
          "[app][process_window][size]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(60, 40, 1, 11));
    ComputeDevices devices;
    // A device that does not exist fails like a broken one.
    devices.choose(std::size_t{99});
    ProcessWindow window(starbench::app::test::process("midtone_stretch"), devices);
    window.show();
    window.set_active_session(session.get());
    window.set_preview(true);
    REQUIRE(wait_until([&] { return session->shown().preview_failed; }));
    CHECK(window.message_label()->text().startsWith(QStringLiteral("The preview failed: ")));
    CHECK_FALSE(session->shown().preview_problem.isEmpty());

    // New parameters: the old failure is not shown any more (the new preview fails again on the
    // same device, and says so again).
    QSignalSpy failed(session.get(), &ImageSession::preview_failed);
    window.findChild<QDoubleSpinBox*>(QStringLiteral("midtone"))->setValue(0.2);
    CHECK_FALSE(window.message_label()->text().startsWith(QStringLiteral("The preview failed")));
    REQUIRE(wait_until([&] { return failed.count() == 1; }));
    CHECK(window.message_label()->text().startsWith(QStringLiteral("The preview failed: ")));

    // Preview off: the message goes.
    window.set_preview(false);
    CHECK_FALSE(window.message_label()->text().startsWith(QStringLiteral("The preview failed")));
    CHECK_FALSE(session->shown().preview_failed);
}

TEST_CASE("size change: statistics of a state are measured once", "[app][session][size]") {
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(300, 200, 3, 12));
    const auto opened = session->statistics();
    apply_crop(*session, rectangle(20, 10, 200, 150));
    const auto cropped = session->statistics();
    REQUIRE(cropped != nullptr);
    // Undo and redo give exactly the same image, so its statistics are those measured before.
    run(*session, [&](QObject* owner) { return session->undo(owner); });
    CHECK(session->statistics() == opened);
    run(*session, [&](QObject* owner) { return session->redo(owner); });
    CHECK(session->statistics() == cropped);
    run(*session, [&](QObject* owner) { return session->move_to(owner, 0); });
    CHECK(session->statistics() == opened);
}
