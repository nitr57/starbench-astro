// SPDX-License-Identifier: GPL-3.0-or-later

// What a run found in the process windows that show it below their settings (the colour
// calibrations, Continuum Subtraction): in a low workspace it scrolls with the settings, and the
// message, the target line and the buttons stay in sight (ParameterForm::set_trailing_part).
// Match Fields, whose findings grow with its fields, is in floating_windows_test.cpp.

// Before Qt's headers, whose keyword signals their function of that name meets.
#include <starbench/catalogue_colour_calibration.h>
#include <starbench/continuum.h>

#include "app_test_support.h"
#include "colour_calibration_panel.h"
#include "continuum_panel.h"
#include "floating_process_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "steady_text.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QApplication>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTest>
#include <QThreadPool>

#include <any>
#include <cstddef>
#include <memory>
#include <string>

using starbench::app::FloatingProcessWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::ScreenRoom;
using starbench::app::test::TestSettings;

namespace {

void settle() {
    for (int i = 0; i < 6; ++i) {
        QApplication::processEvents();
    }
}

/// A calibration with four warnings and a plot.
std::any calibration_findings() {
    const auto found = std::make_shared<starbench::CatalogueColourCalibration>();
    found->factors = {1.1234, 1.0, 1.3211};
    found->spectrum_stars = 190;
    found->report.fit.used = 280;
    for (int i = 0; i < 30; ++i) {
        starbench::ColourFitStarResult star;
        star.usable = true;
        star.expected = {0.01 * i, 0.02 * i};
        star.measured = {0.011 * i, 0.021 * i};
        star.used = {true, true};
        found->report.fit.stars.push_back(star);
    }
    for (int i = 0; i < 4; ++i) {
        found->warnings.push_back(
            "The measured colours follow the expected ones with a slope of 0.81 instead of 1: the "
            "image may be stretched, or the curves may not describe the camera.");
    }
    return std::shared_ptr<const starbench::CatalogueColourCalibration>(found);
}

/// A subtraction with three colour images as the continuum and a caution for each.
std::any continuum_findings() {
    const auto found = std::make_shared<starbench::ContinuumSubtraction>();
    for (const char* name : {"Red", "Green", "Blue"}) {
        for (std::size_t channel = 0; channel < 3; ++channel) {
            starbench::ContinuumCandidate candidate;
            candidate.image = std::string("Masterlight_NGC7000_") + name + "_300s";
            candidate.channel = channel;
            candidate.channels = 3;
            candidate.weight = 0.0513;
            candidate.weight_error = 0.00041;
            candidate.share = 1.0 / 3.0;
            found->report.candidates.push_back(candidate);
        }
        found->blur.push_back(0.0);
        found->report.cautions.push_back(
            std::string("The stars of ") + name +
            " lie 0.70 pixels from those of the narrowband image: the stars leave pairs of dark "
            "and "
            "bright residuals. Register the images onto each other again.");
    }
    return std::shared_ptr<const starbench::ContinuumSubtraction>(found);
}

} // namespace

TEST_CASE("findings room: what a run found scrolls with the settings in a low workspace",
          "[app][floating][held]") {
    const bool continuum = GENERATE(false, true);
    const int height = GENERATE(768, 690);
    CAPTURE(continuum, height);
    TestSettings settings(QStringLiteral("findings-room"));
    const ScreenRoom screen(QRect(0, 0, 1366, 768));
    QThreadPool pool;
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, height);
    window.move(0, 0);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ProcessWindow* process = window.open_process_window(starbench::app::test::process(
        continuum ? "continuum_subtraction" : "spectrophotometric_colour_calibration"));
    REQUIRE(process != nullptr);
    settle();
    FloatingProcessWindow* floating = window.floating_window_of(process);
    REQUIRE(floating != nullptr);
    REQUIRE(floating->held());
    const auto inside = [&](const QWidget& part) {
        return part.isVisible() &&
               floating->rect().contains(QRect(part.mapTo(floating, QPoint(0, 0)), part.size()));
    };
    auto* area = process->form().findChild<QScrollArea*>(QStringLiteral("rows_area"));
    REQUIRE(area != nullptr);
    // Before the first run too, Tab goes from the settings on to the panel.
    if (!continuum) {
        const auto* import = process->findChild<QPushButton*>(QStringLiteral("import_curve"));
        REQUIRE(import != nullptr);
        CHECK(area->widget()->isAncestorOf(import->previousInFocusChain()));
    }

    QLabel* summary = nullptr;
    if (continuum) {
        process->continuum_panel()->show_findings(continuum_findings());
        summary = process->continuum_panel()->summary();
    } else {
        process->colour_panel()->show_findings(calibration_findings());
        summary = process->colour_panel()->summary();
    }
    settle();
    CAPTURE(floating->room(), floating->frame());
    CHECK(floating->room().contains(floating->frame()));
    CHECK(inside(*process->apply_button()));
    CHECK(inside(*process->message_place()));
    // The findings are in view from their first line, and the settings can be reached.
    CHECK(process->form().rows_scroll());
    const int first = summary->mapTo(area->viewport(), QPoint(0, 0)).y();
    CHECK(first >= 0);
    CHECK(first < area->viewport()->height());
    CHECK(summary->height() >= summary->heightForWidth(summary->width()));
    CHECK(area->viewport()->height() > 100);

    // The next run hides them without moving the buttons under the pointer.
    const QPoint apply = process->apply_button()->mapTo(floating, QPoint(0, 0));
    if (continuum) {
        process->continuum_panel()->clear_findings();
    } else {
        process->colour_panel()->clear_findings();
    }
    settle();
    CHECK(process->apply_button()->mapTo(floating, QPoint(0, 0)) == apply);
    // The settings are in view meanwhile, not the room the findings keep.
    CHECK(area->verticalScrollBar()->value() == 0);

    // Found while the window is minimised, they come into view once it is back.
    REQUIRE(window.minimise_process_window(process) != nullptr);
    settle();
    if (continuum) {
        process->continuum_panel()->show_findings(continuum_findings());
    } else {
        process->colour_panel()->show_findings(calibration_findings());
    }
    settle();
    REQUIRE(window.restore_process_window(process) != nullptr);
    settle();
    const int restored = summary->mapTo(area->viewport(), QPoint(0, 0)).y();
    CHECK(restored >= 0);
    CHECK(restored < area->viewport()->height());
}

TEST_CASE("findings room: a run that ends without findings gives their room back",
          "[app][floating][held]") {
    const bool continuum = GENERATE(false, true);
    CAPTURE(continuum);
    TestSettings settings(QStringLiteral("findings-room-back"));
    const ScreenRoom screen(QRect(0, 0, 1366, 1500));
    QThreadPool pool;
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 1500);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ProcessWindow* process = window.open_process_window(starbench::app::test::process(
        continuum ? "continuum_subtraction" : "spectrophotometric_colour_calibration"));
    REQUIRE(process != nullptr);
    settle();
    FloatingProcessWindow* floating = window.floating_window_of(process);
    REQUIRE(floating != nullptr);
    const auto show = [&](const std::any& findings) {
        if (continuum) {
            process->continuum_panel()->show_findings(findings);
        } else {
            process->colour_panel()->show_findings(findings);
        }
        settle();
    };
    const int opened = floating->height();
    show(continuum ? continuum_findings() : calibration_findings());
    const int found = floating->height();
    REQUIRE(found > opened);
    CHECK_FALSE(process->form().rows_scroll());
    // The next run keeps the room of the last findings until it has ended, here with an error.
    if (continuum) {
        process->continuum_panel()->clear_findings();
    } else {
        process->colour_panel()->clear_findings();
    }
    settle();
    CHECK(floating->height() == found);
    show(std::any());
    CHECK(floating->height() == opened);
    CHECK_FALSE(process->form().rows_scroll());
}

TEST_CASE("findings room: no scroll bar where the findings fit", "[app][floating][held]") {
    TestSettings settings(QStringLiteral("findings-room-bar"));
    const ScreenRoom screen(QRect(0, 0, 1366, 1500));
    QThreadPool pool;
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 1500);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ProcessWindow* process = window.open_process_window(
        starbench::app::test::process("spectrophotometric_colour_calibration"));
    REQUIRE(process != nullptr);
    const auto* area = process->form().findChild<QScrollArea*>(QStringLiteral("rows_area"));
    REQUIRE(area != nullptr);
    // A bar that is shown for a moment while the window grows makes the texts narrower. Some of
    // them take one line more then, and must not keep it.
    for (std::size_t words = 8; words < 68; ++words) {
        CAPTURE(words);
        const auto found = std::make_shared<starbench::CatalogueColourCalibration>();
        found->factors = {1.1, 1.0, 1.3};
        for (std::size_t i = 0; i < 4; ++i) {
            std::string warning;
            for (std::size_t word = 0; word < words + i; ++word) {
                warning += std::string(2 + (7 * word + 3 * i) % 9, 'e') + ' ';
            }
            found->warnings.push_back(warning);
        }
        process->colour_panel()->show_findings(
            std::shared_ptr<const starbench::CatalogueColourCalibration>(found));
        settle();
        CHECK_FALSE(process->form().rows_scroll());
        CHECK_FALSE(area->verticalScrollBar()->isVisible());
        if (words % 2 == 0) {
            process->colour_panel()->show_findings(std::any());
            settle();
        }
    }
}

TEST_CASE("findings room: a window goes back to its place when the workspace is higher again",
          "[app][floating][held]") {
    // One that is as high as the workspace, and a low one the user put further down.
    const bool tall = GENERATE(true, false);
    CAPTURE(tall);
    TestSettings settings(QStringLiteral("findings-room-place"));
    const ScreenRoom screen(QRect(0, 0, 1366, 768));
    QThreadPool pool;
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.move(0, 0);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    ProcessWindow* process = window.open_process_window(starbench::app::test::process(
        tall ? "spectrophotometric_colour_calibration" : "linear_fit"));
    REQUIRE(process != nullptr);
    settle();
    FloatingProcessWindow* floating = window.floating_window_of(process);
    REQUIRE(floating != nullptr);
    REQUIRE(floating->held());
    if (!tall) {
        floating->move_frame(floating->room().bottomLeft() +
                             QPoint(40, 1 - floating->height() - 20));
        settle();
    }
    const QRect put = floating->frame();
    REQUIRE(floating->room().contains(put));
    REQUIRE(put.top() > floating->room().top());
    for (const int height : {700, 620, 480}) {
        CAPTURE(height);
        window.resize(1366, height);
        settle();
        REQUIRE(floating->room().bottom() < put.bottom());
        const QRect lowered = floating->frame();
        CHECK(floating->room().contains(lowered));
        // Lower still and back: it takes the height it gets back on the way.
        window.resize(1366, 440);
        settle();
        window.resize(1366, height);
        settle();
        CHECK(floating->frame() == lowered);
        window.resize(1366, 768);
        settle();
        CHECK(floating->frame() == put);
    }
}
