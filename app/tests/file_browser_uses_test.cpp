// SPDX-License-Identifier: GPL-3.0-or-later

// The File Browser as the program's way to its own files that are no images: what browsing reads
// of them (read_contents), the kinds that list them, how the window shows them, what opening
// does with each by the main window's handlers, the system's program behind its hook, mixed
// selections, drags onto the workspace, and Open Script Folder and Open Log Folder showing their
// folders in the browser. Nothing is written into the folders the browser lists.

#include "app_test_support.h"
#include "drizzle_window.h"
#include "file_browser_files.h"
#include "file_browser_model.h"
#include "file_browser_preview.h"
#include "file_browser_window.h"
#include "log.h"
#include "main_window.h"
#include "pipeline_window.h"
#include "preprocessing_test_frames.h"
#include "process_icon_file.h"
#include "process_icon_layer.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "program_log_window.h"
#include "test_support.h"

#include <starbench/registration_record.h>
#include <starbench/scripts.h>
#include <starbench/spectral_curves.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QLabel>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTreeView>

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>

using starbench::app::FileBrowserWindow;
using starbench::app::MainWindow;
using starbench::app::test::SyntheticFrame;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::app::test::write_synthetic_frame;
namespace browser = starbench::app::browser;

namespace {

QString text_of(const std::filesystem::path& path) {
    return QDir::cleanPath(QString::fromStdString(path.string()));
}

void write_text(const std::filesystem::path& path, const QByteArray& text) {
    starbench::test::write_file(
        path, std::string_view(text.constData(), static_cast<std::size_t>(text.size())));
}

constexpr std::string_view curve_csv = "wavelength,value\n400,0.1\n500,0.9\n600,0.5\n700,0.05\n";

/// A folder of the program's own files: two lights, a file of two process icons, an arrangement
/// of the lights, a registration record, a curve, a text, a log, a table that is no curve, a
/// script, another JSON file and, where files can be marked so, a program.
void write_own_files(const std::filesystem::path& folder) {
    for (unsigned i = 0; i < 2; ++i) {
        SyntheticFrame light;
        light.filter = "Ha";
        light.seed = i + 1;
        write_synthetic_frame(folder / ("light_" + std::to_string(i + 1) + ".fits"), light);
    }
    const starbench::Process& crop = starbench::app::test::process("crop");
    const std::vector<starbench::app::ProcessIcon> icons{
        {&crop, crop.default_parameters(), QStringLiteral("Trim"), QPoint(0, 0)},
        {&crop, crop.default_parameters(), QStringLiteral("Trim again"), QPoint(0, 60)}};
    write_text(folder / "kept.sbicons", starbench::app::write_process_icons(icons));
    starbench::preprocessing::Arrangement arrangement;
    const auto light = starbench::preprocessing::FrameKind::light;
    arrangement.frames = {{(folder / "light_1.fits").string(), light, {}},
                          {(folder / "light_2.fits").string(), light, {}}};
    write_text(folder / "night.json",
               QByteArray::fromStdString(starbench::preprocessing::arrangement_json(arrangement)));
    starbench::RegistrationRecord record;
    record.reference = folder / "light_1.fits";
    record.reference_width = 16;
    record.reference_height = 16;
    starbench::RecordedFrame frame;
    frame.input = folder / "light_2.fits";
    frame.status = starbench::RegisteredFrame::Status::rejected;
    frame.error = "too few stars";
    record.frames.push_back(frame);
    starbench::test::write_file(folder / "record.json",
                                starbench::registration_record_text(record));
    starbench::test::write_file(folder / "red.csv", curve_csv);
    starbench::test::write_file(folder / "notes.txt", "Seeing poor.\nClouds after 2 h.\n");
    starbench::test::write_file(folder / "session.log", "2026-09-14 21:00 started\n");
    starbench::test::write_file(folder / "stars.csv", "x,y,flux\n1,2,3\nfaint,4,5\n");
    starbench::test::write_file(folder / "tool.py", "print('hello')\n");
    starbench::test::write_file(folder / "other.json", "{\"a\": 1}\n");
#ifndef Q_OS_WIN
    starbench::test::write_file(folder / "run.sh", "#!/bin/sh\necho hello\n");
    QFile::setPermissions(text_of(folder / "run.sh"),
                          QFile::permissions(text_of(folder / "run.sh")) | QFile::ExeOwner);
#endif
}

/// Every file below the folder with its size and time of change, to see that nothing changed.
std::map<QString, std::pair<qint64, qint64>> snapshot(const std::filesystem::path& folder) {
    std::map<QString, std::pair<qint64, qint64>> files;
    QDirIterator walk(text_of(folder),
                      QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                      QDirIterator::Subdirectories);
    while (walk.hasNext()) {
        const QFileInfo info(walk.next());
        files[info.absoluteFilePath()] = {info.size(), info.lastModified().toMSecsSinceEpoch()};
    }
    return files;
}

QStringList names(const browser::FileBrowserModel& model) {
    QStringList shown;
    for (int row = 0; row < model.rowCount(); ++row) {
        shown << model.index(row, 0).data().toString();
    }
    return shown;
}

/// Selects the files of these names, the first one current.
void select(FileBrowserWindow& window, const std::filesystem::path& folder,
            const std::vector<const char*>& files) {
    QItemSelection selection;
    for (const char* name : files) {
        const QModelIndex row = window.model().index_of(text_of(folder / name));
        REQUIRE(row.isValid());
        selection.select(row, row.siblingAtColumn(browser::FileBrowserModel::column_count - 1));
    }
    window.table()->selectionModel()->setCurrentIndex(
        window.model().index_of(text_of(folder / files.front())), QItemSelectionModel::NoUpdate);
    window.table()->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
}

QString holds(const FileBrowserWindow& window, const std::filesystem::path& file) {
    return window.model()
        .index_of(text_of(file))
        .siblingAtColumn(browser::FileBrowserModel::contents_column)
        .data()
        .toString();
}

/// While it lives, records the files handed to the system's program instead of handing them.
struct SystemOpenerSpy {
    SystemOpenerSpy()
        : kept(FileBrowserWindow::set_system_opener([this](const QString& path) {
              handed << path;
              return true;
          })) {}
    ~SystemOpenerSpy() { FileBrowserWindow::set_system_opener(kept); }
    SystemOpenerSpy(const SystemOpenerSpy&) = delete;
    SystemOpenerSpy& operator=(const SystemOpenerSpy&) = delete;
    SystemOpenerSpy(SystemOpenerSpy&&) = delete;
    SystemOpenerSpy& operator=(SystemOpenerSpy&&) = delete;

    QStringList handed;
    FileBrowserWindow::SystemOpener kept;
};

} // namespace

TEST_CASE("file browser: what browsing reads of the program's own files", "[app][file_browser]") {
    TestSettings settings(QStringLiteral("file_browser_contents"));
    const auto folder = settings.directory / "own";
    write_own_files(folder);
    const auto read = [&](const char* name) {
        return browser::read_contents(text_of(folder / name));
    };

    const browser::FileContents icons = read("kept.sbicons");
    CHECK(icons.use == browser::FileUse::process_icons);
    CHECK(icons.description == QStringLiteral("Crop"));
    CHECK(icons.contents == QStringLiteral("Trim — Crop\nTrim again — Crop"));

    const browser::FileContents arranged = read("night.json");
    CHECK(arranged.use == browser::FileUse::arrangement);
    CHECK(arranged.description == QStringLiteral("Preprocessing arrangement · 2 frame(s)"));
    CHECK(arranged.contents.contains(QStringLiteral("light\tlight_2.fits")));

    const browser::FileContents recorded = read("record.json");
    CHECK(recorded.use == browser::FileUse::registration_record);
    CHECK(recorded.description == QStringLiteral("Registration record · 1 frame(s)"));
    CHECK(recorded.contents == QStringLiteral("Reference: light_1.fits\nrejected\tlight_2.fits"));

    const browser::FileContents curve = read("red.csv");
    CHECK(curve.use == browser::FileUse::curve);
    CHECK(curve.description == QStringLiteral("Curve · 4 point(s) · 400–700 nm"));
    CHECK(curve.contents.contains(QStringLiteral("500\t0.9")));

    // A table that is no curve, a text and a log are texts; the script is a script.
    CHECK(read("stars.csv").use == browser::FileUse::text);
    const browser::FileContents notes = read("notes.txt");
    CHECK(notes.use == browser::FileUse::text);
    CHECK(notes.description == QStringLiteral("Text · 2 line(s)"));
    CHECK(notes.contents.startsWith(QStringLiteral("Seeing poor.\nClouds after 2 h.")));
    CHECK(read("session.log").use == browser::FileUse::text);
    const browser::FileContents script = read("tool.py");
    CHECK(script.use == browser::FileUse::script);
    CHECK(script.description == QStringLiteral("Script · 1 line(s)"));
    CHECK(read("other.json").use == browser::FileUse::text);
    CHECK(read("light_1.fits").use == browser::FileUse::none);
    CHECK_FALSE(browser::contents_readable(text_of(folder / "light_1.fits")));

    // The kinds of browsing: the images first, the program's own files, All files last.
    const std::vector<browser::FileKind> kinds = browser::browse_kinds();
    CHECK(kinds.front().name == QStringLiteral("All image files"));
    CHECK(kinds.back().name == QStringLiteral("All files"));
    CHECK(kinds[static_cast<std::size_t>(browser::browse_kind_index(browser::BrowseKind::scripts))]
              .name == QStringLiteral("Scripts"));
    CHECK(kinds[static_cast<std::size_t>(browser::browse_kind_index(browser::BrowseKind::texts))]
              .name == QStringLiteral("Texts and logs"));
    CHECK(browser::browse_kind_index(browser::BrowseKind::everything) ==
          static_cast<int>(kinds.size()) - 1);

    // A program, or a file the system would run, is never handed to it.
    browser::FileEntry entry;
    entry.path = text_of(folder / "notes.txt");
    CHECK_FALSE(browser::runs_when_opened(entry));
    entry.path = text_of(folder / "setup.exe");
    CHECK(browser::runs_when_opened(entry));
    entry.path = text_of(folder / "notes.txt");
    entry.program = true;
    CHECK(browser::runs_when_opened(entry));
}

TEST_CASE("file browser window: browsing shows and opens the program's own files",
          "[app][file_browser]") {
    FileBrowserWindow::clear_header_cache();
    TestSettings settings(QStringLiteral("file_browser_uses"));
    const auto folder = settings.directory / "own";
    write_own_files(folder);
    const auto before = snapshot(folder);
    SystemOpenerSpy system;

    FileBrowserWindow window(&settings.store);
    window.resize(1200, 700);
    // What each use was handed, with the option.
    std::vector<std::pair<browser::FileUse, QStringList>> used;
    int curve_kind = -1;
    for (const browser::FileUse use :
         {browser::FileUse::process_icons, browser::FileUse::arrangement,
          browser::FileUse::registration_record, browser::FileUse::curve,
          browser::FileUse::script}) {
        window.set_use_handler(use, [&, use](const QStringList& files, int option) {
            used.emplace_back(use, files);
            if (use == browser::FileUse::curve) {
                curve_kind = option;
            }
            return QStringLiteral("used");
        });
    }
    QSignalSpy opened(&window, &FileBrowserWindow::open_requested);
    QSignalSpy closing(&window, &FileBrowserWindow::close_requested);
    window.show_folder(text_of(folder));
    REQUIRE(wait_until([&] { return !window.reading(); }));

    // All image files by default, as ever: the others are counted, not read.
    CHECK(window.kind() == 0);
    CHECK(names(window.model()) ==
          QStringList{QStringLiteral("light_1.fits"), QStringLiteral("light_2.fits")});
    CHECK_FALSE(window.column_shown(browser::FileBrowserModel::contents_column));

    // Process icons: name, what they hold, size and date; the filters of headers are off.
    window.set_browse_kind(browser::BrowseKind::process_icons);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.kind_box()->currentText() == QStringLiteral("Process icons"));
    CHECK(names(window.model()) == QStringList{QStringLiteral("kept.sbicons")});
    CHECK(window.column_shown(browser::FileBrowserModel::contents_column));
    CHECK_FALSE(window.column_shown(browser::FileBrowserModel::type_column));
    CHECK_FALSE(window.filter_box(browser::Field::filter)->isEnabled());
    CHECK_FALSE(window.grouping_box()->isEnabled());
    CHECK(holds(window, folder / "kept.sbicons") == QStringLiteral("Crop"));

    // The details show what the current file holds in the place of the preview.
    window.set_details(true);
    window.set_preview(true);
    select(window, folder, {"kept.sbicons"});
    CHECK(window.contents_view()->isVisibleTo(&window));
    CHECK(window.contents_view()->toPlainText() ==
          QStringLiteral("Trim — Crop\nTrim again — Crop"));
    CHECK_FALSE(window.preview()->isVisibleTo(&window));
    CHECK(window.open_button()->toolTip().contains(QStringLiteral("loads its process icons")));

    // Opening it loads its icons, by the handler.
    QTest::keyClick(window.table(), Qt::Key_Return);
    REQUIRE(used.size() == 1);
    CHECK(used.back().first == browser::FileUse::process_icons);
    CHECK(used.back().second == QStringList{text_of(folder / "kept.sbicons")});
    CHECK(window.notice()->text() == QStringLiteral("used"));

    // Arrangements and records.
    window.set_browse_kind(browser::BrowseKind::records);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(holds(window, folder / "night.json") ==
          QStringLiteral("Preprocessing arrangement · 2 frame(s)"));
    select(window, folder, {"night.json"});
    window.open_button()->click();
    REQUIRE(used.size() == 2);
    CHECK(used.back().first == browser::FileUse::arrangement);
    select(window, folder, {"record.json"});
    window.use_selected();
    REQUIRE(used.size() == 3);
    CHECK(used.back().first == browser::FileUse::registration_record);
    // Another JSON file is a text: the system's program for it.
    select(window, folder, {"other.json"});
    window.use_selected();
    CHECK(used.size() == 3);
    CHECK(system.handed == QStringList{text_of(folder / "other.json")});
    CHECK(window.notice()->text().startsWith(QStringLiteral("Handed “other.json”")));

    // A curve asks of which kind it is, in the footer, and is imported as the kind chosen.
    window.set_browse_kind(browser::BrowseKind::curves);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(holds(window, folder / "red.csv") == QStringLiteral("Curve · 4 point(s) · 400–700 nm"));
    select(window, folder, {"red.csv"});
    window.use_selected();
    CHECK(used.size() == 3);
    QPushButton* sensor = window.curve_kind_button(static_cast<int>(starbench::CurveKind::sensor));
    REQUIRE(sensor != nullptr);
    CHECK(sensor->isVisibleTo(&window));
    // Do Not Import, or Esc, imports nothing.
    auto* no_curve = window.findChild<QPushButton*>(QStringLiteral("no_curve"));
    REQUIRE(no_curve != nullptr);
    no_curve->click();
    CHECK_FALSE(sensor->isVisibleTo(&window));
    window.use_selected();
    CHECK(window.dismiss_footer());
    CHECK_FALSE(sensor->isVisibleTo(&window));
    CHECK(used.size() == 3);
    window.use_selected();
    sensor->click();
    REQUIRE(used.size() == 4);
    CHECK(used.back().first == browser::FileUse::curve);
    CHECK(curve_kind == static_cast<int>(starbench::CurveKind::sensor));
    // A channel of a colour sensor beside the filters.
    window.use_selected();
    QPushButton* channel = window.curve_kind_button(FileBrowserWindow::colour_sensor_kind);
    REQUIRE(channel != nullptr);
    CHECK(channel->text() == QStringLiteral("Colour Sensor Channel"));
    channel->click();
    REQUIRE(used.size() == 5);
    CHECK(curve_kind == FileBrowserWindow::colour_sensor_kind);
    // A table that is no curve is a text.
    select(window, folder, {"stars.csv"});
    window.use_selected();
    CHECK(used.size() == 5);
    CHECK(system.handed.back() == text_of(folder / "stars.csv"));

    // Texts and logs go to the system's program; a script to the handler of scripts.
    window.set_browse_kind(browser::BrowseKind::texts);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(names(window.model()) ==
          QStringList{QStringLiteral("notes.txt"), QStringLiteral("session.log")});
    select(window, folder, {"session.log"});
    CHECK(window.contents_view()->toPlainText() == QStringLiteral("2026-09-14 21:00 started\n"));
    CHECK(window.open_button()->toolTip().contains(QStringLiteral("system's program")));
    window.use_selected();
    CHECK(system.handed.back() == text_of(folder / "session.log"));
    window.set_browse_kind(browser::BrowseKind::scripts);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    select(window, folder, {"tool.py"});
    window.use_selected();
    REQUIRE(used.size() == 6);
    CHECK(used.back().first == browser::FileUse::script);

    // All files: images and the others together, each column where it says something.
    window.set_browse_kind(browser::BrowseKind::everything);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.column_shown(browser::FileBrowserModel::contents_column));
    CHECK(window.column_shown(browser::FileBrowserModel::type_column));
    CHECK(window.filter_box(browser::Field::filter)->isEnabled());
    // A mixed selection opens the images and names what it left out; the browser stays.
    select(window, folder, {"light_1.fits", "notes.txt", "kept.sbicons"});
    window.use_selected();
    REQUIRE(opened.count() == 1);
    CHECK(opened.front().front().toStringList() == QStringList{text_of(folder / "light_1.fits")});
    CHECK(closing.isEmpty());
    CHECK(window.notice()->text() ==
          QStringLiteral("Opened 1 image file(s). 2 file(s) left out: no image files; open them "
                         "alone."));
    // Without an image, the files of process icons, and what was left out.
    select(window, folder, {"notes.txt", "kept.sbicons"});
    window.use_selected();
    REQUIRE(used.size() == 7);
    CHECK(used.back().first == browser::FileUse::process_icons);
    CHECK(window.notice()->text() ==
          QStringLiteral("used 1 other file(s) left out: open them one kind at a time."));
    // Images alone open and close the browser, as ever.
    select(window, folder, {"light_1.fits", "light_2.fits"});
    window.use_selected();
    CHECK(opened.count() == 2);
    CHECK(closing.count() == 1);
#ifndef Q_OS_WIN
    // A program is never handed to the system.
    const qsizetype handed = system.handed.size();
    select(window, folder, {"run.sh"});
    CHECK(window.open_button()->toolTip().contains(QStringLiteral("starts no programs")));
    window.use_selected();
    CHECK(system.handed.size() == handed);
    CHECK(window.notice()->text().contains(QStringLiteral("starts no programs")));
    CHECK_FALSE(window.open_with_system(text_of(folder / "run.sh")));
    CHECK(system.handed.size() == handed);
#endif

    // The cache of headers holds only the images' headers.
    CHECK(FileBrowserWindow::cached_headers() == 2);
    // Nothing was written, moved or deleted.
    CHECK(snapshot(folder) == before);
}

TEST_CASE("file browser: the main window uses the files as its menus do", "[app][file_browser]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("file_browser_main_uses"));
    const auto folder = settings.directory / "own";
    write_own_files(folder);
    starbench::set_curve_folder(settings.directory / "curves");
    const auto before = snapshot(folder);
    SystemOpenerSpy system;
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();
    FileBrowserWindow* window = main.open_file_browser({}, text_of(folder));
    REQUIRE(window != nullptr);
    window->set_browse_kind(browser::BrowseKind::everything);
    REQUIRE(wait_until([&] { return !window->reading(); }));

    // Process icons onto the workspace, as Load Process Icons does.
    const std::size_t icons = main.process_icons().icons().size();
    select(*window, folder, {"kept.sbicons"});
    window->use_selected();
    CHECK(main.process_icons().icons().size() == icons + 2);
    CHECK(window->notice()->text() == QStringLiteral("2 process icon(s) loaded."));

    // An arrangement into Preprocessing.
    select(*window, folder, {"night.json"});
    window->use_selected();
    REQUIRE(main.preprocessing_window() != nullptr);
    CHECK(
        wait_until([&] { return main.preprocessing_window()->arrangement().frames.size() == 2; }));
    CHECK(window->notice()->text().startsWith(QStringLiteral("Loaded the arrangement")));

    // A registration record into Drizzle Integration.
    select(*window, folder, {"record.json"});
    window->use_selected();
    REQUIRE(main.drizzle_window() != nullptr);
    CHECK(main.drizzle_window()->record_path() == text_of(folder / "record.json"));
    CHECK(main.drizzle_window()->record().has_value());

    // A curve imported as Spectrophotometric Colour Calibration imports it.
    window->import_curve(text_of(folder / "red.csv"),
                         static_cast<int>(starbench::CurveKind::filter));
    CHECK(window->notice()->text().startsWith(QStringLiteral("Imported \"red\"")));
    auto imported = starbench::find_curve("red", settings.directory / "curves");
    REQUIRE(imported);
    CHECK(imported->info().response == starbench::CurveResponse::filter);
    std::filesystem::copy_file(folder / "red.csv", settings.directory / "channel.csv");
    window->import_curve(text_of(settings.directory / "channel.csv"),
                         FileBrowserWindow::colour_sensor_kind);
    imported = starbench::find_curve("channel", settings.directory / "curves");
    REQUIRE(imported);
    CHECK(starbench::colour_sensor_channel(*imported));

    // A script outside the script folder opens nothing and says why.
    select(*window, folder, {"tool.py"});
    window->use_selected();
    CHECK(
        window->notice()->text().contains(QStringLiteral("is not a script of the script folder")));
    CHECK(system.handed.isEmpty());

    // Drags from the table: images open as dropped files do, process icons load as dropped
    // files of icons do.
    const std::unique_ptr<QMimeData> images(
        window->model().mimeData({window->model().index_of(text_of(folder / "light_1.fits"))}));
    REQUIRE(images != nullptr);
    CHECK(MainWindow::dropped_image_files(*images) ==
          QStringList{QFileInfo(text_of(folder / "light_1.fits")).absoluteFilePath()});
    const std::unique_ptr<QMimeData> kept(
        window->model().mimeData({window->model().index_of(text_of(folder / "kept.sbicons"))}));
    REQUIRE(kept != nullptr);
    CHECK(starbench::app::ProcessIconLayer::accepts(*kept));
    CHECK(main.process_icons().layer().drop(*kept, QPoint(100, 100), false));
    CHECK(main.process_icons().icons().size() == icons + 4);

    starbench::set_curve_folder({});
    CHECK(snapshot(folder) == before);
}

TEST_CASE("file browser: Open Script Folder and Open Log Folder show their folders in it",
          "[app][file_browser]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("file_browser_folders"));
    SystemOpenerSpy system;
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();

    // Scripts › Open Script Folder: the browser at the folder, its scripts listed.
    auto* open_scripts = main.findChild<QAction*>(QStringLiteral("open_script_folder"));
    REQUIRE(open_scripts != nullptr);
    open_scripts->trigger();
    FileBrowserWindow* window = main.file_browser();
    REQUIRE(window != nullptr);
    CHECK(window->folder() == QDir::cleanPath(QString::fromStdU16String(
                                  starbench::default_script_folder().u16string())));
    CHECK(window->kind() == browser::browse_kind_index(browser::BrowseKind::scripts));
    REQUIRE(wait_until([&] { return !window->reading(); }));

    // Open Log Folder: the browser at the folder, its texts and logs listed.
    const auto logs = settings.directory / "logs";
    std::filesystem::create_directories(logs);
    starbench::test::write_file(logs / "starbench.log", "2026-09-14 21:00 started\n");
    starbench::app::Log log;
    starbench::app::ProgramLogWindow alone(log, text_of(logs));
    REQUIRE(alone.open_folder_button() != nullptr);
    CHECK(alone.open_folder_button()->toolTip().contains(QStringLiteral("in the File Browser")));
    QSignalSpy asked(&alone, &starbench::app::ProgramLogWindow::show_folder_requested);
    alone.open_folder_button()->click();
    REQUIRE(asked.count() == 1);
    CHECK(asked.front().front().toString() == text_of(logs));
    starbench::app::ProgramLogWindow* shown = main.open_program_log();
    REQUIRE(shown != nullptr);
    emit shown->show_folder_requested(text_of(logs));
    CHECK(main.file_browser() == window);
    CHECK(window->folder() == text_of(logs));
    CHECK(window->kind() == browser::browse_kind_index(browser::BrowseKind::texts));
    REQUIRE(wait_until([&] { return !window->reading(); }));
    CHECK(names(window->model()) == QStringList{QStringLiteral("starbench.log")});

    // No file manager or other program of the system was started.
    CHECK(system.handed.isEmpty());
}
