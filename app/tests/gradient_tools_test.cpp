// SPDX-License-Identifier: GPL-3.0-or-later

// The Gradient tool, the Fill command (gradient_tool.h) and the Magic Wand (magic_wand.h) driven
// with synthetic mouse and key events in a real main window: gradients dragged at several zoom
// levels and scroll positions, on pixels and on a mask, snapped and picked, the refusals,
// cancelling and panning; the fill through a selection; clicks of the wand with every
// combination and option; and the tool strip at the width of a small screen: every tool with its
// options, and its hint whole on one line in every state.
// Every result is compared with the engine's (Document::paint_gradient, Document::fill,
// Document::select_similar) for the points the tools took.

#include "app_test_support.h"
#include "gradient_tool.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "magic_wand.h"
#include "main_window.h"
#include "paint_tools.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "status_line.h"
#include "test_support.h"

#include <starbench/brush.h>
#include <starbench/document.h>
#include <starbench/gradient.h>
#include <starbench/image_io.h>
#include <starbench/selection_shape.h>
#include <starbench/similarity.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QStatusBar>
#include <QStatusTipEvent>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QWheelEvent>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

using starbench::Brush;
using starbench::Document;
using starbench::Gradient;
using starbench::GradientShape;
using starbench::Image;
using starbench::LayerId;
using starbench::SelectionCombination;
using starbench::SelectionShape;
using starbench::ShapePoint;
using starbench::SimilarityMeasure;
using starbench::SimilarPixels;
using starbench::Target;
using starbench::TargetPart;
using starbench::app::GradientTool;
using starbench::app::GradientTools;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::SelectionTool;
using starbench::app::SelectionTools;
using starbench::app::StatusLine;
using starbench::app::WandTools;
using starbench::app::test::hint_shown;
using starbench::app::test::HintShown;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

/// The most characters a hint of the tool strip may have, with the names of the image and of the
/// layers that the test uses. The longest hint has 226; the status line of a window 1366 pixels
/// wide holds about 230 characters of the font the screenshots are made with, and with a wider
/// font such a hint is cut with an ellipsis and read whole in the tooltip.
constexpr qsizetype longest_hint = 230;

constexpr std::size_t image_width = 1600;
constexpr std::size_t image_height = 1000;

/// Two bright discs, not touching, on a faint background with a little noise: what the wand
/// tells apart.
Image discs() {
    Image image(image_width, image_height, 3);
    for (std::size_t y = 0; y < image_height; ++y) {
        for (std::size_t x = 0; x < image_width; ++x) {
            const double first =
                std::hypot(static_cast<double>(x) - 450.0, static_cast<double>(y) - 500.0);
            const double second =
                std::hypot(static_cast<double>(x) - 1150.0, static_cast<double>(y) - 450.0);
            const bool inside = first < 220.0 || second < 160.0;
            const auto noise = static_cast<double>((x * 7919U + y * 104729U) % 97U) / 97.0;
            for (std::size_t c = 0; c < 3; ++c) {
                const double base = inside ? 0.4 + 0.05 * static_cast<double>(c) : 0.01;
                image.at(x, y, c) = static_cast<float>(base + 0.002 * noise);
            }
        }
    }
    return image;
}

/// A main window with one colour image open.
struct Fixture {
    explicit Fixture(const char* name, const Image& picture = {}, int width = 1366,
                     int height = 768, const std::string& file = "field.fits")
        : directory(starbench::test::fresh_directory(std::string("app_gradient_tools_") + name)),
          settings(QStringLiteral("gradient-tools-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(width, height);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(picture.width() > 0 ? picture
                                                  : starbench::app::test::linear_image(
                                                        image_width, image_height, 3, 7),
                              directory / file);
        window.open_files({QString::fromStdString((directory / file).string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        tools = &window.selection_menu().tools();
        gradients = &tools->gradient_tools();
        wand = &tools->wand_tools();
        tool = image->view().findChild<GradientTool*>();
        REQUIRE(tool != nullptr);
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    [[nodiscard]] const Document& document() const { return session().document(); }
    [[nodiscard]] QObject* owner() const { return tools->owner(); }

    /// Waits until the steps have finished.
    void wait() const {
        REQUIRE(wait_until([&] { return !session().busy() && !tool->painting(); }));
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
    GradientTools* gradients = nullptr;
    WandTools* wand = nullptr;
    GradientTool* tool = nullptr;
};

void send(QWidget& widget, QEvent::Type type, QPointF position, Qt::MouseButton button,
          Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = {}) {
    QMouseEvent event(type, position, widget.mapToGlobal(position), button, buttons, modifiers);
    QApplication::sendEvent(&widget, &event);
}

void press(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    send(widget, QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton, modifiers);
}

void move_to(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    send(widget, QEvent::MouseMove, position, Qt::NoButton, Qt::LeftButton, modifiers);
}

void release(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    send(widget, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton, modifiers);
}

void click(QWidget& widget, QPointF position, Qt::KeyboardModifiers modifiers = {}) {
    press(widget, position, modifiers);
    release(widget, position, modifiers);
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

ShapePoint image_point(const ImageView& view, QPointF position) {
    const QPointF point = view.image_point_at(position);
    return ShapePoint{point.x(), point.y()};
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

/// Whether the widget is shown in the bar and lies inside it, not folded into its extension.
bool shown_in(const QToolBar& bar, const char* name) {
    auto* widget = bar.findChild<QWidget*>(QString::fromLatin1(name));
    if (widget == nullptr || !widget->isVisible()) {
        return false;
    }
    const QRect in_bar(widget->mapTo(&bar, QPoint(0, 0)), widget->size());
    return in_bar.left() >= 0 && in_bar.right() < bar.width();
}

/// The weights of the document's selection, or nothing.
std::optional<Image> selection_of(const Document& document) {
    if (!document.selection()) {
        return std::nullopt;
    }
    return document.selection()->weights();
}

} // namespace

TEST_CASE("gradient tool: gradients at several zoom levels and scroll positions",
          "[app][gradient][tools]") {
    Fixture fixture("zoom");
    ImageView& view = fixture.view();
    fixture.tools->set_tool(SelectionTool::gradient);
    QApplication::processEvents();
    CHECK(view.cursor().shape() == Qt::CrossCursor);
    CHECK(fixture.tools->hint().startsWith(QStringLiteral("Gradient on field › Image:")));
    fixture.gradients->set_values({0.1, 0.2, 0.3}, {0.8, 0.6, 0.4});
    fixture.gradients->set_opacity(0.75);

    const struct {
        const char* name;
        std::function<void()> place;
        GradientShape shape;
        bool smooth;
    } placements[] = {
        {"fit", [&] { view.zoom_to_fit(); }, GradientShape::linear, false},
        {"1:1 scrolled",
         [&] {
             view.zoom_actual_pixels();
             view.center_on(QPointF(1234.5, 321.25));
         },
         GradientShape::radial, true},
        {"3x scrolled",
         [&] {
             view.zoom_actual_pixels();
             view.zoom_by(3.0, QPointF(10.0, 10.0));
             view.center_on(QPointF(777.7, 444.4));
         },
         GradientShape::linear, true},
        {"zoomed out, from beside the image",
         [&] {
             view.zoom_to_fit();
             view.zoom_by(0.7, QPointF(view.width() / 2.0, view.height() / 2.0));
         },
         GradientShape::radial, false},
    };
    const LayerId layer = fixture.document().active_layer();
    for (const auto& placement : placements) {
        CAPTURE(placement.name);
        placement.place();
        fixture.gradients->set_shape(placement.shape);
        fixture.gradients->set_smooth(placement.smooth);
        QApplication::processEvents();
        Document expected = fixture.document();
        const QPointF from(30.25, 90.5);
        const QPointF to(640.75, 310.25);
        press(view, from);
        move_to(view, (from + to) / 2.0);
        move_to(view, to);
        REQUIRE(fixture.tool->drawing());
        const std::optional<Gradient> dragged = fixture.tool->gradient();
        REQUIRE(dragged);
        const Gradient wanted =
            fixture.gradients->gradient(image_point(view, from), image_point(view, to));
        CHECK(*dragged == wanted);
        // The preview is drawn over the view while the button is held.
        CHECK(drawn_pixels(view) > 1000);
        CHECK(fixture.tools->hint().contains(QStringLiteral("Release to paint")));
        release(view, to);
        CHECK_FALSE(fixture.tool->drawing());
        fixture.wait();

        REQUIRE(expected.paint_gradient(wanted, std::vector<double>{0.1, 0.2, 0.3},
                                        std::vector<double>{0.8, 0.6, 0.4},
                                        Target{layer, TargetPart::pixels}));
        CHECK(
            identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
        const std::string description = placement.shape == GradientShape::linear
                                            ? "Linear gradient on 'Image'"
                                            : "Radial gradient on 'Image'";
        CHECK(fixture.document().history().back().description == description);
        CHECK(fixture.document().history().back().kind == starbench::StepKind::gradient);
        CHECK(fixture.status().contains(QString::fromStdString(description)));
        // Once painted, the preview is gone.
        CHECK(drawn_pixels(view) == 0);
    }

    // Shift keeps the direction to steps of 45°: along x, and along the diagonal.
    view.zoom_actual_pixels();
    view.center_on(QPointF(800.0, 500.0));
    fixture.gradients->set_shape(GradientShape::linear);
    QApplication::processEvents();
    press(view, QPointF(200.0, 200.0));
    move_to(view, QPointF(400.0, 211.0), Qt::ShiftModifier);
    std::optional<Gradient> snapped = fixture.tool->gradient();
    REQUIRE(snapped);
    CHECK(snapped->end.y == snapped->start.y);
    CHECK(snapped->end.x > snapped->start.x);
    // Shift released: the end follows the pointer again; pressed: it snaps again.
    key(view, Qt::Key_Shift, QEvent::KeyRelease);
    snapped = fixture.tool->gradient();
    CHECK(snapped->end.y != snapped->start.y);
    key(view, Qt::Key_Shift, QEvent::KeyPress, Qt::ShiftModifier);
    move_to(view, QPointF(300.0, 290.0), Qt::ShiftModifier);
    snapped = fixture.tool->gradient();
    CHECK(std::abs((snapped->end.x - snapped->start.x) - (snapped->end.y - snapped->start.y)) <
          1e-9);
    Document expected = fixture.document();
    const Gradient diagonal = *snapped;
    release(view, QPointF(300.0, 290.0), Qt::ShiftModifier);
    fixture.wait();
    const auto [start, end] = fixture.gradients->values_for(expected);
    REQUIRE(expected.paint_gradient(diagonal, start, end, Target{layer, TargetPart::pixels}));
    CHECK(identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
}

TEST_CASE("gradient tool: on a mask, picking and swapping", "[app][gradient][tools]") {
    Fixture fixture("mask");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    fixture.run([&] { return session.add_pixel_layer(fixture.owner(), true); });
    const LayerId top = fixture.document().active_layer();
    const std::string name = fixture.document().layer(top).name();
    fixture.run([&] { return session.add_layer_mask(fixture.owner(), top, false); });
    REQUIRE(session.set_active_layer(fixture.owner(), top, true));
    fixture.tools->action(SelectionTool::gradient)->trigger();
    QApplication::processEvents();
    CHECK(fixture.tools->hint().contains(QStringLiteral("› mask of ") +
                                         QString::fromStdString(name)));
    // The options of the tool are in the bar after the strip.
    QToolBar& bar = *fixture.tools->options_bar();
    CHECK(shown_in(bar, "gradient_start_grey"));
    CHECK(shown_in(bar, "gradient_end_grey"));
    CHECK_FALSE(shown_in(bar, "gradient_start_0"));
    // White to black unless changed.
    CHECK(fixture.gradients->start_grey() == 1.0);
    CHECK(fixture.gradients->end_grey() == 0.0);

    Document expected = fixture.document();
    const QPointF from(150.0, 120.0);
    const QPointF to(650.0, 420.0);
    press(view, from);
    move_to(view, to);
    CHECK(drawn_pixels(view) > 1000);
    release(view, to);
    fixture.wait();
    const Gradient made =
        fixture.gradients->gradient(image_point(view, from), image_point(view, to));
    REQUIRE(expected.paint_gradient(made, std::vector<double>{1.0}, std::vector<double>{0.0},
                                    Target{top, TargetPart::mask}));
    CHECK(identical(*fixture.document().layer(top).mask(), *expected.layer(top).mask()));
    CHECK(fixture.document().history().back().description ==
          "Linear gradient on the mask of '" + name + "'");
    CHECK(fixture.document().history().back().target ==
          std::optional<Target>(Target{top, TargetPart::mask}));

    // Ctrl+click picks the start grey from the mask, Shift+Ctrl+click the end grey.
    const QPointF early = view.widget_point_of(QPointF(made.start.x, made.start.y));
    const QPointF late = view.widget_point_of(QPointF(made.end.x, made.end.y));
    const std::size_t steps = fixture.document().history_position();
    click(view, late, Qt::ControlModifier);
    click(view, early, Qt::ShiftModifier | Qt::ControlModifier);
    CHECK_FALSE(fixture.tool->drawing());
    CHECK(fixture.gradients->start_grey() < 0.05);
    CHECK(fixture.gradients->end_grey() > 0.95);
    CHECK(fixture.document().history_position() == steps);
    // Swap exchanges them.
    auto* swap = bar.findChild<QAbstractButton*>(QStringLiteral("gradient_swap_grey"));
    REQUIRE(swap != nullptr);
    const double picked_start = fixture.gradients->start_grey();
    swap->click();
    CHECK(fixture.gradients->end_grey() == picked_start);
    auto* end_grey = bar.findChild<QDoubleSpinBox*>(QStringLiteral("gradient_end_grey"));
    REQUIRE(end_grey != nullptr);
    end_grey->setValue(0.25);
    CHECK(fixture.gradients->end_grey() == 0.25);

    // On the pixels, Ctrl+click picks from what the window shows.
    REQUIRE(session.set_active_layer(fixture.owner(), top, false));
    QApplication::processEvents();
    CHECK(shown_in(bar, "gradient_start_0"));
    CHECK_FALSE(shown_in(bar, "gradient_start_grey"));
    const QPointF spot(420.0, 330.0);
    const std::optional<QPoint> pixel = view.image_pixel_at(spot);
    REQUIRE(pixel);
    click(view, spot, Qt::ShiftModifier | Qt::ControlModifier);
    const Image& shown = *session.shown().image;
    double sum = 0.0;
    for (int y = pixel->y() - 2; y <= pixel->y() + 2; ++y) {
        for (int x = pixel->x() - 2; x <= pixel->x() + 2; ++x) {
            sum += shown.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), 1);
        }
    }
    CHECK(std::abs(fixture.gradients->end_values()[1] - sum / 25.0) < 1e-12);
    auto* field = bar.findChild<QDoubleSpinBox*>(QStringLiteral("gradient_end_1"));
    REQUIRE(field != nullptr);
    CHECK(std::abs(field->value() - fixture.gradients->end_values()[1]) <= 0.5e-5);
    CHECK(fixture.document().history_position() == steps);
}

TEST_CASE("gradient tool: what it refuses, cancelling and panning", "[app][gradient][tools]") {
    Fixture fixture("refusals");
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    fixture.tools->set_tool(SelectionTool::gradient);
    std::size_t steps = fixture.document().history_position();
    const auto unchanged = [&] {
        CHECK_FALSE(fixture.tool->drawing());
        CHECK_FALSE(session.busy());
        CHECK(fixture.document().history_position() == steps);
    };

    // A click without dragging paints nothing.
    click(view, QPointF(200.0, 200.0));
    QApplication::processEvents();
    unchanged();

    // Escape cancels a gradient in progress.
    press(view, QPointF(100.0, 100.0));
    move_to(view, QPointF(300.0, 200.0));
    REQUIRE(fixture.tool->drawing());
    QKeyEvent escape_override(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escape_override);
    CHECK(escape_override.isAccepted());
    key(view, Qt::Key_Escape);
    CHECK_FALSE(fixture.tool->drawing());
    CHECK(drawn_pixels(view) == 0);
    release(view, QPointF(300.0, 200.0));
    QApplication::processEvents();
    unchanged();

    // The wheel zooms while dragging; the start stays where it was on the image.
    press(view, QPointF(100.0, 100.0));
    move_to(view, QPointF(200.0, 150.0));
    const ShapePoint started = fixture.tool->gradient()->start;
    const double scale = view.scale();
    wheel(view, QPointF(200.0, 150.0), 240);
    CHECK(view.scale() > scale);
    REQUIRE(fixture.tool->drawing());
    move_to(view, QPointF(260.0, 180.0));
    CHECK(fixture.tool->gradient()->start == started);
    key(view, Qt::Key_Escape);
    release(view, QPointF(260.0, 180.0));
    view.zoom_actual_pixels();
    view.center_on(QPointF(700.0, 400.0));
    QApplication::processEvents();
    unchanged();

    // The middle button pans, and so does the left one with Space; neither paints.
    QPointF origin = view.origin();
    send(view, QEvent::MouseButtonPress, QPointF(400.0, 300.0), Qt::MiddleButton, Qt::MiddleButton);
    send(view, QEvent::MouseMove, QPointF(300.0, 250.0), Qt::NoButton, Qt::MiddleButton);
    send(view, QEvent::MouseButtonRelease, QPointF(300.0, 250.0), Qt::MiddleButton, Qt::NoButton);
    CHECK(view.origin() != origin);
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
    unchanged();

    // A selection that excludes every pixel the gradient reaches: nothing is painted.
    fixture.run([&] {
        return session.select_shape(fixture.owner(), SelectionShape::rectangle(0, 0, 10, 10), 0.0,
                                    SelectionCombination::replace);
    });
    fixture.run([&] { return session.invert_selection(fixture.owner()); });
    fixture.run([&] {
        return session.select_shape(fixture.owner(), SelectionShape::rectangle(0, 0, 10, 10), 0.0,
                                    SelectionCombination::intersect);
    });
    steps = fixture.document().history_position();
    fixture.gradients->set_opacity(1.0);
    press(view, QPointF(200.0, 200.0));
    move_to(view, QPointF(400.0, 300.0));
    release(view, QPointF(400.0, 300.0));
    fixture.wait();
    CHECK(fixture.status().contains(QStringLiteral("excludes every pixel")));
    unchanged();
    fixture.run([&] { return session.clear_selection(fixture.owner()); });
    ++steps;

    // While another step runs.
    REQUIRE(session.add_pixel_layer(fixture.owner(), false));
    press(view, QPointF(200.0, 200.0));
    CHECK_FALSE(fixture.tool->drawing());
    release(view, QPointF(200.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("is busy")));
    fixture.wait();
    ++steps;
    const LayerId top = fixture.document().active_layer();

    // A hidden layer.
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, false); });
    CHECK(fixture.tools->hint().contains(QStringLiteral("hidden")));
    press(view, QPointF(200.0, 200.0));
    move_to(view, QPointF(300.0, 200.0));
    release(view, QPointF(300.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("hidden")));
    unchanged();
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, true); });

    // An adjustment layer has no pixels.
    fixture.run([&] {
        return session.add_adjustment_layer(
            fixture.owner(), starbench::app::test::process("midtone_stretch"),
            starbench::app::test::process("midtone_stretch").default_parameters());
    });
    ++steps;
    CHECK(fixture.tools->hint().contains(QStringLiteral("adjustment layer")));
    press(view, QPointF(200.0, 200.0));
    move_to(view, QPointF(300.0, 200.0));
    release(view, QPointF(300.0, 200.0));
    CHECK(fixture.status().contains(QStringLiteral("adjustment layer")));
    unchanged();
    // Fill refuses it too.
    fixture.gradients->fill_action()->trigger();
    CHECK(fixture.status().contains(QStringLiteral("adjustment layer")));
    unchanged();
}

TEST_CASE("fill: the brush's paint through the selection", "[app][gradient][fill]") {
    Fixture fixture("fill");
    ImageSession& session = fixture.session();
    SelectionTools& tools = *fixture.tools;
    QAction* fill = fixture.gradients->fill_action();
    CHECK(fill->shortcut() == QKeySequence(Qt::SHIFT | Qt::Key_F));
    CHECK(fixture.window.layer_menu()->actions().contains(fill));
    CHECK(fixture.window.layer_menu()->actions().contains(tools.action(SelectionTool::gradient)));
    CHECK_FALSE(fixture.window.selection_menu().menu()->actions().contains(
        tools.action(SelectionTool::gradient)));
    CHECK(fill->isEnabled());

    starbench::app::PaintTools& paint = tools.paint_tools();
    paint.set_values({0.3, 0.6, 0.9});
    paint.set_brush(Brush{.diameter = 20.0, .hardness = 1.0, .opacity = 0.5, .flow = 1.0});
    fixture.run([&] {
        return session.select_shape(fixture.owner(),
                                    SelectionShape::ellipse(100.0, 120.0, 700.0, 520.0), 4.0,
                                    SelectionCombination::replace);
    });
    const LayerId layer = fixture.document().active_layer();
    Document expected = fixture.document();
    fill->trigger();
    fixture.wait();
    REQUIRE(
        expected.fill(std::vector<double>{0.3, 0.6, 0.9}, 0.5, Target{layer, TargetPart::pixels}));
    CHECK(identical(*fixture.document().layer(layer).pixels(), *expected.layer(layer).pixels()));
    CHECK(fixture.document().history().back().description == "Fill 'Image'");
    CHECK(fixture.document().history().back().kind == starbench::StepKind::fill);

    // On a mask, with the brush's grey.
    fixture.run([&] { return session.add_layer_mask(fixture.owner(), layer, false); });
    REQUIRE(session.set_active_layer(fixture.owner(), layer, true));
    paint.set_grey(0.2);
    expected = fixture.document();
    const std::size_t before = fixture.document().history_position();
    fill->trigger();
    fixture.wait();
    REQUIRE(expected.fill(std::vector<double>{0.2}, 0.5, Target{layer, TargetPart::mask}));
    CHECK(identical(*fixture.document().layer(layer).mask(), *expected.layer(layer).mask()));
    CHECK(fixture.document().history().back().description == "Fill the mask of 'Image'");
    REQUIRE(session.undo(fixture.owner()));
    fixture.wait();
    CHECK(fixture.document().history_position() == before);
    CHECK(fixture.document().history()[before - 1].description != "Fill the mask of 'Image'");
}

TEST_CASE("magic wand: clicks at several zoom levels with every combination",
          "[app][wand][tools]") {
    Fixture fixture("wand", discs());
    ImageView& view = fixture.view();
    SelectionTools& tools = *fixture.tools;
    tools.action(SelectionTool::wand)->trigger();
    QApplication::processEvents();
    CHECK(tools.tool() == SelectionTool::wand);
    // The cross of the selection tools with the sign of the combination.
    CHECK(view.cursor().shape() == Qt::BitmapCursor);
    CHECK(fixture.window.selection_menu().menu()->actions().contains(
        tools.action(SelectionTool::wand)));
    CHECK(tools.action(SelectionTool::wand)->shortcut() == QKeySequence(Qt::Key_W));
    CHECK(tools.hint().startsWith(QStringLiteral("Magic Wand on field › composite")));
    CHECK(tools.hint().contains(QStringLiteral("New selection")));
    key(view, Qt::Key_Shift, QEvent::KeyPress, Qt::ShiftModifier);
    CHECK(tools.hint().contains(QStringLiteral("Add to the selection")));
    key(view, Qt::Key_Shift, QEvent::KeyRelease, Qt::NoModifier);
    CHECK(tools.hint().contains(QStringLiteral("New selection")));

    const struct {
        const char* name;
        std::function<void()> place;
        ShapePoint seed;
        Qt::KeyboardModifiers modifiers;
        SelectionCombination combination;
        std::string description;
    } clicks[] = {
        {"fit, the first disc",
         [&] { view.zoom_to_fit(); },
         {450.5, 500.5},
         {},
         SelectionCombination::replace,
         "Select similar to (450, 500) (tolerance 0.1, smoothing 2 px)"},
        {"1:1 scrolled, add the second disc",
         [&] {
             view.zoom_actual_pixels();
             view.center_on(QPointF(1150.0, 450.0));
         },
         {1150.5, 450.5},
         Qt::ShiftModifier,
         SelectionCombination::add,
         "Add similar to (1150, 450) to the selection (tolerance 0.1, smoothing 2 px)"},
        {"3x, subtract the background",
         [&] {
             view.zoom_actual_pixels();
             view.zoom_by(3.0, QPointF(10.0, 10.0));
             view.center_on(QPointF(40.0, 40.0));
         },
         {20.5, 30.5},
         Qt::ControlModifier,
         SelectionCombination::subtract,
         "Subtract similar to (20, 30) from the selection (tolerance 0.1, smoothing 2 px)"},
        {"zoomed out, intersect with the first disc",
         [&] {
             view.zoom_to_fit();
             view.zoom_by(0.7, QPointF(view.width() / 2.0, view.height() / 2.0));
         },
         {300.5, 600.5},
         Qt::ShiftModifier | Qt::ControlModifier,
         SelectionCombination::intersect,
         "Intersect the selection with similar to (300, 600) (tolerance 0.1, smoothing 2 px)"},
    };
    for (const auto& entry : clicks) {
        CAPTURE(entry.name);
        entry.place();
        QApplication::processEvents();
        const QPointF at = view.widget_point_of(QPointF(entry.seed.x, entry.seed.y));
        const ShapePoint seed = image_point(view, at);
        Document expected = fixture.document();
        click(view, at, entry.modifiers);
        fixture.wait();
        expected.select_similar(fixture.wand->similar(seed), 0.0, entry.combination);
        REQUIRE(selection_of(fixture.document()));
        CHECK(identical(*selection_of(fixture.document()), *selection_of(expected)));
        CHECK(fixture.document().history().back().description == entry.description);
        CHECK(fixture.document().history().back().kind == starbench::StepKind::set_selection);
    }
    // Only the first disc is left: its centre selected, the second disc and the background not.
    const Image weights = *selection_of(fixture.document());
    CHECK(weights.at(450, 500) == 1.0F);
    CHECK(weights.at(1150, 450) == 0.0F);
    CHECK(weights.at(20, 30) == 0.0F);

    // Everywhere, on the sample values, feathered: both discs.
    view.zoom_to_fit();
    QApplication::processEvents();
    auto* contiguous =
        tools.options_bar()->findChild<QCheckBox*>(QStringLiteral("wand_contiguous"));
    auto* measure = tools.options_bar()->findChild<QComboBox*>(QStringLiteral("wand_measure"));
    auto* tolerance =
        tools.options_bar()->findChild<QDoubleSpinBox*>(QStringLiteral("wand_tolerance"));
    auto* smoothing =
        tools.options_bar()->findChild<QDoubleSpinBox*>(QStringLiteral("wand_smoothing"));
    REQUIRE(contiguous != nullptr);
    REQUIRE(measure != nullptr);
    REQUIRE(tolerance != nullptr);
    REQUIRE(smoothing != nullptr);
    CHECK(smoothing->value() == starbench::default_similarity_smoothing);
    CHECK(fixture.wand->smoothing() == starbench::default_similarity_smoothing);
    CHECK(contiguous->isChecked());
    contiguous->setChecked(false);
    CHECK_FALSE(fixture.wand->contiguous());
    CHECK(tools.hint().contains(QStringLiteral("every similar pixel")));
    measure->setCurrentIndex(1);
    CHECK(fixture.wand->measure() == SimilarityMeasure::samples);
    tolerance->setValue(0.05);
    CHECK(fixture.wand->tolerance() == 0.05);
    smoothing->setValue(1.5);
    CHECK(fixture.wand->smoothing() == 1.5);
    tools.set_feather(3.0);
    const QPointF at = view.widget_point_of(QPointF(460.5, 510.5));
    Document expected = fixture.document();
    click(view, at);
    fixture.wait();
    const SimilarPixels similar = fixture.wand->similar(image_point(view, at));
    CHECK_FALSE(similar.contiguous);
    CHECK(similar.smoothing == 1.5);
    expected.select_similar(similar, 3.0, SelectionCombination::replace);
    CHECK(identical(*selection_of(fixture.document()), *selection_of(expected)));
    CHECK(fixture.document().history().back().description ==
          "Select similar to (460, 510) (tolerance 0.05, everywhere, sample values, smoothing "
          "1.5 px, feather 3 px)");
    const Image everywhere = *selection_of(fixture.document());
    CHECK(everywhere.at(1150, 450) > 0.99F);
    CHECK(everywhere.at(20, 30) < 0.01F);
    // No smoothing compares single pixels: the field says none, the step says nothing of it.
    smoothing->setValue(0.0);
    CHECK(fixture.wand->smoothing() == 0.0);
    CHECK(smoothing->text() == QStringLiteral("none"));
    click(view, at);
    fixture.wait();
    CHECK(fixture.wand->similar(image_point(view, at)).smoothing == 0.0);
    CHECK(fixture.document().history().back().description ==
          "Select similar to (460, 510) (tolerance 0.05, everywhere, sample values, feather 3 "
          "px)");

    // Outside the image: refused, and said so.
    std::size_t steps = fixture.document().history_position();
    view.zoom_by(0.5, QPointF(view.width() / 2.0, view.height() / 2.0));
    QApplication::processEvents();
    const QPointF beside = view.widget_point_of(QPointF(-100.0, -100.0));
    REQUIRE(beside.x() > 10.0);
    click(view, beside);
    QApplication::processEvents();
    CHECK(fixture.status().contains(QStringLiteral("outside the image")));
    CHECK(fixture.document().history_position() == steps);

    // Space with the left button pans and selects nothing; the cursor tells.
    view.zoom_actual_pixels();
    view.center_on(QPointF(800.0, 500.0));
    QApplication::processEvents();
    QPointF origin = view.origin();
    key(view, Qt::Key_Space);
    CHECK(view.cursor().shape() == Qt::OpenHandCursor);
    press(view, QPointF(300.0, 300.0));
    move_to(view, QPointF(350.0, 280.0));
    release(view, QPointF(350.0, 280.0));
    key(view, Qt::Key_Space, QEvent::KeyRelease);
    CHECK(view.cursor().shape() != Qt::OpenHandCursor);
    CHECK(view.origin() != origin);
    // The wheel zooms.
    const double scale = view.scale();
    wheel(view, QPointF(300.0, 300.0), 240);
    CHECK(view.scale() > scale);
    QApplication::processEvents();
    CHECK(fixture.document().history_position() == steps);
}

TEST_CASE("the tool strip of a small screen: every tool with all its options, and its hint whole",
          "[app][gradient][wand][tools]") {
    // A file name as long as stacking programs write them: the hint names it.
    Fixture fixture("strip", {}, 1366, 768, "NGC4258_LRGB_drizzle_integration_final.fits");
    SelectionTools& tools = *fixture.tools;
    // The tools in their tool bars, their options in the bar after them.
    QToolBar& bar = *tools.tool_bar(SelectionTool::pointer);
    QToolBar& options = *tools.options_bar();
    ImageView& view = fixture.view();
    ImageSession& session = fixture.session();
    CHECK(fixture.window.width() <= 1366);
    CHECK(fixture.window.minimumSizeHint().width() <= 1366);
    const StatusLine& status = fixture.window.status_line();
    view.zoom_to_fit();
    tools.set_tool(SelectionTool::pointer);
    QApplication::processEvents();
    // The strip and the status line keep their heights through every tool and every state below:
    // the image does not move as the tool or what it does changes.
    const int strip_height = bar.height();
    const std::size_t opened = fixture.document().history_position();
    const int status_height = status.height();
    CHECK(status_height < 2 * fixture.window.fontMetrics().lineSpacing() + 12);

    // Says whether the hint of the state is shown whole in the status line. How many pixels a
    // text takes depends on the font of the system the test runs on, so what is checked for every
    // font is that the hint is in the line, whole where it fits and whole in the tooltip where it
    // is cut, and that it is short enough in characters to fit with a font of ordinary width.
    int states = 0;
    qsizetype longest = 0;
    const auto whole = [&](const char* state) {
        for (int round = 0; round < 3; ++round) {
            QApplication::processEvents();
        }
        ++states;
        longest = std::max(longest, tools.hint().size());
        const HintShown shown = hint_shown(fixture.window, tools);
        CAPTURE(state, tools.hint(), shown.shown, shown.fits);
        CHECK(shown.whole());
        CHECK(tools.hint().size() <= longest_hint);
        CHECK(status.height() == status_height);
        CHECK(bar.height() == strip_height);
        CHECK(options.height() == strip_height);
    };

    // Every tool of the strip, with the options it shows on an RGB image: none of them is folded
    // into the strip's extension menu.
    const std::vector<const char*> feather{"tool_feather"};
    const std::vector<const char*> brush{"brush_size", "brush_hardness", "brush_opacity",
                                         "brush_flow"};
    const auto with = [](std::vector<const char*> names, std::initializer_list<const char*> more) {
        names.insert(names.end(), more);
        return names;
    };
    const std::vector<std::pair<SelectionTool, std::vector<const char*>>> strip{
        {SelectionTool::pointer, feather},
        {SelectionTool::rectangle, feather},
        {SelectionTool::ellipse, feather},
        {SelectionTool::lasso, feather},
        {SelectionTool::polygon, feather},
        {SelectionTool::wand,
         with(feather, {"wand_tolerance", "wand_smoothing", "wand_contiguous", "wand_measure"})},
        {SelectionTool::brush,
         with(brush, {"brush_value_0", "brush_value_1", "brush_value_2", "brush_swatch"})},
        {SelectionTool::eraser, brush},
        {SelectionTool::clone_stamp, with(brush, {"clone_aligned", "clone_source"})},
        {SelectionTool::healing_brush, with(brush, {"clone_aligned", "clone_source"})},
        {SelectionTool::spot_healing_brush, with(brush, {"clone_source"})},
        {SelectionTool::gradient,
         {"gradient_shape", "gradient_opacity", "gradient_smooth", "gradient_start_0",
          "gradient_start_1", "gradient_start_2", "gradient_start_swatch", "gradient_end_0",
          "gradient_end_1", "gradient_end_2", "gradient_end_swatch", "gradient_swap"}},
        {SelectionTool::move, {}},
    };
    for (const auto& [tool, names] : strip) {
        CAPTURE(SelectionTools::tool_name(tool));
        tools.set_tool(tool);
        QApplication::processEvents();
        QAction* action = tools.action(tool);
        REQUIRE(action != nullptr);
        QToolBar& holder = *tools.tool_bar(tool);
        QWidget* button = holder.widgetForAction(action);
        REQUIRE(button != nullptr);
        CHECK(button->isVisible());
        CHECK(button->mapTo(&holder, QPoint(button->width(), 0)).x() <= holder.width());
        for (const char* name : names) {
            CAPTURE(name);
            CHECK(shown_in(options, name));
        }
        CHECK(fixture.window.minimumSizeHint().width() <= 1366);
        whole("chosen");
    }

    // The shape tools while a shape is drawn, combined the longest way, with a box thousands of
    // pixels wide, square and from its centre.
    const QPointF from = view.widget_point_of(QPointF(40.5, 30.5));
    const QPointF to = view.widget_point_of(QPointF(1590.5, 990.5));
    const Qt::KeyboardModifiers both = Qt::ShiftModifier | Qt::ControlModifier;
    for (const SelectionTool tool : {SelectionTool::rectangle, SelectionTool::ellipse}) {
        CAPTURE(SelectionTools::tool_name(tool));
        tools.set_tool(tool);
        key(view, Qt::Key_Shift, QEvent::KeyPress, Qt::ShiftModifier);
        key(view, Qt::Key_Control, QEvent::KeyPress, both);
        whole("intersect");
        press(view, from, both);
        move_to(view, to, both);
        CHECK(tools.hint().contains(QStringLiteral("Release")));
        whole("dragging");
        key(view, Qt::Key_Shift, QEvent::KeyRelease, Qt::ControlModifier);
        key(view, Qt::Key_Control, QEvent::KeyRelease);
        key(view, Qt::Key_Shift, QEvent::KeyPress, Qt::ShiftModifier);
        key(view, Qt::Key_Control, QEvent::KeyPress, both);
        move_to(view, to, both);
        CHECK(tools.hint().contains(QStringLiteral("Moving the centre")));
        whole("moving the shape");
        key(view, Qt::Key_Escape, QEvent::KeyPress, both);
        release(view, to, both);
        key(view, Qt::Key_Shift, QEvent::KeyRelease, Qt::ControlModifier);
        key(view, Qt::Key_Control, QEvent::KeyRelease);
    }
    tools.set_tool(SelectionTool::lasso);
    press(view, from, both);
    for (int i = 1; i <= 400; ++i) {
        move_to(view, from + (to - from) * (i / 400.0) + QPointF(0.0, 20.0 * std::sin(i)), both);
    }
    CHECK(tools.hint().contains(QStringLiteral("point")));
    whole("lasso, 400 points");
    key(view, Qt::Key_Escape, QEvent::KeyPress, both);
    release(view, to, both);
    tools.set_tool(SelectionTool::polygon);
    for (int i = 0; i < 12; ++i) {
        click(view, from + QPointF(30.0 * i, 20.0 * (i % 3)), i == 0 ? both : Qt::NoModifier);
    }
    CHECK(tools.hint().contains(QStringLiteral("12 corner")));
    whole("polygon, 12 corners");
    key(view, Qt::Key_Escape);
    CHECK(fixture.document().history_position() == opened);

    // The wand with every combination and option.
    tools.set_tool(SelectionTool::wand);
    auto* contiguous = options.findChild<QCheckBox*>(QStringLiteral("wand_contiguous"));
    auto* measure = options.findChild<QComboBox*>(QStringLiteral("wand_measure"));
    REQUIRE(contiguous != nullptr);
    REQUIRE(measure != nullptr);
    for (const bool connected : {true, false}) {
        contiguous->setChecked(connected);
        for (const int measured : {0, 1}) {
            measure->setCurrentIndex(measured);
            whole("wand, new selection");
            key(view, Qt::Key_Shift, QEvent::KeyPress, Qt::ShiftModifier);
            whole("wand, add");
            key(view, Qt::Key_Control, QEvent::KeyPress, both);
            CHECK(tools.hint().contains(QStringLiteral("Intersect")));
            whole("wand, intersect");
            key(view, Qt::Key_Shift, QEvent::KeyRelease, Qt::ControlModifier);
            whole("wand, subtract");
            key(view, Qt::Key_Control, QEvent::KeyRelease);
        }
    }
    contiguous->setChecked(true);
    measure->setCurrentIndex(0);

    // The painting tools on the pixels of the bottom layer, and while they paint.
    const auto painting = [&](const char* state) {
        press(view, from);
        move_to(view, from + QPointF(80.0, 40.0));
        whole(state);
        key(view, Qt::Key_Escape);
        release(view, from + QPointF(80.0, 40.0));
        fixture.wait();
    };
    tools.set_tool(SelectionTool::brush);
    whole("brush");
    painting("brush, painting");
    tools.set_tool(SelectionTool::eraser);
    CHECK(tools.hint().contains(QStringLiteral("bottom layer")));
    whole("eraser, refused on the bottom layer");
    tools.set_tool(SelectionTool::gradient);
    auto* shape = options.findChild<QComboBox*>(QStringLiteral("gradient_shape"));
    REQUIRE(shape != nullptr);
    for (const int index : {0, 1}) {
        shape->setCurrentIndex(index);
        whole("gradient");
        press(view, from);
        move_to(view, to);
        CHECK(tools.hint().contains(QStringLiteral("Release")));
        whole("gradient, dragging");
        key(view, Qt::Key_Escape);
        release(view, to);
    }
    shape->setCurrentIndex(0);
    tools.set_tool(SelectionTool::clone_stamp);
    CHECK(tools.hint().contains(QStringLiteral("Ctrl+click on the image")));
    whole("clone stamp, before a source");
    const QPointF source = view.widget_point_of(QPointF(800.5, 500.5));
    press(view, source, Qt::ControlModifier);
    release(view, source);
    CHECK(tools.hint().contains(QStringLiteral("at pixel")));
    whole("clone stamp, source set");
    press(view, from);
    move_to(view, from + QPointF(40.0, 10.0));
    whole("clone stamp, painting");
    release(view, from + QPointF(40.0, 10.0));
    fixture.wait();
    CHECK(tools.hint().contains(QStringLiteral("offset")));
    whole("clone stamp, aligned at an offset");
    auto* aligned = options.findChild<QCheckBox*>(QStringLiteral("clone_aligned"));
    REQUIRE(aligned != nullptr);
    aligned->setChecked(false);
    CHECK(tools.hint().contains(QStringLiteral("at pixel")));
    whole("clone stamp, not aligned");
    aligned->setChecked(true);

    // A layer above with a mask: the pixels, the mask, hidden; then an adjustment layer.
    fixture.run([&] { return session.add_pixel_layer(fixture.owner(), true); });
    const LayerId top = fixture.document().active_layer();
    const auto every_painting_tool = [&](const char* state) {
        for (const SelectionTool tool : {SelectionTool::brush, SelectionTool::eraser,
                                         SelectionTool::clone_stamp, SelectionTool::gradient}) {
            CAPTURE(SelectionTools::tool_name(tool));
            tools.set_tool(tool);
            whole(state);
        }
    };
    every_painting_tool("a layer without a mask");
    fixture.run([&] { return session.add_layer_mask(fixture.owner(), top, false); });
    every_painting_tool("a layer with a mask");
    REQUIRE(session.set_active_layer(fixture.owner(), top, true));
    every_painting_tool("the mask of a layer");
    REQUIRE(session.set_active_layer(fixture.owner(), top, false));
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, false); });
    CHECK(tools.hint().contains(QStringLiteral("hidden")));
    every_painting_tool("a hidden layer");
    fixture.run([&] { return session.set_layer_visible(fixture.owner(), top, true); });
    fixture.run([&] {
        return session.add_adjustment_layer(
            fixture.owner(), starbench::app::test::process("midtone_stretch"),
            starbench::app::test::process("midtone_stretch").default_parameters());
    });
    CHECK(tools.hint().contains(QStringLiteral("adjustment layer")));
    every_painting_tool("an adjustment layer");

    // A name too long for the line: the hint is cut with an ellipsis and whole in the tooltip,
    // and the line keeps its height.
    const LayerId adjustment = fixture.document().active_layer();
    const QString long_name = QStringLiteral("Midtone stretch of the faint outer arms, ") +
                              QStringLiteral("before the noise reduction of the background, ") +
                              QStringLiteral("for the second version of the picture");
    fixture.run([&] { return session.rename_layer(fixture.owner(), adjustment, long_name); });
    tools.set_tool(SelectionTool::eraser);
    for (int round = 0; round < 3; ++round) {
        QApplication::processEvents();
    }
    REQUIRE(tools.hint().contains(long_name));
    const HintShown cut = hint_shown(fixture.window, tools);
    CAPTURE(tools.hint(), cut.fits);
    CHECK(cut.whole());
    CHECK(status.height() == status_height);
    // Without the message of the renaming, and without the status tip of a button that the
    // pointer of the platform may rest on (where earlier tests left it), the line shows the hint.
    fixture.window.status_line().clearMessage();
    QStatusTipEvent left{QString()};
    QApplication::sendEvent(&fixture.window, &left);
    CAPTURE(status.text());
    REQUIRE(status.shown() == StatusLine::Shown::hint);
    CHECK(hint_shown(fixture.window, tools).whole());
    if (!cut.fits) {
        CHECK(status.line()->text().endsWith(QChar(0x2026)));
        CHECK(status.line()->toolTip().contains(long_name));
    }
    tools.set_tool(SelectionTool::pointer);
    whole("pointer after a long hint");

    // Without an image every tool says to open one.
    const QPointer<ImageWindow> open(fixture.image);
    fixture.window.close_image_window(fixture.image);
    REQUIRE(wait_until([&] { return open.isNull(); }));
    for (const auto& entry : strip) {
        CAPTURE(SelectionTools::tool_name(entry.first));
        tools.set_tool(entry.first);
        whole("no image");
        if (entry.first != SelectionTool::pointer && !starbench::app::is_shape_tool(entry.first)) {
            CHECK(tools.hint().contains(QStringLiteral("open an image")));
        }
    }
    CHECK(states >= 70);
    WARN("the longest hint of the strip has " << longest << " characters");

    // Each tool hides the options of the others.
    tools.set_tool(SelectionTool::gradient);
    QApplication::processEvents();
    CHECK_FALSE(shown_in(options, "tool_feather"));
    CHECK_FALSE(shown_in(options, "wand_tolerance"));
    CHECK_FALSE(shown_in(options, "brush_size"));
    CHECK_FALSE(shown_in(options, "clone_aligned"));
    tools.set_tool(SelectionTool::wand);
    QApplication::processEvents();
    CHECK_FALSE(shown_in(options, "gradient_shape"));
    CHECK_FALSE(shown_in(options, "brush_size"));
    tools.set_tool(SelectionTool::pointer);
    QApplication::processEvents();
    CHECK_FALSE(shown_in(options, "wand_tolerance"));
    CHECK_FALSE(shown_in(options, "wand_smoothing"));
    CHECK_FALSE(shown_in(options, "gradient_shape"));
    // The options are kept while the program runs, not in the settings.
    for (const QString& stored : fixture.settings.store.allKeys()) {
        CHECK_FALSE(stored.contains(QStringLiteral("gradient"), Qt::CaseInsensitive));
        CHECK_FALSE(stored.contains(QStringLiteral("wand"), Qt::CaseInsensitive));
    }
}
