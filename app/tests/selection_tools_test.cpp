// SPDX-License-Identifier: GPL-3.0-or-later

// The selection tools (selection_tools.h) driven with synthetic mouse and key events in a real
// main window: rectangles at several zoom levels and scroll positions, the outline where the
// shape is, ellipses with Shift and Ctrl, the combinations chosen by the modifiers held at the
// start, the lasso and the polygon lasso, cancelling, a click that clears, panning and zooming
// while a shape is drawn, undo and redo, the tool choice and the feather radius. Every selection
// is compared with the engine's (Document::select_shape) for the expected image coordinates.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QTransform>
#include <QWheelEvent>

#include <cmath>
#include <filesystem>
#include <vector>

using starbench::Document;
using starbench::Image;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::ShapePoint;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::SelectionTool;
using starbench::app::SelectionTools;
using starbench::app::ShapeTool;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

constexpr std::size_t image_width = 1600;
constexpr std::size_t image_height = 1000;

/// A main window with one image open and the selection tools.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_selection_tools_") + name)),
          settings(QStringLiteral("selection-tools-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(starbench::app::test::linear_image(image_width, image_height, 1, 3),
                              directory / "field.fits");
        window.open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        tools = &window.selection_menu().tools();
        tool = image->view().findChild<ShapeTool*>();
        REQUIRE(tool != nullptr);
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }

    /// Waits until the step that the tool started has finished.
    void wait() const {
        REQUIRE(wait_until([&] { return !session().busy(); }));
    }

    [[nodiscard]] QPointF image_point(QPointF widget) const {
        return view().image_point_at(widget);
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* image = nullptr;
    SelectionTools* tools = nullptr;
    ShapeTool* tool = nullptr;
};

void send(QWidget& widget, QEvent::Type type, QPointF position, Qt::MouseButton button,
          Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = {}) {
    QMouseEvent event(type, position, widget.mapToGlobal(position), button, buttons, modifiers);
    QApplication::sendEvent(&widget, &event);
}

void press(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    send(widget, QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton, modifiers);
}

void move_to(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {},
             Qt::MouseButtons buttons = Qt::LeftButton) {
    send(widget, QEvent::MouseMove, position, Qt::NoButton, buttons, modifiers);
}

void release(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    send(widget, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton, modifiers);
}

void click(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    press(widget, position, modifiers);
    release(widget, position, modifiers);
}

/// A drag from one point to another in four moves, with the modifiers at the start and during.
void drag(QWidget& widget, QPointF from, QPointF to, Qt::KeyboardModifiers at_start = {},
          Qt::KeyboardModifiers during = {}) {
    press(widget, from, at_start);
    for (int i = 1; i <= 4; ++i) {
        move_to(widget, from + (to - from) * (i / 4.0), during);
    }
    release(widget, to, during);
}

void key(QWidget& widget, int code, QEvent::Type type = QEvent::KeyPress,
         Qt::KeyboardModifiers modifiers = {}) {
    QKeyEvent event(type, code, modifiers);
    QApplication::sendEvent(&widget, &event);
}

void wheel(QWidget& widget, QPointF position, int delta) {
    QWheelEvent event(position, widget.mapToGlobal(position), QPoint(), QPoint(0, delta),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&widget, &event);
}

/// The selection the engine makes for the shape on an image of the test's size.
Image engine_selection(const SelectionShape& shape, double feather = 0.0) {
    Document document(Image(image_width, image_height, 1));
    document.select_shape(shape, feather, SelectionCombination::replace);
    return *document.selection()->image();
}

SelectionShape rectangle(QPointF a, QPointF b) {
    return SelectionShape::rectangle(a.x(), a.y(), b.x(), b.y());
}

SelectionShape centred_ellipse(QPointF centre, QPointF corner) {
    const QPointF opposite = 2.0 * centre - corner;
    return SelectionShape::ellipse(opposite.x(), opposite.y(), corner.x(), corner.y());
}

ShapePoint shape_point(QPointF point) { return ShapePoint{point.x(), point.y()}; }

bool same_shape(const SelectionShape& a, const SelectionShape& b) {
    if (a.kind != b.kind || a.points.size() != b.points.size() ||
        std::abs(a.rotation - b.rotation) > 1e-9) {
        return false;
    }
    for (std::size_t i = 0; i < a.points.size(); ++i) {
        if (std::abs(a.points[i].x - b.points[i].x) > 1e-9 ||
            std::abs(a.points[i].y - b.points[i].y) > 1e-9) {
            return false;
        }
    }
    return true;
}

/// Whether the outline drawn over the view lies on the rectangle's border (in widget
/// coordinates): the pixels where the shown view differs from the converted image are all within
/// two pixels of the border, and there are many of them.
bool outline_on(ImageView& view, QRectF rect) {
    const QImage shown = view.grab().toImage().convertToFormat(QImage::Format_RGB32);
    const QImage plain = view.converted().convertToFormat(QImage::Format_RGB32);
    if (shown.size() != plain.size()) {
        return false;
    }
    int on_border = 0;
    // The selection's mark at the bottom left is left out.
    for (int y = 0; y < shown.height() - 40; ++y) {
        for (int x = 0; x < shown.width(); ++x) {
            if (shown.pixel(x, y) == plain.pixel(x, y)) {
                continue;
            }
            const QPointF p(x + 0.5, y + 0.5);
            const bool near_x =
                std::abs(p.x() - rect.left()) <= 2.0 || std::abs(p.x() - rect.right()) <= 2.0;
            const bool near_y =
                std::abs(p.y() - rect.top()) <= 2.0 || std::abs(p.y() - rect.bottom()) <= 2.0;
            const bool within_x = p.x() >= rect.left() - 2.0 && p.x() <= rect.right() + 2.0;
            const bool within_y = p.y() >= rect.top() - 2.0 && p.y() <= rect.bottom() + 2.0;
            if (!((near_x && within_y) || (near_y && within_x))) {
                return false;
            }
            ++on_border;
        }
    }
    return on_border >= static_cast<int>(rect.width() + rect.height());
}

} // namespace

TEST_CASE("selection tools: a rectangle at several zoom levels and scroll positions",
          "[app][selection][tools]") {
    Fixture fixture("rectangle");
    ImageView& view = fixture.view();
    fixture.tools->set_tool(SelectionTool::rectangle);
    CHECK(view.cursor().shape() == Qt::BitmapCursor);

    const struct {
        const char* name;
        std::function<void()> place;
        bool outside = false;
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
        {"zoomed out",
         [&] {
             view.zoom_to_fit();
             view.zoom_by(0.8, QPointF(view.width() / 2.0, view.height() / 2.0));
         }},
        {"7x at the corner",
         [&] {
             view.zoom_actual_pixels();
             view.zoom_by(7.0, QPointF(0.0, 0.0));
             view.center_on(QPointF(1590.0, 990.0));
         }},
        {"fit, partly outside the image", [&] { view.zoom_to_fit(); }, true},
    };
    for (const auto& placement : placements) {
        CAPTURE(placement.name);
        placement.place();
        QApplication::processEvents();
        // Beyond the image the shape is clipped.
        const QPointF from = placement.outside ? view.widget_point_of(QPointF(1450.25, 850.5))
                                               : QPointF(100.5, 80.25);
        const QPointF to = placement.outside ? view.widget_point_of(QPointF(1700.0, 1100.0))
                                             : QPointF(310.75, 260.5);
        // The image coordinates under the pointer follow the view's placement.
        const QPointF expected_from =
            view.origin() + from * view.devicePixelRatioF() / view.scale();
        CHECK(std::abs(fixture.image_point(from).x() - expected_from.x()) < 1e-9);
        CHECK(std::abs(fixture.image_point(from).y() - expected_from.y()) < 1e-9);
        const SelectionShape expected =
            rectangle(fixture.image_point(from), fixture.image_point(to));

        press(view, from);
        for (int i = 1; i <= 4; ++i) {
            move_to(view, from + (to - from) * (i / 4.0));
        }
        // The shape in progress, and its outline where the pointer drew it.
        REQUIRE(fixture.tool->drawing());
        REQUIRE(fixture.tool->shape().has_value());
        CHECK(same_shape(*fixture.tool->shape(), expected));
        if (!placement.outside) {
            CHECK(outline_on(view, QRectF(from, to)));
        }
        CHECK(fixture.tools->hint().contains(QStringLiteral("New selection")));
        release(view, to);
        CHECK_FALSE(fixture.tool->drawing());
        fixture.wait();

        REQUIRE(fixture.session().document().selection().has_value());
        CHECK(identical(*fixture.session().document().selection()->image(),
                        engine_selection(expected)));
        CHECK(fixture.session().document().history().back().description == "Rectangle selection");
        CHECK(fixture.session().document().history().back().kind ==
              starbench::StepKind::set_selection);
    }
}

TEST_CASE("selection tools: Shift and Ctrl while dragging, and the combinations at the start",
          "[app][selection][tools]") {
    Fixture fixture("modifiers");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.center_on(QPointF(800.0, 500.0));
    QApplication::processEvents();
    fixture.tools->set_tool(SelectionTool::ellipse);
    Document engine(Image(image_width, image_height, 1));
    const auto& document = [&]() -> const Document& { return fixture.session().document(); };
    const auto same_as_engine = [&] {
        REQUIRE(document().selection().has_value());
        CHECK(identical(*document().selection()->image(), *engine.selection()->image()));
        CHECK(document().selection()->inverted() == engine.selection()->inverted());
        CHECK(document().history().back().description == engine.history().back().description);
    };
    const Qt::KeyboardModifiers none;
    const Qt::KeyboardModifiers shift = Qt::ShiftModifier;
    const Qt::KeyboardModifiers control = Qt::ControlModifier;

    // The toolbar explains the cursor signs before the user starts a selection.
    for (auto tool : {SelectionTool::rectangle, SelectionTool::ellipse, SelectionTool::lasso,
                      SelectionTool::polygon, SelectionTool::wand}) {
        const auto tip = fixture.tools->action(tool)->toolTip();
        CHECK(tip.contains(QStringLiteral("Shift to add (+)")));
        CHECK(tip.contains(QStringLiteral("Ctrl to subtract (−)")));
        CHECK(tip.contains(QStringLiteral("Shift+Ctrl to intersect (×)")));
    }

    // Hovering with modifiers says what a new shape would do.
    move_to(view, QPointF(50, 50), shift, Qt::NoButton);
    CHECK(fixture.tool->combination() == SelectionCombination::add);
    CHECK(fixture.tools->hint().startsWith(QStringLiteral("Add to the selection")));
    move_to(view, QPointF(50, 50), control, Qt::NoButton);
    CHECK(fixture.tool->combination() == SelectionCombination::subtract);
    move_to(view, QPointF(50, 50), shift | control, Qt::NoButton);
    CHECK(fixture.tool->combination() == SelectionCombination::intersect);
    CHECK(fixture.tools->hint().startsWith(QStringLiteral("Intersect with the selection")));
    CHECK(view.cursor().shape() == Qt::BitmapCursor);
    move_to(view, QPointF(50, 50), none, Qt::NoButton);
    CHECK(fixture.tool->combination() == SelectionCombination::replace);

    // The press stays at the centre as the pointer crosses it, and on release.
    QPointF from(200.0, 150.0);
    QPointF to(330.0, 220.0);
    QPointF a = fixture.image_point(from);
    QPointF b = fixture.image_point(to);
    press(view, from);
    for (const QPointF point : {QPointF(120.0, 100.0), to}) {
        move_to(view, point);
        REQUIRE(fixture.tool->shape().has_value());
        CHECK(same_shape(*fixture.tool->shape(), centred_ellipse(a, fixture.image_point(point))));
    }
    release(view, to);
    fixture.wait();
    engine.select_shape(centred_ellipse(a, b), 0.0, SelectionCombination::replace);
    same_as_engine();

    // Shift pressed during the drag: a circle, replacing.
    double side = std::max(std::abs(b.x() - a.x()), std::abs(b.y() - a.y()));
    drag(view, from, to, none, shift);
    fixture.wait();
    engine.select_shape(centred_ellipse(a, a + QPointF(side, side)), 0.0,
                        SelectionCombination::replace);
    same_as_engine();
    CHECK(document().history().back().description == "Ellipse selection");

    // Shift held from the start: adds, and is no circle.
    from = QPointF(400.0, 120.0);
    to = QPointF(520.0, 160.0);
    a = fixture.image_point(from);
    b = fixture.image_point(to);
    drag(view, from, to, shift, shift);
    fixture.wait();
    engine.select_shape(centred_ellipse(a, b), 0.0, SelectionCombination::add);
    same_as_engine();
    CHECK(document().history().back().description == "Add an ellipse to the selection");

    // Shift from the start, released and pressed again: adds a circle.
    from = QPointF(150.0, 300.0);
    to = QPointF(100.0, 380.0);
    a = fixture.image_point(from);
    b = fixture.image_point(to);
    side = std::max(std::abs(b.x() - a.x()), std::abs(b.y() - a.y()));
    press(view, from, shift);
    move_to(view, QPointF(130.0, 330.0), none);
    move_to(view, to, shift);
    release(view, to, shift);
    fixture.wait();
    engine.select_shape(centred_ellipse(a, a + QPointF(-side, side)), 0.0,
                        SelectionCombination::add);
    same_as_engine();

    // Ctrl from the start subtracts. Pressing it again moves the centre.
    from = QPointF(260.0, 200.0);
    to = QPointF(300.0, 230.0);
    a = fixture.image_point(from);
    b = fixture.image_point(to);
    press(view, from, control);
    const QPointF middle(280.0, 210.0);
    move_to(view, middle, none);
    move_to(view, to, control);
    a += b - fixture.image_point(middle);
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), centred_ellipse(a, b)));
    REQUIRE(fixture.tool->drawing());
    CHECK(fixture.tools->hint().contains(QStringLiteral("from the centre")));
    release(view, to, control);
    fixture.wait();
    engine.select_shape(centred_ellipse(a, b), 0.0, SelectionCombination::subtract);
    same_as_engine();
    CHECK(document().history().back().description == "Subtract an ellipse from the selection");

    // C makes the first point the centre. Shift at the start still adds the rectangle,
    // and Shift+Ctrl at the start intersects.
    fixture.tools->set_tool(SelectionTool::rectangle);
    from = QPointF(300.0, 250.0);
    to = QPointF(340.0, 330.0);
    a = fixture.image_point(from);
    b = fixture.image_point(to);
    side = std::max(std::abs(b.x() - a.x()), std::abs(b.y() - a.y()));
    press(view, from, shift);
    move_to(view, to, shift);
    key(view, Qt::Key_C, QEvent::KeyPress, shift);
    release(view, to, shift);
    fixture.wait();
    engine.select_shape(rectangle(a - (b - a), b), 0.0, SelectionCombination::add);
    same_as_engine();
    drag(view, QPointF(100.0, 100.0), QPointF(400.0, 300.0), shift | control, shift | control);
    fixture.wait();
    engine.select_shape(rectangle(fixture.image_point(QPointF(100.0, 100.0)),
                                  fixture.image_point(QPointF(400.0, 300.0))),
                        0.0, SelectionCombination::intersect);
    same_as_engine();
    CHECK(document().history().back().description == "Intersect the selection with a rectangle");
    press(view, from);
    key(view, Qt::Key_C);
    move_to(view, to, shift);
    release(view, to, shift);
    fixture.wait();
    engine.select_shape(rectangle(a - QPointF(side, side), a + QPointF(side, side)), 0.0,
                        SelectionCombination::replace);
    same_as_engine();
}

TEST_CASE("selection tools: a rectangle rotates about its centre, moves and resizes in one drag",
          "[app][selection][tools]") {
    Fixture fixture("turn_rectangle");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.center_on(QPointF(800, 500));
    fixture.tools->set_tool(SelectionTool::rectangle);
    const QPointF centre(view.rect().center());
    const QPointF half(60, 25);
    const QPointF start = centre - half;
    const QPointF corner = centre + half;
    const QPointF turned = centre + QPointF(-25, 60);
    const QPointF shift(22, -15);
    press(view, start);
    move_to(view, corner);
    key(view, Qt::Key_Alt);
    auto expected = rectangle(fixture.image_point(start), fixture.image_point(corner));
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), expected));
    move_to(view, turned, Qt::AltModifier);
    expected.rotation = 90;
    CHECK(same_shape(*fixture.tool->shape(), expected));
    key(view, Qt::Key_Alt, QEvent::KeyRelease);
    key(view, Qt::Key_Control);
    CHECK(view.cursor().shape() == Qt::SizeAllCursor);
    move_to(view, turned + shift, Qt::ControlModifier);
    expected = rectangle(fixture.image_point(start + shift), fixture.image_point(corner + shift));
    expected.rotation = 90;
    CHECK(same_shape(*fixture.tool->shape(), expected));
    key(view, Qt::Key_Control, QEvent::KeyRelease);
    CHECK(same_shape(*fixture.tool->shape(), expected));

    // The local width increases by 16 and the height by 6. The centre moves by half
    // the drag in image axes so the opposite corner remains stationary.
    const QPointF end = turned + shift + QPointF(-6, 16);
    const QPointF middle = centre + shift + QPointF(-3, 8);
    move_to(view, end);
    expected = rectangle(fixture.image_point(middle - QPointF(68, 28)),
                         fixture.image_point(middle + QPointF(68, 28)));
    expected.rotation = 90;
    CHECK(same_shape(*fixture.tool->shape(), expected));
    // Changing the origin and back leaves a rotated box in place.
    key(view, Qt::Key_C);
    key(view, Qt::Key_C);
    CHECK(same_shape(*fixture.tool->shape(), expected));
    release(view, end);
    fixture.wait();
    const auto& document = fixture.session().document();
    REQUIRE(document.selection());
    CHECK(identical(*document.selection()->image(), engine_selection(expected)));
    REQUIRE(document.history().size() == 1);
    CHECK(document.history().back().description == "Rectangle selection (90°)");
    fixture.window.undo_action()->trigger();
    fixture.wait();
    CHECK_FALSE(document.selection());
}

TEST_CASE("selection tools: a centred rectangle snaps, moves and cancels without a step",
          "[app][selection][tools]") {
    Fixture fixture("centre_rectangle");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.zoom_by(2.0, QPointF(0, 0));
    fixture.tools->set_tool(SelectionTool::rectangle);
    const QPointF centre(view.rect().center());
    const QPointF corner = centre - QPointF(54, 18);
    const QPointF turned = centre + QTransform().rotate(-32).map(corner - centre);
    press(view, centre);
    key(view, Qt::Key_C);
    move_to(view, corner);
    move_to(view, turned, Qt::AltModifier | Qt::ShiftModifier);
    auto expected =
        rectangle(fixture.image_point(2.0 * centre - corner), fixture.image_point(corner));
    expected.rotation = -30;
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), expected));
    const QPointF shift(12, -16);
    move_to(view, turned + shift, Qt::ControlModifier);
    expected = rectangle(fixture.image_point(2.0 * centre - corner + shift),
                         fixture.image_point(corner + shift));
    expected.rotation = -30;
    CHECK(same_shape(*fixture.tool->shape(), expected));
    key(view, Qt::Key_Escape);
    release(view, turned + shift);
    CHECK_FALSE(fixture.tool->drawing());
    CHECK(fixture.session().document().history().empty());
    // Each new rectangle starts from a corner again.
    drag(view, centre, corner);
    fixture.wait();
    REQUIRE(fixture.session().document().selection());
    CHECK(identical(
        *fixture.session().document().selection()->image(),
        engine_selection(rectangle(fixture.image_point(centre), fixture.image_point(corner)))));
}

TEST_CASE("selection tools: C switches an ellipse between centre and corner for one drag",
          "[app][selection][tools]") {
    Fixture fixture("ellipse_origin");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    fixture.tools->set_tool(SelectionTool::ellipse);
    const QPointF start(view.rect().center());
    const QPointF end = start + QPointF(-80, 36);
    const QPointF a = fixture.image_point(start);
    const QPointF b = fixture.image_point(end);
    const auto centred = centred_ellipse(a, b);
    const auto corner = SelectionShape::ellipse(a.x(), a.y(), b.x(), b.y());

    press(view, start);
    move_to(view, end);
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), centred));
    key(view, Qt::Key_C);
    CHECK(same_shape(*fixture.tool->shape(), corner));
    CHECK(fixture.tools->hint().contains(QStringLiteral("from a corner")));
    key(view, Qt::Key_C);
    CHECK(same_shape(*fixture.tool->shape(), centred));
    key(view, Qt::Key_C);
    release(view, end);
    fixture.wait();
    const auto& document = fixture.session().document();
    REQUIRE(document.selection());
    CHECK(identical(*document.selection()->image(), engine_selection(corner)));
    CHECK(document.history().size() == 1);

    press(view, start);
    move_to(view, end);
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), centred));
    key(view, Qt::Key_Escape);
    release(view, end);
}

TEST_CASE("selection tools: Alt switches between resizing and rotating during one drag",
          "[app][selection][tools]") {
    Fixture fixture("turn");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.center_on(QPointF(800, 500));
    fixture.tools->set_tool(SelectionTool::ellipse);
    const QPointF centre(view.rect().center());
    const QPointF corner = centre + QPointF(65, 26);
    const QPointF turned = centre + QPointF(-26, 65);
    const QPointF resized = turned + QPointF(-4, 10);
    auto expected = centred_ellipse(fixture.image_point(centre), fixture.image_point(corner));
    press(view, centre);
    move_to(view, corner);
    key(view, Qt::Key_Alt);
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), expected));
    move_to(view, turned, Qt::AltModifier);
    expected.rotation = 90;
    CHECK(same_shape(*fixture.tool->shape(), expected));
    key(view, Qt::Key_Alt, QEvent::KeyRelease);
    CHECK(same_shape(*fixture.tool->shape(), expected));
    // Switching the origin keeps the rotated corner under the pointer.
    key(view, Qt::Key_C);
    const QPointF midpoint = fixture.image_point((centre + turned) / 2.0);
    const QPointF half = (fixture.image_point(corner) - fixture.image_point(centre)) / 2.0;
    const QPointF first = midpoint - half;
    const QPointF second = midpoint + half;
    CHECK(same_shape(*fixture.tool->shape(),
                     SelectionShape::ellipse(first.x(), first.y(), second.x(), second.y(), 90)));
    key(view, Qt::Key_C);
    CHECK(same_shape(*fixture.tool->shape(), expected));
    move_to(view, resized);
    expected =
        centred_ellipse(fixture.image_point(centre), fixture.image_point(centre + QPointF(75, 30)));
    expected.rotation = 90;
    CHECK(same_shape(*fixture.tool->shape(), expected));
    CHECK_FALSE(fixture.session().document().selection());
    release(view, resized);
    fixture.wait();
    REQUIRE(fixture.session().document().selection());
    CHECK(
        identical(*fixture.session().document().selection()->image(), engine_selection(expected)));
    CHECK(fixture.session().document().history().size() == 1);
    CHECK_FALSE(fixture.tool->drawing());
    CHECK_FALSE(fixture.tool->shape());
}

TEST_CASE("selection tools: releasing Alt after snapping keeps the ellipse at the image edge",
          "[app][selection][tools]") {
    Fixture fixture("snap");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    fixture.tools->set_tool(SelectionTool::ellipse);
    const QPointF centre(view.width() / 2.0, 15);
    const QPointF corner = centre + QPointF(58, 24);
    const QPointF turned = centre + QTransform().rotate(-28).map(corner - centre);
    press(view, centre);
    move_to(view, corner);
    move_to(view, turned, Qt::AltModifier | Qt::ShiftModifier);
    auto expected = centred_ellipse(fixture.image_point(centre), fixture.image_point(corner));
    expected.rotation = -30;
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), expected));
    key(view, Qt::Key_Alt, QEvent::KeyRelease, Qt::ShiftModifier);
    CHECK(same_shape(*fixture.tool->shape(), expected));
    release(view, turned, Qt::ShiftModifier);
    fixture.wait();
    REQUIRE(fixture.session().document().selection());
    CHECK(
        identical(*fixture.session().document().selection()->image(), engine_selection(expected)));
}

TEST_CASE("selection tools: Ctrl moves a turned ellipse without changing its axes",
          "[app][selection][tools]") {
    Fixture fixture("centre");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.zoom_by(2.0, QPointF(0, 0));
    view.center_on(QPointF(800, 500));
    fixture.tools->set_tool(SelectionTool::ellipse);
    fixture.tools->set_feather(1.5);
    const QPointF centre(view.rect().center());
    const QPointF corner = centre + QPointF(80, 24);
    const QPointF turned = centre + QTransform().rotate(43).map(corner - centre);
    const QPointF shift(-32, 18);
    press(view, centre);
    move_to(view, corner);
    move_to(view, turned, Qt::AltModifier | Qt::ShiftModifier);
    key(view, Qt::Key_Alt, QEvent::KeyRelease, Qt::ShiftModifier);
    key(view, Qt::Key_Shift, QEvent::KeyRelease);
    key(view, Qt::Key_Control);
    CHECK(view.cursor().shape() == Qt::SizeAllCursor);
    move_to(view, turned + shift, Qt::ControlModifier);
    auto expected =
        centred_ellipse(fixture.image_point(centre + shift), fixture.image_point(corner + shift));
    expected.rotation = 45;
    REQUIRE(fixture.tool->shape());
    CHECK(same_shape(*fixture.tool->shape(), expected));
    key(view, Qt::Key_Control, QEvent::KeyRelease);
    CHECK(same_shape(*fixture.tool->shape(), expected));
    release(view, turned + shift);
    fixture.wait();
    REQUIRE(fixture.session().document().selection());
    CHECK(identical(*fixture.session().document().selection()->image(),
                    engine_selection(expected, 1.5)));
    CHECK(fixture.session().document().history().size() == 1);

    // Cancelling a second drag leaves the applied selection alone.
    const auto original = fixture.session().document().selection()->image();
    press(view, centre);
    move_to(view, corner);
    move_to(view, corner + shift, Qt::ControlModifier);
    key(view, Qt::Key_Escape);
    release(view, corner + shift);
    CHECK_FALSE(fixture.tool->drawing());
    CHECK(fixture.session().document().selection()->image() == original);
    fixture.window.undo_action()->trigger();
    fixture.wait();
    CHECK_FALSE(fixture.session().document().selection());
}

TEST_CASE("selection tools: the lasso and the polygon lasso", "[app][selection][tools]") {
    Fixture fixture("lasso");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.zoom_by(2.0, QPointF(0.0, 0.0));
    view.center_on(QPointF(600.0, 400.0));
    QApplication::processEvents();

    // A freehand line: every point of the pointer that moved far enough, closed on release.
    fixture.tools->set_tool(SelectionTool::lasso);
    std::vector<QPointF> line;
    for (int i = 0; i <= 60; ++i) {
        const double angle = 2.0 * 3.14159265358979 * i / 60.0 * 0.95;
        line.emplace_back(300.0 + 120.0 * std::cos(angle) + 0.25 * (i % 3),
                          250.0 + 90.0 * std::sin(angle));
    }
    std::vector<ShapePoint> expected;
    press(view, line.front());
    expected.push_back(shape_point(fixture.image_point(line.front())));
    for (std::size_t i = 1; i < line.size(); ++i) {
        move_to(view, line[i]);
        expected.push_back(shape_point(fixture.image_point(line[i])));
    }
    REQUIRE(fixture.tool->shape().has_value());
    CHECK(same_shape(*fixture.tool->shape(), SelectionShape::lasso(expected)));
    release(view, line.back());
    fixture.wait();
    CHECK(identical(*fixture.session().document().selection()->image(),
                    engine_selection(SelectionShape::lasso(expected))));
    CHECK(fixture.session().document().history().back().description == "Lasso selection");

    // The polygon lasso: corners by clicks, Backspace takes back the last, a double-click
    // closes (Qt sends a press, a release, a press, a double-click and a release).
    fixture.tools->set_tool(SelectionTool::polygon);
    const QPointF p1(100.0, 100.0);
    const QPointF p2(400.0, 120.0);
    const QPointF wrong(390.0, 400.0);
    const QPointF p3(420.0, 360.0);
    const QPointF p4(150.0, 330.0);
    click(view, p1);
    click(view, p2);
    click(view, wrong);
    REQUIRE(fixture.tool->shape().has_value());
    CHECK(fixture.tool->shape()->points.size() == 3);
    key(view, Qt::Key_Backspace);
    CHECK(fixture.tool->shape()->points.size() == 2);
    click(view, p3);
    move_to(view, p4, {}, Qt::NoButton);
    CHECK(fixture.tools->hint().contains(QStringLiteral("3 corner")));
    press(view, p4);
    release(view, p4);
    press(view, p4);
    send(view, QEvent::MouseButtonDblClick, p4, Qt::LeftButton, Qt::LeftButton);
    release(view, p4);
    CHECK_FALSE(fixture.tool->drawing());
    fixture.wait();
    const SelectionShape polygon = SelectionShape::polygon(
        {shape_point(fixture.image_point(p1)), shape_point(fixture.image_point(p2)),
         shape_point(fixture.image_point(p3)), shape_point(fixture.image_point(p4))});
    CHECK(identical(*fixture.session().document().selection()->image(), engine_selection(polygon)));
    CHECK(fixture.session().document().history().back().description == "Polygon selection");

    // Closed by a click on the first corner, added with Shift held at the first click.
    Document engine(Image(image_width, image_height, 1));
    engine.select_shape(polygon, 0.0, SelectionCombination::replace);
    click(view, QPointF(500.0, 50.0), Qt::ShiftModifier);
    click(view, QPointF(600.0, 60.0));
    click(view, QPointF(560.0, 200.0));
    click(view, QPointF(501.5, 51.0));
    CHECK_FALSE(fixture.tool->drawing());
    fixture.wait();
    engine.select_shape(SelectionShape::polygon({shape_point(fixture.image_point({500.0, 50.0})),
                                                 shape_point(fixture.image_point({600.0, 60.0})),
                                                 shape_point(fixture.image_point({560.0, 200.0}))}),
                        0.0, SelectionCombination::add);
    CHECK(identical(*fixture.session().document().selection()->image(),
                    *engine.selection()->image()));

    // Closed by Enter.
    click(view, QPointF(50.0, 300.0), Qt::ControlModifier);
    click(view, QPointF(250.0, 280.0));
    click(view, QPointF(200.0, 450.0));
    key(view, Qt::Key_Return);
    CHECK_FALSE(fixture.tool->drawing());
    fixture.wait();
    engine.select_shape(SelectionShape::polygon({shape_point(fixture.image_point({50.0, 300.0})),
                                                 shape_point(fixture.image_point({250.0, 280.0})),
                                                 shape_point(fixture.image_point({200.0, 450.0}))}),
                        0.0, SelectionCombination::subtract);
    CHECK(identical(*fixture.session().document().selection()->image(),
                    *engine.selection()->image()));
    CHECK(fixture.session().document().selection()->inverted() == engine.selection()->inverted());
}

TEST_CASE("selection tools: cancelling, a click that clears, and undo and redo",
          "[app][selection][tools]") {
    Fixture fixture("cancel");
    ImageView& view = fixture.view();
    const auto steps = [&] { return fixture.session().document().history().size(); };
    fixture.tools->set_tool(SelectionTool::rectangle);

    // Escape during a drag: no step, and the release afterwards makes none either.
    press(view, QPointF(100.0, 100.0));
    move_to(view, QPointF(200.0, 180.0));
    REQUIRE(fixture.tool->drawing());
    key(view, Qt::Key_Escape);
    CHECK_FALSE(fixture.tool->drawing());
    release(view, QPointF(200.0, 180.0));
    QApplication::processEvents();
    CHECK_FALSE(fixture.session().busy());
    CHECK(steps() == 0);

    // Escape in a polygon, and a change of the tool, cancel it.
    fixture.tools->set_tool(SelectionTool::polygon);
    click(view, QPointF(100.0, 100.0));
    click(view, QPointF(200.0, 100.0));
    key(view, Qt::Key_Escape);
    CHECK_FALSE(fixture.tool->drawing());
    click(view, QPointF(100.0, 100.0));
    click(view, QPointF(200.0, 100.0));
    fixture.tools->action(SelectionTool::ellipse)->trigger();
    CHECK(fixture.tools->tool() == SelectionTool::ellipse);
    CHECK_FALSE(fixture.tool->drawing());
    CHECK(steps() == 0);

    // A tiny drag is a click: without a selection nothing happens.
    drag(view, QPointF(300.0, 300.0), QPointF(301.0, 301.0));
    QApplication::processEvents();
    CHECK_FALSE(fixture.session().busy());
    CHECK(steps() == 0);

    drag(view, QPointF(100.0, 100.0), QPointF(300.0, 250.0));
    fixture.wait();
    REQUIRE(steps() == 1);
    const Image made = *fixture.session().document().selection()->image();
    // A click with Shift keeps the selection; a click without clears it.
    click(view, QPointF(500.0, 400.0), Qt::ShiftModifier);
    QApplication::processEvents();
    CHECK(steps() == 1);
    click(view, QPointF(500.0, 400.0));
    fixture.wait();
    REQUIRE(steps() == 2);
    CHECK_FALSE(fixture.session().document().selection().has_value());
    CHECK(fixture.session().document().history().back().description == "Clear the selection");

    // Undo and redo with the Edit menu.
    fixture.window.undo_action()->trigger();
    fixture.wait();
    REQUIRE(fixture.session().document().selection().has_value());
    CHECK(identical(*fixture.session().document().selection()->image(), made));
    fixture.window.undo_action()->trigger();
    fixture.wait();
    CHECK_FALSE(fixture.session().document().selection().has_value());
    fixture.window.redo_action()->trigger();
    fixture.wait();
    REQUIRE(fixture.session().document().selection().has_value());
    CHECK(identical(*fixture.session().document().selection()->image(), made));
}

TEST_CASE("selection tools: panning and zooming while a shape is drawn",
          "[app][selection][tools]") {
    Fixture fixture("pan");
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 500.0));
    QApplication::processEvents();
    fixture.tools->set_tool(SelectionTool::polygon);

    std::vector<ShapePoint> corners;
    click(view, QPointF(200.0, 150.0));
    corners.push_back(shape_point(fixture.image_point({200.0, 150.0})));
    // The wheel zooms around the pointer; the corner stays on the same image point.
    const double scale = view.scale();
    wheel(view, QPointF(300.0, 200.0), 240);
    CHECK(view.scale() > scale);
    REQUIRE(fixture.tool->drawing());
    click(view, QPointF(500.0, 180.0));
    corners.push_back(shape_point(fixture.image_point({500.0, 180.0})));
    // The middle button pans.
    const QPointF origin = view.origin();
    send(view, QEvent::MouseButtonPress, QPointF(400.0, 300.0), Qt::MiddleButton, Qt::MiddleButton);
    send(view, QEvent::MouseMove, QPointF(300.0, 250.0), Qt::NoButton, Qt::MiddleButton);
    send(view, QEvent::MouseButtonRelease, QPointF(300.0, 250.0), Qt::MiddleButton, Qt::NoButton);
    CHECK(view.origin() != origin);
    REQUIRE(fixture.tool->drawing());
    // Space with the left button pans too, and adds no corner.
    const QPointF panned = view.origin();
    key(view, Qt::Key_Space);
    press(view, QPointF(300.0, 300.0));
    move_to(view, QPointF(350.0, 280.0));
    release(view, QPointF(350.0, 280.0));
    key(view, Qt::Key_Space, QEvent::KeyRelease);
    CHECK(view.origin() != panned);
    CHECK(fixture.tool->shape()->points.size() == 2);
    click(view, QPointF(420.0, 400.0));
    corners.push_back(shape_point(fixture.image_point({420.0, 400.0})));
    click(view, QPointF(150.0, 380.0));
    corners.push_back(shape_point(fixture.image_point({150.0, 380.0})));
    key(view, Qt::Key_Enter);
    fixture.wait();
    CHECK(identical(*fixture.session().document().selection()->image(),
                    engine_selection(SelectionShape::polygon(corners))));

    // With the pointer, the left button pans and draws nothing.
    fixture.tools->action(SelectionTool::pointer)->trigger();
    CHECK(view.cursor().shape() != Qt::BitmapCursor);
    const std::size_t steps = fixture.session().document().history().size();
    const QPointF before = view.origin();
    drag(view, QPointF(300.0, 300.0), QPointF(200.0, 200.0));
    QApplication::processEvents();
    CHECK(view.origin() != before);
    CHECK(fixture.session().document().history().size() == steps);
}

TEST_CASE("selection tools: the tool choice and the feather radius", "[app][selection][tools]") {
    Fixture fixture("choice");
    SelectionTools& tools = *fixture.tools;
    QMenu* menu = fixture.window.selection_menu().menu();
    const struct {
        SelectionTool tool;
        const char* name;
        QKeySequence key;
    } entries[] = {
        {SelectionTool::pointer, "tool_pointer", QKeySequence(Qt::Key_P)},
        {SelectionTool::rectangle, "tool_rectangle", QKeySequence(Qt::Key_R)},
        {SelectionTool::ellipse, "tool_ellipse", QKeySequence(Qt::Key_E)},
        {SelectionTool::lasso, "tool_lasso", QKeySequence(Qt::Key_L)},
        {SelectionTool::polygon, "tool_polygon", QKeySequence(Qt::SHIFT | Qt::Key_L)},
    };
    CHECK(tools.tool() == SelectionTool::pointer);
    // The pointer in the bar it shares with the move tool, the shapes in the selection tools'.
    QToolBar* pointer_bar = tools.tool_bar(SelectionTool::pointer);
    QToolBar* selection_bar = tools.tool_bar(SelectionTool::rectangle);
    REQUIRE(pointer_bar != nullptr);
    REQUIRE(selection_bar != nullptr);
    CHECK(pointer_bar->isVisible());
    CHECK(selection_bar->isVisible());
    CHECK(fixture.window.findChild<QToolBar*>(QStringLiteral("pointer_move_bar")) == pointer_bar);
    CHECK(fixture.window.findChild<QToolBar*>(QStringLiteral("selection_tool_bar")) ==
          selection_bar);
    for (const auto& entry : entries) {
        CAPTURE(entry.name);
        QAction* action = tools.action(entry.tool);
        REQUIRE(action != nullptr);
        CHECK(action->objectName() == QString::fromLatin1(entry.name));
        CHECK(action->shortcut() == entry.key);
        CHECK(menu->actions().contains(action));
        CHECK(tools.tool_bar(entry.tool)->actions().contains(action));
        CHECK(tools.tool_bar(entry.tool) ==
              (entry.tool == SelectionTool::pointer ? pointer_bar : selection_bar));
        action->trigger();
        CHECK(tools.tool() == entry.tool);
        CHECK(action->isChecked());
        CHECK_FALSE(tools.hint().isEmpty());
    }
    // The tools come first in the Selection menu.
    CHECK(menu->actions().front() == tools.action(SelectionTool::pointer));

    // The feather radius: 0 is none, and the smallest radius is 0.3.
    auto* box = tools.options_bar()->findChild<QDoubleSpinBox*>(QStringLiteral("tool_feather"));
    REQUIRE(box != nullptr);
    CHECK(tools.feather() == 0.0);
    box->setValue(0.1);
    CHECK(tools.feather() == 0.3);
    box->setValue(2.5);
    CHECK(tools.feather() == 2.5);
    tools.set_tool(SelectionTool::rectangle);
    ImageView& view = fixture.view();
    view.zoom_actual_pixels();
    QApplication::processEvents();
    const QPointF from(120.0, 90.0);
    const QPointF to(260.0, 200.0);
    const SelectionShape shape = rectangle(fixture.image_point(from), fixture.image_point(to));
    drag(view, from, to);
    fixture.wait();
    CHECK(identical(*fixture.session().document().selection()->image(),
                    engine_selection(shape, 2.5)));
    CHECK(fixture.session().document().history().back().description ==
          "Rectangle selection (feather 2.5 px)");
    // The box reaches 5000, the largest radius of a feather; a shape drawn with a feather beyond
    // radius 100 is the engine's.
    CHECK(box->maximum() == 5000.0);
    box->setValue(6000.0);
    CHECK(tools.feather() == 5000.0);
    for (const double feather : {101.0, 5000.0}) {
        CAPTURE(feather);
        box->setValue(feather);
        CHECK(tools.feather() == feather);
        drag(view, from, to);
        fixture.wait();
        CHECK(identical(*fixture.session().document().selection()->image(),
                        engine_selection(shape, feather)));
    }
    CHECK(fixture.session().document().history().back().description ==
          "Rectangle selection (feather 5000 px)");
    // The radius is kept while the program runs, not in the settings.
    for (const QString& key : fixture.settings.store.allKeys()) {
        CHECK_FALSE(key.contains(QStringLiteral("feather"), Qt::CaseInsensitive));
    }
}
