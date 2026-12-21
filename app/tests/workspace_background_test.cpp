// SPDX-License-Identifier: GPL-3.0-or-later

// The background of the workspace (workspace_background.h): the lock-up and its line on the empty
// workspace at two sizes and two pixel ratios, neutral and quiet within the bounds the design
// promises over the whole workspace; the plain surface while an image is open and for the plain
// choice; the choice applying at once, from Edit › Settings and after a restart; the star
// following the accent scheme; the drawing made once per size, not per paint. The probes count
// and compare pixels, so that they hold with any font.

#include "app_test_support.h"
#include "appearance_panel.h"
#include "image_window.h"
#include "main_window.h"
#include "settings.h"
#include "style.h"
#include "test_support.h"
#include "workspace_background.h"

#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QComboBox>
#include <QImage>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QPainter>
#include <QSettings>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>

using namespace starbench::app;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// Puts the scheme and the background in use back when the test ends.
struct LookInUse {
    LookInUse() : scheme(accent_scheme()), background(workspace_background()) {}
    ~LookInUse() {
        set_accent_scheme(scheme);
        set_workspace_background(background);
    }
    LookInUse(const LookInUse&) = delete;
    LookInUse& operator=(const LookInUse&) = delete;
    LookInUse(LookInUse&&) = delete;
    LookInUse& operator=(LookInUse&&) = delete;

    AccentScheme scheme;
    WorkspaceBackground background;
};

/// Chroma in CIELAB (D65) of an sRGB colour: 0 for a neutral grey.
double chroma(const QColor& colour) {
    const auto linear = [](int value) {
        const double c = value / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const double r = linear(colour.red());
    const double g = linear(colour.green());
    const double b = linear(colour.blue());
    const double x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047;
    const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const double z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
    const auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116.0; };
    const double a = 500.0 * (f(x) - f(y));
    const double bb = 200.0 * (f(y) - f(z));
    return std::hypot(a, bb);
}

/// What a picture of the background holds: the pixels of the line (text, with the soft edges of
/// its letters) and the others, those of the lock-up, with their extents.
struct Survey {
    int surface = 0;
    int quiet = 0;
    int text = 0;
    /// Pixels darker than the surface, which would make it uneven.
    int darker = 0;
    double most_contrast_quiet = 1.0;
    double most_chroma_quiet = 0.0;
    double most_chroma_text = 0.0;
    double most_contrast = 1.0;
    QRect quiet_box;
    QRect text_box;
    /// The most colourful pixel of the lock-up: its star.
    QColor star;
};

/// The promise of the design (style.h): the lock-up at most 1.45:1 against the surface and below
/// 8 in chroma; anything brighter is the line, a neutral grey no brighter than the muted text.
constexpr double quiet_contrast = 1.45;
constexpr double quiet_chroma = 8.0;

Survey survey(const QImage& image) {
    Survey s;
    const QColor surface = workspace_colour();
    // The line first: its pixels brighter than the lock-up may be, and around them the soft
    // edges of its letters, which belong to it.
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (contrast_ratio(image.pixelColor(x, y), surface) > quiet_contrast) {
                s.text_box |= QRect(x, y, 1, 1);
            }
        }
    }
    const int edge = static_cast<int>(std::ceil(3 * image.devicePixelRatio()));
    const QRect around_text = s.text_box.adjusted(-edge, -edge, edge, edge);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.rgb() == surface.rgb()) {
                ++s.surface;
                continue;
            }
            if (relative_luminance(pixel) < relative_luminance(surface)) {
                ++s.darker;
            }
            const double contrast = contrast_ratio(pixel, surface);
            const double c = chroma(pixel);
            s.most_contrast = std::max(s.most_contrast, contrast);
            if (around_text.contains(x, y)) {
                ++s.text;
                s.most_chroma_text = std::max(s.most_chroma_text, c);
                continue;
            }
            ++s.quiet;
            s.most_contrast_quiet = std::max(s.most_contrast_quiet, contrast);
            if (c > s.most_chroma_quiet) {
                s.most_chroma_quiet = c;
                s.star = pixel;
            }
            s.quiet_box |= QRect(x, y, 1, 1);
        }
    }
    return s;
}

QImage painted(QSize size, qreal ratio, bool images_open, WorkspaceBackground background) {
    QImage image(size * ratio, QImage::Format_RGB32);
    image.setDevicePixelRatio(ratio);
    image.fill(Qt::magenta);
    QPainter painter(&image);
    paint_workspace_background(painter, size, images_open, background);
    return image;
}

QImage grab_viewport(MainWindow& window) {
    QWidget* viewport = window.workspace().viewport();
    QApplication::processEvents();
    return viewport->grab().toImage().convertToFormat(QImage::Format_RGB32);
}

std::filesystem::path small_image_file(const std::filesystem::path& directory) {
    const std::filesystem::path file = directory / "small.fits";
    starbench::save_image(starbench::app::test::linear_image(64, 48, 3), file);
    return file;
}

} // namespace

TEST_CASE("workspace background: the lock-up and its line, quiet and neutral, at two sizes and "
          "two pixel ratios",
          "[app][workspace_background]") {
    LookInUse look;
    for (const AccentScheme scheme : {AccentScheme::teal, AccentScheme::violet}) {
        set_accent_scheme(scheme);
        for (const QSize size : {QSize(940, 560), QSize(1490, 820)}) {
            for (const qreal ratio : {1.0, 2.0}) {
                INFO("scheme " << accent_scheme_key(scheme).toStdString() << ", " << size.width()
                               << " x " << size.height() << " at " << ratio);
                const QImage image = painted(size, ratio, false, WorkspaceBackground::logo);
                const Survey s = survey(image);
                const double pixels = image.width() * image.height();
                // The lock-up is there: a little of the area, centred, about 30 % of the width.
                CHECK(s.quiet > pixels * 0.001);
                CHECK(s.quiet + s.text < pixels * 0.02);
                const double box_width = s.quiet_box.width() / (image.width() * 1.0);
                CHECK(box_width > 0.2);
                CHECK(box_width < 0.36);
                CHECK(std::abs(s.quiet_box.center().x() - image.width() / 2.0) <
                      image.width() * 0.01);
                CHECK(s.quiet_box.center().y() < image.height() / 2.0);
                // The line lies below it, centred too.
                REQUIRE(s.text > 0);
                CHECK(s.text_box.top() > s.quiet_box.bottom());
                CHECK(std::abs(s.text_box.center().x() - image.width() / 2.0) <
                      image.width() * 0.02);
                // The promise over the whole workspace: nothing darker than the surface; the
                // lock-up at most 1.45:1 and below 8 in chroma; the line neutral and no brighter
                // than the muted text.
                CHECK(s.darker == 0);
                CHECK(s.most_contrast_quiet <= quiet_contrast);
                CHECK(s.most_chroma_quiet < quiet_chroma);
                CHECK(s.most_chroma_text < 1.0);
                CHECK(s.most_contrast <= contrast_ratio(muted_text_colour(), workspace_colour()));
                // The corners, where windows and icons lie most, are the surface.
                const QRgb surface = workspace_colour().rgb();
                CHECK(image.pixel(0, 0) == surface);
                CHECK(image.pixel(image.width() - 1, image.height() - 1) == surface);
                CHECK(image.pixel(0, image.height() - 1) == surface);
                // The star carries the scheme's trace: teal is greener than red, violet bluer
                // than green.
                if (scheme == AccentScheme::teal) {
                    CHECK(s.star.green() > s.star.red());
                } else {
                    CHECK(s.star.blue() > s.star.green());
                }
                CHECK(chroma(s.star) > 2.0);
            }
        }
    }
}

TEST_CASE("workspace background: the plain choice is plain, an open image takes the line away",
          "[app][workspace_background]") {
    for (const qreal ratio : {1.0, 2.0}) {
        for (const bool images : {false, true}) {
            const QImage image =
                painted(QSize(940, 560), ratio, images, WorkspaceBackground::plain);
            CHECK(survey(image).surface == image.width() * image.height());
        }
        // With an image open the lock-up stays where it was, and its line is gone.
        const Survey empty =
            survey(painted(QSize(940, 560), ratio, false, WorkspaceBackground::logo));
        const Survey open =
            survey(painted(QSize(940, 560), ratio, true, WorkspaceBackground::logo));
        CHECK(empty.text > 0);
        CHECK(open.text == 0);
        CHECK(open.quiet == empty.quiet);
        CHECK(open.quiet_box == empty.quiet_box);
        CHECK(open.darker == 0);
    }
    CHECK(workspace_background_key(WorkspaceBackground::logo) == QStringLiteral("logo"));
    CHECK(workspace_background_key(WorkspaceBackground::plain) == QStringLiteral("plain"));
    CHECK(workspace_background_of_key(QStringLiteral("stars")) == WorkspaceBackground::logo);
}

TEST_CASE("workspace background: the line about opening shows until an image opens, "
          "and again once the last one closes",
          "[app][workspace_background]") {
    LookInUse look;
    TestSettings settings(QStringLiteral("workspace_background_images"));
    MainWindow window(*QThreadPool::globalInstance(), settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    auto* painter = window.findChild<WorkspaceBackgroundPainter*>();
    REQUIRE(painter != nullptr);
    CHECK(painter->shows_logo());
    const QImage empty = grab_viewport(window);
    CHECK(survey(empty).quiet > 0);

    window.open_files(
        {QString::fromStdString(small_image_file(settings.directory).generic_string())});
    REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.image_windows().size() == 1);
    REQUIRE(wait_until([&] { return !painter->shows_hint(); }));
    QMdiSubWindow* sub = window.sub_window_of(window.image_windows().front());
    REQUIRE(sub != nullptr);
    // The lock-up stays, its line is gone: with the image window out of the way, nothing on
    // the workspace is brighter than the lock-up may be.
    CHECK(painter->shows_logo());
    sub->hide();
    const Survey with_image = survey(grab_viewport(window));
    CHECK(with_image.text == 0);
    CHECK(with_image.quiet > 0);
    sub->show();

    window.close_image_window(window.image_windows().front());
    REQUIRE(wait_until([&] { return painter->shows_hint(); }));
    CHECK(survey(grab_viewport(window)).text > 0);
}

TEST_CASE("workspace background: drawn once per size and scheme, not once per paint",
          "[app][workspace_background]") {
    LookInUse look;
    set_accent_scheme(AccentScheme::teal);
    TestSettings settings(QStringLiteral("workspace_background_cache"));
    MainWindow window(*QThreadPool::globalInstance(), settings.settings);
    window.resize(1366, 768);
    window.show();
    auto* painter = window.findChild<WorkspaceBackgroundPainter*>();
    REQUIRE(painter != nullptr);
    const QImage teal = grab_viewport(window);
    const int drawn = painter->renderings();
    CHECK(drawn >= 1);
    for (int i = 0; i < 5; ++i) {
        window.workspace().viewport()->repaint();
    }
    (void)grab_viewport(window);
    CHECK(painter->renderings() == drawn);

    // A new scheme shows at once in the star, and nowhere else.
    set_accent_scheme(AccentScheme::violet);
    const QImage violet = grab_viewport(window);
    CHECK(painter->renderings() == drawn + 1);
    const Survey t = survey(teal);
    const Survey v = survey(violet);
    CHECK(t.star != v.star);
    CHECK(v.star.blue() > v.star.green());
    CHECK(t.quiet_box == v.quiet_box);

    // Another size draws it again.
    window.resize(1000, 700);
    (void)grab_viewport(window);
    CHECK(painter->renderings() == drawn + 2);
}

TEST_CASE("workspace background: the choice applies at once, from Edit › Settings, and after a "
          "restart",
          "[app][workspace_background]") {
    LookInUse look;
    TestSettings settings(QStringLiteral("workspace_background_choice"));
    CHECK(settings.settings.workspace_background() == WorkspaceBackground::logo);
    {
        MainWindow window(*QThreadPool::globalInstance(), settings.settings);
        window.resize(1366, 768);
        window.show();
        auto* painter = window.findChild<WorkspaceBackgroundPainter*>();
        REQUIRE(painter != nullptr);
        REQUIRE(painter->shows_logo());

        // The panel of Edit › Settings: a choice shows at once; Cancel puts the stored one back.
        AppearancePanel panel(settings.settings);
        auto* combo = panel.findChild<QComboBox*>(QStringLiteral("workspace_background"));
        REQUIRE(combo != nullptr);
        combo->setCurrentIndex(combo->findText(QStringLiteral("Plain")));
        CHECK(workspace_background() == WorkspaceBackground::plain);
        CHECK(!painter->shows_logo());
        CHECK(survey(grab_viewport(window)).quiet == 0);
        panel.restore();
        CHECK(workspace_background() == WorkspaceBackground::logo);
        CHECK(painter->shows_logo());
        CHECK(survey(grab_viewport(window)).quiet > 0);

        // OK stores it.
        combo->setCurrentIndex(combo->findText(QStringLiteral("Plain")));
        panel.store();
        CHECK(settings.store.value(QStringLiteral("appearance/workspace_background")).toString() ==
              QStringLiteral("plain"));
    }
    // A restart: settings read from the same file, and a new main window.
    set_workspace_background(WorkspaceBackground::logo);
    QSettings store(settings.store.fileName(), QSettings::IniFormat);
    Settings again(store, settings.history_folder);
    CHECK(again.workspace_background() == WorkspaceBackground::plain);
    CHECK(workspace_background() == WorkspaceBackground::plain);
    MainWindow window(*QThreadPool::globalInstance(), again);
    window.resize(1366, 768);
    window.show();
    CHECK(survey(grab_viewport(window)).quiet == 0);
    auto* painter = window.findChild<WorkspaceBackgroundPainter*>();
    REQUIRE(painter != nullptr);
    CHECK(!painter->shows_logo());
}

TEST_CASE("workspace background: the tokens keep their promise in both schemes",
          "[app][workspace_background][style]") {
    LookInUse look;
    CHECK(contrast_ratio(workspace_logo_colour(), workspace_colour()) < 1.2);
    CHECK(chroma(workspace_logo_colour()) < 0.5);
    for (const AccentScheme scheme : {AccentScheme::teal, AccentScheme::violet}) {
        set_accent_scheme(scheme);
        CHECK(contrast_ratio(workspace_logo_star_colour(), workspace_colour()) <= quiet_contrast);
        CHECK(chroma(workspace_logo_star_colour()) < quiet_chroma);
    }
}
