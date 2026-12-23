// SPDX-License-Identifier: GPL-3.0-or-later

// The windows of Debayer and Cosmetic Correction (frame_batch_window.h) and their MCP tools, with
// small synthetic raw colour frames in a folder of the test: what keeps a run from starting, a
// run that writes the results the engine writes and shows them in the list and the console,
// Cancel, Apply to Active Image opening a new image, the windows opened from the Processes list,
// Keep as Icon, the options kept for the window opened again, the credit lines, and the tools'
// results and refusals.

#include "app_test_support.h"
#include "cosmetic_correction_window.h"
#include "debayer_window.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "process_catalogue.h"
#include "process_help.h"
#include "steady_text.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/image_io.h>
#include <starbench/line_pattern.h>
#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <vector>

using starbench::Image;
using starbench::app::CosmeticCorrectionWindow;
using starbench::app::DebayerWindow;
using starbench::app::FrameBatchImage;
using starbench::app::FrameBatchSource;
using starbench::app::FrameBatchWindow;
using starbench::app::IconMissing;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

constexpr std::size_t width = 32;
constexpr std::size_t height = 24;
constexpr int frame_count = 3;

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

/// Raw RGGB frames of a smooth scene with noise, BAYERPAT 'RGGB', each with a hot pixel at
/// (11, 9) (a blue place) and in frame 1 a cold one at (20, 14) (a red place).
std::vector<std::filesystem::path> write_frames(const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder);
    std::mt19937 random(5);
    std::normal_distribution<double> noise(0.0, 0.002);
    std::vector<std::filesystem::path> paths;
    for (int k = 0; k < frame_count; ++k) {
        Image image(width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double colour = x % 2 == 0 && y % 2 == 0   ? 0.3
                                      : x % 2 == 1 && y % 2 == 1 ? 0.15
                                                                 : 0.2;
                image.at(x, y) =
                    static_cast<float>(colour + 0.002 * static_cast<double>(x) + noise(random));
            }
        }
        image.at(11, 9) = 0.9F;
        if (k == 1) {
            image.at(20, 14) = 0.01F;
        }
        image.metadata().keywords = {{"BAYERPAT", std::string("RGGB"), ""}};
        paths.push_back(folder / ("raw_" + std::to_string(k) + ".fits"));
        starbench::save_image(image, paths.back());
    }
    return paths;
}

bool logged(const Log& log, const QString& part) {
    const auto& entries = log.entries();
    return std::any_of(entries.begin(), entries.end(),
                       [&](const auto& entry) { return entry.text.contains(part); });
}

bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(), a.samples().size_bytes()) == 0;
}

} // namespace

// Whether the text is the summary followed by the time the run took.
static bool took(const QString& text, const QString& summary) {
    static const QRegularExpression time(QStringLiteral("^ It took \\d+\\.\\d s\\.$"));
    return text.startsWith(summary) && time.match(text.mid(summary.size())).hasMatch();
}

TEST_CASE("frame batch windows: Debayer runs on the frames and writes what the engine writes",
          "[app][frame_batch_window]") {
    TestSettings settings(QStringLiteral("debayer_window_run"));
    const auto paths = write_frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    DebayerWindow window(pool, log);
    window.show();

    // What keeps the run from starting, one after the other.
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Add the raw colour frames")));
    CHECK(window.add_files({text_of(settings.directory / "frames")}) == frame_count);
    CHECK(window.add_files({text_of(paths[0])}) == 0);
    CHECK(window.frames().size() == frame_count);
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text() ==
          QStringLiteral("Choose the output folder for the results."));
    window.set_output_folder(text_of(settings.directory / "out"));
    window.set_field(QStringLiteral("suffix"), QString());
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().contains(QStringLiteral("must not be empty")));
    window.set_field(QStringLiteral("suffix"), QStringLiteral("_rgb"));
    CHECK(window.run_button()->isEnabled());

    QSignalSpy finished(&window, &FrameBatchWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK(took(window.message_label()->text(), QStringLiteral("3 of 3 frame(s) debayered.")));
    CHECK(logged(log, QStringLiteral("3 of 3 frame(s) debayered.")));
    CHECK(logged(log, QStringLiteral("raw_1_rgb.fits")));
    CHECK(window.table()->item(0, FrameBatchWindow::status_column)->text() ==
          QStringLiteral("done"));
    CHECK(window.table()->item(0, FrameBatchWindow::result_column)->text() ==
          QStringLiteral("raw_0_rgb.fits"));
    CHECK(window.table()
              ->item(0, FrameBatchWindow::details_column)
              ->text()
              .startsWith(QStringLiteral("RCD, RGGB from the frame, noise ")));
    CHECK(window.report_text().contains(QStringLiteral("raw_2_rgb.fits")));
    CHECK(window.copy_button()->isEnabled());

    // The same samples as the engine's.
    starbench::DebayerOutput output;
    output.directory = settings.directory / "engine";
    const starbench::DebayerReport expected =
        starbench::debayer_frames(paths, starbench::DebayerOptions{}, output);
    REQUIRE(expected.debayered == frame_count);
    for (int k = 0; k < frame_count; ++k) {
        CAPTURE(k);
        const Image made = starbench::load_image(settings.directory / "out" /
                                                 ("raw_" + std::to_string(k) + "_rgb.fits"));
        CHECK(made.channels() == 3);
        CHECK(same_samples(
            made, starbench::load_image(expected.frames[static_cast<std::size_t>(k)].outputs[0])));
    }

    // Again: the results exist, and each frame fails without Replace results.
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 2; }));
    CHECK(took(window.message_label()->text(), QStringLiteral("0 of 3 frame(s) debayered.")));
    CHECK(window.table()->item(1, FrameBatchWindow::status_column)->text() ==
          QStringLiteral("failed"));
    CHECK(window.table()
              ->item(1, FrameBatchWindow::details_column)
              ->text()
              .contains(QStringLiteral("exists already")));

    // A frame that is no raw colour frame fails with the engine's words.
    const std::filesystem::path colour = settings.directory / "colour.fits";
    starbench::save_image(Image(8, 8, 3), colour);
    window.clear_frames();
    CHECK(window.frames().isEmpty());
    window.add_files({text_of(colour)});
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 3; }));
    CHECK(window.table()
              ->item(0, FrameBatchWindow::details_column)
              ->text()
              .contains(QStringLiteral("3 channels")));
}

TEST_CASE("frame batch windows: Debayer names the files written for a frame that failed later",
          "[app][frame_batch_window]") {
    TestSettings settings(QStringLiteral("debayer_window_partial"));
    const auto paths = write_frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    DebayerWindow window(pool, log);
    CHECK(window.add_files({text_of(paths[0])}) == 1);
    const std::filesystem::path out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    window.set_field(QStringLiteral("suffix"), QStringLiteral("_rgb"));
    starbench::ParameterSet chosen = window.form().parameters();
    chosen.set("output", std::string("both"));
    chosen.set("sample_format", std::string("float32"));
    chosen.set("overwrite", true);
    window.form().set_parameters(chosen);
    // The colour file and the red channel are written; a folder stands where the green goes.
    std::filesystem::create_directories(out / "raw_0_rgb_G.fits" / "in the way");
    QSignalSpy finished(&window, &FrameBatchWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK(window.table()->item(0, FrameBatchWindow::status_column)->text() ==
          QStringLiteral("failed"));
    CHECK(window.table()->item(0, FrameBatchWindow::result_column)->text() ==
          QStringLiteral("raw_0_rgb.fits, raw_0_rgb_R.fits"));
    CHECK(window.table()
              ->item(0, FrameBatchWindow::result_column)
              ->toolTip()
              .contains(QDir::toNativeSeparators(text_of(out / "raw_0_rgb_R.fits"))));
    const QString report = window.report_text();
    INFO(report.toStdString());
    CHECK(report.contains(QDir::toNativeSeparators(text_of(out / "raw_0_rgb.fits"))));
    CHECK(report.contains(QDir::toNativeSeparators(text_of(out / "raw_0_rgb_R.fits"))));
    CHECK_FALSE(report.contains(QStringLiteral("raw_0_rgb_B.fits")));
    CHECK(logged(log, QStringLiteral("raw_0_rgb_R.fits")));
}

TEST_CASE("frame batch windows: the credit line of the code and the method they take up",
          "[app][frame_batch_window][credits]") {
    QThreadPool pool;
    Log log;
    DebayerWindow debayer(pool, log);
    debayer.show();
    QApplication::processEvents();
    REQUIRE(debayer.credit_line() != nullptr);
    CHECK(debayer.credit_line()->isVisible());
    // One line for each credit, the first at the top of the window.
    CHECK(debayer.credit_line()->text() ==
          QStringLiteral("Code: RCD of librtprocess, Luis Sanz Rodríguez and Ingo Weyrich\n"
                         "Code: VNG of librtprocess, Ingo Weyrich, after dcraw by Dave Coffin"));
    CHECK(debayer.credit_line()->geometry().top() <= debayer.run_button()->geometry().top());
    CHECK(debayer.credit_line()->textInteractionFlags().testFlag(Qt::TextSelectableByKeyboard));
    CosmeticCorrectionWindow cosmetic(pool, log);
    // An idea taken up is credited in the About window and the other interfaces, not here.
    CHECK(cosmetic.credit_line() == nullptr);
    CHECK(starbench::app::line_credits(starbench::cosmetic_correction_credits()).empty());
    CHECK(starbench::app::line_credits(starbench::debayer_credits()) ==
          starbench::debayer_credits());
    // The declarations of the windows carry the engine's credits.
    CHECK(starbench::app::debayer_declaration().credits == starbench::debayer_credits());
    CHECK(starbench::app::cosmetic_correction_declaration().credits ==
          starbench::cosmetic_correction_credits());
}

TEST_CASE("frame batch windows: Cancel stops the run and leaves no result",
          "[app][frame_batch_window]") {
    TestSettings settings(QStringLiteral("debayer_window_cancel"));
    write_frames(settings.directory / "frames");
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    DebayerWindow window(pool, log);
    window.show();
    window.add_files({text_of(settings.directory / "frames")});
    window.set_output_folder(text_of(settings.directory / "out"));
    QSignalSpy finished(&window, &FrameBatchWindow::run_finished);

    // The only thread of the pool is held, so the work waits; it is cancelled before it starts.
    QSemaphore gate;
    pool.start([&gate] { gate.acquire(); });
    REQUIRE(window.run());
    // Closing its frame meanwhile asks first, and Escape keeps the run.
    CHECK(starbench::app::test::asked_on_closing(window) ==
          QStringList{QStringLiteral("Debayer is running. Cancel the run?")});
    CHECK(window.running());
    CHECK_FALSE(window.form().isEnabled());
    CHECK(window.cancel_button()->isVisible());
    QTest::mouseClick(window.cancel_button(), Qt::LeftButton);
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Cancelling")));
    gate.release();
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Debayer was cancelled.")));
    CHECK_FALSE(std::filesystem::exists(settings.directory / "out" / "raw_0_debayered.fits"));
    CHECK(window.run_button()->isVisible());
    CHECK(window.form().isEnabled());
}

TEST_CASE("frame batch windows: Cosmetic Correction with its source files and on an image",
          "[app][frame_batch_window]") {
    TestSettings settings(QStringLiteral("cosmetic_window_run"));
    const auto paths = write_frames(settings.directory / "frames");
    {
        std::ofstream list(settings.directory / "defects.txt");
        list << "# a defective column\ncolumn 4 0 5\n";
    }
    QThreadPool pool;
    Log log;
    CosmeticCorrectionWindow window(pool, log);
    window.show();
    window.add_files({text_of(settings.directory / "frames")});
    window.set_output_folder(text_of(settings.directory / "out"));
    CHECK(window.run_button()->isEnabled());

    // Nothing to correct, a source file that is not there.
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("detect", starbench::ParameterValue(false));
    window.form().set_parameters(parameters);
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Nothing to correct")));
    window.set_field(QStringLiteral("defect_list"), text_of(settings.directory / "missing.txt"));
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Defect list: there is no "
                                                                   "file")));
    window.set_field(QStringLiteral("defect_list"), text_of(settings.directory / "defects.txt"));
    parameters.set("detect", starbench::ParameterValue(true));
    window.form().set_parameters(parameters);
    REQUIRE(window.run_button()->isEnabled());

    QSignalSpy finished(&window, &FrameBatchWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK(took(window.message_label()->text(), QStringLiteral("3 of 3 frame(s) corrected.")));
    CHECK(logged(log, QStringLiteral("Defect list: 6 pixel(s).")));
    CHECK(window.table()->item(1, FrameBatchWindow::result_column)->text() ==
          QStringLiteral("raw_1_cc.fits"));
    const QString details = window.table()->item(1, FrameBatchWindow::details_column)->text();
    CHECK(details.startsWith(QStringLiteral("8 replaced (")));
    CHECK(details.contains(QStringLiteral("; 6 from the sources, 2 found)")));
    CHECK(details.contains(QStringLiteral("; sharpest stars kept: 2 px for raw colour frames, not "
                                          "measured")));

    // The same samples as the engine's.
    starbench::CosmeticCorrectionOptions options;
    options.defect_list = settings.directory / "defects.txt";
    starbench::CosmeticOutput output;
    output.directory = settings.directory / "engine";
    const starbench::CosmeticReport expected =
        starbench::cosmetic_correct_frames(paths, options, output);
    REQUIRE(expected.corrected == frame_count);
    for (int k = 0; k < frame_count; ++k) {
        CAPTURE(k);
        CHECK(same_samples(
            starbench::load_image(settings.directory / "out" /
                                  ("raw_" + std::to_string(k) + "_cc.fits")),
            starbench::load_image(expected.frames[static_cast<std::size_t>(k)].output)));
    }

    // Apply to Active Image: the image of a source, its result opened elsewhere.
    std::vector<std::shared_ptr<FrameBatchImage>> made;
    QObject::connect(
        &window, &FrameBatchWindow::image_made,
        [&made](const std::shared_ptr<FrameBatchImage>& image) { made.push_back(image); });
    const Image raw = starbench::load_image(paths[1]);
    FrameBatchSource source{std::make_shared<const Image>(raw),
                            std::make_shared<const starbench::ImageMetadata>(raw.metadata()),
                            QStringLiteral("raw_1.fits")};
    REQUIRE(window.apply_to_image(source));
    REQUIRE(wait_until([&] { return finished.count() == 2; }));
    REQUIRE(made.size() == 1);
    const std::shared_ptr<FrameBatchImage>& result = made.front();
    REQUIRE(result != nullptr);
    CHECK(result->base == QStringLiteral("raw_1_cc"));
    CHECK(same_samples(result->image, starbench::load_image(expected.frames[1].output)));
    CHECK(window.message_label()->text() ==
          QStringLiteral("Cosmetic Correction of raw_1.fits opened as a new image."));
}

TEST_CASE("frame batch windows: Cosmetic Correction chooses the sharpest stars, and a number kept "
          "stays",
          "[app][frame_batch_window]") {
    TestSettings settings(QStringLiteral("cosmetic_window_star_width"));
    QThreadPool pool;
    Log log;
    {
        CosmeticCorrectionWindow window(pool, log, &settings.store);
        auto* sharpest = window.form().findChild<QDoubleSpinBox*>(QStringLiteral("star_fwhm"));
        REQUIRE(sharpest != nullptr);
        // Automatic by default, shown as such.
        CHECK(window.form().parameters().real("star_fwhm") == starbench::automatic_star_fwhm);
        CHECK(sharpest->text() == QStringLiteral("Automatic"));
        // Below 0.5 px but not 0: the settings do not take it, and a step up from Automatic is 0.5.
        static_cast<void>(write_frames(settings.directory / "frames"));
        window.add_files({text_of(settings.directory / "frames")});
        window.set_output_folder(text_of(settings.directory / "out"));
        CHECK(window.run_button()->isEnabled());
        starbench::ParameterSet parameters = window.form().parameters();
        CHECK_THROWS_AS(parameters.set("star_fwhm", starbench::ParameterValue(0.3)),
                        starbench::ParameterError);
        sharpest->stepUp();
        CHECK(window.form().parameters().real("star_fwhm") == 0.5);
        CHECK(window.run_button()->isEnabled());
    }
    // The settings of an older version hold the number they had, which stays.
    settings.store.setValue(QStringLiteral("cosmetic_correction/options"),
                            QVariantMap{{QStringLiteral("star_fwhm"), QStringLiteral("2")}});
    CosmeticCorrectionWindow window(pool, log, &settings.store);
    CHECK(window.form().parameters().real("star_fwhm") == 2.0);
    auto* sharpest = window.form().findChild<QDoubleSpinBox*>(QStringLiteral("star_fwhm"));
    REQUIRE(sharpest != nullptr);
    CHECK(sharpest->text() != QStringLiteral("Automatic"));
}

TEST_CASE("frame batch windows: Cosmetic Correction removes the line pattern when asked",
          "[app][frame_batch_window]") {
    TestSettings settings(QStringLiteral("cosmetic_window_lines"));
    const auto paths = write_frames(settings.directory / "frames");
    const starbench::ProcessDeclaration& declaration =
        starbench::app::cosmetic_correction_declaration();
    CHECK(std::find(declaration.folded_groups.begin(), declaration.folded_groups.end(),
                    "Line Pattern") != declaration.folded_groups.end());
    QThreadPool pool;
    Log log;
    CosmeticCorrectionWindow window(pool, log);
    window.show();
    window.add_files({text_of(settings.directory / "frames")});
    window.set_output_folder(text_of(settings.directory / "out"));

    // The line pattern alone is something to correct; its settings are used only with it.
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("detect", starbench::ParameterValue(false));
    window.form().set_parameters(parameters);
    CHECK_FALSE(window.run_button()->isEnabled());
    const auto used = [&](const char* identifier) {
        const auto found = std::find_if(
            declaration.parameters.begin(), declaration.parameters.end(),
            [&](const starbench::ParameterDeclaration& p) { return p.identifier == identifier; });
        REQUIRE(found != declaration.parameters.end());
        return starbench::parameter_used(*found, parameters);
    };
    CHECK_FALSE(used("line_lines"));
    CHECK_FALSE(used("line_partial_limit"));
    parameters.set("line_pattern", starbench::ParameterValue(true));
    parameters.set("line_lines", starbench::ParameterValue(std::string("rows")));
    parameters.set("line_pieces", starbench::ParameterValue(std::int64_t{2}));
    window.form().set_parameters(parameters);
    CHECK(used("line_lines"));
    CHECK(used("line_partial_limit"));
    REQUIRE(window.run_button()->isEnabled());

    QSignalSpy finished(&window, &FrameBatchWindow::run_finished);
    REQUIRE(window.run());
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK(took(window.message_label()->text(), QStringLiteral("3 of 3 frame(s) corrected.")));
    CHECK(window.table()
              ->item(0, FrameBatchWindow::details_column)
              ->text()
              .contains(QStringLiteral("; line pattern: rows ")));

    // The same samples as the engine's with the same options.
    starbench::CosmeticCorrectionOptions options;
    options.detect = false;
    starbench::LinePatternOptions lines;
    lines.lines = starbench::PatternLines::rows;
    lines.pieces = 2;
    options.line_pattern = lines;
    starbench::CosmeticOutput output;
    output.directory = settings.directory / "engine";
    const starbench::CosmeticReport expected =
        starbench::cosmetic_correct_frames(paths, options, output);
    REQUIRE(expected.corrected == frame_count);
    for (int k = 0; k < frame_count; ++k) {
        CAPTURE(k);
        CHECK(same_samples(
            starbench::load_image(settings.directory / "out" /
                                  ("raw_" + std::to_string(k) + "_cc.fits")),
            starbench::load_image(expected.frames[static_cast<std::size_t>(k)].output)));
    }
}

TEST_CASE("frame batch windows: opened from the Processes list, Apply to Active Image opens a "
          "new image, and the settings are kept",
          "[app][frame_batch_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("frame_batch_main"));
    const auto paths = write_frames(settings.directory / "frames");
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    for (const char* identifier : {"cosmetic_correction", "debayer"}) {
        CAPTURE(identifier);
        const starbench::app::CatalogueEntry entry = starbench::app::find_entry(identifier);
        REQUIRE(entry);
        CHECK(entry.process() == nullptr);
        main.open_entry(entry);
        REQUIRE(main.command_window(identifier) != nullptr);
        CHECK(main.command_window(identifier) == main.frame_batch_window(identifier));
    }
    FrameBatchWindow* debayer = main.frame_batch_window("debayer");
    REQUIRE(debayer != nullptr);
    CHECK(debayer->windowTitle() == QStringLiteral("Debayer"));

    // Without an image, Apply to Active Image says so.
    QTest::mouseClick(debayer->apply_button(), Qt::LeftButton);
    CHECK(debayer->message_label()->text().startsWith(QStringLiteral("There is no image")));

    // With the raw frame open: a new colour image, the raw frame unchanged.
    main.open_files({text_of(paths[0])});
    REQUIRE(wait_until([&] { return main.files_opening() == 0; }));
    REQUIRE(main.image_windows().size() == 1);
    QSignalSpy finished(debayer, &FrameBatchWindow::run_finished);
    QTest::mouseClick(debayer->apply_button(), Qt::LeftButton);
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    REQUIRE(main.image_windows().size() == 2);
    const starbench::app::ImageWindow* made = main.active_image_window();
    CHECK(made->session().name() == QStringLiteral("raw_0_debayered"));
    CHECK(made->session().image()->channels() == 3);
    CHECK(main.image_windows().front()->session().image()->channels() == 1);

    // Keep as Icon keeps the options and the suffix; an icon brings them back.
    starbench::ParameterSet chosen = debayer->form().parameters();
    chosen.set("method", starbench::ParameterValue(std::string("vng")));
    debayer->form().set_parameters(chosen);
    debayer->set_field(QStringLiteral("suffix"), QStringLiteral("_vng"));
    const starbench::app::ProcessIcon icon = debayer->icon();
    CHECK(icon.identifier() == "debayer");
    CHECK(icon.parameters.choice("method") == "vng");
    CHECK(icon.fields.at(QStringLiteral("suffix")) == QStringLiteral("_vng"));
    debayer->form().set_parameters(starbench::ParameterSet(starbench::app::debayer_declaration()));
    debayer->set_field(QStringLiteral("suffix"), QStringLiteral("_debayered"));
    IconMissing missing;
    REQUIRE(debayer->load_icon(icon, missing));
    CHECK(missing.empty());
    CHECK(debayer->form().parameters().choice("method") == "vng");
    CHECK(debayer->field(QStringLiteral("suffix")) == QStringLiteral("_vng"));

    // A source file that is not there is named, and stays in its field.
    FrameBatchWindow* cosmetic = main.frame_batch_window("cosmetic_correction");
    REQUIRE(cosmetic != nullptr);
    starbench::app::ProcessIcon kept = cosmetic->icon();
    kept.fields[QStringLiteral("master_dark")] = text_of(settings.directory / "missing.fits");
    REQUIRE(cosmetic->load_icon(kept, missing));
    REQUIRE(missing.fields.size() == 1);
    CHECK(missing.fields.front().startsWith(QStringLiteral("Master dark: ")));
    CHECK(cosmetic->field(QStringLiteral("master_dark")).endsWith(QStringLiteral("missing.fits")));

    // The options and fields are kept for the window opened again.
    debayer->close();
    QApplication::processEvents();
    Log log;
    DebayerWindow again(pool, log, &settings.store);
    CHECK(again.form().parameters().choice("method") == "vng");
    CHECK(again.field(QStringLiteral("suffix")) == QStringLiteral("_vng"));
}

namespace {

/// A main window with the MCP tools over it.
struct ToolFixture {
    explicit ToolFixture(const char* name)
        : settings(QStringLiteral("frame_batch_tool_") + QString::fromLatin1(name)),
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

    QString failure(const QString& tool, const QJsonObject& arguments) {
        const McpToolResult result = call(tool, arguments);
        INFO(text(result).toStdString());
        REQUIRE(result.error);
        return text(result);
    }

    [[nodiscard]] QJsonArray frames() const {
        QJsonArray list;
        for (const auto& path : paths) {
            list.append(text_of(path));
        }
        return list;
    }

    QThreadPool pool;
    TestSettings settings;
    std::vector<std::filesystem::path> paths;
    MainWindow window{pool, settings.settings};
    starbench::app::MainWindowWorkspace workspace{window, pool};
    McpTools tools{workspace};
    McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"), QStringLiteral("2026-07-28")};
};

} // namespace

TEST_CASE("frame batch tools: debayer_frames and cosmetic_correct_frames write and report",
          "[app][mcp][frame_batch_window]") {
    ToolFixture fixture("run");
    const QString out = text_of(fixture.settings.directory / "out");

    const McpToolResult debayered = fixture.call(
        QStringLiteral("debayer_frames"), {{QStringLiteral("frames"), fixture.frames()},
                                           {QStringLiteral("folder"), out},
                                           {QStringLiteral("method"), QStringLiteral("superpixel")},
                                           {QStringLiteral("output"), QStringLiteral("both")},
                                           {QStringLiteral("format"), QStringLiteral("xisf")}});
    INFO(ToolFixture::text(debayered).toStdString());
    REQUIRE_FALSE(debayered.error);
    const QJsonObject report = debayered.structured.toObject();
    CHECK(report.value(QStringLiteral("debayered")).toInt() == frame_count);
    const QJsonObject first = report.value(QStringLiteral("frames")).toArray().first().toObject();
    CHECK(first.value(QStringLiteral("status")).toString() == QStringLiteral("debayered"));
    CHECK(first.value(QStringLiteral("method")).toString() == QStringLiteral("superpixel"));
    CHECK(first.value(QStringLiteral("pattern")).toString() == QStringLiteral("RGGB"));
    CHECK(first.value(QStringLiteral("pattern_source")).toString() == QStringLiteral("bayerpat"));
    CHECK(first.value(QStringLiteral("noise")).toArray().size() == 3);
    const QJsonArray outputs = first.value(QStringLiteral("outputs")).toArray();
    REQUIRE(outputs.size() == 4);
    CHECK(QFileInfo(outputs[0].toString()).fileName() == QStringLiteral("raw_0_debayered.xisf"));
    CHECK(QFileInfo(outputs[3].toString()).fileName() == QStringLiteral("raw_0_debayered_B.xisf"));
    CHECK(QFileInfo::exists(outputs[3].toString()));
    CHECK(ToolFixture::text(debayered).startsWith(QStringLiteral("Debayered 3, failed 0 of 3")));

    const McpToolResult corrected = fixture.call(QStringLiteral("cosmetic_correct_frames"),
                                                 {{QStringLiteral("frames"), fixture.frames()},
                                                  {QStringLiteral("folder"), out},
                                                  {QStringLiteral("star_fwhm"), 1.5}});
    INFO(ToolFixture::text(corrected).toStdString());
    REQUIRE_FALSE(corrected.error);
    const QJsonObject cosmetic = corrected.structured.toObject();
    CHECK(cosmetic.value(QStringLiteral("corrected")).toInt() == frame_count);
    const QJsonObject second = cosmetic.value(QStringLiteral("frames")).toArray().at(1).toObject();
    CHECK(QFileInfo(second.value(QStringLiteral("output")).toString()).fileName() ==
          QStringLiteral("raw_1_cc.fits"));
    const QJsonObject defects = second.value(QStringLiteral("defects")).toObject();
    CHECK(defects.value(QStringLiteral("found")).toInt() == 2);
    CHECK(defects.value(QStringLiteral("replaced")).toInt() == 2);
    // The sharpest stars kept: set by hand; raw colour frames are not measured.
    const QJsonObject width = defects.value(QStringLiteral("star_width")).toObject();
    CHECK(width.value(QStringLiteral("fwhm")).toDouble() == 1.5);
    CHECK(width.value(QStringLiteral("source")).toString() == QStringLiteral("given"));
    CHECK(width.value(QStringLiteral("measured")).isNull());
    CHECK(width.value(QStringLiteral("text")).toString() == QStringLiteral("1.5 px, set by hand"));
    // Automatic (0, the default): 2 pixels for raw colour frames with the test across the colours.
    const McpToolResult automatic = fixture.call(
        QStringLiteral("cosmetic_correct_frames"),
        {{QStringLiteral("frames"), fixture.frames()},
         {QStringLiteral("folder"), text_of(fixture.settings.directory / "automatic")}});
    REQUIRE_FALSE(automatic.error);
    const QJsonObject chosen = automatic.structured.toObject()
                                   .value(QStringLiteral("frames"))
                                   .toArray()
                                   .first()
                                   .toObject()
                                   .value(QStringLiteral("defects"))
                                   .toObject()
                                   .value(QStringLiteral("star_width"))
                                   .toObject();
    CHECK(chosen.value(QStringLiteral("fwhm")).toDouble() == 2.0);
    CHECK(chosen.value(QStringLiteral("source")).toString() == QStringLiteral("raw_colour"));
    CHECK(fixture
              .failure(QStringLiteral("cosmetic_correct_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("star_fwhm"), 0.3}})
              .contains(QStringLiteral("\"star_fwhm\" must be 0 (automatic)")));
    const auto& entries = fixture.window.log().entries();
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.text.contains(
            QStringLiteral("Assistant tester corrects the defective pixels of 3 frame(s)"));
    }));
}

TEST_CASE("frame batch tools: cosmetic_correct_frames removes the line pattern",
          "[app][mcp][frame_batch_window]") {
    ToolFixture fixture("lines");
    const QString out = text_of(fixture.settings.directory / "out");
    const McpToolResult corrected =
        fixture.call(QStringLiteral("cosmetic_correct_frames"),
                     {{QStringLiteral("frames"), fixture.frames()},
                      {QStringLiteral("folder"), out},
                      {QStringLiteral("detect"), false},
                      {QStringLiteral("line_pattern"),
                       QJsonObject{{QStringLiteral("lines"), QStringLiteral("columns")}}}});
    INFO(ToolFixture::text(corrected).toStdString());
    REQUIRE_FALSE(corrected.error);
    const QJsonObject first = corrected.structured.toObject()
                                  .value(QStringLiteral("frames"))
                                  .toArray()
                                  .first()
                                  .toObject();
    const QJsonObject lines = first.value(QStringLiteral("line_pattern")).toObject();
    CHECK(lines.value(QStringLiteral("summary")).toString().startsWith(QStringLiteral("rows not")));
    // Each colour of the raw frames on its own.
    CHECK(lines.value(QStringLiteral("planes")).toArray().size() == 4);

    // The same samples as the engine's.
    starbench::CosmeticCorrectionOptions options;
    options.detect = false;
    starbench::LinePatternOptions settings;
    settings.lines = starbench::PatternLines::columns;
    options.line_pattern = settings;
    starbench::CosmeticOutput output;
    output.directory = fixture.settings.directory / "engine";
    const starbench::CosmeticReport expected =
        starbench::cosmetic_correct_frames(fixture.paths, options, output);
    REQUIRE(expected.corrected == frame_count);
    CHECK(same_samples(starbench::load_image(fixture.settings.directory / "out" / "raw_0_cc.fits"),
                       starbench::load_image(expected.frames[0].output)));

    CHECK(fixture
              .failure(
                  QStringLiteral("cosmetic_correct_frames"),
                  {{QStringLiteral("frames"), fixture.frames()},
                   {QStringLiteral("folder"), out},
                   {QStringLiteral("line_pattern"), QJsonObject{{QStringLiteral("pieces"), 40}}}})
              .contains(QStringLiteral("line_pattern: \"pieces\" must be from 1 to 16")));
    CHECK(fixture
              .failure(QStringLiteral("cosmetic_correct_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("line_pattern"), true}})
              .contains(QStringLiteral("line_pattern must be an object")));
}

TEST_CASE("frame batch tools: what the tools refuse", "[app][mcp][frame_batch_window]") {
    ToolFixture fixture("refusals");
    const QString out = text_of(fixture.settings.directory / "out");
    CHECK(fixture.failure(QStringLiteral("debayer_frames"), {{QStringLiteral("folder"), out}})
              .contains(QStringLiteral("frames must be an array")));
    CHECK(fixture
              .failure(QStringLiteral("debayer_frames"),
                       {{QStringLiteral("frames"), QJsonArray{QStringLiteral("relative.fits")}},
                        {QStringLiteral("folder"), out}})
              .contains(QStringLiteral("must be absolute")));
    CHECK(fixture
              .failure(QStringLiteral("debayer_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), QStringLiteral("out")}})
              .contains(QStringLiteral("The folder must be an absolute path")));
    CHECK(fixture
              .failure(QStringLiteral("debayer_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("method"), QStringLiteral("ahd")}})
              .contains(QStringLiteral("method must be")));
    CHECK(fixture
              .failure(QStringLiteral("debayer_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("pattern"), QStringLiteral("XTRANS")}})
              .contains(QStringLiteral("pattern must be")));
    CHECK(fixture
              .failure(QStringLiteral("cosmetic_correct_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("detect"), false}})
              .contains(QStringLiteral("nothing to correct")));
    CHECK(fixture
              .failure(QStringLiteral("cosmetic_correct_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("master_dark"),
                         text_of(fixture.settings.directory / "missing.fits")}})
              .startsWith(QStringLiteral("master_dark: There is no file")));
    CHECK(fixture
              .failure(QStringLiteral("cosmetic_correct_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("dark_hot_level"), 0.5}})
              .contains(QStringLiteral("dark_hot_level needs master_dark")));
    CHECK(fixture
              .failure(QStringLiteral("cosmetic_correct_frames"),
                       {{QStringLiteral("frames"), fixture.frames()},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("bogus"), 1}})
              .contains(QStringLiteral("unknown argument")));
    CHECK_FALSE(std::filesystem::exists(fixture.settings.directory / "out"));
}
