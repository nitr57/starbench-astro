// SPDX-License-Identifier: GPL-3.0-or-later

// The Drizzle Integration window and the MCP tool drizzle_frames, with small synthetic star fields
// registered into a record in a folder of the test (star_field_support.h): the record and its
// frames in the list, the options the choices enable and disable, what keeps a run from starting,
// the window opened from the Processes list and the Process menu, a run that writes the result
// and the weight map as the engine makes them and opens the result, with the results in the list
// and the console, Cancel, the options kept for the window opened again and the next start, Keep
// as Icon, and the tool with its report and refusals.

#include "app_test_support.h"
#include "compute_devices.h"
#include "drizzle_window.h"
#include "floating_process_window.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_icon_file.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "star_field_support.h"
#include "test_support.h"
#include "tool_panel.h"

#include "frames/integration_device.h"

#include <starbench/drizzle.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using starbench::Image;
using starbench::app::DrizzleWindow;
using starbench::app::IconMissing;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::MainWindowWorkspace;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 120;
constexpr std::size_t height = 90;

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// Four frames of one star field in folder, dithered by fractions of a pixel and one turned, and
/// their registration record (record only); the last frame is moved away afterwards, so that the
/// record names a file that is not there.
struct RecordedFrames {
    explicit RecordedFrames(const std::filesystem::path& directory, bool with_missing = true)
        : folder(directory) {
        std::filesystem::create_directories(folder);
        const auto stars = starbench::test::star_field(width, height, 60, 7);
        const std::vector<std::array<double, 4>> poses{{0.0, 1.0, 0.0, 0.0},
                                                       {0.5, 1.0, 1.4, -0.6},
                                                       {-0.4, 1.0, -0.7, 1.3},
                                                       {0.2, 1.0, 0.3, 0.45},
                                                       {0.0, 1.0, 2.2, 0.8}};
        std::vector<std::filesystem::path> paths;
        for (std::size_t k = 0; k < poses.size(); ++k) {
            starbench::test::FrameSettings settings;
            settings.width = width;
            settings.height = height;
            settings.seed = static_cast<unsigned>(40 + k);
            settings.fwhm = 2.2;
            settings.transform =
                starbench::test::matrix_transform(starbench::test::similarity_matrix(
                    width, height, poses[k][0], poses[k][1], poses[k][2], poses[k][3]));
            paths.push_back(folder / ("light_" + std::to_string(k) + ".fits"));
            starbench::save_image(starbench::test::render_frame(stars, settings), paths.back());
        }
        starbench::RegistrationOptions options;
        options.reference = paths.front();
        options.matching.distortion = false;
        starbench::RegistrationOutput output;
        output.directory = folder / "registered";
        output.write_images = false;
        output.record = "registration.json";
        const starbench::RegistrationReport report =
            starbench::register_frames(paths, options, output);
        REQUIRE(report.registered == paths.size());
        record = output.directory / output.record;
        if (with_missing) {
            std::filesystem::rename(paths.back(), folder / "moved.fits");
        }
    }

    std::filesystem::path folder;
    std::filesystem::path record;
};

QWidget* control(const DrizzleWindow& window, const char* parameter) {
    auto* widget = window.form().findChild<QWidget*>(QString::fromLatin1(parameter));
    REQUIRE(widget != nullptr);
    return widget;
}

void set_choice(DrizzleWindow& window, const char* parameter, const char* value) {
    auto* combo = window.form().findChild<QComboBox*>(QString::fromLatin1(parameter));
    REQUIRE(combo != nullptr);
    const int index = combo->findData(QString::fromLatin1(value));
    REQUIRE(index >= 0);
    combo->setCurrentIndex(index);
}

void set_value(DrizzleWindow& window, const char* parameter,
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
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           a.samples().size_bytes() == b.samples().size_bytes() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.samples().size_bytes()) == 0;
}

/// Has the device take every row of an integration for the life of the object, however fast the
/// machine finds it.
struct WholeOnDevice {
    WholeOnDevice() { starbench::detail::set_device_integration_share(1.0); }
    ~WholeOnDevice() { starbench::detail::set_device_integration_share(0.0); }
    WholeOnDevice(const WholeOnDevice&) = delete;
    WholeOnDevice& operator=(const WholeOnDevice&) = delete;
};

} // namespace

TEST_CASE("drizzle window: the record, its frames and the options the choices enable",
          "[app][drizzle_window]") {
    TestSettings settings(QStringLiteral("drizzle_window_list"));
    const RecordedFrames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    DrizzleWindow window(pool, log);
    window.resize(1240, 760);
    window.show();

    CHECK_FALSE(window.record().has_value());
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Choose the registration")));
    CHECK(window.run_button()->text() == QStringLiteral("Drizzle"));

    // A file that is no record: the problem is said, the list stays empty.
    const auto bad = settings.directory / "bad.json";
    {
        QFile file(text_of(bad));
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write("{\"not\": 1}");
    }
    CHECK_FALSE(window.set_record(text_of(bad)));
    CHECK(window.table()->rowCount() == 0);
    CHECK(window.message_label()->text().startsWith(QStringLiteral("The record cannot be read")));

    REQUIRE(window.set_record(text_of(frames.record)));
    REQUIRE(window.table()->rowCount() == 5);
    CHECK(window.table()->item(0, DrizzleWindow::frame_column)->text() ==
          QStringLiteral("light_0.fits (reference)"));
    CHECK(window.table()->item(0, DrizzleWindow::result_column)->text() ==
          QStringLiteral("reference"));
    CHECK(window.table()->item(1, DrizzleWindow::result_column)->text() ==
          QStringLiteral("registered"));
    CHECK_FALSE(window.table()->item(1, DrizzleWindow::stars_column)->text().isEmpty());
    CHECK_FALSE(window.table()->item(1, DrizzleWindow::rms_column)->text().isEmpty());
    CHECK(window.table()->item(4, DrizzleWindow::result_column)->text() ==
          QStringLiteral("file missing"));
    CHECK(window.message_label()->text() == QStringLiteral("Choose the output file."));

    // The output file: absolute, FITS or XISF, in a folder that exists, not there already.
    window.set_output_file(QStringLiteral("relative.fits"));
    CHECK(window.message_label()->text().contains(QStringLiteral("absolute path")));
    window.set_output_file(text_of(settings.directory / "drizzled.png"));
    CHECK(window.message_label()->text().contains(QStringLiteral("FITS or XISF")));
    window.set_output_file(text_of(settings.directory / "missing" / "drizzled.fits"));
    CHECK(window.message_label()->text().contains(QStringLiteral("does not exist")));
    const QString output = text_of(settings.directory / "drizzled.xisf");
    window.set_output_file(output);
    CHECK(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().isEmpty());
    CHECK(window.weight_map_file() ==
          QDir::cleanPath(text_of(settings.directory / "drizzled_weights.xisf")));
    CHECK(window.weight_map_field()->placeholderText().endsWith(
        QStringLiteral("drizzled_weights.xisf")));
    window.weight_map_field()->setText(output);
    CHECK(window.message_label()->text() ==
          QStringLiteral("The weight map and the output must be different files."));
    window.weight_map_field()->clear();
    // A file that exists, seen at the next change.
    starbench::save_image(Image(4, 4, 1), starbench::app::to_path(output));
    set_value(window, "overwrite", true);
    CHECK(window.run_button()->isEnabled());
    set_value(window, "overwrite", false);
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().contains(QStringLiteral("exists already")));
    std::filesystem::remove(starbench::app::to_path(output));
    window.keyword_field()->setText(QStringLiteral("X"));
    CHECK(window.run_button()->isEnabled());
    window.keyword_field()->clear();

    // The defaults are the engine's.
    const starbench::DrizzleOptions defaults = window.options();
    const starbench::DrizzleOptions engine;
    CHECK(defaults.scale == engine.scale);
    CHECK(defaults.drop_shrink == engine.drop_shrink);
    CHECK(defaults.kernel == engine.kernel);
    CHECK(defaults.rejection_tolerance == engine.rejection_tolerance);
    CHECK(defaults.grow_rejection == engine.grow_rejection);
    CHECK(defaults.weight_map);
    CHECK(defaults.integration.rejection == engine.integration.rejection);
    CHECK(defaults.integration.weighting == engine.integration.weighting);
    CHECK(defaults.integration.sigma_low == engine.integration.sigma_low);
    CHECK(defaults.integration.sigma_high == engine.integration.sigma_high);
    CHECK_FALSE(defaults.integration.reference_highest_weight);

    // The tolerance and growing only with a rejection; the weight-map file only with the map;
    // the keyword only with weights from a keyword, and then it is needed.
    CHECK(control(window, "rejection_tolerance")->isEnabled());
    set_choice(window, "rejection", "none");
    CHECK_FALSE(control(window, "rejection_tolerance")->isEnabled());
    CHECK_FALSE(control(window, "grow_rejection")->isEnabled());
    set_choice(window, "rejection", "sigma_clipping");
    CHECK(control(window, "grow_rejection")->isEnabled());
    CHECK(window.weight_map_field()->isEnabled());
    set_value(window, "weight_map", false);
    CHECK_FALSE(window.weight_map_field()->isEnabled());
    CHECK_FALSE(window.options().weight_map);
    CHECK_FALSE(window.keyword_field()->isEnabled());
    set_choice(window, "weights", "keyword");
    CHECK(window.keyword_field()->isEnabled());
    CHECK_FALSE(window.run_button()->isEnabled());
    window.keyword_field()->setText(QStringLiteral("wgt"));
    CHECK(window.run_button()->isEnabled());
    CHECK(window.options().integration.weight_keyword == "WGT");
    set_value(window, "scale", 1.5);
    set_choice(window, "kernel", "gaussian");
    set_choice(window, "reference", "best");
    CHECK(window.options().scale == 1.5);
    CHECK(window.options().kernel == starbench::DrizzleKernel::gaussian);
    CHECK(window.options().integration.reference_highest_weight);

    // No frame used.
    for (int row = 0; row < 5; ++row) {
        window.set_used(row, false);
    }
    CHECK(window.message_label()->text() ==
          QStringLiteral("No frame is used: tick the frames to drizzle."));
    window.set_used(2, true);
    CHECK(window.run_button()->isEnabled());
}

TEST_CASE("drizzle window: opened from the Processes list, a run writes the result and the "
          "weight map and opens the result",
          "[app][drizzle_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("drizzle_window_run"));
    const RecordedFrames frames(settings.directory / "frames");
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    // A command of the group Preprocessing, after Integration.
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("drizzle_integration");
    REQUIRE(entry);
    CHECK(entry.process() == nullptr);
    CHECK(entry.label() == QStringLiteral("Drizzle Integration"));
    REQUIRE(main.tool_panel().listed().size() > 8);
    CHECK(main.tool_panel().listed()[7] == starbench::app::find_entry("integration"));
    CHECK(main.tool_panel().listed()[8] == entry);
    QAction* menu_entry =
        main.process_menu()->findChild<QAction*>(QStringLiteral("drizzle_integration"));
    REQUIRE(menu_entry != nullptr);
    CHECK(menu_entry->text() == QStringLiteral("Drizzle Integration"));
    menu_entry->trigger();
    DrizzleWindow* window = main.drizzle_window();
    REQUIRE(window != nullptr);
    CHECK(main.floating_window_of(window) != nullptr);
    for (const char* part : {"pin", "preview", "apply", "reset"}) {
        CHECK(window->findChild<QWidget*>(QString::fromLatin1(part)) == nullptr);
    }

    REQUIRE(window->set_record(text_of(frames.record)));
    const auto output = settings.directory / "drizzled.fits";
    window->set_output_file(text_of(output));
    set_value(*window, "scale", 1.5);
    const std::size_t images = main.image_windows().size();
    QSignalSpy finished(window, &DrizzleWindow::run_finished);
    QTest::mouseClick(window->run_button(), Qt::LeftButton);
    CHECK(window->running());
    CHECK(window->cancel_button()->isVisible());
    CHECK_FALSE(window->run_button()->isVisible());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    REQUIRE(window->report().has_value());
    const starbench::DrizzleReport& report = *window->report();
    CHECK(report.included == 4);
    CHECK(report.first_pass);
    CHECK(report.width == 180);
    CHECK(report.height == 135);
    CHECK(window->table()->item(0, DrizzleWindow::result_column)->text() ==
          QStringLiteral("drizzled"));
    CHECK_FALSE(window->table()->item(1, DrizzleWindow::weight_column)->text().isEmpty());
    CHECK(window->table()
              ->item(1, DrizzleWindow::rejected_column)
              ->text()
              .endsWith(QStringLiteral(" %")));
    CHECK(window->table()->item(4, DrizzleWindow::result_column)->text() ==
          QStringLiteral("left out"));
    CHECK(window->table()
              ->item(4, DrizzleWindow::result_column)
              ->toolTip()
              .contains(QStringLiteral("not there")));
    CHECK(
        window->message_label()->text().startsWith(QStringLiteral("Drizzled 4 of 5 frame(s) in ")));
    CHECK(logged(main.log(), QStringLiteral("Drizzled 4 of 5 frame(s)")));
    CHECK(logged(main.log(), QStringLiteral("light_4.fits: left out")));
    CHECK(logged(main.log(), QStringLiteral("Output pixels no drop reached")));

    // The files, as the engine makes them; the result is opened.
    const auto weights = settings.directory / "drizzled_weights.fits";
    REQUIRE(std::filesystem::exists(output));
    REQUIRE(std::filesystem::exists(weights));
    const starbench::Drizzle expected = starbench::drizzle_frames(frames.record, window->options());
    CHECK(same_samples(starbench::load_image(output), expected.image));
    REQUIRE(expected.weight_map.has_value());
    CHECK(same_samples(starbench::load_image(weights), *expected.weight_map));
    REQUIRE(wait_until([&] { return main.image_windows().size() == images + 1; }));

    // The file exists now: the next run waits for Replace files; the line keeps what the run
    // did, the button says why.
    CHECK_FALSE(window->run_button()->isEnabled());
    CHECK(window->run_button()->toolTip().contains(QStringLiteral("exists already")));
    CHECK(window->message_label()->text().startsWith(QStringLiteral("Drizzled")));
    set_value(*window, "overwrite", true);
    set_value(*window, "open_result", false);
    set_value(*window, "weight_map", false);
    window->set_used(1, false);
    REQUIRE(window->run());
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    REQUIRE(window->report().has_value());
    CHECK(window->report()->included == 3);
    CHECK(window->report()->frames.size() == 4);
    CHECK(window->table()->item(1, DrizzleWindow::result_column)->text() ==
          QStringLiteral("registered"));
    CHECK(main.image_windows().size() == images + 1);
}

TEST_CASE("drizzle window: a run and the tool follow the Device menu, with the CPU's result",
          "[app][mcp][drizzle_window][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const WholeOnDevice whole;
    const starbench::test::ValidationMessages messages;
    {
        QThreadPool pool;
        TestSettings settings(QStringLiteral("drizzle_window_device"));
        const RecordedFrames frames(settings.directory / "frames", false);
        MainWindow main(pool, settings.settings, messages.options());
        main.show();
        DrizzleWindow* window = main.open_drizzle_window();
        REQUIRE(window != nullptr);
        REQUIRE(window->set_record(text_of(frames.record)));
        set_value(*window, "scale", 1.5);
        set_value(*window, "open_result", false);
        const starbench::Drizzle expected =
            starbench::drizzle_frames(frames.record, window->options());
        const auto& info = main.devices().devices().devices[index];
        QSignalSpy finished(window, &DrizzleWindow::run_finished);

        // The device chosen when the run starts.
        const auto output = settings.directory / "device.fits";
        window->set_output_file(text_of(output));
        main.devices().choose(index);
        REQUIRE(window->run());
        main.devices().choose(std::nullopt);
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
        REQUIRE(window->report().has_value());
        CHECK(same_samples(starbench::load_image(output), expected.image));
        CHECK(window->report()->rejected_high == expected.report.rejected_high);
        if (info.float64) {
            CHECK(window->report()->device == info.name);
            CHECK(window->report()->device_rows > 0);
            CHECK(logged(main.log(),
                         QStringLiteral("First result: Rejected and combined on the GPU device ") +
                             QString::fromStdString(info.name)));
        } else {
            CHECK(window->report()->device.empty());
            CHECK(logged(main.log(), QStringLiteral("64-bit floating point")));
        }

        // Without rejection there is no first result, and nothing is said of a device.
        main.devices().choose(index);
        auto parameters = window->form().parameters();
        parameters.set("rejection", starbench::ParameterValue(std::string("none")));
        window->form().set_parameters(parameters);
        window->set_output_file(text_of(settings.directory / "plain.fits"));
        REQUIRE(window->run());
        REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
        CHECK(window->report()->device.empty());
        CHECK(window->report()->device_note.empty());

        // The tool on the same device.
        MainWindowWorkspace workspace(main, pool);
        McpTools tools(workspace);
        std::optional<McpToolResult> answer;
        const auto by_tool = settings.directory / "tool.fits";
        tools.call(QStringLiteral("drizzle_frames"),
                   {{QStringLiteral("record"), text_of(frames.record)},
                    {QStringLiteral("output"), text_of(by_tool)},
                    {QStringLiteral("scale"), 1.5}},
                   McpClient{QStringLiteral("tester"), QStringLiteral("1.0"),
                             QStringLiteral("2026-07-28")},
                   [&answer](McpToolResult value) { answer = std::move(value); });
        REQUIRE(wait_until([&] { return answer.has_value(); }, std::chrono::seconds(120)));
        REQUIRE_FALSE(answer->error);
        const QJsonObject report = answer->structured.toObject();
        CHECK(same_samples(starbench::load_image(by_tool), expected.image));
        CHECK(report.value(QStringLiteral("device")).toString() ==
              (info.float64 ? QString::fromStdString(info.name) : QString()));
        CHECK((report.value(QStringLiteral("device_rows")).toInt() > 0) == info.float64);
        CHECK(report.value(QStringLiteral("device_note")).toString().isEmpty() == info.float64);
    }
    messages.check_none();
}

TEST_CASE("drizzle window: neither the output nor the weight map may be the record or a frame",
          "[app][mcp][drizzle_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("drizzle_window_inputs"));
    const RecordedFrames frames(settings.directory / "frames");
    MainWindow main(pool, settings.settings);
    main.show();
    MainWindowWorkspace workspace(main, pool);
    McpTools tools(workspace);
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto light = frames.folder / "light_1.fits";
    const std::string before = starbench::test::read_file(light);
    // A record may have any name, that of an image too.
    const auto record = settings.directory / "record.fits";
    std::filesystem::copy_file(frames.record, record);
    const std::string record_before = starbench::test::read_file(record);
    // The folder of the frames under another name.
    const auto link = settings.directory / "link";
    std::filesystem::create_directory_symlink(frames.folder, link);
    const auto free = settings.directory / "drizzled.fits";

    Log log;
    DrizzleWindow window(pool, log);
    window.show();
    REQUIRE(window.set_record(text_of(record)));
    set_value(window, "overwrite", true);
    window.set_output_file(text_of(free));
    REQUIRE(window.run_button()->isEnabled());
    // A frame that is not used is still a frame.
    window.set_used(1, false);

    struct Case {
        std::filesystem::path file;
        const char* reason;
    };
    for (const Case& given :
         {Case{light, "is one of the frames"},
          Case{frames.folder / ".." / "frames" / "light_1.fits", "is one of the frames"},
          Case{link / "light_1.fits", "is one of the frames"},
          Case{record, "is the registration record"}}) {
        for (const bool map : {false, true}) {
            CAPTURE(given.file.string(), map);
            const QString output = text_of(map ? free : given.file);
            const QString weights =
                map ? text_of(given.file) : text_of(settings.directory / "map.fits");
            window.set_output_file(output);
            window.weight_map_field()->setText(weights);
            CHECK_FALSE(window.run_button()->isEnabled());
            const QString shown = window.message_label()->text();
            INFO(shown.toStdString());
            CHECK(shown.contains(QString::fromLatin1(given.reason)));

            auto result = std::make_shared<std::optional<McpToolResult>>();
            tools.call(QStringLiteral("drizzle_frames"),
                       {{QStringLiteral("record"), text_of(record)},
                        {QStringLiteral("output"), output},
                        {QStringLiteral("weight_map_file"), weights},
                        {QStringLiteral("overwrite"), true}},
                       client, [result](McpToolResult value) { *result = value; });
            REQUIRE(wait_until([&] { return result->has_value(); }, std::chrono::seconds(120)));
            CHECK((*result)->error);
            const QString answer =
                (*result)->content.last().toObject().value(QStringLiteral("text")).toString();
            INFO(answer.toStdString());
            CHECK(answer.startsWith(map ? QStringLiteral("weight_map_file: ")
                                        : QStringLiteral("output: ")));
            CHECK(answer.contains(QString::fromLatin1(given.reason)));
            // Nothing was replaced: compared without printing the file.
            REQUIRE((starbench::test::read_file(light) == before));
            REQUIRE((starbench::test::read_file(record) == record_before));
        }
    }

    // Another file that exists is replaced as before.
    starbench::save_image(Image(4, 4, 1), free);
    window.set_output_file(text_of(free));
    window.weight_map_field()->clear();
    CHECK(window.run_button()->isEnabled());
}

TEST_CASE("drizzle window: Cancel stops the drizzle and writes nothing", "[app][drizzle_window]") {
    TestSettings settings(QStringLiteral("drizzle_window_cancel"));
    const RecordedFrames frames(settings.directory / "frames", false);
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    DrizzleWindow window(pool, log);
    window.show();
    REQUIRE(window.set_record(text_of(frames.record)));
    const auto output = settings.directory / "drizzled.fits";
    window.set_output_file(text_of(output));
    QSignalSpy finished(&window, &DrizzleWindow::run_finished);

    // The only thread of the pool is held, so the work waits; it is cancelled before it starts.
    QSemaphore gate;
    pool.start([&gate] { gate.acquire(); });
    REQUIRE(window.run());
    // Closing its frame meanwhile asks first, and Escape keeps the run.
    CHECK(starbench::app::test::asked_on_closing(window) ==
          QStringList{QStringLiteral("Drizzle Integration is running. Cancel the run?")});
    CHECK(window.running());
    CHECK_FALSE(window.record_button()->isEnabled());
    CHECK_FALSE(window.form().isEnabled());
    QTest::mouseClick(window.cancel_button(), Qt::LeftButton);
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Cancelling")));
    gate.release();
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK_FALSE(window.report().has_value());
    CHECK(window.message_label()->text() ==
          QStringLiteral("The drizzle was cancelled; no file was written."));
    CHECK(logged(log, QStringLiteral("The drizzle was cancelled")));
    CHECK(window.run_button()->isEnabled());
    CHECK_FALSE(std::filesystem::exists(output));
    CHECK_FALSE(std::filesystem::exists(settings.directory / "drizzled_weights.fits"));
}

TEST_CASE("drizzle window: the options are kept, and kept as an icon",
          "[app][drizzle_window][process_icons]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("drizzle_window_kept"));
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("drizzle_integration");
    const starbench::ParameterSet defaults(starbench::app::drizzle_declaration());
    starbench::ParameterSet chosen = defaults;
    {
        MainWindow main(pool, settings.settings);
        main.show();
        main.open_entry(entry);
        DrizzleWindow* window = main.drizzle_window();
        REQUIRE(window != nullptr);
        CHECK(window->form().parameters() == defaults);
        set_value(*window, "scale", 2.5);
        set_value(*window, "drop_shrink", 0.6);
        set_choice(*window, "rejection", "none");
        set_choice(*window, "weights", "keyword");
        window->keyword_field()->setText(QStringLiteral("WEIGHT"));
        chosen = window->form().parameters();
        CHECK(chosen != defaults);

        // Keep as Icon keeps the options and the keyword.
        REQUIRE(window->keep_button() != nullptr);
        window->keep_button()->click();
        REQUIRE(main.process_icons().icons().size() == 1);
        const starbench::app::ProcessIcon kept =
            main.process_icons().icons().entries().front().icon;
        CHECK(kept.command == starbench::app::find_icon_command("drizzle_integration"));
        CHECK(kept.name == QStringLiteral("Drizzle Integration"));
        CHECK(kept.parameters == chosen);
        CHECK(kept.fields.at(QStringLiteral("weight_keyword")) == QStringLiteral("WEIGHT"));
        // Loaded onto the window with other settings, the icon's come back.
        window->form().set_parameters(defaults);
        window->keyword_field()->setText(QStringLiteral("X"));
        IconMissing missing;
        REQUIRE(window->load_icon(kept, missing));
        CHECK(window->form().parameters() == chosen);
        CHECK(window->keyword_field()->text() == QStringLiteral("WEIGHT"));
        CHECK_FALSE(control(*window, "rejection_tolerance")->isEnabled());
    }
    {
        // The next start.
        MainWindow main(pool, settings.settings);
        main.show();
        main.open_entry(entry);
        DrizzleWindow* window = main.drizzle_window();
        REQUIRE(window != nullptr);
        CHECK(window->form().parameters() == chosen);
        CHECK(window->keyword_field()->text() == QStringLiteral("WEIGHT"));
        CHECK(window->record_path().isEmpty());
        CHECK(window->output_file().isEmpty());
    }
    Log log;
    DrizzleWindow plain(pool, log);
    CHECK(plain.form().parameters() == defaults);
    CHECK(plain.keyword_field()->text().isEmpty());
}

TEST_CASE("drizzle tool: drizzle_frames writes the result and reports each frame",
          "[app][mcp][drizzle_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("drizzle_tool"));
    const RecordedFrames frames(settings.directory / "frames");
    MainWindow window(pool, settings.settings);
    window.show();
    MainWindowWorkspace workspace(window, pool);
    McpTools tools(workspace);
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(QStringLiteral("drizzle_frames"), arguments, client,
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
    QDir().mkpath(out);
    const QString output = QDir(out).filePath(QStringLiteral("drizzled.fits"));
    const QString map = QDir(out).filePath(QStringLiteral("map.fits"));
    const McpToolResult result = call({{QStringLiteral("record"), text_of(frames.record)},
                                       {QStringLiteral("output"), output},
                                       {QStringLiteral("weight_map_file"), map},
                                       {QStringLiteral("scale"), 1.0},
                                       {QStringLiteral("kernel"), QStringLiteral("point")},
                                       {QStringLiteral("rejection"), QStringLiteral("none")}});
    INFO(text(result).toStdString());
    REQUIRE_FALSE(result.error);
    const QJsonObject report = result.structured.toObject();
    CHECK(report.value(QStringLiteral("included")).toInt() == 4);
    CHECK(report.value(QStringLiteral("width")).toInt() == static_cast<int>(width));
    CHECK(report.value(QStringLiteral("channels")).toInt() == 1);
    CHECK_FALSE(report.value(QStringLiteral("rejection_applied")).toBool());
    CHECK(report.value(QStringLiteral("rejection_fwhm")).isNull());
    CHECK(report.value(QStringLiteral("empty_share")).toArray().size() == 1);
    const QJsonArray entries = report.value(QStringLiteral("frames")).toArray();
    REQUIRE(entries.size() == 5);
    CHECK(entries[0].toObject().value(QStringLiteral("reference")).toBool());
    CHECK(entries[1].toObject().value(QStringLiteral("weight")).toArray().size() == 1);
    CHECK_FALSE(entries[4].toObject().value(QStringLiteral("included")).toBool());
    CHECK(entries[4]
              .toObject()
              .value(QStringLiteral("reason"))
              .toString()
              .contains(QStringLiteral("not there")));
    CHECK(text(result).startsWith(QStringLiteral("Drizzled 4 of 5 frame(s) in ")));
    CHECK(logged(window.log(), QStringLiteral("Assistant tester drizzles 5 frame(s) into ")));

    CHECK(QDir(out).entryList(QDir::Files) ==
          (QStringList{QStringLiteral("drizzled.fits"), QStringLiteral("map.fits")}));
    // Nothing was opened.
    CHECK(window.image_windows().empty());

    // The gain and read noise of the sensor model, in the result and the log.
    const McpToolResult modelled =
        call({{QStringLiteral("record"), text_of(frames.record)},
              {QStringLiteral("output"), QDir(out).filePath(QStringLiteral("modelled.fits"))},
              {QStringLiteral("weight_map"), false},
              {QStringLiteral("scale"), 1.0},
              {QStringLiteral("rejection"), QStringLiteral("sensor_noise_clipping")},
              {QStringLiteral("sensor_gain"), 0.5},
              {QStringLiteral("sensor_read_noise"), 3.0}});
    INFO(text(modelled).toStdString());
    REQUIRE_FALSE(modelled.error);
    const QJsonObject sensor = modelled.structured.toObject();
    CHECK(sensor.value(QStringLiteral("rejection")) == QStringLiteral("sensor_noise_clipping"));
    CHECK(sensor.value(QStringLiteral("rejection_applied")).toBool());
    CHECK(sensor.value(QStringLiteral("sensor_gain")).toDouble() == 0.5);
    CHECK(sensor.value(QStringLiteral("sensor_gain_from_header")) == QJsonValue(false));
    CHECK(sensor.value(QStringLiteral("sensor_read_noise")).toDouble() == 3.0);
    CHECK(logged(window.log(), QStringLiteral("First result: Sensor noise model: gain 0.5 ")));

    // Refused: an option outside its range, the window's own option, an unknown argument, a
    // relative output, an existing output, a missing record, weights by keyword without one.
    const auto refused = [&](QJsonObject arguments, const QString& part) {
        if (!arguments.contains(QStringLiteral("record"))) {
            arguments.insert(QStringLiteral("record"), text_of(frames.record));
        }
        if (!arguments.contains(QStringLiteral("output"))) {
            arguments.insert(QStringLiteral("output"),
                             QDir(out).filePath(QStringLiteral("x.fits")));
        }
        const McpToolResult answer = call(arguments);
        INFO(text(answer).toStdString());
        CHECK(answer.error);
        CHECK(text(answer).contains(part));
    };
    refused({{QStringLiteral("scale"), 4.5}}, QStringLiteral("scale"));
    refused({{QStringLiteral("open_result"), true}}, QStringLiteral("open_result"));
    refused({{QStringLiteral("colour"), true}}, QStringLiteral("colour"));
    refused({{QStringLiteral("output"), QStringLiteral("relative.fits")}},
            QStringLiteral("absolute"));
    refused({{QStringLiteral("output"), output}}, QStringLiteral("exists already"));
    refused({{QStringLiteral("record"), text_of(settings.directory / "none.json")}},
            QStringLiteral("none.json"));
    refused({{QStringLiteral("weights"), QStringLiteral("keyword")}},
            QStringLiteral("weight_keyword"));
    CHECK_FALSE(QFileInfo::exists(QDir(out).filePath(QStringLiteral("x.fits"))));
}

TEST_CASE("drizzle window: an icon keeps the record, the frames used and the files",
          "[app][drizzle_window][process_icons]") {
    TestSettings settings(QStringLiteral("drizzle_window_icon_files"));
    const RecordedFrames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    DrizzleWindow window(pool, log);
    REQUIRE(window.set_record(text_of(frames.record)));
    REQUIRE(window.table()->rowCount() == 5);
    window.set_used(1, false);
    window.set_used(3, false);
    const QString output = text_of(settings.directory / "drizzled.xisf");
    const QString map = text_of(settings.directory / "weights.xisf");
    window.set_output_file(output);
    window.weight_map_field()->setText(map);
    const starbench::app::ProcessIcon icon = window.icon();
    CHECK(icon.paths.at(QStringLiteral("record")) == window.record_path());
    CHECK(icon.paths.at(QStringLiteral("output_file")) == QDir::cleanPath(output));
    CHECK(icon.paths.at(QStringLiteral("weight_map_file")) == QDir::cleanPath(map));
    REQUIRE(icon.lists.at(QStringLiteral("frames")).size() == 5);

    // Saved to a file and read again, then opened in an empty window: the record with its
    // frames, each used as it was, and the files; the frame of the record that is not there
    // stays in the list, marked, and is reported.
    const auto reading =
        starbench::app::read_process_icons(starbench::app::write_process_icons({&icon, 1}));
    REQUIRE(reading.icons.size() == 1);
    CHECK(reading.icons.front().lists == icon.lists);
    CHECK(reading.icons.front().paths == icon.paths);
    DrizzleWindow other(pool, log);
    IconMissing missing;
    REQUIRE(other.load_icon(reading.icons.front(), missing));
    CHECK(other.record_path() == window.record_path());
    REQUIRE(other.table()->rowCount() == 5);
    for (int row = 0; row < 5; ++row) {
        CAPTURE(row);
        CHECK(other.used(row) == window.used(row));
    }
    CHECK_FALSE(other.used(1));
    CHECK(other.output_file() == window.output_file());
    CHECK(other.weight_map_file() == window.weight_map_file());
    CHECK(missing.fields.isEmpty());
    CHECK(missing.left_out.isEmpty());
    REQUIRE(missing.marked.size() == 1);
    CHECK(missing.marked.front().startsWith(QStringLiteral("Frames: ")));
    CHECK(missing.marked.front().endsWith(QStringLiteral("light_4.fits")));
    CHECK(other.table()->item(4, DrizzleWindow::result_column)->text() ==
          QStringLiteral("file missing"));

    // An icon of the earlier form, without files, leaves the window's record and files.
    starbench::app::ProcessIcon earlier = icon;
    earlier.lists.clear();
    earlier.paths.clear();
    other.set_used(0, false);
    missing = IconMissing{};
    REQUIRE(other.load_icon(earlier, missing));
    CHECK(missing.empty());
    CHECK(other.record_path() == window.record_path());
    CHECK_FALSE(other.used(0));
    CHECK(other.output_file() == window.output_file());

    // A record that is not there any more stays in its field and is reported.
    std::filesystem::remove(frames.record);
    DrizzleWindow third(pool, log);
    missing = IconMissing{};
    REQUIRE(third.load_icon(icon, missing));
    REQUIRE(missing.fields.size() == 1);
    CHECK(missing.fields.front().startsWith(QStringLiteral("Registration record: ")));
    CHECK(third.record_path() == window.record_path());
    CHECK(third.table()->rowCount() == 0);
    CHECK(third.output_file() == window.output_file());
}
