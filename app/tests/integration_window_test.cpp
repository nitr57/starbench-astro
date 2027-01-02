// SPDX-License-Identifier: GPL-3.0-or-later

// The Integration window with small synthetic frames in a folder of the test: the list of
// frames (adding files and folders, the reference, frames not used), the options that the
// choices enable and disable, what keeps a run from starting, the window opened from the
// Processes list and the Process menu (not the File menu) as a floating window that minimises, a
// run that opens the result and its rejection maps with the statistics in the list and the
// console, a run on the device of the Device menu, Cancel, and the options kept for the window
// opened again and the next start.

#include "app_test_support.h"
#include "compute_devices.h"
#include "drizzle_run.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "integration_window.h"
#include "log.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/image_io.h>
#include <starbench/integration.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QProgressBar>
#include <QPushButton>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

using starbench::Image;
using starbench::app::IntegrationWindow;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::ParameterForm;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 40;
constexpr std::size_t height = 30;
constexpr int frame_count = 8;

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// Frames of a gradient with offsets and noise in folder, with NOISE00 and EXPTIME; frame 2
/// has a hot sample at (10, 12) and frame 5 a satellite trail along row 20.
std::vector<std::filesystem::path> write_frames(const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder);
    std::mt19937 random(11);
    std::vector<std::filesystem::path> paths;
    for (int k = 0; k < frame_count; ++k) {
        const double sigma = k % 2 == 0 ? 0.01 : 0.02;
        std::normal_distribution<double> noise(0.0, sigma);
        Image image(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y) = static_cast<float>(0.2 + 0.002 * static_cast<double>(x) +
                                                    0.01 * k + noise(random));
            }
        }
        if (k == 2) {
            image.at(10, 12) += 0.6F;
        }
        if (k == 5) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, 20) += 0.4F;
            }
        }
        image.metadata().keywords.push_back({"NOISE00", sigma, ""});
        image.metadata().keywords.push_back({"EXPTIME", 60.0 * (k + 1), ""});
        paths.push_back(folder / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(image, paths.back());
    }
    return paths;
}

QWidget* control(const IntegrationWindow& window, const char* parameter) {
    auto* widget = window.form().findChild<QWidget*>(QString::fromLatin1(parameter));
    REQUIRE(widget != nullptr);
    return widget;
}

void set_choice(IntegrationWindow& window, const char* parameter, const char* value) {
    // As the user chooses: through the combo box, whose change the window follows.
    auto* combo = window.form().findChild<QComboBox*>(QString::fromLatin1(parameter));
    REQUIRE(combo != nullptr);
    const int index = combo->findData(QString::fromLatin1(value));
    REQUIRE(index >= 0);
    combo->setCurrentIndex(index);
}

bool logged(const Log& log, const QString& part) {
    const auto& entries = log.entries();
    return std::any_of(entries.begin(), entries.end(),
                       [&](const auto& entry) { return entry.text.contains(part); });
}

} // namespace

TEST_CASE("integration window: the list of frames and the options the choices enable",
          "[app][integration_window]") {
    TestSettings settings(QStringLiteral("integration_window_list"));
    const auto paths = write_frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    IntegrationWindow window(pool, log);
    window.resize(1180, 760);
    window.show();

    CHECK(window.frames().isEmpty());
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Add the registered frames")));
    CHECK(window.run_button()->toolTip() == window.message_label()->text());

    // A folder adds its image files in order; files in the list already are left out.
    CHECK(window.add_files({text_of(settings.directory / "frames")}) == frame_count);
    CHECK(window.add_files({text_of(paths[3])}) == 0);
    REQUIRE(window.frames().size() == frame_count);
    CHECK(window.table()->rowCount() == frame_count);
    CHECK(window.frames().front().endsWith(QStringLiteral("light_0.fits")));
    CHECK(window.reference() == 0);
    CHECK(window.table()->item(0, IntegrationWindow::frame_column)->text() ==
          QStringLiteral("light_0.fits (reference)"));
    CHECK(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().isEmpty());

    // Set as Reference needs one selected frame.
    CHECK_FALSE(window.reference_button()->isEnabled());
    window.table()->selectRow(3);
    REQUIRE(window.reference_button()->isEnabled());
    QTest::mouseClick(window.reference_button(), Qt::LeftButton);
    CHECK(window.reference() == 3);
    CHECK(window.table()->item(3, IntegrationWindow::frame_column)->text() ==
          QStringLiteral("light_3.fits (reference)"));
    CHECK(window.options().reference_frame == 3);

    // A frame not used: the reference counts among the frames used.
    window.table()->item(1, IntegrationWindow::used_column)->setCheckState(Qt::Unchecked);
    CHECK_FALSE(window.used(1));
    CHECK(window.options().reference_frame == 2);
    window.set_used(3, false);
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(
        window.problem().contains(QStringLiteral("The reference frame light_3.fits is not used")));
    set_choice(window, "reference", "best");
    CHECK(window.run_button()->isEnabled());
    CHECK(window.options().reference_highest_weight);
    set_choice(window, "reference", "marked");
    window.set_used(3, true);
    window.set_used(1, true);

    // Removing frames before the reference keeps it on its frame.
    window.remove_frames({0});
    CHECK(window.frames().size() == frame_count - 1);
    CHECK(window.reference() == 2);
    window.add_files({text_of(paths[0])});
    CHECK(window.frames().back().endsWith(QStringLiteral("light_0.fits")));

    // The defaults: winsorised sigma clipping, the biweight midvariance as the scale; the other
    // methods' settings are disabled until their method is chosen.
    const starbench::IntegrationOptions defaults = window.options();
    CHECK(defaults.rejection == starbench::IntegrationRejection::winsorised_sigma_clipping);
    CHECK(defaults.scale_estimator == starbench::ScaleEstimator::biweight_midvariance);
    CHECK(defaults.weighting == starbench::IntegrationWeighting::noise);
    CHECK(defaults.range_low);
    CHECK_FALSE(defaults.range_high);
    CHECK(defaults.map_range_rejection);
    CHECK_FALSE(defaults.region.has_value());
    CHECK(control(window, "sigma_low")->isEnabled());
    CHECK(control(window, "winsorisation_cutoff")->isEnabled());
    auto* cutoff = window.form().findChild<QDoubleSpinBox*>(QStringLiteral("winsorisation_cutoff"));
    REQUIRE(cutoff != nullptr);
    CHECK(cutoff->property("starbench_help")
              .toString()
              .contains(QStringLiteral("0 or a real number from 1 σ to 50 σ")));
    cutoff->setValue(1.2);
    cutoff->stepDown();
    CHECK(window.options().winsorisation_cutoff == 1.0);
    cutoff->stepDown();
    CHECK(window.options().winsorisation_cutoff == 0.0);
    cutoff->stepUp();
    CHECK(window.options().winsorisation_cutoff == 1.0);
    cutoff->stepUp();
    CHECK(window.options().winsorisation_cutoff == 1.5);
    cutoff->setValue(defaults.winsorisation_cutoff);
    CHECK_FALSE(control(window, "linear_fit_low")->isEnabled());
    set_choice(window, "rejection", "none");
    CHECK_FALSE(control(window, "sigma_low")->isEnabled());
    CHECK_FALSE(control(window, "winsorisation_cutoff")->isEnabled());
    set_choice(window, "rejection", "linear_fit_clipping");
    CHECK(control(window, "linear_fit_low")->isEnabled());
    CHECK_FALSE(control(window, "sigma_low")->isEnabled());
    set_choice(window, "rejection", "generalised_esd");
    CHECK(control(window, "esd_outliers")->isEnabled());
    CHECK(window.options().rejection == starbench::IntegrationRejection::generalised_esd);
    set_choice(window, "rejection", "winsorised_sigma_clipping");
    CHECK(control(window, "sigma_low")->isEnabled());
    CHECK_FALSE(control(window, "min_max_low")->isEnabled());
    CHECK_FALSE(control(window, "percentile_low")->isEnabled());
    CHECK_FALSE(control(window, "sensor_gain")->isEnabled());
    CHECK(control(window, "range_low")->isEnabled());
    CHECK_FALSE(control(window, "range_high")->isEnabled());
    CHECK_FALSE(control(window, "region_x")->isEnabled());
    CHECK_FALSE(window.keyword_field()->isEnabled());

    set_choice(window, "rejection", "min_max");
    CHECK_FALSE(control(window, "sigma_low")->isEnabled());
    CHECK(control(window, "min_max_low")->isEnabled());
    set_choice(window, "rejection", "sensor_noise_clipping");
    CHECK(control(window, "sigma_low")->isEnabled());
    CHECK(control(window, "sensor_gain")->isEnabled());
    set_choice(window, "rejection", "none");
    CHECK_FALSE(control(window, "clip")->isEnabled());
    set_choice(window, "range", "both");
    CHECK(control(window, "range_high")->isEnabled());
    CHECK(window.options().range_high);
    set_choice(window, "region", "rectangle");
    CHECK(control(window, "region_width")->isEnabled());
    REQUIRE(window.options().region.has_value());
    CHECK(window.options().region->width == 1024);
    set_choice(window, "weights", "none");
    CHECK_FALSE(control(window, "minimum_weight")->isEnabled());

    // Weights from a keyword need its name.
    set_choice(window, "weights", "keyword");
    CHECK(window.keyword_field()->isEnabled());
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text() ==
          QStringLiteral("Weights from a keyword need the keyword's name."));
    window.keyword_field()->setText(QStringLiteral("exptime"));
    CHECK(window.run_button()->isEnabled());
    CHECK(window.options().weight_keyword == "EXPTIME");

    // Choices set all at once, as kept options come back, are followed as well.
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("weights", starbench::ParameterValue(std::string("none")));
    window.form().set_parameters(parameters);
    CHECK_FALSE(window.keyword_field()->isEnabled());
    window.keyword_field()->clear();
    CHECK(window.run_button()->isEnabled());
    parameters.set("weights", starbench::ParameterValue(std::string("keyword")));
    window.form().set_parameters(parameters);
    CHECK(window.keyword_field()->isEnabled());
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text() ==
          QStringLiteral("Weights from a keyword need the keyword's name."));
}

TEST_CASE("integration window: opened from the Processes list, a run opens the result and its "
          "maps",
          "[app][integration_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("integration_window_run"));
    const auto paths = write_frames(settings.directory / "frames");
    // A screen of 1366 by 768.
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    // A command of the group Preprocessing, the first of the list, after Frame Review,
    // Calibration, Cosmetic Correction, Debayer, Star Alignment and Local Normalisation, and not
    // in the File menu, which keeps Preprocessing.
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("integration");
    REQUIRE(entry);
    CHECK(entry.process() == nullptr);
    CHECK(entry.label() == QStringLiteral("Integration"));
    CHECK(main.tool_panel().group_titles().front() == QStringLiteral("Preprocessing"));
    REQUIRE(main.tool_panel().listed().size() > 7);
    CHECK(main.tool_panel().listed().front() == starbench::app::find_entry("frame_review"));
    CHECK(main.tool_panel().listed()[1] == starbench::app::find_entry("calibration"));
    CHECK(main.tool_panel().listed()[2] == starbench::app::find_entry("cosmetic_correction"));
    CHECK(main.tool_panel().listed()[3] == starbench::app::find_entry("line_pattern_removal"));
    CHECK(main.tool_panel().listed()[4] == starbench::app::find_entry("debayer"));
    CHECK(main.tool_panel().listed()[5] == starbench::app::find_entry("star_alignment"));
    CHECK(main.tool_panel().listed()[6] == starbench::app::find_entry("local_normalisation"));
    CHECK(main.tool_panel().listed()[7] == entry);
    QMenu* file = main.menuBar()->actions().front()->menu();
    REQUIRE(file != nullptr);
    CHECK(main.findChild<QAction*>(QStringLiteral("integration_action")) == nullptr);
    for (const QAction* action : file->actions()) {
        CHECK_FALSE(action->text().contains(QStringLiteral("Integration")));
    }
    CHECK(file->findChild<QAction*>(QStringLiteral("preprocessing_action")) != nullptr);

    // Found by the search of the Processes list and opened from it.
    // Drizzle Integration, which follows it, is found too.
    main.tool_panel().search_field()->setText(QStringLiteral("integr"));
    REQUIRE(main.tool_panel().listed() ==
            std::vector<starbench::app::CatalogueEntry>{
                entry, starbench::app::find_entry("drizzle_integration")});
    main.tool_panel().open_current();
    IntegrationWindow* window = main.integration_window();
    REQUIRE(window != nullptr);
    main.tool_panel().search_field()->clear();
    CHECK(main.tool_panel().recent().front() == entry);
    // The Process menu opens the same window again.
    QAction* menu_entry = main.process_menu()->findChild<QAction*>(QStringLiteral("integration"));
    REQUIRE(menu_entry != nullptr);
    CHECK(menu_entry->text() == QStringLiteral("Integration"));
    menu_entry->trigger();
    CHECK(main.integration_window() == window);
    CHECK(main.sub_window_of(window) == nullptr);
    starbench::app::FloatingProcessWindow* floating = main.floating_window_of(window);
    REQUIRE(floating != nullptr);
    CHECK(floating->isVisible());
    CHECK(floating->resizable());
    const QRect room =
        starbench::app::FloatingProcessWindow::available_room(floating->geometry(), nullptr);
    CHECK(room.contains(floating->geometry()));
    CHECK(floating->minimumSizeHint().width() <= room.width());
    CHECK(floating->minimumSizeHint().height() <= room.height());

    // It minimises onto the workspace as a process window does, and the menu floats it again.
    REQUIRE(main.minimise_process_window(window) != nullptr);
    CHECK(main.floating_window_of(window) == nullptr);
    CHECK(main.sub_window_of(window) != nullptr);
    menu_entry->trigger();
    floating = main.floating_window_of(window);
    REQUIRE(floating != nullptr);
    CHECK(floating->isVisible());
    // None of a process window's parts for a target: no pin of the target line, no preview, no
    // Apply; its one primary button is Integrate.
    for (const char* part : {"pin", "preview", "apply", "reset"}) {
        CHECK(window->findChild<QWidget*>(QString::fromLatin1(part)) == nullptr);
    }
    CHECK(window->run_button()->text() == QStringLiteral("Integrate"));

    QStringList files;
    for (const auto& path : paths) {
        files << text_of(path);
    }
    REQUIRE(window->add_files(files) == frame_count);
    QSignalSpy finished(window, &IntegrationWindow::run_finished);
    QTest::mouseClick(window->run_button(), Qt::LeftButton);
    CHECK(window->running());
    CHECK(window->cancel_button()->isVisible());
    CHECK(window->progress_bar()->isVisible());
    CHECK_FALSE(window->run_button()->isVisible());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    REQUIRE(window->report().has_value());
    CHECK_FALSE(window->running());
    CHECK(window->run_button()->isVisible());

    // The result and both maps opened, the result active.
    const auto windows = main.image_windows();
    REQUIRE(windows.size() == 3);
    QStringList names;
    for (const auto* image : windows) {
        names << image->session().name();
    }
    CHECK(names == QStringList{QStringLiteral("Integration"),
                               QStringLiteral("Integration low rejection"),
                               QStringLiteral("Integration high rejection")});
    CHECK(main.active_image_window() == windows.front());

    // The same as the engine's integration of the frames with the window's options.
    const starbench::Integration expected = starbench::integrate_frames(paths, window->options());
    const Image& result = *windows[0]->session().image();
    REQUIRE(result.width() == width);
    REQUIRE(result.height() == height);
    CHECK(std::memcmp(result.samples().data(), expected.image.samples().data(),
                      result.samples().size_bytes()) == 0);
    const Image& high = *windows[2]->session().image();
    CHECK(high.at(10, 12) > 0.1F);
    CHECK(high.at(7, 20) > 0.1F);
    CHECK(high.at(7, 5) == 0.0F);

    // The statistics in the list and in the console.
    const starbench::IntegrationReport& report = *window->report();
    CHECK(report.included == frame_count);
    CHECK(window->table()->item(0, IntegrationWindow::weight_column)->text() ==
          QStringLiteral("1"));
    CHECK_FALSE(window->table()->item(1, IntegrationWindow::noise_column)->text().isEmpty());
    CHECK(window->table()
              ->item(5, IntegrationWindow::high_column)
              ->text()
              .endsWith(QStringLiteral(" %")));
    CHECK(window->message_label()->text().startsWith(QStringLiteral("Integrated 8 of 8 frame(s)")));
    CHECK(logged(main.log(), QStringLiteral("Integrated 8 of 8 frame(s)")));
    CHECK(logged(main.log(), QStringLiteral("light_3.fits: weight")));
    CHECK(logged(main.log(), QStringLiteral("Noise of the result")));

    // Without the maps only the result opens.
    starbench::ParameterSet parameters = window->form().parameters();
    parameters.set("rejection_maps", starbench::ParameterValue(false));
    window->form().set_parameters(parameters);
    REQUIRE(window->run());
    REQUIRE(wait_until([&] { return finished.count() == 2; }));
    CHECK(main.image_windows().size() == 4);
    CHECK(main.active_image_window()->session().name() == QStringLiteral("Integration [2]"));
}

TEST_CASE("integration window: a run follows the Device menu, with the CPU's result",
          "[app][integration_window][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        QThreadPool pool;
        TestSettings settings(QStringLiteral("integration_window_device"));
        const auto paths = write_frames(settings.directory / "frames");
        MainWindow main(pool, settings.settings, messages.options());
        main.set_confirm_discard(false);
        main.show();
        IntegrationWindow* window = main.open_integration_window();
        REQUIRE(window != nullptr);
        QStringList files;
        for (const auto& path : paths) {
            files << text_of(path);
        }
        REQUIRE(window->add_files(files) == frame_count);
        const starbench::Integration expected =
            starbench::integrate_frames(paths, window->options());
        QSignalSpy finished(window, &IntegrationWindow::run_finished);
        const auto& info = main.devices().devices().devices[index];

        // The device chosen when the run starts.
        main.devices().choose(index);
        REQUIRE(window->run());
        main.devices().choose(std::nullopt);
        REQUIRE(wait_until([&] { return finished.count() == 1; }));
        REQUIRE(window->report().has_value());
        const auto windows = main.image_windows();
        REQUIRE(windows.size() == 3);
        CHECK(std::memcmp(windows[0]->session().image()->samples().data(),
                          expected.image.samples().data(),
                          expected.image.samples().size_bytes()) == 0);
        CHECK(std::memcmp(windows[2]->session().image()->samples().data(),
                          expected.high_rejection_map->samples().data(),
                          expected.high_rejection_map->samples().size_bytes()) == 0);
        CHECK(window->report()->rejected_high == expected.report.rejected_high);
        if (info.float64) {
            CHECK(window->report()->device == info.name);
            CHECK(window->report()->device_rows > 0);
            CHECK(logged(main.log(), QStringLiteral("Rejected and combined on the GPU device ") +
                                         QString::fromStdString(info.name)));
        } else {
            CHECK(window->report()->device.empty());
            CHECK(logged(main.log(), QStringLiteral("64-bit floating point")));
        }

        // On the CPU now.
        REQUIRE(window->run());
        REQUIRE(wait_until([&] { return finished.count() == 2; }));
        CHECK(window->report()->device.empty());
        CHECK(window->report()->device_note.empty());
    }
    messages.check_none();
}

TEST_CASE("integration window: a frame left out says whether its weight was too low or too high",
          "[app][integration_window]") {
    TestSettings settings(QStringLiteral("integration_window_left_out"));
    auto paths = write_frames(settings.directory / "frames");
    // Frame 1 weighs far more than the others, frame 3 next to nothing.
    for (const auto& [k, sigma] : {std::pair{1, 1e-4}, std::pair{3, 5.0}}) {
        Image image = starbench::load_image(paths[static_cast<std::size_t>(k)]);
        for (auto& keyword : image.metadata().keywords) {
            if (keyword.name == "NOISE00") {
                keyword.value = sigma;
            }
        }
        starbench::save_image(image, paths[static_cast<std::size_t>(k)]);
    }
    QThreadPool pool;
    Log log;
    IntegrationWindow window(pool, log);
    QStringList files;
    for (const auto& path : paths) {
        files << text_of(path);
    }
    window.add_files(files);
    set_choice(window, "weights", "noise");
    set_choice(window, "weight_overshoot", "leave_out");
    QSignalSpy finished(&window, &IntegrationWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    REQUIRE(window.report().has_value());
    const starbench::IntegrationReport& report = *window.report();
    REQUIRE_FALSE(report.frames[1].included);
    REQUIRE_FALSE(report.frames[3].included);
    const auto tooltip = [&](int row) {
        return window.table()->item(row, IntegrationWindow::weight_column)->toolTip();
    };
    CHECK(tooltip(1) == QStringLiteral("Left out: its weight lies far above the others'."));
    CHECK(tooltip(3).contains(QStringLiteral("is below the least weight")));
    const QStringList lines = starbench::app::integration_report_lines(report);
    CHECK(lines.contains(
        QStringLiteral("light_1.fits: left out, its weight lies far above the others'.")));
    CHECK(std::any_of(lines.begin(), lines.end(), [](const QString& line) {
        return line.startsWith(QStringLiteral("light_3.fits: left out")) &&
               line.contains(QStringLiteral("is below the least weight"));
    }));
}

TEST_CASE("integration window: the report names the gain and read noise of the sensor model",
          "[app][integration_window]") {
    starbench::IntegrationReport report;
    report.options.rejection = starbench::IntegrationRejection::sensor_noise_clipping;
    report.options.sensor_gain = 0.25;
    report.options.sensor_gain_from_header = true;
    report.options.sensor_read_noise = 1.5;
    const QString from_header = QString::fromUtf8(
        "Sensor noise model: gain 0.25 e⁻/DN from the header (EGAIN), read noise 1.5 e⁻.");
    CHECK(starbench::app::integration_report_lines(report).contains(from_header));
    starbench::DrizzleReport drizzled;
    drizzled.options.integration = report.options;
    const QString first = QStringLiteral("First result: ") + from_header;
    CHECK_FALSE(starbench::app::drizzle_report_lines(drizzled).contains(first));
    drizzled.first_pass = true;
    CHECK(starbench::app::drizzle_report_lines(drizzled).contains(first));

    report.options.sensor_gain_from_header = false;
    CHECK(starbench::app::integration_report_lines(report).contains(
        QString::fromUtf8("Sensor noise model: gain 0.25 e⁻/DN, read noise 1.5 e⁻.")));
    report.options.rejection = starbench::IntegrationRejection::sigma_clipping;
    CHECK(starbench::app::integration_report_lines(report)
              .filter(QStringLiteral("Sensor noise model"))
              .isEmpty());
}

TEST_CASE("integration window: Cancel stops the integration and opens nothing",
          "[app][integration_window]") {
    TestSettings settings(QStringLiteral("integration_window_cancel"));
    write_frames(settings.directory / "frames");
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    IntegrationWindow window(pool, log);
    window.show();
    window.add_files({text_of(settings.directory / "frames")});
    QSignalSpy integrated(&window, &IntegrationWindow::integrated);
    QSignalSpy finished(&window, &IntegrationWindow::run_finished);

    // The only thread of the pool is held, so the work waits; it is cancelled before it starts.
    QSemaphore gate;
    pool.start([&gate] { gate.acquire(); });
    REQUIRE(window.run());
    // Closing its frame meanwhile asks first, and Escape keeps the run.
    CHECK(starbench::app::test::asked_on_closing(window) ==
          QStringList{QStringLiteral("Integration is running. Cancel the run?")});
    CHECK(window.running());
    CHECK_FALSE(window.add_files_button()->isEnabled());
    CHECK_FALSE(window.form().isEnabled());
    QTest::mouseClick(window.cancel_button(), Qt::LeftButton);
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Cancelling")));
    gate.release();
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK(integrated.isEmpty());
    CHECK_FALSE(window.report().has_value());
    CHECK(window.message_label()->text() ==
          QStringLiteral("The integration was cancelled; nothing was opened."));
    CHECK(logged(log, QStringLiteral("The integration was cancelled")));
    CHECK(window.run_button()->isVisible());
    CHECK(window.run_button()->isEnabled());
    CHECK(window.add_files_button()->isEnabled());
}

TEST_CASE("integration window: a file that is there already stops the run before it starts",
          "[app][integration_window]") {
    TestSettings settings(QStringLiteral("integration_window_existing"));
    const auto paths = write_frames(settings.directory / "frames");
    const auto out = settings.directory / "out";
    std::filesystem::create_directories(out);
    QThreadPool pool;
    Log log;
    IntegrationWindow window(pool, log);
    window.show();
    window.add_files({text_of(settings.directory / "frames")});
    auto* destination = window.findChild<QComboBox*>(QStringLiteral("frame_destination"));
    REQUIRE(destination != nullptr);
    destination->setCurrentIndex(destination->findData(QStringLiteral("files")));
    auto* folder = window.findChild<QLineEdit*>(QStringLiteral("output_folder"));
    REQUIRE(folder != nullptr);
    folder->setText(text_of(out));
    QSignalSpy finished(&window, &IntegrationWindow::run_finished);
    int runs = 0;
    const auto run = [&] {
        REQUIRE(window.run());
        ++runs;
        REQUIRE(wait_until([&] { return finished.count() == runs; }, std::chrono::seconds(120)));
    };

    // The first frame is gone, which the integration itself would report: the file that exists
    // is named instead, so no frame was read.
    std::filesystem::rename(paths[0], settings.directory / "moved.fits");
    for (const char* name : {"Integration.fits", "Rejection_low.fits", "Rejection_high.fits"}) {
        CAPTURE(name);
        starbench::test::write_file(out / name, "an earlier file");
        run();
        const QString message = window.message_label()->text();
        INFO(message.toStdString());
        CHECK(message.startsWith(QStringLiteral("The integration failed: ")));
        CHECK(message.contains(QString::fromLatin1(name)));
        CHECK(message.contains(QStringLiteral("the file exists and is not to be replaced")));
        CHECK(starbench::test::read_file(out / name) == "an earlier file");
        CHECK(starbench::test::directory_entries(out).size() == 1);
        std::filesystem::remove(out / name);
    }

    // A map that the run does not write is not in its way.
    std::filesystem::rename(settings.directory / "moved.fits", paths[0]);
    starbench::test::write_file(out / "Rejection_low.fits", "an earlier file");
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("rejection_maps", starbench::ParameterValue{false});
    window.form().set_parameters(parameters);
    run();
    INFO(window.message_label()->text().toStdString());
    CHECK(window.report().has_value());
    CHECK(std::filesystem::exists(out / "Integration.fits"));
    CHECK(starbench::test::read_file(out / "Rejection_low.fits") == "an earlier file");
}

TEST_CASE("integration window: the options are kept for the window opened again and the next "
          "start",
          "[app][integration_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("integration_window_kept"));
    write_frames(settings.directory / "frames");
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("integration");
    REQUIRE(entry);
    const starbench::ParameterSet defaults(starbench::app::integration_declaration());
    starbench::ParameterSet chosen = defaults;
    {
        MainWindow main(pool, settings.settings);
        main.show();
        main.open_entry(entry);
        IntegrationWindow* window = main.integration_window();
        REQUIRE(window != nullptr);
        // The defaults the first time.
        CHECK(window->form().parameters() == defaults);
        CHECK(window->keyword_field()->text().isEmpty());
        window->add_files({text_of(settings.directory / "frames")});
        set_choice(*window, "rejection", "percentile_clipping");
        set_choice(*window, "weights", "keyword");
        set_choice(*window, "region", "rectangle");
        window->keyword_field()->setText(QStringLiteral("EXPTIME"));
        auto* low = window->form().findChild<QDoubleSpinBox*>(QStringLiteral("percentile_low"));
        REQUIRE(low != nullptr);
        low->setValue(0.3);
        chosen = window->form().parameters();
        CHECK(chosen.choice("rejection") == "percentile_clipping");
        CHECK(chosen != defaults);

        // Closed and opened again: the options are back, the frames are not.
        main.floating_window_of(window)->close();
        REQUIRE(wait_until([&] { return main.integration_window() == nullptr; }));
        main.open_entry(entry);
        window = main.integration_window();
        REQUIRE(window != nullptr);
        CHECK(window->form().parameters() == chosen);
        CHECK(window->keyword_field()->text() == QStringLiteral("EXPTIME"));
        CHECK(window->frames().isEmpty());
        // What the options enable follows them.
        CHECK(window->keyword_field()->isEnabled());
        CHECK(control(*window, "percentile_low")->isEnabled());
        CHECK_FALSE(control(*window, "sigma_low")->isEnabled());
        CHECK(control(*window, "region_width")->isEnabled());
        window->add_files({text_of(settings.directory / "frames")});
        CHECK(window->run_button()->isEnabled());
    }
    {
        // The next start.
        MainWindow main(pool, settings.settings);
        main.show();
        main.open_entry(entry);
        IntegrationWindow* window = main.integration_window();
        REQUIRE(window != nullptr);
        CHECK(window->form().parameters() == chosen);
        CHECK(window->keyword_field()->text() == QStringLiteral("EXPTIME"));
        CHECK(control(*window, "percentile_low")->isEnabled());
    }
    {
        // A kept value this version does not accept is left at its default; the others are taken.
        QVariantMap kept = settings.store.value(QStringLiteral("integration/options")).toMap();
        REQUIRE(kept.contains(QStringLiteral("rejection")));
        kept.insert(QStringLiteral("rejection"), QStringLiteral("no_such_method"));
        kept.insert(QStringLiteral("no_such_option"), QStringLiteral("1"));
        settings.store.setValue(QStringLiteral("integration/options"), kept);
        // Read from the file, as at a start.
        settings.store.sync();
        QSettings file(text_of(settings.directory / "settings.ini"), QSettings::IniFormat);
        Log log;
        IntegrationWindow window(pool, log, &file);
        const starbench::ParameterSet restored = window.form().parameters();
        CHECK(restored.choice("rejection") == "winsorised_sigma_clipping");
        CHECK(restored.choice("weights") == "keyword");
        CHECK(restored.choice("region") == "rectangle");
        CHECK(restored.real("percentile_low") == chosen.real("percentile_low"));
        // Without a store the window starts with the defaults.
        IntegrationWindow plain(pool, log);
        CHECK(plain.form().parameters() == defaults);
        CHECK(plain.keyword_field()->text().isEmpty());
    }
}
