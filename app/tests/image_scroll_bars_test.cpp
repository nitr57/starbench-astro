// SPDX-License-Identifier: GPL-3.0-or-later

// The scroll bars of an image window (image_view_layout.h): when they show, what they say, how
// they move the view and follow it, that they never change the zoom and never swing, and that
// the view's coordinates stay.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_view_layout.h"
#include "image_window.h"
#include "image_window_strip.h"
#include "main_window.h"
#include "test_support.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QWheelEvent>

#include <cmath>
#include <memory>

using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageViewLayout;
using starbench::app::ImageWindow;
using starbench::app::scroll_bars_needed;
using starbench::app::ScrollBarsNeeded;
using starbench::app::test::SessionEnvironment;

namespace {

void settle() {
    for (int i = 0; i < 3; ++i) {
        QApplication::processEvents();
    }
}

/// A window of its own for an image of the size, whose view and bars have the room.
struct Fixture {
    Fixture(QSize image, QSize room) {
        window =
            std::make_unique<ImageWindow>(environment
                                              .session(starbench::app::test::linear_image(
                                                  static_cast<std::size_t>(image.width()),
                                                  static_cast<std::size_t>(image.height()), 1, 3))
                                              .release());
        window->show();
        REQUIRE(QTest::qWaitForWindowExposed(window.get()));
        set_room(room);
    }

    void set_room(QSize room) {
        window->resize(room + QSize(window->strip().width(), 0));
        settle();
        REQUIRE(layout().room() == room);
    }

    [[nodiscard]] ImageView& view() const { return window->view(); }
    [[nodiscard]] ImageViewLayout& layout() const { return window->view_layout(); }
    [[nodiscard]] QScrollBar& horizontal() const { return layout().horizontal_bar(); }
    [[nodiscard]] QScrollBar& vertical() const { return layout().vertical_bar(); }
    [[nodiscard]] int thickness() const { return layout().bar_thickness(); }

    /// The bars shown are those the view needs, and the view has the rest of the room.
    void check_laid_out() const {
        const QSize room = layout().room();
        const ScrollBarsNeeded needed =
            scroll_bars_needed(view().size_for(view().scale()), room, thickness());
        CAPTURE(room, view().size(), view().scale());
        CHECK(horizontal().isVisible() == needed.horizontal);
        CHECK(vertical().isVisible() == needed.vertical);
        CHECK(layout().corner().isVisible() == (needed.horizontal && needed.vertical));
        CHECK(view().width() == room.width() - (needed.vertical ? thickness() : 0));
        CHECK(view().height() == room.height() - (needed.horizontal ? thickness() : 0));
        CHECK(view().room() == room);
    }

    /// The bars say where the view is: range, page step and value in widget pixels at the zoom.
    void check_bars() const {
        const double ratio = view().devicePixelRatioF();
        const double scale = view().scale();
        const auto check = [&](const QScrollBar& bar, int extent, int page, double origin) {
            const double reach = std::max(0.0, extent * scale / ratio - page);
            CAPTURE(extent, page, origin, scale, reach, bar.value(), bar.maximum());
            CHECK(bar.minimum() == 0);
            CHECK(bar.maximum() == static_cast<int>(std::ceil(reach - 1e-6)));
            CHECK(bar.pageStep() == page);
            const double at = origin * scale / ratio;
            if (reach == 0.0) {
                // The image fits that way and is centred: nothing to move.
                CHECK(bar.value() == 0);
            } else if (at < reach - 1e-6) {
                CHECK(bar.value() == static_cast<int>(std::lround(at)));
            } else {
                CHECK(bar.value() == bar.maximum());
            }
        };
        check(horizontal(), view().image_size().width(), view().width(), view().origin().x());
        check(vertical(), view().image_size().height(), view().height(), view().origin().y());
    }

    SessionEnvironment environment;
    std::unique_ptr<ImageWindow> window;
};

} // namespace

TEST_CASE("image scroll bars: which bars a view needs", "[app][view][scroll_bars]") {
    const QSize room(300, 200);
    const int t = 10;
    const auto needs = [&](QSize shown) { return scroll_bars_needed(shown, room, t); };
    // The image fits: none, also when it fills the room exactly.
    CHECK_FALSE(needs(QSize(300, 200)).horizontal);
    CHECK_FALSE(needs(QSize(300, 200)).vertical);
    CHECK_FALSE(needs(QSize(10, 10)).horizontal);
    // Wider by a pixel, and low enough for the bar: the horizontal one alone.
    CHECK(needs(QSize(301, 190)).horizontal);
    CHECK_FALSE(needs(QSize(301, 190)).vertical);
    // ... but where the bar takes the last pixel of the height the vertical one too.
    CHECK(needs(QSize(301, 191)).vertical);
    CHECK(needs(QSize(301, 200)).vertical);
    // The same the other way.
    CHECK(needs(QSize(290, 201)).vertical);
    CHECK_FALSE(needs(QSize(290, 201)).horizontal);
    CHECK(needs(QSize(291, 201)).horizontal);
    // Larger both ways: both.
    CHECK(needs(QSize(900, 900)).horizontal);
    CHECK(needs(QSize(900, 900)).vertical);
}

TEST_CASE("image scroll bars: hidden while fitted, shown on zooming in",
          "[app][view][scroll_bars]") {
    Fixture fixture(QSize(800, 600), QSize(400, 340));
    ImageView& view = fixture.view();
    CHECK(fixture.horizontal().focusPolicy() == Qt::NoFocus);
    CHECK(fixture.vertical().focusPolicy() == Qt::NoFocus);

    view.zoom_to_fit();
    settle();
    CHECK_FALSE(fixture.horizontal().isVisible());
    CHECK_FALSE(fixture.vertical().isVisible());
    CHECK(view.size() == QSize(400, 340));
    fixture.check_laid_out();
    const double fitted = view.scale();

    // Zooming in to one image pixel per pixel of the screen (device pixels per pixel of the
    // screen, whatever the device pixel ratio) shows both; the zoom is the one asked for, not
    // changed by the bars.
    const double ratio = view.devicePixelRatioF();
    view.set_scale_at_centre(ratio);
    settle();
    CHECK(view.scale() == ratio);
    CHECK(fixture.horizontal().isVisible());
    CHECK(fixture.vertical().isVisible());
    CHECK(fixture.layout().corner().isVisible());
    fixture.check_laid_out();
    fixture.check_bars();

    // Zoom to Fit hides them again and fits the room, not the view the bars left.
    view.zoom_to_fit();
    settle();
    CHECK(view.scale() == fitted);
    CHECK_FALSE(fixture.horizontal().isVisible());
    CHECK_FALSE(fixture.vertical().isVisible());
    CHECK(view.size() == QSize(400, 340));

    // So does Zoom to Whole-Ratio Fit (1:2 for this room).
    view.zoom_actual_pixels();
    settle();
    view.zoom_to_whole_ratio_fit();
    settle();
    CHECK(view.scale() == view.fitting_scale(QSizeF(400, 340) * view.devicePixelRatioF(),
                                             ImageView::Fit::whole_ratio));
    CHECK_FALSE(fixture.horizontal().isVisible());
    CHECK_FALSE(fixture.vertical().isVisible());
}

TEST_CASE("image scroll bars: each direction on its own", "[app][view][scroll_bars]") {
    const QSize room(400, 300);
    SECTION("wider than the view") {
        Fixture fixture(QSize(700, 120), room);
        fixture.view().set_scale_at_centre(fixture.view().devicePixelRatioF());
        settle();
        CHECK(fixture.horizontal().isVisible());
        CHECK_FALSE(fixture.vertical().isVisible());
        CHECK_FALSE(fixture.layout().corner().isVisible());
        fixture.check_laid_out();
        fixture.check_bars();
    }
    SECTION("higher than the view") {
        Fixture fixture(QSize(150, 900), room);
        fixture.view().set_scale_at_centre(fixture.view().devicePixelRatioF());
        settle();
        CHECK_FALSE(fixture.horizontal().isVisible());
        CHECK(fixture.vertical().isVisible());
        CHECK_FALSE(fixture.layout().corner().isVisible());
        fixture.check_laid_out();
        fixture.check_bars();
    }
}

TEST_CASE("image scroll bars: a bar moves the view, and the view moves the bars",
          "[app][view][scroll_bars]") {
    Fixture fixture(QSize(800, 600), QSize(400, 340));
    ImageView& view = fixture.view();
    const double ratio = view.devicePixelRatioF();
    // Zooms against pixels of the screen, so that the image is as large on it at any device
    // pixel ratio.
    for (const double zoom : {0.75, 1.0, 2.0, 3.7}) {
        CAPTURE(zoom, ratio);
        view.set_scale_at_centre(zoom * ratio);
        settle();
        REQUIRE(fixture.horizontal().isVisible());
        REQUIRE(fixture.vertical().isVisible());
        fixture.check_bars();
        const double scale = view.scale();

        // A value set as the user sets it: the view's corner is there, the other axis stays.
        QScrollBar& horizontal = fixture.horizontal();
        const double top = view.origin().y();
        const int at = horizontal.maximum() / 3;
        horizontal.setValue(at);
        CHECK(std::abs(view.origin().x() - at * ratio / scale) < 1e-9);
        CHECK(view.origin().y() == top);
        // A step of 37 pixels moves the image by 37 pixels of the screen.
        const double left = view.origin().x();
        horizontal.setValue(at + 37);
        CHECK(std::abs((view.origin().x() - left) * scale / ratio - 37.0) < 1e-9);
        CHECK(horizontal.value() == at + 37);
        CHECK(view.scale() == scale);

        // A page down in the trough moves the view by its height, or to the end.
        QScrollBar& vertical = fixture.vertical();
        vertical.setValue(0);
        CHECK(view.origin().y() == 0.0);
        vertical.triggerAction(QAbstractSlider::SliderPageStepAdd);
        const double reach = 600.0 * scale / ratio - view.height();
        CHECK(std::abs(view.origin().y() * scale / ratio - std::min<double>(view.height(), reach)) <
              1e-9);

        // The far end of the bar reaches the far edge of the image, also off the whole pixel.
        vertical.setValue(vertical.maximum());
        CHECK(std::abs(view.origin().y() - (600.0 - view.height() * ratio / scale)) < 1e-9);
        CHECK(vertical.value() == vertical.maximum());

        // Panning and centring move the bars.
        view.center_on(QPointF(321.3, 211.7));
        fixture.check_bars();
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, QPoint(200, 150));
        QTest::mouseMove(&view, QPoint(170, 130));
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, QPoint(170, 130));
        fixture.check_bars();
    }

    // A bar that is not touched never moves the view: an origin off the whole pixel stays as the
    // view keeps it, through laying out again and the bars being set.
    view.set_scale_at_centre(2.0);
    view.center_on(QPointF(300.123, 250.456));
    const QPointF origin = view.origin();
    fixture.layout().invalidate();
    fixture.window->layout()->activate();
    settle();
    CHECK(view.origin() == origin);

    // The wheel over a bar scrolls, it does not zoom.
    const int before = fixture.vertical().value();
    QWheelEvent wheel(QPointF(5, 20), fixture.vertical().mapToGlobal(QPointF(5, 20)), QPoint(),
                      QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&fixture.vertical(), &wheel);
    CHECK(fixture.vertical().value() > before);
    CHECK(view.scale() == 2.0);
    fixture.check_bars();
}

TEST_CASE("image scroll bars: appearing bars keep the zoom and the corner",
          "[app][view][scroll_bars]") {
    Fixture fixture(QSize(800, 600), QSize(400, 340));
    ImageView& view = fixture.view();
    const double ratio = view.devicePixelRatioF();
    view.zoom_to_fit();
    settle();
    REQUIRE_FALSE(fixture.horizontal().isVisible());
    const QPoint corner = view.mapTo(fixture.window.get(), QPoint(0, 0));

    // Zooming in about the centre to 1:1: the zoom is 1:1, and the bars take their room from the
    // right and bottom. The rule: the view keeps the image point at its top left corner when the
    // bars appear, as for any resize, so the image point at its centre moves by half a bar's
    // thickness on the screen and no more.
    const QPointF centre_point(view.width() / 2.0, view.height() / 2.0);
    view.zoom_in();
    const QPointF centre_before = view.image_point_at(centre_point);
    settle();
    REQUIRE(fixture.horizontal().isVisible());
    REQUIRE(fixture.vertical().isVisible());
    CHECK(view.scale() == ratio);
    const QPointF centre_after =
        view.image_point_at(QPointF(view.width() / 2.0, view.height() / 2.0));
    const double half_bar = fixture.thickness() / 2.0 * ratio / view.scale();
    CHECK(std::abs(centre_after.x() - centre_before.x() + half_bar) < 1e-9);
    CHECK(std::abs(centre_after.y() - centre_before.y() + half_bar) < 1e-9);
    // The view stays where it was in the window: points of the widget, and so the overlays of the
    // tools drawn in its coordinates, hit the same image points.
    CHECK(view.mapTo(fixture.window.get(), QPoint(0, 0)) == corner);
    const QPointF probe(37.0, 52.0);
    const QPointF image_point = view.image_point_at(probe);
    CHECK(view.widget_point_of(image_point) == probe);
    auto* overlay = new QWidget(&view);
    overlay->setGeometry(view.rect());
    CHECK(overlay->mapTo(fixture.window.get(), probe.toPoint()) ==
          view.mapTo(fixture.window.get(), probe.toPoint()));
    // Panning with the bar keeps the overlay's points on the image: the same image point lies
    // under a point of the view before and after the view moves back.
    const int value = fixture.horizontal().value();
    fixture.horizontal().setValue(value + 10);
    fixture.horizontal().setValue(value);
    CHECK(std::abs(view.image_point_at(probe).x() - image_point.x()) < 1e-9);
    delete overlay;
}

TEST_CASE("image scroll bars: a look applied to a fitted view keeps its origin at the far end",
          "[app][view][scroll_bars]") {
    // An image of 1000 x 1000 pixels in a room of 500 x 500, fitted: no bars. A look at 1:1 with
    // the view at the far right and bottom, where it is with both bars laid out, keeps that
    // origin, though the view had the whole room when the look came.
    Fixture fixture(QSize(1000, 1000), QSize(500, 500));
    ImageView& view = fixture.view();
    const double ratio = view.devicePixelRatioF();
    view.zoom_to_fit();
    settle();
    REQUIRE_FALSE(fixture.horizontal().isVisible());
    REQUIRE(view.width() == 500);
    // At the look's scale the view shows its extent in device pixels over the scale in image
    // pixels: the far origin leaves that much of the image.
    const double scale = ratio;
    const double far = 1000.0 - (500.0 - fixture.thickness()) * ratio / scale;
    ImageView::Look look = view.look();
    look.fit = ImageView::Fit::none;
    look.scale = scale;
    look.origin = QPointF(far, far);
    view.set_look(look);
    CHECK(view.origin() == QPointF(far, far));
    settle();
    CHECK(view.scale() == scale);
    CHECK(view.origin() == QPointF(far, far));
    fixture.check_laid_out();
    fixture.check_bars();
    CHECK(fixture.horizontal().value() == fixture.horizontal().maximum());
    CHECK(fixture.vertical().value() == fixture.vertical().maximum());
}

TEST_CASE("image scroll bars: no swinging at the boundary sizes", "[app][view][scroll_bars]") {
    // An image of 300 by 200 at 1:1, in rooms around its size and the bars' thickness.
    Fixture fixture(QSize(300, 200), QSize(400, 300));
    ImageView& view = fixture.view();
    view.set_scale_at_centre(view.devicePixelRatioF());
    settle();
    const QSize shown = view.size_for(view.scale());
    const int t = fixture.thickness();
    for (int width = shown.width() - t - 2; width <= shown.width() + 2; ++width) {
        for (const int height : {shown.height() - t - 1, shown.height() - t, shown.height() - t + 1,
                                 shown.height() - 1, shown.height(), shown.height() + 1}) {
            CAPTURE(width, height);
            fixture.set_room(QSize(width, height));
            fixture.check_laid_out();
            CHECK(view.scale() == view.devicePixelRatioF());
            // Settled: laying out again changes nothing and the view does not change again.
            QSignalSpy changes(&view, &ImageView::view_changed);
            fixture.layout().invalidate();
            fixture.window->layout()->activate();
            settle();
            CHECK(changes.count() == 0);
            fixture.check_laid_out();
        }
    }
}

TEST_CASE("image scroll bars: in the workspace, maximised and minimised",
          "[app][view][scroll_bars]") {
    QThreadPool pool;
    starbench::app::test::TestSettings settings(QStringLiteral("image-scroll-bars"));
    starbench::app::MainWindow main{pool, settings.settings};
    main.set_confirm_discard(false);
    main.resize(1366, 768);
    main.show();
    REQUIRE(QTest::qWaitForWindowExposed(&main));
    const auto directory = starbench::test::fresh_directory("app_image_scroll_bars");
    const auto path = directory / "large.fits";
    starbench::save_image(starbench::app::test::linear_image(2400, 1600, 1, 3), path);
    main.open_files({QString::fromStdString(path.generic_string())});
    REQUIRE(starbench::app::test::wait_until([&] { return main.files_opening() == 0; }));
    REQUIRE(main.active_image_window() != nullptr);
    ImageWindow& window = *main.active_image_window();
    settle();
    QMdiSubWindow* sub = window.sub_window();
    REQUIRE(sub != nullptr);
    ImageView& view = window.view();
    ImageViewLayout& layout = window.view_layout();
    const QSize area = main.workspace().viewport()->size();

    // Fit Window to Image at 1:1: the image is larger than the workspace, the window takes all
    // of it and the view scrolls.
    sub->showNormal();
    settle();
    window.zoom_actual_pixels();
    window.fit_window_to_image();
    settle();
    CHECK(sub->geometry() == QRect(QPoint(0, 0), area));
    CHECK(layout.horizontal_bar().isVisible());
    CHECK(layout.vertical_bar().isVisible());

    // Zoom to Fit: the window hugs the image and shows no bar.
    window.zoom_to_fit();
    settle();
    CHECK_FALSE(layout.horizontal_bar().isVisible());
    CHECK_FALSE(layout.vertical_bar().isVisible());
    CHECK(view.size() == layout.room());

    // Maximised at 1:1 the bars show; Zoom to Fit there fits the room without them.
    sub->showMaximized();
    settle();
    window.zoom_actual_pixels();
    settle();
    CHECK(layout.horizontal_bar().isVisible());
    window.zoom_to_fit();
    settle();
    CHECK_FALSE(layout.horizontal_bar().isVisible());
    CHECK_FALSE(layout.vertical_bar().isVisible());
    const QSizeF room = QSizeF(layout.room()) * view.devicePixelRatioF();
    CHECK(view.scale() == std::min(room.width() / 2400.0, room.height() / 1600.0));

    // Minimised, the picture shows and no bar.
    window.zoom_actual_pixels();
    settle();
    sub->showMinimized();
    settle();
    CHECK_FALSE(layout.horizontal_bar().isVisible());
    CHECK_FALSE(layout.vertical_bar().isVisible());
    // Restored, they come back as the zoom asks.
    sub->showNormal();
    settle();
    CHECK(layout.horizontal_bar().isVisible() ==
          scroll_bars_needed(view.size_for(view.scale()), layout.room(), layout.bar_thickness())
              .horizontal);
}
