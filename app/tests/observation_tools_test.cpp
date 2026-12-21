// SPDX-License-Identifier: GPL-3.0-or-later

#include "app_test_support.h"
#include "image_window.h"
#include "main_window.h"
#include "numbers.h"
#include "observation_tools.h"
#include "sky_simulator.h"
#include "small_widgets.h"
#include "star_image_support.h"
#include "steady_text.h"
#include "style.h"
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QCheckBox>
#include <QPushButton>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace starbench;
using namespace starbench::app;

TEST_CASE("exposure analysis uses totals and requires a manual ambiguous stack time",
          "[app][observation_tools]") {
    const auto plan = plan_exposure(300, 900, 2);
    CHECK(plan.snr_factor == 2);
    CHECK(plan.extra_seconds == 900);
    CHECK(plan_exposure(120, 0, 1).extra_seconds == 0);
    CHECK_THROWS(plan_exposure(0, 10, 2));
    ImageMetadata metadata;
    CHECK_FALSE(exposure_seconds(metadata));
    metadata.keywords.push_back({"EXPTIME", 60.0, {}});
    CHECK(exposure_seconds(metadata) == 60);
    metadata.keywords.push_back({"NCOMBINE", std::string("12"), {}});
    CHECK_FALSE(exposure_seconds(metadata));
    metadata.keywords.push_back({"TEXPTIME", std::int64_t{720}, {}});
    CHECK(exposure_seconds(metadata) == 720);
    metadata.keywords.push_back({"TEXPTIME", std::string("720.0"), {}});
    CHECK(exposure_seconds(metadata) == 720);
    metadata.keywords.push_back({"TEXPTIME", 1440.0, {}});
    CHECK_FALSE(exposure_seconds(metadata));
    metadata.keywords = {{"EXPTIME", 60.0, {}}, {"EXPOSURE", 30.0, {}}};
    CHECK_FALSE(exposure_seconds(metadata));
    for (const auto* key : {"NCOMBINE", "STACKCNT", "NSTACK", "SNAPSHOT"}) {
        metadata.keywords.back() = {key, std::string("60"), {}};
        CHECK_FALSE(exposure_seconds(metadata));
    }
    metadata.keywords.back() = {"STACKED", true, {}};
    CHECK_FALSE(exposure_seconds(metadata));
    metadata.keywords.back() = {"NCOMBINE", std::string("unknown"), {}};
    CHECK_FALSE(exposure_seconds(metadata));
}

TEST_CASE("exposure analysis highlights missing time until a valid total is supplied",
          "[app][observation_tools]") {
    QThreadPool pool;
    starbench::app::test::TestSettings settings(QStringLiteral("exposure_warning"));
    MainWindow window(pool, settings.settings);
    ExposureAnalysis analysis(window);
    auto* source = analysis.findChild<SteadyText*>(QStringLiteral("exposure_source"));
    auto* current = analysis.findChild<QDoubleSpinBox*>(QStringLiteral("current_seconds"));
    auto* read = analysis.findChild<QPushButton*>();
    REQUIRE(source);
    REQUIRE(current);
    REQUIRE(read);
    const auto ink = [source] { return source->palette().color(QPalette::WindowText); };
    const auto warning = source->text();
    CHECK_FALSE(warning.isEmpty());
    CHECK(ink() == problem_colour());
    current->setValue(600);
    CHECK(ink() == text_colour());
    CHECK(source->text() != warning);
    read->click();
    CHECK(ink() == problem_colour());
    CHECK(source->text() == warning);

    auto image = starbench::app::test::linear_image(100, 100, 1);
    image.metadata().keywords.push_back({"TEXPTIME", 900.0, {}});
    const auto path = settings.directory / "exposure.xisf";
    save_image(image, path);
    window.open_files({QString::fromStdString(path.generic_string())});
    REQUIRE(starbench::app::test::wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.active_image_window());
    read->click();
    CHECK(current->value() == 900);
    CHECK(source->text().contains(window.active_image_window()->session().name()));
    CHECK(ink() == text_colour());
    current->setValue(0);
    CHECK(ink() == problem_colour());
}

TEST_CASE("image quality counts clipping once per pixel and ignores absent samples",
          "[app][observation_tools]") {
    Image image(64, 64, 3);
    std::ranges::fill(image.samples(), 0.25F);
    for (std::size_t c = 0; c < 3; ++c) {
        image.at(3, 5, c) = 1;
        image.at(0, 0, c) = std::numeric_limits<float>::quiet_NaN();
    }
    image.at(4, 5, 1) = -0.02F;
    image.at(3, 5, 2) = 0;
    const auto result = measure_quality(image, std::atomic<bool>{false});
    CHECK(result.valid == 4095);
    CHECK(result.low == 2);
    CHECK(result.high == 1);
}

TEST_CASE("astronomy menu opens tools without an image and reuses their windows",
          "[app][observation_tools]") {
    QThreadPool pool;
    starbench::app::test::TestSettings settings(QStringLiteral("astronomy_menu"));
    MainWindow window(pool, settings.settings);
    for (const auto& key : {QStringLiteral("exposure_analysis"), QStringLiteral("quality_monitor"),
                            QStringLiteral("live_comparison"), QStringLiteral("sky_simulator"),
                            QStringLiteral("narrowband_studio"), QStringLiteral("hdr_composition"),
                            QStringLiteral("psf_matching"), QStringLiteral("split_stack"),
                            QStringLiteral("comet_stacking"), QStringLiteral("astro_detective")}) {
        auto* action = window.findChild<QAction*>(key);
        REQUIRE(action);
        action->trigger();
        action->trigger();
    }
    const auto tools = window.findChildren<ExposureAnalysis*>();
    REQUIRE(tools.size() == 1);
    auto* current = tools.first()->findChild<QDoubleSpinBox*>(QStringLiteral("current_seconds"));
    REQUIRE(current);
    current->setValue(1200);
    bool found = false;
    for (auto* label : tools.first()->findChildren<SteadyText*>()) {
        found |= label->text().contains(QStringLiteral("100.00 %"));
    }
    CHECK(found);
}

TEST_CASE("sky simulator separates the slopes and preserves a real feature",
          "[app][observation_tools]") {
    SkySimulation fit{Image(5, 5, 1), Image(5, 5, 1)};
    for (std::size_t y = 0; y < 5; ++y) {
        for (std::size_t x = 0; x < 5; ++x) {
            fit.sky.at(x, y) = static_cast<float>(2 * x + y) / 32;
        }
    }
    fit.original = fit.sky;
    fit.original.at(1, 1) += 0.5F;
    CHECK(fit.simulate({1, 1, 1, 1}, false).at(1, 1) == fit.original.at(1, 1));
    CHECK(fit.simulate({1, 1, 1, 1}, true).at(1, 1) == fit.sky.at(1, 1));
    CHECK(fit.simulate({0, 1, 1, 1}, true).at(4, 3) == fit.sky.at(2, 3));
    CHECK(fit.simulate({1, 0, 1, 1}, true).at(3, 4) == fit.sky.at(3, 2));
    CHECK(fit.simulate({0, 0, 0, 0}, false).at(1, 1) == 0.5F);
    std::ranges::fill(fit.sky.plane(0), std::numeric_limits<float>::max());
    CHECK(std::isinf(fit.simulate({1, 1, 1, 2}, true).at(0, 0)));
    Image ramp(320, 256, 1);
    for (std::size_t i = 0; i < ramp.sample_count(); ++i) {
        ramp.samples()[i] = 0.1F + static_cast<float>(i % 320) * 0.0001F;
    }
    const auto measured = fit_sky_preview(ramp, std::atomic<bool>{false});
    CHECK(measured.sky.at(300, 128) > measured.sky.at(20, 128));
}

TEST_CASE("observation tools measure the active document before display stretch",
          "[app][observation_tools]") {
    QThreadPool pool;
    starbench::app::test::TestSettings settings(QStringLiteral("measure_active"));
    MainWindow window(pool, settings.settings);
    auto pixels = starbench::app::test::linear_image(160, 160, 1);
    pixels.metadata().keywords.push_back({"TEXPTIME", 1500.0, {}});
    pixels.at(5, 5) = 1.1F;
    const auto path = settings.directory / "input.xisf";
    save_image(pixels, path);
    window.open_files({QString::fromStdString(path.generic_string())});
    REQUIRE(starbench::app::test::wait_until([&] { return window.files_opening() == 0; }));
    REQUIRE(window.active_image_window());
    ExposureAnalysis analysis(window);
    auto* time = analysis.findChild<QDoubleSpinBox*>(QStringLiteral("current_seconds"));
    REQUIRE(time);
    CHECK(time->value() == 1500);
    auto& session = window.active_image_window()->session();
    QObject owner;
    const auto& process = starbench::app::test::process("invert");
    session.show_preview(&owner, process, process.default_parameters(), ComputeDevices::cpu());
    REQUIRE(starbench::app::test::wait_until([&] { return session.shown().preview_result; }));
    QualityMonitor monitor(window, pool);
    auto* busy = monitor.findChild<BusyIndicator*>();
    REQUIRE(busy);
    CHECK_FALSE(busy->busy());
    monitor.show();
    CHECK(busy->busy());
    REQUIRE(starbench::app::test::wait_until([&] {
        int measured = 0;
        for (auto* cell : monitor.findChildren<SteadyText*>()) {
            measured += cell->text().startsWith(QStringLiteral("1 ("));
        }
        return measured == 2;
    }));
    auto* keep = monitor.findChild<QPushButton*>();
    REQUIRE(keep);
    CHECK(keep->isEnabled());
    CHECK_FALSE(busy->busy());
    session.set_full_preview_budget(std::chrono::milliseconds(0));
    session.show_view_area({0.0, 0.0, 0.3, 60, 45});
    const auto& curves = starbench::app::test::process("curves");
    session.show_preview(&owner, curves, curves.default_parameters(), ComputeDevices::cpu());
    REQUIRE(starbench::app::test::wait_until([&] { return session.full_preview_on_request(); }));
    REQUIRE(session.shown().quick);
    CHECK_FALSE(keep->isEnabled());
    CHECK_FALSE(busy->busy());
    session.compute_full_preview(&owner);
    REQUIRE(starbench::app::test::wait_until([&] { return keep->isEnabled(); }));
    CHECK_FALSE(session.shown().quick);
    CHECK_FALSE(busy->busy());
    session.end_preview(&owner);
    CHECK(busy->busy());
    monitor.hide();
    CHECK_FALSE(busy->busy());
    CHECK(session.document().history_position() == 0);
}

TEST_CASE("image quality monitor locks measurements across images and source closure",
          "[app][observation_tools]") {
    QThreadPool pool;
    starbench::app::test::TestSettings settings(QStringLiteral("lock_quality"));
    MainWindow window(pool, settings.settings);
    QualityMonitor monitor(window, pool);
    monitor.show();
    auto* lock = monitor.findChild<QCheckBox*>();
    auto* keep = monitor.findChild<QPushButton*>();
    auto* reference = monitor.findChild<SteadyText*>(QStringLiteral("reference_image"));
    auto* current = monitor.findChild<SteadyText*>(QStringLiteral("current_image"));
    auto* reference_high = monitor.findChild<SteadyText*>(QStringLiteral("reference_high"));
    auto* current_high = monitor.findChild<SteadyText*>(QStringLiteral("current_high"));
    REQUIRE(lock);
    REQUIRE(keep);
    REQUIRE(reference);
    REQUIRE(current);
    REQUIRE(reference_high);
    REQUIRE(current_high);
    CHECK_FALSE(lock->isEnabled());
    CHECK_FALSE(lock->isChecked());

    const auto open = [&](const char* file, int clipped) {
        auto image = starbench::app::test::linear_image(100, 100, 1);
        std::fill_n(image.samples().begin(), clipped, 1.0F);
        const auto path = settings.directory / file;
        save_image(image, path);
        window.open_files({QString::fromStdString(path.generic_string())});
        REQUIRE(starbench::app::test::wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window());
        REQUIRE(starbench::app::test::wait_until(
            [&] { return current_high->text().contains(QStringLiteral(" (")); }));
        CHECK(current_high->text().startsWith(QString::number(clipped) + QStringLiteral(" (")));
        CHECK(current->text() == window.active_image_window()->session().name());
    };
    open("first.xisf", 1);
    QPointer<ImageWindow> first = window.active_image_window();
    const auto first_name = current->text();
    const auto first_high = current_high->text();
    CHECK(reference_high->text() == first_high);
    lock->click();
    REQUIRE(lock->isChecked());
    CHECK_FALSE(keep->isEnabled());

    open("second.xisf", 2);
    CHECK(current->text() != first_name);
    CHECK(reference->text() == first_name);
    CHECK(reference_high->text() == first_high);
    CHECK_FALSE(keep->isEnabled());
    window.close_image_window(first);
    REQUIRE(starbench::app::test::wait_until([&] { return first.isNull(); }));
    CHECK(reference->text() == first_name);
    CHECK(reference_high->text() == first_high);

    lock->click();
    CHECK(keep->isEnabled());
    CHECK(reference->text() == current->text());
    CHECK(reference_high->text() == current_high->text());
    auto* second = window.active_image_window();
    const auto second_high = current_high->text();
    open("third.xisf", 3);
    CHECK(reference->text() == current->text());
    CHECK(reference_high->text() == current_high->text());

    // Unlocking during a preview restores the document as the reference.
    lock->click();
    window.activate(second);
    auto& session = second->session();
    QObject owner;
    const auto& invert = starbench::app::test::process("invert");
    session.show_preview(&owner, invert, invert.default_parameters(), ComputeDevices::cpu());
    REQUIRE(starbench::app::test::wait_until(
        [&] { return current_high->text().startsWith(QStringLiteral("0 (")); }));
    REQUIRE(session.shown().preview_result);
    CHECK(reference_high->text().startsWith(QStringLiteral("3 (")));
    lock->click();
    REQUIRE(starbench::app::test::wait_until([&] { return keep->isEnabled(); }));
    CHECK(reference_high->text() == second_high);
    CHECK(current_high->text().startsWith(QStringLiteral("0 (")));
    keep->click();
    CHECK(reference_high->text() == current_high->text());
    CHECK(reference->text().contains(current->text()));
    CHECK(reference->text() != current->text());
    lock->click();
    session.end_preview(&owner);
    window.close_all_images();
    REQUIRE(starbench::app::test::wait_until([&] { return !window.active_image_window(); }));
    CHECK(reference_high->text().startsWith(QStringLiteral("0 (")));
    lock->click();
    CHECK_FALSE(lock->isEnabled());
    CHECK(reference_high->text() == QStringLiteral("—"));
}

TEST_CASE("image quality differences show signed changes and compare clipping rates",
          "[app][observation_tools]") {
    QThreadPool pool;
    starbench::app::test::TestSettings settings(QStringLiteral("quality_difference"));
    MainWindow window(pool, settings.settings);
    QualityMonitor monitor(window, pool);
    monitor.show();
    auto* lock = monitor.findChild<QCheckBox*>();
    auto* noise = monitor.findChild<SteadyText*>(QStringLiteral("difference_noise"));
    auto* fwhm = monitor.findChild<SteadyText*>(QStringLiteral("difference_fwhm"));
    auto* high = monitor.findChild<SteadyText*>(QStringLiteral("difference_high"));
    auto* low = monitor.findChild<SteadyText*>(QStringLiteral("difference_low"));
    REQUIRE(lock);
    REQUIRE(noise);
    REQUIRE(fwhm);
    REQUIRE(high);
    REQUIRE(low);
    const auto ink = [](SteadyText* cell) { return cell->palette().color(QPalette::WindowText); };
    const auto open = [&](const char* file, const Image& image) {
        const auto path = settings.directory / file;
        save_image(image, path);
        window.open_files({QString::fromStdString(path.generic_string())});
        REQUIRE(starbench::app::test::wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window());
        REQUIRE(
            starbench::app::test::wait_until([&] { return high->text() != QStringLiteral("—"); }));
    };
    CHECK(high->text() == QStringLiteral("—"));
    auto reference = starbench::app::test::star_image(200, 200, 3.8);
    std::fill_n(reference.samples().begin(), 4, 1.0F);
    open("reference.xisf", reference);
    CHECK(fwhm->text() == QStringLiteral("0"));
    CHECK(ink(fwhm) == text_colour());
    lock->click();

    // More clipped highlights, but a smaller fraction of the larger field.
    auto current = starbench::app::test::star_image(400, 200, 2.8);
    for (auto& sample : current.samples()) {
        sample *= 0.5F;
    }
    std::fill_n(current.samples().begin(), 6, 1.0F);
    std::fill_n(current.samples().begin() + 6, 8, 0.0F);
    open("current.xisf", current);
    CHECK(noise->text().toDouble() < 0);
    CHECK(fwhm->text().toDouble() < -0.9);
    CHECK(high->text() == QStringLiteral("-0.0025 pp"));
    CHECK(low->text() == QStringLiteral("+0.01 pp"));
    const auto before = theme();
    for (auto chosen : {Theme::light, Theme::dark}) {
        set_theme(chosen);
        CHECK(ink(noise) == channel_colour(1));
        CHECK(ink(fwhm) == channel_colour(1));
        CHECK(ink(high) == channel_colour(1));
        CHECK(ink(low) == channel_colour(0));
    }
    set_theme(before);

    lock->click();
    CHECK(high->text() == QStringLiteral("0 pp"));
    CHECK(ink(high) == text_colour());
    lock->click();
    Image flat(100, 100, 1);
    std::ranges::fill(flat.samples(), 0.25F);
    open("flat.xisf", flat);
    CHECK(fwhm->text() == QStringLiteral("—"));
    CHECK(ink(fwhm) == text_colour());
    monitor.hide();
    CHECK(high->text() == QStringLiteral("—"));
    CHECK(ink(high) == text_colour());
}
