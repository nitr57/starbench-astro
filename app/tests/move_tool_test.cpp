// SPDX-License-Identifier: GPL-3.0-or-later

// The Move tool, the commands of Layer > Transform and the Free Transform window (move_tool.h,
// transform_window.h) driven with synthetic mouse and key events in a real main window: moves
// dragged at several zoom levels, constrained, cancelled and refused; nudges with the arrow keys,
// also while a nudge still runs; the flips and the rotations; the fields of the window with its
// preview, its refusals, Apply and Cancel, and the one place of its messages; and undo and redo.
// Every result is compared bit for bit with the engine's (Document::transform_layer) for the
// transform the tool took.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "move_tool.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "test_support.h"
#include "transform_window.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/layer_transform.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QStatusBar>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

using starbench::Document;
using starbench::Image;
using starbench::Interpolation;
using starbench::LayerId;
using starbench::LayerTransform;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::MoveTool;
using starbench::app::MoveTools;
using starbench::app::SelectionTool;
using starbench::app::SelectionTools;
using starbench::app::TransformWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::identical;

namespace {

constexpr std::size_t image_width = 360;
constexpr std::size_t image_height = 240;

/// A main window with one colour image open, its layer duplicated so that the top one can be
/// moved over the bottom one.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_move_tool_") + name)),
          settings(QStringLiteral("move-tool-") + QString::fromLatin1(name)) {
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
        moves = &tools->move_tools();
        tool = image->view().findChild<MoveTool*>();
        REQUIRE(tool != nullptr);
        bottom = document().active_layer();
        run([&] { return session().duplicate_layer(owner(), bottom); });
        top = document().active_layer();
        REQUIRE(top != bottom);
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    [[nodiscard]] const Document& document() const { return session().document(); }
    [[nodiscard]] QObject* owner() const { return tools->owner(); }

    /// Waits until the steps have finished.
    void wait() const {
        REQUIRE(wait_until([&] { return !session().busy() && !tool->moving(); }));
        QApplication::processEvents();
    }

    void run(const std::function<bool()>& start) const {
        REQUIRE(start());
        wait();
    }

    [[nodiscard]] QString status() const { return window.statusBar()->currentMessage(); }

    /// Whether the layers' pixels and masks are those of expected, bit for bit.
    [[nodiscard]] bool same_layers(const Document& expected) const {
        for (const LayerId id : expected.layer_ids()) {
            const auto& want = expected.layer(id);
            const auto& have = document().layer(id);
            if ((want.pixels() == nullptr) != (have.pixels() == nullptr) ||
                (want.mask() == nullptr) != (have.mask() == nullptr)) {
                return false;
            }
            if (want.pixels() != nullptr && !identical(*want.pixels(), *have.pixels())) {
                return false;
            }
            if (want.mask() != nullptr && !identical(*want.mask(), *have.mask())) {
                return false;
            }
        }
        return true;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* image = nullptr;
    SelectionTools* tools = nullptr;
    MoveTools* moves = nullptr;
    MoveTool* tool = nullptr;
    LayerId bottom{};
    LayerId top{};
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

void key(QWidget& widget, int code, Qt::KeyboardModifiers modifiers = {},
         QEvent::Type type = QEvent::KeyPress) {
    QKeyEvent event(type, code, modifiers);
    QApplication::sendEvent(&widget, &event);
}

/// The whole-pixel move between two points of the view, as the tool rounds it.
QPoint whole_move(const ImageView& view, QPointF from, QPointF to) {
    const QPointF delta = view.image_point_at(to) - view.image_point_at(from);
    return {static_cast<int>(std::lround(delta.x())), static_cast<int>(std::lround(delta.y()))};
}

LayerTransform by(QPoint offset) {
    return LayerTransform::translation(static_cast<double>(offset.x()),
                                       static_cast<double>(offset.y()));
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

TEST_CASE("move tool: drags at several zoom levels move the layer by whole pixels",
          "[app][transform][tools]") {
    Fixture fixture("drag");
    ImageView& view = fixture.view();
    SelectionTools& tools = *fixture.tools;
    QAction* action = tools.action(SelectionTool::move);
    REQUIRE(action != nullptr);
    CHECK(action->shortcut() == QKeySequence(Qt::Key_V));
    CHECK(action->objectName() == QStringLiteral("tool_move"));
    CHECK(fixture.window.layer_menu()->actions().contains(action));
    CHECK_FALSE(fixture.window.selection_menu().menu()->actions().contains(action));
    action->trigger();
    QApplication::processEvents();
    CHECK(tools.tool() == SelectionTool::move);
    CHECK(view.cursor().shape() == Qt::SizeAllCursor);
    CHECK(tools.hint().startsWith(QStringLiteral("Move field › Image copy:")));

    const struct {
        const char* name;
        std::function<void()> place;
        QPointF from;
        QPointF to;
    } placements[] = {
        {"fit", [&] { view.zoom_to_fit(); }, QPointF(300.25, 200.5), QPointF(410.75, 130.25)},
        {"3x scrolled",
         [&] {
             view.zoom_actual_pixels();
             view.zoom_by(3.0, QPointF(10.0, 10.0));
             view.center_on(QPointF(200.3, 111.1));
         },
         QPointF(100.0, 100.0), QPointF(37.0, 260.0)},
        {"zoomed out",
         [&] {
             view.zoom_to_fit();
             view.zoom_by(0.5, QPointF(view.width() / 2.0, view.height() / 2.0));
         },
         QPointF(500.0, 300.0), QPointF(520.0, 290.0)},
    };
    std::size_t steps = fixture.document().history_position();
    for (const auto& placement : placements) {
        CAPTURE(placement.name);
        placement.place();
        QApplication::processEvents();
        Document expected = fixture.document();
        const int before = drawn_pixels(view);
        press(view, placement.from);
        move_to(view, (placement.from + placement.to) / 2.0);
        move_to(view, placement.to);
        REQUIRE(fixture.tool->dragging());
        const QPoint offset = whole_move(view, placement.from, placement.to);
        REQUIRE(fixture.tool->offset() == offset);
        CHECK(tools.hint().contains(
            QStringLiteral("by (%1, %2) px").arg(offset.x()).arg(offset.y())));
        // The preview draws the moved layer and its frame over the view.
        QApplication::processEvents();
        CHECK(drawn_pixels(view) > before + 100);
        release(view, placement.to);
        fixture.wait();
        REQUIRE(expected.transform_layer(fixture.top, by(offset)));
        CHECK(fixture.same_layers(expected));
        CHECK(fixture.document().history_position() == ++steps);
        CHECK(fixture.document().history().back().kind == starbench::StepKind::transform_layer);
        CHECK(fixture.document().history().back().description ==
              QStringLiteral("Move the layer 'Image copy' by (%1, %2)")
                  .arg(offset.x())
                  .arg(offset.y())
                  .toStdString());
        CHECK_FALSE(fixture.tool->dragging());
    }

    // Undo and redo give back each state bit for bit.
    const Document moved = fixture.document();
    fixture.run([&] { return fixture.session().undo(fixture.owner()); });
    fixture.run([&] { return fixture.session().redo(fixture.owner()); });
    CHECK(fixture.same_layers(moved));
}

TEST_CASE("move tool: Shift, Escape, clicks and refusals", "[app][transform][tools]") {
    Fixture fixture("keys");
    ImageView& view = fixture.view();
    fixture.tools->set_tool(SelectionTool::move);
    view.zoom_actual_pixels();
    view.center_on(QPointF(180.0, 120.0));
    QApplication::processEvents();
    const QPointF from(200.0, 200.0);

    // Shift keeps the longer direction, also when pressed during the drag.
    Document expected = fixture.document();
    press(view, from);
    move_to(view, from + QPointF(40.0, 12.0));
    CHECK(fixture.tool->offset() == QPoint(40, 12));
    key(view, Qt::Key_Shift, Qt::ShiftModifier);
    CHECK(fixture.tool->offset() == QPoint(40, 0));
    move_to(view, from + QPointF(5.0, -30.0), Qt::ShiftModifier);
    CHECK(fixture.tool->offset() == QPoint(0, -30));
    release(view, from + QPointF(5.0, -30.0), Qt::ShiftModifier);
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(0.0, -30.0)));
    CHECK(fixture.same_layers(expected));
    key(view, Qt::Key_Shift, {}, QEvent::KeyRelease);

    // Escape cancels; a click without dragging moves nothing.
    const std::size_t position = fixture.document().history_position();
    press(view, from);
    move_to(view, from + QPointF(25.0, 25.0));
    REQUIRE(fixture.tool->dragging());
    QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &override);
    CHECK(override.isAccepted());
    key(view, Qt::Key_Escape);
    CHECK_FALSE(fixture.tool->dragging());
    release(view, from + QPointF(25.0, 25.0));
    press(view, from);
    release(view, from + QPointF(1.0, 0.0));
    fixture.wait();
    CHECK(fixture.document().history_position() == position);

    // A hidden layer and an adjustment layer without a mask are refused, and the strip says why.
    fixture.run(
        [&] { return fixture.session().set_layer_visible(fixture.owner(), fixture.top, false); });
    CHECK(fixture.tools->hint().contains(QStringLiteral("is hidden")));
    const std::size_t hidden = fixture.document().history_position();
    press(view, from);
    CHECK_FALSE(fixture.tool->dragging());
    CHECK(fixture.status().contains(QStringLiteral("is hidden")));
    release(view, from + QPointF(30.0, 0.0));
    key(view, Qt::Key_Right);
    fixture.wait();
    CHECK(fixture.document().history_position() == hidden);
    fixture.run([&] {
        return fixture.session().add_adjustment_layer(
            fixture.owner(), starbench::app::test::process("midtone_stretch"),
            starbench::app::test::process("midtone_stretch").default_parameters());
    });
    CHECK(fixture.tools->hint().contains(QStringLiteral("adjustment layer without a mask")));
    press(view, from);
    CHECK_FALSE(fixture.tool->dragging());
    release(view, from + QPointF(30.0, 0.0));

    // With a mask, the adjustment layer's mask moves.
    const LayerId adjustment = fixture.document().active_layer();
    fixture.run(
        [&] { return fixture.session().add_layer_mask(fixture.owner(), adjustment, false); });
    expected = fixture.document();
    press(view, from);
    move_to(view, from + QPointF(-20.0, 7.0));
    release(view, from + QPointF(-20.0, 7.0));
    fixture.wait();
    REQUIRE(expected.transform_layer(adjustment, LayerTransform::translation(-20.0, 7.0)));
    CHECK(fixture.same_layers(expected));

    // The other tools take the left button back.
    fixture.tools->set_tool(SelectionTool::pointer);
    press(view, from);
    CHECK_FALSE(fixture.tool->dragging());
    release(view, from + QPointF(30.0, 0.0));
}

TEST_CASE("move tool: the arrow keys nudge, and nudges during a step are added up",
          "[app][transform][tools]") {
    Fixture fixture("nudge");
    ImageView& view = fixture.view();
    fixture.tools->set_tool(SelectionTool::move);
    QApplication::processEvents();
    Document expected = fixture.document();
    const std::size_t start = fixture.document().history_position();

    // The arrows are taken from the shortcuts while the move tool is chosen.
    QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Left, Qt::NoModifier);
    QApplication::sendEvent(&view, &override);
    CHECK(override.isAccepted());

    key(view, Qt::Key_Right);
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(1.0, 0.0)));
    CHECK(fixture.same_layers(expected));
    key(view, Qt::Key_Down, Qt::ShiftModifier);
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(0.0, 10.0)));
    CHECK(fixture.same_layers(expected));
    CHECK(fixture.document().history_position() == start + 2);

    // Four presses at once: the first starts a step, the other three are added up into one.
    key(view, Qt::Key_Left);
    REQUIRE(fixture.session().busy());
    key(view, Qt::Key_Left);
    key(view, Qt::Key_Up);
    key(view, Qt::Key_Up, Qt::ShiftModifier);
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() && !fixture.tool->moving() &&
               fixture.document().history_position() == start + 4;
    }));
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(-1.0, 0.0)));
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(-1.0, -11.0)));
    CHECK(fixture.same_layers(expected));
    CHECK(fixture.document().history().back().description ==
          "Move the layer 'Image copy' by (-1, -11)");

    // Another tool lets the arrows be.
    fixture.tools->set_tool(SelectionTool::pointer);
    key(view, Qt::Key_Right);
    fixture.wait();
    CHECK(fixture.document().history_position() == start + 4);
}

TEST_CASE("move tool: the arrows nudge wherever the focus is in the main window, except in fields",
          "[app][transform][tools]") {
    Fixture fixture("nudge_focus");
    fixture.tools->set_tool(SelectionTool::move);
    QApplication::processEvents();
    Document expected = fixture.document();
    // Gives the widget the keyboard focus in its active window and sends it an arrow as the
    // focus widget gets one; returns whether the layer moved.
    const auto arrow = [&](QWidget& widget, int code, Qt::KeyboardModifiers modifiers = {}) {
        QWidget* top_level = widget.window();
        top_level->activateWindow();
        REQUIRE(QTest::qWaitForWindowActive(top_level));
        widget.setFocus(Qt::OtherFocusReason);
        QApplication::processEvents();
        QWidget* focus = QApplication::focusWidget();
        REQUIRE(focus != nullptr);
        REQUIRE((focus == &widget || widget.isAncestorOf(focus) || focus->isAncestorOf(&widget)));
        const auto pixels = fixture.document().layer(fixture.top).pixels();
        QKeyEvent override(QEvent::ShortcutOverride, code, modifiers);
        QApplication::sendEvent(focus, &override);
        key(*focus, code, modifiers);
        key(*focus, code, modifiers, QEvent::KeyRelease);
        fixture.wait();
        return fixture.document().layer(fixture.top).pixels() != pixels;
    };

    // The layers list, the move tool's bar and the image: the layer moves.
    auto* list = fixture.window.findChild<QAbstractItemView*>(QStringLiteral("layers_list"));
    REQUIRE(list != nullptr);
    CHECK(arrow(*list, Qt::Key_Right));
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(1.0, 0.0)));
    CHECK(fixture.same_layers(expected));
    CHECK(arrow(*fixture.tools->tool_bar(SelectionTool::move), Qt::Key_Up, Qt::ShiftModifier));
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(0.0, -10.0)));
    CHECK(fixture.same_layers(expected));
    CHECK(arrow(fixture.view(), Qt::Key_Left));
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(-1.0, 0.0)));
    CHECK(fixture.same_layers(expected));

    // Fields keep their arrows: a number field, a drop-down list, the name editor.
    for (const char* name : {"layers_opacity", "layers_blend_mode"}) {
        CAPTURE(name);
        auto* field = fixture.window.findChild<QWidget*>(QString::fromLatin1(name));
        REQUIRE(field != nullptr);
        CHECK_FALSE(arrow(*field, Qt::Key_Left));
        CHECK_FALSE(arrow(*field, Qt::Key_Right));
    }
    CHECK(fixture.same_layers(expected));
    // Other lists keep them too: the history.
    auto* history = fixture.window.findChild<QAbstractItemView*>(QStringLiteral("history_list"));
    REQUIRE(history != nullptr);
    // (Up and Down there step through the states: history_panel_test.)
    CHECK_FALSE(arrow(*history, Qt::Key_Left));
    CHECK_FALSE(arrow(*history, Qt::Key_Right));
    list->setFocus(Qt::OtherFocusReason);
    list->setCurrentIndex(list->model()->index(0, 0));
    list->edit(list->currentIndex());
    QApplication::processEvents();
    auto* editor = list->findChild<QLineEdit*>();
    REQUIRE(editor != nullptr);
    CHECK_FALSE(arrow(*editor, Qt::Key_Left));
    CHECK_FALSE(arrow(*editor, Qt::Key_Right));
    CHECK(fixture.same_layers(expected));
    key(*editor, Qt::Key_Escape);
    QApplication::processEvents();

    // Not while another tool is chosen, nor in another window, nor while the Free Transform
    // window is open: there the arrows on the image move its frame.
    fixture.tools->set_tool(SelectionTool::pointer);
    CHECK_FALSE(arrow(*list, Qt::Key_Right));
    fixture.tools->set_tool(SelectionTool::move);
    TransformWindow& window = fixture.moves->transform_window();
    fixture.moves->free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return window.isVisible(); }));
    auto* field = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_x"));
    REQUIRE(field != nullptr);
    CHECK_FALSE(arrow(*field, Qt::Key_Right));
    CHECK_FALSE(arrow(*list, Qt::Key_Right));
    CHECK_FALSE(arrow(fixture.view(), Qt::Key_Right));
    CHECK(window.transform() == LayerTransform::translation(1.0, 0.0));
    window.cancel();
    CHECK(fixture.same_layers(expected));
    CHECK(arrow(*list, Qt::Key_Down));
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::translation(0.0, 1.0)));
    CHECK(fixture.same_layers(expected));
}

TEST_CASE("layer menu: the flips and the rotations of Layer > Transform",
          "[app][transform][menu]") {
    Fixture fixture("menu");
    MoveTools& moves = *fixture.moves;
    QMenu* menu = moves.transform_menu();
    REQUIRE(menu != nullptr);
    CHECK(fixture.window.layer_menu()->actions().contains(menu->menuAction()));
    CHECK(moves.free_transform_action()->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_T));
    for (QAction* action : {moves.free_transform_action(), moves.flip_horizontally_action(),
                            moves.flip_vertically_action(), moves.rotate_clockwise_action(),
                            moves.rotate_anticlockwise_action(), moves.rotate_half_turn_action()}) {
        CAPTURE(action->text().toStdString());
        CHECK(menu->actions().contains(action));
        CHECK(action->isEnabled());
        CHECK_FALSE(action->statusTip().isEmpty());
    }
    const struct {
        QAction* action;
        LayerTransform transform;
        const char* description;
    } commands[] = {
        {moves.flip_horizontally_action(), LayerTransform::flip(true),
         "Flip the layer 'Image copy' horizontally"},
        {moves.flip_vertically_action(), LayerTransform::flip(false),
         "Flip the layer 'Image copy' vertically"},
        {moves.rotate_clockwise_action(), LayerTransform::rotation_by(90.0),
         "Rotate the layer 'Image copy' by 90° clockwise"},
        {moves.rotate_anticlockwise_action(), LayerTransform::rotation_by(-90.0),
         "Rotate the layer 'Image copy' by 90° anticlockwise"},
        {moves.rotate_half_turn_action(), LayerTransform::rotation_by(180.0),
         "Rotate the layer 'Image copy' by 180°"},
    };
    const Document original = fixture.document();
    Document expected = original;
    for (const auto& command : commands) {
        CAPTURE(command.description);
        command.action->trigger();
        fixture.wait();
        REQUIRE(expected.transform_layer(fixture.top, command.transform));
        CHECK(fixture.same_layers(expected));
        CHECK(fixture.document().history().back().description == command.description);
    }
    // The bottom layer too: it has no transparency, so what it no longer covers turns black.
    REQUIRE(fixture.session().set_active_layer(fixture.owner(), fixture.bottom));
    moves.rotate_clockwise_action()->trigger();
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.bottom, LayerTransform::rotation_by(90.0)));
    CHECK(fixture.same_layers(expected));
    CHECK(fixture.document().layer(fixture.bottom).mask() == nullptr);

    // Undo back to the start gives the layers back bit for bit, and redo the last state.
    const Document last = fixture.document();
    for (std::size_t i = 0; i < 6; ++i) {
        fixture.run([&] { return fixture.session().undo(fixture.owner()); });
    }
    CHECK(fixture.same_layers(original));
    for (std::size_t i = 0; i < 6; ++i) {
        fixture.run([&] { return fixture.session().redo(fixture.owner()); });
    }
    CHECK(fixture.same_layers(last));

    // A hidden layer is refused with the reason in the status line.
    fixture.run([&] {
        return fixture.session().set_layer_visible(fixture.owner(), fixture.bottom, false);
    });
    const std::size_t position = fixture.document().history_position();
    moves.flip_horizontally_action()->trigger();
    fixture.wait();
    CHECK(fixture.document().history_position() == position);
    CHECK(fixture.status().contains(QStringLiteral("is hidden")));
}

TEST_CASE("free transform: the fields, the preview, Apply and Cancel", "[app][transform][window]") {
    Fixture fixture("window");
    MoveTools& moves = *fixture.moves;
    TransformWindow& window = moves.transform_window();
    CHECK_FALSE(window.isVisible());
    moves.free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return window.isVisible(); }));
    CHECK(window.target() == fixture.image);
    auto* target = window.findChild<QLabel*>(QStringLiteral("transform_target"));
    auto* problem = window.findChild<QLabel*>(QStringLiteral("transform_problem"));
    auto* apply = window.findChild<QPushButton*>(QStringLiteral("transform_apply"));
    auto* cancel = window.findChild<QPushButton*>(QStringLiteral("transform_cancel"));
    auto* x = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_x"));
    auto* y = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_y"));
    auto* width = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_width"));
    auto* height = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_height"));
    auto* link = window.findChild<QCheckBox*>(QStringLiteral("transform_link"));
    auto* rotation = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_rotation"));
    auto* interpolation = window.findChild<QComboBox*>(QStringLiteral("transform_interpolation"));
    for (QWidget* widget : std::initializer_list<QWidget*>{
             target, problem, apply, cancel, x, y, width, height, link, rotation, interpolation}) {
        REQUIRE(widget != nullptr);
    }
    CHECK(target->text() == QStringLiteral("Layer: field › Image copy"));
    CHECK(interpolation->count() == 4);
    CHECK(window.interpolation() == Interpolation::lanczos3);

    // Unchanged fields change nothing, so Apply waits.
    CHECK_FALSE(apply->isEnabled());
    CHECK(problem->text().contains(QStringLiteral("change nothing")));
    auto* overlay = fixture.view().findChild<QWidget*>(QStringLiteral("transform_overlay"));
    REQUIRE(overlay != nullptr);
    CHECK(overlay->isVisible());

    // The fields make the transform; linked, the height follows the width.
    x->setValue(12.5);
    y->setValue(-3.0);
    link->setChecked(true);
    width->setValue(80.0);
    CHECK(height->value() == 80.0);
    rotation->setValue(12.5);
    window.set_interpolation(Interpolation::bicubic);
    LayerTransform wanted;
    wanted.dx = 12.5;
    wanted.dy = -3.0;
    wanted.scale_x = 0.8;
    wanted.scale_y = 0.8;
    wanted.rotation = 12.5;
    CHECK(window.transform() == wanted);
    CHECK(apply->isEnabled());
    CHECK(problem->text().isEmpty());
    // The preview draws the frame where the transform places it.
    QApplication::processEvents();
    CHECK(drawn_pixels(fixture.view()) > 200);

    // A width of 0 cannot be applied; unlinked, the height stays.
    link->setChecked(false);
    width->setValue(0.0);
    CHECK(height->value() == 80.0);
    CHECK_FALSE(apply->isEnabled());
    CHECK(problem->text().contains(QStringLiteral("at least 1 %")));
    width->setValue(-80.0);
    wanted.scale_x = -0.8;
    CHECK(window.transform() == wanted);

    // Apply: one step, as the engine computes it; the window closes.
    Document expected = fixture.document();
    apply->click();
    CHECK_FALSE(window.isVisible());
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.top, wanted, Interpolation::bicubic));
    CHECK(fixture.same_layers(expected));
    CHECK(fixture.document().history().back().description.starts_with(
        "Transform the layer 'Image copy' ("));
    REQUIRE(wait_until([&] {
        return fixture.view().findChild<QWidget*>(QStringLiteral("transform_overlay")) == nullptr;
    }));

    // Opening again starts from no change; Cancel changes nothing, nor does Escape.
    const std::size_t position = fixture.document().history_position();
    moves.free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return window.isVisible(); }));
    CHECK(window.transform() == LayerTransform{});
    rotation->setValue(45.0);
    cancel->click();
    CHECK_FALSE(window.isVisible());
    moves.free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return window.isVisible(); }));
    rotation->setValue(45.0);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&window, &escape);
    CHECK_FALSE(window.isVisible());
    fixture.wait();
    CHECK(fixture.document().history_position() == position);

    // Enter applies; a hidden layer is named as the reason.
    moves.free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return window.isVisible(); }));
    window.set_transform(LayerTransform::flip(false));
    expected = fixture.document();
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(&window, &enter);
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::flip(false)));
    CHECK(fixture.same_layers(expected));
    fixture.run(
        [&] { return fixture.session().set_layer_visible(fixture.owner(), fixture.top, false); });
    moves.free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return window.isVisible(); }));
    window.set_transform(LayerTransform::translation(5.0, 5.0));
    CHECK_FALSE(apply->isEnabled());
    CHECK(problem->text().contains(QStringLiteral("is hidden")));
    CHECK_FALSE(window.apply());
    window.cancel();
}

TEST_CASE("free transform: messages come and go in one place that keeps its size",
          "[app][transform][window]") {
    Fixture fixture("messages");
    MoveTools& moves = *fixture.moves;
    TransformWindow& window = moves.transform_window();
    moves.free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return window.isVisible(); }));
    auto* place = window.findChild<QWidget*>(QStringLiteral("transform_messages"));
    auto* problem = window.findChild<QLabel*>(QStringLiteral("transform_problem"));
    auto* note = window.findChild<QLabel*>(QStringLiteral("transform_note"));
    auto* apply = window.findChild<QPushButton*>(QStringLiteral("transform_apply"));
    auto* width = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_width"));
    for (QWidget* widget : std::initializer_list<QWidget*>{place, problem, note, apply, width}) {
        REQUIRE(widget != nullptr);
    }
    QApplication::processEvents();
    const QSize size = window.size();
    const QRect place_rect = place->geometry();
    const QPoint button = apply->mapTo(&window, QPoint(0, 0));
    // As many lines as the longest message takes, and no more: no empty room above the buttons.
    const int lines = place->height() / place->fontMetrics().lineSpacing();
    CHECK(lines >= 2);
    CHECK(lines <= 4);
    const auto same_place = [&] {
        QApplication::processEvents();
        CHECK(window.size() == size);
        CHECK(place->geometry() == place_rect);
        CHECK(apply->mapTo(&window, QPoint(0, 0)) == button);
        // One message at a time, in the place.
        CHECK(problem->isVisible() != note->isVisible());
        CHECK(problem->geometry() == place->rect());
        CHECK(note->geometry() == place->rect());
    };

    // Unchanged: the problem.
    CHECK(problem->isVisible());
    CHECK(problem->text().contains(QStringLiteral("change nothing")));
    same_place();
    // A change: what Apply and Cancel do, in the same place.
    width->setValue(80.0);
    CHECK_FALSE(problem->isVisible());
    CHECK(note->isVisible());
    CHECK(note->text().contains(QStringLiteral("Apply")));
    same_place();
    // A width of 0: a problem again; then a change that can be applied.
    width->setValue(0.0);
    CHECK(problem->isVisible());
    same_place();
    width->setValue(50.0);
    CHECK(note->isVisible());
    same_place();
    window.cancel();
}
