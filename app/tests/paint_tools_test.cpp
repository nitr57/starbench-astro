// SPDX-License-Identifier: GPL-3.0-or-later

// The painting tools (paint_tools.h) driven with synthetic mouse and key events in a real main
// window: brush strokes at several zoom levels and scroll positions, on pixels and on a mask,
// the eraser on a layer and on a mask, the refusals, cancelling, panning and zooming while
// painting, picking the paint, the size keys, strokes that wait for the one before, the tool
// strip at the width of a small screen, and changing the size and hardness by Alt+drag. Every
// stroke is compared with the engine's (Document::paint_stroke, Document::erase_stroke) for the
// points the tool took.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "paint_tools.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "step_activity.h"
#include "test_support.h"

#include <starbench/brush.h>
#include <starbench/document.h>
#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QSpinBox>
#include <QStatusBar>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QWheelEvent>

#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

using starbench::Brush;
using starbench::BrushStroke;
using starbench::Document;
using starbench::Image;
using starbench::LayerId;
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

/// A main window with one colour image open and the painting tools.
struct Fixture {
    explicit Fixture(const char* name, int width = 1366, int height = 768)
        : directory(starbench::test::fresh_directory(std::string("app_paint_tools_") + name)),
          settings(QStringLiteral("paint-tools-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(width, height);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(starbench::app::test::linear_image(image_width, image_height, 3, 7),
                              directory / "field.fits");
        window.open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        tools = &window.selection_menu().tools();
        paint = &tools->paint_tools();
        tool = image->view().findChild<PaintTool*>();
        REQUIRE(tool != nullptr);
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    [[nodiscard]] const Document& document() const { return session().document(); }
    [[nodiscard]] QObject* owner() const { return tools->owner(); }

    /// Waits until the steps have finished.
    void wait() const {
        REQUIRE(wait_until([&] { return !session().busy() && tool->waiting() == 0; }));
    }

    /// Runs a change of the session and waits for it.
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

void wheel(QWidget& widget, QPointF position, int delta) {
    QWheelEvent event(position, widget.mapToGlobal(position), QPoint(), QPoint(0, delta),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&widget, &event);
}

/// Presses at the first point and moves through the others with the button held; returns the
/// points the tool took, in image coordinates. The button is still held.
std::vector<ShapePoint> draw(Fixture& fixture, const std::vector<QPointF>& path) {
    ImageView& view = fixture.view();
    press(view, path.front());
    for (std::size_t i = 1; i < path.size(); ++i) {
        move_to(view, path[i]);
    }
    REQUIRE(fixture.tool->drawing());
    return fixture.tool->points();
}

/// A wavy path across the view from one point to another, in widget coordinates.
std::vector<QPointF> wavy(QPointF from, QPointF to, int count = 24) {
    std::vector<QPointF> path;
    for (int i = 0; i <= count; ++i) {
        const double t = static_cast<double>(i) / count;
        const QPointF along = from + (to - from) * t;
        path.push_back(along + QPointF(0.0, 25.0 * std::sin(t * 6.0)));
    }
    return path;
}

QPointF to_widget(const ImageView& view, const ShapePoint& point) {
    return view.widget_point_of(QPointF(point.x, point.y));
}

/// The mean of a channel over the pixels within two of pixel that the image has.
double mean_around(const Image& image, QPoint pixel, std::size_t channel) {
    double sum = 0.0;
    int count = 0;
    for (int y = pixel.y() - 2; y <= pixel.y() + 2; ++y) {
        for (int x = pixel.x() - 2; x <= pixel.x() + 2; ++x) {
            if (x >= 0 && y >= 0 && x < static_cast<int>(image.width()) &&
                y < static_cast<int>(image.height())) {
                sum += image.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), channel);
                ++count;
            }
        }
    }
    return sum / count;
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

TEST_CASE("painting tools: brush strokes at several zoom levels and scroll positions",
          "[app][paint][tools]") {
    Fixture fixture("zoom");
    ImageView& view = fixture.view();
    fixture.tools->set_tool(SelectionTool::brush);
    fixture.paint->set_brush(Brush{.diameter = 24.0, .hardness = 0.6, .opacity = 0.8, .flow = 0.7});
    fixture.paint->set_values({0.2, 0.45, 0.7});
    CHECK(view.cursor().shape() == Qt::CrossCursor);
    CHECK(fixture.tools->hint().startsWith(QStringLiteral("Brush on field › Image:")));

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
        Document expected = fixture.document();
        const std::vector<QPointF> path = wavy(QPointF(40.5, 100.25), QPointF(700.75, 300.5));
        const std::vector<ShapePoint> points = draw(fixture, path);
        // The points are the image points under the pointer, where the view placed them.
        REQUIRE(points.size() == path.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            const QPointF image = view.image_point_at(path[i]);
            CHECK(std::abs(points[i].x - image.x()) < 1e-9);
            CHECK(std::abs(points[i].y - image.y()) < 1e-9);
        }
        // The preview is drawn over the view while the button is held.
        CHECK(drawn_pixels(view) > 200);
        CHECK(fixture.tools->hint().contains(QStringLiteral("release to paint")));
        release(view, path.back());
        CHECK_FALSE(fixture.tool->drawing());
        fixture.wait();

        const BrushStroke stroke{points, fixture.paint->brush()};
        REQUIRE(expected.paint_stroke(stroke, std::vector<double>{0.2, 0.45, 0.7},
                                      Target{layer, TargetPart::pixels}));
        CHECK(
            identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
        CHECK(fixture.document().history().back().description == "Brush stroke on 'Image'");
        CHECK(fixture.document().history().back().kind == starbench::StepKind::paint);
        CHECK(fixture.status().contains(QStringLiteral("Brush stroke on 'Image'")));
        // Once painted, the preview is gone; the outline of the brush is not drawn either
        // (the pointer is not over the view).
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&view, &leave);
        CHECK(drawn_pixels(view) == 0);
    }

    // A click paints one dab.
    view.zoom_actual_pixels();
    view.center_on(QPointF(800.0, 500.0));
    QApplication::processEvents();
    Document expected = fixture.document();
    press(view, QPointF(300.25, 200.75));
    const std::vector<ShapePoint> dab = fixture.tool->points();
    release(view, QPointF(300.25, 200.75));
    fixture.wait();
    REQUIRE(dab.size() == 1);
    REQUIRE(expected.paint_stroke(BrushStroke{dab, fixture.paint->brush()},
                                  std::vector<double>{0.2, 0.45, 0.7},
                                  Target{layer, TargetPart::pixels}));
    CHECK(identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
}

TEST_CASE("painting tools: the brush on a mask and the eraser", "[app][paint][tools]") {
    Fixture fixture("mask");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    fixture.run([&] { return session.add_pixel_layer(fixture.owner(), true); });
    const LayerId top = fixture.document().active_layer();
    const std::string name = fixture.document().layer(top).name();
    REQUIRE_FALSE(fixture.document().layer(top).mask());

    // The eraser on a layer without a mask adds one and paints black into it, in one step.
    fixture.tools->action(SelectionTool::eraser)->trigger();
    CHECK(fixture.tools->tool() == SelectionTool::eraser);
    CHECK(fixture.tools->hint().contains(QStringLiteral("adds a mask")));
    fixture.paint->set_brush(Brush{.diameter = 40.0, .hardness = 0.3, .opacity = 1.0, .flow = 0.5});
    Document expected = fixture.document();
    const std::size_t steps = fixture.document().history_position();
    std::vector<ShapePoint> points =
        draw(fixture, wavy(QPointF(100.0, 150.0), QPointF(600.0, 380.0)));
    release(fixture.view(), to_widget(view, points.back()));
    fixture.wait();
    CHECK(fixture.document().history_position() == steps + 1);
    REQUIRE(expected.erase_stroke(BrushStroke{points, fixture.paint->brush()},
                                  Target{top, TargetPart::pixels}));
    REQUIRE(fixture.document().layer(top).mask());
    CHECK(identical(*fixture.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(fixture.document().history().back().description ==
          "Eraser stroke on '" + name + "' (adds a mask)");
    CHECK(fixture.document().history().back().target ==
          std::optional<Target>(Target{top, TargetPart::mask}));

    // The brush on the mask paints the grey.
    REQUIRE(session.set_active_layer(fixture.owner(), top, true));
    fixture.tools->action(SelectionTool::brush)->trigger();
    QApplication::processEvents();
    CHECK(fixture.tools->hint().contains(QStringLiteral("› mask of ") +
                                         QString::fromStdString(name)));
    auto* black =
        fixture.tools->options_bar()->findChild<QAbstractButton*>(QStringLiteral("brush_black"));
    auto* grey =
        fixture.tools->options_bar()->findChild<QDoubleSpinBox*>(QStringLiteral("brush_grey"));
    REQUIRE(black != nullptr);
    REQUIRE(grey != nullptr);
    CHECK(grey->isVisible());
    CHECK_FALSE(fixture.tools->options_bar()
                    ->findChild<QDoubleSpinBox*>(QStringLiteral("brush_value_0"))
                    ->isVisible());
    black->click();
    CHECK(fixture.paint->grey() == 0.0);
    grey->setValue(0.75);
    CHECK(fixture.paint->grey() == 0.75);
    expected = fixture.document();
    points = draw(fixture, wavy(QPointF(80.0, 300.0), QPointF(650.0, 120.0)));
    release(view, to_widget(view, points.back()));
    fixture.wait();
    REQUIRE(expected.paint_stroke(BrushStroke{points, fixture.paint->brush()},
                                  std::vector<double>{0.75}, Target{top, TargetPart::mask}));
    CHECK(identical(*fixture.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(fixture.document().history().back().description ==
          "Brush stroke on the mask of '" + name + "'");

    // Ctrl+click on the mask picks its grey, which the stroke moved half way to 0.75 (flow 0.5).
    const ShapePoint middle = points[points.size() / 2];
    const QPoint on_stroke(static_cast<int>(std::floor(middle.x)),
                           static_cast<int>(std::floor(middle.y)));
    press(view, to_widget(view, middle), Qt::ControlModifier);
    release(view, to_widget(view, middle));
    CHECK(std::abs(fixture.paint->grey() -
                   mean_around(*fixture.document().layer(top).mask(), on_stroke, 0)) < 1e-12);
    CHECK(fixture.paint->grey() < 0.9);

    // The eraser on the mask paints black.
    fixture.tools->set_tool(SelectionTool::eraser);
    expected = fixture.document();
    points = draw(fixture, wavy(QPointF(200.0, 100.0), QPointF(500.0, 400.0), 10));
    release(view, to_widget(view, points.back()));
    fixture.wait();
    REQUIRE(expected.erase_stroke(BrushStroke{points, fixture.paint->brush()},
                                  Target{top, TargetPart::mask}));
    CHECK(identical(*fixture.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(fixture.document().history().back().description ==
          "Eraser stroke on the mask of '" + name + "'");

    // Undo takes back one stroke at a time.
    const Image before_erasing = *fixture.document().layer(top).mask();
    REQUIRE(session.undo(fixture.owner()));
    fixture.wait();
    CHECK(fixture.document().history().back().description ==
          "Eraser stroke on the mask of '" + name + "'");
    CHECK_FALSE(identical(*fixture.document().layer(top).mask(), before_erasing));
}

TEST_CASE("painting tools: what they refuse, and cancelling", "[app][paint][tools]") {
    Fixture fixture("refusals");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    const LayerId bottom = fixture.document().active_layer();
    const auto unchanged = [&](std::size_t steps) {
        CHECK_FALSE(fixture.tool->drawing());
        CHECK(fixture.tool->waiting() == 0);
        CHECK_FALSE(session.busy());
        CHECK(fixture.document().history_position() == steps);
    };
    std::size_t steps = fixture.document().history_position();

    // The eraser on the bottom layer: the image has no transparency.
    fixture.tools->set_tool(SelectionTool::eraser);
    CHECK(fixture.tools->hint().contains(QStringLiteral("bottom layer")));
    press(view, QPointF(200.0, 200.0));
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("bottom layer")));
    unchanged(steps);

    // Escape cancels a stroke in progress.
    fixture.tools->set_tool(SelectionTool::brush);
    draw(fixture, {QPointF(100.0, 100.0), QPointF(150.0, 120.0), QPointF(200.0, 160.0)});
    QKeyEvent escape_override(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escape_override);
    CHECK(escape_override.isAccepted());
    key(view, Qt::Key_Escape);
    CHECK_FALSE(fixture.tool->drawing());
    move_to(view, QPointF(250.0, 200.0));
    release(view, QPointF(250.0, 200.0));
    QApplication::processEvents();
    unchanged(steps);

    // A stroke beside the image paints nothing, and says so.
    view.zoom_to_fit();
    view.zoom_by(0.5, QPointF(view.width() / 2.0, view.height() / 2.0));
    QApplication::processEvents();
    const QPointF beside = view.widget_point_of(QPointF(-200.0, -200.0));
    REQUIRE(beside.x() > 30.0);
    press(view, beside);
    move_to(view, beside + QPointF(20.0, 0.0));
    release(view, beside + QPointF(20.0, 0.0));
    fixture.wait();
    CHECK(fixture.status().contains(QStringLiteral("covers no pixel")));
    unchanged(steps);
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();

    // While another step runs.
    REQUIRE(session.add_pixel_layer(fixture.owner(), false));
    press(view, QPointF(200.0, 200.0));
    CHECK_FALSE(fixture.tool->drawing());
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("is busy")));
    fixture.wait();
    ++steps;
    const LayerId top = fixture.document().active_layer();
    REQUIRE(top != bottom);

    // A hidden layer.
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, false); });
    CHECK(fixture.tools->hint().contains(QStringLiteral("hidden")));
    press(view, QPointF(200.0, 200.0));
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("hidden")));
    unchanged(steps);
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, true); });

    // The brush on an adjustment layer, which has no pixels; the eraser hides it in its mask.
    fixture.run([&] {
        return session.add_adjustment_layer(
            fixture.owner(), starbench::app::test::process("midtone_stretch"),
            starbench::app::test::process("midtone_stretch").default_parameters());
    });
    ++steps;
    const LayerId adjustment = fixture.document().active_layer();
    CHECK(fixture.tools->hint().contains(QStringLiteral("adjustment layer")));
    press(view, QPointF(200.0, 200.0));
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("adjustment layer")));
    unchanged(steps);
    fixture.tools->set_tool(SelectionTool::eraser);
    press(view, QPointF(200.0, 200.0));
    release(view, QPointF(200.0, 200.0));
    fixture.wait();
    CHECK(fixture.document().history_position() == steps + 1);
    CHECK(fixture.document().layer(adjustment).mask());
}

TEST_CASE("painting tools: panning, zooming, picking and the size while painting",
          "[app][paint][tools]") {
    Fixture fixture("pan");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 500.0));
    QApplication::processEvents();
    fixture.tools->set_tool(SelectionTool::brush);
    fixture.paint->set_brush(Brush{.diameter = 16.0, .hardness = 1.0, .opacity = 1.0, .flow = 1.0});
    const LayerId layer = fixture.document().active_layer();

    // The wheel zooms during a stroke; the points stay where they were on the image.
    Document expected = fixture.document();
    std::vector<ShapePoint> points =
        draw(fixture, {QPointF(100.0, 100.0), QPointF(200.0, 150.0), QPointF(300.0, 140.0)});
    const double scale = view.scale();
    wheel(view, QPointF(300.0, 140.0), 240);
    CHECK(view.scale() > scale);
    REQUIRE(fixture.tool->drawing());
    CHECK(fixture.tool->points() == points);
    move_to(view, QPointF(360.0, 260.0));
    points = fixture.tool->points();
    REQUIRE(points.size() == 4);
    const QPointF last = view.image_point_at(QPointF(360.0, 260.0));
    CHECK(std::abs(points.back().x - last.x()) < 1e-9);
    release(view, QPointF(360.0, 260.0));
    fixture.wait();
    REQUIRE(expected.paint_stroke(BrushStroke{points, fixture.paint->brush()},
                                  fixture.paint->paint_for(expected),
                                  Target{layer, TargetPart::pixels}));
    CHECK(identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));

    // The middle button pans and paints nothing.
    std::size_t steps = fixture.document().history_position();
    QPointF origin = view.origin();
    send(view, QEvent::MouseButtonPress, QPointF(400.0, 300.0), Qt::MiddleButton, Qt::MiddleButton);
    send(view, QEvent::MouseMove, QPointF(300.0, 250.0), Qt::NoButton, Qt::MiddleButton);
    send(view, QEvent::MouseButtonRelease, QPointF(300.0, 250.0), Qt::MiddleButton, Qt::NoButton);
    CHECK(view.origin() != origin);
    // Space with the left button pans too.
    origin = view.origin();
    key(view, Qt::Key_Space);
    CHECK(view.cursor().shape() == Qt::OpenHandCursor);
    press(view, QPointF(300.0, 300.0));
    CHECK_FALSE(fixture.tool->drawing());
    move_to(view, QPointF(350.0, 280.0));
    release(view, QPointF(350.0, 280.0));
    key(view, Qt::Key_Space, QEvent::KeyRelease);
    CHECK(view.cursor().shape() == Qt::CrossCursor);
    CHECK(view.origin() != origin);
    QApplication::processEvents();
    CHECK(fixture.document().history_position() == steps);

    // Ctrl+click picks the mean of the 5 x 5 pixels under the pointer, also at the image's
    // corner, where fewer pixels are there.
    for (const QPointF spot : {QPointF(420.0, 330.0), view.widget_point_of(QPointF(0.5, 0.5))}) {
        const std::optional<QPoint> pixel = view.image_pixel_at(spot);
        REQUIRE(pixel);
        const Image& shown = *session.shown().image;
        press(view, spot, Qt::ControlModifier);
        release(view, spot);
        CHECK_FALSE(fixture.tool->drawing());
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::abs(fixture.paint->values()[c] - mean_around(shown, *pixel, c)) < 1e-12);
        }
    }
    auto* red =
        fixture.tools->options_bar()->findChild<QDoubleSpinBox*>(QStringLiteral("brush_value_0"));
    REQUIRE(red != nullptr);
    // The field shows the value rounded to its decimals.
    CHECK(std::abs(red->value() - fixture.paint->values()[0]) <= 0.5e-5);
    CHECK(fixture.document().history_position() == steps);

    // ] and [ change the size; the fields follow.
    auto* size =
        fixture.tools->options_bar()->findChild<QDoubleSpinBox*>(QStringLiteral("brush_size"));
    REQUIRE(size != nullptr);
    CHECK(fixture.paint->larger_action()->shortcut() == QKeySequence(Qt::Key_BracketRight));
    CHECK(fixture.paint->smaller_action()->shortcut() == QKeySequence(Qt::Key_BracketLeft));
    fixture.paint->larger_action()->trigger();
    CHECK(fixture.paint->brush().diameter == 20.0);
    CHECK(size->value() == 20.0);
    fixture.paint->smaller_action()->trigger();
    CHECK(fixture.paint->brush().diameter == 16.0);
    size->setValue(7000.0);
    CHECK(fixture.paint->brush().diameter == starbench::largest_brush_diameter);
    auto* hardness =
        fixture.tools->options_bar()->findChild<QSpinBox*>(QStringLiteral("brush_hardness"));
    REQUIRE(hardness != nullptr);
    hardness->setValue(25);
    CHECK(fixture.paint->brush().hardness == 0.25);
    fixture.paint->set_brush(Brush{.diameter = 16.0, .hardness = 1.0, .opacity = 1.0, .flow = 1.0});

    // A stroke released while the one before is computed waits for it.
    expected = fixture.document();
    const std::vector<ShapePoint> first =
        draw(fixture, {QPointF(100.0, 400.0), QPointF(300.0, 420.0), QPointF(500.0, 380.0)});
    release(view, QPointF(500.0, 380.0));
    REQUIRE(session.busy());
    const std::vector<ShapePoint> second =
        draw(fixture, {QPointF(120.0, 300.0), QPointF(320.0, 500.0), QPointF(450.0, 520.0)});
    release(view, QPointF(450.0, 520.0));
    CHECK(fixture.tool->waiting() == 2);
    auto* activity = fixture.window.findChild<starbench::app::StepActivity*>();
    REQUIRE(activity != nullptr);
    bool next_shown = false;
    QObject::connect(
        &session, &ImageSession::step_finished, &session,
        [&] { next_shown = session.busy() && activity->shown_session() == &session; },
        Qt::SingleShotConnection);
    fixture.wait();
    CHECK(next_shown);
    CHECK(activity->shown_session() == nullptr);
    CHECK(fixture.document().history_position() == steps + 2);
    const std::vector<double> paint = fixture.paint->paint_for(expected);
    REQUIRE(expected.paint_stroke(BrushStroke{first, fixture.paint->brush()}, paint,
                                  Target{layer, TargetPart::pixels}));
    REQUIRE(expected.paint_stroke(BrushStroke{second, fixture.paint->brush()}, paint,
                                  Target{layer, TargetPart::pixels}));
    CHECK(identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));

    // With the pointer, the left button pans and paints nothing.
    fixture.tools->action(SelectionTool::pointer)->trigger();
    steps = fixture.document().history_position();
    origin = view.origin();
    press(view, QPointF(300.0, 300.0));
    move_to(view, QPointF(200.0, 200.0));
    release(view, QPointF(200.0, 200.0));
    QApplication::processEvents();
    CHECK(view.origin() != origin);
    CHECK(fixture.document().history_position() == steps);
}

TEST_CASE("painting tools: the tool choice and the options in the tool strip",
          "[app][paint][tools]") {
    Fixture fixture("choice");
    SelectionTools& tools = *fixture.tools;
    // The tools in the painting tools' bar, their options in the bar after the tool bars.
    QToolBar& bar = *tools.tool_bar(SelectionTool::brush);
    CHECK(tools.tool_bar(SelectionTool::eraser) == &bar);
    QToolBar& options = *tools.options_bar();
    QMenu* layer_menu = fixture.window.layer_menu();
    QMenu* selection_menu = fixture.window.selection_menu().menu();
    const struct {
        SelectionTool tool;
        const char* name;
        QKeySequence key;
    } entries[] = {
        {SelectionTool::brush, "tool_brush", QKeySequence(Qt::Key_B)},
        {SelectionTool::eraser, "tool_eraser", QKeySequence(Qt::Key_X)},
    };
    auto* feather = options.findChild<QDoubleSpinBox*>(QStringLiteral("tool_feather"));
    auto* size = options.findChild<QDoubleSpinBox*>(QStringLiteral("brush_size"));
    REQUIRE(feather != nullptr);
    REQUIRE(size != nullptr);
    CHECK(feather->isVisible());
    CHECK_FALSE(size->isVisible());
    CHECK_FALSE(fixture.paint->larger_action()->isEnabled());
    for (const auto& entry : entries) {
        CAPTURE(entry.name);
        QAction* action = tools.action(entry.tool);
        REQUIRE(action != nullptr);
        CHECK(action->objectName() == QString::fromLatin1(entry.name));
        CHECK(action->shortcut() == entry.key);
        CHECK(bar.actions().contains(action));
        CHECK(layer_menu->actions().contains(action));
        CHECK_FALSE(selection_menu->actions().contains(action));
        action->trigger();
        QApplication::processEvents();
        CHECK(tools.tool() == entry.tool);
        CHECK(fixture.view().cursor().shape() == Qt::CrossCursor);
        CHECK_FALSE(feather->isVisible());
        CHECK(size->isVisible());
        CHECK(fixture.paint->larger_action()->isEnabled());
    }
    CHECK(layer_menu->actions().contains(fixture.paint->larger_action()));
    CHECK(layer_menu->actions().contains(fixture.paint->smaller_action()));

    // At the width of a small screen every option of the brush is in the strip, not folded
    // into its extension menu, and the line of the strip keeps some room.
    tools.set_tool(SelectionTool::brush);
    QApplication::processEvents();
    CHECK(fixture.window.width() <= 1366);
    for (const char* name : {"brush_size", "brush_hardness", "brush_opacity", "brush_flow",
                             "brush_value_0", "brush_value_1", "brush_value_2", "brush_swatch"}) {
        CAPTURE(name);
        auto* widget = options.findChild<QWidget*>(QString::fromLatin1(name));
        REQUIRE(widget != nullptr);
        CHECK(widget->isVisible());
        const QRect in_bar(widget->mapTo(&options, QPoint(0, 0)), widget->size());
        CHECK(in_bar.right() < options.width());
    }
    const starbench::app::test::HintShown hint =
        starbench::app::test::hint_shown(fixture.window, tools);
    CAPTURE(tools.hint(), hint.fits);
    CHECK(hint.whole());

    // The pointer brings the feather radius back.
    tools.set_tool(SelectionTool::pointer);
    QApplication::processEvents();
    CHECK(feather->isVisible());
    CHECK_FALSE(size->isVisible());
    // The options are kept while the program runs, not in the settings.
    for (const QString& stored : fixture.settings.store.allKeys()) {
        CHECK_FALSE(stored.contains(QStringLiteral("brush"), Qt::CaseInsensitive));
    }
}

namespace {

/// Presses button with Alt at from, moves with it held through the points and releases it at
/// the last one (unless held).
void alt_drag(QWidget& widget, Qt::MouseButton button, QPointF from,
              const std::vector<QPointF>& path, bool hold = false) {
    send(widget, QEvent::MouseButtonPress, from, button, button, Qt::AltModifier);
    for (const QPointF point : path) {
        send(widget, QEvent::MouseMove, point, Qt::NoButton, button, Qt::AltModifier);
    }
    if (!hold) {
        send(widget, QEvent::MouseButtonRelease, path.empty() ? from : path.back(), button,
             Qt::NoButton, Qt::AltModifier);
    }
}

/// Counts the context menu events that reach a widget.
class MenuCounter final : public QObject {
  public:
    int count = 0;

  protected:
    bool eventFilter(QObject* /*watched*/, QEvent* event) override {
        if (event->type() == QEvent::ContextMenu) {
            ++count;
        }
        return false;
    }
};

} // namespace

TEST_CASE("painting tools: Alt+drag changes the size and the hardness", "[app][paint][tools]") {
    Fixture fixture("alt_drag");
    ImageView& view = fixture.view();
    fixture.tools->set_tool(SelectionTool::brush);
    auto* size =
        fixture.tools->options_bar()->findChild<QDoubleSpinBox*>(QStringLiteral("brush_size"));
    auto* hardness =
        fixture.tools->options_bar()->findChild<QSpinBox*>(QStringLiteral("brush_hardness"));
    REQUIRE(size != nullptr);
    REQUIRE(hardness != nullptr);
    const std::size_t steps = fixture.document().history_position();
    const QPointF start(400.0, 300.0);
    const auto set = [&](double diameter, double hard) {
        fixture.paint->set_brush(
            Brush{.diameter = diameter, .hardness = hard, .opacity = 0.9, .flow = 0.8});
    };
    const auto nothing_painted = [&] {
        CHECK_FALSE(fixture.tool->drawing());
        CHECK(fixture.tool->points().empty());
        CHECK(fixture.tool->waiting() == 0);
        CHECK_FALSE(fixture.session().busy());
        CHECK(fixture.document().history_position() == steps);
    };

    // To the right, with either button, at three zooms: the same movement on the screen gives
    // the same change of the diameter on the screen, two pixels per pixel moved, rounded to the
    // tenth of a pixel of the image. The first 8 pixels choose the axis; the hardness stays,
    // although the pointer drifts down.
    const std::function<void()> zooms[] = {
        [&] { view.zoom_actual_pixels(); },
        [&] {
            view.zoom_actual_pixels();
            view.zoom_by(2.0, start);
        },
        [&] { view.zoom_to_fit(); },
    };
    for (const auto& zoom : zooms) {
        zoom();
        QApplication::processEvents();
        const double pixels = view.scale() / view.devicePixelRatioF();
        for (const Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton}) {
            CAPTURE(pixels, static_cast<int>(button));
            set(30.0, 0.5);
            alt_drag(view, button, start, {start + QPointF(5.0, 1.0)}, true);
            CHECK(fixture.tool->adjusting());
            CHECK(fixture.paint->brush().diameter == 30.0);
            CHECK(view.cursor().shape() == Qt::SizeAllCursor);
            for (const QPointF point : {start + QPointF(30.0, 2.0), start + QPointF(50.0, 9.0)}) {
                send(view, QEvent::MouseMove, point, Qt::NoButton, button, Qt::AltModifier);
            }
            CHECK(view.cursor().shape() == Qt::SizeHorCursor);
            const Brush brush = fixture.paint->brush();
            CHECK(std::abs((brush.diameter - 30.0) * pixels - 100.0) <= 0.05 * pixels + 1e-9);
            CHECK(brush.hardness == 0.5);
            CHECK(brush.opacity == 0.9);
            CHECK(brush.flow == 0.8);
            CHECK(size->value() == brush.diameter);
            CHECK(hardness->value() == 50);
            CHECK(fixture.tools->hint().contains(
                QStringLiteral("size %1 px, hardness 50 %").arg(brush.diameter, 0, 'f', 1)));
            // The outline stays where the drag began; the wheel does not zoom meanwhile.
            CHECK(fixture.tool->outline_centre() == std::optional<QPointF>(start));
            const double scale = view.scale();
            wheel(view, start + QPointF(50.0, 9.0), 120);
            CHECK(view.scale() == scale);
            send(view, QEvent::MouseButtonRelease, start + QPointF(50.0, 9.0), button, Qt::NoButton,
                 Qt::AltModifier);
            CHECK_FALSE(fixture.tool->adjusting());
            CHECK(fixture.paint->brush() == brush);
            CHECK(view.cursor().shape() == Qt::CrossCursor);
            CHECK(fixture.tools->hint() == fixture.paint->hint());
            // Afterwards the outline follows the pointer again.
            CHECK(fixture.tool->outline_centre() ==
                  std::optional<QPointF>(start + QPointF(50.0, 9.0)));
            move_to(view, QPointF(222.0, 333.0), Qt::NoButton);
            CHECK(fixture.tool->outline_centre() == std::optional<QPointF>(QPointF(222.0, 333.0)));
            QApplication::processEvents();
            nothing_painted();
        }
    }

    view.zoom_actual_pixels();
    QApplication::processEvents();
    REQUIRE(view.scale() / view.devicePixelRatioF() == 1.0);
    // To the left smaller, down to the smallest size; to the right up to the largest.
    set(80.0, 0.5);
    alt_drag(view, Qt::LeftButton, start, {start + QPointF(-20.0, 0.0)});
    CHECK(fixture.paint->brush().diameter == 40.0);
    alt_drag(view, Qt::RightButton, start, {start + QPointF(-100.0, -4.0)});
    CHECK(fixture.paint->brush().diameter == starbench::smallest_brush_diameter);
    CHECK(size->value() == starbench::smallest_brush_diameter);
    set(4900.0, 0.5);
    alt_drag(view, Qt::LeftButton, start, {start + QPointF(51.0, 0.0)});
    CHECK(fixture.paint->brush().diameter == starbench::largest_brush_diameter);
    CHECK(fixture.paint->brush().hardness == 0.5);

    // Up softer, down harder, 200 pixels for the whole range, within 0 and 1; the size stays
    // although the pointer drifts sideways.
    set(30.0, 0.5);
    alt_drag(view, Qt::LeftButton, start, {start + QPointF(2.0, -40.0)});
    CHECK(fixture.paint->brush().hardness == 0.3);
    CHECK(hardness->value() == 30);
    CHECK(fixture.paint->brush().diameter == 30.0);
    alt_drag(view, Qt::RightButton, start, {start + QPointF(-3.0, 100.0)});
    CHECK(fixture.paint->brush().hardness == 0.8);
    CHECK(hardness->value() == 80);
    alt_drag(view, Qt::RightButton, start, {start + QPointF(0.0, 20.0)}, true);
    CHECK(view.cursor().shape() == Qt::SizeVerCursor);
    send(view, QEvent::MouseButtonRelease, start + QPointF(0.0, 20.0), Qt::RightButton,
         Qt::NoButton);
    CHECK(fixture.paint->brush().hardness == 0.9);
    alt_drag(view, Qt::LeftButton, start, {start + QPointF(0.0, 400.0)});
    CHECK(fixture.paint->brush().hardness == 1.0);
    alt_drag(view, Qt::LeftButton, start, {start + QPointF(10.0, -500.0)});
    CHECK(fixture.paint->brush().hardness == 0.0);
    CHECK(hardness->value() == 0);
    CHECK(fixture.paint->brush().diameter == 30.0);

    // A click with Alt changes nothing and paints nothing, with either button.
    set(30.0, 0.5);
    for (const Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton}) {
        alt_drag(view, button, start, {start + QPointF(3.0, -4.0)});
        alt_drag(view, button, start, {});
        CHECK(fixture.paint->brush().diameter == 30.0);
        CHECK(fixture.paint->brush().hardness == 0.5);
    }
    QApplication::processEvents();
    nothing_painted();

    // Escape puts back the brush from before; the rest of the drag does nothing.
    alt_drag(view, Qt::LeftButton, start, {start + QPointF(60.0, 0.0)}, true);
    CHECK(fixture.paint->brush().diameter == 150.0);
    QKeyEvent escape_override(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escape_override);
    CHECK(escape_override.isAccepted());
    key(view, Qt::Key_Escape);
    CHECK_FALSE(fixture.tool->adjusting());
    CHECK(fixture.paint->brush().diameter == 30.0);
    CHECK(size->value() == 30.0);
    send(view, QEvent::MouseMove, start + QPointF(90.0, 40.0), Qt::NoButton, Qt::LeftButton);
    CHECK(fixture.tool->outline_centre() == std::optional<QPointF>(start + QPointF(90.0, 40.0)));
    send(view, QEvent::MouseButtonRelease, start + QPointF(90.0, 40.0), Qt::LeftButton,
         Qt::NoButton);
    CHECK(fixture.paint->brush().diameter == 30.0);
    CHECK(fixture.paint->brush().hardness == 0.5);
    QApplication::processEvents();
    nothing_painted();

    // While the brush changes the falloff is drawn as a tint inside the outline, also where the
    // brush is hard or fully soft and the inner circle is not drawn.
    QEvent leave(QEvent::Leave);
    for (const double hard : {0.0, 0.5, 1.0}) {
        CAPTURE(hard);
        set(120.0, hard);
        QApplication::sendEvent(&view, &leave);
        REQUIRE(drawn_pixels(view) == 0);
        alt_drag(view, Qt::RightButton, start, {start + QPointF(2.0, 1.0)}, true);
        const QImage shown = view.grab().toImage().convertToFormat(QImage::Format_RGB32);
        const QImage plain = view.converted().convertToFormat(QImage::Format_RGB32);
        // Tinted at the centre, untouched well outside the outline.
        CHECK(shown.pixel(start.toPoint()) != plain.pixel(start.toPoint()));
        const QPoint outside = (start + QPointF(0.0, 80.0)).toPoint();
        CHECK(shown.pixel(outside) == plain.pixel(outside));
        CHECK(drawn_pixels(view) > 5000);
        send(view, QEvent::MouseButtonRelease, start + QPointF(2.0, 1.0), Qt::RightButton,
             Qt::NoButton);
    }
    QApplication::processEvents();
    nothing_painted();
}

TEST_CASE("painting tools: Ctrl+Alt+drag changes the brush as Alt+drag does",
          "[app][paint][tools]") {
    Fixture fixture("ctrl_alt_drag");
    ImageView& view = fixture.view();
    fixture.tools->set_tool(SelectionTool::brush);
    const std::size_t steps = fixture.document().history_position();
    const std::vector<double> values = fixture.paint->values();
    const QPointF start(400.0, 300.0);
    const Brush before{.diameter = 40.0, .hardness = 0.5, .opacity = 0.9, .flow = 0.8};
    const auto drag = [&](Qt::KeyboardModifiers modifiers, Qt::MouseButton button, QPointF to) {
        fixture.paint->set_brush(before);
        send(view, QEvent::MouseButtonPress, start, button, button, modifiers);
        send(view, QEvent::MouseMove, to, Qt::NoButton, button, modifiers);
        send(view, QEvent::MouseButtonRelease, to, button, Qt::NoButton, modifiers);
        return fixture.paint->brush();
    };
    const Qt::KeyboardModifiers both = Qt::ControlModifier | Qt::AltModifier;
    for (const Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton}) {
        // Sideways the size, up and down the hardness, exactly as with Alt alone.
        const Brush wider = drag(both, button, start + QPointF(30.0, 2.0));
        CHECK(wider.diameter > before.diameter);
        CHECK(wider.hardness == before.hardness);
        CHECK(wider.diameter == drag(Qt::AltModifier, button, start + QPointF(30.0, 2.0)).diameter);
        const Brush softer = drag(both, button, start + QPointF(2.0, -40.0));
        CHECK(softer.hardness < before.hardness);
        CHECK(softer.diameter == before.diameter);
        CHECK(softer.hardness ==
              drag(Qt::AltModifier, button, start + QPointF(2.0, -40.0)).hardness);
    }
    // Nothing was painted, and no value was picked from the image.
    CHECK_FALSE(fixture.tool->drawing());
    CHECK(fixture.tool->points().empty());
    CHECK_FALSE(fixture.session().busy());
    CHECK(fixture.document().history_position() == steps);
    CHECK(fixture.paint->values() == values);
}

TEST_CASE("painting tools: keys for the size and the hardness of the brush",
          "[app][paint][tools]") {
    Fixture fixture("brush_keys");
    fixture.tools->set_tool(SelectionTool::brush);
    // The brackets, and the keys at their places on a German keyboard; Shift for the hardness.
    CHECK(fixture.paint->smaller_action()->shortcuts() ==
          QList<QKeySequence>{QKeySequence(Qt::Key_BracketLeft), QKeySequence(Qt::Key_Odiaeresis)});
    CHECK(
        fixture.paint->larger_action()->shortcuts() ==
        QList<QKeySequence>{QKeySequence(Qt::Key_BracketRight), QKeySequence(Qt::Key_NumberSign)});
    CHECK(fixture.paint->softer_action()->shortcuts() ==
          QList<QKeySequence>{QKeySequence(Qt::SHIFT | Qt::Key_BracketLeft),
                              QKeySequence(Qt::SHIFT | Qt::Key_Odiaeresis)});
    CHECK(fixture.paint->harder_action()->shortcuts() ==
          QList<QKeySequence>{QKeySequence(Qt::SHIFT | Qt::Key_BracketRight),
                              QKeySequence(Qt::SHIFT | Qt::Key_NumberSign)});
    auto* hardness =
        fixture.tools->options_bar()->findChild<QSpinBox*>(QStringLiteral("brush_hardness"));
    REQUIRE(hardness != nullptr);
    fixture.paint->set_brush(Brush{.diameter = 16.0, .hardness = 0.6, .opacity = 1.0, .flow = 1.0});
    fixture.paint->softer_action()->trigger();
    CHECK(fixture.paint->brush().hardness == 0.35);
    CHECK(hardness->value() == 35);
    fixture.paint->softer_action()->trigger();
    fixture.paint->softer_action()->trigger();
    CHECK(fixture.paint->brush().hardness == 0.0);
    fixture.paint->harder_action()->trigger();
    CHECK(fixture.paint->brush().hardness == 0.25);
    for (int count = 0; count < 4; ++count) {
        fixture.paint->harder_action()->trigger();
    }
    CHECK(fixture.paint->brush().hardness == 1.0);
    CHECK(fixture.paint->brush().diameter == 16.0);
    // Only with a painting tool.
    fixture.tools->set_tool(SelectionTool::pointer);
    CHECK_FALSE(fixture.paint->softer_action()->isEnabled());
    CHECK_FALSE(fixture.paint->harder_action()->isEnabled());
    fixture.tools->set_tool(SelectionTool::eraser);
    CHECK(fixture.paint->softer_action()->isEnabled());
    CHECK(fixture.paint->harder_action()->isEnabled());
}

TEST_CASE("painting tools: Alt+drag with every painting tool, during a stroke, and menus",
          "[app][paint][tools]") {
    Fixture fixture("alt_drag_tools");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    fixture.run([&] { return session.add_pixel_layer(fixture.owner(), true); });
    const LayerId top = fixture.document().active_layer();
    fixture.run([&] { return session.add_layer_mask(fixture.owner(), top, false); });
    const QPointF start(300.0, 250.0);

    // The brush on pixels and masks, the eraser, the stamp and both healing brushes.
    const struct {
        const char* name;
        SelectionTool tool;
        bool mask;
    } setups[] = {
        {"brush on pixels", SelectionTool::brush, false},
        {"brush on the mask", SelectionTool::brush, true},
        {"eraser", SelectionTool::eraser, false},
        {"clone stamp", SelectionTool::clone_stamp, false},
        {"healing brush", SelectionTool::healing_brush, false},
        {"spot healing brush", SelectionTool::spot_healing_brush, false},
    };
    for (const auto& setup : setups) {
        CAPTURE(setup.name);
        REQUIRE(session.set_active_layer(fixture.owner(), top, setup.mask));
        fixture.tools->set_tool(setup.tool);
        QApplication::processEvents();
        const std::size_t steps = fixture.document().history_position();
        for (const Qt::MouseButton button : {Qt::LeftButton, Qt::RightButton}) {
            fixture.paint->set_brush(
                Brush{.diameter = 20.0, .hardness = 0.5, .opacity = 1.0, .flow = 1.0});
            alt_drag(view, button, start, {start + QPointF(15.0, 0.0)});
            CHECK(fixture.paint->brush().diameter == 50.0);
            CHECK(fixture.paint->brush().hardness == 0.5);
            alt_drag(view, button, start, {start + QPointF(0.0, -50.0)});
            CHECK(fixture.paint->brush().hardness == 0.25);
            CHECK(fixture.paint->brush().diameter == 50.0);
            // A click with Alt neither paints nor sets the clone stamp's source (Ctrl+click
            // does).
            alt_drag(view, button, start, {});
        }
        CHECK_FALSE(fixture.tool->clone_source());
        QApplication::processEvents();
        CHECK_FALSE(fixture.tool->drawing());
        CHECK(fixture.tool->waiting() == 0);
        CHECK_FALSE(session.busy());
        CHECK(fixture.document().history_position() == steps);
    }

    // A press with Alt during a stroke does not disturb it: the stroke goes on and is painted
    // with the brush it began with.
    REQUIRE(session.set_active_layer(fixture.owner(), top, false));
    fixture.tools->set_tool(SelectionTool::brush);
    fixture.paint->set_brush(Brush{.diameter = 20.0, .hardness = 0.5, .opacity = 1.0, .flow = 1.0});
    const Brush brush = fixture.paint->brush();
    Document expected = fixture.document();
    draw(fixture, {QPointF(100.0, 100.0), QPointF(150.0, 120.0)});
    send(view, QEvent::MouseButtonPress, QPointF(150.0, 120.0), Qt::RightButton,
         Qt::LeftButton | Qt::RightButton, Qt::AltModifier);
    CHECK_FALSE(fixture.tool->adjusting());
    send(view, QEvent::MouseMove, QPointF(260.0, 140.0), Qt::NoButton,
         Qt::LeftButton | Qt::RightButton, Qt::AltModifier);
    send(view, QEvent::MouseButtonRelease, QPointF(260.0, 140.0), Qt::RightButton, Qt::LeftButton,
         Qt::AltModifier);
    CHECK(fixture.tool->drawing());
    CHECK(fixture.paint->brush() == brush);
    const std::vector<ShapePoint> points = fixture.tool->points();
    CHECK(points.size() == 3);
    release(view, QPointF(260.0, 140.0));
    fixture.wait();
    REQUIRE(expected.paint_stroke(BrushStroke{points, brush}, fixture.paint->paint_for(expected),
                                  Target{top, TargetPart::pixels}));
    CHECK(identical(*fixture.document().layer(top).pixels(), *expected.layer(top).pixels()));

    // No context menu reaches the window after a drag with Alt and the right button, sent
    // through the window system as a real mouse sends it, nor one that a platform sends after
    // the release; a plain right click still lets its menu through.
    MenuCounter menus;
    fixture.image->installEventFilter(&menus);
    const std::size_t steps = fixture.document().history_position();
    fixture.paint->set_brush(brush);
    // The top-level window gets the events, as from the platform, and makes the context menu
    // event of the right button from them.
    QWindow* window = fixture.window.windowHandle();
    REQUIRE(window != nullptr);
    const auto in_window = [&](QPointF point) {
        return view.mapTo(&fixture.window, point.toPoint());
    };
    const QPoint end = (start + QPointF(40.0, 0.0)).toPoint();
    QTest::mousePress(window, Qt::RightButton, Qt::AltModifier, in_window(start));
    QTest::mouseMove(window, in_window(end));
    QTest::mouseRelease(window, Qt::RightButton, Qt::AltModifier, in_window(end));
    CHECK(fixture.paint->brush().diameter == 100.0);
    CHECK(menus.count == 0);
    // Nor one that a platform sends after the release.
    QContextMenuEvent after(QContextMenuEvent::Mouse, end, view.mapToGlobal(end));
    QApplication::sendEvent(&view, &after);
    CHECK(menus.count == 0);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, in_window(start));
    CHECK(menus.count == 1);
    CHECK(fixture.paint->brush().diameter == 100.0);
    QApplication::processEvents();
    CHECK(fixture.document().history_position() == steps);
    fixture.image->removeEventFilter(&menus);
}
