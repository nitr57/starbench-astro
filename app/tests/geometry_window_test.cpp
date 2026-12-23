// SPDX-License-Identifier: GPL-3.0-or-later

// The process windows of Crop, Rotate and Resample (geometry_panel.h, crop_frame.h), driven with
// synthetic mouse and key events in a real main window: the result line, which keeps the window's
// size; the Crop frame on the image, following the fields and the fields following it, each kind
// of drag with and without Shift, Escape during a drag and after it, Enter applying, presses away
// from the frame left to the image, and no frame while the preview is on; and the frame's
// geometry without widgets.

#include "app_test_support.h"
#include "crop_frame.h"
#include "floating_process_window.h"
#include "geometry_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "small_widgets.h"
#include "test_support.h"

#include <starbench/common_area.h>
#include <starbench/document.h>
#include <starbench/image_io.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QTest>
#include <QThreadPool>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>

using starbench::ParameterSet;
using starbench::app::CropDrag;
using starbench::app::CropFrame;
using starbench::app::CropGrip;
using starbench::app::GeometryPanel;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t image_width = 360;
constexpr std::size_t image_height = 240;

const starbench::Process& process(const char* identifier) {
    return starbench::app::test::process(identifier);
}

/// A main window with one colour image open at 100 %, and the window of a process open on it.
struct Fixture {
    Fixture(const char* name, const char* identifier,
            const std::optional<starbench::Image>& picture = std::nullopt)
        : directory(starbench::test::fresh_directory(std::string("app_geometry_") + name)),
          settings(QStringLiteral("geometry-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(
            picture ? *picture
                    : starbench::app::test::linear_image(image_width, image_height, 3, 5),
            directory / "field.fits");
        window.open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        image->view().zoom_actual_pixels();
        processes = window.open_process_window(process(identifier));
        REQUIRE(processes != nullptr);
        REQUIRE(wait_until([&] { return processes->isVisible(); }));
        panel = processes->geometry_panel();
        REQUIRE(panel != nullptr);
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    [[nodiscard]] QWidget* overlay() const {
        return view().findChild<QWidget*>(QStringLiteral("crop_overlay"));
    }
    [[nodiscard]] ParameterSet parameters() const { return processes->form().parameters(); }
    void set(const ParameterSet& parameters) const {
        processes->form().set_parameters(parameters);
        QApplication::processEvents();
    }
    /// The widget point of an image point.
    [[nodiscard]] QPointF at(QPointF image_point) const {
        return view().widget_point_of(image_point);
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* image = nullptr;
    ProcessWindow* processes = nullptr;
    GeometryPanel* panel = nullptr;
};

void send(QWidget& widget, QEvent::Type type, QPointF position, Qt::MouseButton button,
          Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = {}) {
    QMouseEvent event(type, position, widget.mapToGlobal(position), button, buttons, modifiers);
    QApplication::sendEvent(&widget, &event);
}

/// A drag with the left button from one point to another of the widget, in two moves.
void drag(QWidget& widget, QPointF from, QPointF to, Qt::KeyboardModifiers modifiers = {}) {
    send(widget, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton, modifiers);
    send(widget, QEvent::MouseMove, (from + to) / 2.0, Qt::NoButton, Qt::LeftButton, modifiers);
    send(widget, QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton, modifiers);
    send(widget, QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton, modifiers);
}

/// Sends a key as the focus widget gets it: first as a possible shortcut, then pressed; returns
/// whether the shortcut was taken.
bool key(QWidget& widget, int code) {
    QKeyEvent override(QEvent::ShortcutOverride, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &override);
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
    return override.isAccepted();
}

ParameterSet rectangle(std::int64_t left, std::int64_t top, std::int64_t width,
                       std::int64_t height) {
    ParameterSet set = process("crop").default_parameters();
    set.set("left", left);
    set.set("top", top);
    set.set("width", width);
    set.set("height", height);
    return set;
}

} // namespace

TEST_CASE("crop frame: geometry, drags and the parameters of a frame", "[app][geometry]") {
    using starbench::app::crop_frame;
    using starbench::app::crop_parameters_for;
    using starbench::app::dragged_crop_frame;
    // The default crop keeps the whole image.
    auto frame = crop_frame(process("crop").default_parameters(), 360, 240);
    REQUIRE(frame.has_value());
    CHECK(*frame == CropFrame{{180.0, 120.0}, 360.0, 240.0, 0.0});
    // A rectangle, and a turned frame: its corners turned anticlockwise on the screen.
    frame = crop_frame(rectangle(10, 20, 100, 50), 360, 240);
    REQUIRE(frame.has_value());
    CHECK(*frame == CropFrame{{60.0, 45.0}, 100.0, 50.0, 0.0});
    const CropFrame turned{{100.0, 100.0}, 40.0, 20.0, 90.0};
    const auto corners = turned.corners();
    CHECK(corners[0].x() == Catch::Approx(90.0));
    CHECK(corners[0].y() == Catch::Approx(120.0));
    ParameterSet set = crop_parameters_for(process("crop").default_parameters(), turned, 360, 240);
    CHECK(set.choice("mode") == "turned");
    CHECK(set.integer("turned_width") == 40);
    CHECK(set.real("angle") == 90.0);
    CHECK(*crop_frame(set, 360, 240) == turned);
    // An upright frame becomes a rectangle on the image, in whole pixels.
    set = crop_parameters_for(set, CropFrame{{-10.0, 100.0}, 60.4, 30.0, 0.0}, 360, 240);
    CHECK(set.choice("mode") == "rectangle");
    CHECK(set.integer("left") == 0);
    CHECK(set.integer("width") == 20);
    CHECK(set.integer("top") == 85);
    CHECK(set.integer("height") == 30);

    // A corner follows the pointer, the opposite one stays; with Shift the proportions stay.
    const CropFrame start{{60.0, 45.0}, 100.0, 50.0, 0.0};
    CropDrag corner{{CropGrip::resize, 4}, start, {110.0, 70.0}};
    CropFrame moved = dragged_crop_frame(corner, {130.3, 61.0}, false, 360, 240);
    CHECK(moved == CropFrame{{70.0, 40.5}, 120.0, 41.0, 0.0});
    moved = dragged_crop_frame(corner, {210.0, 70.0}, true, 360, 240);
    CHECK(moved.width / moved.height == Catch::Approx(2.0).epsilon(0.02));
    CHECK(moved.centre.x() - moved.width / 2.0 == 10.0);
    // An edge changes one side; a move stays on the image.
    const CropDrag edge{{CropGrip::resize, 3}, start, {110.0, 45.0}};
    CHECK(dragged_crop_frame(edge, {90.0, 300.0}, false, 360, 240) ==
          CropFrame{{50.0, 45.0}, 80.0, 50.0, 0.0});
    const CropDrag move{{CropGrip::move, -1}, start, {60.0, 45.0}};
    CHECK(dragged_crop_frame(move, {0.0, 47.2}, false, 360, 240).centre == QPointF(50.0, 47.0));
    CHECK(dragged_crop_frame(move, {75.0, 80.0}, true, 360, 240).centre == QPointF(60.0, 80.0));
    // Turning by the pointer's angle about the centre: a quarter turn up from the right.
    const CropDrag turn{{CropGrip::rotate, -1}, start, {200.0, 45.0}};
    CHECK(dragged_crop_frame(turn, {60.0, -100.0}, false, 360, 240).angle == 90.0);
    CHECK(dragged_crop_frame(turn, {200.0, 20.0}, true, 360, 240).angle == 15.0);
}

TEST_CASE("crop window: the frame on the image follows the fields and drags", "[app][geometry]") {
    Fixture fixture("crop", "crop");
    QWidget* overlay = fixture.overlay();
    REQUIRE(overlay != nullptr);
    REQUIRE(fixture.panel->frame().has_value());
    CHECK(*fixture.panel->frame() == CropFrame{{180.0, 120.0}, 360.0, 240.0, 0.0});
    CHECK(fixture.panel->result_line()->text().startsWith(
        QStringLiteral("Result: 360 × 240 pixels")));

    // Fields to the frame.
    fixture.set(rectangle(40, 30, 200, 120));
    CHECK(*fixture.panel->frame() == CropFrame{{140.0, 90.0}, 200.0, 120.0, 0.0});
    CHECK(fixture.panel->result_line()->text().startsWith(
        QStringLiteral("Result: 200 × 120 pixels")));
    CHECK(fixture.panel->result_line()->text().contains(QStringLiteral("copied")));

    // The bottom right corner: the fields follow the drag at once.
    drag(*overlay, fixture.at({240.0, 150.0}), fixture.at({300.0, 170.0}));
    CHECK(fixture.parameters() == rectangle(40, 30, 260, 140));
    // Inside moves; with Shift straight.
    drag(*overlay, fixture.at({100.0, 100.0}), fixture.at({110.0, 103.0}), Qt::ShiftModifier);
    CHECK(fixture.parameters() == rectangle(50, 30, 260, 140));
    // Just outside a corner turns it: the mode becomes the turned rectangle.
    const QPointF outside = fixture.at({310.0, 30.0}) + QPointF(12.0, -12.0);
    CHECK(fixture.panel->target_at(outside).grip == CropGrip::rotate);
    drag(*overlay, outside, fixture.at({180.0, -200.0}), Qt::ShiftModifier);
    ParameterSet now = fixture.parameters();
    CHECK(now.choice("mode") == "turned");
    CHECK(std::fmod(now.real("angle"), 15.0) == 0.0);
    CHECK(now.real("angle") != 0.0);
    CHECK(now.integer("turned_width") == 260);
    CHECK(fixture.panel->result_line()->text().contains(QStringLiteral("Lanczos-3")));
    // Far away from the frame a press is the image's.
    CHECK(fixture.panel->target_at(fixture.at({355.0, 235.0})).grip == CropGrip::none);

    // Escape during a drag takes it back; after it, the changes on the image since the fields
    // were last set.
    const QPointF inside = fixture.at({180.0, 100.0});
    send(*overlay, QEvent::MouseButtonPress, inside, Qt::LeftButton, Qt::LeftButton);
    send(*overlay, QEvent::MouseMove, inside + QPointF(20.0, 20.0), Qt::NoButton, Qt::LeftButton);
    CHECK(fixture.parameters() != now);
    CHECK(fixture.panel->dragging());
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK(fixture.parameters() == now);
    send(*overlay, QEvent::MouseButtonRelease, inside, Qt::LeftButton, Qt::NoButton);
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK(fixture.parameters() == rectangle(40, 30, 200, 120));
    // Nothing more to take back: Escape is the image window's again.
    CHECK_FALSE(key(fixture.view(), Qt::Key_Escape));

    // Settings the image refuses: no frame, and a dash for the result.
    fixture.set(rectangle(400, 0, 10, 10));
    CHECK(fixture.overlay() == nullptr);
    CHECK(fixture.panel->result_line()->text() == QStringLiteral("Result: –"));
    fixture.set(rectangle(40, 30, 200, 120));
    REQUIRE(fixture.overlay() != nullptr);

    // No frame while the preview shows the result.
    fixture.processes->set_preview(true);
    QApplication::processEvents();
    CHECK(fixture.overlay() == nullptr);
    fixture.processes->set_preview(false);
    QApplication::processEvents();
    REQUIRE(fixture.overlay() != nullptr);

    // Enter applies the frame dragged on the image; before a drag it is the image window's.
    CHECK_FALSE(key(fixture.view(), Qt::Key_Return));
    CHECK(fixture.session().document().width() == image_width);
    drag(*fixture.overlay(), fixture.at({240.0, 150.0}), fixture.at({250.0, 160.0}));
    CHECK(fixture.parameters() == rectangle(40, 30, 210, 130));
    CHECK(key(fixture.view(), Qt::Key_Return));
    REQUIRE(wait_until(
        [&] { return !fixture.session().busy() && fixture.session().document().width() == 210; }));
    CHECK(fixture.session().document().height() == 130);
}

TEST_CASE("crop window: a click on the frame keeps a border around the image", "[app][geometry]") {
    Fixture fixture("crop_click", "crop");
    ParameterSet margins = process("crop").default_parameters();
    margins.set("mode", std::string("margins"));
    margins.set("margin_left", std::int64_t{10});
    margins.set("margin_right", std::int64_t{10});
    fixture.set(margins);
    REQUIRE(fixture.overlay() != nullptr);
    const QPointF inside = fixture.at({180.0, 120.0});
    drag(*fixture.overlay(), inside, inside);
    CHECK(fixture.parameters() == margins);
    // With Shift too, beside the middle of the handle on the right edge.
    const QPointF handle = fixture.at({image_width + 10.0, image_height / 2.0}) + QPointF(4.0, 0.0);
    drag(*fixture.overlay(), handle, handle, Qt::ShiftModifier);
    CHECK(fixture.parameters() == margins);
    // A drag that comes back to where it began changes nothing either.
    send(*fixture.overlay(), QEvent::MouseButtonPress, inside, Qt::LeftButton, Qt::LeftButton);
    send(*fixture.overlay(), QEvent::MouseMove, inside + QPointF(20.0, 0.0), Qt::NoButton,
         Qt::LeftButton);
    CHECK(fixture.parameters().choice("mode") == "rectangle");
    send(*fixture.overlay(), QEvent::MouseMove, inside, Qt::NoButton, Qt::LeftButton);
    CHECK(fixture.parameters() == margins);
    // Escape takes a drag in progress back to them.
    send(*fixture.overlay(), QEvent::MouseMove, inside + QPointF(20.0, 0.0), Qt::NoButton,
         Qt::LeftButton);
    CHECK(fixture.parameters() != margins);
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK(fixture.parameters() == margins);
}

TEST_CASE("crop window: a drag takes over the frame of Margins and Canvas size",
          "[app][geometry]") {
    Fixture fixture("crop_border", "crop");
    // Margins that cut: 40 columns left, 60 right, 30 rows above and 50 below leave 260 x 160.
    ParameterSet margins = process("crop").default_parameters();
    margins.set("mode", std::string("margins"));
    margins.set("margin_left", std::int64_t{-40});
    margins.set("margin_right", std::int64_t{-60});
    margins.set("margin_top", std::int64_t{-30});
    margins.set("margin_bottom", std::int64_t{-50});
    fixture.set(margins);
    REQUIRE(fixture.overlay() != nullptr);
    CHECK(*fixture.panel->frame() == CropFrame{{170.0, 110.0}, 260.0, 160.0, 0.0});
    const auto same_place = [&](std::int64_t left, std::int64_t top, std::int64_t width,
                                std::int64_t height) {
        const ParameterSet now = fixture.parameters();
        CHECK(now.choice("mode") == "rectangle");
        CHECK(now.integer("left") == left);
        CHECK(now.integer("top") == top);
        CHECK(now.integer("width") == width);
        CHECK(now.integer("height") == height);
    };
    // A click keeps the mode; the corner at the bottom right dragged by (20, -10), and a move by
    // (-15, 12), set the rectangle that the frame shows.
    drag(*fixture.overlay(), fixture.at({170.0, 110.0}), fixture.at({170.0, 110.0}));
    CHECK(fixture.parameters() == margins);
    drag(*fixture.overlay(), fixture.at({300.0, 190.0}), fixture.at({320.0, 180.0}));
    same_place(40, 30, 280, 150);
    fixture.set(margins);
    drag(*fixture.overlay(), fixture.at({170.0, 110.0}), fixture.at({155.0, 122.0}));
    same_place(25, 42, 260, 160);

    // A canvas of 200 x 100 about the centre of the 360 x 240 image.
    ParameterSet canvas = process("crop").default_parameters();
    canvas.set("mode", std::string("canvas"));
    canvas.set("canvas_width", std::int64_t{200});
    canvas.set("canvas_height", std::int64_t{100});
    fixture.set(canvas);
    REQUIRE(fixture.overlay() != nullptr);
    CHECK(*fixture.panel->frame() == CropFrame{{180.0, 120.0}, 200.0, 100.0, 0.0});
    drag(*fixture.overlay(), fixture.at({180.0, 120.0}), fixture.at({180.0, 120.0}));
    CHECK(fixture.parameters() == canvas);
    drag(*fixture.overlay(), fixture.at({180.0, 120.0}), fixture.at({200.0, 110.0}));
    same_place(100, 60, 200, 100);

    // One larger than the image keeps its border at a click; a drag ends on the image, where the
    // rectangle has to lie.
    canvas.set("canvas_width", std::int64_t{400});
    canvas.set("canvas_height", std::int64_t{280});
    fixture.set(canvas);
    REQUIRE(fixture.overlay() != nullptr);
    CHECK(*fixture.panel->frame() == CropFrame{{180.0, 120.0}, 400.0, 280.0, 0.0});
    drag(*fixture.overlay(), fixture.at({180.0, 120.0}), fixture.at({180.0, 120.0}));
    CHECK(fixture.parameters() == canvas);
    drag(*fixture.overlay(), fixture.at({180.0, 120.0}), fixture.at({190.0, 120.0}));
    CHECK(fixture.parameters().choice("mode") == "rectangle");
    CHECK(fixture.panel->frame()->width <= 360.0);
}

TEST_CASE("crop window: To the Area All Frames Cover takes the record or the samples",
          "[app][geometry]") {
    // A stack that records its area: the line says it, the button sets the rectangle, and
    // applying it crops the image to that rectangle.
    starbench::Image stack = starbench::app::test::linear_image(image_width, image_height, 3, 5);
    starbench::CommonArea area;
    area.rectangle = {20, 10, 300, 200};
    area.width = image_width;
    area.height = image_height;
    area.frames = 12;
    area.required = 11;
    starbench::write_common_area(stack.metadata(), area);
    {
        Fixture fixture("common_area", "crop", stack);
        auto* button =
            fixture.processes->findChild<QPushButton*>(QStringLiteral("common_area_button"));
        auto* line = fixture.processes->findChild<QLabel*>(QStringLiteral("common_area_line"));
        REQUIRE(button != nullptr);
        REQUIRE(line != nullptr);
        CHECK(button->isEnabled());
        CHECK(
            line->text().contains(QStringLiteral("300 × 200 pixels from 20, 10, where 11 of its 12 "
                                                 "frames have data")));
        button->click();
        QApplication::processEvents();
        CHECK(fixture.parameters() == rectangle(20, 10, 300, 200));
        fixture.processes->apply();
        REQUIRE(wait_until([&] {
            return !fixture.session().busy() && fixture.session().document().width() == 300;
        }));
        CHECK(fixture.session().document().height() == 200);
        // The record moved with the crop: it now covers the whole image.
        const auto moved =
            starbench::read_common_area(fixture.session().document().metadata(), 300, 200);
        REQUIRE(moved.has_value());
        CHECK(moved->rectangle == starbench::PixelRectangle{0, 0, 300, 200});
    }

    // An image that records none: the samples, here a border without values on the left.
    starbench::Image mosaic = starbench::app::test::linear_image(image_width, image_height, 3, 5);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < image_height; ++y) {
            for (std::size_t x = 0; x < 30; ++x) {
                mosaic.at(x, y, c) = std::numeric_limits<float>::quiet_NaN();
            }
        }
    }
    Fixture samples("common_area_samples", "crop", mosaic);
    auto* search = samples.processes->findChild<QPushButton*>(QStringLiteral("common_area_button"));
    auto* said = samples.processes->findChild<QLabel*>(QStringLiteral("common_area_line"));
    REQUIRE(search != nullptr);
    REQUIRE(said != nullptr);
    CHECK(said->text().startsWith(QStringLiteral("The image records no area all frames cover.")));
    search->click();
    QApplication::processEvents();
    CHECK(samples.parameters() == rectangle(30, 0, 330, 240));
    CHECK(said->text().startsWith(QStringLiteral("From the samples: 330 × 240 pixels from 30, 0, "
                                                 "without the pixels without a value")));
}

TEST_CASE("resample window: the result line says the size and keeps the window's size",
          "[app][geometry]") {
    Fixture fixture("resample", "resample");
    CHECK(fixture.overlay() == nullptr);
    QWidget* frame = fixture.window.floating_window_of(fixture.processes);
    REQUIRE(frame != nullptr);
    ParameterSet set = fixture.parameters();
    set.set("scale", 50.0);
    fixture.set(set);
    const QSize before = frame->size();
    const QString text = fixture.panel->result_line()->text();
    CHECK(text.startsWith(QStringLiteral("Result: 180 × 120 pixels")));
    CHECK(text.contains(QStringLiteral("Mitchell-Netravali")));
    set.set("size_by", std::string("integer_reduction"));
    set.set("factor", std::int64_t{3});
    fixture.set(set);
    CHECK(fixture.panel->result_line()->text().contains(QStringLiteral("blocks of 3 × 3")));
    CHECK(frame->size() == before);
    set.set("size_by", std::string("width_and_height"));
    set.set("width", std::int64_t{12345});
    set.set("height", std::int64_t{10});
    fixture.set(set);
    CHECK(fixture.panel->result_line()->text().startsWith(
        QStringLiteral("Result: 12345 × 10 pixels")));
    CHECK(frame->size() == before);
}
