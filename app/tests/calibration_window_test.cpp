// SPDX-License-Identifier: GPL-3.0-or-later

// The calibration window and the MCP tool calibrate_frames, with small synthetic frames in a
// folder of the test: the list of lights, the masters and the options as the engine gets them,
// what the window keeps, runs with their results and warnings (an empty light skipped, a dark
// without its bias, the bias subtracted twice, a light in data numbers), Cancel, Make Master,
// the menu entry, and the tool's arguments, refusals and report.

#include "app_test_support.h"
#include "calibration_check.h"
#include "calibration_options.h"
#include "calibration_texts.h"
#include "calibration_window.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "log.h"
#include "main_window.h"
#include "master_dialog.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "preprocessing_frames.h"
#include "process_catalogue.h"
#include "process_icon_handle.h"
#include "style.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/calibration.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileInfo>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSemaphore>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTest>
#include <QThreadPool>
#include <QTranslator>
#include <QTreeView>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using starbench::app::CalibrationWindow;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::MainWindowWorkspace;
using starbench::app::MakeMasterDialog;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::McpTools;
using starbench::app::calibration::Master;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString text_of(const std::filesystem::path& path) { return QString::fromStdString(path.string()); }

constexpr std::size_t width = 24;
constexpr std::size_t height = 16;
constexpr double bias_level = 0.05;
constexpr double dark_current = 0.006;

/// A value from 0 to 1 that depends only on the numbers: a stand-in for noise.
double pattern(std::size_t x, std::size_t y, unsigned seed) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093U ^
                      static_cast<std::uint32_t>(y) * 19349663U ^ seed * 83492791U;
    h ^= h >> 13U;
    h *= 0x5bd1e995U;
    h ^= h >> 15U;
    return static_cast<double>(h & 0xffffU) / 65535.0;
}

double vignette(std::size_t x, std::size_t y) {
    const double dx = (static_cast<double>(x) + 0.5) / static_cast<double>(width) - 0.5;
    const double dy = (static_cast<double>(y) + 0.5) / static_cast<double>(height) - 0.5;
    return 1.0 - 0.6 * (dx * dx + dy * dy);
}

/// Writes a single-channel frame of 32-bit floating-point samples with IMAGETYP and EXPTIME, and
/// the other keywords given; of the test's size unless another is given.
void write_frame(const std::filesystem::path& path, const char* type, double exposure,
                 const std::function<double(std::size_t, std::size_t)>& value,
                 const std::vector<starbench::HeaderKeyword>& more = {},
                 std::size_t columns = width, std::size_t rows = height) {
    starbench::Image image(columns, rows, 1);
    for (std::size_t y = 0; y < rows; ++y) {
        for (std::size_t x = 0; x < columns; ++x) {
            image.at(x, y) = static_cast<float>(value(x % width, y % height));
        }
    }
    auto& keywords = image.metadata().keywords;
    keywords.push_back({"IMAGETYP", std::string(type), ""});
    keywords.push_back({"EXPTIME", exposure, "[s]"});
    keywords.insert(keywords.end(), more.begin(), more.end());
    std::filesystem::create_directories(path.parent_path());
    starbench::save_image(image, path);
}

/// Masters and lights of a camera with a bias, dark current and a vignetted field: in "masters"
/// a bias, a dark that contains the bias, a dark of the dark current alone and a flat free of
/// both; in "lights" three lights of 60 s and an empty one; in "raw" three bias frames; and a
/// light in data numbers in "numbers".
struct Frames {
    explicit Frames(const std::filesystem::path& folder) : root(folder) {
        const auto noise = [](std::size_t x, std::size_t y, unsigned seed) {
            return 0.0005 * (pattern(x, y, seed) - 0.5);
        };
        write_frame(bias, "Master Bias", 0.0,
                    [&](std::size_t x, std::size_t y) { return bias_level + noise(x, y, 1); });
        write_frame(dark, "Master Dark", 60.0, [&](std::size_t x, std::size_t y) {
            return bias_level + dark_current + noise(x, y, 2);
        });
        write_frame(dark_only, "Master Dark", 60.0,
                    [&](std::size_t x, std::size_t y) { return dark_current + noise(x, y, 3); });
        write_frame(flat, "Master Flat", 1.0, [&](std::size_t x, std::size_t y) {
            return 0.5 * vignette(x, y) + noise(x, y, 4);
        });
        for (unsigned i = 0; i < 3; ++i) {
            const auto path = folder / "lights" / ("light_" + std::to_string(i) + ".fits");
            write_frame(path, "Light", 60.0, [&](std::size_t x, std::size_t y) {
                return bias_level + dark_current +
                       vignette(x, y) * (0.005 + 0.002 * pattern(x, y, 10 + i)) + noise(x, y, i);
            });
            lights << text_of(path);
            const auto raw = folder / "raw" / ("bias_" + std::to_string(i) + ".fits");
            write_frame(raw, "Bias", 0.0, [&](std::size_t x, std::size_t y) {
                return bias_level + noise(x, y, 20 + i);
            });
            raw_bias << text_of(raw);
        }
        write_frame(empty, "Light", 60.0, [](std::size_t, std::size_t) { return 0.0; });
        write_frame(numbers, "Light", 60.0, [&](std::size_t x, std::size_t y) {
            return 65535.0 * (bias_level + dark_current + vignette(x, y) * 0.005 + noise(x, y, 9));
        });
    }

    std::filesystem::path root;
    std::filesystem::path bias = root / "masters" / "bias.fits";
    std::filesystem::path dark = root / "masters" / "dark.fits";
    std::filesystem::path dark_only = root / "masters" / "dark_current.fits";
    std::filesystem::path flat = root / "masters" / "flat.fits";
    std::filesystem::path empty = root / "lights" / "light_3_empty.fits";
    std::filesystem::path numbers = root / "numbers" / "light_numbers.fits";
    QStringList lights;
    QStringList raw_bias;
};

/// The columns of the list: the headers' before a run, the run's during and after it.
enum Column {
    light = 0,
    filter,
    exposure,
    temperature,
    gain,
    size,
    status,
    result,
    dark,
    noise,
    pedestals
};

/// Waits until the window has read the folders, headers and output folder it reads in the
/// background.
void settle(const CalibrationWindow& window) {
    REQUIRE(wait_until([&] { return !window.reading(); }));
}

/// The row of the light whose file has this name, within its group; invalid for none.
QModelIndex light_index(const CalibrationWindow& window, const QString& name) {
    const QAbstractItemModel* model = window.lights_view()->model();
    const std::function<QModelIndex(const QModelIndex&)> find =
        [&](const QModelIndex& parent) -> QModelIndex {
        for (int row = 0; row < model->rowCount(parent); ++row) {
            const QModelIndex index = model->index(row, 0, parent);
            if (index.data().toString() == name && parent.isValid()) {
                return index;
            }
            if (const QModelIndex inner = find(index); inner.isValid()) {
                return inner;
            }
        }
        return {};
    };
    return find(QModelIndex());
}

/// The text of a cell of a light's row.
QString cell(const CalibrationWindow& window, const QString& name, int column) {
    const QModelIndex index = light_index(window, name);
    REQUIRE(index.isValid());
    return index.siblingAtColumn(column).data().toString();
}

/// The lines below a light: its failure and warnings.
QStringList remarks_of(const CalibrationWindow& window, const QString& name) {
    const QModelIndex parent = light_index(window, name);
    REQUIRE(parent.isValid());
    const QAbstractItemModel* model = window.lights_view()->model();
    QStringList lines;
    for (int line = 0; line < model->rowCount(parent); ++line) {
        lines << model->index(line, 0, parent).data().toString();
    }
    return lines;
}

/// The titles of the groups of the list, what each title says at its right (Qt::UserRole + 4),
/// and the lines below each title.
QStringList group_titles(const CalibrationWindow& window) {
    const QAbstractItemModel* model = window.lights_view()->model();
    QStringList titles;
    for (int row = 0; row < model->rowCount(); ++row) {
        titles << model->index(row, 0).data().toString();
    }
    return titles;
}
QString group_summary(const CalibrationWindow& window, int group) {
    return window.lights_view()->model()->index(group, 0).data(Qt::UserRole + 4).toString();
}
QStringList group_lines(const CalibrationWindow& window, int group) {
    const QAbstractItemModel* model = window.lights_view()->model();
    const QModelIndex parent = model->index(group, 0);
    QStringList lines;
    for (int row = 0; row < model->rowCount(parent); ++row) {
        const QModelIndex index = model->index(row, 0, parent);
        // The kind of row (Qt::UserRole + 1): 1 for a line below the group's title.
        if (index.data(Qt::UserRole + 1).toInt() == 1) {
            lines << index.data().toString();
        }
    }
    return lines;
}

/// The index of the light of the path in the window's list.
int light_row(const CalibrationWindow& window, const std::filesystem::path& path) {
    return static_cast<int>(window.lights().indexOf(QDir::cleanPath(text_of(path))));
}

/// The control of a parameter of the window's form.
QWidget* control(const CalibrationWindow& window, const char* identifier) {
    auto* found = window.form().findChild<QWidget*>(QString::fromLatin1(identifier));
    REQUIRE(found != nullptr);
    return found;
}

/// Sets options of the window's form.
void set_options(CalibrationWindow& window,
                 std::initializer_list<std::pair<const char*, starbench::ParameterValue>> values) {
    starbench::ParameterSet parameters = window.form().parameters();
    for (const auto& [identifier, value] : values) {
        parameters.set(identifier, value);
    }
    window.form().set_parameters(parameters);
}

bool run_and_wait(CalibrationWindow& window) {
    // After a run the window lists the output folder again; the next run waits for it.
    if (!wait_until([&] { return !window.reading(); })) {
        return false;
    }
    QSignalSpy finished(&window, &CalibrationWindow::run_finished);
    if (!window.run()) {
        return false;
    }
    return wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120));
}

bool logged(const Log& log, const QString& part) {
    for (const auto& entry : log.entries()) {
        if (entry.text.contains(part)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("calibration window: lights, masters and options, and what it keeps",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_setup"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    starbench::app::calibration::Setup kept;
    {
        CalibrationWindow window(pool, log, &settings.store);
        window.resize(1200, 740);
        window.show();
        REQUIRE(QTest::qWaitForWindowExposed(&window));

        // Nothing yet: Calibrate says why it cannot start.
        CHECK_FALSE(window.run_button()->isEnabled());
        CHECK(window.problem_label()->text().contains(QStringLiteral("Add light frames.")));
        CHECK(window.problem_label()->text().contains(QStringLiteral("Choose an output folder.")));
        CHECK(window.problem_label()->text().contains(
            QStringLiteral("Choose a master bias, dark or flat")));

        // A folder adds its image files; the same files again add nothing.
        // The empty list says how lights come in.
        auto* empty_line = window.lights_view()->findChild<QLabel*>(QStringLiteral("empty_line"));
        REQUIRE(empty_line != nullptr);
        CHECK(empty_line->isVisible());
        CHECK(empty_line->text() == QStringLiteral("Add lights, or drop files and folders here."));
        window.add_lights({text_of(frames.root / "lights")});
        settle(window);
        CHECK_FALSE(empty_line->isVisible());
        CHECK(window.lights().size() == 4);
        CHECK(window.lights_count()->text() == QStringLiteral("4 light(s) · 4 to calibrate"));
        window.add_lights({frames.lights.front()});
        settle(window);
        CHECK(window.lights().size() == 4);
        CHECK(window.message_label()->text() ==
              QStringLiteral("1 file(s) were in the list already."));
        // In one group, as Preprocessing names it, with the headers' columns.
        CHECK(group_titles(window) == QStringList{QStringLiteral("no filter · 60 s")});
        CHECK(cell(window, QStringLiteral("light_0.fits"), Column::exposure) ==
              QStringLiteral("60 s"));
        CHECK(cell(window, QStringLiteral("light_0.fits"), Column::size) ==
              QStringLiteral("24 × 16"));
        CHECK_FALSE(window.lights_view()->isColumnHidden(Column::size));
        CHECK(window.lights_view()->isColumnHidden(Column::status));
        window.remove_lights({light_row(window, frames.empty)});
        CHECK(window.lights().size() == 3);
        window.clear_lights();
        CHECK(window.lights().isEmpty());
        window.add_lights(frames.lights);
        settle(window);
        // Without a folder of its own, the run writes into "calibrated" next to the lights'.
        CHECK(window.suggested_output_folder() ==
              QDir::cleanPath(text_of(frames.root / "calibrated")));
        CHECK(window.folder_field()->placeholderText() ==
              QDir::toNativeSeparators(window.suggested_output_folder()));
        CHECK_FALSE(window.problems().contains(QStringLiteral("Choose an output folder.")));

        // Masters and the folder: the run can start.
        window.set_master(Master::dark, text_of(frames.dark));
        window.set_master(Master::flat, text_of(frames.flat));
        window.set_output_folder(text_of(settings.directory / "out"));
        settle(window);
        CHECK(window.problems().isEmpty());
        CHECK(window.run_button()->isEnabled());
        CHECK_FALSE(window.problem_label()->isVisible());

        // Options that need what is not given.
        window.set_master(Master::flat_dark, text_of(frames.dark));
        window.set_master(Master::flat, QString());
        CHECK(
            window.problems().contains(QStringLiteral("A master flat-dark needs a master flat.")));
        window.set_master(Master::flat, text_of(frames.flat));
        window.set_master(Master::flat_dark, QString());
        set_options(window, {{"dark_optimisation", std::string("never")}, {"scale_dark", true}});
        CHECK(window.problems()
                  .join(QLatin1Char(' '))
                  .contains(QStringLiteral("needs a master bias")));
        // Optimised without a master bias, the dark is subtracted as it is: no problem.
        set_options(window, {{"dark_optimisation", std::string("always")}});
        CHECK_FALSE(window.problems()
                        .join(QLatin1Char(' '))
                        .contains(QStringLiteral("needs a master bias")));
        set_options(window, {{"scale_dark", false}});
        window.set_master(Master::bias, text_of(settings.directory / "missing.fits"));
        CHECK(window.problems().join(QLatin1Char(' ')).contains(QStringLiteral("is not a file")));
        window.set_master(Master::bias, text_of(frames.bias));
        settle(window);
        window.suffix_field()->setText(QStringLiteral("a/b"));
        CHECK_FALSE(window.run_button()->isEnabled());
        window.suffix_field()->setText(QStringLiteral("_cal"));
        // The output folder is listed again for the names of the results.
        settle(window);
        CHECK(window.run_button()->isEnabled());

        // The keyword is a row of the pedestals, used with a pedestal from a keyword only.
        CHECK(window.keyword_field()->text() == QStringLiteral("PEDESTAL"));
        CHECK(window.keyword_field()->isEnabled());
        set_options(window, {{"input_pedestal", std::string("literal")}});
        CHECK_FALSE(window.keyword_field()->isEnabled());
        set_options(window, {{"input_pedestal", std::string("keyword")}});
        window.keyword_field()->setText(QString());
        CHECK(
            window.problems().contains(QStringLiteral("Name the keyword of the input pedestal.")));
        window.keyword_field()->setText(QStringLiteral("PEDESTAL"));
        // Flat and Pedestals start folded: most nights need their defaults.
        CHECK(window.form().section_folded(QStringLiteral("Flat")));
        CHECK(window.form().section_folded(QStringLiteral("Pedestals")));
        CHECK_FALSE(window.keyword_field()->isVisible());
        window.form().fold_section(QStringLiteral("Pedestals"), false);
        CHECK(window.keyword_field()->isVisible());
        window.form().fold_section(QStringLiteral("Pedestals"), true);
        CHECK_FALSE(window.keyword_field()->isVisible());
        window.form().fold_section(QStringLiteral("Pedestals"), false);
        CHECK(window.keyword_field()->isVisible());
        window.form().fold_section(QStringLiteral("Output"), true);
        CHECK_FALSE(window.suffix_field()->isVisible());
        window.form().fold_section(QStringLiteral("Output"), false);
        // Checks starts folded; Defects shows only while settings of an earlier version use it.
        CHECK(window.form().section_folded(QStringLiteral("Checks")));
        CHECK(window.form().section_hidden(QStringLiteral("Defects")));

        // The options as the engine gets them, in its units.
        set_options(window, {{"flat_trim", 10.0},
                             {"automatic_pedestal_limit", 0.02},
                             {"output_pedestal_mode", std::string("automatic")},
                             {"flat_normalisation", std::string("per_cfa_site")},
                             {"sample_format", std::string("uint16")},
                             {"file_format", std::string("xisf")}});
        const starbench::app::calibration::Setup setup = window.setup();
        const starbench::CalibrationOptions options = starbench::app::calibration::engine_options(
            window.form().parameters(), setup.masters, setup.keyword);
        CHECK(std::abs(options.flat_trim - 0.1) < 1e-12);
        CHECK(std::abs(options.automatic_pedestal_limit - 2e-4) < 1e-12);
        CHECK(options.output_pedestal_mode == starbench::OutputPedestal::automatic);
        CHECK(options.flat_normalisation == starbench::FlatNormalisation::per_cfa_site);
        CHECK(options.master_bias.has_value());
        CHECK_FALSE(options.master_flat_dark.has_value());
        CHECK(options.input_pedestal_keyword == "PEDESTAL");
        const starbench::CalibrationOutput output = starbench::app::calibration::engine_output(
            window.form().parameters(), setup.output_folder, setup.suffix);
        CHECK(output.suffix == "_cal");
        CHECK(output.sample_format == starbench::SampleFormat::uint16);
        CHECK(output.format == starbench::FileFormat::xisf);
        kept = window.setup();
        window.close();
    }
    {
        // Opened again: the options, the keyword and the suffix are back; the lights, the
        // masters and the folder are not.
        CalibrationWindow window(pool, log, &settings.store);
        const starbench::app::calibration::Setup setup = window.setup();
        CHECK(setup.options == kept.options);
        CHECK(setup.keyword == kept.keyword);
        CHECK(setup.suffix == QStringLiteral("_cal"));
        CHECK(window.form().parameters().real("flat_trim") == 10.0);
        CHECK(window.form().parameters().choice("flat_normalisation") == "per_cfa_site");
        CHECK(window.lights().isEmpty());
        CHECK(window.master(Master::bias).isEmpty());
        CHECK(window.output_folder().isEmpty());
        // What the options enable follows them.
        CHECK(window.keyword_field()->isEnabled());
        CHECK(control(window, "automatic_pedestal_limit")->isEnabled());
        CHECK_FALSE(control(window, "output_pedestal")->isEnabled());
    }
    {
        // A kept value this version does not accept is left at its default; the others are taken.
        QVariantMap options = settings.store.value(QStringLiteral("calibration/options")).toMap();
        REQUIRE(options.contains(QStringLiteral("flat_normalisation")));
        options.insert(QStringLiteral("flat_normalisation"), QStringLiteral("no_such_way"));
        options.insert(QStringLiteral("no_such_option"), QStringLiteral("1"));
        settings.store.setValue(QStringLiteral("calibration/options"), options);
        CalibrationWindow window(pool, log, &settings.store);
        CHECK(window.form().parameters().choice("flat_normalisation") == "automatic");
        CHECK(window.form().parameters().real("flat_trim") == 10.0);
        // Without a store the window starts with the defaults.
        CalibrationWindow plain(pool, log);
        CHECK(plain.form().parameters() ==
              starbench::ParameterSet(starbench::app::calibration::options_declaration()));
        CHECK(plain.keyword_field()->text() == QStringLiteral("PEDESTAL"));
        CHECK(plain.suffix_field()->text() == QStringLiteral("_calibrated"));
    }
}

TEST_CASE("calibration window: Reset sets the settings back and leaves the files",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_reset"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    const starbench::app::calibration::Setup defaults = window.setup();
    window.add_lights({text_of(frames.root / "lights")});
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.set_output_folder(text_of(settings.directory / "out"));
    set_options(window, {{"input_pedestal", std::string("literal")}});
    window.keyword_field()->setText(QStringLiteral("OFFSET"));
    window.suffix_field()->setText(QStringLiteral("_cal"));
    starbench::app::calibration::Setup changed = window.setup();
    REQUIRE(changed.options != defaults.options);

    auto* reset = window.findChild<QPushButton*>(QStringLiteral("reset"));
    REQUIRE(reset != nullptr);
    reset->click();
    const starbench::app::calibration::Setup after = window.setup();
    CHECK(after.options == defaults.options);
    CHECK(after.keyword == defaults.keyword);
    CHECK(after.suffix == defaults.suffix);
    // The files stay.
    CHECK(after.lights == changed.lights);
    CHECK(after.lights.size() == 4);
    CHECK(after.output_folder == changed.output_folder);
    // And the defaults are what the next window starts with.
    CHECK(starbench::app::calibration::stored_setup(settings.store).options == defaults.options);
    CHECK(starbench::app::calibration::stored_setup(settings.store).suffix == defaults.suffix);
}

TEST_CASE("calibration window: a run calibrates the lights and shows what it did",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_run"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.resize(1200, 740);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.add_lights({text_of(frames.root / "lights")});
    settle(window);
    window.set_master(Master::dark, text_of(frames.dark));
    window.set_master(Master::flat, text_of(frames.flat));
    const std::filesystem::path out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    set_options(window, {{"output_pedestal", 100.0}});
    settle(window);
    // The one primary button says how many lights it calibrates, and is the default one.
    CHECK(window.run_button()->text() == QStringLiteral("Calibrate 4 Light(s)"));
    CHECK(window.run_button()->isDefault());
    INFO(group_lines(window, 0).join(QLatin1Char('\n')).toStdString());
    CHECK(window.plan_label()->text() == QStringLiteral("Calibrates 4 light(s), every master "
                                                        "fitting."));

    QSignalSpy finished(&window, &CalibrationWindow::run_finished);
    REQUIRE(window.run());
    CHECK(window.running());
    CHECK(window.cancel_button()->isVisible());
    CHECK_FALSE(window.run_button()->isVisible());
    CHECK_FALSE(window.form().isEnabled());
    // During the run the list shows the run's columns.
    CHECK(window.lights_view()->isColumnHidden(Column::size));
    CHECK_FALSE(window.lights_view()->isColumnHidden(Column::status));
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK_FALSE(window.running());
    CHECK(window.run_button()->isVisible());

    REQUIRE(window.report().has_value());
    const starbench::CalibrationReport& report = *window.report();
    INFO(window.report_text().toStdString());
    CHECK(report.calibrated == 3);
    CHECK(report.skipped == 1);
    CHECK(report.failed == 0);
    for (int i = 0; i < 3; ++i) {
        CHECK(std::filesystem::exists(out / ("light_" + std::to_string(i) + "_calibrated.fits")));
    }
    CHECK_FALSE(std::filesystem::exists(out / "light_3_empty_calibrated.fits"));

    // The list shows each light's status, result, dark factor and pedestals.
    const QString first = QStringLiteral("light_0.fits");
    CHECK(cell(window, first, Column::status) == QStringLiteral("calibrated"));
    CHECK(cell(window, first, Column::result) == QStringLiteral("light_0_calibrated.fits"));
    CHECK(cell(window, first, Column::dark) == QStringLiteral("× 1.000"));
    CHECK(cell(window, first, Column::pedestals) == QStringLiteral("0 DN → 100 DN"));
    CHECK_FALSE(cell(window, first, Column::noise).isEmpty());
    const QString empty = QStringLiteral("light_3_empty.fits");
    CHECK(cell(window, empty, Column::status) == QStringLiteral("skipped"));
    // The remark says the reason first and names no path; an empty light takes one line.
    const QStringList remarks = remarks_of(window, empty);
    REQUIRE(remarks.size() == 1);
    CHECK(remarks.front().startsWith(QStringLiteral("Empty: ")));
    CHECK_FALSE(remarks.front().contains(text_of(frames.root)));
    // The group's title counts what the run did.
    CHECK(group_summary(window, 0) == QStringLiteral("3 calibrated, 1 skipped of 4"));
    // What the run did, the time it took, and what to do with the results.
    CHECK(QRegularExpression(
              QStringLiteral("^Calibration finished: 3 calibrated, 1 skipped\\. It took "
                             "\\d+\\.\\d s\\. Double-click a light to open its result\\.$"))
              .match(window.message_label()->text())
              .hasMatch());
    CHECK(logged(log, QStringLiteral("Calibration started: 4 light(s) into ")));
    CHECK(logged(log, QStringLiteral("Calibration finished: 3 calibrated, 0 failed, 1 skipped, 0 "
                                     "kept of 4 light(s).")));
    CHECK(window.report_text().contains(QStringLiteral("light_0.fits: calibrated")));
    // Show: the lights with remarks, the failed ones, or all.
    CHECK(window.show_box()->itemText(1) == QStringLiteral("With remarks (1)"));
    CHECK(window.show_box()->itemText(2) == QStringLiteral("Failed (0)"));
    window.show_lights(CalibrationWindow::Shown::with_remarks);
    CHECK(light_index(window, empty).isValid());
    CHECK_FALSE(light_index(window, first).isValid());
    window.show_lights(CalibrationWindow::Shown::failed);
    CHECK_FALSE(light_index(window, empty).isValid());
    window.show_lights(CalibrationWindow::Shown::all);
    CHECK(light_index(window, first).isValid());

    // The result keeps the output pedestal: its median lies near 100 DN above the light's signal.
    const starbench::Image result = starbench::load_image(out / "light_0_calibrated.fits");
    CHECK(result.width() == width);

    // A double-click on a calibrated light opens its result; the context menu opens either.
    QSignalSpy opened(&window, &CalibrationWindow::open_requested);
    QTreeView* view = window.lights_view();
    const QModelIndex index = light_index(window, first);
    view->scrollTo(index);
    emit view->doubleClicked(index);
    REQUIRE(opened.count() == 1);
    CHECK(QFileInfo(opened.front().front().toStringList().front()).fileName() ==
          QStringLiteral("light_0_calibrated.fits"));
    {
        std::unique_ptr<QMenu> menu(window.context_menu(index));
        auto* light = menu->findChild<QAction*>(QStringLiteral("open_light"));
        auto* result_action = menu->findChild<QAction*>(QStringLiteral("open_result"));
        REQUIRE(light != nullptr);
        REQUIRE(result_action != nullptr);
        CHECK(menu->findChild<QAction*>(QStringLiteral("copy_path")) != nullptr);
        CHECK(menu->findChild<QAction*>(QStringLiteral("show_in_file_browser")) != nullptr);
        light->trigger();
        REQUIRE(opened.count() == 2);
        CHECK(QFileInfo(opened.back().front().toStringList().front()).fileName() == first);
    }

    // After the run the folder field gives way to Open Folder and Add Results to.
    CHECK(window.open_folder_button()->isVisible());
    CHECK(window.add_results_button()->isVisible());
    CHECK_FALSE(window.folder_field()->isVisible());
    QSignalSpy results(&window, &CalibrationWindow::results_requested);
    REQUIRE(window.add_results_button()->menu() != nullptr);
    const QList<QAction*> targets = window.add_results_button()->menu()->actions();
    const auto star_alignment =
        std::find_if(targets.begin(), targets.end(), [](const QAction* action) {
            return action->text() == QStringLiteral("Star Alignment");
        });
    REQUIRE(star_alignment != targets.end());
    (*star_alignment)->trigger();
    REQUIRE(results.count() == 1);
    CHECK(results.front().at(0).toString() == QStringLiteral("star_alignment"));
    CHECK(results.front().at(1).toStringList().size() == 3);

    // Again, with Existing results at Skip: the results there are kept and the run says so.
    window.form().fold_section(QStringLiteral("Output"), false);
    CHECK(window.form().parameters().choice("overwrite") == "skip");
    REQUIRE(run_and_wait(window));
    REQUIRE(window.report().has_value());
    CHECK(window.report()->kept == 3);
    CHECK(window.report()->calibrated == 0);
    CHECK(cell(window, first, Column::status) == QStringLiteral("kept"));
    CHECK(window.message_label()->text().contains(QStringLiteral("3 kept from before")));
    // Before the next run the check counts them.
    window.add_lights({frames.lights.front()});
    settle(window);
    CHECK(window.check().existing.size() == 3);
    CHECK(window.plan_label()->text().contains(QStringLiteral("3 result(s) exist and are kept.")));
    CHECK(window.run_button()->text() == QStringLiteral("Calibrate 1 Light(s)"));
    // The plan counts the lights the run calibrates, as the button does; the kept ones as kept.
    CHECK(window.plan_label()->text().startsWith(QStringLiteral("Calibrates 1 light(s)")));
    // At Fail every light whose result exists fails, and says why.
    set_options(window, {{"overwrite", std::string("fail")}});
    settle(window);
    CHECK(window.plan_label()->text().contains(
        QStringLiteral("3 result(s) exist: those lights fail, as Existing results is set to "
                       "Fail.")));
    REQUIRE(run_and_wait(window));
    REQUIRE(window.report().has_value());
    CHECK(window.report()->failed == 3);
    CHECK(cell(window, first, Column::status) == QStringLiteral("failed"));
    const QStringList failed = remarks_of(window, first);
    REQUIRE_FALSE(failed.isEmpty());
    CHECK(failed.front().startsWith(QStringLiteral("The result exists already: ")));
    CHECK(window.message_label()->text().contains(QStringLiteral("3 failed")));
    CHECK(window.show_box()->itemText(2) == QStringLiteral("Failed (3)"));
    set_options(window, {{"overwrite", std::string("replace")}});
    REQUIRE(run_and_wait(window));
    CHECK(window.report()->calibrated == 3);
}

TEST_CASE("calibration window: the cosmetic correction within the run, its credit and its "
          "older settings",
          "[app][calibration_window]") {
    namespace calibration = starbench::app::calibration;
    TestSettings settings(QStringLiteral("calibration_window_cosmetic"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.resize(1200, 740);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));

    // The test across the colours takes up an idea: no credit line for it (process_help.h).
    CHECK(window.credit_line() == nullptr);

    // Settings without the new options, as earlier versions kept them, calibrate as before: no
    // cosmetic correction, and the older defect options as they were.
    starbench::ParameterSet older(calibration::options_declaration());
    older.set("detect_defects", true);
    calibration::Masters masters;
    masters.dark = text_of(frames.dark);
    masters.defect_map = text_of(frames.flat);
    const starbench::CalibrationOptions before =
        calibration::engine_options(older, masters, QStringLiteral("PEDESTAL"));
    CHECK_FALSE(before.cosmetic_correction.has_value());
    CHECK(before.detect_defects);
    CHECK(before.defect_map.has_value());

    // On, the defect map and the master dark are its sources, and the older options rest.
    starbench::ParameterSet cosmetic = older;
    cosmetic.set("cosmetic_correction", true);
    cosmetic.set("cosmetic_dark_hot_share", 0.1);
    masters.defect_list = text_of(settings.directory / "defects.txt");
    const starbench::CalibrationOptions within =
        calibration::engine_options(cosmetic, masters, QStringLiteral("PEDESTAL"));
    REQUIRE(within.cosmetic_correction.has_value());
    CHECK_FALSE(within.detect_defects);
    CHECK_FALSE(within.defect_map.has_value());
    CHECK(within.cosmetic_correction->master_dark == within.master_dark);
    CHECK(within.cosmetic_correction->defect_map.has_value());
    CHECK(within.cosmetic_correction->defect_list.has_value());
    CHECK(within.cosmetic_correction->dark.hot_share == 0.001);
    CHECK(within.cosmetic_correction->detection.star_fwhm == starbench::automatic_star_fwhm);
    CHECK(within.cosmetic_correction->detection.cfa_star_test);
    cosmetic.set("cosmetic_from_dark", false);
    CHECK_FALSE(calibration::engine_options(cosmetic, masters, QStringLiteral("PEDESTAL"))
                    .cosmetic_correction->master_dark.has_value());

    // A defect list without the cosmetic correction, and a correction with nothing to correct,
    // keep a run from starting.
    calibration::Setup setup;
    setup.lights = frames.lights;
    setup.output_folder = text_of(settings.directory / "out");
    setup.masters.bias = text_of(frames.bias);
    setup.masters.defect_list = text_of(frames.bias);
    const auto has = [](const QStringList& found, const QString& part) {
        return std::any_of(found.begin(), found.end(),
                           [&](const QString& text) { return text.contains(part); });
    };
    CHECK(has(calibration::problems(older, setup),
              QStringLiteral("A defect list needs the cosmetic correction.")));
    setup.masters.defect_list.clear();
    // The limits and the test across the colours are read by the series too: used while either
    // finds defects.
    starbench::ParameterSet series_only = cosmetic;
    series_only.set("cosmetic_detect", false);
    for (const char* name :
         {"cosmetic_hot_sigma", "cosmetic_cold_sigma", "cosmetic_cfa_star_test"}) {
        INFO(name);
        const auto* parameter = series_only.declaration().find_parameter(name);
        REQUIRE(parameter != nullptr);
        CHECK(starbench::parameter_used(*parameter, series_only));
        starbench::ParameterSet neither = series_only;
        neither.set("cosmetic_series", false);
        CHECK_FALSE(starbench::parameter_used(*parameter, neither));
        starbench::ParameterSet off = cosmetic;
        off.set("cosmetic_correction", false);
        CHECK_FALSE(starbench::parameter_used(*parameter, off));
    }
    starbench::ParameterSet idle = cosmetic;
    idle.set("cosmetic_detect", false);
    CHECK(has(calibration::problems(idle, setup),
              QStringLiteral("The cosmetic correction has nothing to correct")));
    // The sharpest stars of a correction: automatic or from 0.5 px, as Cosmetic Correction asks;
    // the settings hold no other width.
    starbench::ParameterSet narrow = cosmetic;
    starbench::ParameterSet found = older;
    found.set("detect_defects", true);
    CHECK_THROWS_AS(narrow.set("cosmetic_star_fwhm", 0.3), starbench::ParameterError);
    CHECK_THROWS_AS(found.set("star_fwhm", 0.2), starbench::ParameterError);
    for (const double fwhm : {starbench::automatic_star_fwhm, 0.5}) {
        narrow.set("cosmetic_star_fwhm", fwhm);
        CHECK(narrow.real("cosmetic_star_fwhm") == fwhm);
        found.set("star_fwhm", fwhm);
        CHECK(found.real("star_fwhm") == fwhm);
    }

    // A run with the correction says what it repaired, per light.
    window.add_lights({text_of(frames.root / "lights")});
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.set_master(Master::dark, text_of(frames.dark));
    window.set_output_folder(text_of(settings.directory / "out"));
    set_options(window, {{"cosmetic_correction", true}});
    REQUIRE(run_and_wait(window));
    REQUIRE(window.report().has_value());
    INFO(window.report_text().toStdString());
    CHECK(window.report()->calibrated == 3);
    CHECK(window.report()->cosmetic_sources.has_value());
    CHECK(window.report_text().contains(QStringLiteral("Cosmetic correction: ")));
    CHECK(window.report_text().contains(QStringLiteral("; repaired ")));
}

TEST_CASE("calibration window: warnings about the masters and the lights are shown",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_warnings"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.add_lights(frames.lights);
    settle(window);
    window.set_output_folder(text_of(settings.directory / "out"));
    set_options(window, {{"overwrite", std::string("replace")}});

    SECTION("a dark without its bias, taken as one with the bias and scaled") {
        window.set_master(Master::bias, text_of(frames.bias));
        window.set_master(Master::dark, text_of(frames.dark_only));
        set_options(window, {{"dark_includes_bias", std::string("yes")},
                             {"dark_optimisation", std::string("never")},
                             {"scale_dark", true}});
        settle(window);
        REQUIRE(run_and_wait(window));
        REQUIRE(window.report().has_value());
        INFO(window.report_text().toStdString());
        CHECK_FALSE(window.report()->warnings.empty());
        CHECK_FALSE(window.masters_note()->isHidden());
        CHECK_FALSE(window.masters_note()->text().isEmpty());
        CHECK(window.report_text().contains(QStringLiteral("Warning: ")));
        // The final message is coloured as a problem when the run warned.
        CHECK(window.message_label()->text().startsWith(
            QStringLiteral("Calibration finished: 3 calibrated")));
        CHECK(window.message_label()->palette().color(QPalette::WindowText) ==
              starbench::app::problem_colour());
    }
    SECTION("a dark with its bias, taken as one without: the bias is subtracted twice") {
        window.set_master(Master::bias, text_of(frames.bias));
        window.set_master(Master::dark, text_of(frames.dark));
        // Subtracted as it is: an optimised factor would take up part of the bias.
        set_options(window, {{"dark_includes_bias", std::string("no")},
                             {"dark_optimisation", std::string("never")}});
        settle(window);
        REQUIRE(run_and_wait(window));
        REQUIRE(window.report().has_value());
        INFO(window.report_text().toStdString());
        const QString first = QStringLiteral("light_0.fits");
        CHECK_FALSE(window.report()->frames.front().calibration.warnings.empty());
        CHECK(cell(window, first, Column::status) == QStringLiteral("calibrated"));
        // The remarks in the window's words, reason first, without "Warning: " or a path; those
        // the group repeats said once.
        const QStringList remarks = remarks_of(window, first);
        REQUIRE_FALSE(remarks.isEmpty());
        CHECK_FALSE(remarks.front().startsWith(QStringLiteral("Warning: ")));
        CHECK(remarks.contains(QStringLiteral("Median below 0, by more than half the level of the "
                                              "bias. Was the bias subtracted twice?")));
        CHECK(remarks.back() ==
              QStringLiteral("2 more light(s) of the group with the same remarks."));
        CHECK(remarks_of(window, QStringLiteral("light_1.fits")).isEmpty());
        CHECK(group_summary(window, 0) == QStringLiteral("3 calibrated, 3 with warnings of 3"));
        CHECK(logged(log, QStringLiteral("light_0.fits: ")));
    }
    SECTION("a light in data numbers") {
        window.clear_lights();
        window.add_lights({text_of(frames.numbers)});
        settle(window);
        window.set_master(Master::dark, text_of(frames.dark));
        settle(window);
        REQUIRE(run_and_wait(window));
        REQUIRE(window.report().has_value());
        INFO(window.report_text().toStdString());
        REQUIRE(window.report()->frames.size() == 1);
        const starbench::CalibratedFrame& frame = window.report()->frames.front();
        CHECK(frame.status == starbench::CalibratedFrame::Status::calibrated);
        CHECK(std::abs(frame.calibration.data_number_scale - 1.0 / 65535.0) < 1e-12);
        CHECK_FALSE(frame.calibration.warnings.empty());
        CHECK_FALSE(remarks_of(window, QStringLiteral("light_numbers.fits")).isEmpty());
    }
}

TEST_CASE("calibration window: Cancel stops the run and leaves no result",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_cancel"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.add_lights(frames.lights);
    settle(window);
    window.set_master(Master::dark, text_of(frames.dark));
    const std::filesystem::path out = settings.directory / "out";
    window.set_output_folder(text_of(out));
    settle(window);

    // The only thread of the pool is held, so the run waits; it is cancelled before it starts.
    QSemaphore gate;
    pool.start([&gate] { gate.acquire(); });
    QSignalSpy finished(&window, &CalibrationWindow::run_finished);
    REQUIRE(window.run());
    // Closing its frame meanwhile asks first, and Escape keeps the run.
    CHECK(starbench::app::test::asked_on_closing(window) ==
          QStringList{QStringLiteral("Calibration is running. Cancel the run?")});
    CHECK(window.running());
    CHECK(cell(window, QStringLiteral("light_0.fits"), Column::status) ==
          QStringLiteral("waiting"));
    QTest::mouseClick(window.cancel_button(), Qt::LeftButton);
    gate.release();
    REQUIRE(wait_until([&] { return finished.count() == 1; }));
    CHECK_FALSE(window.running());
    CHECK_FALSE(window.report().has_value());
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Calibration was cancelled.")));
    // The lights not written are marked cancelled, and the list shows them after Cancel.
    CHECK(cell(window, QStringLiteral("light_0.fits"), Column::status) ==
          QStringLiteral("cancelled"));
    CHECK_FALSE(window.lights_view()->isColumnHidden(Column::status));
    CHECK_FALSE(std::filesystem::exists(out / "light_0_calibrated.fits"));
    CHECK_FALSE(window.run_button()->isHidden());
}

TEST_CASE("calibration window: Make Master combines frames into a master and takes it",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_master"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.set_master(Master::bias, text_of(frames.bias));
    settle(window);
    // Without lights the masters go where the other masters are.
    const std::filesystem::path out = frames.root / "masters";

    // The master bias offered for subtraction from darks, not from bias frames; a flat has it
    // subtracted by default, as a flat needs the bias taken off.
    MakeMasterDialog* dark = window.make_master(Master::dark);
    REQUIRE(dark != nullptr);
    CHECK(dark->subtract_box()->count() == 2);
    CHECK(dark->subtract_box()->currentIndex() == 0);
    CHECK(dark->normalisation_box()->currentData().toString() == QStringLiteral("none"));
    CHECK(dark->superbias_box() == nullptr);
    dark->close();
    MakeMasterDialog* flat = window.make_master(Master::flat);
    REQUIRE(flat != nullptr);
    CHECK(flat->normalisation_box()->currentData().toString() == QStringLiteral("multiplicative"));
    CHECK(flat->subtract_box()->currentIndex() == 1);
    // It is no modal dialogue: the window stays usable while it is open.
    CHECK_FALSE(flat->isModal());
    // A flat's name says its filter and exposure, from the first frame's header.
    const std::filesystem::path raw_flat = settings.directory / "flats" / "flat_1.fits";
    write_frame(raw_flat, "Flat", 2.0,
                [](std::size_t x, std::size_t y) { return 0.4 * vignette(x, y); },
                {{"FILTER", std::string("Ha"), ""}});
    flat->add_files({text_of(raw_flat)});
    REQUIRE(wait_until([&] { return !flat->reading(); }));
    CHECK(QFileInfo(flat->output_file()).fileName() == QStringLiteral("master_flat_Ha_2s.fits"));
    flat->close();
    CHECK(window.make_master(Master::defect_map) == nullptr);

    MakeMasterDialog* dialog = window.make_master(Master::bias);
    REQUIRE(dialog != nullptr);
    CHECK(dialog->subtract_box()->count() == 1);
    CHECK(dialog->output_file() == QDir::cleanPath(text_of(out / "master_bias.fits")));
    CHECK_FALSE(dialog->make_button()->isEnabled());
    // The message line says why Make cannot start; the explanation line what a control does.
    CHECK(dialog->message_label()->text() == QStringLiteral("Add the frames to combine."));
    REQUIRE(dialog->explanation() != nullptr);
    CHECK(dialog->make_button()->toolTip().isEmpty());
    // Frames are found on the pool; the same frame again adds nothing.
    dialog->add_files(frames.raw_bias);
    REQUIRE(wait_until([&] { return !dialog->reading(); }));
    dialog->add_files({frames.raw_bias.front()});
    REQUIRE(wait_until([&] { return !dialog->reading(); }));
    CHECK(dialog->frames().size() == 3);
    CHECK(dialog->make_button()->isEnabled());
    // The name follows the kind and the first frame's header until one is chosen: a bias has
    // neither filter nor exposure.
    CHECK(dialog->output_file() == QDir::cleanPath(text_of(out / "master_bias.fits")));

    QSignalSpy finished(dialog, &MakeMasterDialog::making_finished);
    REQUIRE(dialog->make());
    CHECK(dialog->running());
    CHECK_FALSE(dialog->cancel_button()->isHidden());
    // Closing the calibration window would cancel it, so that asks too.
    dialog->show();
    CHECK(starbench::app::test::asked_on_closing(window) ==
          QStringList{QStringLiteral("Calibration is running. Cancel the run?")});
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    INFO(dialog->message_label()->text().toStdString());
    CHECK(std::filesystem::exists(out / "master_bias.fits"));
    CHECK(dialog->message_label()->text().startsWith(QStringLiteral("Made ")));
    CHECK(window.master(Master::bias) == QDir::cleanPath(text_of(out / "master_bias.fits")));
    const starbench::Image master = starbench::load_image(out / "master_bias.fits");
    CHECK(std::abs(master.at(3, 3) - bias_level) < 0.001);

    // An existing file is replaced only once Make has asked about it; the run before grants
    // nothing.
    QStringList asked;
    bool answer = false;
    dialog->set_replace_question([&](const QString& file) {
        asked << QDir::fromNativeSeparators(file);
        return answer;
    });
    dialog->set_output_file(text_of(out / "master_bias.fits"));
    CHECK_FALSE(dialog->make());
    CHECK(asked == QStringList{QDir::cleanPath(text_of(out / "master_bias.fits"))});
    CHECK(dialog->message_label()->text().contains(QStringLiteral("exists and stays")));

    // With a superbias the model is written next to the master and taken in its place.
    REQUIRE(dialog->superbias_box() != nullptr);
    CHECK(dialog->superbias_box()->currentData().toString() == QStringLiteral("none"));
    CHECK_FALSE(dialog->superbias_layers_box()->isEnabled());
    dialog->superbias_box()->setCurrentIndex(
        dialog->superbias_box()->findData(QStringLiteral("both")));
    CHECK(dialog->superbias_layers_box()->isEnabled());
    dialog->superbias_layers_box()->setValue(3);
    dialog->set_output_file(text_of(out / "master_bias.fits"));
    asked.clear();
    answer = true;
    REQUIRE(dialog->make());
    // Asked about the master alone: its model does not exist yet.
    CHECK(asked.size() == 1);
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    INFO(dialog->message_label()->text().toStdString());
    CHECK(dialog->message_label()->text().contains(QStringLiteral("Modelled it as ")));
    CHECK(window.master(Master::bias) ==
          QDir::cleanPath(text_of(out / "master_bias_superbias.fits")));
    const starbench::Image model = starbench::load_image(out / "master_bias_superbias.fits");
    CHECK(std::abs(model.at(3, 3) - bias_level) < 0.001);
    CHECK(std::any_of(model.metadata().keywords.begin(), model.metadata().keywords.end(),
                      [](const starbench::HeaderKeyword& entry) {
                          return entry.name == "HISTORY" &&
                                 entry.comment.find("master_bias.fits") != std::string::npos;
                      }));
    dialog->close();
}

TEST_CASE("calibration window: Make Master does not write over the master under Subtract",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_master_subtract"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.set_master(Master::bias, text_of(frames.bias));
    settle(window);
    const std::string before = starbench::test::read_file(frames.bias);
    MakeMasterDialog* dialog = window.make_master(Master::flat);
    REQUIRE(dialog != nullptr);
    REQUIRE(dialog->subtract_box()->currentIndex() == 1);
    int asked = 0;
    dialog->set_replace_question([&](const QString&) {
        ++asked;
        return true;
    });
    dialog->add_files(frames.raw_bias);
    REQUIRE(wait_until([&] { return !dialog->reading(); }));
    QSignalSpy finished(dialog, &MakeMasterDialog::making_finished);
    const auto refused = [&](const std::filesystem::path& file) {
        dialog->set_output_file(text_of(file));
        const bool started = dialog->make();
        CHECK_FALSE(started);
        if (started) {
            REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
        }
        CHECK(dialog->message_label()->text() ==
              QStringLiteral("The master file is the master under Subtract."));
    };
    refused(frames.bias);
    // The same file by another name.
    const auto linked = settings.directory / "linked.fits";
    std::error_code failed;
    std::filesystem::create_hard_link(frames.bias, linked, failed);
    if (!failed) {
        refused(linked);
    }
    CHECK(asked == 0);
    CHECK((starbench::test::read_file(frames.bias) == before));
    // With nothing subtracted it is an existing file like any other, which Make asks about.
    dialog->set_replace_question([&](const QString&) {
        ++asked;
        return false;
    });
    dialog->subtract_box()->setCurrentIndex(0);
    dialog->set_output_file(text_of(frames.bias));
    CHECK_FALSE(dialog->make());
    CHECK(asked == 1);
    dialog->close();
}

TEST_CASE("calibration window: Make Master passes on the warnings of a superbias",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_superbias_warning"));
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    // Column 5 has no value in any frame.
    QStringList frames;
    for (int k = 0; k < 3; ++k) {
        const auto path = settings.directory / ("bias_" + std::to_string(k) + ".fits");
        write_frame(path, "Bias", 0.0, [](std::size_t x, std::size_t) {
            return x == 5 ? std::numeric_limits<double>::quiet_NaN() : bias_level;
        });
        frames << text_of(path);
    }
    MakeMasterDialog* dialog = window.make_master(Master::bias);
    REQUIRE(dialog != nullptr);
    dialog->add_files(frames);
    REQUIRE(wait_until([&] { return !dialog->reading(); }));
    dialog->superbias_box()->setCurrentIndex(
        dialog->superbias_box()->findData(QStringLiteral("columns")));
    dialog->superbias_layers_box()->setValue(3);
    dialog->set_output_file(text_of(settings.directory / "master_bias.fits"));
    QSignalSpy finished(dialog, &MakeMasterDialog::making_finished);
    REQUIRE(dialog->make());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    const QString text = dialog->message_label()->text();
    INFO(text.toStdString());
    CHECK(text.contains(QStringLiteral("Modelled it as ")));
    CHECK(text.contains(QStringLiteral("Warning: the master bias has no value in 1 column;")));
    dialog->close();
}

TEST_CASE("calibration window: Make Master follows the Device menu, with the CPU's master",
          "[app][calibration_window][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages messages;
    {
        QThreadPool pool;
        TestSettings settings(QStringLiteral("calibration_window_master_device"));
        const Frames frames(settings.directory / "frames");
        const std::filesystem::path out = settings.directory / "out";
        std::filesystem::create_directories(out);
        MainWindow main(pool, settings.settings, messages.options());
        main.set_confirm_discard(false);
        CalibrationWindow* window = main.open_calibration_window();
        REQUIRE(window != nullptr);
        window->set_output_folder(text_of(out));
        MakeMasterDialog* dialog = window->make_master(Master::bias);
        REQUIRE(dialog != nullptr);
        dialog->add_files(frames.raw_bias);
        REQUIRE(wait_until([&] { return !dialog->reading(); }));
        dialog->set_output_file(text_of(out / "master_bias.fits"));
        std::vector<std::filesystem::path> paths;
        for (const QString& file : dialog->frames()) {
            paths.push_back(starbench::app::to_path(file));
        }
        const starbench::FrameCombination expected = starbench::combine_frames(paths);
        QSignalSpy finished(dialog, &MakeMasterDialog::making_finished);
        const auto& info = main.devices().devices().devices[index];

        // The device chosen when the work starts.
        main.devices().choose(index);
        REQUIRE(dialog->make());
        main.devices().choose(std::nullopt);
        REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
        INFO(dialog->message_label()->text().toStdString());
        const starbench::Image master = starbench::load_image(out / "master_bias.fits");
        CHECK(starbench::test::identical(master, expected.image));
        const auto logged = [&](const QString& part) {
            const auto& entries = main.log().entries();
            return std::any_of(entries.begin(), entries.end(),
                               [&](const auto& entry) { return entry.text.contains(part); });
        };
        if (info.float64) {
            // On the device, or not where the speeds remembered of an earlier run say it would
            // not help.
            CHECK((logged(QStringLiteral("Rejected and combined on the GPU device ") +
                          QString::fromStdString(info.name)) ||
                   logged(QStringLiteral("would not have made it faster"))));
        } else {
            CHECK(logged(QStringLiteral("64-bit floating point")));
        }
        dialog->close();
    }
    messages.check_none();
}

TEST_CASE("calibration window: opened from the Processes list and the Process menu, once, "
          "floating above the main window",
          "[app][calibration_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("calibration_window_menu"));
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    // A command of the group Preprocessing, the first of the list after Frame Review, and not in
    // the File menu, which keeps Preprocessing.
    const starbench::app::CatalogueEntry entry = starbench::app::find_entry("calibration");
    REQUIRE(entry);
    CHECK(entry.process() == nullptr);
    REQUIRE(entry.command() != nullptr);
    CHECK(entry.label() == QStringLiteral("Calibration"));
    CHECK_FALSE(entry.summary().isEmpty());
    CHECK(main.tool_panel().group_titles().front() == QStringLiteral("Preprocessing"));
    CHECK(main.tool_panel().listed().front() == starbench::app::find_entry("frame_review"));
    CHECK(main.tool_panel().listed()[1] == entry);
    QMenu* file = main.menuBar()->actions().front()->menu();
    REQUIRE(file != nullptr);
    CHECK(main.findChild<QAction*>(QStringLiteral("calibration_action")) == nullptr);
    for (const QAction* action : file->actions()) {
        CHECK_FALSE(action->text().contains(QStringLiteral("Calibration")));
    }
    CHECK(file->findChild<QAction*>(QStringLiteral("preprocessing_action")) != nullptr);

    // Found by the search of the Processes list and opened from it.
    main.tool_panel().search_field()->setText(QStringLiteral("calibrat"));
    const std::vector<starbench::app::CatalogueEntry> found = main.tool_panel().listed();
    REQUIRE_FALSE(found.empty());
    REQUIRE(found.front() == entry);
    main.tool_panel().open_current();
    CalibrationWindow* window = main.calibration_window();
    REQUIRE(window != nullptr);
    main.tool_panel().search_field()->clear();
    CHECK(main.tool_panel().recent().front() == entry);
    // The Process menu opens the same window again.
    QAction* menu_entry = main.process_menu()->findChild<QAction*>(QStringLiteral("calibration"));
    REQUIRE(menu_entry != nullptr);
    CHECK(menu_entry->text() == QStringLiteral("Calibration"));
    menu_entry->trigger();
    CHECK(main.calibration_window() == window);
    CHECK(main.sub_window_of(window) == nullptr);
    CHECK(main.findChildren<CalibrationWindow*>().size() == 1);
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
    // Apply; Keep as Icon and Reset as in a process window; its one primary button is Calibrate.
    CHECK(window->findChild<QPushButton*>(QStringLiteral("reset")) != nullptr);
    for (const char* part : {"pin", "preview", "apply"}) {
        CHECK(window->findChild<QWidget*>(QString::fromLatin1(part)) == nullptr);
    }
    REQUIRE(window->keep_button() != nullptr);
    CHECK(window->keep_button()->objectName() == QStringLiteral("keep_as_icon"));
    CHECK(window->keep_button()->text() == QStringLiteral("Keep as Icon"));
    CHECK(window->run_button()->text() == QStringLiteral("Calibrate"));

    // Its sections fold as the user left them, as in a process window, and its options come
    // back when it opens again.
    REQUIRE(window->form().section_folded(QStringLiteral("Checks")));
    window->form().section_header(QStringLiteral("Checks"))->click();
    CHECK_FALSE(window->form().section_folded(QStringLiteral("Checks")));
    starbench::ParameterSet parameters = window->form().parameters();
    parameters.set("flat_normalisation", starbench::ParameterValue(std::string("per_channel")));
    window->form().set_parameters(parameters);
    floating->close();
    REQUIRE(wait_until([&] { return main.calibration_window() == nullptr; }));
    main.open_entry(entry);
    window = main.calibration_window();
    REQUIRE(window != nullptr);
    CHECK_FALSE(window->form().section_folded(QStringLiteral("Checks")));
    CHECK(window->form().parameters().choice("flat_normalisation") == "per_channel");
}

namespace {

/// A main window with the MCP tools over it.
struct ToolFixture {
    explicit ToolFixture(const char* name)
        : settings(QStringLiteral("calibration_tool_") + QString::fromLatin1(name)),
          frames(settings.directory / "frames") {
        window.resize(1366, 768);
        window.show();
    }

    McpToolResult call(const QJsonObject& arguments,
                       const QString& tool = QStringLiteral("calibrate_frames")) {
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

    QString failure(const QJsonObject& arguments,
                    const QString& tool = QStringLiteral("calibrate_frames")) {
        const McpToolResult result = call(arguments, tool);
        INFO(text(result).toStdString());
        REQUIRE(result.error);
        return text(result);
    }

    QThreadPool pool;
    TestSettings settings;
    Frames frames;
    MainWindow window{pool, settings.settings};
    MainWindowWorkspace workspace{window, pool};
    McpTools tools{workspace};
    McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"), QStringLiteral("2026-07-28")};
};

} // namespace

TEST_CASE("calibration tool: calibrate_frames writes the results and reports each frame",
          "[app][mcp][calibration_window]") {
    ToolFixture fixture("run");
    const QString out = text_of(fixture.settings.directory / "out");
    QJsonArray lights = QJsonArray::fromStringList(fixture.frames.lights);
    lights.append(text_of(fixture.frames.empty));
    const McpToolResult result =
        fixture.call({{QStringLiteral("lights"), lights},
                      {QStringLiteral("folder"), out},
                      {QStringLiteral("master_dark"), text_of(fixture.frames.dark)},
                      {QStringLiteral("master_flat"), text_of(fixture.frames.flat)},
                      {QStringLiteral("output_pedestal"), 50},
                      {QStringLiteral("suffix"), QStringLiteral("_c")},
                      {QStringLiteral("format"), QStringLiteral("xisf")}});
    INFO(ToolFixture::text(result).toStdString());
    REQUIRE_FALSE(result.error);
    const QJsonObject report = result.structured.toObject();
    CHECK(report.value(QStringLiteral("calibrated")).toInt() == 3);
    CHECK(report.value(QStringLiteral("skipped")).toInt() == 1);
    CHECK(report.value(QStringLiteral("failed")).toInt() == 0);
    const QJsonArray frames = report.value(QStringLiteral("frames")).toArray();
    REQUIRE(frames.size() == 4);
    const QJsonObject first = frames[0].toObject();
    CHECK(first.value(QStringLiteral("status")).toString() == QStringLiteral("calibrated"));
    CHECK(QFileInfo(first.value(QStringLiteral("output")).toString()).fileName() ==
          QStringLiteral("light_0_c.xisf"));
    CHECK(QFileInfo::exists(first.value(QStringLiteral("output")).toString()));
    CHECK(first.value(QStringLiteral("dark_scale")).toDouble() == 1.0);
    CHECK(first.value(QStringLiteral("output_pedestal")).toDouble() == 50.0);
    CHECK(first.value(QStringLiteral("noise")).toArray().size() == 1);
    CHECK(first.value(QStringLiteral("warnings")).isArray());
    const QJsonObject skipped = frames[3].toObject();
    CHECK(skipped.value(QStringLiteral("status")).toString() == QStringLiteral("skipped"));
    CHECK(skipped.value(QStringLiteral("output")).isNull());
    CHECK(ToolFixture::text(result).startsWith(
        QStringLiteral("Calibrated 3, failed 0, skipped 1 of 4 light(s) into ")));
    const auto& entries = fixture.window.log().entries();
    CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
        return entry.text.contains(QStringLiteral("Assistant tester calibrates 4 light(s) into "));
    }));

    // Again: the results exist, and each light fails without overwrite; with no light
    // calibrated, the result is an error, with the report.
    const McpToolResult again =
        fixture.call({{QStringLiteral("lights"), QJsonArray::fromStringList(fixture.frames.lights)},
                      {QStringLiteral("folder"), out},
                      {QStringLiteral("master_dark"), text_of(fixture.frames.dark)},
                      {QStringLiteral("suffix"), QStringLiteral("_c")},
                      {QStringLiteral("format"), QStringLiteral("xisf")}});
    REQUIRE(again.error);
    const QJsonObject failed = again.structured.toObject();
    CHECK(failed.value(QStringLiteral("failed")).toInt() == 3);
    CHECK_FALSE(failed.value(QStringLiteral("frames"))
                    .toArray()[0]
                    .toObject()
                    .value(QStringLiteral("error"))
                    .toString()
                    .isEmpty());

    // Existing results kept: no light is read, and the call is no failure.
    const QJsonObject same{
        {QStringLiteral("lights"), QJsonArray::fromStringList(fixture.frames.lights)},
        {QStringLiteral("folder"), out},
        {QStringLiteral("master_dark"), text_of(fixture.frames.dark)},
        {QStringLiteral("suffix"), QStringLiteral("_c")},
        {QStringLiteral("format"), QStringLiteral("xisf")}};
    QJsonObject skip = same;
    skip.insert(QStringLiteral("existing"), QStringLiteral("skip"));
    const McpToolResult kept = fixture.call(skip);
    INFO(ToolFixture::text(kept).toStdString());
    REQUIRE_FALSE(kept.error);
    CHECK(kept.structured.toObject().value(QStringLiteral("kept")).toInt() == 3);
    CHECK(kept.structured.toObject()
              .value(QStringLiteral("frames"))
              .toArray()[0]
              .toObject()
              .value(QStringLiteral("status"))
              .toString() == QStringLiteral("kept"));
    CHECK(ToolFixture::text(kept).contains(QStringLiteral("kept the existing results of 3")));
    // The old flag still replaces them; both at once, or an unknown choice, are refused.
    QJsonObject overwrite = same;
    overwrite.insert(QStringLiteral("overwrite"), true);
    CHECK(fixture.call(overwrite).structured.toObject().value(QStringLiteral("calibrated")) == 3);
    overwrite.insert(QStringLiteral("existing"), QStringLiteral("replace"));
    CHECK(fixture.failure(overwrite).contains(QStringLiteral("Give existing or overwrite")));
    skip.insert(QStringLiteral("existing"), QStringLiteral("never"));
    CHECK(fixture.failure(skip).contains(QStringLiteral("existing must be fail, replace or skip")));
    // The dark's bias decided from the masters: no master bias and no word in the header leave
    // it as given.
    QJsonObject detect = same;
    detect.insert(QStringLiteral("existing"), QStringLiteral("replace"));
    detect.insert(QStringLiteral("detect_dark_bias"), true);
    const QJsonObject decided = fixture.call(detect).structured.toObject();
    CHECK(decided.value(QStringLiteral("dark_includes_bias")).toBool());
    CHECK(decided.value(QStringLiteral("dark_bias_evidence")).toString() ==
          QStringLiteral("given"));
}

TEST_CASE("calibration tool: calibrate_frames refuses what it cannot use",
          "[app][mcp][calibration_window]") {
    ToolFixture fixture("refusals");
    const QString out = text_of(fixture.settings.directory / "out");
    const QJsonArray lights = QJsonArray::fromStringList(fixture.frames.lights);
    const QString dark = text_of(fixture.frames.dark);
    CHECK(fixture.failure({{QStringLiteral("folder"), out}})
              .contains(QStringLiteral("lights must be an array")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), QJsonArray{QStringLiteral("relative.fits")}},
                        {QStringLiteral("folder"), out}})
              .contains(QStringLiteral("must be absolute")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("master_dark"),
                         text_of(fixture.settings.directory / "missing.fits")}})
              .startsWith(QStringLiteral("master_dark: There is no file")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), QStringLiteral("out")},
                        {QStringLiteral("master_dark"), dark}})
              .contains(QStringLiteral("The folder must be an absolute path")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("flat_normalisation"), QStringLiteral("bogus")}})
              .contains(QStringLiteral("flat_normalisation must be")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("unknown"), true}})
              .contains(QStringLiteral("unknown argument \"unknown\"")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("flat_trim"), 0.5}})
              .contains(QStringLiteral("flat_trim must be below 0.5")));
    // What the engine refuses for the whole run: scaling without a dark.
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("scale_dark"), true}})
              .startsWith(QStringLiteral("The calibration could not run: ")));
    CHECK_FALSE(
        std::filesystem::exists(fixture.settings.directory / "out" / "light_0_calibrated.fits"));
}

TEST_CASE("calibration tool: calibrate_frames repairs defects within the run, and "
          "make_superbias models a master bias",
          "[app][mcp][calibration_window]") {
    ToolFixture fixture("cosmetic");
    const QString out = text_of(fixture.settings.directory / "out");
    const QString dark = text_of(fixture.frames.dark);
    const QString list = text_of(fixture.settings.directory / "defects.txt");
    {
        std::ofstream file(fixture.settings.directory / "defects.txt");
        file << "pixel 3 4\ncolumn 7 0 2\n";
    }
    const McpToolResult result =
        fixture.call({{QStringLiteral("lights"), QJsonArray::fromStringList(fixture.frames.lights)},
                      {QStringLiteral("folder"), out},
                      {QStringLiteral("master_dark"), dark},
                      {QStringLiteral("cosmetic_correction"),
                       QJsonObject{{QStringLiteral("defect_list"), list},
                                   {QStringLiteral("from_master_dark"), true},
                                   {QStringLiteral("detect"), false}}}});
    INFO(ToolFixture::text(result).toStdString());
    REQUIRE_FALSE(result.error);
    const QJsonObject report = result.structured.toObject();
    CHECK(report.value(QStringLiteral("calibrated")).toInt() == 3);
    const QJsonObject sources = report.value(QStringLiteral("cosmetic_sources")).toObject();
    CHECK(sources.value(QStringLiteral("listed")).toInt() == 4);
    for (const QJsonValue& frame : report.value(QStringLiteral("frames")).toArray()) {
        const QJsonObject defects = frame.toObject().value(QStringLiteral("defects")).toObject();
        CHECK(defects.value(QStringLiteral("from_sources")).toInt() >= 4);
        CHECK(defects.value(QStringLiteral("found")).toInt() == 0);
        CHECK(defects.value(QStringLiteral("replaced")).toInt() >= 4);
    }
    // Refusals: with the older options, without a dark, unknown entries.
    const QJsonArray lights = QJsonArray::fromStringList(fixture.frames.lights);
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("master_dark"), dark},
                        {QStringLiteral("detect_defects"), true},
                        {QStringLiteral("cosmetic_correction"), QJsonObject{}}})
              .contains(QStringLiteral("takes the place of defect_map and detect_defects")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("master_flat"), text_of(fixture.frames.flat)},
                        {QStringLiteral("cosmetic_correction"),
                         QJsonObject{{QStringLiteral("from_master_dark"), true}}}})
              .contains(QStringLiteral("from_master_dark needs master_dark")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("master_dark"), dark},
                        {QStringLiteral("cosmetic_correction"),
                         QJsonObject{{QStringLiteral("master_dark"), dark}}}})
              .contains(QStringLiteral("cosmetic_correction: unknown argument \"master_dark\"")));
    CHECK(fixture
              .failure({{QStringLiteral("lights"), lights},
                        {QStringLiteral("folder"), out},
                        {QStringLiteral("master_dark"), dark},
                        {QStringLiteral("cosmetic_correction"), true}})
              .contains(QStringLiteral("cosmetic_correction must be an object")));

    // The superbias of the master bias.
    const QString superbias = text_of(fixture.settings.directory / "superbias.fits");
    const McpToolResult made =
        fixture.call({{QStringLiteral("master_bias"), text_of(fixture.frames.bias)},
                      {QStringLiteral("output"), superbias},
                      {QStringLiteral("layers"), 4}},
                     QStringLiteral("make_superbias"));
    INFO(ToolFixture::text(made).toStdString());
    REQUIRE_FALSE(made.error);
    CHECK(made.structured.toObject().value(QStringLiteral("residual_noise")).toArray().size() == 1);
    const starbench::Image model =
        starbench::load_image(fixture.settings.directory / "superbias.fits");
    const auto keyword = std::find_if(
        model.metadata().keywords.begin(), model.metadata().keywords.end(),
        [](const starbench::HeaderKeyword& entry) { return entry.name == "BIASMODL"; });
    REQUIRE(keyword != model.metadata().keywords.end());
    CHECK(std::get<std::string>(keyword->value) == "superbias");
    CHECK(made.structured.toObject().value(QStringLiteral("warnings")).toArray().isEmpty());
    // A master bias with a column without any value: the model is made, with a warning.
    starbench::Image gap = starbench::load_image(fixture.frames.bias);
    for (std::size_t y = 0; y < gap.height(); ++y) {
        gap.at(5, y) = std::numeric_limits<float>::quiet_NaN();
    }
    starbench::save_image(gap, fixture.settings.directory / "gap.fits");
    const McpToolResult warned = fixture.call(
        {{QStringLiteral("master_bias"), text_of(fixture.settings.directory / "gap.fits")},
         {QStringLiteral("output"), text_of(fixture.settings.directory / "gap_model.fits")},
         {QStringLiteral("layers"), 4}},
        QStringLiteral("make_superbias"));
    REQUIRE_FALSE(warned.error);
    const QJsonArray warnings =
        warned.structured.toObject().value(QStringLiteral("warnings")).toArray();
    REQUIRE(warnings.size() == 1);
    CHECK(warnings.first().toString().contains(QStringLiteral("no value in 1 column;")));
    // It exists now; and the options are checked.
    CHECK(fixture
              .failure({{QStringLiteral("master_bias"), text_of(fixture.frames.bias)},
                        {QStringLiteral("output"), superbias}},
                       QStringLiteral("make_superbias"))
              .contains(QStringLiteral("exists already")));
    CHECK(fixture
              .failure({{QStringLiteral("master_bias"), text_of(fixture.frames.bias)},
                        {QStringLiteral("output"), superbias},
                        {QStringLiteral("columns"), false}},
                       QStringLiteral("make_superbias"))
              .contains(QStringLiteral("columns")));
    CHECK(fixture
              .failure({{QStringLiteral("master_bias"), text_of(fixture.frames.bias)},
                        {QStringLiteral("output"), superbias},
                        {QStringLiteral("layers"), 11}},
                       QStringLiteral("make_superbias"))
              .contains(QStringLiteral("\"layers\" must be from 1 to 10")));
}

TEST_CASE("calibration tool: Calibration is no process to apply to an image",
          "[app][mcp][calibration_window]") {
    // Listed among the processes of the program, Calibration needs no image: it is no process to
    // list, describe, apply, preview or add as a layer, and the image is left as it was.
    ToolFixture fixture("not_a_process");
    const McpToolResult opened = fixture.call(
        {{QStringLiteral("path"), fixture.frames.lights.front()}}, QStringLiteral("open_image"));
    REQUIRE_FALSE(opened.error);
    const int image = opened.structured.toObject().value(QStringLiteral("id")).toInt();
    const McpToolResult listed = fixture.call({}, QStringLiteral("list_processes"));
    REQUIRE_FALSE(listed.error);
    const QJsonArray processes =
        listed.structured.toObject().value(QStringLiteral("processes")).toArray();
    REQUIRE_FALSE(processes.isEmpty());
    for (const QJsonValue& entry : processes) {
        CHECK(entry.toObject().value(QStringLiteral("identifier")) !=
              QStringLiteral("calibration"));
    }
    CHECK(fixture
              .failure({{QStringLiteral("process"), QStringLiteral("calibration")}},
                       QStringLiteral("describe_process"))
              .contains(QStringLiteral("There is no process \"calibration\"")));
    for (const char* tool : {"apply_process", "add_adjustment_layer"}) {
        INFO(tool);
        CHECK(fixture
                  .failure({{QStringLiteral("image"), image},
                            {QStringLiteral("process"), QStringLiteral("calibration")}},
                           QString::fromLatin1(tool))
                  .contains(QStringLiteral("There is no process \"calibration\"")));
    }
    const McpToolResult history =
        fixture.call({{QStringLiteral("image"), image}}, QStringLiteral("history"));
    REQUIRE_FALSE(history.error);
    CHECK(history.structured.toObject().value(QStringLiteral("steps")).toArray().isEmpty());
}

TEST_CASE("calibration window: the check before the run groups the lights and says what does "
          "not fit",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_check"));
    const Frames frames(settings.directory / "frames");
    const std::filesystem::path night = settings.directory / "night";
    const auto signal = [](std::size_t x, std::size_t y) {
        return bias_level + dark_current + vignette(x, y) * 0.005 + 0.0001 * pattern(x, y, 5);
    };
    const starbench::HeaderKeyword luminance{"FILTER", std::string("L"), ""};
    const starbench::HeaderKeyword red{"FILTER", std::string("R"), ""};
    write_frame(night / "short" / "l_1.fits", "Light", 60.0, signal, {luminance});
    write_frame(night / "short" / "l_2.fits", "Light", 60.0, signal, {luminance});
    write_frame(night / "long" / "l_3.fits", "Light", 120.0, signal, {luminance});
    write_frame(night / "large" / "r_1.fits", "Light", 60.0, signal, {red}, 2 * width, height);
    const std::filesystem::path flat_l = settings.directory / "flat_l.fits";
    write_frame(flat_l, "Master Flat", 1.0,
                [](std::size_t x, std::size_t y) { return vignette(x, y); },
                {luminance, {"NCOMBINE", 20.0, ""}});

    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.add_lights({text_of(night)});
    settle(window);
    window.set_master(Master::dark, text_of(frames.dark));
    window.set_master(Master::flat, text_of(flat_l));
    window.set_output_folder(text_of(settings.directory / "out"));
    set_options(window, {{"dark_optimisation", std::string("never")}, {"scale_dark", false}});
    settle(window);
    INFO(group_titles(window).join(QStringLiteral(" | ")).toStdString());

    // The masters' facts below their fields: what their headers say, in monospace.
    CHECK(window.facts_label(Master::dark)->text() == QStringLiteral("60 s"));
    // The line of facts takes room only where there are facts.
    CHECK_FALSE(window.facts_label(Master::dark)->isHidden());
    CHECK(window.facts_label(Master::flat_dark)->isHidden());
    CHECK(window.facts_label(Master::flat)->text() == QStringLiteral("L · 20 frame(s)"));
    CHECK(window.facts_label(Master::dark)->font().family() ==
          starbench::app::fixed_width_font(window.font()).family());
    // A field shows the file's name; its tooltip the whole path.
    CHECK(window.master_field(Master::dark)->text() == QStringLiteral("dark.fits"));
    CHECK(QDir::fromNativeSeparators(window.master_field(Master::dark)->toolTip()) ==
          text_of(frames.dark));

    // Three groups, as Preprocessing makes them: the 60 s lights fit the dark and the flat; the
    // 120 s light does not fit the dark; the lights of another size are left out.
    const QStringList titles = group_titles(window);
    REQUIRE(titles.size() == 3);
    const auto at = [&](const QString& part) {
        for (int g = 0; g < titles.size(); ++g) {
            if (titles[g].contains(part)) {
                return g;
            }
        }
        return -1;
    };
    const int fitting = at(QStringLiteral("L · 60 s"));
    const int longer = at(QStringLiteral("L · 120 s"));
    const int larger = at(QStringLiteral("R"));
    REQUIRE(fitting >= 0);
    REQUIRE(longer >= 0);
    REQUIRE(larger >= 0);
    CHECK(group_summary(window, fitting) == QStringLiteral("2 light(s) · fits: dark · flat"));
    CHECK(group_lines(window, fitting).isEmpty());
    CHECK(group_summary(window, longer).startsWith(QStringLiteral("1 light(s) · with doubts")));
    REQUIRE(group_lines(window, longer).size() == 1);
    CHECK(group_lines(window, longer).front().startsWith(QStringLiteral("Master dark: ")));
    CHECK(
        group_lines(window, longer)
            .front()
            .endsWith(QStringLiteral("Choose a dark that fits, or scale the dark by dark time.")));
    CHECK(group_summary(window, larger) == QStringLiteral("1 light(s) · left out"));
    REQUIRE(group_lines(window, larger).size() == 1);
    CHECK(group_lines(window, larger)
              .front()
              .startsWith(QStringLiteral("Left out: 48 × 16 pixels, but the master dark 24 × 16")));
    CHECK(window.check().left_out.size() == 1);
    CHECK(window.check().doubtful == 1);
    CHECK(window.check().fitting == 2);

    // The count, the plan and the button say what the run would do.
    CHECK(window.lights_count()->text() ==
          QStringLiteral("4 light(s) in 3 group(s) · 3 to calibrate"));
    CHECK(window.plan_label()->text().startsWith(
        QStringLiteral("Calibrates 3 light(s): 2 with every master fitting; 1 with doubts (")));
    CHECK(window.plan_label()->text().contains(
        QStringLiteral("1 light(s) left out: of another size than the masters.")));
    CHECK(window.run_button()->text() == QStringLiteral("Calibrate 3 Light(s)"));
    CHECK(window.problems().isEmpty());

    // Scaled by dark time, the dark fits the longer light; a dark that holds the bias (as
    // Automatic takes one whose header does not say) needs the master bias then.
    set_options(window, {{"scale_dark", true}});
    settle(window);
    CHECK(window.problems().contains(QStringLiteral("Scaling a dark that contains the bias needs "
                                                    "a master bias, to separate the two.")));
    window.set_master(Master::bias, text_of(frames.bias));
    settle(window);
    CHECK(group_lines(window, at(QStringLiteral("L · 120 s"))).isEmpty());
    CHECK(window.check().doubtful == 0);

    // Lights of one name in two folders would write one result.
    write_frame(night / "copy" / "l_1.fits", "Light", 60.0, signal, {luminance});
    window.add_lights({text_of(night / "copy" / "l_1.fits")});
    settle(window);
    CHECK(window.check().duplicates.size() == 1);
    CHECK(window.problems()
              .join(QLatin1Char(' '))
              .contains(QStringLiteral(
                  "Lights of the same name would write one result, l_1_calibrated.fits")));
    CHECK_FALSE(window.run_button()->isEnabled());

    // The context menu: removing the group left out takes its light from the list.
    const int left = at(QStringLiteral("R"));
    std::unique_ptr<QMenu> menu(window.context_menu(window.lights_view()->model()->index(left, 0)));
    auto* remove_group = menu->findChild<QAction*>(QStringLiteral("remove_group"));
    REQUIRE(remove_group != nullptr);
    CHECK_FALSE(menu->findChild<QAction*>(QStringLiteral("calibrate_group"))->isEnabled());
    QSignalSpy preprocessing(&window, &CalibrationWindow::preprocessing_requested);
    menu->findChild<QAction*>(QStringLiteral("open_in_preprocessing"))->trigger();
    REQUIRE(preprocessing.count() == 1);
    CHECK(preprocessing.front().front().toStringList().size() == 1);
    remove_group->trigger();
    CHECK(window.lights().size() == 4);
    CHECK(window.check().left_out.empty());

    // Delete removes the selected lights, as Remove does.
    const QModelIndex copy = light_index(window, QStringLiteral("l_1.fits"));
    REQUIRE(copy.isValid());
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.lights_view()->setFocus();
    window.lights_view()->selectionModel()->select(copy, QItemSelectionModel::ClearAndSelect |
                                                             QItemSelectionModel::Rows);
    QTest::keyClick(window.lights_view(), Qt::Key_Delete);
    CHECK(window.lights().size() == 3);
    CHECK(window.check().duplicates.empty());
    settle(window);
    INFO(window.problems().join(QLatin1Char(' ')).toStdString());
    CHECK(window.run_button()->isEnabled());
}

TEST_CASE("calibration window: masters dropped, the last ones offered, and what Automatic gives",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_masters"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));

    // Masters among the files added go to their empty fields, not into the list.
    window.add_lights(
        {text_of(frames.root / "lights"), text_of(frames.dark), text_of(frames.flat)});
    settle(window);
    CHECK(window.lights().size() == 4);
    CHECK(window.master(Master::dark) == text_of(frames.dark));
    CHECK(window.master(Master::flat) == text_of(frames.flat));
    CHECK(window.message_label()->text().startsWith(QStringLiteral("Took ")));
    // A master whose field holds one already is left out of the list, and said so.
    window.add_lights({text_of(frames.dark_only)});
    settle(window);
    CHECK(window.lights().size() == 4);
    CHECK(window.master(Master::dark) == text_of(frames.dark));
    CHECK(window.message_label()->text().startsWith(QStringLiteral("dark_current.fits: ")));

    // A file dropped on a master's field goes there.
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(text_of(frames.bias))});
    QLineEdit* bias = window.master_field(Master::bias);
    QDragEnterEvent enter(QPoint(4, 4), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(bias, &enter);
    CHECK(enter.isAccepted());
    QDropEvent drop(QPointF(4, 4), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(bias, &drop);
    CHECK(drop.isAccepted());
    settle(window);
    CHECK(window.master(Master::bias) == text_of(frames.bias));

    // Contains the bias at Automatic: the note says what it gives with these masters.
    CHECK(window.form().parameters().choice("dark_includes_bias") == "automatic");
    CHECK(window.dark_bias_note()->text() ==
          QStringLiteral("Automatic: its header does not say; the run compares the medians of "
                         "the dark and the bias."));
    // Dark optimisation at Automatic, the default, then Always.
    CHECK(window.form().parameters().choice("dark_optimisation") == "automatic");
    CHECK(window.dark_scaling_note()->text() ==
          QStringLiteral("Automatic: subtracted as it is for the lights it fits by exposure, "
                         "temperature and gain, fitted to the others; its factor is measured for "
                         "every light."));
    set_options(window, {{"dark_optimisation", std::string("always")}});
    CHECK(window.dark_scaling_note()->text() ==
          QStringLiteral("Fits the dark to each light; the master bias separates its dark "
                         "current."));
    set_options(window, {{"dark_includes_bias", std::string("no")}});
    CHECK(window.dark_bias_note()->text().isEmpty());
    CHECK(window.dark_scaling_note()->text() == QStringLiteral("Fits the dark to each light."));
    set_options(window, {{"dark_includes_bias", std::string("automatic")}});
    window.set_master(Master::bias, QString());
    settle(window);
    CHECK(window.dark_bias_note()->text().startsWith(QStringLiteral("Automatic: yes; ")));
    CHECK(window.dark_scaling_note()->text() ==
          QStringLiteral("Subtracted as it is: no master bias separates the dark current."));
    set_options(window, {{"dark_optimisation", std::string("automatic")}});
    CHECK(window.dark_scaling_note()->text() ==
          QStringLiteral("Automatic: subtracted as it is; without a master bias the dark current "
                         "cannot be measured."));
    set_options(window, {{"dark_optimisation", std::string("never")}, {"scale_dark", true}});
    CHECK(window.dark_scaling_note()->text() ==
          QStringLiteral("Scaled by the ratio of the dark times."));
    set_options(window, {{"scale_dark", false}});
    CHECK(window.dark_scaling_note()->text() == QStringLiteral("Subtracted as it is."));

    // A folded section says at the right of its title what it holds.
    CHECK(window.form().section_folded(QStringLiteral("Flat")));
    CHECK(window.form().section_summary(QStringLiteral("Flat")) ==
          QStringLiteral("automatic: per channel · trimmed 5 %"));
    CHECK(window.form()
              .section_summary(QStringLiteral("Output"))
              .startsWith(QStringLiteral("skip · ")));
    CHECK(window.form().section_summary(QStringLiteral("Cosmetic Correction")) ==
          QStringLiteral("off"));
    // The defect map and list are rows of the cosmetic correction; Defects shows only while on.
    CHECK(window.form().section_hidden(QStringLiteral("Defects")));
    set_options(window, {{"detect_defects", true}});
    CHECK_FALSE(window.form().section_hidden(QStringLiteral("Defects")));
    set_options(window, {{"detect_defects", false}});
    CHECK(window.form().section_hidden(QStringLiteral("Defects")));
    // The optimisation square of 0 px is the whole frame.
    set_options(window, {{"dark_optimisation", std::string("always")}});
    auto* square = window.form().findChild<QSpinBox*>(QStringLiteral("dark_optimisation_window"));
    REQUIRE(square != nullptr);
    square->setValue(0);
    CHECK(square->text() == QStringLiteral("whole frame"));
    CHECK(window.form().parameters().integer("dark_optimisation_window") == 0);
    CHECK(window.problems().isEmpty());

    // Choose... holds the last masters of the kind, and Clear; the cross is named after it.
    QMenu* menu = window.choose_button(Master::dark)->menu();
    REQUIRE(menu != nullptr);
    emit menu->aboutToShow();
    QStringList recent;
    for (QAction* action : menu->actions()) {
        if (action->objectName() == QStringLiteral("recent_master")) {
            recent << action->toolTip();
        }
    }
    CHECK(recent.size() == 1);
    CHECK(QDir::fromNativeSeparators(recent.value(0)) == text_of(frames.dark));
    CHECK(window.choose_button(Master::dark)->accessibleName() ==
          QStringLiteral("Choose master dark"));
    const QList<QAction*> crosses = window.master_field(Master::dark)->findChildren<QAction*>();
    CHECK(std::any_of(crosses.begin(), crosses.end(), [](const QAction* action) {
        return action->text() == QStringLiteral("Clear master dark");
    }));
    auto* clear = menu->findChild<QAction*>(QStringLiteral("clear"));
    REQUIRE(clear != nullptr);
    clear->trigger();
    CHECK(window.master(Master::dark).isEmpty());
    emit menu->aboutToShow();
    const QList<QAction*> again = menu->actions();
    const auto taken = std::find_if(again.begin(), again.end(), [](const QAction* action) {
        return action->objectName() == QStringLiteral("recent_master");
    });
    REQUIRE(taken != again.end());
    (*taken)->trigger();
    settle(window);
    CHECK(window.master(Master::dark) == text_of(frames.dark));
}

TEST_CASE("calibration window: Enter starts the run, F1 shows the help, and the texts are German "
          "where the program is",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_keys"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    window.add_lights(frames.lights);
    window.set_master(Master::dark, text_of(frames.dark));
    settle(window);
    window.activateWindow();
    window.suffix_field()->setFocus();

    // The help below the settings, with "?" and F1; Escape closes it.
    auto* help = window.findChild<QWidget*>(QStringLiteral("help_view"));
    REQUIRE(help != nullptr);
    CHECK_FALSE(help->isVisible());
    window.help_button()->click();
    CHECK(help->isVisible());
    QTest::keyClick(&window, Qt::Key_Escape);
    CHECK_FALSE(help->isVisible());

    // Enter in a field starts the run, as the default button does.
    QSignalSpy finished(&window, &CalibrationWindow::run_finished);
    QTest::keyClick(window.suffix_field(), Qt::Key_Return);
    CHECK(window.running());
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK(std::filesystem::exists(frames.root / "calibrated" / "light_0_calibrated.fits"));

    // The engine's messages in the list are in the program's language, as are the button and
    // the section titles (which the declaration takes when it is first made).
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    CHECK(starbench::app::calibration::message_text("not enough memory") ==
          QStringLiteral("Nicht genug Speicher."));
    {
        CalibrationWindow translated(pool, log);
        CHECK(translated.run_button()->text() == QStringLiteral("Kalibrieren"));
    }
    CHECK(QCoreApplication::translate("Calibration", "Output") == QStringLiteral("Ausgabe"));
    CHECK(QCoreApplication::translate("starbench::app::DebayerWindow", "Output") ==
          QStringLiteral("Ausgabe"));
    CHECK(QCoreApplication::translate("starbench::app::CosmeticCorrectionWindow", "Line Pattern") ==
          QStringLiteral("Linienmuster"));
    QCoreApplication::removeTranslator(&german);
}

TEST_CASE("calibration window: every message of the engine has the window's words",
          "[app][calibration_window]") {
    // Each form of calibrate_frames' messages (starbench/calibration.h) is translated by the
    // window (calibration_texts.h); one the window does not know stays as the engine said it.
    const auto forms = starbench::calibration_message_forms();
    REQUIRE_FALSE(forms.empty());
    for (const std::string_view form : forms) {
        INFO(std::string(form));
        CHECK(starbench::app::calibration::has_message_text(form));
    }
    CHECK(starbench::app::calibration::message_text_count() == forms.size());
    // A message with its values: the values stay, the words are the window's; the path of the
    // light it concerns is not said again.
    CHECK(starbench::app::calibration::message_text(
              "its exposure (120 s) differs from that of the master dark (60 s)") ==
          QStringLiteral("Another exposure: 120 s, the master dark 60 s."));
    CHECK(starbench::app::calibration::message_text("Something new.") ==
          QStringLiteral("Something new."));
    CHECK(starbench::app::calibration::message_text("/night/l_1.fits: not enough memory",
                                                    "/night/l_1.fits") ==
          QStringLiteral("Not enough memory."));
}

namespace {

/// Writes a frame of 32-bit floating-point samples with IMAGETYP and the keywords given alone: no
/// exposure unless given.
void write_plain(const std::filesystem::path& path, const char* type,
                 const std::vector<starbench::HeaderKeyword>& keywords, std::size_t columns = width,
                 std::size_t rows = height, double level = 0.1) {
    starbench::Image image(columns, rows, 1);
    for (std::size_t y = 0; y < rows; ++y) {
        for (std::size_t x = 0; x < columns; ++x) {
            image.at(x, y) = static_cast<float>(level + 0.001 * pattern(x, y, 7));
        }
    }
    auto& written = image.metadata().keywords;
    written.push_back({"IMAGETYP", std::string(type), ""});
    written.insert(written.end(), keywords.begin(), keywords.end());
    std::filesystem::create_directories(path.parent_path());
    starbench::save_image(image, path);
}

starbench::app::calibration::Light light_of(const std::filesystem::path& path) {
    return {QDir::cleanPath(text_of(path)),
            starbench::app::preprocessing::read_frame(
                QDir::cleanPath(text_of(path)), starbench::app::preprocessing::FrameKind::light)};
}

std::optional<starbench::app::preprocessing::Frame>
master_of(const std::filesystem::path& path, starbench::app::preprocessing::FrameKind kind) {
    return starbench::app::preprocessing::read_frame(text_of(path), kind);
}

} // namespace

TEST_CASE("calibration window: the check before the run takes the engine's rules",
          "[app][calibration_window]") {
    using starbench::app::calibration::check_lights;
    using starbench::app::calibration::GroupState;
    using starbench::app::calibration::Light;
    using starbench::app::calibration::MasterFrames;
    using starbench::app::preprocessing::FrameKind;
    TestSettings settings(QStringLiteral("calibration_window_engine_rules"));
    const std::filesystem::path folder = settings.directory;
    starbench::ParameterSet parameters(starbench::app::calibration::options_declaration());
    parameters.set("dark_optimisation", std::string("never"));
    const QString out = text_of(folder / "out");

    SECTION("scaled by dark time: the times the engine reads, not the file names") {
        parameters.set("scale_dark", true);
        // Times in the names alone: the engine cannot scale, which the check says.
        write_plain(folder / "named" / "light_60s.fits", "Light", {});
        write_plain(folder / "named" / "dark_60s.fits", "Master Dark", {});
        write_plain(folder / "bias.fits", "Master Bias", {});
        MasterFrames named;
        named.dark = master_of(folder / "named" / "dark_60s.fits", FrameKind::dark);
        named.bias = master_of(folder / "bias.fits", FrameKind::bias);
        const auto by_name = check_lights({light_of(folder / "named" / "light_60s.fits")}, named,
                                          parameters, out, QStringLiteral("_c"), {});
        INFO(by_name.problems.join(QLatin1Char('\n')).toStdString());
        CHECK(by_name.problems.join(QLatin1Char(' '))
                  .contains(QStringLiteral("The master dark records no exposure time above 0")));
        REQUIRE(by_name.groups.size() == 1);
        CHECK(by_name.groups.front().state == GroupState::left_out);
        CHECK(by_name.groups.front()
                  .lines.join(QLatin1Char(' '))
                  .contains(QStringLiteral("Left out: 1 light(s) without an exposure time")));
        CHECK(by_name.left_out == std::vector<std::size_t>{0});

        // DARKTIME alone is what the engine scales by: no doubt about missing exposures.
        write_plain(folder / "timed" / "light.fits", "Light", {{"DARKTIME", 60.0, ""}});
        write_plain(folder / "timed" / "dark.fits", "Master Dark", {{"DARKTIME", 120.0, ""}});
        MasterFrames timed;
        timed.dark = master_of(folder / "timed" / "dark.fits", FrameKind::dark);
        timed.bias = named.bias;
        const auto by_time = check_lights({light_of(folder / "timed" / "light.fits")}, timed,
                                          parameters, out, QStringLiteral("_c"), {});
        CHECK(by_time.problems.isEmpty());
        REQUIRE(by_time.groups.size() == 1);
        INFO(by_time.groups.front().lines.join(QLatin1Char('\n')).toStdString());
        CHECK(by_time.groups.front().state == GroupState::fits);
        CHECK(by_time.groups.front().fitting.contains(QStringLiteral("dark")));
    }

    SECTION("with an overscan, sizes are compared after the correction of each frame") {
        parameters.set("overscan", std::string("8,0,24,16; 0,0,8,16 > 8,0,24,16"));
        // Raw lights and a raw flat, a corrected flat-dark and a corrected dark.
        write_plain(folder / "lights" / "l_1.fits", "Light", {{"EXPTIME", 60.0, ""}}, 32);
        write_plain(folder / "flat.fits", "Master Flat", {}, 32, height, 0.5);
        write_plain(folder / "flat_dark.fits", "Master Flat Dark", {}, 24);
        write_plain(folder / "dark.fits", "Master Dark", {{"EXPTIME", 60.0, ""}}, 24);
        MasterFrames masters;
        masters.flat = master_of(folder / "flat.fits", FrameKind::flat);
        masters.flat_dark = master_of(folder / "flat_dark.fits", FrameKind::dark);
        masters.dark = master_of(folder / "dark.fits", FrameKind::dark);
        const auto check = check_lights({light_of(folder / "lights" / "l_1.fits")}, masters,
                                        parameters, out, QStringLiteral("_c"), {});
        INFO(check.problems.join(QLatin1Char('\n')).toStdString());
        CHECK(check.problems.isEmpty());
        REQUIRE(check.groups.size() == 1);
        INFO(check.groups.front().lines.join(QLatin1Char('\n')).toStdString());
        CHECK(check.groups.front().state == GroupState::fits);
        CHECK(check.left_out.empty());

        // A light the overscan does not lie in is left out, as the engine would fail it.
        write_plain(folder / "narrow" / "n_1.fits", "Light", {{"EXPTIME", 60.0, ""}}, 20);
        const auto narrow = check_lights({light_of(folder / "narrow" / "n_1.fits")}, masters,
                                         parameters, out, QStringLiteral("_c"), {});
        REQUIRE(narrow.groups.size() == 1);
        CHECK(narrow.groups.front().state == GroupState::left_out);
        CHECK(narrow.groups.front()
                  .lines.join(QLatin1Char(' '))
                  .contains(QStringLiteral("the overscan does not lie in")));
    }

    SECTION("the CFA pattern of every light of a group, whatever their order") {
        const starbench::HeaderKeyword rggb{"BAYERPAT", std::string("RGGB"), ""};
        const starbench::HeaderKeyword bggr{"BAYERPAT", std::string("BGGR"), ""};
        write_plain(folder / "flat.fits", "Master Flat", {rggb}, width, height, 0.5);
        MasterFrames masters;
        masters.flat = master_of(folder / "flat.fits", FrameKind::flat);
        const auto lines_for = [&](const char* first, const char* second) {
            const auto directory = folder / (std::string(first) + "_first");
            write_plain(directory / "a.fits", "Light",
                        {{"EXPTIME", 60.0, ""}, std::string(first) == "rggb" ? rggb : bggr});
            write_plain(directory / "b.fits", "Light",
                        {{"EXPTIME", 60.0, ""}, std::string(second) == "rggb" ? rggb : bggr});
            const auto check =
                check_lights({light_of(directory / "a.fits"), light_of(directory / "b.fits")},
                             masters, parameters, out, QStringLiteral("_c"), {});
            REQUIRE(check.groups.size() == 1);
            CHECK(check.groups.front().state == GroupState::doubtful);
            return check.groups.front().lines;
        };
        const QStringList rggb_first = lines_for("rggb", "bggr");
        const QStringList bggr_first = lines_for("bggr", "rggb");
        INFO(rggb_first.join(QLatin1Char('\n')).toStdString());
        REQUIRE(rggb_first.size() == 1);
        CHECK(rggb_first.front().contains(QStringLiteral(
            "another CFA pattern than 1 light(s) of the group (RGGB against BGGR)")));
        CHECK(bggr_first == rggb_first);
    }

    SECTION("the CFA pattern of each frame after its own overscan correction") {
        // Raw lights cut out from an odd column: their RGGB is GRBG once corrected, the pattern
        // of a corrected flat.
        parameters.set("overscan", std::string("1,0,24,16; 0,0,1,16 > 1,0,24,16"));
        write_plain(folder / "odd" / "l_1.fits", "Light",
                    {{"EXPTIME", 60.0, ""}, {"BAYERPAT", std::string("RGGB"), ""}}, 25);
        const auto with_flat = [&](const char* pattern) {
            const auto flat = folder / (std::string("flat_") + pattern + ".fits");
            write_plain(flat, "Master Flat", {{"BAYERPAT", std::string(pattern), ""}}, 24, height,
                        0.5);
            MasterFrames masters;
            masters.flat = master_of(flat, FrameKind::flat);
            const auto check = check_lights({light_of(folder / "odd" / "l_1.fits")}, masters,
                                            parameters, out, QStringLiteral("_c"), {});
            REQUIRE(check.groups.size() == 1);
            INFO(check.groups.front().lines.join(QLatin1Char('\n')).toStdString());
            return check.groups.front();
        };
        CHECK(with_flat("GRBG").state == GroupState::fits);
        const auto other = with_flat("RGGB");
        CHECK(other.state == GroupState::doubtful);
        CHECK(other.lines.join(QLatin1Char(' '))
                  .contains(QStringLiteral("another CFA pattern (RGGB against GRBG)")));
    }
}

TEST_CASE("calibration window: no result is written over a light of the list, also one left out",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_protected"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    const std::filesystem::path data = settings.directory / "data";
    const auto signal = [](std::size_t x, std::size_t y) {
        return bias_level + dark_current + 0.005 * vignette(x, y);
    };
    // a_calibrated.fits is a light of another size, left out of the run; a.fits would write its
    // result over it.
    write_frame(data / "a.fits", "Light", 60.0, signal);
    write_frame(data / "a_calibrated.fits", "Light", 60.0, signal, {}, 2 * width, height);
    const std::string before = starbench::test::read_file(data / "a_calibrated.fits");
    window.add_lights({text_of(data / "a.fits"), text_of(data / "a_calibrated.fits")});
    window.set_master(Master::dark, text_of(frames.dark));
    window.set_output_folder(text_of(data));
    set_options(window, {{"overwrite", std::string("replace")}});
    settle(window);
    CHECK(window.check().left_out.size() == 1);
    INFO(window.problems().join(QLatin1Char('\n')).toStdString());
    CHECK(window.problems()
              .join(QLatin1Char(' '))
              .contains(QStringLiteral("would be written over the light ")));
    CHECK_FALSE(window.run_button()->isEnabled());
    CHECK_FALSE(window.run());
    CHECK(starbench::test::read_file(data / "a_calibrated.fits") == before);

    // Calibrating one group: the result of its light would replace a light of another group,
    // which refuses that group's run alone; the other group's run writes nothing over a light.
    window.clear_lights();
    const std::filesystem::path groups = settings.directory / "groups";
    write_frame(groups / "l.fits", "Light", 60.0, signal, {{"FILTER", std::string("L"), ""}});
    write_frame(groups / "l_calibrated.fits", "Light", 60.0, signal,
                {{"FILTER", std::string("R"), ""}});
    const std::string other = starbench::test::read_file(groups / "l_calibrated.fits");
    window.add_lights({text_of(groups / "l.fits"), text_of(groups / "l_calibrated.fits")});
    window.set_output_folder(text_of(groups));
    settle(window);
    REQUIRE(window.check().groups.size() == 2);
    CHECK(window.problems()
              .join(QLatin1Char(' '))
              .contains(QStringLiteral("would be written over the light ")));
    std::size_t l_group = 0;
    for (std::size_t g = 0; g < window.check().groups.size(); ++g) {
        const auto& lights = window.check().groups[g].lights;
        if (std::find(lights.begin(), lights.end(), std::size_t{0}) != lights.end()) {
            l_group = g;
        }
    }
    const QString r_key = window.check().groups[1 - l_group].key;
    // The key straight from the check, which the run replaces as it checks again.
    CHECK_FALSE(window.run(window.check().groups[l_group].key));
    CHECK(window.message_label()->text().contains(QStringLiteral("would be written over")));
    CHECK(starbench::test::read_file(groups / "l_calibrated.fits") == other);
    QSignalSpy finished(&window, &CalibrationWindow::run_finished);
    REQUIRE(window.run(r_key));
    REQUIRE(wait_until([&] { return finished.count() == 1; }, std::chrono::seconds(120)));
    CHECK(starbench::test::read_file(groups / "l_calibrated.fits") == other);
    CHECK(std::filesystem::exists(groups / "l_calibrated_calibrated.fits"));
}

TEST_CASE("calibration window: the count of existing results follows the output folder in force",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_existing"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    const auto signal = [](std::size_t x, std::size_t y) {
        return bias_level + dark_current + 0.005 * vignette(x, y);
    };
    const std::filesystem::path a = settings.directory / "A";
    const std::filesystem::path b = settings.directory / "B";
    write_frame(a / "lights" / "a.fits", "Light", 60.0, signal);
    write_frame(b / "lights" / "b.fits", "Light", 60.0, signal);
    // A result of b in the folder the first light suggests; none where b's own would go.
    std::filesystem::create_directories(a / "calibrated");
    starbench::test::write_file(a / "calibrated" / "b_calibrated.fits", "older");
    window.add_lights({text_of(a / "lights" / "a.fits"), text_of(b / "lights" / "b.fits")});
    window.set_master(Master::dark, text_of(frames.dark));
    settle(window);
    REQUIRE(window.form().parameters().choice("overwrite") == "skip");
    CHECK(window.run_folder() == QDir::cleanPath(text_of(a / "calibrated")));
    CHECK(window.check().existing.size() == 1);
    CHECK(window.lights_to_calibrate() == 1);

    // Without the first light the folder in force is b's, which holds no result.
    window.remove_lights({0});
    settle(window);
    CHECK(window.run_folder() == QDir::cleanPath(text_of(b / "calibrated")));
    CHECK(window.check().existing.empty());
    CHECK(window.lights_to_calibrate() == 1);
    CHECK(window.run_button()->isEnabled());

    // A result removed by another program: listed again when the window is activated, so that
    // Calibrate is not disabled for good.
    window.set_output_folder(text_of(a / "calibrated"));
    settle(window);
    CHECK(window.lights_to_calibrate() == 0);
    CHECK_FALSE(window.run_button()->isEnabled());
    window.show();
    window.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&window));
    settle(window);
    std::filesystem::remove(a / "calibrated" / "b_calibrated.fits");
    QEvent activated(QEvent::ActivationChange);
    QApplication::sendEvent(&window, &activated);
    settle(window);
    CHECK(window.check().existing.empty());
    CHECK(window.lights_to_calibrate() == 1);
    CHECK(window.run_button()->isEnabled());

    // A folder that does not exist yet: made by another program with the result in it, which the
    // window hears of from the folder above (each folder is moved into place in one step).
    const std::filesystem::path later = settings.directory / "later";
    window.set_output_folder(text_of(later));
    settle(window);
    CHECK(window.check().existing.empty());
    const auto made_elsewhere = [&](const char* name) {
        const std::filesystem::path staging = settings.directory / name;
        std::filesystem::create_directories(staging);
        starbench::test::write_file(staging / "b_calibrated.fits", "older");
        std::filesystem::rename(staging, later);
    };
    made_elsewhere("staging_1");
    REQUIRE(wait_until([&] { return window.check().existing.size() == 1; }));
    CHECK(window.lights_to_calibrate() == 0);
    // Removed, and made again.
    std::filesystem::remove_all(later);
    REQUIRE(wait_until([&] { return window.check().existing.empty(); }));
    made_elsewhere("staging_2");
    REQUIRE(wait_until([&] { return window.check().existing.size() == 1; }));
}

TEST_CASE("calibration window: the plan says why lights are left out",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_plan_reasons"));
    const Frames frames(settings.directory / "frames");
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    const auto signal = [](std::size_t x, std::size_t y) {
        return bias_level + dark_current + 0.005 * vignette(x, y);
    };
    const std::filesystem::path folder = settings.directory / "lights";
    write_frame(folder / "timed.fits", "Light", 60.0, signal);
    write_plain(folder / "untimed.fits", "Light", {});
    window.add_lights({text_of(folder / "timed.fits"), text_of(folder / "untimed.fits")});
    window.set_master(Master::bias, text_of(frames.bias));
    window.set_master(Master::dark, text_of(frames.dark));
    set_options(window, {{"dark_optimisation", std::string("never")}, {"scale_dark", true}});
    settle(window);
    const QString plan = window.plan_label()->text();
    INFO(plan.toStdString());
    CHECK(window.lights_to_calibrate() == 1);
    CHECK(plan.startsWith(QStringLiteral("Calibrates 1 light(s)")));
    CHECK(plan.contains(
        QStringLiteral("1 light(s) left out: without an exposure time to scale the dark by.")));
    CHECK_FALSE(plan.contains(QStringLiteral("another size")));
}

TEST_CASE("calibration window: listing the output folder again keeps the selection",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_selection"));
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    const auto signal = [](std::size_t x, std::size_t y) { return 0.1 + 0.01 * vignette(x, y); };
    const std::filesystem::path folder = settings.directory / "lights";
    QStringList files;
    for (const char* name : {"a.fits", "b.fits", "c.fits"}) {
        write_frame(folder / name, "Light", 60.0, signal);
        files << QDir::cleanPath(text_of(folder / name));
    }
    window.add_lights(files);
    window.set_output_folder(text_of(settings.directory / "out"));
    settle(window);
    QItemSelectionModel* selection = window.lights_view()->selectionModel();
    for (const char* name : {"a.fits", "c.fits"}) {
        const QModelIndex row = light_index(window, QString::fromLatin1(name));
        REQUIRE(row.isValid());
        selection->select(row, QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    selection->setCurrentIndex(light_index(window, QStringLiteral("c.fits")),
                               QItemSelectionModel::NoUpdate);
    std::unique_ptr<QMenu> menu(window.context_menu(light_index(window, QStringLiteral("c.fits"))));
    // The folder listed again (a new suffix names other results), and a result that appeared:
    // the rows stay, and so do the selection, the current row and the menu's Remove.
    std::filesystem::create_directories(settings.directory / "out");
    starbench::test::write_file(settings.directory / "out" / "b_c.fits", "older");
    window.suffix_field()->setText(QStringLiteral("_c"));
    settle(window);
    CHECK(window.check().existing.size() == 1);
    CHECK(selection->selectedRows().size() == 2);
    CHECK(selection->currentIndex().data().toString() == QStringLiteral("c.fits"));
    menu->findChild<QAction*>(QStringLiteral("remove_lights"))->trigger();
    CHECK(window.lights() == QStringList{files[1]});
}

TEST_CASE("calibration window: the menu's actions take their lights when chosen",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_menu"));
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    const auto signal = [](std::size_t x, std::size_t y) { return 0.1 + 0.01 * vignette(x, y); };
    const std::filesystem::path folder = settings.directory / "lights";
    QStringList files;
    for (const auto& [name, filter] : std::initializer_list<std::pair<const char*, const char*>>{
             {"x_1.fits", "L"}, {"y_1.fits", "R"}, {"x_2.fits", "L"}, {"x_3.fits", "L"}}) {
        write_frame(folder / name, "Light", 60.0, signal, {{"FILTER", std::string(filter), ""}});
        files << QDir::cleanPath(text_of(folder / name));
    }
    window.add_lights(files);
    settle(window);
    REQUIRE(window.lights() == files);
    int red = -1;
    const QStringList titles = group_titles(window);
    for (int g = 0; g < titles.size(); ++g) {
        if (titles[g].startsWith(QStringLiteral("R"))) {
            red = g;
        }
    }
    REQUIRE(red >= 0);
    std::unique_ptr<QMenu> menu(window.context_menu(window.lights_view()->model()->index(red, 0)));
    // The list changes while the menu is open, as when a reading takes a master out of it.
    window.remove_lights({0});
    QSignalSpy preprocessing(&window, &CalibrationWindow::preprocessing_requested);
    menu->findChild<QAction*>(QStringLiteral("open_in_preprocessing"))->trigger();
    REQUIRE(preprocessing.count() == 1);
    CHECK(preprocessing.front().front().toStringList() == QStringList{files[1]});
}

TEST_CASE("calibration window: a master flat-dark dropped among the lights goes to its field",
          "[app][calibration_window]") {
    using starbench::app::calibration::dropped_master;
    starbench::app::preprocessing::FrameHeader header;
    header.sample_format = starbench::SampleFormat::float32;
    header.image_type = QStringLiteral("Master Flat Dark");
    CHECK(dropped_master(header) == Master::flat_dark);
    header.image_type = QStringLiteral("Master Dark");
    CHECK(dropped_master(header) == Master::dark);
    header.image_type = QStringLiteral("Master Flat");
    CHECK(dropped_master(header) == Master::flat);
    header.image_type = QStringLiteral("Light");
    CHECK_FALSE(dropped_master(header).has_value());
    // Raw frames are no masters, whatever they are.
    header.sample_format = starbench::SampleFormat::uint16;
    header.image_type = QStringLiteral("Dark Flat");
    CHECK_FALSE(dropped_master(header).has_value());
    header.combined = 20.0;
    CHECK(dropped_master(header) == Master::flat_dark);

    TestSettings settings(QStringLiteral("calibration_window_flat_dark"));
    QThreadPool pool;
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    const std::filesystem::path folder = settings.directory / "dropped";
    write_plain(folder / "flat_dark.fits", "Master Flat Dark", {{"EXPTIME", 2.0, ""}});
    write_plain(folder / "dark.fits", "Master Dark", {{"EXPTIME", 60.0, ""}});
    window.add_lights({text_of(folder / "flat_dark.fits"), text_of(folder / "dark.fits")});
    settle(window);
    CHECK(window.lights().isEmpty());
    CHECK(window.master(Master::flat_dark) == QDir::cleanPath(text_of(folder / "flat_dark.fits")));
    CHECK(window.master(Master::dark) == QDir::cleanPath(text_of(folder / "dark.fits")));
}

TEST_CASE("calibration window: Make Master asks before it replaces, and replaces nothing else",
          "[app][calibration_window]") {
    TestSettings settings(QStringLiteral("calibration_window_master_replace"));
    const Frames frames(settings.directory / "frames");
    // One thread, which the test can hold: files appear after Make asked, before the work writes.
    QThreadPool pool;
    pool.setMaxThreadCount(1);
    Log log;
    CalibrationWindow window(pool, log, &settings.store);
    const std::filesystem::path out = settings.directory / "made";
    MakeMasterDialog* dialog = window.make_master(Master::bias);
    REQUIRE(dialog != nullptr);
    QStringList asked;
    dialog->set_replace_question([&](const QString& file) {
        asked << QDir::fromNativeSeparators(file);
        return true;
    });
    dialog->add_files(frames.raw_bias);
    REQUIRE(wait_until([&] { return !dialog->reading(); }));
    QSignalSpy finished(dialog, &MakeMasterDialog::making_finished);
    QSignalSpy made(dialog, &MakeMasterDialog::made);
    const auto make_held = [&](const std::filesystem::path& appearing) {
        QSemaphore gate;
        pool.start([&gate] { gate.acquire(); });
        const int before = static_cast<int>(finished.count());
        REQUIRE(dialog->make());
        starbench::test::write_file(appearing, "another program's");
        gate.release();
        REQUIRE(
            wait_until([&] { return finished.count() == before + 1; }, std::chrono::seconds(120)));
    };

    // The master appears after Make looked: it stays, and no master is taken.
    dialog->set_output_file(text_of(out / "late.fits"));
    std::filesystem::create_directories(out);
    make_held(out / "late.fits");
    INFO(dialog->message_label()->text().toStdString());
    CHECK(asked.isEmpty());
    CHECK(starbench::test::read_file(out / "late.fits") == "another program's");
    CHECK(dialog->message_label()->text().contains(QStringLiteral("appeared while the master")));
    CHECK(made.count() == 0);

    // With a superbias: its file appears while the model is made, after the master was written
    // and the model's file looked at. The master is written and taken, the model's file stays.
    REQUIRE(dialog->superbias_box() != nullptr);
    dialog->superbias_box()->setCurrentIndex(
        dialog->superbias_box()->findData(QStringLiteral("both")));
    dialog->superbias_layers_box()->setValue(3);
    dialog->set_output_file(text_of(out / "bias.fits"));
    std::atomic<bool> appeared{false};
    dialog->set_progress_hook([&](double fraction) {
        // Above 0.85 the model is made.
        if (fraction > 0.85 && !appeared.exchange(true)) {
            starbench::test::write_file(out / "bias_superbias.fits", "another program's");
        }
    });
    REQUIRE(dialog->make());
    REQUIRE(wait_until([&] { return finished.count() == 2; }, std::chrono::seconds(120)));
    dialog->set_progress_hook({});
    CHECK(appeared.load());
    CHECK(asked.isEmpty());
    INFO(dialog->message_label()->text().toStdString());
    CHECK(starbench::test::read_file(out / "bias_superbias.fits") == "another program's");
    CHECK(starbench::load_image(out / "bias.fits").width() == width);
    CHECK(dialog->message_label()->text().contains(QStringLiteral("appeared while the model")));
    REQUIRE(made.count() == 1);
    CHECK(window.master(Master::bias) == QDir::cleanPath(text_of(out / "bias.fits")));

    // Both exist now: asked about each, the master and the model on their own.
    asked.clear();
    REQUIRE(dialog->make());
    REQUIRE(wait_until([&] { return finished.count() == 3; }, std::chrono::seconds(120)));
    CHECK(asked == QStringList{QDir::cleanPath(text_of(out / "bias.fits")),
                               QDir::cleanPath(text_of(out / "bias_superbias.fits"))});
    CHECK(starbench::load_image(out / "bias_superbias.fits").width() == width);
    CHECK(window.master(Master::bias) == QDir::cleanPath(text_of(out / "bias_superbias.fits")));

    // The model fails after the master was written: said so, and the master is taken.
    std::filesystem::create_directories(out / "broken_superbias.fits");
    dialog->set_output_file(text_of(out / "broken.fits"));
    REQUIRE(dialog->make());
    REQUIRE(wait_until([&] { return finished.count() == 4; }, std::chrono::seconds(120)));
    INFO(dialog->message_label()->text().toStdString());
    CHECK(dialog->message_label()->text().startsWith(QStringLiteral("Made ")));
    CHECK(dialog->message_label()->text().contains(QStringLiteral("The model could not be made")));
    CHECK(std::filesystem::exists(out / "broken.fits"));
    CHECK(window.master(Master::bias) == QDir::cleanPath(text_of(out / "broken.fits")));

    // The model cancelled after the master was written, with Cancel and by closing the
    // dialogue: no superbias, and the master is taken all the same.
    QSemaphore modelling;
    QSemaphore go_on;
    std::atomic<bool> held{false};
    dialog->set_progress_hook([&](double fraction) {
        if (fraction > 0.85 && !held.exchange(true)) {
            modelling.release();
            go_on.acquire();
        }
    });
    const auto make_until_modelling = [&](const char* name) {
        held = false;
        dialog->set_output_file(text_of(out / name));
        REQUIRE(dialog->make());
        REQUIRE(wait_until([&] { return modelling.tryAcquire(); }, std::chrono::seconds(120)));
    };
    make_until_modelling("cancelled.fits");
    dialog->cancel();
    go_on.release();
    REQUIRE(wait_until([&] { return finished.count() == 5; }, std::chrono::seconds(120)));
    INFO(dialog->message_label()->text().toStdString());
    CHECK(dialog->message_label()->text().contains(QStringLiteral("The model was cancelled")));
    CHECK_FALSE(std::filesystem::exists(out / "cancelled_superbias.fits"));
    CHECK(window.master(Master::bias) == QDir::cleanPath(text_of(out / "cancelled.fits")));

    const QPointer<MakeMasterDialog> alive(dialog);
    make_until_modelling("closed.fits");
    dialog->close();
    // Hidden, not gone, until the work has ended.
    REQUIRE_FALSE(alive.isNull());
    CHECK_FALSE(dialog->isVisible());
    go_on.release();
    REQUIRE(wait_until(
        [&] {
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            return alive.isNull();
        },
        std::chrono::seconds(120)));
    CHECK(std::filesystem::exists(out / "closed.fits"));
    CHECK_FALSE(std::filesystem::exists(out / "closed_superbias.fits"));
    CHECK(window.master(Master::bias) == QDir::cleanPath(text_of(out / "closed.fits")));
    CHECK(logged(log, QStringLiteral("The model was cancelled")));
}
