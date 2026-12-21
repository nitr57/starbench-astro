// SPDX-License-Identifier: GPL-3.0-or-later

// The Free Transform window on the image (transform_window.h, transform_preview.h,
// transform_handles.h), driven with synthetic mouse and key events in a real main window: the
// live preview (transformed pixels in the view, exactly the result for a whole-pixel move at
// 100 %, nothing in the history, Cancel giving the view back bit for bit, a newer request
// replacing a waiting one, closing the image while it computes, Preview switched off, groups
// below, above and around the moved layer, and a group refused with the reason), the
// centre with its nine points, its fields and its marker, each kind of handle with and without
// Shift, Escape during a drag, and Enter, Escape and the arrows while the image has the focus.

#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "move_tool.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "test_support.h"
#include "transform_handles.h"
#include "transform_preview.h"
#include "transform_window.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/layer_transform.h>
#include <starbench/selection_shape.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QTest>
#include <QThreadPool>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using starbench::Document;
using starbench::Image;
using starbench::Interpolation;
using starbench::LayerId;
using starbench::LayerTransform;
using starbench::ShapePoint;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::MoveTools;
using starbench::app::SelectionOverlay;
using starbench::app::SelectionTool;
using starbench::app::SelectionTools;
using starbench::app::TransformGrip;
using starbench::app::TransformPreview;
using starbench::app::TransformWindow;
using starbench::app::test::hint_shown;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t image_width = 360;
constexpr std::size_t image_height = 240;

/// A main window with one colour image open, its layer duplicated and the copy flipped, so that
/// a move of the copy shows; the Free Transform window open on the copy.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_free_transform_") + name)),
          settings(QStringLiteral("free-transform-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(starbench::app::test::linear_image(image_width, image_height, 3, 7),
                              directory / "field.fits");
        window.open_files({QString::fromStdString((directory / "field.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        tools = &window.selection_menu().tools();
        moves = &tools->move_tools();
        transform = &moves->transform_window();
        bottom = document().active_layer();
        run([&] { return session().duplicate_layer(owner(), bottom); });
        top = document().active_layer();
        run([&] {
            return session().transform_layer(owner(), top, LayerTransform::flip(true),
                                             Interpolation::lanczos3);
        });
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    [[nodiscard]] const Document& document() const { return session().document(); }
    [[nodiscard]] QObject* owner() const { return tools->owner(); }
    [[nodiscard]] TransformPreview& preview() const { return transform->preview(); }
    [[nodiscard]] QWidget* overlay() const {
        return view().findChild<QWidget*>(QStringLiteral("transform_overlay"));
    }

    void wait() const {
        REQUIRE(wait_until([&] { return !session().busy(); }));
        QApplication::processEvents();
    }

    void run(const std::function<bool()>& start) const {
        REQUIRE(start());
        wait();
    }

    /// Opens the window and waits until it shows.
    void open() const {
        moves->free_transform_action()->trigger();
        REQUIRE(wait_until([&] { return transform->isVisible(); }));
        QApplication::processEvents();
    }

    /// Waits until the preview of the window's transform is shown on the view.
    void wait_for_preview() const {
        REQUIRE(wait_until([&] {
            return preview().shown_transform() == transform->transform() && !preview().busy();
        }));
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
    SelectionTools* tools = nullptr;
    MoveTools* moves = nullptr;
    TransformWindow* transform = nullptr;
    LayerId bottom{};
    LayerId top{};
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

void hover(QWidget& widget, QPointF at) {
    send(widget, QEvent::MouseMove, at, Qt::NoButton, Qt::NoButton);
}

/// Sends a key to the widget as the focus widget gets it: first as a possible shortcut, then
/// pressed; returns whether the shortcut was taken by the widget.
bool key(QWidget& widget, int code, Qt::KeyboardModifiers modifiers = {}) {
    QKeyEvent override(QEvent::ShortcutOverride, code, modifiers);
    QApplication::sendEvent(&widget, &override);
    QKeyEvent press(QEvent::KeyPress, code, modifiers);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, code, modifiers);
    QApplication::sendEvent(&widget, &release);
    return override.isAccepted();
}

/// The number of pixels where two images differ.
int differing_pixels(const QImage& a, const QImage& b) {
    const QImage first = a.convertToFormat(QImage::Format_RGB32);
    const QImage second = b.convertToFormat(QImage::Format_RGB32);
    int count = 0;
    for (int y = 0; y < std::min(first.height(), second.height()); ++y) {
        for (int x = 0; x < std::min(first.width(), second.width()); ++x) {
            count += first.pixel(x, y) != second.pixel(x, y) ? 1 : 0;
        }
    }
    return count;
}

/// The frame of the transform in image coordinates.
std::array<ShapePoint, 4> frame_of(const LayerTransform& transform) {
    return starbench::transformed_frame(transform, image_width, image_height);
}

/// Previews a whole-pixel move of the active layer with nearest neighbour at 100 % and applies it:
/// the preview is what the view shows after Apply, and its samples are those of the image then.
void check_preview_is_result(const Fixture& fixture) {
    ImageView& view = fixture.view();
    TransformWindow& window = *fixture.transform;
    view.zoom_actual_pixels();
    view.set_display_stretch(false);
    QApplication::processEvents();
    const QImage before = view.converted();
    const std::size_t position = fixture.document().history_position();

    fixture.open();
    window.set_interpolation(Interpolation::nearest);
    window.set_transform(LayerTransform::translation(23.0, -11.0));
    CAPTURE(window.problem());
    REQUIRE(window.problem().isEmpty());
    fixture.wait_for_preview();
    const QImage previewed = view.converted();
    const ImageView::StandIn shown = view.stand_in();
    REQUIRE(shown.image != nullptr);
    CHECK(shown.step == 1.0);
    CHECK(differing_pixels(previewed, before) > 1000);
    CHECK(fixture.document().history_position() == position);

    REQUIRE(window.apply());
    fixture.wait();
    REQUIRE(wait_until([&] { return view.stand_in().image == nullptr; }));
    CHECK(fixture.document().history_position() == position + 1);
    CHECK(differing_pixels(view.converted(), previewed) == 0);
    CHECK(view.converted() == previewed);

    // The samples of the preview are those of the image after Apply.
    Document applied = fixture.document();
    const std::shared_ptr<const Image> result = applied.render();
    const Image& preview = *shown.image;
    const auto left = static_cast<std::size_t>(shown.origin.x());
    const auto top = static_cast<std::size_t>(shown.origin.y());
    double largest = 0.0;
    std::size_t compared = 0;
    for (std::size_t channel = 0; channel < result->channels(); ++channel) {
        for (std::size_t v = 0; v < preview.height() && top + v < result->height(); ++v) {
            for (std::size_t u = 0; u < preview.width() && left + u < result->width(); ++u) {
                const double a = preview.plane(channel)[v * preview.width() + u];
                const double b = result->plane(channel)[(top + v) * result->width() + left + u];
                largest = std::max(largest, std::isnan(a) != std::isnan(b)
                                                ? std::numeric_limits<double>::infinity()
                                            : std::isnan(a) ? 0.0
                                                            : std::abs(a - b));
                ++compared;
            }
        }
    }
    CHECK(compared > image_width * image_height);
    CHECK(largest <= 1e-6);
}

/// Turns a soft elliptical selection into the layer's mask.
void mask_with_ellipse(const Fixture& fixture, LayerId layer) {
    fixture.run([&] {
        return fixture.session().select_shape(
            fixture.owner(), starbench::SelectionShape::ellipse(60.0, 40.0, 300.0, 200.0), 12.0,
            starbench::SelectionCombination::replace);
    });
    fixture.run([&] { return fixture.session().add_layer_mask(fixture.owner(), layer, true); });
    REQUIRE_FALSE(fixture.document().selection());
}

void check_same_frame(const LayerTransform& a, const LayerTransform& b) {
    const auto first = frame_of(a);
    const auto second = frame_of(b);
    for (std::size_t i = 0; i < first.size(); ++i) {
        CAPTURE(i);
        CHECK_THAT(first[i].x, WithinAbs(second[i].x, 0.05));
        CHECK_THAT(first[i].y, WithinAbs(second[i].y, 0.05));
    }
}

} // namespace

TEST_CASE("free transform: the live preview shows the result without a step",
          "[app][transform][window][preview]") {
    Fixture fixture("preview");
    ImageView& view = fixture.view();
    TransformWindow& window = *fixture.transform;
    view.zoom_actual_pixels();
    view.set_display_stretch(false);
    QApplication::processEvents();
    const QImage before = view.converted();
    const std::size_t position = fixture.document().history_position();
    const std::size_t steps = fixture.document().history().size();

    fixture.open();
    auto* box = window.findChild<QCheckBox*>(QStringLiteral("transform_preview"));
    REQUIRE(box != nullptr);
    CHECK(box->isChecked());
    // Unchanged fields: nothing to preview, the view shows the image.
    CHECK_FALSE(fixture.preview().shown_transform());
    CHECK(view.converted() == before);

    // A whole-pixel move at 100 %: the preview is the result, pixel for pixel, as it will be
    // shown after Apply (bilinear at pixel centres copies the samples).
    const LayerTransform moved = LayerTransform::translation(23.0, -11.0);
    window.set_transform(moved);
    fixture.wait_for_preview();
    CHECK(view.stand_in().image != nullptr);
    CHECK(view.stand_in().marker.contains(QStringLiteral("not applied")));
    const QImage previewed = view.converted();
    // The move creates a coverage mask on the copy. Its tint already follows the preview.
    CHECK_FALSE(fixture.document().layer(fixture.top).mask());
    REQUIRE(view.stand_in().mask != nullptr);
    CHECK(view.overlay_in_use() == SelectionOverlay::tint);
    const QString mask_label = view.selection_mark_text();
    CHECK_FALSE(mask_label.isEmpty());
    view.set_selection_overlay(SelectionOverlay::hidden);
    CHECK(view.selection_mark_text().isEmpty());
    CHECK(differing_pixels(view.converted(), previewed) > 0);
    view.set_selection_overlay(SelectionOverlay::tint);
    CHECK(view.converted() == previewed);
    CHECK(differing_pixels(previewed, before) > 1000);
    CHECK(fixture.document().history_position() == position);
    CHECK(fixture.document().history().size() == steps);
    CHECK_FALSE(fixture.session().busy());

    // Preview off: the frame alone; on again: the preview comes back.
    window.set_preview_on(false);
    QApplication::processEvents();
    CHECK(view.stand_in().image == nullptr);
    CHECK(view.converted() == before);
    window.set_preview_on(true);
    fixture.wait_for_preview();
    CHECK(view.converted() == previewed);

    // Cancel gives the view back exactly.
    window.cancel();
    QApplication::processEvents();
    CHECK(view.stand_in().image == nullptr);
    CHECK(view.selection_mark_text().isEmpty());
    CHECK(view.converted() == before);
    CHECK(fixture.document().history_position() == position);
    CHECK(fixture.document().history().size() == steps);

    // Apply: the view shows what the preview showed.
    fixture.open();
    window.set_transform(moved);
    fixture.wait_for_preview();
    REQUIRE(window.apply());
    fixture.wait();
    REQUIRE(wait_until([&] { return view.stand_in().image == nullptr; }));
    CHECK(fixture.document().history_position() == position + 1);
    CHECK(view.converted() == previewed);
    CHECK(view.selection_mark_text() == mask_label);

    // Zoomed out, with a rotation and a scale: computed on blocks, the history untouched.
    view.set_display_stretch(true);
    view.zoom_to_fit();
    view.zoom_by(0.3, QPointF(view.width() / 2.0, view.height() / 2.0));
    QApplication::processEvents();
    const QImage zoomed = view.converted();
    fixture.open();
    LayerTransform turned;
    turned.rotation = 30.0;
    turned.scale_x = 0.5;
    turned.scale_y = 0.5;
    window.set_transform(turned);
    fixture.wait_for_preview();
    CHECK(differing_pixels(view.converted(), zoomed) > 200);
    CHECK(view.stand_in().step >= 1.0);
    CHECK(fixture.document().history_position() == position + 1);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&window, &escape);
    QApplication::processEvents();
    CHECK(view.converted() == zoomed);
}

TEST_CASE("free transform: a newer request replaces a waiting one, and closing the image is safe",
          "[app][transform][window][preview]") {
    Fixture fixture("requests");
    TransformWindow& window = *fixture.transform;
    fixture.open();
    TransformPreview& preview = fixture.preview();

    // Three requests before any result can arrive: the first computes, the second waits and the
    // third replaces it.
    const int before = preview.computations();
    window.set_transform(LayerTransform::translation(5.0, 0.0));
    REQUIRE(preview.busy());
    window.set_transform(LayerTransform::translation(10.0, 0.0));
    window.set_transform(LayerTransform::translation(15.0, 3.0));
    fixture.wait_for_preview();
    CHECK(preview.computations() - before == 2);
    CHECK(preview.shown_transform() == LayerTransform::translation(15.0, 3.0));

    // An unchanged request computes nothing again.
    window.set_transform(LayerTransform::translation(15.0, 3.0));
    CHECK_FALSE(preview.busy());
    CHECK(preview.computations() - before == 2);

    // A change of the document drops the result and computes it again from the new state.
    fixture.run(
        [&] { return fixture.session().set_layer_opacity(fixture.owner(), fixture.top, 0.5); });
    fixture.wait_for_preview();
    CHECK(preview.computations() - before == 3);

    // Closing the image while a computation runs: nothing is shown anywhere, nothing breaks.
    window.set_transform(LayerTransform::translation(-20.0, 7.0));
    REQUIRE(preview.busy());
    fixture.window.close_image_window(fixture.image);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().empty(); }));
    REQUIRE(wait_until([&] { return !preview.busy(); }));
    QApplication::processEvents();
    CHECK(window.target() == nullptr);
    CHECK_FALSE(preview.shown_transform());
    CHECK(window.problem().contains(QStringLiteral("Open an image")));
    window.cancel();
}

TEST_CASE("free transform: the centre with its nine points, its fields and its marker",
          "[app][transform][window]") {
    Fixture fixture("centre");
    TransformWindow& window = *fixture.transform;
    fixture.open();
    auto* x = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_pivot_x"));
    auto* y = window.findChild<QDoubleSpinBox*>(QStringLiteral("transform_pivot_y"));
    REQUIRE(x != nullptr);
    REQUIRE(y != nullptr);
    std::array<QToolButton*, 9> points{};
    for (std::size_t i = 0; i < points.size(); ++i) {
        points[i] = window.findChild<QToolButton*>(QStringLiteral("transform_reference_%1").arg(i));
        REQUIRE(points[i] != nullptr);
    }
    // The default: the centre of the image, as the commands and the MCP tool use it.
    CHECK_FALSE(window.transform().pivot);
    CHECK(x->value() == image_width / 2.0);
    CHECK(y->value() == image_height / 2.0);
    CHECK(points[4]->isChecked());

    // A corner, with no scale and no rotation yet: the move stays.
    points[0]->click();
    CHECK(window.transform().pivot == ShapePoint{0.0, 0.0});
    CHECK(window.transform().dx == 0.0);
    CHECK(x->value() == 0.0);
    CHECK(points[0]->isChecked());
    CHECK_FALSE(points[4]->isChecked());

    // Rotated and scaled about the corner; choosing another point keeps the layer in place.
    LayerTransform about_corner = window.transform();
    about_corner.rotation = 30.0;
    about_corner.scale_x = 0.5;
    about_corner.scale_y = 0.5;
    window.set_transform(about_corner);
    const LayerTransform placed = window.transform();
    points[8]->click();
    CHECK(window.transform().pivot == ShapePoint{360.0, 240.0});
    check_same_frame(window.transform(), placed);
    points[4]->click();
    CHECK_FALSE(window.transform().pivot);
    check_same_frame(window.transform(), placed);

    // The fields set any point, also keeping the layer in place.
    x->setValue(100.0);
    y->setValue(50.0);
    CHECK(window.transform().pivot == ShapePoint{100.0, 50.0});
    check_same_frame(window.transform(), placed);
    for (QToolButton* point : points) {
        CHECK_FALSE(point->isChecked());
    }

    // Applied about that point: exactly the engine's transform.
    Document expected = fixture.document();
    const LayerTransform applied = window.transform();
    REQUIRE(window.apply());
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.top, applied, Interpolation::lanczos3));
    CHECK(starbench::test::identical(*expected.layer(fixture.top).pixels(),
                                     *fixture.document().layer(fixture.top).pixels()));

    // Opening again starts about the default centre; the marker drags the centre.
    fixture.open();
    CHECK_FALSE(window.transform().pivot);
    QWidget* overlay = fixture.overlay();
    REQUIRE(overlay != nullptr);
    const QPointF marker = fixture.at(QPointF(180.0, 120.0));
    CHECK(window.target_at(marker).grip == TransformGrip::pivot);
    hover(*overlay, marker);
    CHECK(overlay->cursor().shape() == Qt::PointingHandCursor);
    CHECK(fixture.tools->hint().contains(QStringLiteral("centre")));
    drag(*overlay, marker, fixture.at(QPointF(90.0, 60.0)));
    REQUIRE(window.transform().pivot);
    CHECK_THAT(window.transform().pivot->x, WithinAbs(90.0, 0.02));
    CHECK_THAT(window.transform().pivot->y, WithinAbs(60.0, 0.02));
    CHECK(window.transform().dx == 0.0);
    CHECK(window.transform().dy == 0.0);
    window.cancel();
}

TEST_CASE("free transform: the handles move, scale and rotate the layer",
          "[app][transform][window][handles]") {
    Fixture fixture("handles");
    ImageView& view = fixture.view();
    TransformWindow& window = *fixture.transform;
    SelectionTools& tools = *fixture.tools;
    // Whatever tool is chosen, the handles take the left button while the window is open.
    tools.set_tool(SelectionTool::rectangle);
    view.zoom_to_fit();
    view.zoom_by(0.5, QPointF(view.width() / 2.0, view.height() / 2.0));
    QApplication::processEvents();
    fixture.open();
    QWidget* overlay = fixture.overlay();
    REQUIRE(overlay != nullptr);
    const auto w = static_cast<double>(image_width);
    const auto h = static_cast<double>(image_height);
    const std::size_t position = fixture.document().history_position();

    // The pointer and the hint say what a press would do; each hint is read whole.
    const struct {
        QPointF at;
        TransformGrip grip;
        Qt::CursorShape cursor;
        const char* words;
    } places[] = {
        {QPointF(w * 0.3, h * 0.7), TransformGrip::move, Qt::SizeAllCursor, "move the layer"},
        {QPointF(w, h), TransformGrip::scale, Qt::SizeFDiagCursor, "scale the layer"},
        {QPointF(w, 0.0), TransformGrip::scale, Qt::SizeBDiagCursor, "scale the layer"},
        {QPointF(w, h / 2.0), TransformGrip::scale, Qt::SizeHorCursor, "change the width"},
        {QPointF(w / 2.0, 0.0), TransformGrip::scale, Qt::SizeVerCursor, "change the height"},
        {QPointF(w / 2.0, -30.0), TransformGrip::rotate, Qt::BitmapCursor, "rotate the layer"},
        {QPointF(w / 2.0, h / 2.0), TransformGrip::pivot, Qt::PointingHandCursor, "the centre"},
    };
    for (const auto& place : places) {
        CAPTURE(place.words);
        const QPointF point = fixture.at(place.at);
        CHECK(window.target_at(point).grip == place.grip);
        hover(*overlay, point);
        for (int round = 0; round < 3; ++round) {
            QApplication::processEvents();
        }
        CHECK(overlay->cursor().shape() == place.cursor);
        CAPTURE(tools.hint());
        CHECK(tools.hint().contains(QString::fromLatin1(place.words)));
        CHECK(tools.hint().contains(QStringLiteral("Enter applies")));
        const auto shown = hint_shown(fixture.window, tools);
        CHECK(shown.whole());
    }

    // Inside: a move by whole pixels; Shift keeps it straight.
    drag(*overlay, fixture.at(QPointF(100.0, 160.0)), fixture.at(QPointF(130.4, 149.6)));
    CHECK(window.transform() == LayerTransform::translation(30.0, -10.0));
    window.set_transform({});
    drag(*overlay, fixture.at(QPointF(100.0, 160.0)), fixture.at(QPointF(130.4, 149.6)),
         Qt::ShiftModifier);
    CHECK(window.transform() == LayerTransform::translation(30.0, 0.0));
    CHECK(fixture.tools->tool() == SelectionTool::rectangle);
    CHECK_FALSE(fixture.document().selection());

    // A corner: the opposite corner stays, the corner follows the pointer.
    window.set_transform({});
    drag(*overlay, fixture.at(QPointF(w, h)), fixture.at(QPointF(w * 0.6, h * 0.7)));
    LayerTransform shown = window.transform();
    CHECK_THAT(shown.scale_x, WithinAbs(0.6, 1e-3));
    CHECK_THAT(shown.scale_y, WithinAbs(0.7, 1e-3));
    auto frame = frame_of(shown);
    CHECK_THAT(frame[0].x, WithinAbs(0.0, 0.02));
    CHECK_THAT(frame[0].y, WithinAbs(0.0, 0.02));
    CHECK_THAT(frame[2].x, WithinAbs(w * 0.6, 0.5));
    CHECK_THAT(frame[2].y, WithinAbs(h * 0.7, 0.5));

    // With Shift, and with Keep proportions, both scales change by one factor.
    window.set_transform({});
    drag(*overlay, fixture.at(QPointF(w, h)), fixture.at(QPointF(w * 0.6, h * 0.7)),
         Qt::ShiftModifier);
    shown = window.transform();
    CHECK_THAT(shown.scale_x, WithinAbs(shown.scale_y, 1e-6));
    CHECK_THAT(shown.scale_x, WithinAbs(0.6308, 2e-3));
    window.set_transform({});
    window.set_linked(true);
    drag(*overlay, fixture.at(QPointF(w, h)), fixture.at(QPointF(w * 0.6, h * 0.7)));
    CHECK_THAT(window.transform().scale_x, WithinAbs(window.transform().scale_y, 1e-6));
    window.set_linked(false);

    // An edge changes its own scale; the opposite edge stays.
    window.set_transform({});
    drag(*overlay, fixture.at(QPointF(w, h / 2.0)), fixture.at(QPointF(w * 0.5, h * 0.9)));
    shown = window.transform();
    CHECK_THAT(shown.scale_x, WithinAbs(0.5, 1e-3));
    CHECK(shown.scale_y == 1.0);
    frame = frame_of(shown);
    CHECK_THAT(frame[0].x, WithinAbs(0.0, 0.02));
    // Across the opposite edge, it flips.
    window.set_transform({});
    drag(*overlay, fixture.at(QPointF(w / 2.0, 0.0)), fixture.at(QPointF(w / 2.0, h * 1.5)));
    CHECK_THAT(window.transform().scale_y, WithinAbs(-0.5, 1e-3));

    // Outside: a rotation about the centre by the angle the pointer turns; Shift in steps of 15°.
    window.set_transform({});
    const QPointF centre(w / 2.0, h / 2.0);
    drag(*overlay, fixture.at(centre + QPointF(0.0, -150.0)),
         fixture.at(centre + QPointF(150.0, 0.0)));
    CHECK_THAT(window.transform().rotation, WithinAbs(90.0, 0.02));
    CHECK(window.transform().dx == 0.0);
    window.set_transform({});
    const double radians = 37.0 * 3.14159265358979 / 180.0;
    drag(*overlay, fixture.at(centre + QPointF(0.0, -150.0)),
         fixture.at(centre + QPointF(150.0 * std::cos(radians), 150.0 * std::sin(radians))),
         Qt::ShiftModifier);
    CHECK(window.transform().rotation == 120.0);

    // Escape during a drag takes it back; the window stays.
    window.set_transform(LayerTransform::translation(4.0, 4.0));
    send(*overlay, QEvent::MouseButtonPress, fixture.at(QPointF(100.0, 100.0)), Qt::LeftButton,
         Qt::LeftButton);
    send(*overlay, QEvent::MouseMove, fixture.at(QPointF(150.0, 150.0)), Qt::NoButton,
         Qt::LeftButton);
    CHECK(window.dragging());
    CHECK(window.transform() == LayerTransform::translation(54.0, 54.0));
    CHECK(fixture.tools->hint().contains(QStringLiteral("moved by (50, 50) px")));
    CHECK(key(view, Qt::Key_Escape));
    CHECK_FALSE(window.dragging());
    CHECK(window.isVisible());
    CHECK(window.transform() == LayerTransform::translation(4.0, 4.0));
    send(*overlay, QEvent::MouseButtonRelease, fixture.at(QPointF(150.0, 150.0)), Qt::LeftButton,
         Qt::NoButton);
    CHECK(window.transform() == LayerTransform::translation(4.0, 4.0));

    // The middle button and the wheel are the view's.
    const double scale = view.scale();
    const QPointF origin = view.origin();
    send(*overlay, QEvent::MouseButtonPress, fixture.at(QPointF(100.0, 100.0)), Qt::MiddleButton,
         Qt::MiddleButton);
    CHECK_FALSE(window.dragging());
    send(*overlay, QEvent::MouseButtonRelease, fixture.at(QPointF(100.0, 100.0)), Qt::MiddleButton,
         Qt::NoButton);
    CHECK(view.scale() == scale);
    CHECK(view.origin() == origin);

    // Nothing of this was a step; Cancel gives the line of the tool back.
    CHECK(fixture.document().history_position() == position);
    window.cancel();
    CHECK(tools.hint().contains(QStringLiteral("rectangle")));
    CHECK_FALSE(tools.hint().contains(QStringLiteral("Free Transform")));
}

TEST_CASE("free transform: Enter, Escape and the arrows while the image has the focus",
          "[app][transform][window]") {
    Fixture fixture("keys");
    ImageView& view = fixture.view();
    TransformWindow& window = *fixture.transform;
    const std::size_t position = fixture.document().history_position();

    // The arrows move the frame by 1 and 10 pixels, without a step.
    fixture.open();
    CHECK(key(view, Qt::Key_Right));
    CHECK(key(view, Qt::Key_Down, Qt::ShiftModifier));
    CHECK(window.transform() == LayerTransform::translation(1.0, 10.0));
    fixture.wait();
    CHECK(fixture.document().history_position() == position);

    // Escape on the image cancels.
    CHECK(key(view, Qt::Key_Escape));
    CHECK_FALSE(window.isVisible());
    fixture.wait();
    CHECK(fixture.document().history_position() == position);

    // Enter on the image applies, also on the image window itself.
    fixture.open();
    window.set_transform(LayerTransform::rotation_by(180.0));
    Document expected = fixture.document();
    CHECK(key(view, Qt::Key_Return));
    CHECK_FALSE(window.isVisible());
    fixture.wait();
    REQUIRE(expected.transform_layer(fixture.top, LayerTransform::rotation_by(180.0)));
    CHECK(starbench::test::identical(*expected.layer(fixture.top).pixels(),
                                     *fixture.document().layer(fixture.top).pixels()));
    fixture.open();
    window.set_transform(LayerTransform::translation(2.0, 0.0));
    CHECK(key(*fixture.image, Qt::Key_Enter));
    fixture.wait();
    CHECK(fixture.document().history_position() == position + 2);

    // Closed, the keys are the image's again.
    CHECK_FALSE(key(view, Qt::Key_Return));
    CHECK(fixture.document().history_position() == position + 2);
}

TEST_CASE("free transform: the preview with groups is the result",
          "[app][transform][window][preview][groups]") {
    Fixture fixture("groups");
    ImageSession& session = fixture.session();
    QObject* owner = fixture.owner();
    const LayerId bottom = fixture.bottom;
    const LayerId top = fixture.top;
    const auto active = [&] { return fixture.document().active_layer(); };
    const auto choose = [&](LayerId layer) {
        fixture.run([&] { return session.set_active_layer(owner, layer); });
    };
    const auto flip = [&](LayerId layer) {
        fixture.run([&] {
            return session.transform_layer(owner, layer, LayerTransform::flip(false),
                                           Interpolation::nearest);
        });
    };
    // The moved layer lets the layers below show through it.
    fixture.run([&] { return session.set_layer_opacity(owner, top, 0.6); });

    SECTION("a group below, at half opacity and with a mask") {
        fixture.run([&] { return session.group_layer(owner, bottom); });
        const LayerId group = active();
        fixture.run([&] { return session.set_layer_opacity(owner, group, 0.5); });
        mask_with_ellipse(fixture, group);
        choose(top);
        check_preview_is_result(fixture);
    }
    SECTION("a group above, at half opacity and with a mask, an adjustment layer in it") {
        fixture.run([&] { return session.add_pixel_layer(owner, true); });
        const LayerId above = active();
        flip(above);
        fixture.run([&] { return session.group_layer(owner, above); });
        const LayerId group = active();
        fixture.run([&] { return session.set_layer_opacity(owner, group, 0.5); });
        mask_with_ellipse(fixture, group);
        choose(above);
        const starbench::Process& stretch = starbench::app::test::process("midtone_stretch");
        starbench::ParameterSet midtone = stretch.default_parameters();
        midtone.set("midtone", 0.3);
        fixture.run([&] { return session.add_adjustment_layer(owner, stretch, midtone); });
        REQUIRE(fixture.document().layer(active()).parent() == group);
        choose(top);
        check_preview_is_result(fixture);
    }
    SECTION("a group around, at half opacity, with a layer below the moved one in it") {
        fixture.run([&] { return session.group_layer(owner, top); });
        const LayerId group = active();
        fixture.run([&] { return session.set_layer_opacity(owner, group, 0.5); });
        fixture.run([&] { return session.duplicate_layer(owner, bottom); });
        const LayerId inside = active();
        fixture.run([&] { return session.move_layer(owner, inside, group, 0); });
        flip(inside);
        REQUIRE(fixture.document().children(group) == std::vector<LayerId>{inside, top});
        choose(top);
        check_preview_is_result(fixture);
    }
    SECTION("a group around with a mask") {
        fixture.run([&] { return session.group_layer(owner, top); });
        mask_with_ellipse(fixture, active());
        choose(top);
        check_preview_is_result(fixture);
    }
    SECTION("hidden groups below and above") {
        fixture.run([&] { return session.duplicate_layer(owner, bottom); });
        const LayerId copy = active();
        flip(copy);
        fixture.run([&] { return session.group_layer(owner, copy); });
        fixture.run([&] { return session.set_layer_visible(owner, active(), false); });
        choose(top);
        fixture.run([&] { return session.add_pixel_layer(owner, true); });
        flip(active());
        fixture.run([&] { return session.group_layer(owner, active()); });
        fixture.run([&] { return session.set_layer_visible(owner, active(), false); });
        choose(top);
        check_preview_is_result(fixture);
    }
    SECTION("nested groups around: a mask inside, half opacity outside, a layer between") {
        fixture.run([&] { return session.group_layer(owner, top); });
        const LayerId inner = active();
        mask_with_ellipse(fixture, inner);
        fixture.run([&] { return session.group_layer(owner, inner); });
        const LayerId outer = active();
        fixture.run([&] { return session.set_layer_opacity(owner, outer, 0.5); });
        fixture.run([&] { return session.duplicate_layer(owner, bottom); });
        const LayerId between = active();
        fixture.run([&] { return session.move_layer(owner, between, outer, 0); });
        flip(between);
        REQUIRE(fixture.document().layer(top).parent() == inner);
        REQUIRE(fixture.document().children(outer) == std::vector<LayerId>{between, inner});
        choose(top);
        check_preview_is_result(fixture);
    }
    SECTION("masks switched off: of a group below and of the moved layer") {
        fixture.run([&] { return session.group_layer(owner, bottom); });
        const LayerId group = active();
        fixture.run([&] { return session.set_layer_opacity(owner, group, 0.5); });
        mask_with_ellipse(fixture, group);
        fixture.run([&] { return session.set_layer_mask_enabled(owner, group, false); });
        mask_with_ellipse(fixture, top);
        fixture.run([&] { return session.set_layer_mask_enabled(owner, top, false); });
        choose(top);
        check_preview_is_result(fixture);
        CHECK_FALSE(fixture.document().layer(top).mask_enabled());
    }
    SECTION("the bottom layer in a group at half opacity: its pixels take the coverage") {
        fixture.run([&] { return session.group_layer(owner, bottom); });
        fixture.run([&] { return session.set_layer_opacity(owner, active(), 0.5); });
        choose(bottom);
        REQUIRE(fixture.document().position_of(bottom) == 0);
        check_preview_is_result(fixture);
        CHECK(fixture.document().layer(bottom).mask() == nullptr);
    }
}

TEST_CASE("free transform: a group, or a layer in a hidden group, is refused with the reason",
          "[app][transform][window][preview][groups]") {
    Fixture fixture("group_refused");
    ImageSession& session = fixture.session();
    QObject* owner = fixture.owner();
    TransformWindow& window = *fixture.transform;
    TransformPreview& preview = fixture.preview();
    ImageView& view = fixture.view();
    fixture.run([&] { return session.group_layer(owner, fixture.top, QStringLiteral("Glow")); });
    const LayerId group = fixture.document().active_layer();
    auto* reason = window.findChild<QLabel*>(QStringLiteral("transform_problem"));
    REQUIRE(reason != nullptr);

    // The group active: the reason, no preview, no Apply.
    fixture.open();
    const int computations = preview.computations();
    window.set_transform(LayerTransform::translation(5.0, 0.0));
    QApplication::processEvents();
    CHECK(window.problem().contains(QStringLiteral("'Glow' is a group")));
    CHECK(reason->isVisible());
    CHECK(reason->text() == window.problem());
    CHECK_FALSE(preview.busy());
    CHECK(preview.computations() == computations);
    CHECK(view.stand_in().image == nullptr);
    CHECK_FALSE(window.apply());

    // A layer in it chosen while the window is open: the preview; the group again: it goes.
    fixture.run([&] { return session.set_active_layer(owner, fixture.top); });
    CHECK(window.problem().isEmpty());
    fixture.wait_for_preview();
    CHECK(view.stand_in().image != nullptr);
    fixture.run([&] { return session.set_active_layer(owner, group); });
    CHECK(reason->isVisible());
    CHECK(view.stand_in().image == nullptr);
    CHECK_FALSE(preview.shown_transform());

    // The group hidden: its layers are refused too.
    fixture.run([&] { return session.set_layer_visible(owner, group, false); });
    fixture.run([&] { return session.set_active_layer(owner, fixture.top); });
    CHECK(window.problem().contains(QStringLiteral("in the hidden group 'Glow'")));
    CHECK(reason->isVisible());
    CHECK(view.stand_in().image == nullptr);
    CHECK_FALSE(window.apply());
    window.cancel();
}
