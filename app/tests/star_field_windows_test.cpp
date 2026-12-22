// SPDX-License-Identifier: GPL-3.0-or-later

// Star Measurement and Aberration Inspector: opened from their entries among the processes, they
// follow the active image and a pinned one and show the engine's figures; Star Measurement shows
// a map, every star (picking one asks its image window to show it), copies and saves the stars as
// CSV and measures files; Aberration Inspector makes the mosaic with the image window's display
// stretch, labels its crops, says what the stars tell and opens the mosaic as a new image.
// Neither changes the image. Their cells keep their size and place whatever values they show,
// and a result of a request that a newer one replaced is never shown: there the test decides when
// each measurement ends instead of relying on timing.

#include "aberration_inspector_window.h"
#include "app_test_support.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "main_window.h"
#include "process_catalogue.h"
#include "small_widgets.h"
#include "source_texts.h"
#include "star_image_support.h"
#include "star_measurement_window.h"
#include "test_support.h"
#include <QTranslator>

#include <starbench/image_io.h>
#include <starbench/star_field.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QRectF>
#include <QSettings>
#include <QSignalSpy>
#include <QSizeF>
#include <QStringList>
#include <QTabWidget>
#include <QTableWidget>
#include <QTest>
#include <QThread>
#include <QThreadPool>
#include <QWidget>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

using starbench::Image;
using starbench::app::AberrationFigure;
using starbench::app::AberrationInspectorWindow;
using starbench::app::AberrationZoom;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::star_number_text;
using starbench::app::StarCount;
using starbench::app::StarFieldProfile;
using starbench::app::StarFieldWindow;
using starbench::app::StarFigure;
using starbench::app::StarFigureColumn;
using starbench::app::StarFrameRow;
using starbench::app::StarMeasurementWindow;
using starbench::app::StarWidthUnit;
using starbench::app::test::star_image;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// Star fields in a fresh folder: a uniform one with a focal length and pixel size in its
/// header, and one whose stars grow towards the right.
struct Files {
    explicit Files(const char* folder)
        : directory(starbench::test::fresh_directory(folder)), uniform(directory / "uniform.fits"),
          tilted(directory / "tilted.fits") {
        Image flat = star_image(480, 360, 3.0, 0.0);
        flat.metadata().keywords.push_back({"FOCALLEN", 400.0, ""});
        flat.metadata().keywords.push_back({"XPIXSZ", 3.76, ""});
        starbench::save_image(flat, uniform);
        starbench::save_image(star_image(480, 360, 3.0, 1.6), tilted);
    }

    std::filesystem::path directory;
    std::filesystem::path uniform;
    std::filesystem::path tilted;
};

struct Shown {
    explicit Shown(const char* name)
        : settings(QStringLiteral("star-windows-") + QString::fromLatin1(name)) {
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

    StarMeasurementWindow& measurement() {
        window.open_entry(starbench::app::find_entry("star_measurement"));
        StarMeasurementWindow* opened = window.star_measurement_window();
        REQUIRE(opened != nullptr);
        REQUIRE(wait_until([&] { return opened->isVisible(); }));
        return *opened;
    }

    AberrationInspectorWindow& inspector() {
        window.open_entry(starbench::app::find_entry("aberration_inspector"));
        AberrationInspectorWindow* opened = window.aberration_inspector_window();
        REQUIRE(opened != nullptr);
        REQUIRE(wait_until([&] { return opened->isVisible(); }));
        return *opened;
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

/// Waits until the window shows the result of what it measures now.
void settle(StarFieldWindow& window) {
    window.update_now();
    REQUIRE(wait_until([&] { return !window.computing() && window.result() != nullptr; }));
    window.update_now();
    REQUIRE(wait_until([&] { return !window.computing(); }));
}

starbench::StarFieldReport engine_report(const Image& image, StarFieldProfile profile,
                                         std::size_t grid = 3) {
    starbench::StarFieldOptions options;
    options.grid = grid;
    if (profile != StarFieldProfile::gaussian) {
        options.detection.profile = starbench::StarProfile::moffat;
    }
    if (profile == StarFieldProfile::moffat_beta_4) {
        options.detection.moffat_beta = 4.0;
    }
    return starbench::inspect_star_field(image, options);
}

struct Pending {
    StarFieldWindow::Request request;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::function<void(std::optional<StarFieldWindow::Result>, QString)> done;
};

/// A result whose figures all have the value given and whose counts are count.
StarFieldWindow::Result made_up(std::size_t count, double value) {
    StarFieldWindow::Result result;
    starbench::StarFieldSummary& summary = result.report.summary;
    summary.found = summary.fitted = summary.used = summary.saturated = summary.faint = count;
    summary.crowded = summary.edge = summary.poor_fit = summary.rejected = count;
    for (starbench::StarSpread* spread :
         {&summary.fwhm, &summary.fwhm_major, &summary.hfd, &summary.eccentricity,
          &summary.axis_ratio, &summary.beta}) {
        *spread = starbench::StarSpread{count, value, value, value, value, value};
    }
    result.scale = starbench::ImagePixelScale{value, "plate solution"};
    result.report.measurement.width = 480;
    result.report.measurement.height = 360;
    return result;
}

/// The median and the deviation (1.4826 MAD) of values, as the engine gives them.
starbench::StarSpread spread_of(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const auto median = [](const std::vector<double>& sorted) {
        const std::size_t n = sorted.size();
        return n % 2 == 1 ? sorted[n / 2] : 0.5 * (sorted[n / 2 - 1] + sorted[n / 2]);
    };
    starbench::StarSpread spread{values.size(), median(values), 0.0,
                                 0.0,           values.front(), values.back()};
    std::vector<double> deviations;
    for (const double value : values) {
        spread.mean += value / static_cast<double>(values.size());
        deviations.push_back(std::abs(value - spread.median));
    }
    std::sort(deviations.begin(), deviations.end());
    spread.deviation = 1.4826 * median(deviations);
    return spread;
}

/// A result of 24 x 18 stars, all used, on a grid over an image of 480 x 360 pixels: the FWHM
/// of the star in column i and row j at (x, y) is fwhm(x, y, i, j), the eccentricity 0.3.
template <typename Fwhm> StarFieldWindow::Result field_result(Fwhm fwhm, double scale) {
    StarFieldWindow::Result result;
    starbench::StarMeasurement& measurement = result.report.measurement;
    measurement.width = 480;
    measurement.height = 360;
    std::vector<double> widths;
    for (std::size_t j = 0; j < 18; ++j) {
        for (std::size_t i = 0; i < 24; ++i) {
            starbench::MeasuredStar star;
            star.x = (static_cast<double>(i) + 0.5) * 20.0;
            star.y = (static_cast<double>(j) + 0.5) * 20.0;
            star.fwhm = star.fwhm_major = star.hfd = fwhm(star.x, star.y, i, j);
            star.eccentricity = 0.3;
            star.amplitude = 0.5;
            measurement.stars.push_back(star);
            result.report.summary.uses.push_back(starbench::StarUse::used);
            widths.push_back(star.fwhm);
        }
    }
    starbench::StarFieldSummary& summary = result.report.summary;
    summary.found = summary.fitted = summary.used = widths.size();
    summary.fwhm = summary.fwhm_major = summary.hfd = spread_of(widths);
    summary.eccentricity = spread_of(std::vector<double>(widths.size(), 0.3));
    result.scale = starbench::ImagePixelScale{scale, "plate solution"};
    return result;
}

/// Labels of 8 units a character and 14 high.
QSizeF box_of(const QString& text) { return {8.0 * static_cast<double>(text.size()) + 8.0, 14.0}; }

} // namespace

TEST_CASE("star measurement window: the engine's figures, following and pinning",
          "[app][star_field_windows]") {
    const Files files("app_star_measurement_follow");
    Shown shown("measurement_follow");
    ImageWindow* uniform = shown.open(files.uniform);
    StarMeasurementWindow& window = shown.measurement();
    CHECK(shown.window.process_windows().empty());
    window.set_profile(StarFieldProfile::moffat);
    settle(window);
    CHECK(window.session() == &uniform->session());
    const starbench::StarFieldReport expected =
        engine_report(*uniform->session().image(), StarFieldProfile::moffat);
    const starbench::StarFieldSummary& summary = expected.summary;
    REQUIRE(summary.used > 100);
    CHECK(window.count_text(StarCount::used) == QString::number(summary.used));
    CHECK(window.count_text(StarCount::found) == QString::number(summary.fitted));
    CHECK(window.count_text(StarCount::rejected) == QString::number(summary.rejected));
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::median) ==
          star_number_text(summary.fwhm.median, 2));
    CHECK(window.figure_text(StarFigure::eccentricity, StarFigureColumn::mean) ==
          star_number_text(summary.eccentricity.mean, 3));
    CHECK(window.figure_text(StarFigure::beta, StarFigureColumn::median) ==
          star_number_text(summary.beta.median, 2));
    // 400 mm and 3.76 µm pixels: 1.939 arcseconds per pixel.
    CHECK(window.scale_text().startsWith(QStringLiteral("1.939″ per pixel")));
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::other_unit) ==
          star_number_text(summary.fwhm.median * 206.264806 * 3.76 / 400.0, 2));
    CHECK(window.figure_text(StarFigure::eccentricity, StarFigureColumn::other_unit) ==
          QStringLiteral("–"));
    CHECK(window.status_label()->text().contains(QString::number(summary.used)));
    CHECK_FALSE(window.busy_indicator()->busy());
    CHECK(window.map().values.size() > 50);

    // The Gaussian profile gives other figures, as the engine does.
    window.set_profile(StarFieldProfile::gaussian);
    settle(window);
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::median) ==
          star_number_text(engine_report(*uniform->session().image(), StarFieldProfile::gaussian)
                               .summary.fwhm.median,
                           2));
    CHECK(window.figure_text(StarFigure::beta, StarFigureColumn::median) == QStringLiteral("–"));

    // Another image becomes active; without a scale in its header.
    ImageWindow* tilted = shown.open(files.tilted);
    settle(window);
    CHECK(window.session() == &tilted->session());
    CHECK(window.scale_text().startsWith(QStringLiteral("unknown")));
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::other_unit) ==
          QStringLiteral("–"));

    // Pinned, it stays with the first image while the second is active.
    window.pin(&uniform->session());
    settle(window);
    shown.window.activate(tilted);
    settle(window);
    CHECK(window.session() == &uniform->session());
    CHECK(window.image_box()->currentIndex() == 1);

    // The pinned image closed: back to the active one, and the window says so.
    const QPointer<ImageWindow> closing(uniform);
    shown.window.close_image_window(uniform);
    REQUIRE(wait_until([&] { return closing.isNull(); }));
    REQUIRE(wait_until([&] { return window.session() == &tilted->session(); }));
    CHECK(window.status_label()->text().contains(QStringLiteral("pinned image was closed")));
    CHECK(tilted->session().document().history_position() == 0);
}

TEST_CASE("star measurement window: stars, their profile, copy and CSV",
          "[app][star_field_windows]") {
    const Files files("app_star_measurement_stars");
    Shown shown("measurement_stars");
    ImageWindow* uniform = shown.open(files.uniform);
    StarMeasurementWindow& window = shown.measurement();
    window.set_profile(StarFieldProfile::moffat_beta_4);
    settle(window);
    const starbench::StarFieldReport expected =
        engine_report(*uniform->session().image(), StarFieldProfile::moffat_beta_4);
    QTableWidget* table = window.stars_table();
    REQUIRE(table->rowCount() == static_cast<int>(expected.measurement.stars.size()));
    CHECK(table->item(0, 3)->text() == star_number_text(expected.measurement.stars[0].fwhm, 2));
    CHECK(table->item(0, 7)->text() == QStringLiteral("4.00"));

    // Picking a star marks it and asks its image window to show it.
    QSignalSpy picked(&window, &StarMeasurementWindow::star_picked);
    window.pages()->setCurrentIndex(1);
    window.pick_star(5);
    REQUIRE(picked.size() == 1);
    CHECK(window.picked_star() == std::optional<std::size_t>(5));
    CHECK(picked[0][1].toDouble() == expected.measurement.stars[5].x);
    CHECK(picked[0][2].toDouble() == expected.measurement.stars[5].y);

    // Sorted by FWHM, the picked star stays picked.
    table->sortItems(3, Qt::DescendingOrder);
    const double widest = table->item(0, 3)->data(Qt::UserRole).toDouble();
    for (int row = 1; row < table->rowCount(); ++row) {
        const double fwhm = table->item(row, 3)->data(Qt::UserRole).toDouble();
        if (!std::isnan(fwhm)) {
            CHECK(fwhm <= widest);
        }
    }

    // Copy and CSV take every row, with a header that names the image and the profile.
    const QString text = window.stars_tab_separated_text();
    CHECK(text.split(QLatin1Char('\n'), Qt::SkipEmptyParts).size() == table->rowCount() + 1);
    const QString csv = window.stars_csv_text();
    CHECK(csv.startsWith(QStringLiteral("# Starbench star measurement\n# Image: uniform, file "
                                        "uniform.fits\n# Profile: Moffat, β = 4\n")));
    CHECK(csv.contains(QStringLiteral("# Scale: 1.9389 arcseconds per pixel")));
    CHECK_FALSE(csv.contains(QString::fromStdString(files.directory.string())));
    const QString path = QString::fromStdString((files.directory / "stars.csv").string());
    REQUIRE(window.save_stars_csv(path));
    QFile saved(path);
    REQUIRE(saved.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(saved.readAll()) == csv);
    CHECK(uniform->session().document().history_position() == 0);
    {
        // Save as CSV asks for a CSV file named after the image, beside it.
        starbench::app::test::FileRequests requests;
        const QString asked = QString::fromStdString((files.directory / "asked.csv").string());
        requests.answer = {{asked}, {}};
        auto* save = window.findChild<QPushButton*>(QStringLiteral("star_measurement_save"));
        REQUIRE(save != nullptr);
        save->click();
        REQUIRE(requests.requests.size() == 1);
        CHECK(requests.requests[0].mode == starbench::app::file_dialogs::Mode::save_file);
        CHECK(requests.requests[0].title == QStringLiteral("Save Stars as CSV"));
        CHECK(requests.requests[0].filter == QStringLiteral("CSV files (*.csv)"));
        CHECK(requests.requests[0].start.endsWith(QStringLiteral("/uniform stars.csv")));
        QFile asked_file(asked);
        REQUIRE(asked_file.open(QIODevice::ReadOnly));
        CHECK(QString::fromUtf8(asked_file.readAll()) == csv);
    }
}

TEST_CASE("star measurement window: the profile of a colour image shows its luminance",
          "[app][star_field_windows]") {
    // Two images of one luminance, a grey one and a coloured one whose mean over the channels is
    // lower: the stars measured are the same, and so are the pixels drawn beside the profile.
    const auto directory = starbench::test::fresh_directory("app_star_measurement_colour");
    const Image stars = star_image();
    Image grey(stars.width(), stars.height(), 3);
    Image coloured(stars.width(), stars.height(), 3);
    for (std::size_t y = 0; y < stars.height(); ++y) {
        for (std::size_t x = 0; x < stars.width(); ++x) {
            const float value = stars.at(x, y, 0);
            for (std::size_t c = 0; c < 3; ++c) {
                grey.at(x, y, c) = value;
            }
            coloured.at(x, y, 0) = value;
            coloured.at(x, y, 1) =
                value * static_cast<float>((1.0 - 0.2126 - 0.4 * 0.0722) / 0.7152);
            coloured.at(x, y, 2) = value * 0.4F;
        }
    }
    starbench::save_image(grey, directory / "grey.fits");
    starbench::save_image(coloured, directory / "coloured.fits");

    Shown shown("measurement_colour");
    shown.open(directory / "grey.fits");
    StarMeasurementWindow& window = shown.measurement();
    // The choice of the profile above the pages has the same name.
    auto* profile = window.pages()->findChild<QWidget*>(QStringLiteral("star_measurement_profile"));
    REQUIRE(profile != nullptr);
    window.pages()->setCurrentIndex(1);
    const auto drawn = [&] {
        settle(window);
        window.pick_star(5);
        REQUIRE(window.picked_star() == std::optional<std::size_t>(5));
        QImage picture(400, 300, QImage::Format_Grayscale8);
        profile->resize(picture.size());
        profile->render(&picture);
        return picture;
    };
    const QImage of_grey = drawn();
    shown.open(directory / "coloured.fits");
    const QImage of_coloured = drawn();
    int different = 0;
    for (int y = 0; y < of_grey.height(); ++y) {
        for (int x = 0; x < of_grey.width(); ++x) {
            if (std::abs(qGray(of_grey.pixel(x, y)) - qGray(of_coloured.pixel(x, y))) > 30) {
                ++different;
            }
        }
    }
    CHECK(different <= 5);
}

TEST_CASE("star measurement window: widths in pixels or arcseconds", "[app][star_field_windows]") {
    const Files files("app_star_measurement_units");
    Shown shown("measurement_units");
    ImageWindow* uniform = shown.open(files.uniform);
    StarMeasurementWindow& window = shown.measurement();
    window.set_profile(StarFieldProfile::moffat_beta_4);
    settle(window);
    const starbench::StarFieldReport expected =
        engine_report(*uniform->session().image(), StarFieldProfile::moffat_beta_4);
    const starbench::StarFieldSummary& summary = expected.summary;
    REQUIRE(window.result()->scale.has_value());
    const double scale = window.result()->scale->arcsec_per_pixel;
    QTableWidget* stars = window.stars_table();
    const auto header = [](QTableWidget* table, int column) {
        return table->horizontalHeaderItem(column)->text();
    };

    // Pixels by default, and the labels say so.
    CHECK(window.width_unit() == StarWidthUnit::pixels);
    CHECK_FALSE(window.widths_in_arcseconds());
    CHECK(window.figure_label(StarFigure::fwhm) == QStringLiteral("FWHM (px)"));
    CHECK(window.figure_label(StarFigure::hfd) == QStringLiteral("Half flux diameter (px)"));
    CHECK(window.column_title(StarFigureColumn::other_unit) == QStringLiteral("Median ″"));
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::other_unit) ==
          star_number_text(summary.fwhm.median * scale, 2));
    CHECK(header(stars, 3) == QStringLiteral("FWHM (px)"));
    CHECK(header(stars, 6) == QStringLiteral("HFD (px)"));
    // Copy and CSV give both units in columns of their own.
    const QString text = window.stars_tab_separated_text();
    const QString csv = window.stars_csv_text();
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    CHECK(lines[0] == QStringLiteral("No.\tx\ty\tFWHM\tFWHM arcsec\tEccentricity\tAngle\tHFD\t"
                                     "HFD arcsec\tβ\tS/N\tUse"));
    const starbench::MeasuredStar& first = expected.measurement.stars[0];
    const QStringList fields = lines[1].split(QLatin1Char('\t'));
    CHECK(fields[3] == star_number_text(first.fwhm, 2));
    CHECK(fields[4] == star_number_text(first.fwhm * scale, 2));
    CHECK(fields[7] == star_number_text(first.hfd, 2));
    CHECK(fields[8] == star_number_text(first.hfd * scale, 2));
    QApplication::processEvents();
    const QSize size = window.size();
    const QRect cell = window.figure_cell(StarFigure::fwhm, StarFigureColumn::median)->geometry();
    const QRect last =
        window.figure_cell(StarFigure::fwhm, StarFigureColumn::other_unit)->geometry();

    // Arcseconds: every width of the figures, the stars table and the profile; the last column
    // gives the median in pixels.
    window.width_unit_box()->setCurrentIndex(1);
    CHECK(window.width_unit() == StarWidthUnit::arcseconds);
    CHECK(window.widths_in_arcseconds());
    CHECK(window.figure_label(StarFigure::fwhm) == QStringLiteral("FWHM (″)"));
    CHECK(window.figure_label(StarFigure::fwhm_major) == QStringLiteral("FWHM, longest axis (″)"));
    CHECK(window.figure_label(StarFigure::hfd) == QStringLiteral("Half flux diameter (″)"));
    CHECK(window.figure_label(StarFigure::eccentricity) == QStringLiteral("Eccentricity"));
    CHECK(window.column_title(StarFigureColumn::other_unit) == QStringLiteral("Median px"));
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::median) ==
          star_number_text(summary.fwhm.median * scale, 2));
    CHECK(window.figure_text(StarFigure::hfd, StarFigureColumn::deviation) ==
          star_number_text(summary.hfd.deviation * scale, 2));
    CHECK(window.figure_text(StarFigure::fwhm_major, StarFigureColumn::maximum) ==
          star_number_text(summary.fwhm_major.maximum * scale, 2));
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::other_unit) ==
          star_number_text(summary.fwhm.median, 2));
    CHECK(window.figure_text(StarFigure::eccentricity, StarFigureColumn::median) ==
          star_number_text(summary.eccentricity.median, 3));
    CHECK(header(stars, 3) == QStringLiteral("FWHM (″)"));
    CHECK(header(stars, 6) == QStringLiteral("HFD (″)"));
    CHECK(stars->item(0, 3)->text() == star_number_text(first.fwhm * scale, 2));
    CHECK(stars->item(0, 6)->text() == star_number_text(first.hfd * scale, 2));
    // What is copied and saved does not depend on the choice, and nothing moved.
    CHECK(window.stars_tab_separated_text() == text);
    CHECK(window.stars_csv_text() == csv);
    QApplication::processEvents();
    CHECK(window.size() == size);
    CHECK(window.figure_cell(StarFigure::fwhm, StarFigureColumn::median)->geometry() == cell);
    CHECK(window.figure_cell(StarFigure::fwhm, StarFigureColumn::other_unit)->geometry() == last);

    // The choice is kept for the next session.
    QSettings& store = shown.settings.settings.store();
    store.beginGroup(QStringLiteral("star_measurement"));
    CHECK(store.value(QStringLiteral("widths")).toString() == QStringLiteral("arcseconds"));
    store.endGroup();
    {
        StarMeasurementWindow again([] { return std::vector<starbench::app::ImageSession*>{}; },
                                    store);
        CHECK(again.width_unit() == StarWidthUnit::arcseconds);
        CHECK(again.width_unit_box()->currentIndex() == 1);
    }

    // An image without a scale: its widths stay in pixels, and the window says why.
    shown.open(files.tilted);
    settle(window);
    REQUIRE_FALSE(window.result()->scale.has_value());
    CHECK(window.width_unit() == StarWidthUnit::arcseconds);
    CHECK_FALSE(window.widths_in_arcseconds());
    CHECK(window.scale_text().startsWith(QStringLiteral("unknown")));
    CHECK(window.scale_text().endsWith(QStringLiteral("so the widths are shown in pixels")));
    CHECK(window.figure_label(StarFigure::fwhm) == QStringLiteral("FWHM (px)"));
    CHECK(window.column_title(StarFigureColumn::other_unit) == QStringLiteral("Median ″"));
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::other_unit) ==
          QStringLiteral("–"));
    CHECK(header(stars, 3) == QStringLiteral("FWHM (px)"));

    // Frames: FWHM in both units, the chosen one first; a file without a scale has a dash in
    // arcseconds and its pixels beside it.
    window.set_frame_measurement(
        [](const QString& file, const starbench::StarDetectionOptions&, const std::atomic<bool>&) {
            StarFrameRow row;
            row.file = file;
            row.fwhm = file.endsWith(QStringLiteral("a.fits")) ? 2.0 : 2.5;
            row.arcsec = file.endsWith(QStringLiteral("a.fits")) ? 3.0 : std::nan("");
            row.weight = 1.0;
            return row;
        });
    window.set_frame_files({QStringLiteral("a.fits"), QStringLiteral("b.fits")});
    window.measure_frames();
    REQUIRE(wait_until([&] { return !window.measuring_frames(); }));
    QTableWidget* frames = window.frames_table();
    CHECK(header(frames, 3) == QStringLiteral("FWHM (″)"));
    CHECK(header(frames, 4) == QStringLiteral("FWHM (px)"));
    CHECK(frames->item(0, 3)->text() == QStringLiteral("3.00"));
    CHECK(frames->item(0, 4)->text() == QStringLiteral("2.00"));
    CHECK(frames->item(1, 3)->text() == QStringLiteral("–"));
    CHECK(frames->item(1, 4)->text() == QStringLiteral("2.50"));
    const QString frames_csv = window.frames_csv_text();
    window.set_width_unit(StarWidthUnit::pixels);
    CHECK(window.width_unit_box()->currentIndex() == 0);
    CHECK(header(frames, 3) == QStringLiteral("FWHM (px)"));
    CHECK(header(frames, 4) == QStringLiteral("FWHM (″)"));
    CHECK(frames->item(0, 3)->text() == QStringLiteral("2.00"));
    CHECK(frames->item(1, 4)->text() == QStringLiteral("–"));
    CHECK(window.frames_csv_text() == frames_csv);
    CHECK(frames_csv.contains(QStringLiteral("File,Stars,Used,FWHM,FWHM arcsec,")));
}

TEST_CASE("star measurement window: files measured one after the other",
          "[app][star_field_windows]") {
    const Files files("app_star_measurement_frames");
    Shown shown("measurement_frames");
    StarMeasurementWindow& window = shown.measurement();
    // The real measurement of two files and one that cannot be read.
    const QStringList chosen{QString::fromStdString(files.uniform.string()),
                             QString::fromStdString(files.tilted.string()),
                             QString::fromStdString((files.directory / "none.fits").string())};
    {
        // Choose Files... asks for image files to open.
        starbench::app::test::FileRequests requests;
        auto* choose =
            window.findChild<QPushButton*>(QStringLiteral("star_measurement_add_frames"));
        REQUIRE(choose != nullptr);
        choose->click();
        REQUIRE(requests.requests.size() == 1);
        CHECK(requests.requests[0].mode == starbench::app::file_dialogs::Mode::open_files);
        CHECK(requests.requests[0].title == QStringLiteral("Choose Files to Measure"));
        CHECK(requests.requests[0].filter == starbench::app::image_files_filter());
        CHECK(window.frame_files().isEmpty());
        requests.answer = {chosen, {}};
        choose->click();
        CHECK(window.frame_files() == chosen);
    }
    window.measure_frames();
    REQUIRE(wait_until([&] { return !window.measuring_frames(); }));
    REQUIRE(window.frame_rows().size() == 3);
    CHECK(window.frame_rows()[0].problem.isEmpty());
    CHECK(window.frame_rows()[0].stars > 100);
    CHECK(std::isfinite(window.frame_rows()[0].arcsec));
    CHECK(std::isnan(window.frame_rows()[1].arcsec));
    CHECK_FALSE(window.frame_rows()[2].problem.isEmpty());
    // Relative to the best file.
    const std::vector<double> weights = window.relative_weights();
    CHECK(std::max(weights[0], weights[1]) == 1.0);
    CHECK(std::min(weights[0], weights[1]) > 0.0);
    CHECK(std::isnan(weights[2]));
    CHECK(window.frames_table()->rowCount() == 3);
    const QString csv = window.frames_csv_text();
    CHECK(csv.contains(QStringLiteral("\nuniform.fits,")));
    CHECK(csv.contains(QStringLiteral("\nnone.fits,")));

    // Stopping: what is running is cancelled and never shown.
    std::vector<std::shared_ptr<std::atomic<bool>>> started;
    std::atomic<bool> release{false};
    window.set_frame_measurement([&](const QString& file, const starbench::StarDetectionOptions&,
                                     const std::atomic<bool>& cancel) {
        while (!release.load() && !cancel.load()) {
            QThread::msleep(1);
        }
        StarFrameRow row;
        row.file = file;
        row.weight = 1.0;
        return row;
    });
    window.measure_frames();
    CHECK(window.measuring_frames());
    CHECK(window.frame_rows().empty());
    window.cancel_frames();
    CHECK_FALSE(window.measuring_frames());
    release.store(true);
    QThreadPool::globalInstance()->waitForDone();
    QApplication::processEvents();
    CHECK(window.frame_rows().empty());
}

TEST_CASE("star measurement window: cells keep their place, and outdated results are never "
          "shown",
          "[app][star_field_windows]") {
    const Files files("app_star_measurement_cancel");
    Shown shown("measurement_cancel");
    shown.open(files.uniform);
    StarMeasurementWindow& window = shown.measurement();
    std::vector<Pending> pending;
    window.set_computation(
        [&](StarFieldWindow::Request request, std::shared_ptr<std::atomic<bool>> cancel,
            std::function<void(std::optional<StarFieldWindow::Result>, QString)> done) {
            pending.push_back({std::move(request), std::move(cancel), std::move(done)});
        });
    window.set_profile(StarFieldProfile::gaussian);
    window.update_now();
    window.set_profile(StarFieldProfile::moffat);
    window.update_now();
    REQUIRE(pending.size() == 2);
    CHECK(pending[0].cancel->load());
    CHECK(pending[1].request.options.detection.profile == starbench::StarProfile::moffat);
    CHECK(window.computing());
    QApplication::processEvents();
    const QSize size = window.size();
    const QRect cell = window.figure_cell(StarFigure::fwhm, StarFigureColumn::median)->geometry();

    // The late result of the first request is never shown.
    pending[1].done(made_up(7, 3.5), QString());
    pending[0].done(made_up(9, 9.5), QString());
    CHECK(window.figure_text(StarFigure::fwhm, StarFigureColumn::median) == QStringLiteral("3.50"));
    CHECK(window.count_text(StarCount::used) == QStringLiteral("7"));
    CHECK_FALSE(window.computing());

    // The widest values: nothing moves.
    window.set_profile(StarFieldProfile::moffat_beta_4);
    window.update_now();
    REQUIRE(pending.size() == 3);
    pending[2].done(made_up(99999, -1234.5), QString());
    QApplication::processEvents();
    CHECK(window.figure_text(StarFigure::eccentricity, StarFigureColumn::median) ==
          QStringLiteral("-1234.500"));
    CHECK(window.size() == size);
    CHECK(window.figure_cell(StarFigure::fwhm, StarFigureColumn::median)->geometry() == cell);

    // A measurement that fails says why.
    window.set_profile(StarFieldProfile::gaussian);
    window.update_now();
    REQUIRE(pending.size() == 4);
    pending[3].done(std::nullopt, QStringLiteral("not enough memory"));
    CHECK(window.status_label()->text().contains(QStringLiteral("not enough memory")));
    CHECK(window.size() == size);
}

TEST_CASE("star measurement window: contour lines with their values on the map",
          "[app][star_field_windows]") {
    const Files files("app_star_measurement_contours");
    Shown shown("measurement_contours");
    shown.open(files.uniform);
    StarMeasurementWindow& window = shown.measurement();
    std::vector<Pending> pending;
    window.set_computation(
        [&](StarFieldWindow::Request request, std::shared_ptr<std::atomic<bool>> cancel,
            std::function<void(std::optional<StarFieldWindow::Result>, QString)> done) {
            pending.push_back({std::move(request), std::move(cancel), std::move(done)});
        });
    window.set_profile(StarFieldProfile::gaussian);
    window.update_now();
    REQUIRE(pending.size() == 1);
    // FWHM growing by one pixel from left to right, in a field of 1.5 arcseconds per pixel.
    pending[0].done(
        field_result([](double x, double, std::size_t, std::size_t) { return 2.0 + x / 480.0; },
                     1.5),
        QString());
    REQUIRE(window.result() != nullptr);
    window.pages()->setCurrentIndex(0);
    QApplication::processEvents();

    // A handful of lines at round values between the lowest and the highest value of the map,
    // each where the map has its value.
    const auto check_lines = [&](double factor) {
        const starbench::app::FieldContours& contours = window.map_contours();
        const starbench::FieldMap& map = window.map();
        CHECK_FALSE(contours.levels.flat);
        CHECK(contours.minimum == map.minimum * factor);
        CHECK(contours.maximum == map.maximum * factor);
        REQUIRE_FALSE(contours.levels.levels.empty());
        CHECK(contours.levels.levels.size() <= starbench::app::most_contour_lines);
        for (const double level : contours.levels.levels) {
            CHECK(level > contours.minimum);
            CHECK(level < contours.maximum);
            const double steps = level / contours.levels.step;
            CHECK(std::abs(steps - std::round(steps)) < 1e-9);
        }
        REQUIRE_FALSE(contours.lines.empty());
        for (const starbench::app::ContourLine& line : contours.lines) {
            for (const QPointF& point : line.points) {
                CHECK(map.value_at(point.x(), point.y(), 480, 360) * factor ==
                      Catch::Approx(line.level).epsilon(1e-9));
            }
        }
    };
    check_lines(1.0);
    CHECK(window.map_contours().levels.step == 0.1);
    CHECK(window.map_note() == QStringLiteral("lines every 0.1 px"));
    const starbench::StarSpread& spread = window.result()->report.summary.fwhm;
    CHECK(window.map_title() ==
          QStringLiteral("Stars used: median %1 px, deviation %2 px")
              .arg(star_number_text(spread.median, 2), star_number_text(spread.deviation, 2)));

    // Each line carries its value, inside the map and clear of every other label.
    const QRectF area = window.map_area();
    REQUIRE_FALSE(area.isEmpty());
    std::vector<starbench::app::ContourLabel> labels = window.map_labels(box_of);
    REQUIRE(labels.size() >= window.map_contours().levels.levels.size());
    QStringList levels;
    for (const double level : window.map_contours().levels.levels) {
        levels << QString::number(level, 'f', 1);
    }
    const auto check_labels = [&](const std::vector<starbench::app::ContourLabel>& placed) {
        for (std::size_t i = 0; i < placed.size(); ++i) {
            CHECK(area.contains(placed[i].box));
            CHECK(levels.contains(placed[i].text));
            for (std::size_t j = i + 1; j < placed.size(); ++j) {
                CHECK_FALSE(placed[i].box.intersects(placed[j].box));
            }
        }
    };
    check_labels(labels);

    // The star picked where a label was: the labels keep clear of its mark.
    const QPointF place = labels.front().box.center();
    const double image_x = (place.x() - area.left()) / area.width() * 480.0;
    const double image_y = (place.y() - area.top()) / area.height() * 360.0;
    const auto& stars = window.result()->report.measurement.stars;
    std::size_t nearest = 0;
    for (std::size_t i = 0; i < stars.size(); ++i) {
        if (std::hypot(stars[i].x - image_x, stars[i].y - image_y) <
            std::hypot(stars[nearest].x - image_x, stars[nearest].y - image_y)) {
            nearest = i;
        }
    }
    window.pick_star(nearest);
    REQUIRE(window.map_mark().has_value());
    const QPointF mark = *window.map_mark();
    labels = window.map_labels(box_of);
    check_labels(labels);
    for (const starbench::app::ContourLabel& label : labels) {
        CHECK_FALSE(label.box.intersects(QRectF(mark.x() - 9.0, mark.y() - 9.0, 18.0, 18.0)));
    }

    // In arcseconds: the levels and the lines of the values in arcseconds.
    window.set_width_unit(StarWidthUnit::arcseconds);
    check_lines(1.5);
    CHECK(window.map_note().endsWith(QStringLiteral("″")));
    CHECK(window.map_title().startsWith(
        QStringLiteral("Stars used: median %1″").arg(star_number_text(spread.median * 1.5, 2))));
    window.set_width_unit(StarWidthUnit::pixels);

    // The eccentricity is the same everywhere: one band, no line, and the legend says so.
    window.set_map_eccentricity(true);
    CHECK(window.map_contours().levels.flat);
    CHECK(window.map_contours().lines.empty());
    CHECK(window.map_labels(box_of).empty());
    CHECK(window.map_note() == QStringLiteral("flat: the same everywhere"));
    window.set_map_eccentricity(false);

    // FWHM that differs from star to star but not over the field: flat within the scatter, not
    // lines that trace the scatter.
    window.set_profile(StarFieldProfile::moffat);
    window.update_now();
    REQUIRE(pending.size() == 2);
    pending[1].done(field_result([](double, double, std::size_t i,
                                    std::size_t j) { return (i + j) % 2 == 0 ? 2.9 : 3.1; },
                                 1.5),
                    QString());
    CHECK(window.map().maximum > window.map().minimum);
    CHECK(window.map_contours().levels.flat);
    CHECK(window.map_contours().lines.empty());
    CHECK(window.map_note().startsWith(QStringLiteral("flat within the scatter, ± ")));
}

TEST_CASE("aberration inspector: mosaic, labels, verdict and a new image",
          "[app][star_field_windows]") {
    const Files files("app_aberration_inspector");
    Shown shown("aberration");
    ImageWindow* tilted = shown.open(files.tilted);
    AberrationInspectorWindow& window = shown.inspector();
    window.set_profile(StarFieldProfile::moffat);
    window.set_grid(3);
    window.set_crop(96);
    window.set_zoom(AberrationZoom::whole);
    settle(window);
    REQUIRE(wait_until([&] { return window.mosaic() != nullptr && !window.making_mosaic(); }));
    CHECK(window.mosaic()->image.width() == 3 * 96 + 2 * 4);
    const starbench::StarFieldReport expected =
        engine_report(*tilted->session().image(), StarFieldProfile::moffat);
    REQUIRE(expected.evaluation.judged);
    REQUIRE_FALSE(expected.evaluation.findings.empty());
    CHECK(expected.evaluation.findings[0].kind == starbench::FieldFindingKind::tilt);
    CHECK(window.verdict_text().contains(QStringLiteral("a tilt: the stars grow towards the "
                                                        "right")));
    CHECK(window.figure_text(AberrationFigure::centre) ==
          star_number_text(expected.evaluation.centre_fwhm, 2) + QStringLiteral(" px"));
    CHECK(window.figure_text(AberrationFigure::tilt)
              .startsWith(star_number_text(expected.evaluation.tilt, 2)));

    // The crops are labelled with the medians of their stars.
    const std::vector<QString> labels = window.crop_labels();
    REQUIRE(labels.size() == 9);
    const std::vector<starbench::ZoneFigures> zones = starbench::zone_figures(
        expected.measurement, expected.summary.uses, window.mosaic()->crops);
    for (std::size_t k = 0; k < 9; ++k) {
        CAPTURE(k);
        if (zones[k].stars > 0) {
            CHECK(labels[k].startsWith(star_number_text(zones[k].fwhm, 2)));
        }
    }

    // The display stretch of the image window: the mosaic shows what the window shows.
    const std::vector<starbench::DisplayTransfer> transfers =
        tilted->view().shown_display_stretch().transfers;
    const starbench::Mosaic direct = starbench::make_mosaic(
        *tilted->session().image(), transfers, starbench::MosaicOptions{3, 96, 1, 1, 4, 0.5F});
    CHECK(window.mosaic()->image.at(150, 150) == direct.image.at(150, 150));

    // 5 x 5, magnified: 25 crops.
    window.set_grid(5);
    window.set_zoom(AberrationZoom::double_size);
    settle(window);
    REQUIRE(wait_until([&] {
        return !window.making_mosaic() && window.mosaic() != nullptr &&
               window.mosaic()->crops.size() == 25;
    }));
    CHECK(window.mosaic()->image.width() == 5 * 192 + 4 * 4);
    CHECK(window.crop_labels().size() == 25);

    // New Image opens the mosaic; the image measured is unchanged.
    const std::size_t before = shown.window.image_windows().size();
    QTranslator german;
    REQUIRE(german.load(QStringLiteral(":/translations/starbench_de")));
    QCoreApplication::installTranslator(&german);
    window.new_image_button()->click();
    REQUIRE(shown.window.image_windows().size() == before + 1);
    ImageWindow* made = shown.window.active_image_window();
    CHECK(made->session().image()->width() == 5 * 192 + 4 * 4);
    {
        const starbench::app::SourceTexts english;
        CHECK(shown.window.active_image_window()->session().copied_from() ==
              tilted->session().name() + QStringLiteral(" aberrations"));
    }
    CHECK(made->session().name().endsWith(QStringLiteral("Aberrationen")));
    QCoreApplication::removeTranslator(&german);
    CHECK(tilted->session().document().history_position() == 0);
}

TEST_CASE("aberration inspector: nothing notable in a uniform field, and a steady size",
          "[app][star_field_windows]") {
    const Files files("app_aberration_uniform");
    Shown shown("aberration_uniform");
    shown.open(files.uniform);
    AberrationInspectorWindow& window = shown.inspector();
    window.set_profile(StarFieldProfile::moffat);
    window.set_crop(64);
    settle(window);
    CHECK(window.verdict_text().startsWith(QStringLiteral("Nothing notable")));
    QApplication::processEvents();
    const QSize size = window.size();

    std::vector<Pending> pending;
    window.set_computation(
        [&](StarFieldWindow::Request request, std::shared_ptr<std::atomic<bool>> cancel,
            std::function<void(std::optional<StarFieldWindow::Result>, QString)> done) {
            pending.push_back({std::move(request), std::move(cancel), std::move(done)});
        });
    window.set_profile(StarFieldProfile::gaussian);
    window.update_now();
    window.set_profile(StarFieldProfile::moffat_beta_4);
    window.update_now();
    REQUIRE(pending.size() == 2);
    CHECK(pending[0].cancel->load());
    CHECK(pending[1].request.options.grid == window.grid());
    // A result that cannot be judged, with the widest figures.
    StarFieldWindow::Result widest = made_up(5, -99.99);
    widest.report.evaluation.problem = "too few stars";
    pending[1].done(widest, QString());
    pending[0].done(made_up(5, 1.0), QString());
    CHECK(window.verdict_text().contains(QStringLiteral("too few stars")));
    QApplication::processEvents();
    CHECK(window.size() == size);
}
