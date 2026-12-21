// SPDX-License-Identifier: GPL-3.0-or-later

// The process window of Image Header: the table of the header in the place of the settings, its
// edits in place, adding, removing and moving records, Apply as one step of the history, the
// table following the active image and its history, an icon of the edits applied to another
// image, the rule of the astrometric solution, and a header of many thousands of records. The
// headers are made up; no image holds real stars or coordinates.

#include "app_test_support.h"
#include "file_io.h"
#include "floating_process_window.h"
#include "header_editor.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/header_keywords.h>
#include <starbench/image_io.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAbstractItemModel>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QEvent>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTableView>
#include <QThreadPool>
#include <QToolButton>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ImageMetadata;
using starbench::app::HeaderEditor;
using starbench::app::HeaderRow;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessIcon;
using starbench::app::ProcessWindow;
using starbench::app::test::process;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

std::vector<HeaderKeyword> sample_keywords() {
    return {{"OBJECT", std::string("Field 1"), "made up"},
            {"EXPTIME", 120.0, "[s]"},
            {"GAIN", std::int64_t{100}, ""},
            {"HISTORY", {}, "first step"},
            {"HISTORY", {}, "second step"}};
}

struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_image_header_") + name)),
          settings(QStringLiteral("image-header-") + QString::fromLatin1(name)) {
        window = std::make_unique<MainWindow>(pool, settings.settings);
        window->set_confirm_discard(false);
        window->resize(1366, 768);
        window->show();
    }

    ~Fixture() {
        window->close();
        window.reset();
        pool.waitForDone();
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    ImageWindow& open(const char* file, std::vector<HeaderKeyword> keywords, std::size_t width = 40,
                      std::size_t height = 30) {
        Image image = starbench::app::test::linear_image(width, height, 3);
        image.metadata().keywords = std::move(keywords);
        const std::filesystem::path path = directory / file;
        starbench::save_image(image, path);
        const auto before = window->image_windows().size();
        window->open_files({QString::fromStdString(path.string())});
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
        REQUIRE(window->image_windows().size() == before + 1);
        return *window->image_windows().back();
    }

    ProcessWindow& header_window() {
        ProcessWindow* opened = window->open_process_window(process("image_header"));
        REQUIRE(opened != nullptr);
        REQUIRE(opened->header_editor() != nullptr);
        return *opened;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

/// The row of the header editor that shows the n-th record (from 0) of the name.
std::size_t row_of(const HeaderEditor& editor, const std::string& name, std::size_t n = 0) {
    for (std::size_t row = 0; row < editor.rows().size(); ++row) {
        const HeaderRow& each = editor.rows()[row];
        if (each.kind == HeaderRow::Kind::record && each.keyword.name == name) {
            if (n == 0) {
                return row;
            }
            --n;
        }
    }
    FAIL("no record " << name);
    return 0;
}

std::vector<std::string> record_names(const HeaderEditor& editor) {
    std::vector<std::string> names;
    for (const HeaderRow& row : editor.rows()) {
        if (row.kind == HeaderRow::Kind::record) {
            names.push_back(row.keyword.name);
        }
    }
    return names;
}

QString edits_text(const ProcessWindow& window) {
    return QString::fromStdString(window.form().parameters().text("edits"));
}

/// Applies the window and waits for its step.
void apply(ProcessWindow& window, ImageSession& session) {
    const std::size_t steps = session.document().history().size();
    REQUIRE(window.apply());
    REQUIRE(wait_until(
        [&] { return !session.busy() && session.document().history().size() == steps + 1; }));
}

} // namespace

TEST_CASE("image header window: resized in both directions, it keeps the size it is given",
          "[app][image_header]") {
    Fixture fixture("size");
    fixture.open("first.fits", sample_keywords());
    ProcessWindow& window = fixture.header_window();
    CHECK(window.keeps_size());
    starbench::app::FloatingProcessWindow* floating = fixture.window->floating_window_of(&window);
    REQUIRE(floating != nullptr);
    CHECK(floating->resizable());
    CHECK(floating->keeps_size());
    const auto settle = [] {
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        }
    };
    settle();
    const QSize least = floating->minimumSizeHint();
    // Higher and wider: the table takes the room (within the workspace that holds the window).
    const int table = window.header_editor()->height();
    QRect frame(floating->frame().topLeft(), least + QSize(180, 120));
    floating->set_frame(frame);
    settle();
    // What follows the contents in another process window leaves this one alone.
    emit window.size_hint_changed();
    floating->fit_to_contents();
    settle();
    CHECK(floating->size() == frame.size());
    CHECK(window.header_editor()->height() > table);
    // Lower and narrower again, down to what the contents need.
    frame.setSize(least + QSize(20, 30));
    floating->set_frame(frame);
    emit window.size_hint_changed();
    settle();
    CHECK(floating->size() == frame.size());
    // Never less than they need.
    floating->resize(least - QSize(40, 40));
    floating->fit_to_contents();
    settle();
    CHECK(floating->width() >= least.width());
    CHECK(floating->height() >= least.height());

    // Closed and opened again, it has the size it was given.
    floating->set_frame(QRect(floating->frame().topLeft(), least + QSize(90, 120)));
    settle();
    const QSize given = floating->size();
    floating->close();
    settle();
    ProcessWindow& again = fixture.header_window();
    starbench::app::FloatingProcessWindow* reopened = fixture.window->floating_window_of(&again);
    REQUIRE(reopened != nullptr);
    settle();
    CHECK(reopened->size() == given);
}

TEST_CASE("image header window: the table in the place of the settings, following the image",
          "[app][image_header]") {
    Fixture fixture("follow");
    ImageWindow& first = fixture.open("first.fits", sample_keywords());
    ProcessWindow& window = fixture.header_window();
    HeaderEditor& editor = *window.header_editor();

    // No settings, no preview: the table, and its two tabs.
    CHECK(window.form().isHidden());
    CHECK(window.preview_box()->isHidden());
    CHECK(window.resizable());
    REQUIRE(editor.tabs()->count() == 2);
    CHECK(editor.tabs()->tabText(0) == QStringLiteral("Keywords"));
    CHECK(editor.tabs()->tabText(1) == QStringLiteral("Properties"));

    // The writer's records first, not editable; then the header in its order.
    REQUIRE(editor.has_header());
    REQUIRE(editor.rows().size() >= 5);
    CHECK(editor.rows().front().kind == HeaderRow::Kind::written);
    CHECK(editor.rows().front().keyword.name == "SIMPLE");
    QAbstractItemModel* model = editor.table()->model();
    CHECK_FALSE(model->flags(model->index(0, HeaderEditor::value_column)) & Qt::ItemIsEditable);
    CHECK(model->index(0, HeaderEditor::status_column)
              .data()
              .toString()
              .contains(QStringLiteral("written by the file writer")));
    CHECK_FALSE(editor.edit_cell(0, HeaderEditor::value_column, QStringLiteral("F")));
    CHECK(record_names(editor) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "HISTORY", "HISTORY"});
    const std::size_t exposure = row_of(editor, "EXPTIME");
    // Who reads a keyword.
    CHECK(model->index(static_cast<int>(exposure), HeaderEditor::status_column)
              .data()
              .toString()
              .contains(QStringLiteral("read by")));
    CHECK(model->index(static_cast<int>(row_of(editor, "OBJECT")), HeaderEditor::value_column)
              .data()
              .toString() == QStringLiteral("'Field 1'"));
    // The properties of the image.
    QAbstractItemModel* properties = editor.properties_table()->model();
    REQUIRE(properties->rowCount() > 0);
    CHECK(properties->index(0, 0).data().toString() == QStringLiteral("Image:Width"));
    CHECK(properties->index(0, 3).data().toString() == QStringLiteral("40"));

    // Another image: its header.
    std::vector<HeaderKeyword> other_keywords{{"FILTER", std::string("L"), ""}};
    ImageWindow& second = fixture.open("second.fits", other_keywords);
    CHECK(window.target() == &second.session());
    CHECK(record_names(editor) == std::vector<std::string>{"FILTER"});
    fixture.window->activate(&first);
    CHECK(record_names(editor).size() == 5);
    // Viewing is no step, and without a change there is nothing to apply.
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK_FALSE(window.apply());
    CHECK(window.message_label()->text().contains(QStringLiteral("no change")));
    CHECK(first.session().document().history().empty());
    CHECK(second.session().document().history().empty());
}

TEST_CASE("image header window: edits in place, added, removed and moved records, Apply",
          "[app][image_header]") {
    Fixture fixture("edit");
    ImageWindow& image = fixture.open("edit.fits", sample_keywords());
    ImageSession& session = image.session();
    ProcessWindow& window = fixture.header_window();
    HeaderEditor& editor = *window.header_editor();
    QSignalSpy changed(&editor, &HeaderEditor::edits_changed);

    // A value, then the comment of the same record: one edit.
    CHECK(editor.edit_cell(row_of(editor, "OBJECT"), HeaderEditor::value_column,
                           QStringLiteral("Field 2")));
    CHECK(editor.edit_cell(row_of(editor, "OBJECT"), HeaderEditor::comment_column,
                           QStringLiteral("still made up")));
    CHECK(changed.count() == 2);
    REQUIRE(editor.edits().size() == 1);
    CHECK(edits_text(window) == QStringLiteral("set OBJECT = 'Field 2' / still made up\n"));
    const std::size_t object = row_of(editor, "OBJECT");
    CHECK(editor.rows()[object].origin.changed);
    CHECK(editor.table()
              ->model()
              ->index(static_cast<int>(object), HeaderEditor::status_column)
              .data()
              .toString()
              .contains(QStringLiteral("changed")));
    // A number is a number; other text is text.
    CHECK(editor.edit_cell(row_of(editor, "GAIN"), HeaderEditor::value_column,
                           QStringLiteral("200")));
    CHECK(editor.rows()[row_of(editor, "GAIN")].keyword.value ==
          starbench::HeaderValue{std::int64_t{200}});

    // Added after the chosen record, renamed and given a value: one edit.
    REQUIRE(editor.add_record(QString(), row_of(editor, "EXPTIME")));
    const std::size_t count = editor.edits().size();
    REQUIRE(editor.edit_cell(row_of(editor, "NEWKEY"), HeaderEditor::name_column,
                             QStringLiteral("filter")));
    REQUIRE(editor.edit_cell(row_of(editor, "FILTER"), HeaderEditor::value_column,
                             QStringLiteral("'Ha'")));
    CHECK(editor.edits().size() == count);
    CHECK(record_names(editor) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "FILTER", "GAIN", "HISTORY", "HISTORY"});
    CHECK_FALSE(editor.rows()[row_of(editor, "FILTER")].origin.source);

    // A HISTORY record added, then removed again: no edit left of it.
    REQUIRE(editor.add_record(QStringLiteral("HISTORY")));
    REQUIRE(editor.remove_rows({row_of(editor, "HISTORY", 2)}));
    CHECK(editor.edits().size() == count);

    // Removed: shown struck in its place until applied.
    REQUIRE(editor.remove_rows({row_of(editor, "HISTORY", 0)}));
    std::size_t removed = 0;
    for (const HeaderRow& row : editor.rows()) {
        removed += row.kind == HeaderRow::Kind::removed ? 1 : 0;
    }
    CHECK(removed == 1);
    CHECK(record_names(editor) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "FILTER", "GAIN", "HISTORY"});

    // Moved up by one.
    editor.select_row(row_of(editor, "GAIN"));
    CHECK(editor.up_button()->isEnabled());
    REQUIRE(editor.move_row(row_of(editor, "GAIN"), -1));
    CHECK(record_names(editor) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "FILTER", "HISTORY"});

    // Refused by the rules, with the reason; the edits stay.
    QSignalSpy refused(&editor, &HeaderEditor::refused);
    const std::size_t before = editor.edits().size();
    CHECK_FALSE(editor.edit_cell(row_of(editor, "OBJECT"), HeaderEditor::value_column,
                                 QString(80, QLatin1Char('x'))));
    REQUIRE(refused.count() == 1);
    CHECK(refused.front().front().toString().contains(QStringLiteral("68")));
    CHECK(window.message_label()->text().contains(QStringLiteral("68")));
    CHECK_FALSE(editor.edit_cell(row_of(editor, "EXPTIME"), HeaderEditor::name_column,
                                 QStringLiteral("NAXIS1")));
    CHECK(editor.edits().size() == before);

    // A sorted or searched table shows no order to move in.
    editor.table()->sortByColumn(HeaderEditor::name_column, Qt::AscendingOrder);
    CHECK_FALSE(editor.in_file_order());
    CHECK_FALSE(editor.move_row(row_of(editor, "GAIN"), -1));
    editor.table()->sortByColumn(HeaderEditor::number_column, Qt::AscendingOrder);
    CHECK(editor.in_file_order());
    editor.filter_field()->setText(QStringLiteral("gain"));
    CHECK(editor.table()->model()->rowCount() == 1);
    CHECK_FALSE(editor.in_file_order());
    editor.filter_field()->clear();

    // Copied as the lines of a header.
    const QString copied = editor.rows_text({row_of(editor, "OBJECT"), row_of(editor, "HISTORY")});
    CHECK(copied == QStringLiteral("OBJECT  = 'Field 2' / still made up\nHISTORY second step"));

    // Apply: one step of the history, the pixels as they were; the edits are cleared.
    const auto pixels = session.image();
    REQUIRE(window.problem_label()->isHidden());
    apply(window, session);
    const starbench::HistoryStep& step = session.document().history().back();
    CHECK(step.kind == starbench::StepKind::set_metadata);
    CHECK(step.description.starts_with("Image Header ("));
    CHECK(session.image() == pixels);
    std::vector<std::string> names;
    for (const HeaderKeyword& keyword : session.document().metadata().keywords) {
        names.push_back(keyword.name);
    }
    CHECK(names == std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "FILTER", "HISTORY"});
    CHECK(editor.edits().empty());
    CHECK(edits_text(window).isEmpty());
    CHECK(record_names(editor) == names);
    for (const HeaderRow& row : editor.rows()) {
        CHECK(row.kind != HeaderRow::Kind::removed);
    }
    CHECK(window.message_label()->text().contains(QStringLiteral("changed the header")));

    // Saved, the file holds the edited header.
    for (const auto format : {starbench::FileFormat::fits, starbench::FileFormat::xisf}) {
        const std::filesystem::path path =
            fixture.directory /
            (format == starbench::FileFormat::fits ? "saved.fits" : "saved.xisf");
        starbench::SaveOptions options;
        options.format = format;
        QObject owner;
        REQUIRE(
            session.save_as(&owner, QString::fromStdString(path.string()), options, std::nullopt));
        REQUIRE(wait_until([&] { return !session.busy() && std::filesystem::exists(path); }));
        CHECK(starbench::load_image(path).metadata().keywords ==
              session.document().metadata().keywords);
    }

    // Undo: the table shows the header as it was.
    REQUIRE(session.undo(nullptr));
    REQUIRE(wait_until([&] { return !session.busy(); }));
    CHECK(record_names(editor) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "HISTORY", "HISTORY"});
}

// DATE, the time a file was written, is the writer's own record: the header of an image does not
// hold it, and its row shows what the file of the image says now.
TEST_CASE("image header window: DATE shows when the file of the image was written",
          "[app][image_header]") {
    Fixture fixture("written");
    ImageWindow& first = fixture.open("first.fits", sample_keywords());
    ImageSession& session = first.session();
    ProcessWindow& window = fixture.header_window();
    HeaderEditor& editor = *window.header_editor();
    const auto date_row = [&] {
        for (std::size_t row = 0; row < editor.rows().size(); ++row) {
            const HeaderRow& each = editor.rows()[row];
            if (each.kind == HeaderRow::Kind::written && each.keyword.name == "DATE") {
                return row;
            }
        }
        FAIL("no row DATE among the writer's records");
        return std::size_t{0};
    };
    const auto shown = [&] { return editor.rows()[date_row()].keyword.value; };
    QAbstractItemModel* model = editor.table()->model();

    // The FITS file as the test wrote it: its DATE, in UTC.
    const std::string fits = starbench::inspect_image(fixture.directory / "first.fits").written;
    REQUIRE(fits.size() == 19);
    CHECK(session.file_written().toStdString() == fits);
    CHECK(shown() == starbench::HeaderValue{fits});
    const int row = static_cast<int>(date_row());
    CHECK(model->index(row, HeaderEditor::value_column).data().toString().toStdString() ==
          "'" + fits + "'");
    CHECK(model->index(row, HeaderEditor::value_column)
              .data(Qt::ToolTipRole)
              .toString()
              .contains(QStringLiteral("the next save sets it anew")));
    CHECK_FALSE(model->flags(model->index(row, HeaderEditor::value_column)) & Qt::ItemIsEditable);
    CHECK_FALSE(editor.edit_cell(date_row(), HeaderEditor::value_column,
                                 QStringLiteral("'2001-02-03T04:05:06'")));
    // The header of the image does not hold it.
    CHECK(record_names(editor) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "HISTORY", "HISTORY"});

    // Saved to another file, the row says what that file says: an XISF file its
    // XISF:CreationTime, a TIFF file nothing, as for an image that has no file.
    const auto save = [&](const char* name, starbench::FileFormat format) {
        const std::filesystem::path path = fixture.directory / name;
        starbench::SaveOptions options;
        options.format = format;
        QObject owner;
        REQUIRE(
            session.save_as(&owner, QString::fromStdString(path.string()), options, std::nullopt));
        REQUIRE(wait_until([&] { return !session.busy() && std::filesystem::exists(path); }));
        REQUIRE(session.file_path() == QString::fromStdString(path.string()));
        REQUIRE(session.saved_digest().has_value());
        CHECK(session.saved_identity() == starbench::app::file_identity(path));
        return starbench::inspect_image(path).written;
    };
    if (starbench::format_available(starbench::FileFormat::xisf)) {
        const std::string xisf = save("saved.xisf", starbench::FileFormat::xisf);
        REQUIRE_FALSE(xisf.empty());
        CHECK(session.file_written().toStdString() == xisf);
        CHECK(shown() == starbench::HeaderValue{xisf});
    }

    if (starbench::format_available(starbench::FileFormat::tiff)) {
        CHECK(save("saved.tif", starbench::FileFormat::tiff).empty());
        CHECK(session.file_written().isEmpty());
        CHECK(shown() == starbench::HeaderValue{});
        CHECK(model->index(static_cast<int>(date_row()), HeaderEditor::value_column)
                  .data(Qt::ToolTipRole)
                  .toString()
                  .contains(QStringLiteral("as the FITS writer will write it")));
    }

    const std::string again = save("again.fits", starbench::FileFormat::fits);
    REQUIRE(again.size() == 19);
    CHECK(again >= fits);
    CHECK(shown() == starbench::HeaderValue{again});
}

TEST_CASE("image header window: an icon keeps the edits and applies them to another image",
          "[app][image_header][process_icons]") {
    Fixture fixture("icon");
    ImageWindow& first = fixture.open("first.fits", sample_keywords());
    ProcessWindow& window = fixture.header_window();
    HeaderEditor& editor = *window.header_editor();
    REQUIRE(editor.add_record(QString()));
    REQUIRE(editor.edit_cell(row_of(editor, "NEWKEY"), HeaderEditor::name_column,
                             QStringLiteral("TELESCOP")));
    REQUIRE(editor.edit_cell(row_of(editor, "TELESCOP"), HeaderEditor::value_column,
                             QStringLiteral("Test scope")));
    REQUIRE(editor.remove_rows({row_of(editor, "HISTORY", 1)}));

    window.keep_button()->click();
    auto& icons = fixture.window->process_icons().icons();
    REQUIRE(icons.size() == 1);
    const ProcessIcon icon = icons.entries().front().icon;
    CHECK(icon.parameters.text("edits") == "add TELESCOP = 'Test scope'\nremove HISTORY#2\n");
    // The icon holds the edits, not a header: nothing of the first image's header is in it.
    CHECK(icon.parameters.text("edits").find("Field 1") == std::string::npos);
    CHECK(first.session().document().history().empty());

    // Applied to a second image with its own header.
    std::vector<HeaderKeyword> keywords{
        {"EXPTIME", 30.0, ""}, {"HISTORY", {}, "a"}, {"HISTORY", {}, "b"}, {"HISTORY", {}, "c"}};
    ImageWindow& second = fixture.open("second.fits", keywords);
    ImageSession& session = second.session();
    REQUIRE(fixture.window->process_icons().apply(session, {icon}));
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history().size() == 1; }));
    std::vector<std::string> texts;
    for (const HeaderKeyword& keyword : session.document().metadata().keywords) {
        texts.push_back(keyword.name == "HISTORY" ? keyword.comment : keyword.name);
    }
    CHECK(texts == std::vector<std::string>{"EXPTIME", "a", "c", "TELESCOP"});
    CHECK(first.session().document().history().empty());

    // Reset clears the edits; an icon opened in the window shows them again.
    window.reset_button()->click();
    CHECK(editor.edits().empty());
    window.form().set_parameters(icon.parameters);
    CHECK(editor.edits().size() == 2);
}

TEST_CASE("image header window: a solution is removed whole or kept",
          "[app][image_header][astrometry]") {
    ImageMetadata solved;
    starbench::WorldCoordinates solution;
    solution.reference = {123.25, 45.5};
    solution.reference_pixel = {20.5, 15.5};
    solution.matrix = {-2.5e-4, 1.0e-6, 1.2e-6, 2.5e-4};
    starbench::write_world_coordinates(solved, solution);
    REQUIRE(starbench::read_world_coordinates(solved).solution);
    Fixture fixture("solution");
    ImageWindow& image = fixture.open("solved.fits", solved.keywords);
    ProcessWindow& window = fixture.header_window();
    HeaderEditor& editor = *window.header_editor();

    // A change of one keyword of the solution is kept, but cannot be applied.
    REQUIRE(editor.remove_rows({row_of(editor, "CRVAL1")}));
    REQUIRE(editor.problem());
    CHECK(editor.problem()->contains(QStringLiteral("astrometric solution")));
    CHECK_FALSE(window.problem_label()->isHidden());
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK_FALSE(window.apply());
    // All of them removed: the solution goes, and that can be applied.
    std::vector<std::size_t> rows;
    for (std::size_t row = 0; row < editor.rows().size(); ++row) {
        if (editor.rows()[row].kind == HeaderRow::Kind::record) {
            rows.push_back(row);
        }
    }
    REQUIRE(editor.remove_rows(rows));
    CHECK_FALSE(editor.problem());
    CHECK(window.apply_button()->isEnabled());
    apply(window, image.session());
    CHECK_FALSE(starbench::read_world_coordinates(image.session().document().metadata()).solution);
}

TEST_CASE("image header window: a header of many records reads only the rows in sight",
          "[app][image_header][performance]") {
    std::vector<HeaderKeyword> keywords{{"OBJECT", std::string("Field 1"), ""}};
    constexpr std::size_t history = 20000;
    for (std::size_t i = 0; i < history; ++i) {
        keywords.push_back({"HISTORY", {}, "step " + std::to_string(i)});
    }
    Fixture fixture("large");
    ImageWindow& image = fixture.open("large.fits", keywords, 16, 12);
    ProcessWindow& window = fixture.header_window();
    HeaderEditor& editor = *window.header_editor();
    QApplication::processEvents();
    const auto rows = static_cast<std::size_t>(editor.table()->model()->rowCount());
    CHECK(rows > history);
    // A bound by the rows in sight, far below one request per row and column.
    CHECK(editor.data_requests() < history / 4);

    // An edit at the end, and the table again; the requests stay bounded.
    const std::size_t before = editor.data_requests();
    REQUIRE(editor.edit_cell(editor.rows().size() - 1, HeaderEditor::value_column,
                             QStringLiteral("last step")));
    QApplication::processEvents();
    CHECK(editor.data_requests() - before < history / 4);
    CHECK(editor.edits().size() == 1);
    CHECK(QString::fromStdString(window.form().parameters().text("edits"))
              .startsWith(QStringLiteral("set HISTORY#20000 'last step'")));
    CHECK(image.session().document().history().empty());
}
