// SPDX-License-Identifier: GPL-3.0-or-later

// The File Browser where the program asks for files (file_dialogs.h): the kinds of file, the
// choosing modes in their dialog, saving, new folders, the Favourites, the history with the
// mouse's side buttons, the preview, closing after Open, the setting of Edit › Settings and the
// places that ask; programs and files that are no images; requests from modal dialogs and a
// window that asked going while its request is open; no other use of the system's dialog.

#include "app_test_support.h"
#include "appearance_panel.h"
#include "calibration_window.h"
#include "file_browser_files.h"
#include "file_browser_model.h"
#include "file_browser_preview.h"
#include "file_browser_window.h"
#include "file_dialogs.h"
#include "floating_process_window.h"
#include "integration_window.h"
#include "log.h"
#include "main_window.h"
#include "master_dialog.h"
#include "preprocessing_test_frames.h"
#include "process_icon_file.h"
#include "settings_dialog.h"
#include "steady_text.h"
#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_arrangement.h>

#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDropEvent>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidget>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>

using starbench::app::CalibrationWindow;
using starbench::app::FileBrowserPreview;
using starbench::app::FileBrowserWindow;
using starbench::app::IntegrationWindow;
using starbench::app::Log;
using starbench::app::MainWindow;
using starbench::app::test::FileRequests;
using starbench::app::test::SyntheticFrame;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::app::test::write_synthetic_frame;
namespace browser = starbench::app::browser;
namespace file_dialogs = starbench::app::file_dialogs;
using file_dialogs::FileChooserDialog;

namespace {

QString text_of(const std::filesystem::path& path) {
    return QDir::cleanPath(QString::fromStdString(path.string()));
}

/// Three lights, a folder "flats" with a flat, a text file and a table.
void write_folder(const std::filesystem::path& folder) {
    for (unsigned i = 0; i < 3; ++i) {
        SyntheticFrame light;
        light.filter = "Ha";
        light.seed = i + 1;
        write_synthetic_frame(folder / ("light_" + std::to_string(i + 1) + ".fits"), light);
    }
    SyntheticFrame flat;
    flat.image_type = "Flat";
    write_synthetic_frame(folder / "flats" / "flat_1.fits", flat);
    starbench::test::write_file(folder / "notes.txt", "not an image");
    starbench::test::write_file(folder / "stars.csv", "x,y\n1,2\n");
}

QStringList names(const browser::FileBrowserModel& model) {
    QStringList shown;
    for (int row = 0; row < model.rowCount(); ++row) {
        shown << model.index(row, 0).data().toString();
    }
    return shown;
}

void select(FileBrowserWindow& window, const QString& path) {
    const QModelIndex row = window.model().index_of(path);
    REQUIRE(row.isValid());
    window.table()->setCurrentIndex(row);
}

file_dialogs::Request request(file_dialogs::Mode mode, const QString& start,
                              const QString& filter = {}) {
    file_dialogs::Request made;
    made.mode = mode;
    made.title = QStringLiteral("Choose");
    made.start = start;
    made.filter = filter;
    return made;
}

/// Shows the window and makes it the active one, as shortcuts need.
void activate(QWidget& window) {
    window.show();
    window.activateWindow();
    (void)QTest::qWaitForWindowActive(&window);
}

} // namespace

TEST_CASE("file browser: the kind of file chooses what is listed", "[app][file_browser]") {
    FileBrowserWindow::clear_header_cache();
    TestSettings settings(QStringLiteral("file_browser_kinds"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    FileBrowserWindow window(&settings.store);
    window.show_folder(text_of(folder));
    REQUIRE(wait_until([&] { return !window.reading(); }));

    // All image files at first: the other files are counted, not listed, not read.
    REQUIRE(window.kind_box() != nullptr);
    CHECK(window.kind_box()->itemText(0) == QStringLiteral("All image files"));
    CHECK(window.kind_box()->itemText(window.kind_box()->count() - 1) ==
          QStringLiteral("All files"));
    CHECK(window.kind() == 0);
    CHECK(names(window.model()).join(QLatin1Char(',')).toStdString() ==
          "flats,light_1.fits,light_2.fits,light_3.fits");
    CHECK(window.summary()->text().endsWith(QStringLiteral("2 file(s) of other kinds not listed")));
    CHECK(FileBrowserWindow::cached_headers() == 3);

    // All files: name, size and date only, never read.
    window.set_kind(window.kind_box()->count() - 1);
    CHECK(window.model().rowCount() == 6);
    const QModelIndex notes = window.model().index_of(text_of(folder / "notes.txt"));
    REQUIRE(notes.isValid());
    CHECK(window.model()
              .index(notes.row(), browser::FileBrowserModel::type_column)
              .data()
              .toString()
              .isEmpty());
    CHECK_FALSE(window.model()
                    .index(notes.row(), browser::FileBrowserModel::file_size_column)
                    .data()
                    .toString()
                    .isEmpty());
    CHECK(notes.data(Qt::ToolTipRole).toString().contains(QStringLiteral("Not an image file")));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(FileBrowserWindow::cached_headers() == 3);
    CHECK(window.summary()->text().startsWith(QStringLiteral("5 file(s)")));

    // They cannot be opened as images, and the window says why.
    QSignalSpy opened(&window, &FileBrowserWindow::open_requested);
    select(window, text_of(folder / "notes.txt"));
    window.open_selected();
    CHECK(opened.isEmpty());
    CHECK(window.notice()->text().startsWith(QStringLiteral("No image file among the 1 selected")));

    // Nor previewed.
    window.set_details(true);
    window.set_preview(true);
    CHECK(window.preview()->state() == FileBrowserPreview::State::no_image);
    CHECK(window.preview()->message() == QStringLiteral("No preview: not an image file."));

    // One format only.
    window.set_kind(1);
    CHECK(window.kind_box()->currentText() == QStringLiteral("FITS"));
    CHECK(window.model().rowCount() == 4);
}

TEST_CASE("file browser: a dialog of its own answers a request for files",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_open"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    QWidget asking;
    asking.setWindowTitle(QStringLiteral("Integration"));
    const QString filter = QStringLiteral("Images (*.fits *.xisf);;All files (*)");

    SECTION("several files, by the button") {
        file_dialogs::Request asked =
            request(file_dialogs::Mode::open_files, text_of(folder), filter);
        asked.title = QStringLiteral("Add Frames");
        FileChooserDialog dialog(asked, &settings.store, &asking);
        // Which window asks shows in the title.
        CHECK(dialog.windowTitle() == QStringLiteral("Add Frames – Integration"));
        FileBrowserWindow& window = dialog.browser();
        CHECK(window.mode() == FileBrowserWindow::Mode::open_files);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.folder() == text_of(folder));
        // The kinds of the request; the target belongs to the tool window only.
        CHECK(window.kind_box()->count() == 2);
        CHECK(window.kind_box()->itemText(0) == QStringLiteral("Images"));
        CHECK_FALSE(window.target_box()->isVisibleTo(&window));
        CHECK(window.cancel_button()->isVisibleTo(&window));
        CHECK_FALSE(window.open_button()->isEnabled());
        window.table()->selectAll();
        CHECK(window.open_button()->text() == QStringLiteral("Open"));
        window.open_button()->click();
        CHECK(dialog.result() == QDialog::Accepted);
        CHECK(dialog.answer().paths.size() == 3);
        CHECK(dialog.answer().selected_filter == QStringLiteral("Images (*.fits *.xisf)"));
        // The tool window's folder stays as it was.
        CHECK_FALSE(settings.store.contains(QStringLiteral("file_browser/folder")));
    }

    SECTION("one file, by Enter on it") {
        FileChooserDialog dialog(request(file_dialogs::Mode::open_file, text_of(folder), filter),
                                 &settings.store, &asking);
        FileBrowserWindow& window = dialog.browser();
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.table()->selectionMode() == QAbstractItemView::SingleSelection);
        select(window, text_of(folder / "light_2.fits"));
        CHECK(window.open_button()->text() == QStringLiteral("Choose"));
        QTest::keyClick(window.table(), Qt::Key_Return);
        CHECK(dialog.result() == QDialog::Accepted);
        CHECK(dialog.answer().paths == QStringList{text_of(folder / "light_2.fits")});
    }

    SECTION("Enter on a folder goes into it; Esc cancels") {
        FileChooserDialog dialog(request(file_dialogs::Mode::open_file, text_of(folder), filter),
                                 &settings.store, &asking);
        activate(dialog);
        FileBrowserWindow& window = dialog.browser();
        REQUIRE(wait_until([&] { return !window.reading(); }));
        select(window, text_of(folder / "flats"));
        QTest::keyClick(window.table(), Qt::Key_Return);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.folder() == text_of(folder / "flats"));
        CHECK(dialog.isVisible());
        QSignalSpy finished(&dialog, &QDialog::finished);
        QTest::keyClick(window.table(), Qt::Key_Escape);
        CHECK(finished.count() == 1);
        CHECK(dialog.result() == QDialog::Rejected);
        CHECK(dialog.answer().paths.isEmpty());
    }

    SECTION("Cancel") {
        FileChooserDialog dialog(request(file_dialogs::Mode::open_files, text_of(folder), filter),
                                 &settings.store, &asking);
        dialog.browser().cancel_button()->click();
        CHECK(dialog.result() == QDialog::Rejected);
    }
}

TEST_CASE("file browser: a folder is chosen and made", "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_folder"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    QWidget asking;
    FileChooserDialog dialog(request(file_dialogs::Mode::choose_folder, text_of(folder)),
                             &settings.store, &asking);
    FileBrowserWindow& window = dialog.browser();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    // The files show, quieter, and cannot be selected.
    CHECK(window.model().quiet_files());
    const QModelIndex light = window.model().index_of(text_of(folder / "light_1.fits"));
    REQUIRE(light.isValid());
    CHECK((window.model().flags(light) & Qt::ItemIsSelectable) == 0);
    CHECK(window.open_button()->text() == QStringLiteral("Choose This Folder"));
    CHECK(window.new_folder_button()->isVisibleTo(&window));

    // New Folder asks in the window, and says why a name cannot be.
    window.start_new_folder();
    CHECK(window.new_folder_field()->isVisibleTo(&window));
    CHECK_FALSE(window.make_folder(QStringLiteral("a/b")));
    CHECK(window.notice()->text() == QStringLiteral("A name cannot hold “/”."));
    CHECK_FALSE(window.make_folder(QStringLiteral("flats")));
    CHECK(window.notice()->text() == QStringLiteral("“flats” exists already in this folder."));
    CHECK(window.make_folder(QStringLiteral("stacks")));
    REQUIRE(wait_until([&] { return !window.checking() && !window.reading(); }));
    CHECK(std::filesystem::is_directory(folder / "stacks"));
    // The new folder is selected, and the button takes it.
    REQUIRE(wait_until(
        [&] { return window.open_button()->text() == QStringLiteral("Choose Selected Folder"); }));
    window.open_button()->click();
    CHECK(dialog.result() == QDialog::Accepted);
    CHECK(dialog.answer().paths == QStringList{text_of(folder / "stacks")});
}

TEST_CASE("file browser: several folders are chosen where the request allows it",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_folders"));
    const auto folder = settings.directory / "nights";
    write_folder(folder / "first");
    write_folder(folder / "second");
    write_folder(folder / "third");
    const auto select = [](FileBrowserWindow& window, const QStringList& paths) {
        QItemSelection selection;
        for (const QString& path : paths) {
            const QModelIndex index = window.model().index_of(path);
            REQUIRE(index.isValid());
            selection.select(index, index);
        }
        window.table()->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect |
                                                                QItemSelectionModel::Rows);
    };
    const QStringList two{text_of(folder / "first"), text_of(folder / "third")};
    QWidget asking;
    {
        file_dialogs::Request asked = request(file_dialogs::Mode::choose_folder, text_of(folder));
        asked.several = true;
        FileChooserDialog dialog(asked, &settings.store, &asking);
        FileBrowserWindow& window = dialog.browser();
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.table()->selectionMode() == QAbstractItemView::ExtendedSelection);
        CHECK(window.open_button()->text() == QStringLiteral("Choose This Folder"));
        select(window, two);
        CHECK(window.open_button()->text() == QStringLiteral("Choose 2 Selected Folder(s)"));
        window.open_button()->click();
        CHECK(dialog.result() == QDialog::Accepted);
        QStringList chosen = dialog.answer().paths;
        chosen.sort();
        CHECK(chosen == two);
    }
    {
        // Nothing selected: the folder shown, as for one folder.
        file_dialogs::Request asked = request(file_dialogs::Mode::choose_folder, text_of(folder));
        asked.several = true;
        FileChooserDialog dialog(asked, &settings.store, &asking);
        FileBrowserWindow& window = dialog.browser();
        REQUIRE(wait_until([&] { return !window.reading(); }));
        window.open_button()->click();
        CHECK(dialog.answer().paths == QStringList{text_of(folder)});
    }
    {
        // A request for one folder still lets one be selected.
        FileChooserDialog dialog(request(file_dialogs::Mode::choose_folder, text_of(folder)),
                                 &settings.store, &asking);
        FileBrowserWindow& window = dialog.browser();
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(window.table()->selectionMode() == QAbstractItemView::SingleSelection);
    }
    // The call gives every folder the answer holds, and asks for several.
    FileRequests files;
    files.answer.paths = two;
    CHECK(file_dialogs::choose_folders(nullptr, QStringLiteral("Add Folder"), {}) == two);
    CHECK(files.requests.back().mode == file_dialogs::Mode::choose_folder);
    CHECK(files.requests.back().several);
    files.answer = {};
    CHECK(file_dialogs::choose_folder(nullptr, QStringLiteral("Folder"), {}).isEmpty());
    CHECK_FALSE(files.requests.back().several);
}

TEST_CASE("file browser: a file to save is named, its format chosen, and checked",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_save"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    QWidget asking;
    const QString filter =
        QStringLiteral("FITS image (*.fits *.fit);;XISF image (*.xisf);;Table (*.csv)");
    file_dialogs::Request asked =
        request(file_dialogs::Mode::save_file, text_of(folder / "result"), filter);
    asked.selected_filter = QStringLiteral("FITS image (*.fits *.fit)");
    FileChooserDialog dialog(asked, &settings.store, &asking);
    FileBrowserWindow& window = dialog.browser();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(folder));
    REQUIRE(window.file_name_field() != nullptr);
    CHECK(window.file_name_field()->text() == QStringLiteral("result"));
    CHECK(window.format_box()->currentText() == QStringLiteral("FITS image"));
    CHECK(window.open_button()->text() == QStringLiteral("Save"));
    // The files of the format are listed.
    CHECK(window.model().rowCount() == 4);

    // A typed extension chooses the format; a chosen format sets the extension.
    window.file_name_field()->clear();
    QTest::keyClicks(window.file_name_field(), QStringLiteral("result.xisf"));
    CHECK(window.format_box()->currentIndex() == 1);
    window.format_box()->setCurrentIndex(2);
    CHECK(window.file_name_field()->text() == QStringLiteral("result.csv"));
    CHECK(names(window.model()).contains(QStringLiteral("stars.csv")));
    window.format_box()->setCurrentIndex(0);
    CHECK(window.file_name_field()->text() == QStringLiteral("result.fits"));

    // A click on a file takes its name; one that exists asks in the window.
    select(window, text_of(folder / "light_1.fits"));
    CHECK(window.file_name_field()->text() == QStringLiteral("light_1.fits"));
    window.choose();
    REQUIRE(wait_until([&] { return !window.checking(); }));
    CHECK(window.replace_button()->isVisibleTo(&window));
    CHECK(dialog.result() != QDialog::Accepted);
    // Esc leaves the question, not the dialog.
    activate(dialog);
    QTest::keyClick(&dialog, Qt::Key_Escape);
    CHECK(dialog.isVisible());
    CHECK_FALSE(window.replace_button()->isVisibleTo(&window));

    // A name without extension gets the format's.
    window.file_name_field()->setText(QStringLiteral("stacked"));
    window.choose();
    REQUIRE(wait_until([&] { return !window.checking(); }));
    CHECK(dialog.result() == QDialog::Accepted);
    CHECK(dialog.answer().paths == QStringList{text_of(folder / "stacked.fits")});
    CHECK(dialog.answer().selected_filter == QStringLiteral("FITS image (*.fits *.fit)"));
}

TEST_CASE("file browser: lossless compression follows the XISF format",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_compress"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    QWidget asking;
    const auto filter = QStringLiteral("FITS (*.fits);;XISF (*.xisf);;Project (*.xisf)");
    auto asked = request(file_dialogs::Mode::save_file, text_of(folder / "result.fits"), filter);
    asked.compress_xisf = false;
    asked.checksum_xisf = true;
    FileChooserDialog dialog(asked, &settings.store, &asking);
    auto& browser = dialog.browser();
    REQUIRE(wait_until([&] { return !browser.reading(); }));
    auto* box = browser.findChild<QCheckBox*>(QStringLiteral("compress_xisf"));
    REQUIRE(box);
    CHECK(box->isHidden());
    auto* checksums = browser.findChild<QCheckBox*>(QStringLiteral("checksum_xisf"));
    REQUIRE(checksums);
    CHECK(checksums->isHidden());
    CHECK_FALSE(browser.checksum_xisf());
    browser.file_name_field()->clear();
    QTest::keyClicks(browser.file_name_field(), QStringLiteral("result.xisf"));
    CHECK_FALSE(box->isHidden());
    CHECK_FALSE(box->isChecked());
    CHECK_FALSE(checksums->isHidden());
    CHECK(checksums->isChecked());
    box->click();
    browser.set_kind(0);
    CHECK(box->isHidden());
    CHECK_FALSE(browser.compress_xisf());
    CHECK(checksums->isHidden());
    CHECK_FALSE(browser.checksum_xisf());
    browser.set_kind(2);
    CHECK(browser.compress_xisf());
    browser.choose();
    REQUIRE(wait_until([&] { return !browser.checking(); }));
    CHECK(dialog.result() == QDialog::Accepted);
    CHECK(dialog.answer().selected_filter == QStringLiteral("Project (*.xisf)"));
    CHECK(dialog.answer().compress_xisf);
    CHECK(dialog.answer().checksum_xisf);
}

TEST_CASE("file browser: saving is refused where it cannot be written",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_refused"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    QWidget asking;
    FileChooserDialog dialog(request(file_dialogs::Mode::save_file, text_of(folder / "result.fits"),
                                     QStringLiteral("FITS (*.fits)")),
                             &settings.store, &asking);
    FileBrowserWindow& window = dialog.browser();
    REQUIRE(wait_until([&] { return !window.reading(); }));

    // An existing file replaced after the question.
    window.file_name_field()->setText(QStringLiteral("light_2.fits"));
    window.choose();
    REQUIRE(wait_until([&] { return !window.checking(); }));
    REQUIRE(window.replace_button()->isVisibleTo(&window));

    SECTION("replaced") {
        window.replace_button()->click();
        CHECK(dialog.result() == QDialog::Accepted);
        CHECK(dialog.answer().paths == QStringList{text_of(folder / "light_2.fits")});
    }

    SECTION("a folder that is gone") {
        window.show_folder(text_of(folder / "gone"));
        REQUIRE(wait_until([&] { return !window.reading(); }));
        window.file_name_field()->setText(QStringLiteral("result.fits"));
        window.choose();
        REQUIRE(wait_until([&] { return !window.checking(); }));
        CHECK(dialog.result() != QDialog::Accepted);
        CHECK(window.notice()->text().startsWith(QStringLiteral("The folder ")));
        CHECK(window.notice()->text().endsWith(QStringLiteral(" does not exist.")));
    }

    SECTION("a folder that takes no files") {
        const auto closed = folder / "closed";
        std::filesystem::create_directories(closed);
        std::filesystem::permissions(closed, std::filesystem::perms::owner_read |
                                                 std::filesystem::perms::owner_exec);
        if (!QFileInfo(text_of(closed)).isWritable()) {
            window.show_folder(text_of(closed));
            REQUIRE(wait_until([&] { return !window.reading(); }));
            window.file_name_field()->setText(QStringLiteral("result.fits"));
            window.choose();
            REQUIRE(wait_until([&] { return !window.checking(); }));
            CHECK(dialog.result() != QDialog::Accepted);
            CHECK(window.notice()->text().startsWith(QStringLiteral("You have no right")));
        }
        std::filesystem::permissions(closed, std::filesystem::perms::owner_all);
    }
}

TEST_CASE("file browser: Favourites are added, named, ordered, missed and taken from Pinned",
          "[app][file_browser]") {
    TestSettings settings(QStringLiteral("file_browser_favourites"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    std::filesystem::create_directories(folder / "darks");
    // Folders pinned by the first version become Favourites once.
    settings.store.setValue(QStringLiteral("file_browser/pinned"),
                            QStringList{text_of(folder / "flats"), text_of(folder / "gone")});
    FileBrowserWindow window(&settings.store);
    window.resize(1000, 600);
    window.show();
    window.show_folder(text_of(folder));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    auto favourites = window.favourites();
    REQUIRE(favourites.size() == 2);
    CHECK(favourites[0].name == QStringLiteral("flats"));
    CHECK(favourites[1].path == text_of(folder / "gone"));
    CHECK_FALSE(settings.store.contains(QStringLiteral("file_browser/pinned")));
    // The one that is gone stays, shown as missing.
    REQUIRE(wait_until([&] { return !window.missing_favourites().isEmpty(); }));
    CHECK(window.missing_favourites() == QStringList{text_of(folder / "gone")});

    // Added by the button beside the path, at the end, under the folder's name.
    window.favourite_button()->click();
    favourites = window.favourites();
    REQUIRE(favourites.size() == 3);
    CHECK(favourites[2].name == QStringLiteral("night"));
    // Not twice.
    window.add_favourite(text_of(folder));
    CHECK(window.favourites().size() == 3);

    // Renamed, moved and removed.
    window.rename_favourite(2, QStringLiteral("Tonight"));
    window.move_favourite(2, -1);
    favourites = window.favourites();
    CHECK(favourites[1].name == QStringLiteral("Tonight"));
    CHECK(favourites[2].path == text_of(folder / "gone"));
    window.remove_favourite(2);
    CHECK(window.favourites().size() == 2);

    // A folder row dropped onto the section, at the place of the favourite it lands on.
    const QModelIndex darks = window.model().index_of(text_of(folder / "darks"));
    REQUIRE(darks.isValid());
    std::unique_ptr<QMimeData> dragged(window.model().mimeData({darks}));
    REQUIRE(dragged != nullptr);
    QTreeWidget* places = window.places();
    QTreeWidgetItem* first = nullptr;
    for (QTreeWidgetItemIterator item(places); *item != nullptr; ++item) {
        if ((*item)->text(0) == QStringLiteral("flats")) {
            first = *item;
        }
    }
    REQUIRE(first != nullptr);
    const QPoint at = places->visualItemRect(first).center();
    // As a drag does: it enters, which makes the places its target, and is dropped.
    QDragEnterEvent enter(at, Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(places->viewport(), &enter);
    REQUIRE(enter.isAccepted());
    QDropEvent drop(QPointF(at), Qt::CopyAction, dragged.get(), Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(places->viewport(), &drop);
    favourites = window.favourites();
    REQUIRE(favourites.size() == 3);
    CHECK(favourites[0].path == text_of(folder / "darks"));

    // Kept in the settings for the next window, in the user's order.
    FileBrowserWindow again(&settings.store);
    CHECK(again.favourites().size() == 3);
    CHECK(again.favourites()[1].path == text_of(folder / "flats"));
    bool section = false;
    for (int top = 0; top < again.places()->topLevelItemCount(); ++top) {
        section =
            section || again.places()->topLevelItem(top)->text(0) == QStringLiteral("Favourites");
    }
    CHECK(section);
}

TEST_CASE("file browser: Back and Forward by the mouse's side buttons and the keys",
          "[app][file_browser]") {
    TestSettings settings(QStringLiteral("file_browser_history"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    for (int i = 0; i < 40; ++i) {
        starbench::test::write_file(
            folder / "flats" / ("more_" + std::to_string(100 + i) + ".fits"), "x");
    }
    FileBrowserWindow window(&settings.store);
    window.resize(1100, 500);
    activate(window);
    window.table()->setFocus();
    window.show_folder(text_of(folder));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    select(window, text_of(folder / "light_2.fits"));

    // Into a folder and back by the mouse's back button over the list: the row selected before
    // is again.
    window.show_folder(text_of(folder / "flats"));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    window.table()->verticalScrollBar()->setValue(window.table()->verticalScrollBar()->maximum());
    const int scrolled = window.table()->verticalScrollBar()->value();
    QTest::mouseClick(window.table()->viewport(), Qt::BackButton);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(folder));
    const QModelIndexList selected = window.table()->selectionModel()->selectedRows();
    REQUIRE(selected.size() == 1);
    CHECK(window.model().files_of(selected) == QStringList{text_of(folder / "light_2.fits")});

    // Forward by the mouse's forward button over the places: the scroll position comes back.
    QTest::mouseClick(window.places()->viewport(), Qt::ForwardButton);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(folder / "flats"));
    REQUIRE(wait_until([&] { return window.table()->verticalScrollBar()->value() == scrolled; }));

    // Alt+Left and Alt+Right.
    QTest::keyClick(window.table(), Qt::Key_Left, Qt::AltModifier);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(folder));
    QTest::keyClick(window.table(), Qt::Key_Right, Qt::AltModifier);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(folder / "flats"));

    // Backspace in the list and Alt+Up: the folder above, with the one come from selected.
    QTest::keyClick(window.table(), Qt::Key_Backspace);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(folder));
    CHECK(window.model().folders_of(window.table()->selectionModel()->selectedRows()) ==
          QStringList{text_of(folder / "flats")});
    QTest::keyClick(window.table(), Qt::Key_Up, Qt::AltModifier);
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.folder() == text_of(settings.directory));
    CHECK(window.back_button()->isEnabled());
    CHECK_FALSE(window.forward_button()->isEnabled());
}

TEST_CASE("file browser: a preview divides data numbers by 65535 whatever the highest sample is",
          "[app][file_browser]") {
    TestSettings settings(QStringLiteral("file_browser_preview_data_numbers"));
    starbench::Image image(32, 32, 1);
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        image.samples()[i] = static_cast<float>(3000 + 40 * (i % 7) + 250 * (i / 32));
    }
    image.samples()[500] = 65535.0F;
    const auto preview_of = [&](const char* name) {
        const std::filesystem::path path = settings.directory / name;
        starbench::save_image(image, path);
        const std::atomic<bool> stop{false};
        return starbench::app::make_preview(QString::fromStdString(path.string()), true, stop);
    };
    const starbench::app::PreviewPicture plain = preview_of("plain.fits");
    REQUIRE(plain.caption.contains(QStringLiteral("data numbers scaled to 0 to 1")));
    // One hot sample above the full scale leaves the rest of the picture as it is.
    image.samples()[40] = 655350.0F;
    const starbench::app::PreviewPicture hot = preview_of("hot.fits");
    REQUIRE(hot.picture.size() == plain.picture.size());
    int changed = 0;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const bool same = hot.picture.pixel(x, y) == plain.picture.pixel(x, y);
            changed += same || y * 32 + x == 40 ? 0 : 1;
        }
    }
    CHECK(changed == 0);
    CHECK(qGray(hot.picture.pixel(500 % 32, 500 / 32)) == 255);
}

TEST_CASE("file browser: the preview of the current file", "[app][file_browser]") {
    // What costs a click: much over the network, more elsewhere, too much memory anywhere.
    CHECK_FALSE(starbench::app::preview_needs_click(10'000'000, 10'000'000, true));
    CHECK(starbench::app::preview_needs_click(40'000'000, 10'000'000, true));
    CHECK_FALSE(starbench::app::preview_needs_click(200'000'000, 10'000'000, false));
    CHECK(starbench::app::preview_needs_click(300'000'000, 10'000'000, false));
    CHECK(starbench::app::preview_needs_click(1'000'000, 2'000'000'000, false));

    FileBrowserPreview::clear_cache();
    TestSettings settings(QStringLiteral("file_browser_preview"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    FileBrowserWindow window(&settings.store);
    window.preview()->set_delay(0);
    // Details and preview are on unless switched off.
    CHECK(window.details_pane()->isVisibleTo(&window));
    CHECK(window.preview()->isVisibleTo(&window));
    window.show_folder(text_of(folder));
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.preview()->state() == FileBrowserPreview::State::empty);
    select(window, text_of(folder / "light_1.fits"));
    REQUIRE(
        wait_until([&] { return window.preview()->state() == FileBrowserPreview::State::shown; }));
    CHECK_FALSE(window.preview()->picture().isNull());
    CHECK(window.preview()->picture().width() == 24);
    CHECK_FALSE(window.preview()->caption()->text().isEmpty());
    CHECK(FileBrowserPreview::cached_pictures() == 1);

    // A file that only claims to be an image says why it has none.
    starbench::test::write_file(folder / "broken.fits", "not a FITS file");
    window.reload();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    select(window, text_of(folder / "broken.fits"));
    REQUIRE(
        wait_until([&] { return window.preview()->state() == FileBrowserPreview::State::failed; }));
    CHECK(window.preview()->message().startsWith(QStringLiteral("No preview: ")));

    // Switched off, it is remembered.
    window.set_preview(false);
    CHECK_FALSE(window.preview()->isVisibleTo(&window));
    FileBrowserWindow again(&settings.store);
    CHECK_FALSE(again.preview()->isVisibleTo(&again));
}

TEST_CASE("file browser: Open closes the tool window; adding to frames keeps it open",
          "[app][file_browser]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("file_browser_closes"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    const starbench::app::test::ScreenRoom screen(QRect(0, 0, 1366, 768));
    MainWindow main(pool, settings.settings);
    main.resize(1366, 768);
    main.show();
    FileBrowserWindow* browser_window = main.open_file_browser({}, text_of(folder));
    REQUIRE(browser_window != nullptr);
    REQUIRE(wait_until([&] { return !browser_window->reading(); }));
    starbench::app::FloatingProcessWindow* floating = main.floating_window_of(browser_window);
    REQUIRE(floating != nullptr);
    // The default size fits the room of a small screen.
    const QRect room =
        starbench::app::FloatingProcessWindow::available_room(floating->geometry(), nullptr);
    CHECK(room.contains(floating->geometry()));

    // Added to a window of frames: it stays for files of other folders.
    IntegrationWindow* integration = main.open_integration_window();
    REQUIRE(integration != nullptr);
    browser_window->set_target(QStringLiteral("integration"));
    select(*browser_window, text_of(folder / "light_1.fits"));
    CHECK(browser_window->open_button()->toolTip().contains(QStringLiteral("stays open")));
    browser_window->open_button()->click();
    QTest::qWait(20);
    CHECK(integration->frames().size() == 1);
    CHECK(main.file_browser() == browser_window);
    CHECK(floating->isVisible());

    // Opened in the workspace: the files are handed over and the browser closes.
    const QPointer<starbench::app::FloatingProcessWindow> kept(floating);
    browser_window->set_target({});
    select(*browser_window, text_of(folder / "light_2.fits"));
    browser_window->open_button()->click();
    REQUIRE(wait_until([&] { return kept == nullptr || !kept->isVisible(); }));
    REQUIRE(wait_until([&] { return !main.image_windows().empty(); }));
}

TEST_CASE("file dialogs: the setting, the sandbox, the hook and the places that ask",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_dialogs_setting"));
    // The File Browser by default, the system's dialog in a sandbox.
    REQUIRE_FALSE(file_dialogs::in_sandbox());
    CHECK(file_dialogs::chooser(&settings.store) == file_dialogs::Chooser::file_browser);
    qputenv("FLATPAK_ID", "org.example.Test");
    CHECK(file_dialogs::in_sandbox());
    CHECK(file_dialogs::chooser(&settings.store) == file_dialogs::Chooser::system_dialog);
    {
        starbench::app::AppearancePanel panel(settings.settings);
        auto* box = panel.findChild<QComboBox*>(QStringLiteral("file_chooser"));
        REQUIRE(box != nullptr);
        CHECK(box->currentIndex() == 1);
        CHECK(panel.findChild<QLabel*>(QStringLiteral("sandbox_note")) != nullptr);
        // OK without a change stores nothing, so the default follows the place.
        panel.store();
        CHECK_FALSE(settings.store.contains(QStringLiteral("files/chooser")));
    }
    qunsetenv("FLATPAK_ID");
    {
        starbench::app::AppearancePanel panel(settings.settings);
        auto* box = panel.findChild<QComboBox*>(QStringLiteral("file_chooser"));
        REQUIRE(box != nullptr);
        CHECK(box->currentIndex() == 0);
        CHECK(panel.findChild<QLabel*>(QStringLiteral("sandbox_note")) == nullptr);
        box->setCurrentIndex(1);
        panel.store();
        CHECK(file_dialogs::chooser(&settings.store) == file_dialogs::Chooser::system_dialog);
        box->setCurrentIndex(0);
        panel.store();
        CHECK(file_dialogs::chooser(&settings.store) == file_dialogs::Chooser::file_browser);
    }

    // The calls give back what the answer holds, as QFileDialog's would.
    const auto folder = settings.directory / "night";
    write_folder(folder);
    {
        FileRequests files;
        files.answer = {{text_of(folder / "light_1.fits")}, QStringLiteral("All files (*)")};
        QString selected = QStringLiteral("Images (*.fits)");
        CHECK(file_dialogs::open_files(nullptr, QStringLiteral("Open"), text_of(folder),
                                       QStringLiteral("Images (*.fits);;All files (*)"),
                                       &selected) == QStringList{text_of(folder / "light_1.fits")});
        CHECK(selected == QStringLiteral("All files (*)"));
        REQUIRE(files.requests.size() == 1);
        CHECK(files.requests.front().selected_filter == QStringLiteral("Images (*.fits)"));
        files.answer = {};
        CHECK(file_dialogs::choose_folder(nullptr, QStringLiteral("Folder"), {}).isEmpty());
        CHECK(files.requests.back().mode == file_dialogs::Mode::choose_folder);
    }

    // Integration's Add Files and Add Folder, Calibration's master.
    QThreadPool pool;
    Log log;
    {
        FileRequests files;
        IntegrationWindow integration(pool, log, &settings.store);
        files.answer = {{text_of(folder / "light_1.fits"), text_of(folder / "light_2.fits")}, {}};
        integration.findChild<QPushButton*>(QStringLiteral("add_files"))->click();
        REQUIRE(files.requests.size() == 1);
        CHECK(files.requests[0].mode == file_dialogs::Mode::open_files);
        CHECK(files.requests[0].title == QStringLiteral("Add Frames"));
        CHECK(files.requests[0].parent == &integration);
        REQUIRE(wait_until([&] { return integration.frames().size() == 2; }));
        files.answer = {{text_of(folder / "flats")}, {}};
        integration.findChild<QPushButton*>(QStringLiteral("add_folder"))->click();
        REQUIRE(files.requests.size() == 2);
        CHECK(files.requests[1].mode == file_dialogs::Mode::choose_folder);
        CHECK(files.requests[1].start == text_of(folder));
    }
    {
        FileRequests files;
        CalibrationWindow calibration(pool, log, &settings.store);
        files.answer = {{text_of(folder / "flats" / "flat_1.fits")}, {}};
        calibration.findChild<QAbstractButton*>(QStringLiteral("master_flat_choose"))->click();
        REQUIRE(files.requests.size() == 1);
        CHECK(files.requests[0].mode == file_dialogs::Mode::open_file);
        CHECK(calibration.master(starbench::app::calibration::Master::flat) ==
              text_of(folder / "flats" / "flat_1.fits"));
    }
}

TEST_CASE("file dialogs: without the hook the File Browser answers in a modal dialog",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_dialogs_modal"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    file_dialogs::set_store(&settings.store);
    const file_dialogs::Hook kept = file_dialogs::set_hook({});
    // The dialog is answered from its own event loop; should it not come, the loop is ended.
    QString title;
    QTimer answerer;
    answerer.setInterval(10);
    int ticks = 0;
    QObject::connect(&answerer, &QTimer::timeout, &answerer, [&] {
        ++ticks;
        auto* dialog = qobject_cast<FileChooserDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        if (ticks > 3000) {
            dialog->reject();
            return;
        }
        FileBrowserWindow& window = dialog->browser();
        if (window.reading() || window.folder() != text_of(folder)) {
            return;
        }
        title = dialog->windowTitle();
        const QModelIndex row = window.model().index_of(text_of(folder / "light_3.fits"));
        if (row.isValid()) {
            window.table()->setCurrentIndex(row);
            window.open_button()->click();
        }
    });
    answerer.start();
    QWidget asking;
    asking.setWindowTitle(QStringLiteral("Calibration"));
    const QString chosen =
        file_dialogs::open_file(&asking, QStringLiteral("Master Dark"), text_of(folder),
                                QStringLiteral("Images (*.fits);;All files (*)"));
    answerer.stop();
    file_dialogs::set_hook(kept);
    file_dialogs::set_store(nullptr);
    CHECK(chosen == text_of(folder / "light_3.fits"));
    CHECK(title == QStringLiteral("Master Dark – Calibration"));
}

TEST_CASE("file browser: a request for a program lists what can be run and refuses the rest",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_program"));
    const auto folder = settings.directory / "tools";
    std::filesystem::create_directories(folder / "more");
    starbench::test::write_file(folder / "tool", "#!/bin/sh\nexit 0\n");
    starbench::test::write_file(folder / "notes.txt", "not a program");
#ifndef Q_OS_WIN
    namespace fs = std::filesystem;
    fs::permissions(folder / "tool", fs::perms::owner_exec, fs::perm_options::add);
    fs::create_symlink(folder / "tool", folder / "tool_link");
    fs::create_symlink(folder / "missing", folder / "gone");
#endif
    QWidget asking;
    asking.setWindowTitle(QStringLiteral("Settings"));
    FileChooserDialog dialog(request(file_dialogs::Mode::open_program, text_of(folder)),
                             &settings.store, &asking);
    FileBrowserWindow& window = dialog.browser();
    REQUIRE(wait_until([&] { return !window.reading(); }));
    CHECK(window.mode() == FileBrowserWindow::Mode::open_file);
    CHECK(window.content() == browser::Content::programs);
    // Programs first, every file beside it; no headers, details or preview.
    REQUIRE(window.kind_box()->count() == 2);
    CHECK(window.kind_box()->itemText(0) == QStringLiteral("Programs"));
    CHECK(window.kind_box()->itemText(1) == QStringLiteral("All files"));
    CHECK(window.kind() == 0);
    CHECK_FALSE(window.details_button()->isVisibleTo(&window));
    CHECK_FALSE(window.preview_button()->isVisibleTo(&window));
    CHECK_FALSE(window.details_pane()->isVisibleTo(&window));
    CHECK_FALSE(window.grouping_box()->isVisibleTo(&window));
    CHECK_FALSE(window.filter_box(browser::Field::type)->isVisibleTo(&window));
    CHECK(window.column_shown(browser::FileBrowserModel::contents_column));
    CHECK_FALSE(window.column_shown(browser::FileBrowserModel::type_column));
#ifndef Q_OS_WIN
    CHECK(names(window.model()) ==
          QStringList{QStringLiteral("more"), QStringLiteral("tool"), QStringLiteral("tool_link")});
    const QModelIndex tool = window.model().index_of(text_of(folder / "tool"));
    CHECK(tool.siblingAtColumn(browser::FileBrowserModel::contents_column).data().toString() ==
          QStringLiteral("Program"));

    // All files shows the others, muted, and choosing one is refused with the reason.
    window.set_kind(1);
    CHECK(names(window.model()).size() == 5);
    const QModelIndex notes = window.model().index_of(text_of(folder / "notes.txt"));
    REQUIRE(notes.isValid());
    CHECK(notes.data(Qt::ForegroundRole).isValid());
    CHECK(notes.data(Qt::ToolTipRole).toString().contains(QStringLiteral("not marked")));
    select(window, text_of(folder / "notes.txt"));
    window.open_button()->click();
    CHECK(dialog.result() != QDialog::Accepted);
    CHECK(window.notice()->text().contains(QStringLiteral("“notes.txt” cannot be chosen")));
    CHECK(window.notice()->text().contains(QStringLiteral("not marked as executable")));
    select(window, text_of(folder / "gone"));
    window.open_button()->click();
    CHECK(dialog.result() != QDialog::Accepted);
    CHECK(window.notice()->text().contains(QStringLiteral("not there")));

    // A link to a program is one; the link is what is chosen.
    select(window, text_of(folder / "tool_link"));
    QTest::keyClick(window.table(), Qt::Key_Return);
    CHECK(dialog.result() == QDialog::Accepted);
    CHECK(dialog.answer().paths == QStringList{text_of(folder / "tool_link")});
#endif
    // No header was read of any file.
    for (const browser::FileEntry& entry : window.model().entries()) {
        CHECK_FALSE(entry.header.has_value());
    }
}

TEST_CASE("file browser: a request for files that are no images says what they hold",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_chooser_other_files"));
    const auto folder = settings.directory / "files";
    write_folder(folder);
    starbench::preprocessing::Arrangement arrangement;
    arrangement.frames = {{"/data/a.fits", {}, {}}, {"/data/b.fits", {}, {}}};
    starbench::test::write_file(folder / "night.json",
                                starbench::preprocessing::arrangement_json(arrangement));
    starbench::test::write_file(folder / "record.json",
                                R"({"format": "starbench-registration", "frames": [{}, {}, {}]})");
    starbench::test::write_file(folder / "other.json", "{\"a\": 1}");
    const starbench::Process& crop = starbench::app::test::process("crop");
    const std::vector<starbench::app::ProcessIcon> icons{
        {&crop, crop.default_parameters(), QStringLiteral("Trim"), QPoint(0, 0)},
        {&crop, crop.default_parameters(), QStringLiteral("Trim again"), QPoint(0, 60)}};
    const QByteArray icon_text = starbench::app::write_process_icons(icons);
    starbench::test::write_file(
        folder / "kept.sbicons",
        std::string_view(icon_text.constData(), static_cast<std::size_t>(icon_text.size())));

    // What the kinds of a request make of it.
    CHECK(browser::content_of({}) == browser::Content::images);
    CHECK(browser::content_of(browser::kinds_of_filter(QStringLiteral(
              "Images (*.fits *.xisf);;All files (*)"))) == browser::Content::images);
    CHECK(browser::content_of(browser::kinds_of_filter(QStringLiteral(
              "Images and texts (*.fits *.txt);;All files (*)"))) == browser::Content::images);
    CHECK(browser::content_of(browser::kinds_of_filter(QStringLiteral(
              "Curves (*.csv *.txt *.dat *.tsv);;All Files (*)"))) == browser::Content::files);
    CHECK(browser::describe_file(text_of(folder / "night.json")) ==
          QStringLiteral("Preprocessing arrangement · 2 frame(s)"));
    CHECK(browser::describe_file(text_of(folder / "record.json")) ==
          QStringLiteral("Registration record · 3 frame(s)"));
    CHECK(browser::describe_file(text_of(folder / "other.json")).isEmpty());
    CHECK(browser::describe_file(text_of(folder / "kept.sbicons")) == QStringLiteral("Crop"));
    CHECK(browser::describe_file(text_of(folder / "stars.csv")).isEmpty());

    QWidget asking;
    SECTION("an arrangement to load") {
        FileChooserDialog dialog(request(file_dialogs::Mode::open_file, text_of(folder),
                                         QStringLiteral("Arrangements (*.json);;All files (*)")),
                                 &settings.store, &asking);
        FileBrowserWindow& window = dialog.browser();
        CHECK(window.content() == browser::Content::files);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(names(window.model()) ==
              QStringList{QStringLiteral("flats"), QStringLiteral("night.json"),
                          QStringLiteral("other.json"), QStringLiteral("record.json")});
        // Name, what it holds, size and date; nothing of headers, no details and no preview.
        CHECK(window.column_shown(browser::FileBrowserModel::contents_column));
        CHECK(window.column_shown(browser::FileBrowserModel::file_size_column));
        CHECK(window.column_shown(browser::FileBrowserModel::modified_column));
        CHECK_FALSE(window.column_shown(browser::FileBrowserModel::type_column));
        CHECK_FALSE(window.column_shown(browser::FileBrowserModel::filter_column));
        CHECK_FALSE(window.details_pane()->isVisibleTo(&window));
        CHECK_FALSE(window.preview_button()->isVisibleTo(&window));
        CHECK_FALSE(window.filter_box(browser::Field::exposure)->isVisibleTo(&window));
        const auto holds = [&](const char* name) {
            return window.model()
                .index_of(text_of(folder / name))
                .siblingAtColumn(browser::FileBrowserModel::contents_column)
                .data()
                .toString();
        };
        CHECK(holds("night.json") == QStringLiteral("Preprocessing arrangement · 2 frame(s)"));
        CHECK(holds("record.json") == QStringLiteral("Registration record · 3 frame(s)"));
        CHECK(holds("other.json").isEmpty());
        // Under All files the images are listed without their headers being read.
        window.set_kind(1);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        const QModelIndex light = window.model().index_of(text_of(folder / "light_1.fits"));
        REQUIRE(light.isValid());
        CHECK_FALSE(window.model().entry(light)->header.has_value());
        window.set_kind(0);
        select(window, text_of(folder / "night.json"));
        window.open_button()->click();
        CHECK(dialog.result() == QDialog::Accepted);
        CHECK(dialog.answer().paths == QStringList{text_of(folder / "night.json")});
    }

    SECTION("process icons to load") {
        FileChooserDialog dialog(request(file_dialogs::Mode::open_files, text_of(folder),
                                         QStringLiteral("Process icons (*.sbicons)")),
                                 &settings.store, &asking);
        FileBrowserWindow& window = dialog.browser();
        REQUIRE(wait_until([&] { return !window.reading(); }));
        const QModelIndex kept = window.model().index_of(text_of(folder / "kept.sbicons"));
        REQUIRE(kept.isValid());
        CHECK(kept.siblingAtColumn(browser::FileBrowserModel::contents_column).data().toString() ==
              QStringLiteral("Crop"));
    }

    SECTION("a table to save") {
        FileChooserDialog dialog(request(file_dialogs::Mode::save_file,
                                         text_of(folder / "measured.csv"),
                                         QStringLiteral("CSV files (*.csv)")),
                                 &settings.store, &asking);
        FileBrowserWindow& window = dialog.browser();
        CHECK(window.content() == browser::Content::files);
        REQUIRE(wait_until([&] { return !window.reading(); }));
        CHECK(names(window.model()) ==
              QStringList{QStringLiteral("flats"), QStringLiteral("stars.csv")});
        // Nothing that a CSV file holds is told: no column for it.
        CHECK_FALSE(window.column_shown(browser::FileBrowserModel::contents_column));
        CHECK(window.file_name_field()->text() == QStringLiteral("measured.csv"));
        window.open_button()->click();
        REQUIRE(wait_until([&] { return !window.checking(); }));
        CHECK(dialog.result() == QDialog::Accepted);
        CHECK(dialog.answer().paths == QStringList{text_of(folder / "measured.csv")});
    }
}

namespace {

/// While it lives, answers the File Browser's dialog when it opens: calls answer with it once
/// the folder is listed and the dialog active, and, should the dialog wait too long, rejects it.
class ChooserAnswerer {
  public:
    explicit ChooserAnswerer(std::function<void(FileChooserDialog&)> answer)
        : answer_(std::move(answer)) {
        timer_.setInterval(10);
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
            auto* dialog = qobject_cast<FileChooserDialog*>(QApplication::activeModalWidget());
            if (dialog == nullptr || answered_) {
                return;
            }
            if (++ticks_ > 3000) {
                dialog->reject();
                return;
            }
            // Listed, and in front once the window system made it so (or after a while).
            if (dialog->browser().reading() ||
                (QApplication::activeWindow() != dialog && ticks_ < 500)) {
                return;
            }
            answered_ = true;
            answer_(*dialog);
        });
        timer_.start();
    }

    [[nodiscard]] bool answered() const noexcept { return answered_; }

  private:
    std::function<void(FileChooserDialog&)> answer_;
    QTimer timer_;
    int ticks_ = 0;
    bool answered_ = false;
};

/// No hook: the File Browser answers, in its dialog, with the settings of the test.
struct WithoutHook {
    explicit WithoutHook(QSettings& store) : kept(file_dialogs::set_hook({})) {
        file_dialogs::set_store(&store);
    }
    ~WithoutHook() {
        file_dialogs::set_hook(kept);
        file_dialogs::set_store(nullptr);
    }
    WithoutHook(const WithoutHook&) = delete;
    WithoutHook& operator=(const WithoutHook&) = delete;
    WithoutHook(WithoutHook&&) = delete;
    WithoutHook& operator=(WithoutHook&&) = delete;

    file_dialogs::Hook kept;
};

} // namespace

TEST_CASE("file dialogs: native XISF compression choices retain the sample format",
          "[app][file_dialogs]") {
    TestSettings settings(QStringLiteral("native_compress"));
    const WithoutHook without(settings.store);
    file_dialogs::set_chooser(settings.store, file_dialogs::Chooser::system_dialog);
    FileRequests files;
    const auto filter = QStringLiteral("FITS (*.fits);;XISF 16 (*.xisf);;Project (*.xisf)");
    QString selected = QStringLiteral("XISF 16 (*.xisf)");
    bool compress = true;
    bool checksums = true;
    const auto choose = [&] {
        return file_dialogs::save_file(nullptr, {}, {}, filter, &selected, false, &compress,
                                       &checksums);
    };
    CHECK(choose().isEmpty());
    REQUIRE(files.requests.size() == 1);
    const auto formats = file_dialogs::filter_parts(files.requests.back().filter);
    REQUIRE(formats.size() == 5);
    CHECK(files.requests.back().selected_filter == formats.at(2));
    files.answer = {{QStringLiteral("work.xisf")}, formats.at(4)};
    CHECK_FALSE(choose().isEmpty());
    CHECK(selected == QStringLiteral("Project (*.xisf)"));
    CHECK(compress);
    files.answer.selected_filter = formats.at(1);
    CHECK_FALSE(choose().isEmpty());
    CHECK(selected == QStringLiteral("XISF 16 (*.xisf)"));
    CHECK_FALSE(compress);
    // The system's dialog does not ask for checksums: the image keeps its setting.
    CHECK_FALSE(files.requests.back().checksum_xisf);
    CHECK(checksums);
}

TEST_CASE("file dialogs: a request from a modal dialog stands over it and gives the focus back",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_dialogs_from_modal"));
    const auto folder = settings.directory / "history_here";
    std::filesystem::create_directories(folder);
    const WithoutHook without(settings.store);

    starbench::app::SettingsDialog dialog(settings.settings);
    dialog.open();
    activate(dialog);
    auto* use = dialog.findChild<QCheckBox*>(QStringLiteral("use_history_folder"));
    auto* field = dialog.findChild<QLineEdit*>(QStringLiteral("history_folder"));
    auto* choose = dialog.findChild<QPushButton*>(QStringLiteral("choose_history_folder"));
    REQUIRE(use != nullptr);
    REQUIRE(field != nullptr);
    REQUIRE(choose != nullptr);
    use->setChecked(true);
    field->setText(QDir::toNativeSeparators(text_of(folder)));
    choose->setFocus();
    QWidget* parent_window = nullptr;
    bool modal = false;
    bool active = false;
    const ChooserAnswerer answerer([&](FileChooserDialog& chooser) {
        parent_window =
            chooser.parentWidget() != nullptr ? chooser.parentWidget()->window() : nullptr;
        modal = chooser.isModal();
        active = QApplication::activeWindow() == &chooser;
        CHECK(chooser.browser().mode() == FileBrowserWindow::Mode::choose_folder);
        CHECK(chooser.browser().folder() == text_of(folder));
        chooser.browser().open_button()->click();
    });
    choose->click();
    CHECK(answerer.answered());
    CHECK(parent_window == &dialog);
    CHECK(modal);
    CHECK(active);
    CHECK(field->text() == QDir::toNativeSeparators(text_of(folder)));
    // The dialog that asked is in front again, with the focus where it was.
    REQUIRE(wait_until([&] { return QApplication::activeWindow() == &dialog; }));
    CHECK(QApplication::focusWidget() == choose);
    CHECK(dialog.isVisible());
    dialog.reject();
}

TEST_CASE("file dialogs: the window that asked closes or goes while the chooser is open",
          "[app][file_browser][file_dialogs]") {
    TestSettings settings(QStringLiteral("file_dialogs_asker_gone"));
    const auto folder = settings.directory / "night";
    write_folder(folder);
    const WithoutHook without(settings.store);
    QThreadPool pool;
    Log log;

    SECTION("closed: the request is cancelled, then the dialog closes") {
        QWidget owner;
        auto* master = new starbench::app::MakeMasterDialog(
            starbench::app::calibration::Master::dark, pool, log, {}, text_of(folder), &owner);
        master->setAttribute(Qt::WA_DeleteOnClose);
        const QPointer<starbench::app::MakeMasterDialog> kept(master);
        master->open();
        activate(*master);
        const ChooserAnswerer answerer([&](FileChooserDialog&) { master->close(); });
        auto* add = master->findChild<QPushButton*>(QStringLiteral("add_files"));
        REQUIRE(add != nullptr);
        add->click();
        CHECK(answerer.answered());
        // The caller had its empty answer in a window still there; the window goes after.
        REQUIRE(kept != nullptr);
        CHECK(kept->frames().isEmpty());
        REQUIRE(wait_until([&] { return kept == nullptr; }));
    }

    SECTION("deleted: the request ends without an answer") {
        auto* asking = new QDialog;
        asking->setWindowTitle(QStringLiteral("Asking"));
        asking->show();
        const QPointer<QDialog> kept(asking);
        const ChooserAnswerer answerer([&](FileChooserDialog&) { delete asking; });
        const QStringList chosen =
            file_dialogs::open_files(asking, QStringLiteral("Add Frames"), text_of(folder),
                                     QStringLiteral("Images (*.fits);;All files (*)"));
        CHECK(answerer.answered());
        CHECK(kept == nullptr);
        CHECK(chosen.isEmpty());
    }
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        CHECK(qobject_cast<FileChooserDialog*>(widget) == nullptr);
    }
}

TEST_CASE("file dialogs: only file_dialogs.cpp uses the system's file dialog",
          "[app][file_dialogs]") {
    // Every request for files goes through file_dialogs.h, so that the setting of Edit ›
    // Settings › Appearance › Files holds everywhere. A use is the name outside a comment.
    const std::filesystem::path sources =
        std::filesystem::path(STARBENCH_SOURCE_ROOT) / "app" / "src";
    REQUIRE(std::filesystem::is_directory(sources));
    std::size_t files = 0;
    QStringList uses;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(sources)) {
        const std::string extension = entry.path().extension().string();
        if (extension != ".cpp" && extension != ".h") {
            continue;
        }
        ++files;
        if (entry.path().filename() == "file_dialogs.cpp") {
            continue;
        }
        std::ifstream file(entry.path());
        std::string line;
        int number = 0;
        while (std::getline(file, line)) {
            ++number;
            const std::string code = line.substr(0, line.find("//"));
            if (code.find("QFileDialog") != std::string::npos) {
                uses << QStringLiteral("%1:%2").arg(
                    QString::fromStdString(entry.path().filename().string()),
                    QString::number(number));
            }
        }
    }
    CHECK(files > 100);
    CAPTURE(uses.join(QStringLiteral(", ")).toStdString());
    CHECK(uses.isEmpty());
}
