// SPDX-License-Identifier: GPL-3.0-or-later

// The Star Alignment window and the MCP tool register_frames, with small synthetic star fields
// in a folder of the test (star_field_support.h): the list of frames and the reference, the
// options the choices enable and disable, what keeps a run from starting, the window opened
// from the Processes list and the Process menu, a run that writes the registered frames and the
// registration record as the engine writes them, with the results in the list and the console,
// Cancel, the options kept for the window opened again and the next start, Keep as Icon, and the
// tool with its report and refusals.

#include "app_test_support.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "star_alignment_run.h"
#include "star_alignment_window.h"
#include "star_field_support.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QSlider>
#include <QTableWidget>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::Image;
using starbench::RegisteredFrame;
using starbench::RegistrationReport;
using starbench::app::IconMissing;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::MainWindowWorkspace;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::star_alignment_report_lines;
using starbench::app::StarAlignmentWindow;
using starbench::app::undersampled_caution;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 200;
constexpr std::size_t height = 150;

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// Four frames of one star field in folder: shifted and turned, the third by half a turn; and a
/// frame of a few stars only.
struct Frames {
    explicit Frames(const std::filesystem::path& directory) : folder(directory) {
        std::filesystem::create_directories(folder);
        const auto stars = starbench::test::star_field(width, height, 120, 5);
        const std::vector<std::array<double, 4>> poses{{0.0, 1.0, 0.0, 0.0},
                                                       {2.0, 1.0, 3.5, -2.0},
                                                       {180.0, 1.0, -1.5, 2.5},
                                                       {-1.0, 1.0, 1.0, 1.0}};
        for (std::size_t k = 0; k < poses.size(); ++k) {
            starbench::test::FrameSettings settings;
            settings.width = width;
            settings.height = height;
            settings.seed = static_cast<unsigned>(20 + k);
            settings.fwhm = k == 0 ? 2.6 : 3.0;
            settings.transform =
                starbench::test::matrix_transform(starbench::test::similarity_matrix(
                    width, height, poses[k][0], poses[k][1], poses[k][2], poses[k][3]));
            paths.push_back(folder / ("light_" + std::to_string(k) + ".fits"));
            starbench::save_image(starbench::test::render_frame(stars, settings), paths.back());
        }
        starbench::test::FrameSettings sparse;
        sparse.width = width;
        sparse.height = height;
        few = folder / "few.fits";
        starbench::save_image(
            starbench::test::render_frame(
                std::vector<starbench::test::FieldStar>(stars.begin(), stars.begin() + 3), sparse),
            few);
    }

    [[nodiscard]] QStringList files() const {
        QStringList list;
        for (const auto& path : paths) {
            list << text_of(path);
        }
        return list;
    }

    std::filesystem::path folder;
    std::vector<std::filesystem::path> paths;
    std::filesystem::path few;
};

QWidget* control(const StarAlignmentWindow& window, const char* parameter) {
    auto* widget = window.form().findChild<QWidget*>(QString::fromLatin1(parameter));
    REQUIRE(widget != nullptr);
    return widget;
}

void set_choice(StarAlignmentWindow& window, const char* parameter, const char* value) {
    auto* combo = window.form().findChild<QComboBox*>(QString::fromLatin1(parameter));
    REQUIRE(combo != nullptr);
    const int index = combo->findData(QString::fromLatin1(value));
    REQUIRE(index >= 0);
    combo->setCurrentIndex(index);
}

void set_value(StarAlignmentWindow& window, const char* parameter,
               const starbench::ParameterValue& value) {
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set(parameter, value);
    window.form().set_parameters(parameters);
}

bool logged(const Log& log, const QString& part) {
    const auto& entries = log.entries();
    return std::any_of(entries.begin(), entries.end(),
                       [&](const auto& entry) { return entry.text.contains(part); });
}

bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() &&
           a.samples().size_bytes() == b.samples().size_bytes() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.samples().size_bytes()) == 0;
}

} // namespace

TEST_CASE("star alignment window: the list of frames and the options the choices enable",
          "[app][star_alignment_window]") {
    TestSettings settings(QStringLiteral("star_alignment_window_list"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    StarAlignmentWindow window(pool, log);
    window.resize(1240, 760);
    window.show();

    CHECK(window.frames().isEmpty());
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Add the frames to align")));
    CHECK(window.run_button()->toolTip() == window.message_label()->text());
    CHECK(window.run_button()->text() == QStringLiteral("Align"));

    CHECK(window.add_files({text_of(frames.folder)}) == 5);
    CHECK(window.add_files({text_of(frames.paths[1])}) == 0);
    REQUIRE(window.frames().size() == 5);
    CHECK(window.table()->rowCount() == 5);
    CHECK(window.message_label()->text() == QStringLiteral("Choose an output folder."));
    window.set_output_folder(text_of(settings.directory / "out"));
    CHECK(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().isEmpty());

    // The defaults, those of the command line: the reference chosen automatically, projective
    // without the distortion model, Lanczos-3 with a ringing limit of 0.3, no limits on the
    // frames, the registered frames and the record a drizzle integration needs.
    const starbench::RegistrationOptions defaults = window.options();
    CHECK_FALSE(defaults.reference.has_value());
    CHECK(defaults.matching.model == starbench::TransformModel::projective);
    CHECK_FALSE(defaults.matching.distortion);
    CHECK(defaults.interpolation == starbench::Interpolation::lanczos3);
    CHECK(defaults.ringing_limit == 0.3);
    CHECK(defaults.acceptance.minimum_stars == 0);
    CHECK(defaults.acceptance.maximum_fwhm_ratio == 0.0);
    const starbench::RegistrationOutput output = window.output();
    CHECK(output.write_images);
    CHECK(output.record == starbench::app::star_alignment_record_name);
    CHECK(output.suffix == "_registered");
    CHECK(output.directory == starbench::app::to_path(text_of(settings.directory / "out")));
    // Automatic: no frame is marked in the list.
    CHECK(window.table()->item(0, StarAlignmentWindow::frame_column)->text() ==
          QStringLiteral("few.fits"));

    // A marked reference: the frame set as the reference is the engine's reference.
    set_choice(window, "reference", "marked");
    window.table()->selectRow(2);
    REQUIRE(window.reference_button()->isEnabled());
    QTest::mouseClick(window.reference_button(), Qt::LeftButton);
    CHECK(window.reference() == 2);
    CHECK(window.table()->item(2, StarAlignmentWindow::frame_column)->text() ==
          QStringLiteral("light_1.fits (reference)"));
    REQUIRE(window.options().reference.has_value());
    CHECK(window.options().reference->filename() == "light_1.fits");
    window.set_used(2, false);
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(
        window.problem().contains(QStringLiteral("The reference frame light_1.fits is not used")));
    window.set_used(2, true);
    CHECK(window.run_button()->isEnabled());

    // The ringing limit only for the kernels that ring; the format only for written frames.
    CHECK(control(window, "ringing_limit")->isEnabled());
    set_choice(window, "interpolation", "bilinear");
    CHECK_FALSE(control(window, "ringing_limit")->isEnabled());
    set_choice(window, "interpolation", "bicubic");
    CHECK(control(window, "ringing_limit")->isEnabled());
    CHECK(window.suffix_field()->isEnabled());
    set_choice(window, "output", "record");
    CHECK_FALSE(control(window, "format")->isEnabled());
    CHECK_FALSE(window.suffix_field()->isEnabled());
    CHECK_FALSE(window.output().write_images);
    CHECK(window.output().record == starbench::app::star_alignment_record_name);
    set_choice(window, "output", "images_and_record");
    CHECK(control(window, "format")->isEnabled());
    CHECK(window.output().write_images);
    CHECK_FALSE(window.output().record.empty());

    // What keeps a run from starting.
    window.suffix_field()->setText(QStringLiteral("a/b"));
    CHECK(window.message_label()->text() ==
          QStringLiteral("The suffix must not be empty or contain a folder separator."));
    window.suffix_field()->setText(QStringLiteral("_r"));
    CHECK(window.run_button()->isEnabled());
    auto* ratio = window.form().findChild<QDoubleSpinBox*>(QStringLiteral("maximum_fwhm_ratio"));
    auto* slider = window.form().findChild<QSlider*>(QStringLiteral("maximum_fwhm_ratio_slider"));
    REQUIRE(ratio != nullptr);
    REQUIRE(slider != nullptr);
    slider->setValue(slider->maximum());
    CHECK(ratio->value() == 10.0);
    slider->setValue(0);
    CHECK(ratio->value() == 0.0);
    slider->setValue(1);
    CHECK(ratio->value() == 1.0);
    ratio->stepUp();
    CHECK(ratio->value() == 1.05);
    ratio->stepDown();
    CHECK(ratio->value() == 1.0);
    ratio->setValue(1.02);
    ratio->stepDown();
    CHECK(ratio->value() == 1.0);
    ratio->stepDown();
    CHECK(ratio->value() == 0.0);
    ratio->selectAll();
    QTest::keyClicks(ratio, QStringLiteral("0.5"));
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().contains(
        QStringLiteral("0.5 is not allowed (use 0 or a real number from 1 to 10)")));
    set_value(window, "maximum_fwhm_ratio", 1.5);
    CHECK(window.run_button()->isEnabled());
    CHECK(window.options().acceptance.maximum_fwhm_ratio == 1.5);

    // Removing the frames before the reference keeps it on its frame.
    window.remove_frames({0});
    CHECK(window.reference() == 1);
    CHECK(window.frames().size() == 4);
}

TEST_CASE("star alignment window: opened from the Processes list, a run writes the registered "
          "frames and the record",
          "[app][star_alignment_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("star_alignment_window_run"));
    const Frames frames(settings.directory / "frames");
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    // A command of the group Preprocessing, between Debayer and Local Normalisation.
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("star_alignment");
    REQUIRE(entry);
    CHECK(entry.process() == nullptr);
    CHECK(entry.label() == QStringLiteral("Star Alignment"));
    REQUIRE(main.tool_panel().listed().size() > 7);
    CHECK(main.tool_panel().listed()[0] == starbench::app::find_entry("frame_review"));
    CHECK(main.tool_panel().listed()[1] == starbench::app::find_entry("calibration"));
    CHECK(main.tool_panel().listed()[2] == starbench::app::find_entry("cosmetic_correction"));
    CHECK(main.tool_panel().listed()[3] == starbench::app::find_entry("line_pattern_removal"));
    CHECK(main.tool_panel().listed()[4] == starbench::app::find_entry("debayer"));
    CHECK(main.tool_panel().listed()[5] == entry);
    CHECK(main.tool_panel().listed()[6] == starbench::app::find_entry("local_normalisation"));
    CHECK(main.tool_panel().listed()[7] == starbench::app::find_entry("integration"));
    QAction* menu_entry =
        main.process_menu()->findChild<QAction*>(QStringLiteral("star_alignment"));
    REQUIRE(menu_entry != nullptr);
    CHECK(menu_entry->text() == QStringLiteral("Star Alignment"));
    menu_entry->trigger();
    StarAlignmentWindow* window = main.star_alignment_window();
    REQUIRE(window != nullptr);
    CHECK(main.floating_window_of(window) != nullptr);
    for (const char* part : {"pin", "preview", "apply", "reset"}) {
        CHECK(window->findChild<QWidget*>(QString::fromLatin1(part)) == nullptr);
    }

    QStringList files = frames.files();
    files << text_of(frames.few);
    REQUIRE(window->add_files(files) == 5);
    window->set_output_folder(text_of(settings.directory / "out"));
    set_choice(*window, "output", "images_and_record");
    set_value(*window, "minimum_stars", std::int64_t{40});
    QSignalSpy finished(window, &StarAlignmentWindow::run_finished);
    QTest::mouseClick(window->run_button(), Qt::LeftButton);
    CHECK(window->running());
    CHECK(window->cancel_button()->isVisible());
    CHECK_FALSE(window->run_button()->isVisible());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window->report().has_value());
    const starbench::RegistrationReport& report = *window->report();
    CHECK(report.registered == 4);
    CHECK(report.rejected == 1);
    // The sharpest frame is the reference.
    CHECK(report.reference.filename() == "light_0.fits");
    CHECK(window->table()->item(0, StarAlignmentWindow::result_column)->text() ==
          QStringLiteral("reference"));
    CHECK(window->table()
              ->item(2, StarAlignmentWindow::result_column)
              ->text()
              .startsWith(QStringLiteral("registered")));
    CHECK(window->table()->item(4, StarAlignmentWindow::result_column)->text() ==
          QStringLiteral("left out"));
    CHECK(window->table()
              ->item(4, StarAlignmentWindow::result_column)
              ->toolTip()
              .contains(QStringLiteral("at least 40 are asked for")));
    CHECK_FALSE(window->table()->item(1, StarAlignmentWindow::pairs_column)->text().isEmpty());
    CHECK(window->message_label()->text().startsWith(
        QStringLiteral("Registered 4 of 5 frame(s) in ")));
    CHECK(logged(main.log(), QStringLiteral("Registered 4 of 5 frame(s)")));
    CHECK(logged(main.log(), QStringLiteral("light_2.fits: ")));
    CHECK(logged(main.log(), QStringLiteral("few.fits: left out")));

    // The files: the registered frames and the record, as the engine makes them.
    const auto out = settings.directory / "out";
    for (int k = 0; k < 4; ++k) {
        CHECK(std::filesystem::exists(out / ("light_" + std::to_string(k) + "_registered.fits")));
    }
    CHECK_FALSE(std::filesystem::exists(out / "few_registered.fits"));
    const starbench::RegistrationRecord record =
        starbench::read_registration_record(out / "registration.json");
    REQUIRE(record.frames.size() == 5);
    CHECK(record.frames[4].status == RegisteredFrame::Status::rejected);
    starbench::RegistrationOutput engine_output = window->output();
    engine_output.directory = settings.directory / "engine";
    std::vector<std::filesystem::path> inputs = frames.paths;
    inputs.push_back(frames.few);
    const starbench::RegistrationReport expected =
        starbench::register_frames(inputs, window->options(), engine_output);
    for (int k = 0; k < 4; ++k) {
        const std::string name = "light_" + std::to_string(k) + "_registered.fits";
        CHECK(same_samples(starbench::load_image(out / name),
                           starbench::load_image(settings.directory / "engine" / name)));
    }
    CHECK(expected.frames[2].transform.matrix == report.frames[2].transform.matrix);

    // Again into the same folder: the record exists, so the run is refused without Replace
    // results.
    REQUIRE(window->run());
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    CHECK(window->message_label()->text().startsWith(QStringLiteral("The alignment could not "
                                                                    "run")));
    set_value(*window, "overwrite", true);
    REQUIRE(window->run());
    REQUIRE(wait_until([&] { return finished.count() == 3; }, std::chrono::seconds(120)));
    REQUIRE(window->report().has_value());
    CHECK(window->report()->registered == 4);
}

TEST_CASE("star alignment window: a run follows the Device menu, with the CPU's result",
          "[app][star_alignment_window][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        QThreadPool pool;
        TestSettings settings(QStringLiteral("star_alignment_window_device"));
        const Frames frames(settings.directory / "frames");
        MainWindow main(pool, settings.settings, messages.options());
        main.show();
        StarAlignmentWindow* window = main.open_star_alignment_window();
        REQUIRE(window != nullptr);
        REQUIRE(window->add_files(frames.files()) == 4);
        QSignalSpy finished(window, &StarAlignmentWindow::run_finished);
        const auto run_into = [&](const char* folder) {
            window->set_output_folder(text_of(settings.directory / folder));
            const int before = static_cast<int>(finished.count());
            REQUIRE(window->run());
            main.devices().choose(std::nullopt);
            REQUIRE(wait_until([&] { return finished.count() == before + 1; },
                               std::chrono::seconds(120)));
            REQUIRE(window->report().has_value());
            CHECK(window->report()->registered == 4);
        };
        // The device chosen when the run starts.
        main.devices().choose(index);
        run_into("gpu");
        if (window->report()->device.empty()) {
            CHECK(logged(main.log(), QStringLiteral("64-bit")));
        } else {
            CHECK(window->report()->device == main.devices().devices().devices[index].name);
            CHECK(window->report()->device_frames == 3);
            CHECK(logged(main.log(), QStringLiteral("Resampled on the GPU device ")));
        }

        // On the CPU now.
        run_into("cpu");
        CHECK(window->report()->device.empty());
        CHECK(window->report()->device_note.empty());
        for (int k = 0; k < 4; ++k) {
            const std::string name = "light_" + std::to_string(k) + "_registered.fits";
            CHECK(same_samples(starbench::load_image(settings.directory / "cpu" / name),
                               starbench::load_image(settings.directory / "gpu" / name)));
        }
    }
    messages.check_none();
}

TEST_CASE("star alignment window: Channels separately aligns the colours of colour frames",
          "[app][star_alignment_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("star_alignment_window_channels"));
    // Two colour frames whose blue lies 0.6 pixels to the right of green.
    const auto folder = settings.directory / "frames";
    std::filesystem::create_directories(folder);
    const auto stars = starbench::test::star_field(width, height, 120, 5);
    QStringList files;
    for (std::size_t k = 0; k < 2; ++k) {
        Image image(width, height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            starbench::test::FrameSettings frame;
            frame.width = width;
            frame.height = height;
            frame.seed = static_cast<unsigned>(40 + 3 * k + c);
            frame.fwhm = k == 0 ? 2.6 : 3.0;
            const double shift = (c == 2 ? 0.6 : 0.0) + (k == 1 ? 2.5 : 0.0);
            frame.transform = [shift](double x, double y) {
                return std::array<double, 2>{x + shift, y};
            };
            const Image plane = starbench::test::render_frame(stars, frame);
            std::copy(plane.plane(0).begin(), plane.plane(0).end(), image.plane(c).begin());
        }
        const auto path = folder / ("colour_" + std::to_string(k) + ".fits");
        starbench::save_image(image, path);
        files << text_of(path);
    }
    Log log;
    StarAlignmentWindow window(pool, log);
    window.show();
    CHECK_FALSE(window.options().align_channels);
    REQUIRE(window.add_files(files) == 2);
    window.set_output_folder(text_of(settings.directory / "out"));
    set_value(window, "align_channels", true);
    CHECK(window.options().align_channels);
    QSignalSpy finished(&window, &StarAlignmentWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window.report().has_value());
    const starbench::RegistrationReport& report = *window.report();
    REQUIRE(report.registered == 2);
    REQUIRE(report.frames[1].channels.size() == 3);
    const auto& channels = report.frames[1].channels;
    CHECK(std::abs(channels[2].shift_x - channels[1].shift_x - 0.6) < 0.05);
    const QString tip = window.table()->item(1, StarAlignmentWindow::result_column)->toolTip();
    CHECK(
        tip.startsWith(QStringLiteral("Channels against the frame's transformation: red shift ")));
    CHECK(logged(log, QStringLiteral("the reference, its channels measured each by itself")));
    CHECK(logged(log, QStringLiteral("    Channels against the frame's transformation: red")));
}

TEST_CASE("star alignment window: Cancel stops the alignment", "[app][star_alignment_window]") {
    TestSettings settings(QStringLiteral("star_alignment_window_cancel"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    StarAlignmentWindow window(pool, log);
    window.show();
    window.add_files(frames.files());
    window.set_output_folder(text_of(settings.directory / "out"));
    QSignalSpy finished(&window, &StarAlignmentWindow::run_finished);

    // The only thread of the pool is held, so the work waits; it is cancelled before it starts.
    QSemaphore gate;
    pool.start([&gate] { gate.acquire(); });
    REQUIRE(window.run());
    // Closing its frame meanwhile asks first, and Escape keeps the run.
    CHECK(starbench::app::test::asked_on_closing(window) ==
          QStringList{QStringLiteral("Star Alignment is running. Cancel the run?")});
    CHECK(window.running());
    CHECK_FALSE(window.add_files_button()->isEnabled());
    CHECK_FALSE(window.form().isEnabled());
    QTest::mouseClick(window.cancel_button(), Qt::LeftButton);
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Cancelling")));
    gate.release();
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK_FALSE(window.report().has_value());
    CHECK(
        window.message_label()->text().startsWith(QStringLiteral("The alignment was cancelled.")));
    CHECK(logged(log, QStringLiteral("The alignment was cancelled")));
    CHECK(window.run_button()->isEnabled());
    CHECK_FALSE(std::filesystem::exists(settings.directory / "out"));
}

TEST_CASE("star alignment window: the options are kept, and kept as an icon",
          "[app][star_alignment_window][process_icons]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("star_alignment_window_kept"));
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("star_alignment");
    const starbench::ParameterSet defaults(starbench::app::star_alignment_declaration());
    starbench::ParameterSet chosen = defaults;
    {
        MainWindow main(pool, settings.settings);
        main.show();
        main.open_entry(entry);
        StarAlignmentWindow* window = main.star_alignment_window();
        REQUIRE(window != nullptr);
        CHECK(window->form().parameters() == defaults);
        set_choice(*window, "model", "affine");
        set_choice(*window, "interpolation", "bilinear");
        set_value(*window, "distortion", true);
        window->suffix_field()->setText(QStringLiteral("_aligned"));
        chosen = window->form().parameters();
        CHECK(chosen != defaults);

        // Keep as Icon keeps the options and the suffix.
        REQUIRE(window->keep_button() != nullptr);
        window->keep_button()->click();
        REQUIRE(main.process_icons().icons().size() == 1);
        const starbench::app::ProcessIcon kept =
            main.process_icons().icons().entries().front().icon;
        CHECK(kept.command == starbench::app::find_icon_command("star_alignment"));
        CHECK(kept.name == QStringLiteral("Star Alignment"));
        CHECK(kept.parameters == chosen);
        CHECK(kept.fields.at(QStringLiteral("suffix")) == QStringLiteral("_aligned"));
        // Loaded onto the window with other settings, the icon's come back.
        window->form().set_parameters(defaults);
        window->suffix_field()->setText(QStringLiteral("_x"));
        IconMissing missing;
        REQUIRE(window->load_icon(kept, missing));
        CHECK(window->form().parameters() == chosen);
        CHECK(window->suffix_field()->text() == QStringLiteral("_aligned"));
        CHECK_FALSE(control(*window, "ringing_limit")->isEnabled());
    }
    {
        // The next start.
        MainWindow main(pool, settings.settings);
        main.show();
        main.open_entry(entry);
        StarAlignmentWindow* window = main.star_alignment_window();
        REQUIRE(window != nullptr);
        CHECK(window->form().parameters() == chosen);
        CHECK(window->suffix_field()->text() == QStringLiteral("_aligned"));
        CHECK(window->output_folder().isEmpty());
    }
    Log log;
    StarAlignmentWindow plain(pool, log);
    CHECK(plain.form().parameters() == defaults);
    CHECK(plain.suffix_field()->text() == QStringLiteral("_registered"));
}

TEST_CASE("star alignment window: options kept with the earlier defaults stay as they were",
          "[app][star_alignment_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("star_alignment_window_earlier"));
    // What the window kept when the distortion model was on and no record written by default.
    settings.store.setValue(QStringLiteral("star_alignment/options"),
                            QVariantMap{{QStringLiteral("distortion"), QStringLiteral("true")},
                                        {QStringLiteral("output"), QStringLiteral("images")},
                                        {QStringLiteral("ringing_limit"), QStringLiteral("0.3")}});
    Log log;
    const StarAlignmentWindow window(pool, log, &settings.store);
    CHECK(window.options().matching.distortion);
    CHECK(window.options().ringing_limit == 0.3);
    CHECK(window.output().write_images);
    CHECK(window.output().record.empty());
}

TEST_CASE("star alignment: the console warns once where the reference's stars are undersampled",
          "[app][star_alignment_window]") {
    CHECK(undersampled_caution(1.6).isEmpty());
    CHECK(undersampled_caution(std::numeric_limits<double>::quiet_NaN()).isEmpty());
    const QString caution = undersampled_caution(1.234);
    CHECK(caution.contains(QStringLiteral("1.23 px")));
    CHECK(caution.contains(QStringLiteral("Drizzle Integration")));

    RegistrationReport report;
    report.reference = "light_1.fits";
    report.reference_star_count = 120;
    report.reference_stars.median_fwhm = 1.234;
    // Without the engine's warning (transformations only, nothing resampled) no caution.
    CHECK_FALSE(star_alignment_report_lines(report).contains(caution));
    report.warnings.push_back(*starbench::undersampled_warning(1.234));
    const QStringList lines = star_alignment_report_lines(report);
    CHECK(lines.count(caution) == 1);
}

TEST_CASE("star alignment tool: register_frames writes the results and reports each frame",
          "[app][mcp][star_alignment_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("star_alignment_tool"));
    const Frames frames(settings.directory / "frames");
    MainWindow window(pool, settings.settings);
    window.show();
    MainWindowWorkspace workspace(window, pool);
    McpTools tools(workspace);
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(QStringLiteral("register_frames"), arguments, client,
                   [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }, std::chrono::seconds(120)));
        return **result;
    };
    const auto text = [](const McpToolResult& result) {
        return result.content.isEmpty()
                   ? QString()
                   : result.content.last().toObject().value(QStringLiteral("text")).toString();
    };

    const QString out = text_of(settings.directory / "out");
    const McpToolResult result =
        call({{QStringLiteral("frames"), QJsonArray::fromStringList(frames.files())},
              {QStringLiteral("folder"), out},
              {QStringLiteral("reference"), text_of(frames.paths[1])},
              {QStringLiteral("model"), QStringLiteral("affine")},
              {QStringLiteral("output"), QStringLiteral("record")}});
    INFO(text(result).toStdString());
    REQUIRE_FALSE(result.error);
    const QJsonObject report = result.structured.toObject();
    CHECK(report.value(QStringLiteral("registered")).toInt() == 4);
    CHECK(QFileInfo(report.value(QStringLiteral("reference")).toString()).fileName() ==
          QStringLiteral("light_1.fits"));
    CHECK(QFileInfo(report.value(QStringLiteral("record")).toString()).fileName() ==
          QStringLiteral("registration.json"));
    const QJsonArray entries = report.value(QStringLiteral("frames")).toArray();
    REQUIRE(entries.size() == 4);
    const QJsonObject turned = entries[2].toObject();
    CHECK(turned.value(QStringLiteral("status")).toString() == QStringLiteral("registered"));
    CHECK(turned.value(QStringLiteral("model")).toString() == QStringLiteral("affine"));
    CHECK(turned.value(QStringLiteral("matrix")).toArray().size() == 3);
    CHECK(turned.value(QStringLiteral("output")).isNull());
    CHECK(std::abs(std::abs(turned.value(QStringLiteral("rotation")).toDouble()) - 178.0) < 0.1);
    CHECK(entries[1].toObject().value(QStringLiteral("reference")).toBool());
    CHECK(text(result).startsWith(QStringLiteral("Registered 4 of 4 frame(s) in ")));
    CHECK(logged(window.log(), QStringLiteral("Assistant tester aligns 4 frame(s) into ")));
    // Only the record was written.
    CHECK(QDir(out).entryList(QDir::Files) == QStringList{QStringLiteral("registration.json")});

    // Refused: an option outside its range, a limit between 0 and 1, an unknown argument, a
    // relative folder, a missing frame.
    const auto refused = [&](QJsonObject arguments, const QString& part) {
        if (!arguments.contains(QStringLiteral("frames"))) {
            arguments.insert(QStringLiteral("frames"), QJsonArray::fromStringList(frames.files()));
        }
        if (!arguments.contains(QStringLiteral("folder"))) {
            arguments.insert(QStringLiteral("folder"), text_of(settings.directory / "never"));
        }
        const McpToolResult answer = call(arguments);
        INFO(text(answer).toStdString());
        CHECK(answer.error);
        CHECK(text(answer).contains(part));
    };
    refused({{QStringLiteral("ringing_limit"), 2.0}}, QStringLiteral("ringing_limit"));
    refused({{QStringLiteral("maximum_elongation"), 0.5}},
            QStringLiteral("0.5 is not allowed (use 0 or a real number from 1 to 10)"));
    refused({{QStringLiteral("colour"), true}}, QStringLiteral("colour"));
    refused({{QStringLiteral("folder"), QStringLiteral("relative")}}, QStringLiteral("absolute"));
    refused({{QStringLiteral("frames"), QJsonArray{text_of(settings.directory / "none.fits")}}},
            QStringLiteral("none.fits"));
    CHECK_FALSE(std::filesystem::exists(settings.directory / "never"));
}

TEST_CASE("Star Alignment publishes file inputs as distinct unsaved windows",
          "[app][star_alignment_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("star_alignment_new_windows"));
    const Frames frames(settings.directory / "frames");
    MainWindow main(pool, settings.settings);
    main.show();
    auto* window = main.open_star_alignment_window();
    REQUIRE(window->add_files({text_of(frames.paths[0]), text_of(frames.paths[1])}) == 2);
    set_choice(*window, "output", "open_images");
    CHECK_FALSE(control(*window, "format")->isEnabled());
    CHECK_FALSE(control(*window, "overwrite")->isEnabled());
    CHECK(window->output_folder().isEmpty());
    QSignalSpy finished(window, &StarAlignmentWindow::run_finished);
    REQUIRE(window->run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    const auto windows = main.image_windows();
    REQUIRE(windows.size() == 2);
    CHECK(windows[0]->session().name() != windows[1]->session().name());
    for (const auto* image : windows) {
        CHECK(image->session().modified());
        CHECK(image->session().file_path().isEmpty());
        CHECK(image->session().name().endsWith(QStringLiteral("_registered")));
    }
}
