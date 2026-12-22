// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination: opened from its entry among the processes, it follows the active image and
// a pinned one, reads the situation from the header or takes it as chosen, finds the flat the
// calibration HISTORY names next to the image file, shows the engine's figures, map and verdict,
// and opens the background and the flattened image as new images. It changes nothing in the
// image. A result of a request that a newer one replaced is never shown: there the test decides
// when each measurement ends instead of relying on timing.

#include "app_test_support.h"
#include "field_contours.h"
#include "field_illumination_window.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "numbers.h"
#include "process_catalogue.h"
#include "source_texts.h"
#include "test_support.h"
#include <QTranslator>

#include <starbench/illumination.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QComboBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTest>
#include <QThreadPool>

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using starbench::Image;
using starbench::app::FieldIlluminationWindow;
using starbench::app::IlluminationChoice;
using starbench::app::IlluminationFigure;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 360;
constexpr std::size_t height = 240;

double falloff(double x, double y) {
    const double r = std::hypot(x - 170.0, y - 125.0) /
                     (0.5 * std::hypot(static_cast<double>(width), static_cast<double>(height)));
    return std::pow(std::cos(std::atan(0.3 * r)), 4.0);
}

/// An image of level times the falloff (divided by it when divided), with a little noise.
Image make(double level, bool divided, unsigned seed) {
    Image image(width, height, 1);
    auto samples = image.plane(0);
    unsigned state = seed;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            state = state * 1664525U + 1013904223U;
            const double noise = (static_cast<double>(state >> 8) / 16777216.0 - 0.5) * 0.001;
            const double shape =
                falloff(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            samples[y * width + x] = static_cast<float>(divided ? (level * shape + noise) / shape
                                                                : level * shape + noise);
        }
    }
    return image;
}

void history(Image& image, const std::string& text) {
    image.metadata().keywords.push_back({"HISTORY", std::monostate{}, text});
}

/// A master flat and a light divided by it whose HISTORY names it, in a fresh folder.
struct Files {
    explicit Files(const char* folder)
        : directory(starbench::test::fresh_directory(folder)), flat(directory / "flat.fits"),
          corrected(directory / "corrected.fits") {
        Image master = make(0.5, false, 1);
        master.metadata().keywords.push_back({"IMAGETYP", std::string("Master Flat"), ""});
        history(master, "subtracted from every frame: dark.fits");
        starbench::save_image(master, flat);
        Image light = make(0.05, true, 2);
        light.metadata().keywords.push_back({"IMAGETYP", std::string("Light Frame"), ""});
        history(light, "Starbench calibrate:");
        history(light, "subtracted master bias bias.fits");
        history(light, "divided by master flat flat.fits normalised by the mean");
        starbench::save_image(light, corrected);
    }

    std::filesystem::path directory;
    std::filesystem::path flat;
    std::filesystem::path corrected;
};

struct Shown {
    explicit Shown(const char* name)
        : settings(QStringLiteral("field-illumination-") + QString::fromLatin1(name)) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));
    }

    ImageWindow* open(const std::filesystem::path& file) {
        window.open_files({QString::fromStdString(file.string())});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        ImageWindow* opened = window.active_image_window();
        REQUIRE(opened != nullptr);
        return opened;
    }

    FieldIlluminationWindow& illumination() {
        window.open_entry(starbench::app::find_entry("field_illumination"));
        FieldIlluminationWindow* opened = window.field_illumination_window();
        REQUIRE(opened != nullptr);
        REQUIRE(wait_until([&] { return opened->isVisible(); }));
        return *opened;
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// Waits until the window shows the result of what it measures now.
void settle(FieldIlluminationWindow& window) {
    window.update_now();
    REQUIRE(wait_until([&] { return !window.computing() && window.result() != nullptr; }));
    window.update_now();
    REQUIRE(wait_until([&] { return !window.computing(); }));
}

} // namespace

TEST_CASE("field illumination: a flat, its figures, map and new images",
          "[app][field_illumination]") {
    const Files files("app_field_illumination_flat");
    Shown shown("flat");
    ImageWindow* flat = shown.open(files.flat);
    const Image before = *flat->session().image();
    FieldIlluminationWindow& window = shown.illumination();
    settle(window);
    const FieldIlluminationWindow::Result* result = window.result();
    REQUIRE(result != nullptr);
    const starbench::IlluminationReport expected =
        starbench::inspect_illumination(before, flat->session().document().metadata());
    CHECK(result->report.situation == starbench::IlluminationSituation::flat);
    const auto& map = result->report.map;
    const auto levels = starbench::app::contour_levels(map.minimum, map.maximum, map.scatter);
    CHECK(map.scatter > 0.0);
    CHECK_FALSE(levels.flat);
    CHECK(levels.step >= map.scatter);
    CHECK(levels.levels.size() <= starbench::app::most_contour_lines);
    CHECK(result->report.overall.fit.falloff == expected.overall.fit.falloff);
    CHECK(window.figure_text(IlluminationFigure::falloff)
              .startsWith(starbench::app::number_locale().toString(
                  100.0 * expected.overall.fit.falloff, 'f', 2)));
    CHECK(window.figure_text(IlluminationFigure::centre) != QStringLiteral("–"));
    CHECK(window.tile_text(4) == starbench::app::number_locale().toString(100.0, 'f', 2));
    CHECK(window.verdict_text().contains(QStringLiteral("falloff in the flat")));
    CHECK(window.status_text().contains(QStringLiteral("flat (from the header)")));
    CHECK(window.pages()->count() == 2);

    // New Background and New Flattened open images; the image itself is unchanged.
    const std::size_t images = shown.window.image_windows().size();
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    window.background_button()->click();
    REQUIRE(shown.window.image_windows().size() == images + 1);
    {
        const starbench::app::SourceTexts english;
        CHECK(shown.window.active_image_window()->session().copied_from() ==
              flat->session().name() + QStringLiteral(" background"));
    }
    CHECK(shown.window.active_image_window()->session().name().endsWith(
        QStringLiteral("Hintergrund")));
    window.pin(&flat->session());
    settle(window);
    window.flattened_button()->click();
    REQUIRE(shown.window.image_windows().size() == images + 2);
    {
        const starbench::app::SourceTexts english;
        CHECK(shown.window.active_image_window()->session().copied_from() ==
              flat->session().name() + QStringLiteral(" flattened"));
    }
    QCoreApplication::removeTranslator(&german);
    CHECK(starbench::test::identical(*flat->session().image(), before));

    // As a light frame, by choice: the verdict says so.
    window.set_situation(IlluminationChoice::light);
    settle(window);
    CHECK(window.result()->report.situation == starbench::IlluminationSituation::light);
    CHECK(window.verdict_text().startsWith(QStringLiteral("Measured as a light frame")));
}

TEST_CASE("field illumination: a corner without a divisor leaves a caution",
          "[app][field_illumination]") {
    Shown shown("corner");
    Image ramp(256, 256, 1);
    for (std::size_t y = 0; y < 256; ++y) {
        for (std::size_t x = 0; x < 256; ++x) {
            ramp.at(x, y) = (static_cast<float>(x + y) - 2.5F) / 512.0F;
        }
    }
    const auto path = shown.settings.directory / "corner.fits";
    starbench::save_image(ramp, path);
    shown.open(path);
    auto& window = shown.illumination();
    settle(window);
    window.flattened_button()->click();
    REQUIRE(shown.window.image_windows().size() == 2);
    CHECK(std::isnan(shown.window.active_image_window()->session().image()->at(0, 0)));
    bool warned = false;
    for (const auto& entry : shown.window.log().entries()) {
        if (entry.level == starbench::app::LogLevel::warning &&
            entry.text.contains(QStringLiteral("6 pixels"))) {
            warned = true;
        }
    }
    CHECK(warned);
}

TEST_CASE("field illumination: corners brighter than the centre are not called darker",
          "[app][field_illumination]") {
    Shown shown("brighter");
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double r = std::hypot(static_cast<double>(x) - 0.5 * width,
                                        static_cast<double>(y) - 0.5 * height) /
                             (0.5 * std::hypot(1.0 * width, 1.0 * height));
            image.at(x, y) = static_cast<float>(0.05 * (1.0 + 0.06 * r * r));
        }
    }
    const auto path = shown.settings.directory / "brighter.fits";
    starbench::save_image(image, path);
    shown.open(path);
    FieldIlluminationWindow& window = shown.illumination();
    for (const auto situation : {IlluminationChoice::light, IlluminationChoice::flat}) {
        window.set_situation(situation);
        settle(window);
        REQUIRE(window.result()->report.judged);
        INFO(window.verdict_text().toStdString());
        CHECK(window.verdict_text().contains(QStringLiteral("% brighter than the centre")));
        CHECK_FALSE(window.verdict_text().contains(QStringLiteral("darker than the centre")));
        CHECK_FALSE(window.verdict_text().contains(QStringLiteral("average -")));
    }
}

TEST_CASE("field illumination: a mosaic shows its tiles, not the figures of one falloff",
          "[app][field_illumination]") {
    Shown shown("mosaic");
    Image mosaic = make(0.05, false, 3);
    mosaic.metadata().keywords.push_back({"STACKCNT", std::int64_t{40}, ""});
    history(mosaic, "Join Fields: 2 fields, feather 20 px");
    const auto path = shown.settings.directory / "mosaic.fits";
    starbench::save_image(mosaic, path);
    shown.open(path);
    FieldIlluminationWindow& window = shown.illumination();
    settle(window);
    REQUIRE(window.result() != nullptr);
    const starbench::IlluminationReport& report = window.result()->report;
    REQUIRE(report.reason == starbench::IlluminationProblem::mosaic);
    REQUIRE(report.overall.fit.fitted);
    for (const auto figure : {IlluminationFigure::falloff, IlluminationFigure::corners,
                              IlluminationFigure::centre, IlluminationFigure::slope}) {
        CHECK(window.figure_text(figure) == QStringLiteral("–"));
    }
    CHECK(window.tile_text(0) != QStringLiteral("–"));
    CHECK(window.verdict_text().contains(QStringLiteral("cannot be judged")));
}

TEST_CASE("field illumination: the flat the header names tests the correction",
          "[app][field_illumination]") {
    const Files files("app_field_illumination_corrected");
    Shown shown("corrected");
    shown.open(files.corrected);
    FieldIlluminationWindow& window = shown.illumination();
    settle(window);
    const FieldIlluminationWindow::Result* result = window.result();
    REQUIRE(result != nullptr);
    CHECK(result->report.situation == starbench::IlluminationSituation::corrected);
    CHECK(result->flat_file == QStringLiteral("flat.fits"));
    REQUIRE(result->report.correction);
    CHECK(result->report.correction->judged);
    CHECK(window.verdict_text().contains(QStringLiteral("The flat corrects right")));
    CHECK(window.figure_text(IlluminationFigure::correction) != QStringLiteral("–"));

    // Without a flat the verdict asks for the one the header names.
    window.flat_box()->setCurrentIndex(1);
    emit window.flat_box()->activated(1);
    settle(window);
    CHECK_FALSE(window.result()->report.correction);
    CHECK(window.verdict_text().contains(QStringLiteral("the header names flat.fits")));
}

TEST_CASE("field illumination: only the newest request is shown", "[app][field_illumination]") {
    const Files files("app_field_illumination_newest");
    Shown shown("newest");
    ImageWindow* flat = shown.open(files.flat);
    FieldIlluminationWindow& window = shown.illumination();
    struct Pending {
        FieldIlluminationWindow::Request request;
        std::function<void(std::optional<FieldIlluminationWindow::Result>, QString)> done;
    };
    std::vector<Pending> pending;
    window.set_computation([&pending](FieldIlluminationWindow::Request request,
                                      std::shared_ptr<std::atomic<bool>> /*cancel*/, auto done) {
        pending.push_back({std::move(request), std::move(done)});
    });
    window.pin(&flat->session());
    window.update_now();
    window.set_situation(IlluminationChoice::corrected);
    window.update_now();
    REQUIRE(pending.size() >= 2);
    const auto finish = [](Pending& one) {
        FieldIlluminationWindow::Result result;
        result.report = starbench::inspect_illumination(*one.request.image, one.request.header,
                                                        one.request.options);
        one.done(std::move(result), QString());
    };
    // The newest first, then the older one, which must not replace it.
    finish(pending.back());
    REQUIRE(window.result() != nullptr);
    CHECK(window.result()->report.situation == starbench::IlluminationSituation::corrected);
    finish(pending.front());
    CHECK(window.result()->report.situation == starbench::IlluminationSituation::corrected);
    CHECK_FALSE(window.computing());
}

TEST_CASE("field illumination: a stack, and a flat chosen among those found",
          "[app][field_illumination]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("app_field_illumination_stack");
    std::filesystem::create_directories(directory / "stack");
    std::filesystem::create_directories(directory / "masters");
    Image master = make(0.5, false, 1);
    master.metadata().keywords.push_back({"IMAGETYP", std::string("Master Flat"), ""});
    starbench::save_image(master, directory / "stack" / "master_flat_b.fits");
    starbench::save_image(master, directory / "masters" / "master_flat_a.fits");
    Image stack = make(0.05, true, 2);
    stack.metadata().keywords.push_back({"STACKCNT", std::int64_t{40}, ""});
    history(stack, "Calibrated with a master flat, normalization of 0.500");
    starbench::save_image(stack, directory / "stack" / "stack.fits");

    Shown shown("stack");
    shown.open(directory / "stack" / "stack.fits");
    FieldIlluminationWindow& window = shown.illumination();
    settle(window);
    REQUIRE(window.result() != nullptr);
    CHECK(window.result()->report.situation == starbench::IlluminationSituation::stack);
    INFO(window.verdict_text().toStdString());
    INFO(window.status_text().toStdString());
    CHECK(window.verdict_text().startsWith(
        QStringLiteral("This is a stack of 40 frame(s); its header says they were divided by a "
                       "flat")));
    CHECK(window.verdict_text().contains(QStringLiteral("zero point is not known")));
    CHECK(window.status_text().contains(QStringLiteral("stack (from the header)")));
    // A stack takes no bias or dark.
    CHECK_FALSE(window.offset_box()->isEnabled());

    // Two master flats fit: none is taken, both are offered.
    CHECK_FALSE(window.result()->report.correction);
    REQUIRE(window.flat_files().size() == 2);
    CHECK(window.flat_box()->findText(QStringLiteral("File: master_flat_b.fits")) >= 0);
    CHECK(window.flat_box()->findText(QStringLiteral("File: master_flat_a.fits")) >= 0);
    CHECK(window.verdict_text().contains(QStringLiteral("2 master flats there fit the image")));
    CHECK(window.status_text().contains(QStringLiteral("2 master flat(s) fit")));

    // Chosen: the test is made, and the status line says where the flat came from.
    window.set_flat_file(1);
    settle(window);
    REQUIRE(window.result()->report.correction);
    CHECK(window.result()->report.correction->tested);
    CHECK(window.status_text().contains(
        QStringLiteral("Flat: master_flat_a.fits, chosen among those found, in the subfolder "
                       "masters of the folder above the image's.")));
    CHECK(window.verdict_text().contains(QStringLiteral("not turned against each other")));
    CHECK(window.flat_files().size() == 2);

    // The choice of the situation.
    window.set_situation(IlluminationChoice::light);
    settle(window);
    CHECK(window.offset_box()->isEnabled());
    window.set_situation(IlluminationChoice::stack);
    settle(window);
    CHECK(window.result()->report.situation == starbench::IlluminationSituation::stack);
    CHECK(window.verdict_text().startsWith(QStringLiteral("Measured as a stack, as chosen.")));
    CHECK_FALSE(window.offset_box()->isEnabled());
}
