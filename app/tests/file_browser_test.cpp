// SPDX-License-Identifier: GPL-3.0-or-later

// The File Browser: what it lists and reads (file_browser_files.h), its table
// (file_browser_model.h), the window (file_browser_window.h) with its targets
// (file_targets.h), and the folders the windows of frames remember for Add Files.

#include "app_test_support.h"
#include "file_browser_files.h"
#include "file_browser_model.h"
#include "file_browser_window.h"
#include "file_io.h"
#include "file_targets.h"
#include "floating_process_window.h"
#include "integration_window.h"
#include "log.h"
#include "main_window.h"
#include "preprocessing_test_frames.h"
#include "steady_text.h"
#include "test_support.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QThread>
#include <QThreadPool>
#include <QTime>
#include <QTimeZone>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>
#include <QUrl>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using starbench::app::FileBrowserWindow;
using starbench::app::FileTargets;
using starbench::app::IntegrationWindow;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::SteadyText;
using starbench::app::test::SyntheticFrame;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::app::test::write_synthetic_frame;
namespace browser = starbench::app::browser;

namespace {

QString text_of(const std::filesystem::path& path) {
    return QDir::cleanPath(QString::fromStdString(path.string()));
}

/// A night of frames: four lights of Ha at 300 s (one 3 °C warmer, one at gain 200), two of
/// OIII, three darks, a folder "flats" with two flats, a text file and a file that only claims
/// to be FITS.
void write_night(const std::filesystem::path& folder) {
    for (unsigned i = 0; i < 4; ++i) {
        SyntheticFrame light;
        light.filter = "Ha";
        light.exposure = 300.0;
        light.object = "Test Nebula";
        light.local_time = "2026-09-14T2" + std::to_string(i) + ":00:00";
        light.temperature = i == 1 ? -7.0 : -10.0;
        light.gain = i == 2 ? 200.0 : 100.0;
        light.seed = i + 1;
        write_synthetic_frame(folder / ("light_Ha_" + std::to_string(i + 1) + ".fits"), light);
    }
    for (unsigned i = 0; i < 2; ++i) {
        SyntheticFrame light;
        light.filter = "OIII";
        light.exposure = 300.0;
        light.local_time = "2026-09-15T01:0" + std::to_string(i) + ":00";
        light.seed = i + 10;
        write_synthetic_frame(folder / ("light_OIII_" + std::to_string(i + 1) + ".fits"), light);
    }
    for (unsigned i = 0; i < 3; ++i) {
        SyntheticFrame dark;
        dark.image_type = "Dark";
        dark.exposure = 300.0;
        dark.seed = i + 20;
        write_synthetic_frame(folder / ("dark_" + std::to_string(i + 1) + ".fits"), dark);
    }
    for (unsigned i = 0; i < 2; ++i) {
        SyntheticFrame flat;
        flat.image_type = "Flat";
        flat.filter = "Ha";
        flat.exposure = 2.0;
        flat.seed = i + 30;
        write_synthetic_frame(folder / "flats" / ("flat_" + std::to_string(i + 1) + ".fits"), flat);
    }
    starbench::test::write_file(folder / "notes.txt", "not an image");
    starbench::test::write_file(folder / "broken.fits", "not a FITS file at all");
}

const browser::FileEntry* find(const std::vector<browser::FileEntry>& entries,
                               const QString& name) {
    for (const browser::FileEntry& entry : entries) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

/// Reads the headers of the listing as the window does.
void read_all(browser::Listing& listing) {
    for (browser::FileEntry& entry : listing.entries) {
        if (entry.folder) {
            continue;
        }
        try {
            entry.header = browser::read_file_header(entry.path);
            entry.state = browser::FileEntry::State::read;
        } catch (const std::exception& error) {
            entry.problem = QString::fromUtf8(error.what());
            entry.state = browser::FileEntry::State::failed;
        }
    }
    browser::mark_deviations(listing.entries);
}

QStringList names(const browser::FileBrowserModel& model, const QModelIndex& parent = {}) {
    QStringList shown;
    for (int row = 0; row < model.rowCount(parent); ++row) {
        shown << model.index(row, 0, parent).data().toString();
    }
    return shown;
}

} // namespace

TEST_CASE("file browser: folders are listed and headers read without the pixels",
          "[app][file_browser]") {
    const auto folder = starbench::test::fresh_directory("file_browser_listing");
    write_night(folder);
    const std::atomic<bool> stop{false};

    browser::Listing listing = browser::list_folder(text_of(folder), false, false, stop);
    CHECK(listing.problem.isEmpty());
    CHECK(listing.other_files == 1);
    QStringList listed;
    for (const browser::FileEntry& entry : listing.entries) {
        listed << entry.name;
    }
    // The folder first, then the image files in natural order.
    CHECK(listed.join(QLatin1Char(',')).toStdString() ==
          "flats,broken.fits,dark_1.fits,dark_2.fits,dark_3.fits,light_Ha_1.fits,"
          "light_Ha_2.fits,light_Ha_3.fits,light_Ha_4.fits,light_OIII_1.fits,"
          "light_OIII_2.fits");
    CHECK(listing.entries.front().folder);

    read_all(listing);
    const browser::FileEntry* first = find(listing.entries, QStringLiteral("light_Ha_1.fits"));
    REQUIRE(first != nullptr);
    REQUIRE(first->header);
    const browser::FileHeader& header = *first->header;
    CHECK(browser::type_text(header) == QStringLiteral("Light"));
    CHECK(header.frame.filter == QStringLiteral("Ha"));
    CHECK(header.frame.object == QStringLiteral("Test Nebula"));
    CHECK(header.local_time == QStringLiteral("2026-09-14 20:00"));
    // When the file says it was written: the DATE its writer set, as local time.
    const std::string written = starbench::inspect_image(folder / "light_Ha_1.fits").written;
    REQUIRE(written.size() == 19);
    CHECK(header.written == browser::written_text(written));
    CHECK(header.written.size() == 19);
    CHECK_FALSE(header.written.contains(QLatin1Char('T')));
    CHECK(browser::gain_offset_text(header) == QStringLiteral("100 / 500"));
    CHECK(browser::size_text(header) == QStringLiteral("24 × 16 u16"));
    CHECK_FALSE(header.solved);
    const browser::FileEntry* broken = find(listing.entries, QStringLiteral("broken.fits"));
    REQUIRE(broken != nullptr);
    CHECK(broken->state == browser::FileEntry::State::failed);
    CHECK_FALSE(broken->problem.isEmpty());

    // The one 3 °C warmer and the one at another gain are marked among the lights of Ha; the
    // two of OIII are too few to compare.
    CHECK(find(listing.entries, QStringLiteral("light_Ha_2.fits"))->deviations ==
          browser::temperature_deviation);
    CHECK(find(listing.entries, QStringLiteral("light_Ha_2.fits"))
              ->deviation_text.contains(QStringLiteral("3.0 °C warmer")));
    CHECK(find(listing.entries, QStringLiteral("light_Ha_3.fits"))->deviations ==
          browser::gain_deviation);
    CHECK(find(listing.entries, QStringLiteral("light_Ha_3.fits"))->deviation_text ==
          QStringLiteral("Gain 200, where most of the others have 100."));
    CHECK(find(listing.entries, QStringLiteral("light_Ha_1.fits"))->deviations ==
          browser::no_deviation);
    CHECK(find(listing.entries, QStringLiteral("light_OIII_1.fits"))->deviations ==
          browser::no_deviation);

    // The values of the filter row with their counts.
    const auto filters = browser::field_values(listing.entries, browser::Field::filter);
    REQUIRE(filters.size() == 3);
    CHECK(filters[0] == std::pair{QStringLiteral("Ha"), 4});
    CHECK(filters[1] == std::pair{QStringLiteral("OIII"), 2});
    CHECK(filters[2] == std::pair{QString(), 3});
    const auto nights = browser::field_values(listing.entries, browser::Field::night);
    REQUIRE_FALSE(nights.empty());
    CHECK(nights.front() == std::pair{QStringLiteral("2026-09-14"), 6});

    // What the lights of Ha have in common.
    std::vector<const browser::FileEntry*> lights;
    for (const browser::FileEntry& entry : listing.entries) {
        if (entry.name.startsWith(QStringLiteral("light_Ha"))) {
            lights.push_back(&entry);
        }
    }
    const QString summary = browser::files_summary(lights, false);
    CHECK(summary.toStdString() ==
          "20 min · Ha 4 · 2026-09-14 · -10.0 to -7.0 °C · gain 100 to 200 / offset 500");

    // Filters: a chosen field hides the folders and the files not read.
    browser::Filters chosen;
    chosen.values[static_cast<int>(browser::Field::filter)] = QStringLiteral("Ha");
    CHECK(browser::passes(*first, chosen));
    CHECK_FALSE(browser::passes(listing.entries.front(), chosen));
    CHECK_FALSE(browser::passes(*broken, chosen));
    browser::Filters by_name;
    by_name.name = QStringLiteral("dark");
    CHECK(browser::passes(*find(listing.entries, QStringLiteral("dark_1.fits")), by_name));
    CHECK_FALSE(browser::passes(*first, by_name));

    // With subfolders: the files below, named by their path in the folder; no folder rows.
    const browser::Listing deep = browser::list_folder(text_of(folder), true, false, stop);
    CHECK(find(deep.entries, QStringLiteral("flats/flat_2.fits")) != nullptr);
    CHECK(std::none_of(deep.entries.begin(), deep.entries.end(),
                       [](const browser::FileEntry& entry) { return entry.folder; }));
    CHECK(browser::group_value(*find(deep.entries, QStringLiteral("flats/flat_2.fits")),
                               browser::Grouping::folder) == QStringLiteral("flats"));

    // A folder that does not exist says so.
    const browser::Listing missing =
        browser::list_folder(text_of(folder / "missing"), false, false, stop);
    CHECK(missing.problem == QStringLiteral("It does not exist."));
}

TEST_CASE("file browser: when a file says it was written is shown as local time",
          "[app][file_browser]") {
    // 2026-12-19 at 10:17:47 UTC, as the program shows local times.
    const QString local = QDateTime(QDate(2026, 12, 19), QTime(10, 17, 47), QTimeZone(0))
                              .toLocalTime()
                              .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    // DATE of a FITS file is UTC and names no offset (FITS Standard 4.4.2.1).
    CHECK(browser::written_text("2026-12-19T10:17:47") == local);
    CHECK(browser::written_text(" 2026-12-19T10:17:47.250 ") == local);
    // XISF:CreationTime names its offset.
    CHECK(browser::written_text("2026-12-19T10:17:47Z") == local);
    CHECK(browser::written_text("2026-12-19T10:17:47.250Z") == local);
    CHECK(browser::written_text("2026-12-19T12:17:47+02:00") == local);
    CHECK(browser::written_text("2026-12-19T05:17:47-05:00") == local);
    // No date with a time: as the file gives it.
    CHECK(browser::written_text("2026-12-19") == QStringLiteral("2026-12-19"));
    CHECK(browser::written_text("19/12/98") == QStringLiteral("19/12/98"));
    CHECK(browser::written_text("some day in December") == QStringLiteral("some day in December"));
    CHECK(browser::written_text("2026-13-45T10:17:47") == QStringLiteral("2026-13-45T10:17:47"));
    CHECK(browser::written_text("").isEmpty());
}

TEST_CASE("file browser: a UTC file time can fall in a local daylight-saving gap",
          "[app][file_browser][written_time_gap]") {
    // At 02:30 UTC it is already 04:30 in Berlin. The local clock skipped 02:30.
    const QString local = QDateTime(QDate(2026, 3, 29), QTime(2, 30), QTimeZone(0))
                              .toLocalTime()
                              .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    CHECK(browser::written_text("2026-03-29T02:30:00") == local);
    CHECK(browser::written_text("2026-03-29T02:30:00.250") == local);
    CHECK(browser::written_text("2026-03-29T02:30:00Z") == local);
    CHECK(browser::written_text("2026-03-29T04:30:00+02:00") == local);
}

TEST_CASE("file browser: what was read is kept until the file changes", "[app][file_browser]") {
    browser::HeaderCache cache;
    browser::FileHeader header;
    header.frame.filter = QStringLiteral("Ha");
    cache.keep(QStringLiteral("/a.fits"), 100, 5, {header, {}, {}});
    REQUIRE(cache.find(QStringLiteral("/a.fits"), 100, 5) != nullptr);
    CHECK(cache.find(QStringLiteral("/a.fits"), 100, 5)->header->frame.filter ==
          QStringLiteral("Ha"));
    CHECK(cache.find(QStringLiteral("/a.fits"), 101, 5) == nullptr);
    CHECK(cache.find(QStringLiteral("/a.fits"), 100, 6) == nullptr);
    CHECK(cache.find(QStringLiteral("/b.fits"), 100, 5) == nullptr);
}

TEST_CASE("file browser: the table filters, sorts and groups", "[app][file_browser]") {
    const auto folder = starbench::test::fresh_directory("file_browser_table");
    write_night(folder);
    const std::atomic<bool> stop{false};
    browser::Listing listing = browser::list_folder(text_of(folder), false, false, stop);
    browser::FileBrowserModel model;
    model.set_listing(listing);
    CHECK(model.rowCount() == 11);
    CHECK(model.index(1, browser::FileBrowserModel::type_column).data().toString().isEmpty());

    // The headers arrive.
    read_all(listing);
    std::vector<browser::FileBrowserModel::Read> reads;
    for (const browser::FileEntry& entry : listing.entries) {
        if (!entry.folder) {
            reads.push_back({entry.path, {entry.header, entry.problem, {}}});
        }
    }
    model.set_read(reads);
    const QModelIndex warm = model.index_of(text_of(folder / "light_Ha_2.fits"));
    REQUIRE(warm.isValid());
    CHECK(
        model.index(warm.row(), browser::FileBrowserModel::temperature_column).data().toString() ==
        QStringLiteral("-7.0 °C"));
    CHECK(model.index(warm.row(), browser::FileBrowserModel::temperature_column)
              .data(Qt::ForegroundRole)
              .isValid());
    CHECK(model.index(warm.row(), browser::FileBrowserModel::filter_column)
              .data(Qt::ForegroundRole)
              .isNull());
    CHECK(model.column_has_values(browser::FileBrowserModel::object_column));
    CHECK_FALSE(model.column_has_values(browser::FileBrowserModel::camera_column));

    // By temperature, warmest first: the folder stays first, files without a value come last.
    model.sort(browser::FileBrowserModel::temperature_column, Qt::DescendingOrder);
    QStringList shown = names(model);
    CHECK(shown.front() == QStringLiteral("flats"));
    CHECK(shown[1] == QStringLiteral("light_Ha_2.fits"));
    CHECK(shown.back() == QStringLiteral("broken.fits"));
    model.sort(browser::FileBrowserModel::name_column, Qt::AscendingOrder);

    // A filter on Ha and a part of the name.
    browser::Filters filters;
    filters.values[static_cast<int>(browser::Field::filter)] = QStringLiteral("Ha");
    model.set_filters(filters);
    CHECK(names(model).join(QLatin1Char(',')).toStdString() ==
          "light_Ha_1.fits,light_Ha_2.fits,light_Ha_3.fits,light_Ha_4.fits");
    filters.name = QStringLiteral("_3");
    model.set_filters(filters);
    CHECK(names(model) == QStringList{QStringLiteral("light_Ha_3.fits")});
    model.set_filters({});

    // Grouped by type: the folders, then darks and lights; the file that cannot be read last.
    model.set_grouping(browser::Grouping::type);
    QStringList groups;
    for (int row = 0; row < model.rowCount(); ++row) {
        groups << model.group_key(model.index(row, 0));
    }
    CHECK(groups.join(QLatin1Char(',')).toStdString() == "\x01,Dark,Light,");
    CHECK(model.index(3, 0).data().toString().startsWith(QStringLiteral("No type · 1 file")));
    const QModelIndex lights = model.index(2, 0);
    CHECK(model.is_group(lights));
    CHECK(model.rowCount(lights) == 6);
    CHECK(lights.data().toString().toStdString() ==
          "Light · 6 file(s) · 30 min · Ha 4, OIII 2 · 2026-09-14 · -10.0 to -7.0 °C · "
          "gain 100 to 200 / offset 500 · " +
              QLocale::c()
                  .formattedDataSize(6 * QFileInfo(text_of(folder / "light_OIII_1.fits")).size(), 1,
                                     QLocale::DataSizeSIFormat)
                  .toStdString());
    // A group stands for its files, also when dragged out.
    const QStringList files = model.files_of({lights});
    CHECK(files.size() == 6);
    std::unique_ptr<QMimeData> data(model.mimeData({lights}));
    REQUIRE(data != nullptr);
    CHECK(data->urls().size() == 6);
    CHECK(data->urls().front() == QUrl::fromLocalFile(files.front()));
    CHECK((model.flags(lights) & Qt::ItemIsDragEnabled) != 0);
    // A folder row is dragged as well: onto the Favourites, or as a folder onto a window.
    CHECK((model.flags(model.index(0, 0, model.index(0, 0))) & Qt::ItemIsDragEnabled) != 0);
    std::unique_ptr<QMimeData> folder_data(model.mimeData({model.index(0, 0, model.index(0, 0))}));
    REQUIRE(folder_data != nullptr);
    CHECK(QString::fromUtf8(folder_data->data(browser::FileBrowserModel::folders_mime_type())) ==
          text_of(folder / "flats"));
}

TEST_CASE("file browser: the windows of frames remember the folder of Add Files",
          "[app][file_browser]") {
    TestSettings settings(QStringLiteral("file_browser_frame_folders"));
    const auto folder = settings.directory / "frames";
    std::filesystem::create_directories(folder);
    CHECK(starbench::app::remembered_frame_folder(&settings.store, QStringLiteral("integration"))
              .isEmpty());
    starbench::app::remember_frame_folder(&settings.store, QStringLiteral("integration"),
                                          {text_of(folder / "light_1.fits")});
    CHECK(starbench::app::remembered_frame_folder(&settings.store, QStringLiteral("integration")) ==
          text_of(folder));
    // Each window its own; a chosen folder is kept itself.
    CHECK(starbench::app::remembered_frame_folder(&settings.store, QStringLiteral("calibration"))
              .isEmpty());
    starbench::app::remember_frame_folder(&settings.store, QStringLiteral("calibration"),
                                          {text_of(folder)});
    CHECK(starbench::app::remembered_frame_folder(&settings.store, QStringLiteral("calibration")) ==
          text_of(folder));
    // A folder that is gone is not offered; without settings nothing is kept.
    std::filesystem::remove_all(folder);
    CHECK(starbench::app::remembered_frame_folder(&settings.store, QStringLiteral("integration"))
              .isEmpty());
    starbench::app::remember_frame_folder(nullptr, QStringLiteral("integration"), {});
    CHECK(
        starbench::app::remembered_frame_folder(nullptr, QStringLiteral("integration")).isEmpty());
}

TEST_CASE("file browser window: a folder is listed, filtered, opened and added to a window",
          "[app][file_browser]") {
    FileBrowserWindow::clear_header_cache();
    TestSettings settings(QStringLiteral("file_browser_window"));
    const auto folder = settings.directory / "night";
    write_night(folder);
    FileBrowserWindow window(&settings.store);
    window.resize(1000, 600);
    window.show_folder(text_of(folder));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.table_shown());
    CHECK(window.folder() == text_of(folder));
    CHECK(window.model().rowCount() == 11);
    CHECK(FileBrowserWindow::cached_headers() == 10);
    CHECK(window.summary()->text().startsWith(QStringLiteral("10 image file(s) · 45 min · ")));
    // Columns without values stay hidden; the ones with values are shown.
    CHECK(window.column_shown(browser::FileBrowserModel::object_column));
    CHECK_FALSE(window.column_shown(browser::FileBrowserModel::camera_column));
    CHECK(window.recent_folders() == QStringList{text_of(folder)});

    // The filter row offers the values with their counts.
    QComboBox* filter = window.filter_box(browser::Field::filter);
    REQUIRE(filter->count() == 4);
    CHECK(filter->itemText(0) == QStringLiteral("All filters"));
    CHECK(filter->itemText(1) == QStringLiteral("Ha (4)"));
    filter->setCurrentIndex(1);
    CHECK(window.model().rowCount() == 4);
    CHECK(window.summary()->text().startsWith(QStringLiteral("4 of 10 image file(s) shown")));

    // Open with the workspace as target.
    QSignalSpy opened(&window, &FileBrowserWindow::open_requested);
    CHECK_FALSE(window.open_button()->isEnabled());
    window.table()->selectAll();
    CHECK(window.open_button()->text() == QStringLiteral("Open"));
    REQUIRE(window.open_button()->isEnabled());
    window.open_button()->click();
    REQUIRE(opened.count() == 1);
    CHECK(opened.front().front().toStringList().size() == 4);

    // A window of frames as target.
    QThreadPool pool;
    Log log;
    {
        IntegrationWindow integration(pool, log, &settings.store);
        window.set_target(QStringLiteral("integration"));
        CHECK(window.target() == QStringLiteral("integration"));
        CHECK(window.open_button()->text() == QStringLiteral("Add 4"));
        window.open_button()->click();
        CHECK(integration.frames().size() == 4);
        CHECK(window.notice()->text() == QStringLiteral("Added 4 file(s) to Integration."));
        CHECK(starbench::app::remembered_frame_folder(
                  &settings.store, QStringLiteral("integration")) == text_of(folder));
        CHECK(opened.count() == 1);
    }
    // The window is gone: the workspace is the target again.
    CHECK(window.target().isEmpty());

    // Into the folder of flats and back; the headers read before are not read again.
    window.findChild<QPushButton*>(QStringLiteral("clear_filters"))->click();
    CHECK(window.model().rowCount() == 11);
    window.show_folder(text_of(folder / "flats"));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.model().rowCount() == 2);
    CHECK(window.back_button()->isEnabled());
    CHECK(FileBrowserWindow::cached_headers() == 12);
    window.go_back();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(folder));
    CHECK(window.forward_button()->isEnabled());
    CHECK(FileBrowserWindow::cached_headers() == 12);
    CHECK(window.model().rowCount() == 11);

    // A file that changes is read again.
    SyntheticFrame changed;
    changed.filter = "SII";
    changed.width = 32;
    write_synthetic_frame(folder / "light_Ha_1.fits", changed);
    window.reload();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    const QModelIndex row = window.model().index_of(text_of(folder / "light_Ha_1.fits"));
    REQUIRE(row.isValid());
    CHECK(window.model()
              .index(row.row(), browser::FileBrowserModel::filter_column)
              .data()
              .toString() == QStringLiteral("SII"));

    // Details of the current file.
    window.set_details(true);
    window.table()->setCurrentIndex(row);
    const auto* form = window.details()->widget()->findChild<QFormLayout*>();
    REQUIRE(form != nullptr);
    bool filter_row = false;
    for (int line = 0; line < form->rowCount(); ++line) {
        auto* label =
            qobject_cast<QLabel*>(form->itemAt(line, QFormLayout::FieldRole) != nullptr
                                      ? form->itemAt(line, QFormLayout::FieldRole)->widget()
                                      : nullptr);
        // Whole in the tooltip, cut to the pane's width in the text.
        filter_row = filter_row || (label != nullptr && label->toolTip() == QStringLiteral("SII"));
    }
    CHECK(filter_row);

    // Grouping, kept in the settings.
    window.grouping_box()->setCurrentIndex(
        window.grouping_box()->findData(static_cast<int>(browser::Grouping::filter)));
    CHECK(window.model().grouping() == browser::Grouping::filter);
    CHECK(window.table()->isFirstColumnSpanned(1, QModelIndex()));

    // Favourites (the tests of their own below say more).
    window.add_favourite(text_of(folder / "flats"));
    REQUIRE(window.favourites().size() == 1);
    CHECK(window.favourites().front().path == text_of(folder / "flats"));
    window.remove_favourite(0);
    CHECK(window.favourites().empty());

    // A folder that cannot be listed says so instead of the table.
    window.show_folder(text_of(folder / "missing"));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK_FALSE(window.table_shown());
    CHECK(window.message()->text().endsWith(QStringLiteral("cannot be listed.")));
}

TEST_CASE("file browser window: Places name the desktop and the documents, and Recent leaves "
          "out what is shown above it",
          "[app][file_browser]") {
    FileBrowserWindow::clear_header_cache();
    TestSettings settings(QStringLiteral("file_browser_places"));
    const auto first = settings.directory / "first";
    const auto second = settings.directory / "second";
    std::filesystem::create_directories(first);
    std::filesystem::create_directories(second);
    FileBrowserWindow window(&settings.store);
    window.show_folder(text_of(first));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.show_folder(text_of(second));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.show_folder(QDir::homePath());
    REQUIRE(wait_until([&] { return !window.reading(); }));
    REQUIRE(window.recent_folders().contains(QDir::homePath()));

    const auto rows = [&](const char* name) {
        QStringList texts;
        QTreeWidget* places = window.places();
        for (int i = 0; i < places->topLevelItemCount(); ++i) {
            QTreeWidgetItem* section = places->topLevelItem(i);
            if (section->data(0, Qt::AccessibleDescriptionRole).toString() == QLatin1String(name)) {
                for (int row = 0; row < section->childCount(); ++row) {
                    texts << section->child(row)->text(0);
                }
            }
        }
        return texts;
    };
    // The desktop and the documents folder, each where the system has one of its own.
    const auto expected = [](QStandardPaths::StandardLocation which) {
        const QString path = QStandardPaths::writableLocation(which);
        return !path.isEmpty() && QDir::cleanPath(path) != QDir::cleanPath(QDir::homePath()) &&
               QFileInfo(path).isDir();
    };
    const QStringList places = rows("places");
    REQUIRE_FALSE(places.isEmpty());
    CHECK(places.first() == QStringLiteral("Home"));
    CHECK(places.contains(QStringLiteral("Desktop")) == expected(QStandardPaths::DesktopLocation));
    CHECK(places.contains(QStringLiteral("Documents")) ==
          expected(QStandardPaths::DocumentsLocation));

    // Recent: the home folder is a place, so it is not shown again; a favourite leaves too,
    // and comes back when it is no favourite any more. The list kept is not changed.
    CHECK(rows("recent") == QStringList{QStringLiteral("second"), QStringLiteral("first")});
    window.add_favourite(text_of(second));
    CHECK(rows("recent") == QStringList{QStringLiteral("first")});
    CHECK(window.recent_folders().contains(text_of(second)));
    window.add_favourite(text_of(first));
    CHECK(rows("recent").isEmpty());
}

TEST_CASE("file browser window: a folder that does not answer leaves the window usable",
          "[app][file_browser]") {
    TestSettings settings(QStringLiteral("file_browser_no_answer"));
    const auto folder = settings.directory / "quiet";
    write_night(folder);
    FileBrowserWindow window(&settings.store);
    // A listing that answers only when the test lets it, or when it is stopped.
    auto release = std::make_shared<std::atomic<bool>>(false);
    window.set_lister([release](const QString& path, bool subfolders, bool hidden,
                                const std::atomic<bool>& stop) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (!release->load() && std::chrono::steady_clock::now() < until) {
            QThread::msleep(2);
        }
        return browser::list_folder(path, subfolders, hidden, stop);
    });
    window.set_waiting_delay(0);
    window.show_folder(text_of(folder));
    REQUIRE(wait_until([&] { return window.waiting(); }));
    CHECK(window.reading());
    CHECK_FALSE(window.table_shown());
    CHECK(window.message()->text().startsWith(QStringLiteral("No answer from ")));
    CHECK(window.stop_waiting_button()->isVisibleTo(&window));
    // The rest of the window works meanwhile.
    CHECK(window.path_field()->isEnabled());
    window.stop_waiting();
    CHECK_FALSE(window.reading());
    CHECK_FALSE(window.waiting());
    CHECK(window.message()->text().startsWith(QStringLiteral("Stopped waiting for ")));

    // The listing answers late: nothing of it is shown.
    release->store(true);
    QTest::qWait(50);
    CHECK_FALSE(window.table_shown());

    // Try Again lists it.
    window.reload();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.table_shown());
    CHECK(window.model().rowCount() == 11);
}

TEST_CASE("file browser window: opened from the File menu and by Browse... of a window of frames",
          "[app][file_browser]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("file_browser_menu"));
    const auto folder = settings.directory / "night";
    write_night(folder);
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    // The browser starts where it was left.
    settings.store.setValue(QStringLiteral("file_browser/folder"), text_of(folder / "flats"));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();
    auto* action = main.findChild<QAction*>(QStringLiteral("browse_files_action"));
    REQUIRE(action != nullptr);
    CHECK(action->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    action->trigger();
    FileBrowserWindow* browser_window = main.file_browser();
    REQUIRE(browser_window != nullptr);
    REQUIRE(wait_until([&] { return !browser_window->reading(); }));
    CHECK(browser_window->folder() == text_of(folder / "flats"));
    CHECK(browser_window->model().rowCount() == 2);
    action->trigger();
    CHECK(main.file_browser() == browser_window);
    CHECK(main.findChildren<FileBrowserWindow*>().size() == 1);
    starbench::app::FloatingProcessWindow* floating = main.floating_window_of(browser_window);
    REQUIRE(floating != nullptr);
    CHECK(floating->isVisible());
    CHECK(floating->resizable());
    const QRect room =
        starbench::app::FloatingProcessWindow::available_room(floating->geometry(), nullptr);
    CHECK(room.contains(floating->geometry()));

    // Browse... of Integration: the browser with Integration as target, in the folder Add Files
    // of Integration used last.
    IntegrationWindow* integration = main.open_integration_window();
    REQUIRE(integration != nullptr);
    starbench::app::remember_frame_folder(&settings.store, QStringLiteral("integration"),
                                          {text_of(folder)});
    auto* browse = integration->findChild<QPushButton*>(QStringLiteral("browse_files"));
    REQUIRE(browse != nullptr);
    browse->click();
    CHECK(browser_window->target() == QStringLiteral("integration"));
    CHECK(browser_window->folder() == text_of(folder));
    REQUIRE(wait_until([&] { return !browser_window->reading(); }));
    CHECK(browser_window->model().rowCount() == 11);
}
