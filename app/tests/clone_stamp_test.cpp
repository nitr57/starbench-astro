// SPDX-License-Identifier: GPL-3.0-or-later

// The clone stamp (clone_stamp.h, paint_tools.h) driven with synthetic mouse and key events in a
// real main window: setting the source with Ctrl+click at several zoom levels and scroll
// positions, aligned strokes and strokes that start again from the source, the image as source on
// a layer of its own, a stroke without a source, cancelling, the refusals, the source kept across
// tools and forgotten when the size changes, the preview of the cloned pixels and the marker of
// the source, and the options in the tool strip at the width of a small screen. Every stroke is
// compared with the engine's (Document::clone_stroke) for the points and the offset the tool took.

#include "app_test_support.h"
#include "clone_stamp.h"
#include "compute_devices.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "paint_tools.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "test_support.h"

#include <starbench/brush.h>
#include <starbench/document.h>
#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QStatusBar>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QWheelEvent>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using starbench::Brush;
using starbench::BrushStroke;
using starbench::CloneSource;
using starbench::Document;
using starbench::Image;
using starbench::LayerId;
using starbench::PixelOffset;
using starbench::ShapePoint;
using starbench::Target;
using starbench::TargetPart;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::PaintTool;
using starbench::app::PaintTools;
using starbench::app::SelectionTool;
using starbench::app::SelectionTools;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

constexpr std::size_t image_width = 1600;
constexpr std::size_t image_height = 1000;

/// A main window with one colour image open and the clone stamp chosen.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_clone_stamp_") + name)),
          settings(QStringLiteral("clone-stamp-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(starbench::app::test::linear_image(image_width, image_height, 3, 5),
                              directory / "field.fits");
        window.open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        tools = &window.selection_menu().tools();
        paint = &tools->paint_tools();
        tool = image->view().findChild<PaintTool*>();
        REQUIRE(tool != nullptr);
        tools->action(SelectionTool::clone_stamp)->trigger();
        paint->set_brush(Brush{.diameter = 30.0, .hardness = 1.0, .opacity = 1.0, .flow = 1.0});
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    [[nodiscard]] const Document& document() const { return session().document(); }
    [[nodiscard]] QObject* owner() const { return tools->owner(); }

    void wait() const {
        REQUIRE(wait_until([&] { return !session().busy() && tool->waiting() == 0; }));
    }

    void run(const std::function<bool()>& start) const {
        REQUIRE(start());
        wait();
    }

    [[nodiscard]] QString status() const { return window.statusBar()->currentMessage(); }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* image = nullptr;
    SelectionTools* tools = nullptr;
    PaintTools* paint = nullptr;
    PaintTool* tool = nullptr;
};

void send(QWidget& widget, QEvent::Type type, QPointF position, Qt::MouseButton button,
          Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = {}) {
    QMouseEvent event(type, position, widget.mapToGlobal(position), button, buttons, modifiers);
    QApplication::sendEvent(&widget, &event);
}

void press(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    send(widget, QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton, modifiers);
}

void move_to(QWidget& widget, QPointF position, Qt::MouseButtons buttons = Qt::LeftButton) {
    send(widget, QEvent::MouseMove, position, Qt::NoButton, buttons);
}

void release(QWidget& widget, QPointF position) {
    send(widget, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton);
}

void key(QWidget& widget, int code, QEvent::Type type = QEvent::KeyPress) {
    QKeyEvent event(type, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
}

/// Ctrl+click at a point of the view: sets the source there.
void set_source(ImageView& view, QPointF position) {
    press(view, position, Qt::ControlModifier);
    release(view, position);
}

/// A wavy path across the view from one point to another (both on it), in widget coordinates.
std::vector<QPointF> wavy(QPointF from, QPointF to, int count = 20) {
    std::vector<QPointF> path;
    for (int i = 0; i <= count; ++i) {
        const double t = static_cast<double>(i) / count;
        path.push_back(from + (to - from) * t +
                       QPointF(0.0, 15.0 * std::sin(t * 2.0 * std::numbers::pi)));
    }
    return path;
}

/// Draws a stroke along path and keeps the button held; returns the points the tool took.
std::vector<ShapePoint> draw(Fixture& fixture, const std::vector<QPointF>& path) {
    ImageView& view = fixture.view();
    press(view, path.front());
    for (std::size_t i = 1; i < path.size(); ++i) {
        move_to(view, path[i]);
    }
    REQUIRE(fixture.tool->drawing());
    return fixture.tool->points();
}

/// The offset from the pixel under the first point to the source pixel.
PixelOffset offset_of(QPoint source, const ShapePoint& start) {
    return PixelOffset{source.x() - static_cast<std::int64_t>(std::floor(start.x)),
                       source.y() - static_cast<std::int64_t>(std::floor(start.y))};
}

/// The number of pixels where the view as shown differs from the image as converted: what the
/// tool draws over it.
int drawn_pixels(ImageView& view) {
    const QImage shown = view.grab().toImage().convertToFormat(QImage::Format_RGB32);
    const QImage plain = view.converted().convertToFormat(QImage::Format_RGB32);
    int count = 0;
    for (int y = 0; y < std::min(shown.height(), plain.height()); ++y) {
        for (int x = 0; x < std::min(shown.width(), plain.width()); ++x) {
            count += shown.pixel(x, y) != plain.pixel(x, y) ? 1 : 0;
        }
    }
    return count;
}

} // namespace

TEST_CASE("clone stamp: the source, and aligned strokes at several zoom levels",
          "[app][paint][clone]") {
    Fixture fixture("zoom");
    ImageView& view = fixture.view();
    CHECK(fixture.tools->tool() == SelectionTool::clone_stamp);
    CHECK(fixture.tools->action(SelectionTool::clone_stamp)->shortcut() == QKeySequence(Qt::Key_S));
    CHECK(view.cursor().shape() == Qt::CrossCursor);
    CHECK(fixture.tools->hint().startsWith(
        QStringLiteral("Clone Stamp on field › Image, from this layer: Ctrl+click")));
    CHECK(fixture.paint->clone_options().aligned());
    CHECK(fixture.paint->clone_options().source() == CloneSource::layer);

    const struct {
        const char* name;
        std::function<void()> place;
    } placements[] = {
        {"fit", [&] { view.zoom_to_fit(); }},
        {"1:1 scrolled",
         [&] {
             view.zoom_actual_pixels();
             view.center_on(QPointF(1234.5, 321.25));
         }},
        {"3x scrolled",
         [&] {
             view.zoom_actual_pixels();
             view.zoom_by(3.0, QPointF(10.0, 10.0));
             view.center_on(QPointF(777.7, 444.4));
         }},
        {"zoomed out, over the edge",
         [&] {
             view.zoom_to_fit();
             view.zoom_by(0.7, QPointF(view.width() / 2.0, view.height() / 2.0));
         }},
    };
    const LayerId layer = fixture.document().active_layer();
    for (const auto& placement : placements) {
        CAPTURE(placement.name);
        placement.place();
        QApplication::processEvents();
        // Points at fractions of the part of the view the image covers.
        const QRectF visible = QRectF(view.widget_point_of(QPointF(0.0, 0.0)),
                                      view.widget_point_of(QPointF(image_width, image_height)))
                                   .intersected(QRectF(view.rect()));
        const auto at = [&visible](double x, double y) {
            return visible.topLeft() + QPointF(x * visible.width(), y * visible.height());
        };

        // Ctrl+click sets the source: the pixel under the pointer. Nothing is painted.
        const std::size_t steps = fixture.document().history_position();
        const QPointF source_at = at(0.55, 0.6) + QPointF(0.25, 0.75);
        const std::optional<QPoint> source = view.image_pixel_at(source_at);
        REQUIRE(source);
        key(view, Qt::Key_Control);
        CHECK(view.cursor().shape() == Qt::BitmapCursor);
        set_source(view, source_at);
        key(view, Qt::Key_Control, QEvent::KeyRelease);
        CHECK(view.cursor().shape() == Qt::CrossCursor);
        CHECK(fixture.tool->clone_source() == source);
        CHECK_FALSE(fixture.tool->clone_offset());
        CHECK(fixture.tools->hint().contains(
            QStringLiteral("at pixel %1, %2").arg(source->x()).arg(source->y())));
        CHECK(fixture.document().history_position() == steps);

        // The first stroke takes from the source; its preview and the marker are drawn.
        Document expected = fixture.document();
        const std::vector<QPointF> path = wavy(at(0.05, 0.15), at(0.35, 0.35));
        const std::vector<ShapePoint> points = draw(fixture, path);
        REQUIRE(points.size() == path.size());
        CHECK(drawn_pixels(view) > 200);
        CHECK(fixture.tools->hint().contains(QStringLiteral("release to paint")));
        release(view, path.back());
        fixture.wait();
        const PixelOffset offset = offset_of(*source, points.front());
        CHECK(fixture.tool->clone_offset() == std::optional<PixelOffset>(offset));
        REQUIRE(expected.clone_stroke(BrushStroke{points, fixture.paint->brush()}, offset,
                                      CloneSource::layer, Target{layer, TargetPart::pixels}));
        CHECK(
            identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
        CHECK(fixture.document().history().back().description ==
              "Clone stroke on 'Image' from itself, offset (" + std::to_string(offset.x) + ", " +
                  std::to_string(offset.y) + ")");
        CHECK(fixture.document().history().back().kind == starbench::StepKind::paint);
        CHECK(fixture.status().contains(QStringLiteral("Clone stroke on 'Image'")));
        CHECK(fixture.tools->hint().contains(
            QStringLiteral("at an offset of %1, %2 px").arg(offset.x).arg(offset.y)));

        // Aligned: the next stroke, elsewhere, keeps the offset.
        const std::vector<QPointF> second = wavy(at(0.08, 0.25), at(0.4, 0.4), 8);
        const std::vector<ShapePoint> again = draw(fixture, second);
        release(view, second.back());
        fixture.wait();
        REQUIRE(expected.clone_stroke(BrushStroke{again, fixture.paint->brush()}, offset,
                                      CloneSource::layer, Target{layer, TargetPart::pixels}));
        CHECK(
            identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
        CHECK(fixture.document().history_position() == steps + 2);
        // Once painted, the previews are gone; the pointer left the view, so only the marker
        // of the source would be drawn, and with an aligned offset it follows the pointer.
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&view, &leave);
        CHECK(drawn_pixels(view) == 0);
    }
}

TEST_CASE("clone stamp: without Aligned every stroke starts again from the source",
          "[app][paint][clone]") {
    Fixture fixture("unaligned");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.center_on(QPointF(800.0, 500.0));
    QApplication::processEvents();
    auto* aligned =
        fixture.tools->options_bar()->findChild<QCheckBox*>(QStringLiteral("clone_aligned"));
    REQUIRE(aligned != nullptr);
    CHECK(aligned->isVisible());
    CHECK(aligned->isChecked());
    aligned->click();
    CHECK_FALSE(fixture.paint->clone_options().aligned());
    fixture.paint->set_brush(Brush{.diameter = 18.0, .hardness = 0.4, .opacity = 0.9, .flow = 0.7});

    const LayerId layer = fixture.document().active_layer();
    const QPoint source = *view.image_pixel_at(QPointF(600.0, 450.0));
    set_source(view, QPointF(600.0, 450.0));
    Document expected = fixture.document();
    for (const auto& [from, to] : {std::pair{QPointF(100.0, 100.0), QPointF(300.0, 140.0)},
                                   std::pair{QPointF(200.0, 300.0), QPointF(420.0, 250.0)}}) {
        const std::vector<ShapePoint> points = draw(fixture, wavy(from, to, 10));
        release(view, to);
        fixture.wait();
        CHECK_FALSE(fixture.tool->clone_offset());
        REQUIRE(expected.clone_stroke(BrushStroke{points, fixture.paint->brush()},
                                      offset_of(source, points.front()), CloneSource::layer,
                                      Target{layer, TargetPart::pixels}));
        CHECK(
            identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
    }

    // Aligned again: the next stroke sets the offset, and switching Aligned forgets it.
    aligned->click();
    const std::vector<ShapePoint> points =
        draw(fixture, wavy(QPointF(150.0, 400.0), QPointF(260.0, 420.0), 6));
    release(view, QPointF(260.0, 420.0));
    fixture.wait();
    CHECK(fixture.tool->clone_offset() ==
          std::optional<PixelOffset>(offset_of(source, points.front())));
    aligned->click();
    CHECK_FALSE(fixture.tool->clone_offset());
    CHECK(fixture.tool->clone_source() == std::optional<QPoint>(source));
}

TEST_CASE("clone stamp: from the image onto a layer of its own", "[app][paint][clone]") {
    Fixture fixture("image");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    // A copy of the image as a retouch layer, at half opacity, so that the composite up to it
    // differs from its own pixels.
    fixture.run([&] { return session.add_pixel_layer(fixture.owner(), true); });
    const LayerId retouch = fixture.document().active_layer();
    fixture.run([&] { return session.set_layer_opacity(fixture.owner(), retouch, 0.5); });

    auto* source_box =
        fixture.tools->options_bar()->findChild<QComboBox*>(QStringLiteral("clone_source"));
    REQUIRE(source_box != nullptr);
    CHECK(source_box->isVisible());
    source_box->setCurrentIndex(1);
    CHECK(fixture.paint->clone_options().source() == CloneSource::image);
    CHECK(fixture.tools->hint().contains(QStringLiteral("from the image")));

    const QPoint source = *view.image_pixel_at(QPointF(500.0, 300.0));
    set_source(view, QPointF(500.0, 300.0));
    Document expected = fixture.document();
    const std::vector<ShapePoint> points =
        draw(fixture, wavy(QPointF(100.0, 150.0), QPointF(350.0, 200.0), 12));
    release(view, QPointF(350.0, 200.0));
    fixture.wait();
    REQUIRE(expected.clone_stroke(BrushStroke{points, fixture.paint->brush()},
                                  offset_of(source, points.front()), CloneSource::image,
                                  Target{retouch, TargetPart::pixels}));
    CHECK(
        identical(*fixture.document().layer(retouch).pixels(), *expected.layer(retouch).pixels()));
    CHECK(fixture.document().history().back().description.find("from the image") !=
          std::string::npos);
    source_box->setCurrentIndex(0);
    CHECK(fixture.paint->clone_options().source() == CloneSource::layer);
}

TEST_CASE("clone stamp: no source, cancelling, refusals, and the life of the source",
          "[app][paint][clone]") {
    Fixture fixture("refusals");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    std::size_t steps = fixture.document().history_position();
    const auto unchanged = [&] {
        CHECK_FALSE(fixture.tool->drawing());
        CHECK(fixture.tool->waiting() == 0);
        CHECK_FALSE(session.busy());
        CHECK(fixture.document().history_position() == steps);
    };

    // Without a source a stroke is refused, with how to set one.
    press(view, QPointF(200.0, 200.0));
    CHECK_FALSE(fixture.tool->drawing());
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("no source yet")));
    CHECK(fixture.status().contains(QStringLiteral("Ctrl+click")));
    unchanged();

    // Escape cancels a stroke in progress.
    set_source(view, QPointF(400.0, 300.0));
    draw(fixture, {QPointF(100.0, 100.0), QPointF(150.0, 120.0), QPointF(200.0, 160.0)});
    QKeyEvent escape_override(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escape_override);
    CHECK(escape_override.isAccepted());
    key(view, Qt::Key_Escape);
    CHECK_FALSE(fixture.tool->drawing());
    move_to(view, QPointF(250.0, 200.0));
    release(view, QPointF(250.0, 200.0));
    QApplication::processEvents();
    unchanged();
    // A cancelled stroke sets no offset.
    CHECK_FALSE(fixture.tool->clone_offset());

    // The source survives switching tools; [ and ] change the size.
    const std::optional<QPoint> source = fixture.tool->clone_source();
    REQUIRE(source);
    fixture.tools->set_tool(SelectionTool::brush);
    fixture.tools->set_tool(SelectionTool::pointer);
    fixture.tools->action(SelectionTool::clone_stamp)->trigger();
    CHECK(fixture.tool->clone_source() == source);
    CHECK(fixture.paint->larger_action()->isEnabled());
    fixture.paint->larger_action()->trigger();
    CHECK(fixture.paint->brush().diameter == 37.5);

    // A source taken from outside the image is no source: Ctrl+click beside it changes nothing.
    view.zoom_to_fit();
    view.zoom_by(0.5, QPointF(view.width() / 2.0, view.height() / 2.0));
    QApplication::processEvents();
    const QPointF beside = view.widget_point_of(QPointF(-200.0, -200.0));
    REQUIRE(beside.x() > 30.0);
    set_source(view, beside);
    CHECK(fixture.tool->clone_source() == source);
    // A stroke whose source lies outside the image paints nothing, and says so: an aligned
    // stroke at the right edge takes from the left edge, and with that offset a stroke further
    // left takes from beside the image.
    set_source(view, view.widget_point_of(QPointF(5.5, 500.5)));
    const QPointF right = view.widget_point_of(QPointF(1500.5, 500.5));
    press(view, right);
    release(view, right);
    fixture.wait();
    ++steps;
    CHECK(fixture.tool->clone_offset() == std::optional<PixelOffset>(PixelOffset{-1495, 0}));
    const QPointF left = view.widget_point_of(QPointF(300.5, 500.5));
    press(view, left);
    move_to(view, left + QPointF(5.0, 0.0));
    release(view, left + QPointF(5.0, 0.0));
    fixture.wait();
    CHECK(fixture.status().contains(QStringLiteral("covers no pixel")));
    unchanged();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();

    // A chosen mask and a hidden layer are refused, with the reason in the strip and the status.
    fixture.run([&] { return session.add_pixel_layer(fixture.owner(), true); });
    const LayerId top = fixture.document().active_layer();
    fixture.run([&] { return session.add_layer_mask(fixture.owner(), top, false); });
    steps = fixture.document().history_position();
    REQUIRE(session.set_active_layer(fixture.owner(), top, true));
    CHECK(fixture.tools->hint().contains(QStringLiteral("not masks")));
    press(view, QPointF(200.0, 200.0));
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("not masks")));
    unchanged();
    REQUIRE(session.set_active_layer(fixture.owner(), top, false));
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, false); });
    CHECK(fixture.tools->hint().contains(QStringLiteral("hidden")));
    press(view, QPointF(200.0, 200.0));
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("hidden")));
    unchanged();
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, true); });

    // A crop changes the size: the source is forgotten, also when the crop is undone.
    REQUIRE(fixture.tool->clone_source());
    const starbench::Process& crop = starbench::app::test::process("crop");
    starbench::ParameterSet rectangle = crop.default_parameters();
    rectangle.set("left", std::int64_t{100});
    rectangle.set("top", std::int64_t{50});
    rectangle.set("width", std::int64_t{600});
    rectangle.set("height", std::int64_t{400});
    fixture.run([&] {
        return session.apply(fixture.owner(), crop, rectangle,
                             starbench::app::ComputeDevices::cpu());
    });
    CHECK_FALSE(fixture.tool->clone_source());
    CHECK(fixture.tools->hint().contains(QStringLiteral("Ctrl+click")));
    set_source(view, QPointF(300.0, 200.0));
    REQUIRE(fixture.tool->clone_source());
    fixture.run([&] { return session.undo(fixture.owner()); });
    CHECK_FALSE(fixture.tool->clone_source());
}

TEST_CASE("clone stamp: the preview shows the cloned pixels, and the marker the source",
          "[app][paint][clone]") {
    Fixture fixture("preview");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.center_on(QPointF(800.0, 500.0));
    QApplication::processEvents();
    REQUIRE(view.scale() == 1.0);
    REQUIRE(view.devicePixelRatioF() == 1.0);
    REQUIRE(view.width() > 520);
    REQUIRE(view.height() > 420);

    // Before a stroke the marker stands at the source point.
    move_to(view, QPointF(30.0, 30.0), Qt::NoButton);
    CHECK(drawn_pixels(view) > 0);
    const int outline_only = drawn_pixels(view);
    set_source(view, QPointF(350.5, 300.5));
    move_to(view, QPointF(30.0, 30.0), Qt::NoButton);
    QImage shown = view.grab().toImage().convertToFormat(QImage::Format_RGB32);
    QImage plain = view.converted().convertToFormat(QImage::Format_RGB32);
    CHECK(drawn_pixels(view) > outline_only);
    // The cross of the marker leaves its centre free; its arms are drawn.
    CHECK(shown.pixel(350 + 5, 300) != plain.pixel(350 + 5, 300));

    // While drawing with a hard brush at full opacity, the pixels inside the stroke are those of
    // the view at the offset: the source as it is shown.
    const std::vector<QPointF> path{QPointF(60.5, 60.5), QPointF(110.5, 66.5),
                                    QPointF(160.5, 60.5)};
    draw(fixture, path);
    const PixelOffset offset =
        offset_of(*fixture.tool->clone_source(), ShapePoint{view.image_point_at(path.front()).x(),
                                                            view.image_point_at(path.front()).y()});
    shown = view.grab().toImage().convertToFormat(QImage::Format_RGB32);
    plain = view.converted().convertToFormat(QImage::Format_RGB32);
    int compared = 0;
    for (const QPoint inside :
         {QPoint(90, 63), QPoint(110, 66), QPoint(130, 63), QPoint(70, 60), QPoint(110, 74)}) {
        CAPTURE(inside.x(), inside.y());
        const QPoint from = inside + QPoint(static_cast<int>(offset.x), static_cast<int>(offset.y));
        CHECK(shown.pixel(inside) == plain.pixel(from));
        ++compared;
    }
    CHECK(compared == 5);
    // The marker moves along with the brush: at the pointer plus the offset.
    const QPoint marker =
        QPoint(160, 60) + QPoint(static_cast<int>(offset.x) + 5, static_cast<int>(offset.y));
    CHECK(shown.pixel(marker) != plain.pixel(marker));
    release(view, path.back());
    fixture.wait();

    // With an aligned offset the marker follows the pointer before a stroke too.
    move_to(view, QPointF(150.5, 120.5), Qt::NoButton);
    shown = view.grab().toImage().convertToFormat(QImage::Format_RGB32);
    plain = view.converted().convertToFormat(QImage::Format_RGB32);
    const QPoint follows =
        QPoint(150, 120) + QPoint(static_cast<int>(offset.x) + 5, static_cast<int>(offset.y));
    CHECK(shown.pixel(follows) != plain.pixel(follows));
}

TEST_CASE("clone stamp: the tool choice and its options in the tool strip", "[app][paint][clone]") {
    Fixture fixture("choice");
    SelectionTools& tools = *fixture.tools;
    // The tool in the painting tools' bar, its options in the bar after the tool bars.
    QToolBar& bar = *tools.tool_bar(SelectionTool::clone_stamp);
    CHECK(bar.objectName() == QStringLiteral("painting_tool_bar"));
    QToolBar& options = *tools.options_bar();
    QAction* action = tools.action(SelectionTool::clone_stamp);
    REQUIRE(action != nullptr);
    CHECK(action->objectName() == QStringLiteral("tool_clone_stamp"));
    CHECK(bar.actions().contains(action));
    CHECK(fixture.window.layer_menu()->actions().contains(action));
    CHECK_FALSE(fixture.window.selection_menu().menu()->actions().contains(action));
    CHECK(SelectionTools::tool_name(SelectionTool::clone_stamp) == QStringLiteral("Clone Stamp"));

    // The brush's options and those of the clone stamp, but no paint.
    auto* aligned = options.findChild<QWidget*>(QStringLiteral("clone_aligned"));
    REQUIRE(aligned != nullptr);
    CHECK_FALSE(options.findChild<QWidget*>(QStringLiteral("brush_value_0"))->isVisible());
    CHECK_FALSE(options.findChild<QWidget*>(QStringLiteral("brush_grey"))->isVisible());

    // At the width of a small screen every option is in the strip, not folded into its
    // extension menu, also with two more tools, and the hint is shown whole in the status line.
    CHECK(fixture.window.width() <= 1366);
    CHECK(fixture.window.minimumSizeHint().width() <= 1366);
    for (const char* name : {"brush_size", "brush_hardness", "brush_opacity", "brush_flow",
                             "clone_aligned", "clone_source"}) {
        CAPTURE(name);
        auto* widget = options.findChild<QWidget*>(QString::fromLatin1(name));
        REQUIRE(widget != nullptr);
        CHECK(widget->isVisible());
        const QRect in_bar(widget->mapTo(&options, QPoint(0, 0)), widget->size());
        CHECK(in_bar.right() < options.width());
    }
    const int button = bar.widgetForAction(action)->width();
    const QWidget* last = options.findChild<QWidget*>(QStringLiteral("clone_source"));
    CHECK(last->mapTo(&options, QPoint(last->width(), 0)).x() + 2 * button < options.width());
    const starbench::app::test::HintShown hint =
        starbench::app::test::hint_shown(fixture.window, tools);
    CAPTURE(tools.hint(), hint.fits);
    CHECK(hint.whole());

    // Other tools hide the options of the clone stamp.
    for (const SelectionTool other : {SelectionTool::brush, SelectionTool::eraser,
                                      SelectionTool::rectangle, SelectionTool::pointer}) {
        tools.set_tool(other);
        QApplication::processEvents();
        CHECK_FALSE(aligned->isVisible());
    }
    // The options are kept while the program runs, not in the settings.
    for (const QString& stored : fixture.settings.store.allKeys()) {
        CHECK_FALSE(stored.contains(QStringLiteral("clone"), Qt::CaseInsensitive));
    }
}

TEST_CASE("spot healing brush: one click without a source and independent manual alignment",
          "[app][paint][clone]") {
    Fixture fixture("spot");
    auto& tools = *fixture.tools;
    auto& view = fixture.view();
    auto* action = tools.action(SelectionTool::spot_healing_brush);
    REQUIRE(action != nullptr);
    CHECK(action->shortcut() == QKeySequence(Qt::SHIFT | Qt::Key_J));
    CHECK(fixture.window.layer_menu()->actions().contains(action));
    action->trigger();
    QApplication::processEvents();
    auto* aligned = tools.options_bar()->findChild<QCheckBox*>(QStringLiteral("clone_aligned"));
    REQUIRE(aligned != nullptr);
    CHECK_FALSE(aligned->isVisible());
    CHECK(tools.hint().contains(QStringLiteral("automatically")));
    REQUIRE_FALSE(fixture.tool->clone_source());

    const QPointF at = view.widget_point_of(QPointF(800.5, 500.5));
    Document expected = fixture.document();
    const auto layer = expected.active_layer();
    const auto points = draw(fixture, {at});
    CHECK(tools.hint().contains(QStringLiteral("release to repair")));
    release(view, at);
    fixture.wait();
    REQUIRE(expected.clone_stroke(BrushStroke{points, fixture.paint->brush()}, {},
                                  CloneSource::layer, expected.target(), {},
                                  starbench::CloneMode::spot_heal));
    REQUIRE(fixture.document().history_position() == expected.history_position());
    CHECK(identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
    CHECK_FALSE(fixture.tool->clone_offset());

    tools.set_tool(SelectionTool::healing_brush);
    CHECK(aligned->isVisible());
    set_source(view, at + QPointF(40, 0));
    press(view, at);
    release(view, at);
    fixture.wait();
    const auto source = fixture.tool->clone_source();
    const auto offset = fixture.tool->clone_offset();
    REQUIRE(source);
    REQUIRE(offset);
    const auto steps = fixture.document().history_position();
    action->trigger();
    set_source(view, at);
    draw(fixture, {at, at + QPointF(20, 0)});
    key(view, Qt::Key_Escape);
    release(view, at + QPointF(20, 0));
    fixture.wait();
    CHECK(fixture.document().history_position() == steps);
    draw(fixture, {at, at + QPointF(20, 0)});
    release(view, at + QPointF(20, 0));
    fixture.wait();
    CHECK(fixture.document().history_position() == steps + 1);
    tools.set_tool(SelectionTool::healing_brush);
    CHECK(fixture.tool->clone_source() == source);
    CHECK(fixture.tool->clone_offset() == offset);
}
