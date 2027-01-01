// SPDX-License-Identifier: GPL-3.0-or-later

// The Statistics window: opened from its entry among the processes, it follows the active image
// and a pinned one, measures again after a step and its undo, shows the engine's values in every
// number format, with and without the normalisation of the scale estimators, with a range and for
// the selection; copies its table as text separated by tabs and saves it as CSV with a header
// that names the image by name and file name only. Its cells keep their size and place whatever
// values they show, and a result of a request that a newer one replaced is never shown: there the
// test decides when each computation ends instead of relying on timing. An image whose header
// holds the zero points of Flux Calibration shows the surface brightness of its median.

// Before any header of Qt, whose keyword signals would break a function of that name that this
// header reaches.
#include <starbench/flux_scale.h>

#include "app_test_support.h"
#include "compute_devices.h"
#include "file_dialogs.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "process_catalogue.h"
#include "small_widgets.h"
#include "statistics_window.h"
#include "steady_text.h"
#include "test_support.h"
#include "text_popup.h"

#include <starbench/image_io.h>
#include <starbench/selection_shape.h>
#include <starbench/statistics.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTest>
#include <QThreadPool>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

using starbench::ChannelStatistics;
using starbench::Image;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::statistics_value_text;
using starbench::app::StatisticsNumberFormat;
using starbench::app::StatisticsRow;
using starbench::app::StatisticsWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// A colour image one.fits and a grey image two.fits in a fresh folder.
struct Files {
    explicit Files(const char* folder)
        : directory(starbench::test::fresh_directory(folder)), one(directory / "one.fits"),
          two(directory / "two.fits") {
        starbench::save_image(starbench::app::test::linear_image(48, 36, 3, 1), one);
        starbench::save_image(starbench::app::test::linear_image(40, 30, 1, 2), two);
    }

    std::filesystem::path directory;
    std::filesystem::path one;
    std::filesystem::path two;
};

/// A main window of a small screen, shown.
struct Shown {
    explicit Shown(const char* name)
        : settings(QStringLiteral("statistics-") + QString::fromLatin1(name)) {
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

    /// Opens the window from its entry among the processes.
    StatisticsWindow& statistics() {
        window.open_entry(starbench::app::find_entry("statistics"));
        StatisticsWindow* opened = window.statistics_window();
        REQUIRE(opened != nullptr);
        REQUIRE(wait_until([&] { return opened->isVisible(); }));
        return *opened;
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// Waits until the window shows the statistics of what it measures now, nothing computing.
void settle(StatisticsWindow& statistics) {
    statistics.update_now();
    REQUIRE(wait_until([&] {
        return !statistics.computing() &&
               statistics.value_text(StatisticsRow::samples, 0) != QStringLiteral("–");
    }));
    // A change that came while it computed.
    statistics.update_now();
    REQUIRE(wait_until([&] { return !statistics.computing(); }));
}

/// The engine's statistics with every value.
starbench::StatisticsOptions all_options() {
    starbench::StatisticsOptions options;
    options.compute = starbench::StatisticsSet{true, true, true, true, true, true};
    return options;
}

/// Checks the column against the statistics, in the format and normalised.
void check_column(const StatisticsWindow& window, std::size_t column,
                  const ChannelStatistics& expected, StatisticsNumberFormat format) {
    CAPTURE(column);
    const auto text = [&](double value, int power = 1) {
        return statistics_value_text(value, format, power);
    };
    CHECK(window.value_text(StatisticsRow::samples, column) == QString::number(expected.count));
    CHECK(window.value_text(StatisticsRow::non_finite, column) ==
          QString::number(expected.non_finite_count));
    CHECK(window.value_text(StatisticsRow::out_of_range, column) ==
          QString::number(expected.out_of_range_count));
    CHECK(window.value_text(StatisticsRow::mean, column) == text(expected.mean));
    CHECK(window.value_text(StatisticsRow::median, column) == text(expected.median));
    CHECK(window.value_text(StatisticsRow::minimum, column) == text(expected.minimum));
    CHECK(window.value_text(StatisticsRow::maximum, column) == text(expected.maximum));
    REQUIRE(expected.minimum_position.has_value());
    CHECK(window.value_text(StatisticsRow::minimum_position, column) ==
          QStringLiteral("%1, %2")
              .arg(expected.minimum_position->x)
              .arg(expected.minimum_position->y));
    CHECK(window.value_text(StatisticsRow::maximum_position, column) ==
          QStringLiteral("%1, %2")
              .arg(expected.maximum_position->x)
              .arg(expected.maximum_position->y));
    // Counts in whole numbers in every format.
    CHECK(window.value_text(StatisticsRow::minimum_count, column) ==
          QString::number(expected.minimum_count));
    CHECK(window.value_text(StatisticsRow::maximum_count, column) ==
          QString::number(expected.maximum_count));
    CHECK(window.value_text(StatisticsRow::standard_deviation, column) ==
          text(expected.standard_deviation));
    CHECK(window.value_text(StatisticsRow::variance, column) == text(expected.variance, 2));
    if (window.normalised()) {
        CHECK(window.value_text(StatisticsRow::mad, column) ==
              text(expected.mad * starbench::mad_to_standard_deviation));
        CHECK(
            window.value_text(StatisticsRow::average_deviation, column) ==
            text(expected.average_deviation * starbench::average_deviation_to_standard_deviation));
        CHECK(window.value_text(StatisticsRow::biweight_midvariance, column) ==
              text(std::sqrt(expected.biweight_midvariance) /
                   starbench::biweight_to_standard_deviation));
    } else {
        CHECK(window.value_text(StatisticsRow::mad, column) == text(expected.mad));
        CHECK(window.value_text(StatisticsRow::average_deviation, column) ==
              text(expected.average_deviation));
        CHECK(window.value_text(StatisticsRow::biweight_midvariance, column) ==
              text(expected.biweight_midvariance, 2));
    }
    CHECK(window.value_text(StatisticsRow::noise, column) == text(expected.noise));
}

/// Checks every column against the engine's statistics of the image with the options.
void check_all(const StatisticsWindow& window, const Image& image,
               const starbench::StatisticsOptions& options, StatisticsNumberFormat format) {
    const auto expected = starbench::image_statistics(image, options);
    for (std::size_t c = 0; c < expected.size(); ++c) {
        check_column(window, c, expected[c], format);
    }
    if (image.channels() == 3) {
        check_column(window, 3, starbench::luminance_statistics(image, options), format);
    }
}

/// A computation that the test ends: each request waits with its cancel flag and its callback.
struct Pending {
    StatisticsWindow::Request request;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::function<void(std::optional<StatisticsWindow::Result>, QString)> done;
};

/// Statistics of one value for each channel, with a count that tells results apart.
StatisticsWindow::Result made_up(std::size_t channels, std::size_t count, double value) {
    ChannelStatistics channel;
    channel.finite_count = count;
    channel.count = count;
    channel.minimum = channel.maximum = channel.mean = channel.median = value;
    channel.standard_deviation = channel.variance = channel.mad = value;
    channel.average_deviation = channel.biweight_midvariance = channel.noise = value;
    channel.minimum_position = channel.maximum_position = starbench::PixelIndex{count, count};
    channel.minimum_count = channel.maximum_count = count;
    StatisticsWindow::Result result;
    result.channels.assign(channels, channel);
    if (channels == 3) {
        result.luminance = channel;
    }
    return result;
}

} // namespace

TEST_CASE("statistics window: numbers in every format", "[app][statistics_window]") {
    CHECK(statistics_value_text(0.5, StatisticsNumberFormat::real) == QStringLiteral("0.500000"));
    CHECK(statistics_value_text(0.00123456789, StatisticsNumberFormat::real) ==
          QStringLiteral("0.001235"));
    CHECK(statistics_value_text(0.5, StatisticsNumberFormat::bits8) == QStringLiteral("127.500"));
    CHECK(statistics_value_text(1.0, StatisticsNumberFormat::bits10) == QStringLiteral("1023.000"));
    CHECK(statistics_value_text(1.0, StatisticsNumberFormat::bits12) == QStringLiteral("4095.000"));
    CHECK(statistics_value_text(1.0, StatisticsNumberFormat::bits14) ==
          QStringLiteral("16383.000"));
    CHECK(statistics_value_text(1.0, StatisticsNumberFormat::bits16) ==
          QStringLiteral("65535.000"));
    // A variance on an integer scale is multiplied by the square of its largest value.
    CHECK(statistics_value_text(0.01, StatisticsNumberFormat::bits8, 2) ==
          QStringLiteral("650.250"));
    CHECK(statistics_value_text(-0.00123, StatisticsNumberFormat::scientific) ==
          QStringLiteral("-1.230000e-03"));
    // Too large for a cell in fixed notation: scientific in every format.
    CHECK(statistics_value_text(1e9, StatisticsNumberFormat::real) ==
          QStringLiteral("1.000000e+09"));
    CHECK(statistics_value_text(std::numeric_limits<double>::quiet_NaN(),
                                StatisticsNumberFormat::bits16) == QStringLiteral("–"));
}

TEST_CASE("statistics window: follows the active image and measures again after a step and undo",
          "[app][statistics_window]") {
    const Files files("app_statistics_follow");
    Shown shown("follow");
    ImageWindow* one = shown.open(files.one);
    StatisticsWindow& statistics = shown.statistics();
    // A command, not a process: no window of a process, nothing in the history.
    CHECK(shown.window.process_windows().empty());
    settle(statistics);
    CHECK(statistics.column_titles() == QStringList{QStringLiteral("Red"), QStringLiteral("Green"),
                                                    QStringLiteral("Blue"),
                                                    QStringLiteral("Luminance")});
    CHECK(statistics.session() == &one->session());
    const StatisticsNumberFormat real = StatisticsNumberFormat::real;
    check_all(statistics, *one->session().image(), all_options(), real);
    CHECK(one->session().document().history_position() == 0);
    CHECK(statistics.status_label()->text().contains(QStringLiteral("1728 pixels")));
    CHECK_FALSE(statistics.busy_indicator()->busy());

    // Another image becomes active: a grey one, without a luminance.
    ImageWindow* two = shown.open(files.two);
    settle(statistics);
    CHECK(statistics.session() == &two->session());
    CHECK(statistics.column_titles() == QStringList{QStringLiteral("Grey")});
    check_all(statistics, *two->session().image(), all_options(), real);

    // Pinned, the window stays with the first image while the second is active.
    REQUIRE(statistics.image_box()->count() == 3);
    statistics.pin(&one->session());
    CHECK(statistics.image_box()->currentIndex() == 1);
    settle(statistics);
    CHECK(statistics.session() == &one->session());
    shown.window.activate(two);
    settle(statistics);
    CHECK(statistics.session() == &one->session());

    // A step on the image measured, and its undo.
    const std::shared_ptr<const Image> before = one->session().image();
    QObject owner;
    starbench::ParameterSet parameters =
        starbench::app::test::process("midtone_stretch").default_parameters();
    parameters.set("midtone", 0.2);
    REQUIRE(one->session().apply(&owner, starbench::app::test::process("midtone_stretch"),
                                 parameters, starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !one->session().busy(); }));
    REQUIRE(one->session().image() != before);
    settle(statistics);
    check_all(statistics, *one->session().image(), all_options(), real);
    REQUIRE(one->session().undo(&owner));
    REQUIRE(wait_until([&] { return !one->session().busy(); }));
    settle(statistics);
    check_all(statistics, *before, all_options(), real);

    // Following the active image again.
    statistics.pin(nullptr);
    settle(statistics);
    CHECK(statistics.session() == &two->session());
    CHECK(statistics.image_box()->currentIndex() == 0);

    // The pinned image closed: back to the active one, and the window says so.
    statistics.pin(&one->session());
    settle(statistics);
    const QPointer<ImageWindow> closing(one);
    shown.window.close_image_window(one);
    REQUIRE(wait_until([&] { return closing.isNull(); }));
    REQUIRE(wait_until([&] { return statistics.session() == &two->session(); }));
    settle(statistics);
    CHECK(statistics.session() == &two->session());
    CHECK(statistics.status_label()->text().contains(QStringLiteral("pinned image was closed")));
    CHECK(statistics.image_box()->count() == 2);
}

TEST_CASE("statistics window: formats, normalisation, range and the selection",
          "[app][statistics_window]") {
    const Files files("app_statistics_options");
    Shown shown("options");
    ImageWindow* one = shown.open(files.one);
    StatisticsWindow& statistics = shown.statistics();
    settle(statistics);
    const std::shared_ptr<const Image> held = one->session().image();
    const Image& image = *held;

    for (const StatisticsNumberFormat format :
         {StatisticsNumberFormat::bits8, StatisticsNumberFormat::bits16,
          StatisticsNumberFormat::scientific, StatisticsNumberFormat::real}) {
        statistics.set_number_format(format);
        check_all(statistics, image, all_options(), format);
    }
    // Unscaled: the labels say so, and the values are the engine's own.
    CHECK(statistics.row_label(StatisticsRow::mad) == QStringLiteral("MAD × 1.4826"));
    statistics.set_normalised(false);
    CHECK(statistics.row_label(StatisticsRow::mad) == QStringLiteral("MAD"));
    CHECK(statistics.row_label(StatisticsRow::biweight_midvariance) ==
          QStringLiteral("Biweight midvariance"));
    check_all(statistics, image, all_options(), StatisticsNumberFormat::real);
    statistics.set_normalised(true);

    // A range: the samples at or outside it are counted and left out, here the darker half of
    // the background and the stars.
    statistics.set_range(starbench::StatisticsRange{0.0019, 0.5});
    settle(statistics);
    starbench::StatisticsOptions ranged = all_options();
    ranged.range = starbench::StatisticsRange{0.0019, 0.5};
    REQUIRE(starbench::image_statistics(image, ranged)[0].out_of_range_count > 0);
    check_all(statistics, image, ranged, StatisticsNumberFormat::real);
    // A low limit not below the high one is refused, and nothing is shown.
    statistics.set_range(starbench::StatisticsRange{0.5, 0.5});
    statistics.update_now();
    CHECK(statistics.value_text(StatisticsRow::mean, 0) == QStringLiteral("–"));
    CHECK(statistics.status_label()->text().contains(QStringLiteral("must be below")));
    statistics.set_range(std::nullopt);
    settle(statistics);

    // The selection as region: the whole image while there is none, then its pixels.
    statistics.set_selection_region(true);
    settle(statistics);
    CHECK(statistics.status_label()->text().contains(QStringLiteral("no selection")));
    check_all(statistics, image, all_options(), StatisticsNumberFormat::real);
    QObject owner;
    REQUIRE(one->session().select_shape(&owner, starbench::SelectionShape::ellipse(4, 3, 40, 30),
                                        2.0, starbench::SelectionCombination::replace));
    REQUIRE(wait_until([&] { return !one->session().busy(); }));
    settle(statistics);
    const starbench::app::SelectionView selection =
        starbench::app::selection_view(one->session().document());
    REQUIRE(selection.weights);
    starbench::StatisticsOptions masked = all_options();
    masked.mask = selection.weights->plane(0);
    REQUIRE(starbench::image_statistics(image, masked)[0].count < 48 * 36);
    check_all(statistics, image, masked, StatisticsNumberFormat::real);
    CHECK(statistics.status_label()->text().contains(QStringLiteral("the selection")));
    // Inverted, the other pixels.
    REQUIRE(one->session().invert_selection(&owner));
    REQUIRE(wait_until([&] { return !one->session().busy(); }));
    settle(statistics);
    masked.mask_inverted = true;
    check_all(statistics, image, masked, StatisticsNumberFormat::real);
    // Nothing of this changed the image.
    CHECK(starbench::test::identical(*one->session().image(), image));

    // A row switched off is computed and shown no more; the options are kept.
    statistics.set_row_shown(StatisticsRow::noise, false);
    CHECK_FALSE(statistics.cell(StatisticsRow::noise, 0)->isVisibleTo(&statistics));
    CHECK_FALSE(statistics.tab_separated_text().contains(QStringLiteral("Noise")));
    QSettings& store = shown.settings.settings.store();
    store.beginGroup(QString::fromLatin1(StatisticsWindow::settings_group));
    CHECK(store.value(QStringLiteral("hidden_rows")).toStringList() ==
          QStringList{QStringLiteral("noise")});
    CHECK(store.value(QStringLiteral("region")).toString() == QStringLiteral("selection"));
    store.endGroup();
}

TEST_CASE("statistics window: copy as text and save as CSV", "[app][statistics_window]") {
    const Files files("app_statistics_copy");
    Shown shown("copy");
    ImageWindow* one = shown.open(files.one);
    StatisticsWindow& statistics = shown.statistics();
    statistics.set_row_shown(StatisticsRow::noise, false);
    statistics.set_row_shown(StatisticsRow::minimum_position, false);
    settle(statistics);

    const QString text = statistics.tab_separated_text();
    const QStringList lines = text.trimmed().split(QLatin1Char('\n'));
    REQUIRE(lines.size() == 1 + 16);
    CHECK(lines[0] == QStringLiteral("Statistic\tRed\tGreen\tBlue\tLuminance"));
    CHECK(lines[1] == QStringLiteral("Samples\t1728\t1728\t1728\t1728"));
    CHECK(lines[4] ==
          QStringLiteral("Mean\t") + QStringList{statistics.value_text(StatisticsRow::mean, 0),
                                                 statistics.value_text(StatisticsRow::mean, 1),
                                                 statistics.value_text(StatisticsRow::mean, 2),
                                                 statistics.value_text(StatisticsRow::mean, 3)}
                                         .join(QLatin1Char('\t')));
    QApplication::clipboard()->clear();
    auto* copy = statistics.findChild<QPushButton*>(QStringLiteral("statistics_copy"));
    REQUIRE(copy != nullptr);
    copy->click();
    CHECK(QApplication::clipboard()->text() == text);

    const QString csv = statistics.csv_text();
    const QStringList rows = csv.trimmed().split(QLatin1Char('\n'));
    CHECK(rows[0] == QStringLiteral("# Starbench statistics"));
    CHECK(rows[1] == QStringLiteral("# Image: one, file one.fits"));
    CHECK(rows[2] == QStringLiteral("# Region: the whole image, 1728 pixels"));
    CHECK(rows[3] == QStringLiteral("# Range: every finite sample"));
    CHECK(rows[4] == QStringLiteral("# Numbers: Real, 0 to 1"));
    CHECK(rows[5].startsWith(QStringLiteral("# Scale estimators: normalised")));
    CHECK(rows[6] == QStringLiteral("Statistic,Red,Green,Blue,Luminance"));
    CHECK(rows.size() == 7 + 16);
    // The label and the positions, which hold a comma, in quotes.
    bool quoted = false;
    for (const QString& row : rows) {
        if (row.startsWith(QStringLiteral("\"Maximum at x, y\""))) {
            quoted = row.count(QLatin1Char('"')) == 2 + 4 * 2;
        }
    }
    CHECK(quoted);
    // No folder of the machine.
    const QString folder = QString::fromStdString(files.directory.string());
    CHECK_FALSE(csv.contains(folder));

    const QString path = QString::fromStdString((files.directory / "saved.csv").string());
    REQUIRE(statistics.save_csv(path));
    QFile saved(path);
    REQUIRE(saved.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(saved.readAll()) == csv);
    CHECK(statistics.status_label()->text().contains(QStringLiteral("saved.csv")));
    CHECK(one->session().document().history_position() == 0);
    {
        // A problem longer than the status line opens whole, with the markup of a file's name.
        const QString name =
            QStringLiteral("M 31 <b> ") + QString(200, QLatin1Char('x')) + QStringLiteral(".csv");
        CHECK_FALSE(
            statistics.save_csv(QString::fromStdString((files.directory / "missing").string()) +
                                QLatin1Char('/') + name));
        settle(statistics);
        auto* status = qobject_cast<starbench::app::SteadyText*>(statistics.status_label());
        REQUIRE(status != nullptr);
        CHECK(status->cut());
        starbench::app::TextPopup* popup = status->show_all();
        REQUIRE(popup != nullptr);
        CHECK(popup->text() == status->text());
        CHECK(popup->text().startsWith(name));
        popup->close();
    }
    {
        // Save as CSV asks for a CSV file beside the image, and the next time in the folder
        // chosen; a cancel writes nothing.
        namespace file_dialogs = starbench::app::file_dialogs;
        starbench::app::test::FileRequests requests;
        const QString image_folder = QFileInfo(one->session().file_path()).absolutePath();
        const QString asked = QString::fromStdString((files.directory / "asked.csv").string());
        requests.answer = {{asked}, {}};
        auto* save = statistics.findChild<QPushButton*>(QStringLiteral("statistics_save"));
        REQUIRE(save != nullptr);
        save->click();
        REQUIRE(requests.requests.size() == 1);
        CHECK(requests.requests[0].mode == file_dialogs::Mode::save_file);
        CHECK(requests.requests[0].title == QStringLiteral("Save Statistics as CSV"));
        CHECK(requests.requests[0].filter == QStringLiteral("CSV files (*.csv)"));
        CHECK(requests.requests[0].start == image_folder + QStringLiteral("/one statistics.csv"));
        CHECK(QFileInfo::exists(asked));
        requests.answer = {};
        save->click();
        REQUIRE(requests.requests.size() == 2);
        CHECK(requests.requests[1].start ==
              QFileInfo(asked).absolutePath() + QStringLiteral("/one statistics.csv"));
    }

    // The pixels at the extremes, counted without their positions, with rows of their own in the
    // Options menu.
    statistics.set_row_shown(StatisticsRow::maximum_position, false);
    settle(statistics);
    const auto engine = starbench::image_statistics(*one->session().image());
    CHECK(statistics.row_label(StatisticsRow::minimum_count) ==
          QStringLiteral("Pixels at the minimum"));
    CHECK(statistics.row_label(StatisticsRow::maximum_count) ==
          QStringLiteral("Pixels at the maximum"));
    for (std::size_t c = 0; c < engine.size(); ++c) {
        CHECK(statistics.value_text(StatisticsRow::minimum_count, c) ==
              QString::number(engine[c].minimum_count));
        CHECK(statistics.value_text(StatisticsRow::maximum_count, c) ==
              QString::number(engine[c].maximum_count));
    }
    CHECK(statistics.tab_separated_text().contains(
        QStringLiteral("\nPixels at the maximum\t%1\t").arg(engine[0].maximum_count)));
    auto* shown_count =
        statistics.findChild<QAction*>(QStringLiteral("statistics_show_maximum_count"));
    REQUIRE(shown_count != nullptr);
    shown_count->setChecked(false);
    CHECK_FALSE(statistics.cell(StatisticsRow::maximum_count, 0)->isVisibleTo(&statistics));
    CHECK_FALSE(statistics.csv_text().contains(QStringLiteral("Pixels at the maximum")));
}

TEST_CASE("statistics window: cells keep their place, and outdated results are never shown",
          "[app][statistics_window]") {
    const Files files("app_statistics_cancel");
    Shown shown("cancel");
    shown.open(files.one);
    StatisticsWindow& statistics = shown.statistics();
    std::vector<Pending> pending;
    statistics.set_computation(
        [&](StatisticsWindow::Request request, std::shared_ptr<std::atomic<bool>> cancel,
            std::function<void(std::optional<StatisticsWindow::Result>, QString)> done) {
            pending.push_back({std::move(request), std::move(cancel), std::move(done)});
        });
    // The request of the default options; the earlier computation of the window's own is
    // outdated by it.
    statistics.set_range(starbench::StatisticsRange{0.0, 1.0});
    statistics.update_now();
    REQUIRE(pending.size() == 1);
    CHECK(pending[0].request.range == starbench::StatisticsRange{0.0, 1.0});
    CHECK(pending[0].request.luminance);
    // The noise comes in a computation of its own, after the others.
    CHECK_FALSE(pending[0].request.compute.noise);
    CHECK(statistics.computing());
    CHECK(statistics.busy_indicator()->busy());
    QApplication::processEvents();
    QApplication::processEvents();
    const QSize size = statistics.size();
    const QRect cell = statistics.cell(StatisticsRow::mean, 1)->geometry();
    // The figures stand beside their labels, not at the far side of the window: the first
    // column begins within a section's spacing of the widest label.
    int labels_right = 0;
    for (const QLabel* label : statistics.findChildren<QLabel*>()) {
        if (label->objectName().startsWith(QStringLiteral("statistics_label_"))) {
            labels_right = std::max(labels_right, label->x() + label->sizeHint().width());
        }
    }
    REQUIRE(labels_right > 0);
    CHECK(statistics.cell(StatisticsRow::mean, 0)->x() >= labels_right);
    CHECK(statistics.cell(StatisticsRow::mean, 0)->x() <= labels_right + 40);

    pending[0].done(made_up(3, 7, 0.25), QString());
    REQUIRE(pending.size() == 2);
    CHECK(pending[1].request.compute.noise);
    CHECK_FALSE(pending[1].request.compute.median);
    CHECK(statistics.value_text(StatisticsRow::samples, 0) == QStringLiteral("7"));
    CHECK(statistics.value_text(StatisticsRow::noise, 0) == QStringLiteral("–"));
    pending[1].done(made_up(3, 7, 0.125), QString());
    CHECK(statistics.value_text(StatisticsRow::noise, 3) == QStringLiteral("0.125000"));
    CHECK(statistics.value_text(StatisticsRow::mean, 3) == QStringLiteral("0.250000"));
    CHECK_FALSE(statistics.computing());

    // The widest values, in the widest format: nothing moves.
    statistics.set_number_format(StatisticsNumberFormat::scientific);
    statistics.set_range(starbench::StatisticsRange{0.0, 0.9});
    statistics.update_now();
    REQUIRE(pending.size() == 3);
    pending[2].done(made_up(3, 99999, -1.5e-300), QString());
    pending[3].done(made_up(3, 99999, -1.5e-300), QString());
    QApplication::processEvents();
    CHECK(statistics.value_text(StatisticsRow::mean, 1) == QStringLiteral("-1.500000e-300"));
    CHECK(statistics.value_text(StatisticsRow::maximum_position, 1) ==
          QStringLiteral("99999, 99999"));
    CHECK(statistics.value_text(StatisticsRow::maximum_count, 1) == QStringLiteral("99999"));
    CHECK(statistics.size() == size);
    CHECK(statistics.cell(StatisticsRow::mean, 1)->geometry() == cell);

    // Two requests in a row: the first is cancelled, and its late result is never shown.
    statistics.set_range(starbench::StatisticsRange{0.0, 0.8});
    statistics.update_now();
    statistics.set_range(starbench::StatisticsRange{0.0, 0.7});
    statistics.update_now();
    REQUIRE(pending.size() == 6);
    CHECK(pending[4].cancel->load());
    CHECK_FALSE(pending[5].cancel->load());
    // While it computes the old values stay, dimmed, in their place.
    CHECK(statistics.value_text(StatisticsRow::samples, 0) == QStringLiteral("99999"));
    pending[5].done(made_up(3, 5, 0.5), QString());
    pending[4].done(made_up(3, 4, 0.75), QString());
    CHECK(statistics.value_text(StatisticsRow::samples, 0) == QStringLiteral("5"));
    REQUIRE(pending.size() == 7);
    CHECK(pending[6].request.range == starbench::StatisticsRange{0.0, 0.7});
    // A change while the noise computes cancels it too.
    statistics.set_range(starbench::StatisticsRange{0.0, 0.6});
    statistics.update_now();
    CHECK(pending[6].cancel->load());
    pending[6].done(made_up(3, 5, 0.875), QString());
    CHECK(statistics.value_text(StatisticsRow::noise, 0) != QStringLiteral("0.875000"));
    // A computation that fails says why.
    REQUIRE(pending.size() == 8);
    pending[7].done(std::nullopt, QStringLiteral("not enough memory"));
    CHECK(statistics.status_label()->text().contains(QStringLiteral("not enough memory")));
    CHECK_FALSE(statistics.computing());
    CHECK(statistics.size() == size);
}

TEST_CASE("statistics window: the surface brightness of the median of a flux-calibrated image",
          "[app][statistics_window][flux_calibration]") {
    const auto directory = starbench::test::fresh_directory("app_statistics_flux");
    Image image = starbench::app::test::linear_image(48, 36, 3, 1);
    starbench::FluxScale scale;
    scale.pixel_scale = 2.0;
    scale.catalogue = std::string(starbench::flux_catalogue_name);
    for (const double zero_point : {20.5, 21.0, 19.75}) {
        scale.channels.push_back(starbench::FluxChannelScale{.zero_point = zero_point,
                                                             .zero_point_error = 0.01,
                                                             .pivot_wavelength = 550.0,
                                                             .passband = "ideal_green"});
    }
    starbench::write_flux_scale(image.metadata(), scale);
    starbench::save_image(image, directory / "calibrated.fits");
    starbench::save_image(starbench::app::test::linear_image(40, 30, 1, 2),
                          directory / "plain.fits");

    Shown shown("flux");
    ImageWindow* calibrated = shown.open(directory / "calibrated.fits");
    StatisticsWindow& statistics = shown.statistics();
    settle(statistics);
    CHECK(statistics.row_label(StatisticsRow::surface_brightness) ==
          QStringLiteral("Median, mag/arcsec²"));
    const auto expected =
        starbench::image_statistics(*calibrated->session().image(), all_options());
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        const double magnitude =
            scale.channels[c].zero_point - 2.5 * std::log10(expected[c].median / (2.0 * 2.0));
        CHECK(statistics.value_text(StatisticsRow::surface_brightness, c) ==
              QString::number(magnitude, 'f', 2));
    }
    // The luminance mixes channels of other zero points: no value.
    CHECK(statistics.value_text(StatisticsRow::surface_brightness, 3) == QStringLiteral("–"));

    // An image without a flux calibration has none.
    shown.open(directory / "plain.fits");
    settle(statistics);
    CHECK(statistics.value_text(StatisticsRow::surface_brightness, 0) == QStringLiteral("–"));
}
