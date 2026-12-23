// SPDX-License-Identifier: GPL-3.0-or-later

// The Local Normalisation window with small synthetic star fields in a folder of the test: the
// window opened from the Processes list between Star Alignment and Integration, a run that writes
// the data files and shows each frame's results in the list and the console, what keeps a run
// from starting, Set as Reference, Cancel, the options kept for the window opened again, its
// process icon; the Integration window reading the data; and the MCP tools normalise_frames and
// integrate_frames with local normalisation.

#include "app_test_support.h"
#include "compute_devices.h"
#include "floating_process_window.h"
#include "image_session.h"
#include "image_window.h"
#include "integration_window.h"
#include "local_normalisation_window.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "test_support.h"
#include "tool_panel.h"

#include "frames/integration_device.h"

#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/local_normalisation.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

using starbench::Image;
using starbench::app::IconMissing;
using starbench::app::IntegrationWindow;
using starbench::app::LocalNormalisationWindow;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 160;
constexpr std::size_t height = 128;
constexpr int frame_count = 4;

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// Frames of one field of 140 stars (FWHM 3 pixels) with brightness 1 + 0.05 k and a sky that
/// tilts more from frame to frame, in folder.
std::vector<std::filesystem::path> write_frames(const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder);
    std::mt19937 random(5);
    std::uniform_real_distribution<double> across(8.0, static_cast<double>(width) - 8.0);
    std::uniform_real_distribution<double> down(8.0, static_cast<double>(height) - 8.0);
    std::uniform_real_distribution<double> flux(0.4, 4.0);
    struct Star {
        double x, y, flux;
    };
    std::vector<Star> stars;
    for (int i = 0; i < 140; ++i) {
        stars.push_back({across(random), down(random), flux(random)});
    }
    const double sigma = 3.0 / 2.3548;
    std::vector<std::filesystem::path> paths;
    for (int k = 0; k < frame_count; ++k) {
        std::normal_distribution<double> noise(0.0, 0.001);
        Image image(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double dx = static_cast<double>(x) - static_cast<double>(y);
                image.at(x, y) =
                    static_cast<float>(0.05 + 0.01 * k + 0.00002 * k * dx + noise(random));
            }
        }
        for (const Star& star : stars) {
            for (int dy = -7; dy <= 7; ++dy) {
                for (int dx = -7; dx <= 7; ++dx) {
                    const auto x = static_cast<std::size_t>(static_cast<int>(star.x) + dx);
                    const auto y = static_cast<std::size_t>(static_cast<int>(star.y) + dy);
                    const double rx = static_cast<double>(x) + 0.5 - star.x;
                    const double ry = static_cast<double>(y) + 0.5 - star.y;
                    image.at(x, y) +=
                        static_cast<float>((1.0 + 0.05 * k) * 0.02 * star.flux *
                                           std::exp(-(rx * rx + ry * ry) / (2.0 * sigma * sigma)));
                }
            }
        }
        paths.push_back(folder / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(image, paths.back());
    }
    return paths;
}

void set_choice(LocalNormalisationWindow& window, const char* parameter, const char* value) {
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

QStringList texts_of(const std::vector<std::filesystem::path>& paths) {
    QStringList files;
    for (const auto& path : paths) {
        files << text_of(path);
    }
    return files;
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

TEST_CASE("local normalisation window: opened from the Processes list, a run writes the data "
          "files and Integration reads them",
          "[app][local_normalisation_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("local_normalisation_window_run"));
    const auto paths = write_frames(settings.directory / "frames");
    const std::filesystem::path out = settings.directory / "normalisation";
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    // Between Star Alignment and Integration in the group Preprocessing.
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("local_normalisation");
    REQUIRE(entry);
    CHECK(entry.process() == nullptr);
    CHECK(entry.label() == QStringLiteral("Local Normalisation"));
    REQUIRE(main.tool_panel().listed().size() > 7);
    CHECK(main.tool_panel().listed()[5] == starbench::app::find_entry("star_alignment"));
    CHECK(main.tool_panel().listed()[6] == entry);
    CHECK(main.tool_panel().listed()[7] == starbench::app::find_entry("integration"));
    main.tool_panel().search_field()->setText(QStringLiteral("normalis"));
    REQUIRE(std::find(main.tool_panel().listed().begin(), main.tool_panel().listed().end(),
                      entry) != main.tool_panel().listed().end());
    main.tool_panel().search_field()->clear();
    QAction* menu_entry =
        main.process_menu()->findChild<QAction*>(QStringLiteral("local_normalisation"));
    REQUIRE(menu_entry != nullptr);
    menu_entry->trigger();
    LocalNormalisationWindow* window = main.local_normalisation_window();
    REQUIRE(window != nullptr);
    CHECK(main.sub_window_of(window) == nullptr);
    REQUIRE(main.floating_window_of(window) != nullptr);
    for (const char* part : {"pin", "preview", "apply", "reset"}) {
        CHECK(window->findChild<QWidget*>(QString::fromLatin1(part)) == nullptr);
    }
    CHECK(window->run_button()->text() == QStringLiteral("Normalise"));

    // What keeps it from running, one after the other.
    CHECK_FALSE(window->run_button()->isEnabled());
    CHECK(window->message_label()->text().startsWith(QStringLiteral("Add the registered")));
    REQUIRE(window->add_files(texts_of(paths)) == frame_count);
    CHECK(window->message_label()->text().contains(QStringLiteral("output folder")));
    window->set_output_folder(text_of(out));
    CHECK(window->run_button()->isEnabled());
    // The reference file is used with a reference from a file only; Set as Reference takes a
    // frame as that file.
    CHECK_FALSE(window->reference_field()->isEnabled());
    set_choice(*window, "reference", "file");
    CHECK(window->reference_field()->isEnabled());
    CHECK_FALSE(window->run_button()->isEnabled());
    window->table()->selectRow(0);
    QTest::mouseClick(window->reference_button(), Qt::LeftButton);
    CHECK(window->form().parameters().choice("reference") == "file");
    CHECK(QDir::fromNativeSeparators(window->reference_field()->text()) == text_of(paths[0]));
    CHECK(window->run_button()->isEnabled());
    set_choice(*window, "scale", "64");
    starbench::ParameterSet parameters = window->form().parameters();
    parameters.set("least_stars", std::int64_t{5});
    window->form().set_parameters(parameters);
    CHECK(window->options().scale == 64.0);
    CHECK(window->options().reference_file == paths[0]);

    QSignalSpy finished(window, &LocalNormalisationWindow::run_finished);
    QTest::mouseClick(window->run_button(), Qt::LeftButton);
    CHECK(window->running());
    CHECK(window->progress_bar()->isVisible());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    REQUIRE(window->report().has_value());
    const starbench::LocalNormalisationReport& report = *window->report();
    INFO(window->message_label()->text().toStdString());
    CHECK(report.normalised == static_cast<std::size_t>(frame_count));
    for (int k = 0; k < frame_count; ++k) {
        CAPTURE(k);
        CHECK(std::filesystem::exists(out / ("light_" + std::to_string(k) + ".sbnorm")));
        CHECK(window->table()->item(k, LocalNormalisationWindow::status_column)->text() ==
              QStringLiteral("normalised"));
        CHECK_FALSE(
            window->table()->item(k, LocalNormalisationWindow::scale_column)->text().isEmpty());
    }
    const double third = report.frames[3].brightness[0];
    CHECK(std::abs(third - 1.0 / 1.15) < 0.02);
    CHECK(window->message_label()->text().startsWith(
        QStringLiteral("Normalised 4 of 4 frame(s) locally")));
    CHECK(logged(main.log(), QStringLiteral("light_2.fits: star signal")));

    // The Integration window reads the data from the folder.
    main.open_entry(starbench::app::find_entry("integration"));
    IntegrationWindow* integration = main.integration_window();
    REQUIRE(integration != nullptr);
    integration->add_files(texts_of(paths));
    auto* data = integration->form().findChild<QComboBox*>(QStringLiteral("local_normalisation"));
    REQUIRE(data != nullptr);
    CHECK_FALSE(integration->local_folder_field()->isEnabled());
    data->setCurrentIndex(data->findData(QStringLiteral("folder")));
    CHECK(integration->local_folder_field()->isEnabled());
    CHECK_FALSE(integration->run_button()->isEnabled());
    integration->local_folder_field()->setText(text_of(out));
    CHECK(integration->run_button()->isEnabled());
    QSignalSpy integrated(integration, &IntegrationWindow::run_finished);
    REQUIRE(integration->run());
    REQUIRE(wait_until([&] { return integrated.count() == 1; }));
    REQUIRE(integration->report().has_value());
    CHECK(integration->report()->local_output);
    CHECK(integration->report()->local_rejection);
    CHECK(
        logged(main.log(), QStringLiteral("Normalised locally for the rejection and the result")));
    // The same as the engine's integration with the data.
    starbench::IntegrationOptions options = integration->options();
    options.local_normalisation = starbench::find_local_normalisation(paths, out);
    const starbench::Integration expected = starbench::integrate_frames(paths, options);
    const Image& result = *main.image_windows().front()->session().image();
    CHECK(std::memcmp(result.samples().data(), expected.image.samples().data(),
                      result.samples().size_bytes()) == 0);
}

TEST_CASE("local normalisation window: a run follows the Device menu, with the CPU's data",
          "[app][local_normalisation_window][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const WholeOnDevice whole;
    const starbench::test::ValidationMessages messages;
    {
        QThreadPool pool;
        TestSettings settings(QStringLiteral("local_normalisation_window_device"));
        const auto paths = write_frames(settings.directory / "frames");
        MainWindow main(pool, settings.settings, messages.options());
        main.show();
        LocalNormalisationWindow* window = main.open_local_normalisation_window();
        REQUIRE(window != nullptr);
        REQUIRE(window->add_files(texts_of(paths)) == frame_count);
        set_choice(*window, "scale", "64");
        starbench::ParameterSet parameters = window->form().parameters();
        parameters.set("least_stars", std::int64_t{5});
        window->form().set_parameters(parameters);
        REQUIRE(parameters.choice("reference") == "best_frames");
        const auto& info = main.devices().devices().devices[index];
        QSignalSpy finished(window, &LocalNormalisationWindow::run_finished);
        const auto run_into = [&](const char* name) {
            const auto out = settings.directory / name;
            window->set_output_folder(text_of(out));
            const auto runs = finished.count();
            REQUIRE(window->run());
            REQUIRE(wait_until([&] { return finished.count() == runs + 1; }));
            REQUIRE(window->report().has_value());
            CHECK(window->report()->normalised == static_cast<std::size_t>(frame_count));
            return out;
        };
        const auto cpu = run_into("cpu");
        CHECK(window->report()->device.empty());
        CHECK(window->report()->device_note.empty());
        main.devices().choose(index);
        const auto gpu = run_into("gpu");
        if (info.float64) {
            CHECK(window->report()->device == info.name);
            CHECK(window->report()->device_rows > 0);
            CHECK(logged(main.log(),
                         QStringLiteral("Reference: Rejected and combined on the GPU device ") +
                             QString::fromStdString(info.name)));
        } else {
            CHECK(window->report()->device.empty());
            CHECK(logged(main.log(), QStringLiteral("64-bit floating point")));
        }
        // The data files, byte for byte.
        for (int k = 0; k < frame_count; ++k) {
            const std::string file = "light_" + std::to_string(k) + ".sbnorm";
            CHECK(starbench::test::read_file(cpu / file) == starbench::test::read_file(gpu / file));
        }
        // The tool on the same device.
        starbench::app::MainWindowWorkspace workspace(main, pool);
        McpTools tools(workspace);
        std::optional<McpToolResult> answer;
        const auto by_tool = settings.directory / "tool";
        tools.call(QStringLiteral("normalise_frames"),
                   {{QStringLiteral("frames"), QJsonArray::fromStringList(texts_of(paths))},
                    {QStringLiteral("folder"), text_of(by_tool)},
                    {QStringLiteral("scale"), 64},
                    {QStringLiteral("least_stars"), 5}},
                   McpClient{QStringLiteral("tester"), QStringLiteral("1.0"),
                             QStringLiteral("2026-07-28")},
                   [&answer](McpToolResult value) { answer = std::move(value); });
        REQUIRE(wait_until([&] { return answer.has_value(); }, std::chrono::seconds(120)));
        REQUIRE_FALSE(answer->error);
        const QJsonObject report = answer->structured.toObject();
        CHECK(report.value(QStringLiteral("device")).toString() ==
              (info.float64 ? QString::fromStdString(info.name) : QString()));
        CHECK(report.value(QStringLiteral("device_note")).toString().isEmpty() == info.float64);
        CHECK(starbench::test::read_file(by_tool / "light_1.sbnorm") ==
              starbench::test::read_file(cpu / "light_1.sbnorm"));

        // The best frame is not combined: nothing is said of a device.
        set_choice(*window, "reference", "best_frame");
        run_into("best");
        CHECK(window->report()->device.empty());
        CHECK(window->report()->device_note.empty());
    }
    messages.check_none();
}

TEST_CASE("local normalisation window: Cancel, kept options and the process icon",
          "[app][local_normalisation_window]") {
    TestSettings settings(QStringLiteral("local_normalisation_window_kept"));
    const auto paths = write_frames(settings.directory / "frames");
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    {
        LocalNormalisationWindow window(pool, log, &settings.store);
        window.show();
        window.add_files({text_of(settings.directory / "frames")});
        window.set_output_folder(text_of(settings.directory / "out"));
        set_choice(window, "scale", "64");
        window.suffix_field()->setText(QStringLiteral("_flat"));
        QSignalSpy finished(&window, &LocalNormalisationWindow::run_finished);

        // The only thread of the pool is held, so the work waits; it is cancelled before it
        // starts.
        QSemaphore gate;
        pool.start([&gate] { gate.acquire(); });
        REQUIRE(window.run());
        // Closing its frame meanwhile asks first, and Escape keeps the run.
        CHECK(starbench::app::test::asked_on_closing(window) ==
              QStringList{QStringLiteral("Local Normalisation is running. Cancel the run?")});
        CHECK(window.running());
        CHECK_FALSE(window.add_files_button()->isEnabled());
        CHECK_FALSE(window.form().isEnabled());
        QTest::mouseClick(window.cancel_button(), Qt::LeftButton);
        CHECK(window.message_label()->text().startsWith(QStringLiteral("Cancelling")));
        gate.release();
        REQUIRE(wait_until([&] { return finished.count() == 1; }));
        CHECK_FALSE(window.report().has_value());
        CHECK(logged(log, QStringLiteral("The local normalisation was cancelled")));
        CHECK(window.run_button()->isEnabled());
        CHECK_FALSE(std::filesystem::exists(settings.directory / "out" / "light_0.sbnorm"));

        // The icon keeps the options, the reference file and the suffix, and the frames and
        // the output folder.
        set_choice(window, "reference", "file");
        window.reference_field()->setText(text_of(paths[1]));
        const starbench::app::ProcessIcon icon = window.icon();
        CHECK(icon.parameters.choice("scale") == "64");
        CHECK(icon.fields.at(QStringLiteral("reference_file")) == text_of(paths[1]));
        CHECK(icon.fields.at(QStringLiteral("normalised_suffix")) == QStringLiteral("_flat"));
        CHECK(icon.fields.at(QStringLiteral("reference_image")).isEmpty());
        CHECK(icon.fields.size() == 3);

        LocalNormalisationWindow other(pool, log);
        starbench::app::ProcessIcon moved = icon;
        moved.fields[QStringLiteral("reference_file")] = text_of(settings.directory / "gone.fits");
        IconMissing missing;
        REQUIRE(other.load_icon(moved, missing));
        CHECK(other.form().parameters().choice("scale") == "64");
        CHECK(other.suffix_field()->text() == QStringLiteral("_flat"));
        REQUIRE(missing.fields.size() == 1);
        CHECK(missing.fields.front().contains(QStringLiteral("gone.fits")));
        CHECK(other.frames() == window.frames());
        CHECK(other.output_folder() == window.output_folder());
    }
    // Opened again: the options, the reference file, the suffix and the folder are back, the
    // frames are not.
    LocalNormalisationWindow window(pool, log, &settings.store);
    CHECK(window.form().parameters().choice("scale") == "64");
    CHECK(window.form().parameters().choice("reference") == "file");
    CHECK(window.suffix_field()->text() == QStringLiteral("_flat"));
    CHECK(QDir::fromNativeSeparators(window.output_folder()) ==
          text_of(settings.directory / "out"));
    CHECK(window.frames().isEmpty());
    LocalNormalisationWindow plain(pool, log);
    CHECK(plain.form().parameters() ==
          starbench::ParameterSet(starbench::app::local_normalisation_declaration()));
    CHECK(plain.options().scale == 1024.0);
}

namespace {

struct ToolFixture {
    explicit ToolFixture(const char* name)
        : settings(QStringLiteral("local_normalisation_tool_") + QString::fromLatin1(name)),
          paths(write_frames(settings.directory / "frames")) {
        window.resize(1366, 768);
        window.show();
    }

    McpToolResult call(const QString& tool, const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<McpToolResult>>();
        tools.call(tool, arguments, client, [result](McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }, std::chrono::seconds(120)));
        return **result;
    }

    static QString text(const McpToolResult& result) {
        return result.content.isEmpty()
                   ? QString()
                   : result.content.last().toObject().value(QStringLiteral("text")).toString();
    }

    QJsonArray frames() const { return QJsonArray::fromStringList(texts_of(paths)); }

    QThreadPool pool;
    TestSettings settings;
    std::vector<std::filesystem::path> paths;
    MainWindow window{pool, settings.settings};
    starbench::app::MainWindowWorkspace workspace{window, pool};
    McpTools tools{workspace};
    McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"), QStringLiteral("2026-07-28")};
};

} // namespace

TEST_CASE("local normalisation tool: normalise_frames writes the data, integrate_frames uses "
          "them",
          "[app][mcp][local_normalisation_window]") {
    ToolFixture fixture("run");
    const QString out = text_of(fixture.settings.directory / "out");
    const McpToolResult result =
        fixture.call(QStringLiteral("normalise_frames"),
                     {{QStringLiteral("frames"), fixture.frames()},
                      {QStringLiteral("folder"), out},
                      {QStringLiteral("scale"), 64},
                      {QStringLiteral("least_stars"), 5},
                      {QStringLiteral("reference"), text_of(fixture.paths[0])}});
    INFO(ToolFixture::text(result).toStdString());
    REQUIRE_FALSE(result.error);
    const QJsonObject report = result.structured.toObject();
    CHECK(report.value(QStringLiteral("normalised")).toInt() == frame_count);
    CHECK(report.value(QStringLiteral("scale")).toInt() == 64);
    const QJsonArray frames = report.value(QStringLiteral("frames")).toArray();
    REQUIRE(frames.size() == frame_count);
    CHECK(frames[2].toObject().value(QStringLiteral("status")).toString() ==
          QStringLiteral("normalised"));
    CHECK(
        std::abs(frames[2].toObject().value(QStringLiteral("brightness")).toArray()[0].toDouble() -
                 1.0 / 1.1) < 0.02);
    CHECK(frames[1]
              .toObject()
              .value(QStringLiteral("data_file"))
              .toString()
              .endsWith(QStringLiteral("light_1.sbnorm")));

    // integrate_frames with the data of the folder.
    const McpToolResult integrated = fixture.call(QStringLiteral("integrate_frames"),
                                                  {{QStringLiteral("frames"), fixture.frames()},
                                                   {QStringLiteral("local_normalisation"), out},
                                                   {QStringLiteral("local_rejection"), false},
                                                   {QStringLiteral("rejection_maps"), false}});
    INFO(ToolFixture::text(integrated).toStdString());
    REQUIRE_FALSE(integrated.error);
    // The result names the image it opened, by id and name, as the list of ids does.
    {
        const QJsonObject answer = integrated.structured.toObject();
        const QJsonArray opened = answer.value(QStringLiteral("opened_images")).toArray();
        REQUIRE(opened.size() == answer.value(QStringLiteral("images")).toArray().size());
        REQUIRE_FALSE(opened.isEmpty());
        CHECK(opened[0].toObject().value(QStringLiteral("id")) ==
              answer.value(QStringLiteral("images")).toArray().at(0));
        CHECK(ToolFixture::text(integrated)
                  .contains(opened[0].toObject().value(QStringLiteral("name")).toString()));
    }
    // The best frame by the number of stars as the reference.
    const McpToolResult by_stars =
        fixture.call(QStringLiteral("normalise_frames"),
                     {{QStringLiteral("frames"), fixture.frames()},
                      {QStringLiteral("folder"), text_of(fixture.settings.directory / "stars")},
                      {QStringLiteral("scale"), 64},
                      {QStringLiteral("least_stars"), 5},
                      {QStringLiteral("reference"), QStringLiteral("best_frame")},
                      {QStringLiteral("reference_criterion"), QStringLiteral("stars")}});
    INFO(ToolFixture::text(by_stars).toStdString());
    REQUIRE_FALSE(by_stars.error);
    CHECK(by_stars.structured.toObject()
              .value(QStringLiteral("reference"))
              .toString()
              .contains(QStringLiteral("(the most stars)")));
    // Without data beside the frames it fails, unless it may fall back.
    const McpToolResult missing =
        fixture.call(QStringLiteral("integrate_frames"),
                     {{QStringLiteral("frames"), fixture.frames()},
                      {QStringLiteral("local_normalisation"), QStringLiteral("beside")}});
    CHECK(missing.error);
    CHECK(ToolFixture::text(missing).contains(QStringLiteral("no local normalisation data")));
    const McpToolResult fallback =
        fixture.call(QStringLiteral("integrate_frames"),
                     {{QStringLiteral("frames"), fixture.frames()},
                      {QStringLiteral("local_normalisation"), QStringLiteral("beside")},
                      {QStringLiteral("local_fallback"), true},
                      {QStringLiteral("rejection_maps"), false}});
    CHECK_FALSE(fallback.error);

    // What it refuses.
    for (const auto& [arguments, part] : std::vector<std::pair<QJsonObject, QString>>{
             {{{QStringLiteral("frames"), fixture.frames()},
               {QStringLiteral("folder"), QStringLiteral("relative")}},
              QStringLiteral("absolute")},
             {{{QStringLiteral("frames"), fixture.frames()},
               {QStringLiteral("folder"), out},
               {QStringLiteral("reference"), QStringLiteral("somewhere")}},
              QStringLiteral("reference")},
             {{{QStringLiteral("frames"), fixture.frames()},
               {QStringLiteral("folder"), out},
               {QStringLiteral("unmeasured_scale"), QStringLiteral("drop")}},
              QStringLiteral("unmeasured_scale")},
             {{{QStringLiteral("frames"), fixture.frames()},
               {QStringLiteral("folder"), out},
               {QStringLiteral("reference_criterion"), QStringLiteral("fwhm")}},
              QStringLiteral("reference_criterion")},
             {{{QStringLiteral("frames"), QJsonArray{QStringLiteral("light.fits")}},
               {QStringLiteral("folder"), out}},
              QStringLiteral("absolute")}}) {
        const McpToolResult refused = fixture.call(QStringLiteral("normalise_frames"), arguments);
        CAPTURE(ToolFixture::text(refused).toStdString());
        CHECK(refused.error);
        CHECK(ToolFixture::text(refused).contains(part));
    }
    // An existing data file is not replaced without overwrite: the frames fail one by one, and
    // with none normalised the result is an error, with the report.
    const McpToolResult again =
        fixture.call(QStringLiteral("normalise_frames"),
                     {{QStringLiteral("frames"), fixture.frames()},
                      {QStringLiteral("folder"), out},
                      {QStringLiteral("scale"), 64},
                      {QStringLiteral("least_stars"), 5},
                      {QStringLiteral("reference"), text_of(fixture.paths[0])}});
    REQUIRE(again.error);
    CHECK(again.structured.toObject().value(QStringLiteral("failed")).toInt() == frame_count);
}
