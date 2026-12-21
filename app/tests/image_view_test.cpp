// SPDX-License-Identifier: GPL-3.0-or-later

// The image window: zoom and pan, the status line, the display stretch and the preview marker.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"

#include <starbench/display.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QImage>
#include <QTest>
#include <QWheelEvent>

#include <cmath>

using starbench::Image;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

/// A window for a session, shown offscreen at a fixed size; the window owns the session.
std::unique_ptr<ImageWindow> window_for(std::unique_ptr<ImageSession> session, QSize size) {
    auto window = std::make_unique<ImageWindow>(session.release());
    window->resize(size);
    window->show();
    REQUIRE(QTest::qWaitForWindowExposed(window.get()));
    return window;
}

} // namespace

TEST_CASE("image view: fit, 1:1, zoom around the pointer and pan", "[app][view]") {
    SessionEnvironment environment;
    auto window = window_for(environment.session(starbench::app::test::linear_image(800, 600, 3)),
                             QSize(420, 340));
    ImageView& view = window->view();
    const double ratio = view.devicePixelRatioF();

    view.zoom_to_fit();
    CHECK(view.fits());
    const double fit = std::min(view.width() * ratio / 800.0, view.height() * ratio / 600.0);
    CHECK(view.scale() == fit);
    // At fit the whole image is visible: the corners of the view that lie on the image are
    // pixels of the image.
    CHECK(view.image_pixel_at(QPointF(view.width() / 2.0, view.height() / 2.0)).has_value());

    view.zoom_actual_pixels();
    CHECK(view.scale() == 1.0);
    CHECK_FALSE(view.fits());
    CHECK(window->info_text().startsWith(QStringLiteral("100 %")));

    // Zooming with the wheel keeps the image point under the pointer in place.
    const QPointF pointer(100.0, 80.0);
    const auto before = view.image_pixel_at(pointer);
    REQUIRE(before.has_value());
    QWheelEvent wheel(pointer, view.mapToGlobal(pointer), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&view, &wheel);
    CHECK(view.scale() == 2.0);
    const auto after = view.image_pixel_at(pointer);
    REQUIRE(after.has_value());
    CHECK(std::abs(after->x() - before->x()) <= 1);
    CHECK(std::abs(after->y() - before->y()) <= 1);

    // Zooming out goes back by the same step.
    view.zoom_out();
    CHECK(view.scale() == 1.0);

    // Dragging moves the image with the pointer.
    const auto start = view.image_pixel_at(QPointF(200.0, 150.0));
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, QPoint(200, 150));
    QTest::mouseMove(&view, QPoint(150, 120));
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, QPoint(150, 120));
    const auto moved = view.image_pixel_at(QPointF(150.0, 120.0));
    REQUIRE(start.has_value());
    REQUIRE(moved.has_value());
    CHECK(std::abs(moved->x() - start->x()) <= 1);
    CHECK(std::abs(moved->y() - start->y()) <= 1);
}

TEST_CASE("image view: the status line shows the values under the pointer", "[app][view]") {
    SessionEnvironment environment;
    Image image(20, 10, 3);
    image.at(5, 4, 0) = 0.25F;
    image.at(5, 4, 1) = 0.000123456789F;
    image.at(5, 4, 2) = std::numeric_limits<float>::quiet_NaN();
    auto window = window_for(environment.session(image), QSize(400, 300));
    ImageView& view = window->view();
    view.zoom_actual_pixels();
    // Find a point of the widget over pixel (5, 4).
    QPoint point;
    bool found = false;
    for (int y = 0; y < view.height() && !found; ++y) {
        for (int x = 0; x < view.width() && !found; ++x) {
            if (view.image_pixel_at(QPointF(x + 0.5, y + 0.5)) == QPoint(5, 4)) {
                point = QPoint(x, y);
                found = true;
            }
        }
    }
    REQUIRE(found);
    QTest::mouseMove(&view, point);
    INFO("pointer text: " << window->pointer_text().toStdString());
    CHECK(wait_until([&] { return window->pointer_text().startsWith(QStringLiteral("x 5  y 4")); },
                     std::chrono::seconds(5)));
    CHECK(window->pointer_text() == QStringLiteral("x 5  y 4  R 0.25  G 0.000123457  B NaN"));
    CHECK(window->info_text().contains(QStringLiteral("20 × 10")));
    CHECK(window->info_text().contains(QStringLiteral("RGB")));
}

TEST_CASE("image view: display stretch and the preview marker are drawn", "[app][view]") {
    SessionEnvironment environment;
    const Image image = starbench::app::test::linear_image(200, 150, 1);
    auto window = window_for(environment.session(image), QSize(300, 260));
    ImageView& view = window->view();
    ImageSession& session = window->session();
    view.zoom_to_fit();

    const auto centre_grey = [&] {
        const QImage grabbed = view.grab().toImage();
        return qGray(grabbed.pixel(grabbed.width() / 2, grabbed.height() / 2));
    };
    // The linear image is almost black without the stretch and grey with it: the background is
    // brought to 0.25, which shows as about 64.
    view.set_display_stretch(false);
    CHECK(centre_grey() < 5);
    view.set_display_stretch(true);
    CHECK(std::abs(centre_grey() - 64) < 20);
    CHECK(window->info_text().contains(QStringLiteral("display stretch auto")));

    // A preview: a dashed border in the accent colour and the words.
    QObject owner;
    const auto& process = starbench::app::test::process("midtone_stretch");
    starbench::ParameterSet parameters = process.default_parameters();
    parameters.set("midtone", 0.001);
    session.show_preview(&owner, process, parameters, starbench::app::ComputeDevices::cpu());
    REQUIRE(wait_until([&] { return session.shown().preview_result; }));
    const QImage grabbed = view.grab().toImage();
    const QColor accent = ImageView::preview_colour();
    int border = 0;
    int gaps = 0;
    for (int x = 0; x < grabbed.width(); ++x) {
        const QColor pixel = grabbed.pixelColor(x, grabbed.height() - 1);
        if (pixel.rgb() == accent.rgb()) {
            ++border;
        } else {
            ++gaps;
        }
    }
    // Dashed: the accent with gaps along the bottom edge.
    CHECK(border > grabbed.width() / 3);
    CHECK(gaps > grabbed.width() / 10);
    session.end_preview(&owner);
    const QImage plain = view.grab().toImage();
    CHECK(plain.pixelColor(plain.width() / 2, plain.height() - 1).rgb() != accent.rgb());
}

TEST_CASE("image view: the whole-ratio fit is the largest of 1:1, 1:2, 1:3 ... that fits",
          "[app][view]") {
    SessionEnvironment environment;
    auto window = window_for(environment.session(starbench::app::test::linear_image(600, 400, 1)),
                             QSize(420, 340));
    ImageView& view = window->view();
    using Fit = ImageView::Fit;
    // Room for all of it: 1:1, never more.
    CHECK(view.fitting_scale(QSizeF(600.0, 400.0), Fit::whole_ratio) == 1.0);
    CHECK(view.fitting_scale(QSizeF(2000.0, 2000.0), Fit::whole_ratio) == 1.0);
    CHECK(view.fitting_scale(QSizeF(2000.0, 2000.0), Fit::whole) > 3.0);
    // One device pixel too few in either direction: 1:2.
    CHECK(view.fitting_scale(QSizeF(599.0, 400.0), Fit::whole_ratio) == 0.5);
    CHECK(view.fitting_scale(QSizeF(600.0, 399.0), Fit::whole_ratio) == 0.5);
    CHECK(view.fitting_scale(QSizeF(300.0, 200.0), Fit::whole_ratio) == 0.5);
    // The direction with the least room decides.
    CHECK(view.fitting_scale(QSizeF(299.0, 1000.0), Fit::whole_ratio) == 1.0 / 3.0);
    CHECK(view.fitting_scale(QSizeF(1000.0, 99.0), Fit::whole_ratio) == 1.0 / 5.0);
    CHECK(view.fitting_scale(QSizeF(1000.0, 100.0), Fit::whole_ratio) == 1.0 / 4.0);
    // The whole fit is the smaller of the two ratios.
    CHECK(view.fitting_scale(QSizeF(300.0, 1000.0), Fit::whole) == 0.5);
    // Sizes of the view that show all of the image at a zoom, in widget pixels.
    const double ratio = view.devicePixelRatioF();
    CHECK(view.size_for(ratio) == QSize(600, 400));
    CHECK(view.size_for(ratio / 3.0) == QSize(200, 134));

    // The view follows the rule: here 1:2 fits (300 x 200 into the view), 1:1 does not.
    view.zoom_to_whole_ratio_fit();
    CHECK(view.fit() == Fit::whole_ratio);
    CHECK_FALSE(view.fits());
    const double device_width = view.width() * ratio;
    const double device_height = view.height() * ratio;
    const double expected =
        1.0 / std::max(std::ceil(600.0 / device_width), std::ceil(400.0 / device_height));
    CHECK(view.scale() == expected);
    // It goes on following the rule when the window changes; zooming ends it.
    window->resize(QSize(900, 700));
    QApplication::processEvents();
    CHECK(view.fit() == Fit::whole_ratio);
    CHECK(view.scale() ==
          1.0 / std::max(1.0, std::max(std::ceil(600.0 / (view.width() * ratio)),
                                       std::ceil(400.0 / (view.height() * ratio)))));
    view.zoom_in();
    CHECK(view.fit() == Fit::none);
}

TEST_CASE("image view: the wheel zooms by whole ratios and comes back to the fit", "[app][view]") {
    using starbench::app::next_whole_ratio;
    using Fit = ImageView::Fit;
    // The ratios next to a zoom, from a ratio and from between two.
    CHECK(next_whole_ratio(1.0, 1) == 2.0);
    CHECK(next_whole_ratio(2.0, 1) == 3.0);
    CHECK(next_whole_ratio(1.25, 1) == 2.0);
    CHECK(next_whole_ratio(3.0, -1) == 2.0);
    CHECK(next_whole_ratio(2.5, -1) == 2.0);
    CHECK(next_whole_ratio(1.25, -1) == 1.0);
    CHECK(next_whole_ratio(1.0, -1) == 1.0 / 2.0);
    CHECK(next_whole_ratio(1.0 / 2.0, -1) == 1.0 / 3.0);
    CHECK(next_whole_ratio(0.8, -1) == 1.0 / 2.0);
    CHECK(next_whole_ratio(0.8, 1) == 1.0);
    CHECK(next_whole_ratio(1.0 / 2.0, 1) == 1.0);
    CHECK(next_whole_ratio(1.0 / 9.0, 1) == 1.0 / 8.0);
    CHECK(next_whole_ratio(1.0 / 9.0, -1) == 1.0 / 10.0);
    CHECK(next_whole_ratio(0.114, 1) == 1.0 / 8.0);
    CHECK(next_whole_ratio(0.114, -1) == 1.0 / 9.0);
    // A ratio that is off by rounding counts as that ratio.
    CHECK(next_whole_ratio(1.0 / (1.0 / (1.0 / 7.0)), 1) == 1.0 / 6.0);
    CHECK(next_whole_ratio(3.0 * (1.0 + 1e-13), 1) == 4.0);
    CHECK(next_whole_ratio(3.0 * (1.0 - 1e-13), -1) == 2.0);

    SessionEnvironment environment;
    auto window = window_for(
        environment.session(starbench::app::test::linear_image(2400, 1800, 1, 9)), QSize(520, 420));
    ImageView& view = window->view();
    const QPointF pointer(120.0, 90.0);
    const auto turn = [&](int eighths) {
        QWheelEvent wheel(pointer, view.mapToGlobal(pointer), QPoint(), QPoint(0, eighths),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &wheel);
    };
    view.zoom_to_whole_ratio_fit();
    const double fit = view.scale();
    const QPointF fitted_origin = view.look().origin;
    REQUIRE(view.fit() == Fit::whole_ratio);
    REQUIRE(fit < 1.0 / 2.0);
    const double pixels = 1.0 / fit;
    CHECK(pixels == std::round(pixels));

    // In, notch by notch: every stop is a whole ratio, up to 1:1 and beyond.
    double before = fit;
    for (int notch = 0; notch < static_cast<int>(pixels) + 1; ++notch) {
        turn(120);
        CHECK(view.scale() == next_whole_ratio(before, 1));
        CHECK(view.fit() == Fit::none);
        before = view.scale();
    }
    CHECK(view.scale() == 3.0);
    // Out by as many notches: the fit again, and the image is fitted as by the command.
    for (int notch = 0; notch < static_cast<int>(pixels) + 1; ++notch) {
        turn(-120);
    }
    CHECK(view.scale() == fit);
    CHECK(view.fit() == Fit::whole_ratio);
    // The image lies where the command put it, though the pointer was not at the centre.
    CHECK(view.look().origin == fitted_origin);

    // Further out and back in comes to the fit as well.
    turn(-120);
    CHECK(view.scale() == 1.0 / (pixels + 1.0));
    CHECK(view.fit() == Fit::none);
    turn(120);
    CHECK(view.scale() == fit);
    CHECK(view.fit() == Fit::whole_ratio);

    // From a zoom between two ratios the first notch goes to the next ratio.
    view.set_scale_at_centre(0.8);
    turn(120);
    CHECK(view.scale() == 1.0);
    view.set_scale_at_centre(0.8);
    turn(-120);
    CHECK(view.scale() == 1.0 / 2.0);

    // Several notches at once, and a device that reports finer turns: these add up to notches.
    view.zoom_actual_pixels();
    turn(360);
    CHECK(view.scale() == 4.0);
    turn(-50);
    turn(-50);
    CHECK(view.scale() == 4.0);
    turn(-50);
    CHECK(view.scale() == 3.0);
    // A turn the other way starts anew.
    turn(-60);
    turn(110);
    CHECK(view.scale() == 3.0);
    turn(10);
    CHECK(view.scale() == 4.0);

    // The ends: 50:1 and 1:50.
    for (int notch = 0; notch < 60; ++notch) {
        turn(120);
    }
    CHECK(view.scale() == 50.0);
    turn(120);
    CHECK(view.scale() == 50.0);
    for (int notch = 0; notch < 120; ++notch) {
        turn(-120);
    }
    CHECK(view.scale() == 1.0 / 50.0);
    turn(-120);
    CHECK(view.scale() == 1.0 / 50.0);
}
