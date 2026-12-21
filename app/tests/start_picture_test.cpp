// SPDX-License-Identifier: GPL-3.0-or-later

// The start picture (start_picture.h): when a start shows it and keeps it for the least time;
// a start with it, driven with a clock of the test, shows the real steps of the main window and
// closes the picture once the window is up; tests and other starts without a start run never
// show it; the artwork at two pixel ratios; the setting and the environment variable. Nothing
// here waits for real time or depends on the font.

#include "app_test_support.h"
#include "appearance_panel.h"
#include "main_window.h"
#include "settings.h"
#include "start_picture.h"
#include "style.h"

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QGuiApplication>
#include <QImage>
#include <QScreen>
#include <QStringList>
#include <QThreadPool>

#include <chrono>
#include <vector>

using namespace starbench::app;
using namespace std::chrono_literals;
using starbench::app::test::TestSettings;

namespace {

/// A clock that stands still until the test moves it.
struct TestClock {
    std::chrono::steady_clock::time_point now{};
    StartRun::Clock clock() {
        return [this] { return now; };
    }
};

/// Records the waits of a start instead of waiting.
struct TestWaits {
    std::vector<std::chrono::milliseconds> waits;
    StartRun::Wait wait() {
        return [this](std::chrono::milliseconds time, StartPicture& /*picture*/) {
            waits.push_back(time);
        };
    }
};

bool any_start_picture_shown() {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (qobject_cast<StartPicture*>(widget) != nullptr && widget->isVisible()) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("start picture: shown in starts by hand with a display, kept for the least time only "
          "where nobody waits for the window",
          "[app][start_picture]") {
    const QString display = QStringLiteral("xcb");
    // A start by hand.
    StartPictureUse use = start_picture_use(true, false, false, false, display);
    CHECK(use.shown);
    CHECK(use.least_time);
    use = start_picture_use(true, false, false, false, QStringLiteral("wayland"));
    CHECK(use.shown);
    // Files from the file manager and --mcp: shown while the start takes, no longer.
    use = start_picture_use(true, false, true, false, display);
    CHECK(use.shown);
    CHECK(!use.least_time);
    use = start_picture_use(true, false, false, true, display);
    CHECK(use.shown);
    CHECK(!use.least_time);
    // Switched off by the setting or the environment, or without a display.
    CHECK(!start_picture_use(false, false, false, false, display).shown);
    CHECK(!start_picture_use(true, true, false, false, display).shown);
    CHECK(!start_picture_use(true, false, false, false, QStringLiteral("offscreen")).shown);
    CHECK(!start_picture_use(true, false, false, false, QStringLiteral("minimal")).shown);
    CHECK(!start_picture_use(false, false, false, false, display).least_time);
}

TEST_CASE("start picture: the environment variable switches it off", "[app][start_picture]") {
    const QByteArray before = qgetenv(start_picture_variable);
    qunsetenv(start_picture_variable);
    CHECK(!start_picture_switched_off_by_environment());
    qputenv(start_picture_variable, "0");
    CHECK(!start_picture_switched_off_by_environment());
    qputenv(start_picture_variable, "1");
    CHECK(start_picture_switched_off_by_environment());
    if (before.isNull()) {
        qunsetenv(start_picture_variable);
    } else {
        qputenv(start_picture_variable, before);
    }
}

TEST_CASE("start picture: never shown where no start runs, as in the tests and the tour",
          "[app][start_picture]") {
    TestSettings settings(QStringLiteral("start_picture_none"));
    // The platform of the tests has no display: a start would not show it either.
    CHECK(!start_picture_use(settings.settings.start_picture(), false, false, false,
                             QGuiApplication::platformName())
               .shown);
    // A main window made as the tests and the tour make it reports its steps to nobody.
    MainWindow window(*QThreadPool::globalInstance(), settings.settings);
    window.show();
    QApplication::processEvents();
    CHECK(!any_start_picture_shown());
    report_start_step(QStringLiteral("nobody listens"));
    CHECK(!any_start_picture_shown());
}

TEST_CASE("start picture: a start shows the real steps and closes the picture once the main "
          "window is up",
          "[app][start_picture]") {
    TestSettings settings(QStringLiteral("start_picture_run"));
    TestClock clock;
    TestWaits waits;
    StartPicture picture(QGuiApplication::primaryScreen());
    QStringList steps;
    QObject::connect(&picture, &StartPicture::step_changed,
                     [&steps](const QString& step) { steps << step; });
    {
        StartRun start(&picture, true, clock.clock(), waits.wait());
        CHECK(picture.isVisible());
        clock.now += 40ms;
        MainWindow window(*QThreadPool::globalInstance(), settings.settings);
        // The steps the main window takes, as it reports them while it is made.
        REQUIRE(steps.size() == 2);
        CHECK(steps[0] == QStringLiteral("Looking for graphics devices"));
        CHECK(steps[1] == QStringLiteral("Building the workspace and its panels"));
        start.step(QStringLiteral("Restoring the windows"));
        CHECK(picture.step() == QStringLiteral("Restoring the windows"));

        // 150 ms of start: the rest of the least time is waited, once, and only that.
        clock.now += 110ms;
        start.before_show();
        REQUIRE(waits.waits.size() == 1);
        CHECK(waits.waits[0] == start_picture_least_time - 150ms);
        CHECK(start.waited() == start_picture_least_time - 150ms);
        window.show();
        start.done(window);
        CHECK(!picture.isVisible());
        // The start is over: steps reach the picture no more.
        report_start_step(QStringLiteral("after the start"));
        CHECK(picture.step() == QStringLiteral("Restoring the windows"));
    }
    CHECK(!any_start_picture_shown());
}

TEST_CASE("start picture: a step time holds the picture at every step until it is skipped",
          "[app][start_picture]") {
    const QByteArray before = qgetenv(start_picture_step_time_variable);
    qunsetenv(start_picture_step_time_variable);
    CHECK(start_picture_step_time_from_environment() == 0ms);
    qputenv(start_picture_step_time_variable, "2500");
    CHECK(start_picture_step_time_from_environment() == 2500ms);
    qputenv(start_picture_step_time_variable, "slow");
    CHECK(start_picture_step_time_from_environment() == 0ms);
    qputenv(start_picture_step_time_variable, "-5");
    CHECK(start_picture_step_time_from_environment() == 0ms);
    qputenv(start_picture_step_time_variable, "99999999");
    CHECK(start_picture_step_time_from_environment() == start_picture_longest_step_time);
    if (before.isNull()) {
        qunsetenv(start_picture_step_time_variable);
    } else {
        qputenv(start_picture_step_time_variable, before);
    }

    TestSettings settings(QStringLiteral("start_picture_step_time"));
    MainWindow window(*QThreadPool::globalInstance(), settings.settings);
    window.show();
    TestClock clock;
    TestWaits waits;
    StartPicture picture(QGuiApplication::primaryScreen());
    StartRun start(&picture, false, clock.clock(), waits.wait());
    // Without a step time no step waits.
    report_start_step(QStringLiteral("first"));
    CHECK(waits.waits.empty());
    // With one: the picture as it is, then every step.
    start.set_step_time(2000ms);
    CHECK(waits.waits == std::vector<std::chrono::milliseconds>{2000ms});
    report_start_step(QStringLiteral("second"));
    report_start_step(QStringLiteral("third"));
    CHECK(waits.waits == std::vector<std::chrono::milliseconds>{2000ms, 2000ms, 2000ms});
    CHECK(picture.step() == QStringLiteral("third"));
    // A click or a key on the picture ends the holding for the rest of the start.
    emit picture.skipped();
    report_start_step(QStringLiteral("fourth"));
    CHECK(waits.waits.size() == 3);
    CHECK(picture.step() == QStringLiteral("fourth"));
    start.before_show();
    start.done(window);
    CHECK(!picture.isVisible());
}

TEST_CASE("start picture: no waiting after a long start, a skip, or where the least time does "
          "not apply",
          "[app][start_picture]") {
    TestSettings settings(QStringLiteral("start_picture_no_wait"));
    MainWindow window(*QThreadPool::globalInstance(), settings.settings);
    window.show();
    for (const int variant : {0, 1, 2}) {
        TestClock clock;
        TestWaits waits;
        StartPicture picture(QGuiApplication::primaryScreen());
        StartRun start(&picture, variant != 2, clock.clock(), waits.wait());
        if (variant == 0) {
            // The start took longer than the least time.
            clock.now += start_picture_least_time + 1ms;
        } else if (variant == 1) {
            // A click or a key on the picture.
            emit picture.skipped();
        }
        start.before_show();
        CHECK(waits.waits.empty());
        CHECK(start.waited() == 0ms);
        start.done(window);
        CHECK(!picture.isVisible());
    }
    // A start without the picture.
    TestWaits waits;
    StartRun start(nullptr, true, TestClock{}.clock(), waits.wait());
    report_start_step(QStringLiteral("no picture"));
    start.before_show();
    start.done(window);
    CHECK(waits.waits.empty());
}

TEST_CASE("start picture: the artwork at pixel ratios 1 and 2", "[app][start_picture]") {
    for (const qreal ratio : {1.0, 2.0}) {
        INFO("ratio " << ratio);
        const QImage image = start_picture_artwork(start_picture_size, ratio).toImage();
        CHECK(image.size() == start_picture_size * ratio);
        CHECK(image.devicePixelRatio() == ratio);
        // The frame in the separator grey, one device pixel wide.
        const QRgb frame = separator_colour().rgb();
        CHECK(image.pixel(0, 0) == frame);
        CHECK(image.pixel(image.width() - 1, image.height() / 2) == frame);
        CHECK(image.pixel(image.width() / 2, image.height() - 1) == frame);
        CHECK(image.pixel(1, image.height() / 2) != frame);
        // Opaque everywhere.
        CHECK(!image.hasAlphaChannel());
        // The lock-up: the bright star of the mark left of the middle and the teal line under
        // it; the glowing mark is the brightest part of the picture's upper half.
        int bright = 0;
        int teal = 0;
        for (int y = 0; y < image.height() / 2; ++y) {
            for (int x = 0; x < image.width() / 3; ++x) {
                const QColor pixel = image.pixelColor(x, y);
                if (pixel.lightness() > 230) {
                    ++bright;
                }
                if (pixel.green() > 150 && pixel.red() < 90) {
                    ++teal;
                }
            }
        }
        CHECK(bright > 40 * ratio * ratio);
        CHECK(teal > 200 * ratio * ratio);
        // The same on every start.
        CHECK(start_picture_artwork(start_picture_size, ratio).toImage() == image);
    }
    CHECK(start_picture_licence_line().contains(QStringLiteral("GPL-3.0-or-later")));
}

TEST_CASE("start picture: the setting in Edit › Settings › Appearance", "[app][start_picture]") {
    TestSettings settings(QStringLiteral("start_picture_setting"));
    CHECK(settings.settings.start_picture());
    AppearancePanel panel(settings.settings);
    auto* box = panel.findChild<QCheckBox*>(QStringLiteral("start_picture"));
    REQUIRE(box != nullptr);
    CHECK(box->isChecked());
    box->setChecked(false);
    // Cancel keeps the stored choice.
    panel.restore();
    CHECK(box->isChecked());
    CHECK(settings.settings.start_picture());
    box->setChecked(false);
    panel.store();
    CHECK(!settings.settings.start_picture());
    CHECK(!settings.store.value(QStringLiteral("appearance/start_picture")).toBool());
    CHECK(!start_picture_use(settings.settings.start_picture(), false, false, false,
                             QStringLiteral("xcb"))
               .shown);
}
