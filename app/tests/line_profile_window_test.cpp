// SPDX-License-Identifier: GPL-3.0-or-later

// The Line Profile window in a real main window, driven with mouse and key events that go to the
// widget under the pointer, as those of a user do: opened from its entry it follows the active
// image and a pinned one; Draw on Image draws one line, its ends and the whole line are dragged,
// Escape takes a drag back unless it is a tool's, and every press away from the line stays the
// chosen tool's, as do zoom and pan everywhere. Drawing and the picks of other windows exclude
// each other, also when one of them goes to another image. The values are the engine's for grey and
// colour images, with gaps, across the edge, outside, for the shortest line and a constant image,
// whatever the view shows, and measuring changes nothing in the image. A line belongs to its image
// at its size: put away by a crop, back with undo; it waits while a preview changes the
// coordinates. The test ends the computations by hand to see that one runs at a time and that only
// the newest line's result shows, also when the image or the window goes meanwhile. The distance in
// arcseconds of a solved image, the CSV file, Copy, neither of which gives values that are not
// wanted any more, a line of more than the most samples, the options kept, a small screen, the
// keyboard, and German.

#include "app_test_support.h"
#include "colour_profile_support.h"
#include "compute_devices.h"
#include "file_dialogs.h"
#include "floating_process_window.h"
#include "halo_panel.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "line_profile_plot.h"
#include "line_profile_window.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "move_tool.h"
#include "numbers.h"
#include "paint_tools.h"
#include "process_catalogue.h"
#include "process_window.h"
#include "selection_menu.h"
#include "selection_tools.h"
#include "status_line.h"
#include "steady_text.h"
#include "test_support.h"
#include "transform_window.h"

#include <starbench/image_io.h>
#include <starbench/line_profile.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTest>
#include <QThreadPool>
#include <QTranslator>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using starbench::Image;
using starbench::LineProfile;
using starbench::ParameterSet;
using starbench::app::HaloPanel;
using starbench::app::ImageSession;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::LineProfileWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::ProfileLine;
using starbench::app::SelectionTool;
using starbench::app::ShapeTool;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t image_width = 300;
constexpr std::size_t image_height = 200;
constexpr float nan_sample = std::numeric_limits<float>::quiet_NaN();

starbench::app::ComputeChoice cpu() { return starbench::app::ComputeDevices::cpu(); }

/// The mouse as the program gets it: an event goes to the widget under the pointer, and while a
/// button is down to the one that was under it then; what a widget ignores goes to its parent.
class Pointer {
  public:
    explicit Pointer(ImageView& view) : view_(view) {}

    void press(QPointF at, Qt::MouseButton button = Qt::LeftButton) {
        buttons_ |= button;
        if (target_ == nullptr) {
            target_ = under(at);
        }
        send(QEvent::MouseButtonPress, at, button);
    }
    void move(QPointF at) { send(QEvent::MouseMove, at, Qt::NoButton); }
    void release(QPointF at, Qt::MouseButton button = Qt::LeftButton) {
        buttons_ &= ~Qt::MouseButtons(button);
        send(QEvent::MouseButtonRelease, at, button);
        if (buttons_ == Qt::NoButton) {
            target_ = nullptr;
        }
    }
    void drag(QPointF from, QPointF to, Qt::MouseButton button = Qt::LeftButton) {
        press(from, button);
        move((from + to) / 2.0);
        move(to);
        release(to, button);
    }
    /// A turn of the wheel that the window system reports: only such a one goes on to the parent
    /// of a widget that ignores it. (QTest::wheelEvent would do, but Qt 6.4 does not have it.)
    void wheel(QPointF at, int delta) {
        QWidget* target = under(at);
        const QPointF place = target->mapFrom(&view_, at);
        QWheelEvent event(place, target->mapToGlobal(place), QPoint(), QPoint(0, delta),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QSpontaneKeyEvent::setSpontaneous(&event);
        // Not sendEvent, which marks the event as the program's own.
        qApp->notify(target, &event);
    }
    /// The pointer goes elsewhere.
    void leave() {
        if (QWidget* child = view_.findChild<QWidget*>(QStringLiteral("line_profile_overlay"))) {
            QEvent event(QEvent::Leave);
            QApplication::sendEvent(child, &event);
        }
    }
    /// The keys held with the events that follow.
    void hold(Qt::KeyboardModifiers modifiers) { modifiers_ = modifiers; }
    [[nodiscard]] QWidget* under(QPointF at) const {
        QWidget* child = view_.childAt(at.toPoint());
        return child != nullptr ? child : &view_;
    }

  private:
    void send(QEvent::Type type, QPointF at, Qt::MouseButton button) {
        QWidget* target = target_ != nullptr ? target_.data() : under(at);
        const QPointF local = target->mapFrom(&view_, at);
        QMouseEvent event(type, local, target->mapToGlobal(local), button, buttons_, modifiers_);
        QApplication::sendEvent(target, &event);
    }

    ImageView& view_;
    QPointer<QWidget> target_;
    Qt::MouseButtons buttons_;
    Qt::KeyboardModifiers modifiers_;
};

/// Sends a key as the focus widget gets it: first as a possible shortcut, then pressed; returns
/// whether the shortcut was taken.
bool key(QWidget& widget, int code, bool released = true) {
    QKeyEvent override(QEvent::ShortcutOverride, code, Qt::NoModifier);
    override.ignore();
    QApplication::sendEvent(&widget, &override);
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    if (released) {
        QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier);
        QApplication::sendEvent(&widget, &release);
    }
    return override.isAccepted();
}

/// A main window with an image open at 100 %, and the Line Profile window open on it.
struct Fixture {
    explicit Fixture(const char* name, const std::optional<Image>& picture = std::nullopt)
        : directory(starbench::test::fresh_directory(std::string("app_line_profile_") + name)),
          settings(QStringLiteral("line-profile-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        image = &open(
            "field", picture ? *picture
                             : starbench::app::test::linear_image(image_width, image_height, 3, 5));
        window.open_entry(starbench::app::find_entry("line_profile"));
        profile = window.line_profile_window();
        REQUIRE(profile != nullptr);
        REQUIRE(wait_until([&] { return profile->isVisible(); }));
        QApplication::processEvents();
    }

    ImageWindow& open(const char* name, const Image& picture) {
        const std::filesystem::path file = directory / (std::string(name) + ".fits");
        starbench::save_image(picture, file);
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        opened->view().zoom_actual_pixels();
        return *opened;
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ImageSession& session() const { return image->session(); }
    /// The widget point of an image point.
    [[nodiscard]] QPointF at(double x, double y) const {
        return view().widget_point_of(QPointF(x, y));
    }

    /// Waits until the window shows what it measures now.
    void settle() const {
        profile->update_now();
        REQUIRE(wait_until([&] { return !profile->computing(); }));
        profile->update_now();
        REQUIRE(wait_until([&] { return !profile->computing(); }));
    }
    void step(const starbench::Process& applied, const ParameterSet& parameters) const {
        REQUIRE(session().apply(profile, applied, parameters, cpu()));
        REQUIRE(wait_until([&] { return !session().busy(); }));
        QApplication::processEvents();
    }
    /// Crops the image to its left upper part.
    void crop() const {
        ParameterSet parameters = process("crop").default_parameters();
        parameters.set("width", std::int64_t{image_width - 100});
        parameters.set("height", std::int64_t{image_height - 50});
        step(process("crop"), parameters);
        REQUIRE(session().document().width() == image_width - 100);
    }
    void undo() const {
        const std::size_t position = session().document().history_position();
        REQUIRE(session().undo(profile));
        REQUIRE(wait_until([&] {
            return !session().busy() && session().document().history_position() == position - 1;
        }));
        QApplication::processEvents();
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* image = nullptr;
    LineProfileWindow* profile = nullptr;
};

/// Whether two doubles are the same, a NaN the same as a NaN.
bool same(double a, double b) { return (std::isnan(a) && std::isnan(b)) || a == b; }

/// Whether two images hold the same samples.
bool same_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < a.channels(); ++c) {
        const auto one = a.plane(c);
        const auto other = b.plane(c);
        if (!std::equal(one.begin(), one.end(), other.begin(), other.end(),
                        [](float x, float y) { return same(x, y); })) {
            return false;
        }
    }
    return true;
}

/// Whether the window shows exactly the engine's profile of the image along the line.
bool shows(const LineProfileWindow& window, const Image& image, const ProfileLine& line,
           double width) {
    const std::shared_ptr<const LineProfile> shown = window.profile();
    starbench::LineProfileOptions options;
    options.width = width;
    options.spacing = 1.0;
    options.most_samples = starbench::profile_samples_maximum;
    const LineProfile expected = starbench::line_profile(image, line.path(), options);
    if (shown == nullptr || shown->length != expected.length ||
        shown->spacing != expected.spacing || shown->across != expected.across ||
        shown->samples.size() != expected.samples.size()) {
        return false;
    }
    for (std::size_t k = 0; k < expected.samples.size(); ++k) {
        const auto& a = shown->samples[k];
        const auto& b = expected.samples[k];
        if (a.distance != b.distance || a.count != b.count || a.point.x != b.point.x ||
            a.point.y != b.point.y || a.values.size() != b.values.size()) {
            return false;
        }
        for (std::size_t c = 0; c < b.values.size(); ++c) {
            if (!same(a.values[c], b.values[c])) {
                return false;
            }
        }
    }
    return true;
}

/// A computation that the test ends.
struct Pending {
    LineProfileWindow::Request request;
    std::function<void(LineProfileWindow::Result, QString)> done;

    /// Ends it with the engine's profile.
    void finish() const {
        starbench::LineProfileOptions options;
        options.width = request.width;
        options.most_samples = starbench::profile_samples_maximum;
        done(std::make_shared<const LineProfile>(
                 starbench::line_profile(*request.image, request.line.path(), options)),
             QString());
    }
};

const ProfileLine across{{40.0, 60.0}, {200.0, 120.0}};

} // namespace

TEST_CASE("line profile window: opens from its entry and follows the image",
          "[app][line_profile_window]") {
    Fixture fixture("open");
    LineProfileWindow& profile = *fixture.profile;
    CHECK(profile.windowTitle() == QStringLiteral("Line Profile"));
    CHECK(profile.session() == &fixture.session());
    CHECK(fixture.window.open_line_profile_window() == &profile);
    // Nothing on the image yet, and the plot says how to begin.
    CHECK_FALSE(profile.line());
    CHECK(profile.plot()->note().startsWith(QStringLiteral("Press Draw on Image")));
    CHECK_FALSE(profile.copy_button()->isEnabled());
    CHECK_FALSE(profile.save_button()->isEnabled());

    // Each image has its own line.
    profile.set_line(across);
    ImageWindow& other = fixture.open("other", starbench::app::test::linear_image(120, 90, 1, 3));
    CHECK(profile.session() == &other.session());
    CHECK_FALSE(profile.line());
    CHECK(profile.profile() == nullptr);
    CHECK(profile.overlay() != nullptr);
    CHECK(profile.overlay()->parentWidget() == &other.view());
    CHECK(fixture.view().findChild<QWidget*>(QStringLiteral("line_profile_overlay")) == nullptr);
    profile.pin(&fixture.session());
    CHECK(profile.line() == across);
    CHECK(profile.overlay()->parentWidget() == &fixture.view());
    // The pinned image is measured while the other one is active.
    REQUIRE(fixture.window.active_image_window() == &other);
    fixture.settle();
    CHECK(shows(profile, *fixture.session().image(), across, 1.0));
    CHECK_FALSE(shows(profile, *other.session().image(), across, 1.0));
    profile.pin(nullptr);
    CHECK(profile.session() == &other.session());

    // A pinned image that is closed: the window says so and follows the active one again.
    profile.pin(&fixture.session());
    fixture.window.activate(&other);
    fixture.window.close_image_window(fixture.image);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 1; }));
    REQUIRE(wait_until([&] { return profile.session() == &other.session(); }));
    CHECK(wait_until([&] {
        return profile.status_text()->text().contains(QStringLiteral("pinned image was closed"));
    }));
}

TEST_CASE("line profile window: the engine's values, and nothing changed in the image",
          "[app][line_profile_window]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        CAPTURE(channels);
        Fixture fixture(channels == 1 ? "grey" : "colour",
                        starbench::app::test::linear_image(image_width, image_height, channels, 9));
        LineProfileWindow& profile = *fixture.profile;
        // A selection there is stays as it is.
        fixture.window.selection_menu().tools().set_tool(SelectionTool::rectangle);
        Pointer(fixture.view()).drag(fixture.at(20, 20), fixture.at(120, 100));
        REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
        REQUIRE(fixture.session().document().selection().has_value());
        const Image selected = fixture.session().document().selection()->weights();
        const std::shared_ptr<const Image> before = fixture.session().image();
        const Image copy = *before;
        const std::size_t steps = fixture.session().document().history().size();
        const std::size_t position = fixture.session().document().history_position();
        profile.set_line(across);
        fixture.settle();
        CHECK(shows(profile, *before, across, 1.0));
        profile.set_line_width(7.5);
        fixture.settle();
        CHECK(shows(profile, *before, across, 7.5));
        CHECK(profile.status_text()->text().startsWith(QStringLiteral("Length 170.9 px, 171")));

        // The display stretch shows other colours and changes no value.
        const std::shared_ptr<const LineProfile> values = profile.profile();
        fixture.view().set_display_stretch(!fixture.view().display_stretch());
        fixture.settle();
        CHECK(profile.profile() == values);

        CHECK(fixture.session().image() == before);
        CHECK(same_samples(*before, copy));
        CHECK(fixture.session().document().history().size() == steps);
        CHECK(fixture.session().document().history_position() == position);
        REQUIRE(fixture.session().document().selection().has_value());
        CHECK(fixture.session().document().selection()->enabled());
        CHECK(same_samples(fixture.session().document().selection()->weights(), selected));

        // A step is measured again by itself, and so is its undo.
        ParameterSet blur = process("gaussian_blur").default_parameters();
        fixture.step(process("gaussian_blur"), blur);
        REQUIRE(
            wait_until([&] { return shows(profile, *fixture.session().image(), across, 7.5); }));
        CHECK(profile.profile() != values);
        fixture.undo();
        REQUIRE(wait_until([&] { return shows(profile, *before, across, 7.5); }));
    }
}

TEST_CASE("line profile window: gaps, the edge, no value, the shortest line, a constant image",
          "[app][line_profile_window]") {
    Image picture(60, 40, 1);
    for (float& sample : picture.plane(0)) {
        sample = 0.25F;
    }
    for (std::size_t x = 20; x < 25; ++x) {
        picture.at(x, 10) = nan_sample;
    }
    for (std::size_t x = 0; x < 60; ++x) {
        picture.at(x, 30) = nan_sample;
    }
    Fixture fixture("gaps", picture);
    LineProfileWindow& profile = *fixture.profile;
    const auto measure = [&](const ProfileLine& line) {
        profile.set_line(line);
        fixture.settle();
        REQUIRE(profile.line() == line);
        CHECK(shows(profile, *fixture.session().image(), line, 1.0));
    };
    using Runs = std::vector<std::pair<std::size_t, std::size_t>>;

    measure({{10.5, 10.5}, {40.5, 10.5}});
    CHECK(profile.plot()->runs(0) == Runs{{0, 9}, {15, 30}});
    // A constant image has an axis to be drawn on.
    CHECK(profile.plot()->value_range().first < 0.24);
    CHECK(profile.plot()->value_range().second > 0.26);
    // The readout names a gap.
    profile.plot()->setFocus();
    key(*profile.plot(), Qt::Key_Home);
    for (int i = 0; i < 12; ++i) {
        key(*profile.plot(), Qt::Key_Right);
    }
    CHECK(profile.readout()->text().endsWith(QStringLiteral("no value")));

    // Across the edge: values on the image, a gap outside.
    measure({{50.5, 20.5}, {90.5, 20.5}});
    CHECK(profile.plot()->runs(0) == Runs{{0, 9}});
    CHECK(profile.status_text()->text().startsWith(QStringLiteral("Length 40.0 px")));

    measure({{70.0, 5.0}, {100.0, 5.0}});
    CHECK(profile.plot()->runs(0).empty());
    CHECK(profile.status_text()->text() ==
          QStringLiteral("No sample of the line lies on the image."));
    measure({{10.5, 30.5}, {40.5, 30.5}});
    CHECK(profile.status_text()->text() ==
          QStringLiteral("The image holds no values along the line."));

    measure({{10.5, 20.5}, {10.6, 20.5}});
    CHECK(profile.profile()->samples.size() >= 1);
    // Without a length there is nothing to compute.
    const std::size_t started = profile.computations_started();
    profile.set_line({{10.5, 20.5}, {10.5, 20.5}});
    fixture.settle();
    CHECK(profile.computations_started() == started);
    CHECK(profile.profile() == nullptr);
    CHECK(profile.status_text()->text().contains(QStringLiteral("no length")));
}

TEST_CASE("line profile window: Draw on Image", "[app][line_profile_window]") {
    Fixture fixture("draw");
    LineProfileWindow& profile = *fixture.profile;
    Pointer pointer(fixture.view());
    fixture.window.selection_menu().tools().set_tool(SelectionTool::rectangle);

    profile.draw_button()->click();
    REQUIRE(profile.drawing());
    CHECK(profile.overlay()->cursor().shape() == Qt::CrossCursor);
    CHECK(fixture.window.status_line().explanation().contains(QStringLiteral("to draw the line")));
    // A click draws nothing and leaves the state on.
    pointer.press(fixture.at(50, 50));
    pointer.release(fixture.at(50, 50));
    CHECK_FALSE(profile.line());
    CHECK(profile.drawing());

    // One drag draws the line and ends the state; the tool chosen gets none of it.
    pointer.drag(fixture.at(50, 50), fixture.at(150, 90));
    CHECK(profile.line() == ProfileLine{{50.0, 50.0}, {150.0, 90.0}});
    CHECK_FALSE(profile.drawing());
    CHECK_FALSE(profile.draw_button()->isChecked());
    CHECK_FALSE(profile.dragging());
    CHECK_FALSE(fixture.session().busy());
    CHECK_FALSE(fixture.session().document().selection().has_value());
    fixture.settle();
    CHECK(shows(profile, *fixture.session().image(), *profile.line(), 1.0));

    // Escape during a drag brings back the line there was; the state stays on, and the rest of
    // the drag does nothing.
    const ProfileLine kept = *profile.line();
    profile.set_drawing(true);
    pointer.press(fixture.at(20, 20));
    pointer.move(fixture.at(80, 100));
    CHECK_FALSE(profile.line() == kept);
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK(profile.line() == kept);
    CHECK(profile.drawing());
    pointer.move(fixture.at(90, 110));
    pointer.release(fixture.at(90, 110));
    CHECK(profile.line() == kept);
    CHECK(profile.drawing());
    // Escape without a drag ends the state, from the image and from the window.
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK_FALSE(profile.drawing());
    CHECK(profile.line() == kept);
    CHECK_FALSE(key(fixture.view(), Qt::Key_Escape));
    profile.draw_button()->click();
    REQUIRE(profile.drawing());
    profile.draw_button()->click();
    CHECK_FALSE(profile.drawing());
    // From the window, also while an end is dragged.
    fixture.window.activateWindow();
    profile.set_drawing(true);
    profile.plot()->setFocus();
    QTest::keyClick(profile.plot(), Qt::Key_Escape);
    CHECK_FALSE(profile.drawing());
    pointer.press(fixture.at(50, 50));
    pointer.move(fixture.at(30, 80));
    REQUIRE_FALSE(profile.line() == kept);
    profile.plot()->setFocus();
    QTest::keyClick(profile.plot(), Qt::Key_Escape);
    CHECK(profile.line() == kept);
    pointer.release(fixture.at(30, 80));
    CHECK(profile.line() == kept);
    // Without an image there is nothing to draw on.
    fixture.window.close_image_window(fixture.image);
    REQUIRE(wait_until([&] { return profile.session() == nullptr; }));
    CHECK(wait_until([&] { return !profile.draw_button()->isEnabled(); }));
    CHECK(profile.draw_button()->toolTip().startsWith(QStringLiteral("There is no image")));
    profile.set_drawing(true);
    CHECK_FALSE(profile.drawing());
}

TEST_CASE("line profile window: the line is dragged, and the rest is the tool's",
          "[app][line_profile_window]") {
    Fixture fixture("drag");
    LineProfileWindow& profile = *fixture.profile;
    ImageView& view = fixture.view();
    Pointer pointer(view);
    starbench::app::SelectionTools& tools = fixture.window.selection_menu().tools();

    const ProfileLine line{{50.0, 50.0}, {150.0, 50.0}};
    for (const SelectionTool tool :
         {SelectionTool::pointer, SelectionTool::rectangle, SelectionTool::ellipse,
          SelectionTool::lasso, SelectionTool::polygon, SelectionTool::brush, SelectionTool::eraser,
          SelectionTool::clone_stamp, SelectionTool::gradient, SelectionTool::wand,
          SelectionTool::move, SelectionTool::healing_brush, SelectionTool::spot_healing_brush}) {
        CAPTURE(static_cast<int>(tool));
        tools.set_tool(tool);
        profile.set_line(line);
        // An end, the other one, and the whole line, a few pixels beside them.
        pointer.drag(fixture.at(50, 54), fixture.at(40, 74));
        CHECK(profile.line() == ProfileLine{{40.0, 70.0}, {150.0, 50.0}});
        pointer.drag(fixture.at(150, 50), fixture.at(160, 70));
        CHECK(profile.line() == ProfileLine{{40.0, 70.0}, {160.0, 70.0}});
        pointer.drag(fixture.at(100, 66), fixture.at(110, 86));
        CHECK(profile.line() == ProfileLine{{50.0, 90.0}, {170.0, 90.0}});
        // Escape takes the drag back.
        pointer.press(fixture.at(100, 90));
        pointer.move(fixture.at(100, 120));
        CHECK(profile.line() == ProfileLine{{50.0, 120.0}, {170.0, 120.0}});
        CHECK(key(view, Qt::Key_Escape));
        CHECK(profile.line() == ProfileLine{{50.0, 90.0}, {170.0, 90.0}});
        pointer.release(fixture.at(100, 120));
        CHECK(profile.line() == ProfileLine{{50.0, 90.0}, {170.0, 90.0}});
        CHECK_FALSE(fixture.session().busy());
        CHECK_FALSE(fixture.session().document().selection().has_value());
        CHECK(fixture.session().document().history_position() == 0);
    }
    // The status line and the cursor say what a drag there would do.
    tools.set_tool(SelectionTool::rectangle);
    pointer.move(fixture.at(100, 90));
    CHECK(profile.overlay()->cursor().shape() == Qt::SizeAllCursor);
    CHECK(fixture.window.status_line().explanation().contains(QStringLiteral("whole line")));
    pointer.move(fixture.at(50, 90));
    CHECK(fixture.window.status_line().explanation().contains(QStringLiteral("this end")));

    // Away from the line the tool works as without the window, also right beside it.
    const ProfileLine there = *profile.line();
    pointer.drag(fixture.at(60, 100), fixture.at(120, 150));
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    CHECK(fixture.session().document().selection().has_value());
    CHECK(profile.line() == there);
    CHECK(pointer.under(fixture.at(60, 100)) == &view);

    // So does a painting tool.
    tools.set_tool(SelectionTool::brush);
    const std::size_t position = fixture.session().document().history_position();
    pointer.drag(fixture.at(60, 110), fixture.at(120, 150));
    REQUIRE(wait_until([&] {
        return !fixture.session().busy() &&
               fixture.session().document().history_position() == position + 1;
    }));
    CHECK(profile.line() == there);

    // A shape in progress keeps every press: a corner of the polygon on the line.
    tools.set_tool(SelectionTool::polygon);
    const auto* shape = view.findChild<ShapeTool*>();
    REQUIRE(shape != nullptr);
    pointer.press(fixture.at(20, 20));
    pointer.release(fixture.at(20, 20));
    REQUIRE(shape->drawing());
    pointer.press(fixture.at(100, 90));
    pointer.release(fixture.at(100, 90));
    CHECK(shape->shape()->points.size() == 2);
    CHECK(profile.line() == there);
    // And Escape is the shape's first. The status line says what is to be done before.
    profile.set_drawing(true);
    const auto said = [&](const char* text) {
        return fixture.window.status_line().explanation().contains(QString::fromLatin1(text));
    };
    CHECK(said("finish or cancel the shape in progress"));
    key(view, Qt::Key_Escape);
    CHECK_FALSE(shape->drawing());
    CHECK(profile.drawing());
    QApplication::processEvents();
    CHECK(said("drag with the left button to draw"));
    key(view, Qt::Key_Escape);
    CHECK_FALSE(profile.drawing());
}

TEST_CASE("line profile window: zoom and pan everywhere", "[app][line_profile_window]") {
    Fixture fixture("pan");
    LineProfileWindow& profile = *fixture.profile;
    ImageView& view = fixture.view();
    Pointer pointer(view);
    fixture.window.selection_menu().tools().set_tool(SelectionTool::rectangle);
    const ProfileLine line{{100.0, 100.0}, {200.0, 100.0}};
    profile.set_line(line);
    // Larger than the view, so that there is something to pan.
    view.set_scale_at_centre(6.0);
    QApplication::processEvents();
    for (const bool drawing : {false, true}) {
        CAPTURE(drawing);
        profile.set_drawing(drawing);
        // Over the line, at the middle of the view.
        const auto centre = [&] { return QPointF(view.rect().center()); };
        view.center_on(QPointF(150.0, 100.0));
        QApplication::processEvents();
        REQUIRE(pointer.under(centre()) == profile.overlay());

        const auto shift = [&](const std::function<void()>& act) {
            const QPointF before = view.image_point_at(centre());
            act();
            return view.image_point_at(centre()) - before;
        };
        const QPointF middle = shift(
            [&] { pointer.drag(centre(), centre() + QPointF(-60.0, 0.0), Qt::MiddleButton); });
        CHECK(middle.x() == Catch::Approx(10.0).margin(0.5));
        view.center_on(QPointF(150.0, 100.0));
        // Space with the focus in the window, on the button too: it is not pressed by it.
        fixture.window.activateWindow();
        const QPointF space = shift([&] {
            key(*profile.draw_button(), Qt::Key_Space, false);
            pointer.drag(centre(), centre() + QPointF(-60.0, 0.0));
            QKeyEvent up(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
            QApplication::sendEvent(profile.draw_button(), &up);
        });
        if (drawing) {
            CHECK(profile.drawing());
        } else {
            profile.set_drawing(false);
        }
        CHECK(space.x() == Catch::Approx(10.0).margin(0.5));
        CHECK(profile.line() == line);

        const double scale = view.scale();
        pointer.wheel(centre(), 120);
        CHECK(view.scale() > scale);
        view.set_scale_at_centre(6.0);
    }
    // While an end is dragged the middle button pans as well, and the drag goes on.
    profile.set_drawing(false);
    view.center_on(QPointF(100.0, 100.0));
    QApplication::processEvents();
    pointer.press(fixture.at(100, 100));
    REQUIRE(profile.dragging());
    pointer.move(fixture.at(100, 103));
    CHECK(profile.line()->start == QPointF(100.0, 103.0));
    const QPointF held = fixture.at(100, 103);
    const QPointF centre = view.rect().center();
    const double before = view.image_point_at(centre).x();
    pointer.press(held, Qt::MiddleButton);
    pointer.move(held + QPointF(-60.0, 0.0));
    CHECK(view.image_point_at(centre).x() - before == Catch::Approx(10.0).margin(0.5));
    CHECK(profile.dragging());
    pointer.release(held + QPointF(-60.0, 0.0), Qt::MiddleButton);
    CHECK(profile.dragging());
    pointer.move(fixture.at(95, 105));
    pointer.release(fixture.at(95, 105));
    CHECK_FALSE(profile.dragging());
    CHECK(profile.line()->start == QPointF(95.0, 105.0));
}

TEST_CASE("line profile window: a new line ends where the button is released",
          "[app][line_profile_window]") {
    Fixture fixture("release");
    LineProfileWindow& profile = *fixture.profile;
    ImageView& view = fixture.view();
    Pointer pointer(view);
    const QSize size(static_cast<int>(image_width), static_cast<int>(image_height));
    const auto draw = [&](QPointF from, QPointF to) {
        const QPointF first = view.image_point_at(from);
        const QPointF last = view.image_point_at(to);
        profile.set_drawing(true);
        pointer.drag(from, to);
        REQUIRE(profile.line());
        CHECK(profile.line()->start == starbench::app::profile_line_point(first, size));
        CHECK(profile.line()->end == starbench::app::profile_line_point(last, size));
        CHECK_FALSE(profile.drawing());
    };
    // Three widget pixels to one of the image: the points lie between the tenths.
    view.set_scale_at_centre(3.0);
    QApplication::processEvents();
    const QPointF centre = view.rect().center();
    for (int step = 0; step < 6; ++step) {
        CAPTURE(step);
        draw(centre + QPointF(step - 40, step), centre + QPointF(31 + 2 * step, 20 - step));
    }
    // Pressed farther outside than an end may lie: only the start is held at the limit.
    view.set_scale_at_centre(0.1);
    QApplication::processEvents();
    const QPointF outside(2.0, view.rect().center().y());
    REQUIRE(view.image_point_at(outside).x() < -static_cast<double>(image_width) - 50.0);
    draw(outside, view.rect().center());
    CHECK(profile.line()->start.x() == -static_cast<double>(image_width));
}

TEST_CASE("line profile window: Escape is a tool's whose drag is in progress",
          "[app][line_profile_window]") {
    Fixture fixture("escape");
    LineProfileWindow& profile = *fixture.profile;
    Pointer pointer(fixture.view());
    starbench::app::SelectionTools& tools = fixture.window.selection_menu().tools();
    tools.set_tool(SelectionTool::brush);
    const double diameter = tools.paint_tools().brush().diameter;
    profile.set_drawing(true);
    // Alt with the right button changes the brush, also while a line is to be drawn.
    pointer.hold(Qt::AltModifier);
    pointer.press(fixture.at(100, 100), Qt::RightButton);
    pointer.move(fixture.at(140, 100));
    REQUIRE(tools.paint_tools().brush().diameter != diameter);
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK(tools.paint_tools().brush().diameter == diameter);
    CHECK(profile.drawing());
    pointer.release(fixture.at(140, 100), Qt::RightButton);
    pointer.hold(Qt::NoModifier);
    CHECK(profile.drawing());
    // Then it is the drawing's again.
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK_FALSE(profile.drawing());
    // Also after a release that went to another program.
    profile.set_drawing(true);
    pointer.press(fixture.at(100, 100), Qt::RightButton);
    QEvent away(QEvent::ApplicationDeactivate);
    QApplication::sendEvent(qApp, &away);
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK_FALSE(profile.drawing());
}

TEST_CASE("line profile window: the status line explains the drawing over its image only",
          "[app][line_profile_window]") {
    Fixture fixture("hint");
    LineProfileWindow& profile = *fixture.profile;
    Pointer pointer(fixture.view());
    const auto explained = [&] {
        return fixture.window.status_line().explanation().contains(
            QStringLiteral("to draw the line"));
    };
    profile.set_drawing(true);
    CHECK(explained());
    pointer.move(fixture.at(50, 50));
    CHECK(explained());
    pointer.leave();
    CHECK(profile.drawing());
    CHECK_FALSE(explained());
    // Not by a look at the image either, only by the pointer.
    profile.update_now();
    CHECK_FALSE(explained());
    pointer.move(fixture.at(60, 50));
    CHECK(explained());
    profile.set_drawing(false);
    CHECK_FALSE(explained());
}

TEST_CASE("line profile window: one window picks or draws on the image at a time",
          "[app][line_profile_window][halo_window]") {
    Fixture fixture("pick");
    LineProfileWindow& profile = *fixture.profile;
    Pointer pointer(fixture.view());
    ProcessWindow* halo = fixture.window.open_process_window(process("halo_removal"));
    REQUIRE(wait_until([&] { return halo->isVisible(); }));
    HaloPanel* panel = halo->halo_panel();
    REQUIRE(panel != nullptr);
    profile.set_line(across);

    panel->pick_button()->click();
    REQUIRE(panel->picking());
    profile.draw_button()->click();
    CHECK(profile.drawing());
    CHECK_FALSE(panel->picking());
    CHECK_FALSE(panel->pick_button()->isChecked());
    panel->pick_button()->click();
    CHECK(panel->picking());
    CHECK_FALSE(profile.drawing());
    CHECK_FALSE(profile.draw_button()->isChecked());
    // A pick on the line is a pick, and the line is dragged again afterwards.
    const QPointF on_line = fixture.at(120, 90);
    QApplication::processEvents();
    CHECK(pointer.under(on_line)->objectName() == QStringLiteral("halo_overlay"));
    panel->set_picking(false);
    CHECK(pointer.under(on_line) == profile.overlay());

    // The same for the pick of Colour Ranges.
    ProcessWindow* ranges = fixture.window.open_process_window(process("colour_ranges"));
    REQUIRE(wait_until([&] { return ranges->isVisible(); }));
    auto* pick = ranges->findChild<QPushButton*>(QStringLiteral("colour_ranges_pick"));
    REQUIRE(pick != nullptr);
    pick->click();
    REQUIRE(pick->isChecked());
    profile.draw_button()->click();
    CHECK(profile.drawing());
    CHECK_FALSE(pick->isChecked());
    pick->click();
    CHECK(pick->isChecked());
    CHECK_FALSE(profile.drawing());
}

TEST_CASE("line profile window: drawing ends with another image, or with a pick that comes to it",
          "[app][line_profile_window][halo_window]") {
    Fixture fixture("pick_target");
    LineProfileWindow& profile = *fixture.profile;
    ImageWindow& other =
        fixture.open("other", starbench::app::test::linear_image(image_width, image_height, 3, 8));
    ProcessWindow* halo = fixture.window.open_process_window(process("halo_removal"));
    REQUIRE(wait_until([&] { return halo->isVisible(); }));
    HaloPanel* panel = halo->halo_panel();
    REQUIRE(panel != nullptr);
    REQUIRE(profile.session() == &other.session());

    // Halo Removal picks on the active image, the line is drawn on the other one, and then the
    // window goes to the active one: by pin, by the image box, or since the image is made active.
    for (const int way : {0, 1}) {
        CAPTURE(way);
        profile.pin(&fixture.session());
        panel->set_picking(true);
        profile.set_drawing(true);
        REQUIRE(profile.drawing());
        REQUIRE(panel->picking());
        if (way == 0) {
            profile.pin(&other.session());
        } else {
            profile.image_box()->setCurrentIndex(0);
            emit profile.image_box()->activated(0);
        }
        REQUIRE(profile.session() == &other.session());
        CHECK_FALSE(profile.drawing());
        CHECK_FALSE(profile.draw_button()->isChecked());
        CHECK(panel->picking());
        CHECK_FALSE(fixture.window.status_line().explanation().contains(
            QStringLiteral("to draw the line")));
        panel->set_picking(false);
    }
    profile.pin(nullptr);
    profile.set_drawing(true);
    REQUIRE(profile.drawing());
    fixture.window.activate(fixture.image);
    REQUIRE(profile.session() == &fixture.session());
    CHECK_FALSE(profile.drawing());
    CHECK_FALSE(profile.draw_button()->isChecked());

    // The other way round: the pick follows the active image to the one drawn on.
    profile.pin(&other.session());
    panel->set_picking(true);
    profile.set_drawing(true);
    REQUIRE(panel->picking());
    REQUIRE(profile.drawing());
    fixture.window.activate(&other);
    QApplication::processEvents();
    CHECK(panel->picking());
    CHECK_FALSE(profile.drawing());
    CHECK_FALSE(profile.draw_button()->isChecked());
    CHECK(other.view().findChildren<QWidget*>(QStringLiteral("line_profile_overlay")).size() == 1);
}

TEST_CASE("line profile window: Copy and Save wait for the values wanted now",
          "[app][line_profile_window]") {
    Fixture fixture("stale");
    LineProfileWindow& profile = *fixture.profile;
    std::vector<Pending> pending;
    profile.set_computation([&](LineProfileWindow::Request request,
                                std::function<void(LineProfileWindow::Result, QString)> done) {
        pending.push_back({std::move(request), std::move(done)});
    });
    // What cannot act yet says why.
    CHECK(profile.copy_button()->toolTip().startsWith(QStringLiteral("There is no profile yet.")));
    CHECK(profile.save_button()->toolTip().startsWith(QStringLiteral("There is no profile yet.")));
    profile.set_line(across);
    REQUIRE(pending.size() == 1);
    pending[0].finish();
    REQUIRE(profile.copy_button()->isEnabled());
    CHECK(profile.copy_button()->toolTip().startsWith(QStringLiteral("Copies")));

    // A click before the old curve is dimmed: the button does not flicker, and does nothing.
    const std::filesystem::path file = fixture.directory / "stale.csv";
    std::function<void()> meanwhile;
    int asked = 0;
    // Puts the hook back also where a REQUIRE ends the test.
    const starbench::app::test::FileRequests restored;
    starbench::app::file_dialogs::set_hook(
        [&](const starbench::app::file_dialogs::Request& /*request*/) {
            ++asked;
            if (meanwhile) {
                meanwhile();
            }
            starbench::app::file_dialogs::Answer answer;
            answer.paths = {QString::fromStdString(file.string())};
            return answer;
        });
    QGuiApplication::clipboard()->setText(QStringLiteral("before"));
    const QString waits = QStringLiteral("was still being measured");
    profile.set_line_width(5.0);
    REQUIRE(pending.size() == 2);
    REQUIRE(profile.copy_button()->isEnabled());
    REQUIRE(profile.save_button()->isEnabled());
    profile.copy_button()->click();
    CHECK(QGuiApplication::clipboard()->text() == QStringLiteral("before"));
    CHECK(profile.status_text()->text().contains(waits));
    profile.save_button()->click();
    CHECK(asked == 0);
    CHECK(profile.status_text()->text().contains(waits));
    // The word stays when the values come, or nobody could read it; a copy that works ends it.
    pending[1].finish();
    CHECK(profile.status_text()->text().contains(waits));
    profile.copy_button()->click();
    CHECK_FALSE(profile.status_text()->text().contains(waits));
    CHECK(QGuiApplication::clipboard()->text() == profile.tab_separated_text());
    CHECK(profile.profile()->across == 5);

    // The line changes while the dialog is open.
    const ProfileLine second{{10.0, 10.0}, {90.0, 20.0}};
    meanwhile = [&] { profile.set_line(second); };
    profile.save_button()->click();
    CHECK(asked == 1);
    CHECK_FALSE(std::filesystem::exists(file));
    CHECK(profile.status_text()->text().contains(waits));
    REQUIRE(pending.size() == 3);
    pending[2].finish();
    // The image's samples change, and the window has not looked yet.
    meanwhile = [&] {
        fixture.step(process("gaussian_blur"), process("gaussian_blur").default_parameters());
    };
    profile.save_button()->click();
    CHECK(asked == 2);
    CHECK_FALSE(std::filesystem::exists(file));
    REQUIRE(pending.size() == 4);
    pending[3].finish();
    // Another image becomes the active one: the name chosen is not for it.
    ImageWindow* other = nullptr;
    meanwhile = [&] {
        other = &fixture.open("other",
                              starbench::app::test::linear_image(image_width, image_height, 3, 8));
        profile.set_line(second);
        pending.back().finish();
    };
    profile.save_button()->click();
    CHECK(asked == 3);
    REQUIRE(profile.session() == &other->session());
    REQUIRE(profile.profile() != nullptr);
    CHECK_FALSE(std::filesystem::exists(file));
    CHECK(profile.status_text()->text().contains(QStringLiteral("no longer the same")));
    // Undisturbed, the file is written.
    meanwhile = nullptr;
    profile.save_button()->click();
    CHECK(std::filesystem::exists(file));
}

TEST_CASE("line profile window: a line longer than the most samples",
          "[app][line_profile_window]") {
    constexpr std::size_t length = 11000;
    Fixture fixture("long", starbench::app::test::linear_image(length, 8, 1, 6));
    LineProfileWindow& profile = *fixture.profile;
    const ProfileLine line{{0.5, 2.5}, {10950.5, 5.5}};
    profile.set_line(line);
    fixture.settle();
    CHECK(shows(profile, *fixture.session().image(), line, 1.0));
    const LineProfile& shown = *profile.profile();
    CHECK(shown.samples.size() <= starbench::profile_samples_maximum);
    CHECK(shown.samples.size() > starbench::profile_samples_maximum - 2);
    CHECK(shown.spacing > 1.09);

    // The file says the wider spacing, and its rows read back.
    QByteArrayList rows = profile.csv_text().trimmed().split('\n');
    double spacing = 0.0;
    while (rows.front().startsWith('#')) {
        if (rows.front().startsWith("# Spacing: ")) {
            spacing = rows.front().mid(11).split(' ').front().toDouble();
        }
        rows.pop_front();
    }
    CHECK(spacing == shown.spacing);
    rows.pop_front();
    REQUIRE(rows.size() == static_cast<qsizetype>(shown.samples.size()));
    bool alike = true;
    for (std::size_t k = 0; k < shown.samples.size(); ++k) {
        const QByteArrayList fields = rows[static_cast<qsizetype>(k)].split(',');
        const starbench::ProfileSample& sample = shown.samples[k];
        alike = alike && fields.size() == 5 && fields[0].toDouble() == sample.distance &&
                fields[1].toDouble() == sample.point.x && fields[2].toDouble() == sample.point.y &&
                fields[4].toDouble() == sample.values[0];
    }
    CHECK(alike);
}

TEST_CASE("line profile window: the width stops at 1, and channels go by their number",
          "[app][line_profile_window]") {
    Fixture fixture("width", starbench::app::test::linear_image(image_width, image_height, 2, 4));
    LineProfileWindow& profile = *fixture.profile;
    QAbstractSpinBox& field = *profile.width_field();
    const auto stepped = [&](double from, int steps) {
        profile.set_line_width(from);
        field.stepBy(steps);
        return profile.line_width();
    };
    CHECK(stepped(3.0, -1) == 2.0);
    CHECK(stepped(1.5, -1) == 1.0);
    CHECK(stepped(4.0, -10) == 1.0);
    CHECK(stepped(1.0, -1) == 1.0);
    CHECK(stepped(0.5, -1) == 0.5);
    CHECK(stepped(0.5, 1) == 1.0);
    CHECK(stepped(0.01, 1) == 1.0);
    CHECK(stepped(1.0, 1) == 2.0);
    CHECK(stepped(1.5, 1) == 2.5);
    CHECK(stepped(195.0, 10) == starbench::profile_width_maximum);
    // By the key as well, and a smaller width can still be typed.
    profile.set_line_width(1.0);
    key(field, Qt::Key_Down);
    CHECK(profile.line_width() == 1.0);
    CHECK(field.toolTip().contains(QStringLiteral("Up to 1, the line itself is read.")));

    profile.set_line(across);
    fixture.settle();
    profile.plot()->setFocus();
    key(*profile.plot(), Qt::Key_Home);
    const QStringList parts = profile.readout()->text().split(QStringLiteral(" · "));
    REQUIRE(parts.size() == 4);
    CHECK(parts[2].startsWith(QStringLiteral("1: 0.")));
    CHECK(parts[3].startsWith(QStringLiteral("2: 0.")));
}

TEST_CASE("line profile window: one computation at a time, the newest line's result",
          "[app][line_profile_window]") {
    Fixture fixture("newest");
    LineProfileWindow& profile = *fixture.profile;
    std::vector<Pending> pending;
    profile.set_computation([&](LineProfileWindow::Request request,
                                std::function<void(LineProfileWindow::Result, QString)> done) {
        pending.push_back({std::move(request), std::move(done)});
    });
    const ProfileLine second{{10.0, 10.0}, {90.0, 20.0}};
    const ProfileLine third{{20.0, 10.0}, {90.0, 40.0}};
    profile.set_line(across);
    REQUIRE(pending.size() == 1);
    CHECK(pending[0].request.line == across);
    profile.set_line(second);
    profile.set_line(third);
    // Neither starts while the first runs, and the second never does.
    CHECK(pending.size() == 1);
    pending[0].finish();
    CHECK(profile.profile() == nullptr);
    REQUIRE(pending.size() == 2);
    CHECK(pending[1].request.line == third);
    pending[1].finish();
    CHECK(pending.size() == 2);
    CHECK_FALSE(profile.computing());
    CHECK(shows(profile, *fixture.session().image(), third, 1.0));

    // The old curve stays, dimmed and not to be saved once the new one takes noticeably long.
    const std::shared_ptr<const LineProfile> old = profile.profile();
    profile.set_line_width(5.0);
    REQUIRE(pending.size() == 3);
    CHECK(profile.profile() == old);
    CHECK_FALSE(profile.plot()->dimmed());
    REQUIRE(wait_until([&] { return profile.plot()->dimmed(); }));
    CHECK_FALSE(profile.save_button()->isEnabled());
    pending[2].finish();
    CHECK_FALSE(profile.plot()->dimmed());
    CHECK(profile.save_button()->isEnabled());

    // A failure is said, and not tried again and again.
    profile.set_line(second);
    REQUIRE(pending.size() == 4);
    pending[3].done(nullptr, QStringLiteral("out of memory"));
    profile.update_now();
    CHECK(pending.size() == 4);
    CHECK(profile.profile() == nullptr);
    CHECK(profile.status_text()->text().contains(QStringLiteral("out of memory")));

    // An undo of a crop while a computation runs: its result is of the cropped image.
    profile.set_line(across);
    REQUIRE(pending.size() == 5);
    pending[4].finish();
    fixture.crop();
    const ProfileLine small{{10.0, 10.0}, {60.0, 60.0}};
    profile.update_now();
    profile.set_line(small);
    REQUIRE(pending.size() == 6);
    const std::shared_ptr<const Image> cropped = pending[5].request.image;
    CHECK(cropped->width() == image_width - 100);
    fixture.undo();
    profile.update_now();
    pending[5].finish();
    CHECK(profile.line() == across);
    REQUIRE(pending.size() == 7);
    CHECK(pending[6].request.image->width() == image_width);
    CHECK_FALSE((profile.profile() != nullptr && shows(profile, *cropped, small, 5.0)));

    // Another image while one runs: the result of the first is not shown on it.
    ImageWindow& other =
        fixture.open("other", starbench::app::test::linear_image(image_width, image_height, 3, 8));
    profile.set_line(across);
    pending[6].finish();
    CHECK(profile.session() == &other.session());
    CHECK(profile.profile() == nullptr);
    REQUIRE(pending.size() == 8);
    CHECK(pending[7].request.image == other.session().image());
    // The image is closed while its computation runs, then the window.
    fixture.window.close_image_window(&other);
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 1; }));
    QApplication::processEvents();
    pending[7].finish();
    CHECK(profile.session() == &fixture.session());
    profile.update_now();
    REQUIRE(pending.size() == 9);
    fixture.window.close_all_process_windows();
    REQUIRE(wait_until([&] { return fixture.window.line_profile_window() == nullptr; }));
    pending[8].finish();
}

TEST_CASE("line profile window: closed and changed while the pool computes",
          "[app][line_profile_window]") {
    Fixture fixture("while_running");
    for (int round = 0; round < 6; ++round) {
        CAPTURE(round);
        LineProfileWindow* profile = fixture.window.open_line_profile_window();
        REQUIRE(wait_until([&] { return profile->isVisible(); }));
        profile->set_line_width(200.0);
        // Another line each time, or the profile is there already.
        profile->set_line({{0.0, 0.0}, {300.0, 200.0 - round}});
        CHECK(profile->computing());
        if (round % 2 == 0) {
            fixture.window.close_all_process_windows();
            REQUIRE(wait_until([&] { return fixture.window.line_profile_window() == nullptr; }));
        } else {
            ImageWindow& other =
                fixture.open("closed", starbench::app::test::linear_image(200, 100, 1, 4));
            profile->set_line({{0.0, 0.0}, {200.0, 100.0}});
            fixture.window.close_image_window(&other);
            REQUIRE(wait_until([&] { return !profile->computing(); }));
        }
    }
    QThreadPool::globalInstance()->waitForDone();
    QApplication::processEvents();
}

TEST_CASE("line profile window: a line belongs to the size of its image",
          "[app][line_profile_window]") {
    Fixture fixture("size");
    LineProfileWindow& profile = *fixture.profile;
    profile.set_line(across);
    fixture.settle();
    // What became of a file does not hide what became of the line.
    REQUIRE(profile.save_csv(QString::fromStdString((fixture.directory / "before.csv").string())));
    fixture.crop();
    fixture.settle();
    CHECK_FALSE(profile.line());
    CHECK(profile.profile() == nullptr);
    CHECK(profile.status_text()->text().contains(
        QStringLiteral("Undo or redo to that size brings it back")));
    CHECK(Pointer(fixture.view()).under(fixture.at(120, 90)) == &fixture.view());
    fixture.undo();
    fixture.settle();
    CHECK(profile.line() == across);
    CHECK(shows(profile, *fixture.session().image(), across, 1.0));

    // A flip leaves it at its coordinates.
    ParameterSet mirror = process("rotate").default_parameters();
    mirror.set("operation", std::string("mirror_horizontal"));
    fixture.step(process("rotate"), mirror);
    fixture.settle();
    CHECK(profile.line() == across);
    CHECK(shows(profile, *fixture.session().image(), across, 1.0));
}

TEST_CASE("line profile window: previews", "[app][line_profile_window]") {
    Fixture fixture("preview");
    LineProfileWindow& profile = *fixture.profile;
    ImageSession& session = fixture.session();
    Pointer pointer(fixture.view());
    profile.set_line(across);
    fixture.settle();
    QObject owner;

    // Without a line, one that changes the size leaves nothing to be drawn, and no word asks for
    // it.
    ParameterSet crop = process("crop").default_parameters();
    crop.set("width", std::int64_t{image_width - 100});
    crop.set("height", std::int64_t{image_height});
    {
        ImageWindow& other =
            fixture.open("other", starbench::app::test::linear_image(image_width, 200, 1, 7));
        REQUIRE_FALSE(profile.line());
        CHECK(profile.status_text()->text() == QStringLiteral("No line yet"));
        CHECK(profile.plot()->note().contains(QStringLiteral("Draw on Image")));
        other.session().show_preview(&owner, process("crop"), crop, cpu());
        profile.update_now();
        CHECK(profile.waiting());
        CHECK(
            profile.status_text()->text().contains(QStringLiteral("drawing waits until it ends")));
        CHECK_FALSE(profile.plot()->note().contains(QStringLiteral("Draw on Image")));
        other.session().end_preview(&owner);
        fixture.window.activate(fixture.image);
        REQUIRE(profile.session() == &session);
        fixture.settle();
    }
    const std::shared_ptr<const LineProfile> values = profile.profile();

    // A preview that keeps the coordinates: the line stays, the values are the image's.
    const starbench::Process& blur = process("gaussian_blur");
    session.show_preview(&owner, blur, blur.default_parameters(), cpu());
    REQUIRE(wait_until([&] { return session.shown().preview && !session.preview_busy(); }));
    fixture.settle();
    CHECK_FALSE(profile.waiting());
    CHECK(profile.profile() == values);
    CHECK(profile.status_text()->text().contains(QStringLiteral("not of the preview")));
    CHECK(pointer.under(fixture.at(120, 90)) == profile.overlay());
    // That the line has no values is said first.
    profile.set_line({{310.0, 5.0}, {400.0, 5.0}});
    fixture.settle();
    CHECK(profile.status_text()->text() ==
          QStringLiteral("No sample of the line lies on the image."));
    profile.set_line(across);
    fixture.settle();
    CHECK(profile.status_text()->text().contains(QStringLiteral("not of the preview")));

    // One that changes the size: the line and the drawing wait, and say so.
    profile.set_drawing(true);
    session.show_preview(&owner, process("crop"), crop, cpu());
    CHECK(profile.waiting());
    REQUIRE(wait_until([&] { return !session.preview_busy(); }));
    REQUIRE(session.shown().image->width() == image_width - 100);
    // At once, not only when the window looks again.
    CHECK(pointer.under(fixture.at(120, 90)) != profile.overlay());
    fixture.settle();
    CHECK(profile.waiting());
    CHECK(profile.line() == across);
    CHECK(fixture.window.status_line().explanation().contains(QStringLiteral("wait until")));
    pointer.drag(fixture.at(30, 30), fixture.at(90, 90));
    CHECK(profile.line() == across);
    // Escape in the window ends the drawing also while it waits.
    fixture.window.activateWindow();
    profile.plot()->setFocus();
    QTest::keyClick(profile.plot(), Qt::Key_Escape);
    CHECK_FALSE(profile.drawing());
    profile.set_drawing(true);
    session.end_preview(&owner);
    fixture.settle();
    CHECK_FALSE(profile.waiting());
    CHECK(profile.drawing());
    profile.set_drawing(false);
    CHECK(pointer.under(fixture.at(120, 90)) == profile.overlay());

    // Free Transform has the view to itself while its window is open.
    starbench::app::MoveTools& moves = fixture.window.selection_menu().tools().move_tools();
    moves.free_transform_action()->trigger();
    REQUIRE(wait_until([&] { return moves.transform_window().isVisible(); }));
    REQUIRE(wait_until([&] {
        QApplication::processEvents();
        return pointer.under(fixture.at(120, 90)) != profile.overlay();
    }));
    CHECK(profile.waiting());
    moves.transform_window().close();
    REQUIRE(wait_until([&] { return !profile.waiting(); }));
    CHECK(wait_until([&] { return pointer.under(fixture.at(120, 90)) == profile.overlay(); }));
}

TEST_CASE("line profile window: a preview of every layer keeps the coordinates",
          "[app][line_profile_window]") {
    Fixture fixture("every_layer_preview");
    LineProfileWindow& profile = *fixture.profile;
    // FITS files hold no colour profile.
    Image picture = starbench::app::test::linear_image(image_width, image_height, 3, 5);
    picture.metadata().icc_profile = starbench::test::profile_bytes(starbench::test::display_p3());
    const std::filesystem::path file = fixture.directory / "p3.xisf";
    starbench::save_image(picture, file);
    fixture.window.open_files({QString::fromStdString(file.string())});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    fixture.image = fixture.window.active_image_window();
    REQUIRE(fixture.image != nullptr);
    fixture.view().zoom_actual_pixels();
    ImageSession& session = fixture.session();
    REQUIRE(profile.session() == &session);
    Pointer pointer(fixture.view());
    profile.set_line(across);
    fixture.settle();
    const std::shared_ptr<const LineProfile> values = profile.profile();
    QObject owner;

    // Convert to sRGB acts on the whole image, as a crop does, but every pixel stays in its place.
    const starbench::Process& convert = process("convert_to_srgb");
    session.show_preview(&owner, convert, convert.default_parameters(), cpu());
    CHECK(session.shown().whole_image_preview);
    CHECK_FALSE(session.shown().size_preview);
    CHECK_FALSE(profile.waiting());
    REQUIRE(wait_until([&] { return !session.preview_busy(); }));
    REQUIRE(session.shown().preview);
    REQUIRE_FALSE(session.shown().preview_failed);
    fixture.settle();
    CHECK(session.shown().whole_image_preview);
    CHECK_FALSE(session.shown().size_preview);
    CHECK_FALSE(profile.waiting());
    CHECK(profile.profile() == values);
    CHECK(profile.status_text()->text().contains(QStringLiteral("not of the preview")));
    CHECK(pointer.under(fixture.at(120, 90)) == profile.overlay());
    session.end_preview(&owner);
}

TEST_CASE("line profile window: above the frame of Crop", "[app][line_profile_window]") {
    Fixture fixture("crop_frame");
    LineProfileWindow& profile = *fixture.profile;
    Pointer pointer(fixture.view());
    ProcessWindow* crop = fixture.window.open_process_window(process("crop"));
    REQUIRE(wait_until([&] { return crop->isVisible(); }));
    crop->set_preview(false);
    QApplication::processEvents();
    profile.set_line(across);
    REQUIRE(wait_until([&] {
        QApplication::processEvents();
        return pointer.under(fixture.at(120, 90)) == profile.overlay();
    }));
    pointer.drag(fixture.at(120, 90), fixture.at(130, 90));
    CHECK(profile.line() == ProfileLine{{50.0, 60.0}, {210.0, 120.0}});
    // Beside the line the frame of Crop has its handles.
    CHECK(pointer.under(fixture.at(250, 40)) != profile.overlay());
}

TEST_CASE("line profile window: an image shown reduced is not measured",
          "[app][line_profile_window]") {
    starbench::app::test::SessionEnvironment environment;
    // A document of 80 by 60 pixels whose full render is not there yet, only a smaller one.
    starbench::app::RenderedDocument opened =
        starbench::app::make_rendered_document(starbench::app::test::linear_image(80, 60, 1, 2));
    starbench::app::RenderedDocument reduced =
        starbench::app::make_rendered_document(starbench::app::test::linear_image(40, 30, 1, 2));
    ImageSession session(QStringLiteral("reduced.fits"),
                         starbench::app::RenderedDocument{opened.document, reduced.rendition},
                         environment.devices, environment.pool, environment.log);
    TestSettings settings(QStringLiteral("line-profile-reduced"));
    LineProfileWindow window([&] { return std::vector<ImageSession*>{&session}; }, settings.store);
    window.set_active_session(&session);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.set_line({{5.0, 5.0}, {50.0, 50.0}});
    CHECK(window.computations_started() == 0);
    CHECK(window.status_text()->text().contains(QStringLiteral("shown reduced")));
    // Measured by itself once the image is there as large as the document.
    REQUIRE(session.apply(&window, process("gaussian_blur"),
                          process("gaussian_blur").default_parameters(), cpu()));
    REQUIRE(wait_until([&] { return window.profile() != nullptr; }));
    REQUIRE(session.image()->width() == 80);
    CHECK(shows(window, *session.image(), {{5.0, 5.0}, {50.0, 50.0}}, 1.0));
}

TEST_CASE("line profile window: distance in arcseconds, Copy and CSV",
          "[app][line_profile_window]") {
    Fixture fixture("csv");
    LineProfileWindow& profile = *fixture.profile;
    profile.set_line(across);
    fixture.settle();
    // Without a solution the unit has no choice, and the tooltip says why.
    CHECK_FALSE(profile.unit_box()->isEnabled());
    CHECK(profile.unit_box()->toolTip().contains(QStringLiteral("Plate Solve")));
    profile.set_arcseconds(true);
    CHECK_FALSE(profile.arcseconds());
    CHECK(profile.unit_box()->currentText() == QStringLiteral("Pixels"));
    CHECK_FALSE(profile.csv_text().contains("arcsec"));

    // A solution, as Plate Solve writes it, takes effect at once, and so does its undo.
    starbench::ImageMetadata metadata = fixture.session().document().metadata();
    starbench::write_world_coordinates(
        metadata, starbench::WorldCoordinates::from_pointing({83.8, -5.4}, image_width,
                                                             image_height, 1.234, 12.0, false));
    REQUIRE(fixture.session().set_metadata(profile.window(), metadata, QStringLiteral("Solve"),
                                           QStringLiteral("Solved")));
    REQUIRE(wait_until([&] { return profile.arcseconds(); }));
    REQUIRE(profile.pixel_scale());
    CHECK(*profile.pixel_scale() == Catch::Approx(1.234).epsilon(1e-6));
    CHECK(profile.unit_box()->isEnabled());
    CHECK(profile.unit_box()->toolTip().contains(QStringLiteral("approximation")));
    CHECK(profile.plot()->distance_title().contains(QStringLiteral("arcsec")));
    fixture.settle();
    CHECK(profile.status_text()->text().contains(QStringLiteral("(210.9 arcsec)")));
    const QByteArray solved = profile.csv_text();
    CHECK(solved.contains("\ndistance_px,distance_arcsec,x,y,count,red,green,blue\n"));
    // Whatever unit is chosen.
    profile.set_arcseconds(false);
    CHECK(profile.csv_text() == solved);
    profile.set_arcseconds(true);

    // The file: the name of the image and of its file, never the folder.
    starbench::app::test::FileRequests requests;
    const std::filesystem::path file = fixture.directory / "saved.csv";
    requests.answer.paths = {QString::fromStdString(file.string())};
    profile.save_button()->click();
    REQUIRE(requests.requests.size() == 1);
    QFile saved(QString::fromStdString(file.string()));
    REQUIRE(saved.open(QIODevice::ReadOnly));
    const QByteArray text = saved.readAll();
    CHECK(text == solved);
    CHECK(text.contains("\n# File: field.fits\n"));
    CHECK(text.contains("\n# Line: 40, 60 to 200, 120\n"));
    CHECK_FALSE(text.contains(QByteArray::fromStdString(fixture.directory.filename().string())));
    CHECK(profile.status_text()->text() == QStringLiteral("Saved as saved.csv."));
    CHECK_FALSE(profile.save_csv(
        QString::fromStdString((fixture.directory / "missing" / "a.csv").string())));
    CHECK(profile.status_text()->text().contains(QStringLiteral("could not be written")));

    profile.copy_button()->click();
    const QString copied = QGuiApplication::clipboard()->text();
    CHECK(copied.startsWith(
        QStringLiteral("distance_px\tdistance_arcsec\tx\ty\tcount\tred\tgreen\tblue\n")));
    CHECK(copied.count(QLatin1Char('\n')) ==
          static_cast<qsizetype>(profile.profile()->samples.size() + 1));

    fixture.undo();
    REQUIRE(wait_until([&] { return !profile.arcseconds(); }));
    CHECK_FALSE(profile.unit_box()->isEnabled());
}

TEST_CASE("line profile window: the fields, the readout and the mark on the image",
          "[app][line_profile_window]") {
    Fixture fixture("fields");
    LineProfileWindow& profile = *fixture.profile;
    const auto& fields = profile.fields();
    fields[2]->setValue(100.0);
    fields[3]->setValue(50.0);
    REQUIRE(profile.line() == ProfileLine{{0.0, 0.0}, {100.0, 50.0}});
    fields[0]->setValue(20.5);
    CHECK(profile.line()->start == QPointF(20.5, 0.0));
    // At most the image's own width and height beyond its edges.
    fields[0]->setValue(-9999.0);
    CHECK(profile.line()->start.x() == -static_cast<double>(image_width));
    fields[3]->setValue(9999.0);
    CHECK(profile.line()->end.y() == 2.0 * image_height);
    profile.set_line(across);
    CHECK(fields[0]->value() == 40.0);
    CHECK(fields[3]->value() == 120.0);
    CHECK(profile.width_field()->minimum() == starbench::app::McpTools::smallest_profile_step);
    CHECK(profile.width_field()->maximum() == starbench::profile_width_maximum);
    fixture.settle();

    // The plot has the arrows once it has the focus; one line says what it reads, and the image
    // shows the place.
    const QImage without = fixture.view().grab().toImage();
    const int height = profile.readout()->height();
    profile.plot()->setFocus();
    key(*profile.plot(), Qt::Key_Home);
    for (int i = 0; i < 40; ++i) {
        key(*profile.plot(), Qt::Key_Right);
    }
    REQUIRE(profile.plot()->marker() == 40);
    const starbench::ProfileSample& sample = profile.profile()->samples[40];
    CHECK(profile.readout()->text().startsWith(QStringLiteral("40.0 px · x %1, y %2 · R ")
                                                   .arg(sample.point.x, 0, 'f', 1)
                                                   .arg(sample.point.y, 0, 'f', 1)));
    QApplication::processEvents();
    CHECK(profile.readout()->height() == height);
    const QImage with = fixture.view().grab().toImage();
    const QPointF ring = fixture.at(sample.point.x, sample.point.y);
    const auto part = [&](const QImage& picture) {
        const double ratio = picture.devicePixelRatio();
        return picture.copy(
            QRectF((ring.x() - 7) * ratio, (ring.y() - 7) * ratio, 14 * ratio, 14 * ratio)
                .toRect());
    };
    CHECK(part(with) != part(without));
}

TEST_CASE("line profile window: what is kept, and what goes with the window",
          "[app][line_profile_window]") {
    Fixture fixture("kept");
    fixture.profile->set_line(across);
    fixture.profile->set_line_width(3.5);
    fixture.profile->set_arcseconds(true);
    // Minimised, the image is clean, and the line is back with the window.
    fixture.window.minimise_process_window(fixture.profile);
    QApplication::processEvents();
    CHECK(fixture.view().findChild<QWidget*>(QStringLiteral("line_profile_overlay")) == nullptr);
    fixture.window.restore_process_window(fixture.profile);
    REQUIRE(wait_until([&] { return fixture.profile->isVisible(); }));
    CHECK(fixture.profile->line() == across);
    CHECK(fixture.view().findChild<QWidget*>(QStringLiteral("line_profile_overlay")) != nullptr);

    fixture.window.close_all_process_windows();
    REQUIRE(wait_until([&] { return fixture.window.line_profile_window() == nullptr; }));
    CHECK(fixture.view().findChild<QWidget*>(QStringLiteral("line_profile_overlay")) == nullptr);
    CHECK(fixture.window.status_line().explanation().isEmpty());
    // Where the line was, the tool works again.
    fixture.window.selection_menu().tools().set_tool(SelectionTool::rectangle);
    Pointer(fixture.view()).drag(fixture.at(120, 90), fixture.at(180, 140));
    REQUIRE(wait_until([&] { return !fixture.session().busy(); }));
    CHECK(fixture.session().document().selection().has_value());
    const std::size_t position = fixture.session().document().history_position();
    LineProfileWindow* again = fixture.window.open_line_profile_window();
    CHECK_FALSE(again->line());
    CHECK(again->line_width() == 3.5);
    QSettings& store = fixture.settings.settings.store();
    store.beginGroup(QString::fromLatin1(LineProfileWindow::settings_group));
    CHECK(store.value(QStringLiteral("unit")).toString() == QStringLiteral("arcsec"));
    QStringList kept = store.childKeys();
    kept.sort();
    CHECK(kept == QStringList{QStringLiteral("unit"), QStringLiteral("width")});
    store.endGroup();
    CHECK(fixture.session().document().history_position() == position);
}

TEST_CASE("line profile window: fits a small screen and works by keyboard",
          "[app][line_profile_window]") {
    // The low screen of main_window_test.cpp.
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 564));
    Fixture fixture("small");
    LineProfileWindow& profile = *fixture.profile;
    starbench::app::FloatingProcessWindow* floating = fixture.window.floating_window_of(&profile);
    REQUIRE(floating != nullptr);
    const QRect room = floating->room();
    CHECK(wait_until([&] {
        QApplication::processEvents();
        return floating->frame().top() >= room.top() &&
               floating->frame().bottom() <= room.bottom() &&
               starbench::app::test::bottom_on_desktop(*profile.save_button()) <= room.bottom() + 1;
    }));
    // The window has the same size whatever it says.
    const QSize least = profile.minimumSizeHint();
    const QSize size = profile.size();
    profile.set_line(across);
    fixture.settle();
    QApplication::processEvents();
    CHECK(profile.minimumSizeHint() == least);
    CHECK(profile.size() == size);

    // Every control is reached with Tab, the plot among them.
    std::vector<QWidget*> wanted{profile.image_box(), profile.draw_button(), profile.width_field(),
                                 profile.plot(),      profile.copy_button(), profile.save_button()};
    for (QWidget* field : profile.fields()) {
        wanted.push_back(field);
    }
    std::vector<const QWidget*> reached;
    const QWidget* at = profile.image_box();
    do {
        if (profile.isAncestorOf(at) && (at->focusPolicy() & Qt::TabFocus) != 0) {
            reached.push_back(at);
        }
        at = at->nextInFocusChain();
    } while (at != profile.image_box());
    for (const QWidget* each : wanted) {
        CAPTURE(each->objectName());
        CHECK(std::find(reached.begin(), reached.end(), each) != reached.end());
        // And says what it does.
        CHECK_FALSE(each->toolTip().isEmpty());
    }

    // From the image box with Tab to Start y, whose number is typed.
    fixture.window.activateWindow();
    profile.image_box()->setFocus(Qt::TabFocusReason);
    REQUIRE(wait_until([&] { return QApplication::focusWidget() == profile.image_box(); }));
    for (QWidget* next :
         std::vector<QWidget*>{profile.draw_button(), profile.fields()[0], profile.fields()[1]}) {
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Tab);
        CAPTURE(next->objectName());
        REQUIRE(QApplication::focusWidget() == next);
    }
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_A, Qt::ControlModifier);
    QTest::keyClicks(QApplication::focusWidget(), QStringLiteral("72.5"));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    CHECK(profile.line() == ProfileLine{{40.0, 72.5}, across.end});
}

#ifdef STARBENCH_WITH_TRANSLATIONS
TEST_CASE("line profile window: its parts in German", "[app][language][line_profile_window]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    REQUIRE(QCoreApplication::installTranslator(&german));
    {
        Fixture fixture("german");
        LineProfileWindow& profile = *fixture.profile;
        CHECK(profile.windowTitle() == QStringLiteral("Helligkeitsprofil"));
        CHECK(profile.draw_button()->text() == QStringLiteral("Im Bild zeichnen"));
        CHECK(profile.unit_box()->itemText(1) == QStringLiteral("Bogensekunden"));
        CHECK(profile.plot()->note().contains(QStringLiteral("„Im Bild zeichnen“")));
        // The longer texts change neither the size of the window nor hide a button.
        profile.set_line(across);
        fixture.settle();
        CHECK(profile.status_text()->text().startsWith(QStringLiteral("Länge 170.9 px")));
        CHECK(profile.minimumSizeHint().width() <= 700);
        const QSize size = profile.size();
        const int height = profile.status_text()->height();
        fixture.crop();
        fixture.settle();
        QApplication::processEvents();
        CHECK(profile.status_text()->text().contains(QStringLiteral("Wiederherstellen")));
        CHECK(profile.size() == size);
        CHECK(profile.status_text()->height() == height);
    }
    QCoreApplication::removeTranslator(&german);
}
#endif
