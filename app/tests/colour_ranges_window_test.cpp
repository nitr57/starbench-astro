// SPDX-License-Identifier: GPL-3.0-or-later

// The process window of Colour Ranges (colour_ranges_panel.h) in a real main window: the range
// edited shows its section alone, chosen by its button or a click on the strip; Pick on Image
// chooses the range of the colour clicked, centres the free range, refuses grey and ends with
// Esc; the marks of changed ranges, Reset Range and Reset All Ranges; Result: Weight of a range
// shows the range edited; a process icon keeps the settings through its file and opens with them;
// the window fits a small screen with each range edited; an adjustment layer suits it; and its
// parts in German.

#include "app_test_support.h"
#include "colour_ranges_panel.h"
#include "compute_devices.h"
#include "floating_process_window.h"
#include "help_tip.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_icon_file.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_window.h"
#include "small_widgets.h"
#include "test_support.h"

#include <starbench/colour_ranges.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPushButton>
#include <QRect>
#include <QTest>
#include <QThreadPool>
#include <QToolButton>
#include <QTranslator>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using starbench::ParameterSet;
using starbench::app::ColourRangesPanel;
using starbench::app::ImageView;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t image_width = 120;
constexpr std::size_t image_height = 80;

/// Three patches side by side: an orange red (hue near 10), a blue (hue near 217) and a grey.
starbench::Image patches() {
    starbench::Image image(image_width, image_height, 3);
    for (std::size_t y = 0; y < image_height; ++y) {
        for (std::size_t x = 0; x < image_width; ++x) {
            float r = 0.5F;
            float g = 0.5F;
            float b = 0.5F;
            if (x < 40) {
                r = 0.7F;
                g = 0.25F;
                b = 0.2F;
            } else if (x < 80) {
                r = 0.2F;
                g = 0.4F;
                b = 0.7F;
            }
            image.at(x, y, 0) = r;
            image.at(x, y, 1) = g;
            image.at(x, y, 2) = b;
        }
    }
    return image;
}

/// A main window with the patches open at 100 %, and the window of Colour Ranges open on it.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_colour_ranges_") + name)),
          settings(QStringLiteral("colour-ranges-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
        starbench::save_image(patches(), directory / "patches.fits");
        window.open_files({QString::fromStdString((directory / "patches.fits").string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 1);
        image = window.image_windows().front();
        image->view().zoom_actual_pixels();
        processes = window.open_process_window(starbench::app::test::process("colour_ranges"));
        REQUIRE(processes != nullptr);
        REQUIRE(wait_until([&] { return processes->isVisible(); }));
        panel = processes->colour_ranges_panel();
        REQUIRE(panel != nullptr);
        QApplication::processEvents();
    }

    [[nodiscard]] ImageView& view() const { return image->view(); }
    [[nodiscard]] ParameterSet parameters() const { return processes->form().parameters(); }
    void set(const char* identifier, const starbench::ParameterValue& value) const {
        ParameterSet changed = parameters();
        changed.set(identifier, value);
        processes->form().set_parameters(changed);
        QApplication::processEvents();
    }
    [[nodiscard]] QPointF at(QPointF image_point) const {
        return view().widget_point_of(image_point);
    }
    /// The section of a range, by the group the form gives it.
    [[nodiscard]] QString section(std::size_t range) const {
        return processes->form().section_of_parameter(
            QString::fromStdString(starbench::colour_range_parameter(range, "hue_shift")));
    }
    /// The ranges whose sections are shown.
    [[nodiscard]] std::vector<std::size_t> shown_sections() const {
        std::vector<std::size_t> shown;
        for (std::size_t range = 0; range < starbench::colour_range_count; ++range) {
            if (!processes->form().section_hidden(section(range))) {
                shown.push_back(range);
            }
        }
        return shown;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
    ImageWindow* image = nullptr;
    ProcessWindow* processes = nullptr;
    ColourRangesPanel* panel = nullptr;
};

void send(QWidget& widget, QEvent::Type type, QPointF position, Qt::MouseButton button,
          Qt::MouseButtons buttons) {
    QMouseEvent event(type, position, widget.mapToGlobal(position), button, buttons,
                      Qt::NoModifier);
    QApplication::sendEvent(&widget, &event);
}

void click(QWidget& widget, QPointF position) {
    send(widget, QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton);
    send(widget, QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton);
}

bool key(QWidget& widget, int code) {
    QKeyEvent override(QEvent::ShortcutOverride, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &override);
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
    return override.isAccepted();
}

} // namespace

TEST_CASE("colour ranges window: the range edited shows its section alone",
          "[app][colour_ranges_window]") {
    Fixture fixture("choice");
    CHECK(fixture.panel->edited() == 0);
    CHECK(fixture.shown_sections() == std::vector<std::size_t>{0});
    CHECK(fixture.panel->range_button(0)->isChecked());
    // The sections of the protection and the result's row stay; Range shown has no row.
    CHECK_FALSE(fixture.processes->form().section_hidden(
        fixture.processes->form().section_of_parameter(QStringLiteral("colour_limit"))));
    auto* shown_row = fixture.processes->form().findChild<QWidget*>(QStringLiteral("shown_range"));
    REQUIRE(shown_row != nullptr);
    CHECK_FALSE(shown_row->isVisibleTo(fixture.processes));

    // A button edits its range; the values of the others stay as they are.
    fixture.set("red_saturation", 40.0);
    fixture.panel->range_button(3)->click();
    CHECK(fixture.panel->edited() == 3);
    CHECK(fixture.shown_sections() == std::vector<std::size_t>{3});
    CHECK(fixture.panel->range_button(3)->isChecked());
    CHECK_FALSE(fixture.panel->range_button(0)->isChecked());
    CHECK(fixture.parameters().real("red_saturation") == 40.0);
    fixture.panel->range_button(starbench::free_colour_range)->click();
    CHECK(fixture.shown_sections() == std::vector<std::size_t>{starbench::free_colour_range});

    // A click on the strip edits the range that takes the hue most: 185 degrees is cyan's.
    auto* strip = fixture.panel->strip();
    const double x = strip->x_of(185.0);
    CHECK(strip->hue_at(QPointF(x, 5.0)).has_value());
    click(*strip, QPointF(x, strip->height() / 2.0));
    CHECK(fixture.panel->edited() == 4);
    CHECK(fixture.shown_sections() == std::vector<std::size_t>{4});
    // Its hover says the hue and the ranges that take it.
    QMouseEvent move(QEvent::MouseMove, QPointF(x, 5.0), strip->mapToGlobal(QPointF(x, 5.0)),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(strip, &move);
    CHECK(fixture.processes->explanation()->text().startsWith(QStringLiteral("Hue 185°: Cyan")));
}

TEST_CASE("colour ranges window: Pick on Image chooses the range of the colour clicked",
          "[app][colour_ranges_window]") {
    Fixture fixture("pick");
    QWidget* overlay = nullptr;
    // Off: clicks go to the image.
    CHECK_FALSE(fixture.panel->picking());
    REQUIRE(fixture.panel->pick_view() == &fixture.view());
    const QPointF blue = fixture.at({60.5, 40.5});
    const QPointF red = fixture.at({20.5, 40.5});
    const QPointF grey = fixture.at({100.5, 40.5});
    CHECK(fixture.panel->hue_at_pixel({60.5, 40.5}).has_value());
    CHECK_FALSE(fixture.panel->hue_at_pixel({100.5, 40.5}).has_value());

    fixture.panel->pick_button()->click();
    REQUIRE(fixture.panel->picking());
    for (QObject* child : fixture.view().children()) {
        if (child->objectName() == QStringLiteral("colour_ranges_overlay")) {
            overlay = qobject_cast<QWidget*>(child);
        }
    }
    REQUIRE(overlay != nullptr);
    CHECK(fixture.view().childAt(blue.toPoint()) == overlay);
    CHECK(overlay->cursor().shape() == Qt::CrossCursor);
    CHECK(fixture.processes->image_hint().startsWith(QStringLiteral("Pick on Image")));
    // Grey has no hue: nothing chosen, picking stays on, the line says why.
    click(*overlay, grey);
    CHECK(fixture.panel->picking());
    CHECK(fixture.panel->edited() == 0);
    CHECK(fixture.processes->image_hint().contains(QStringLiteral("no hue")));
    // The blue patch: blue edited, picking ends.
    click(*overlay, blue);
    CHECK_FALSE(fixture.panel->picking());
    CHECK(fixture.panel->edited() == 5);
    CHECK(fixture.shown_sections() == std::vector<std::size_t>{5});
    CHECK(fixture.processes->image_hint().isEmpty());
    CHECK(fixture.processes->message_label()->text().startsWith(QStringLiteral("Picked the hue")));
    CHECK(overlay->testAttribute(Qt::WA_TransparentForMouseEvents));
    // The red patch, whose hue lies near 10: red.
    fixture.panel->set_picking(true);
    click(*overlay, red);
    CHECK(fixture.panel->edited() == 0);

    // With the free range edited, the pick centres it on the hue, keeping its length.
    fixture.panel->set_edited(starbench::free_colour_range);
    const double hue = *fixture.panel->hue_at_pixel({60.5, 40.5});
    fixture.panel->set_picking(true);
    click(*overlay, blue);
    CHECK(fixture.panel->edited() == starbench::free_colour_range);
    const double start = fixture.parameters().real("free_start");
    const double end = fixture.parameters().real("free_end");
    CHECK(end - start == 40.0);
    CHECK(std::abs((start + end) / 2.0 - hue) <= 0.1);
    // A range across 0/360 keeps its length; the whole circle stays the whole circle.
    const auto pick_free = [&](double from, double to) {
        fixture.set("free_start", from);
        fixture.set("free_end", to);
        fixture.panel->set_picking(true);
        click(*overlay, blue);
        const double picked_start = fixture.parameters().real("free_start");
        const double picked_end = fixture.parameters().real("free_end");
        return std::pair{picked_start, picked_end};
    };
    const auto [whole_start, whole_end] = pick_free(0.0, 360.0);
    CHECK(whole_start == 0.0);
    CHECK(whole_end == 360.0);
    const auto [wide_start, wide_end] = pick_free(30.0, 10.0);
    CHECK(std::abs(std::fmod(wide_end - wide_start + 360.0, 360.0) - 340.0) < 1e-9);
    CHECK(std::abs(std::fmod(wide_start + 170.0, 360.0) - hue) <= 0.1);

    // Esc over the image ends picking without a pick; the button again too.
    fixture.panel->set_picking(true);
    CHECK(key(fixture.view(), Qt::Key_Escape));
    CHECK_FALSE(fixture.panel->picking());
    CHECK_FALSE(key(fixture.view(), Qt::Key_Escape));
    fixture.panel->pick_button()->click();
    fixture.panel->pick_button()->click();
    CHECK_FALSE(fixture.panel->picking());
    // Outside the image nothing is picked.
    fixture.panel->set_picking(true);
    CHECK_FALSE(fixture.panel->pick_at(fixture.at({-5.0, -5.0})));
    CHECK(fixture.panel->picking());
    // The window hidden: no picking.
    fixture.processes->hide();
    QApplication::processEvents();
    CHECK(fixture.panel->pick_view() == nullptr);
    CHECK_FALSE(fixture.panel->picking());
}

TEST_CASE("colour ranges window: marks of changed ranges and the resets",
          "[app][colour_ranges_window]") {
    Fixture fixture("reset");
    const auto marked = [&](std::size_t range) {
        return ColourRangesPanel::marked(*fixture.panel->range_button(range));
    };
    for (std::size_t range = 0; range < starbench::colour_range_count; ++range) {
        CHECK_FALSE(marked(range));
    }
    CHECK_FALSE(fixture.panel->reset_range_button()->isEnabled());
    CHECK_FALSE(fixture.panel->reset_all_button()->isEnabled());
    CHECK(fixture.panel->strip()->marks().empty());

    fixture.set("red_saturation", 30.0);
    fixture.set("blue_width", 60.0);
    fixture.set("free_end", 250.0);
    fixture.set("colour_limit", 0.05);
    CHECK(marked(0));
    CHECK(marked(5));
    CHECK(marked(starbench::free_colour_range));
    CHECK_FALSE(marked(1));
    CHECK(fixture.panel->strip()->marks().size() == 3);
    CHECK(fixture.panel->reset_range_button()->isEnabled());
    CHECK(fixture.panel->reset_all_button()->isEnabled());

    // Reset Range: the range edited only.
    fixture.panel->reset_range_button()->click();
    CHECK_FALSE(marked(0));
    CHECK(fixture.parameters().real("red_saturation") == 0.0);
    CHECK(fixture.parameters().real("blue_width") == 60.0);
    CHECK_FALSE(fixture.panel->reset_range_button()->isEnabled());
    // Reset All Ranges: every range, the protection stays.
    fixture.panel->reset_all_button()->click();
    for (std::size_t range = 0; range < starbench::colour_range_count; ++range) {
        CHECK_FALSE(marked(range));
    }
    CHECK(fixture.parameters().real("blue_width") == 45.0);
    CHECK(fixture.parameters().real("free_end") == 220.0);
    CHECK(fixture.parameters().real("colour_limit") == 0.05);
    CHECK_FALSE(fixture.panel->reset_all_button()->isEnabled());
}

TEST_CASE("colour ranges window: the weight shown is the range edited, through an icon too",
          "[app][colour_ranges_window][process_icons]") {
    Fixture fixture("icon");
    ParameterSet parameters = fixture.parameters();
    parameters.set_from_text("result", "weight");
    parameters.set("cyan_hue_shift", -20.0);
    parameters.set("free_saturation", 50.0);
    fixture.processes->form().set_parameters(parameters);
    QApplication::processEvents();
    fixture.panel->range_button(4)->click();
    CHECK(fixture.parameters().choice("shown_range") == "cyan");
    fixture.panel->range_button(6)->click();
    CHECK(fixture.parameters().choice("shown_range") == "purple");

    // Kept as an icon, written to its file and read again, loaded into a window: the settings
    // and the range shown, which the window edits.
    fixture.processes->keep_button()->click();
    starbench::app::ProcessIconWorkspace& icons = fixture.window.process_icons();
    REQUIRE(icons.icons().size() >= 1);
    const starbench::app::ProcessIcon icon = icons.icons().entries().back().icon;
    CHECK(icon.parameters.choice("shown_range") == "purple");
    const std::vector<starbench::app::ProcessIcon> written{icon};
    const starbench::app::ProcessIconReading reading =
        starbench::app::read_process_icons(starbench::app::write_process_icons(written));
    REQUIRE(reading.error.isEmpty());
    REQUIRE(reading.icons.size() == 1);
    CHECK(reading.icons.front().parameters == icon.parameters);

    fixture.processes->reset_button()->click();
    QApplication::processEvents();
    fixture.panel->range_button(1)->click();
    CHECK(fixture.parameters().choice("result") == "image");
    starbench::app::ProcessIconWorkspace::load_into(*fixture.processes, reading.icons.front());
    QApplication::processEvents();
    CHECK(fixture.parameters() == icon.parameters);
    CHECK(fixture.panel->edited() == 6);
    CHECK(fixture.shown_sections() == std::vector<std::size_t>{6});
    CHECK(ColourRangesPanel::marked(*fixture.panel->range_button(4)));
    CHECK(ColourRangesPanel::marked(*fixture.panel->range_button(starbench::free_colour_range)));

    // It suits an adjustment layer.
    CHECK(starbench::app::suits_adjustment_layer(
        starbench::app::test::process("colour_ranges").declaration()));
}

TEST_CASE("colour ranges window: fits a small screen with each range edited",
          "[app][colour_ranges_window][process_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("colour-ranges-small-screen"));
    // The low screen of main_window_test.cpp.
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 564));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ProcessWindow* opened =
        window.open_process_window(starbench::app::test::process("colour_ranges"));
    starbench::app::FloatingProcessWindow* floating_window = window.floating_window_of(opened);
    REQUIRE(floating_window != nullptr);
    starbench::app::FloatingProcessWindow& floating = *floating_window;
    const QRect room = floating.room();
    ColourRangesPanel* panel = opened->colour_ranges_panel();
    REQUIRE(panel != nullptr);
    const auto inside = [&] {
        QApplication::processEvents();
        return floating.height() == starbench::app::test::fitted_height(floating) &&
               floating.frame().top() >= room.top() && floating.frame().bottom() <= room.bottom() &&
               starbench::app::test::bottom_on_desktop(*opened->apply_button()) <=
                   room.bottom() + 1;
    };
    opened->form().fold_all_sections(false);
    for (std::size_t range = 0; range < starbench::colour_range_count; ++range) {
        CAPTURE(range);
        panel->set_edited(range);
        CHECK(wait_until(inside));
    }
}

#ifdef STARBENCH_WITH_TRANSLATIONS
TEST_CASE("colour ranges window: its parts in German", "[app][language][colour_ranges_window]") {
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    REQUIRE(QCoreApplication::installTranslator(&german));
    {
        starbench::app::ComputeDevices devices;
        ProcessWindow window(starbench::app::test::process("colour_ranges"), devices);
        ColourRangesPanel* panel = window.colour_ranges_panel();
        REQUIRE(panel != nullptr);
        CHECK(panel->pick_button()->text() == QStringLiteral("Im Bild wählen"));
        CHECK(panel->reset_range_button()->text() == QStringLiteral("Bereich zurücksetzen"));
        CHECK(panel->reset_all_button()->text() == QStringLiteral("Alle Bereiche zurücksetzen"));
    }
    CHECK(german.translate("starbench::app::processes::colour_ranges", "Colour Ranges") ==
          QStringLiteral("Farbbereiche"));
    CHECK(german.translate("starbench::app::processes::colour_ranges", "Magenta") ==
          QStringLiteral("Magenta"));
    CHECK(german.translate("starbench::app::ColourRangesPanel", "Reset All Ranges") ==
          QStringLiteral("Alle Bereiche zurücksetzen"));
    QCoreApplication::removeTranslator(&german);
}
#endif
