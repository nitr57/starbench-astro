// SPDX-License-Identifier: GPL-3.0-or-later

// What the main window says about losses: the question before a file is replaced that holds
// several images, tables or parts of a project this build did not read, asked once and with
// Cancel as its default; the note after a save on what the format does not hold and what the
// replaced file held beside its image, given once; a damaged project that opens as its picture;
// and distortion terms of a header that were not read.

#include "app_test_support.h"
#include "file_io.h"
#include "image_session.h"
#include "image_view.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/project_file.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QAction>
#include <QObject>
#include <QStringList>
#include <QThreadPool>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

using starbench::Document;
using starbench::FileFormat;
using starbench::Image;
using starbench::SampleFormat;
using starbench::app::FileContents;
using starbench::app::ImageSession;
using starbench::app::LogLevel;
using starbench::app::MainWindow;
using starbench::app::StepResult;
using starbench::app::test::FileRequests;
using starbench::app::test::linear_image;
using starbench::app::test::QuestionAnswerer;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::read_file;

namespace {

const QString save_as = QStringLiteral("Save As...");

QString text_of(const std::filesystem::path& path) {
    return QString::fromStdString(path.generic_string());
}

/// A main window whose questions are answered: with Escape unless the test says otherwise.
struct Fixture {
    explicit Fixture(const QString& name) : settings(name), window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1000, 700);
        window.show();
    }

    ImageSession& open(const std::filesystem::path& path) {
        window.open_files({text_of(path)});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.active_image_window() != nullptr);
        ImageSession& session = window.active_image_window()->session();
        REQUIRE(session.file_path() == text_of(path));
        return session;
    }

    /// The warnings of the console from the given entry on.
    [[nodiscard]] QStringList warnings(std::size_t from = 0) const {
        QStringList found;
        const auto& entries = window.log().entries();
        for (std::size_t i = from; i < entries.size(); ++i) {
            if (entries[i].level == LogLevel::warning) {
                found << entries[i].text;
            }
        }
        return found;
    }

    /// File › Save or Save As, up to the end of the save; the texts of the questions it asked.
    QStringList save(const QString& answer, const QString& action = QStringLiteral("Save")) {
        questions.set_answer(answer);
        const auto before = questions.texts().size();
        const auto actions = window.findChildren<QAction*>();
        const auto save = std::find_if(actions.begin(), actions.end(), [&](const QAction* one) {
            return one->text().remove(QLatin1Char('&')) == action;
        });
        REQUIRE(save != actions.end());
        (*save)->trigger();
        REQUIRE(wait_until([&] { return !window.active_image_window()->session().busy(); }));
        return questions.texts().mid(before);
    }

    /// Saves the active image as its picture, without questions.
    StepResult save_picture(const std::filesystem::path& path, FileFormat format) {
        ImageSession& session = window.active_image_window()->session();
        StepResult last;
        QObject receiver;
        QObject::connect(&session, &ImageSession::step_finished, &receiver,
                         [&](QObject* /*owner*/, const StepResult& result) { last = result; });
        window.save_active_image(text_of(path), format_of(format));
        REQUIRE(wait_until([&] { return !session.busy(); }));
        REQUIRE(last.kind == StepResult::Kind::saved);
        return last;
    }

    static starbench::app::SaveFormat format_of(FileFormat format, bool project = false) {
        const auto formats = starbench::app::save_formats();
        const auto found = std::find_if(formats.begin(), formats.end(), [&](const auto& one) {
            return one.format == format && one.project == project &&
                   one.samples == SampleFormat::float32;
        });
        REQUIRE(found != formats.end());
        return *found;
    }

    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
    QuestionAnswerer questions;
    FileRequests files;
};

/// A FITS file with an image of 2 x 1, then another image and a table where they are asked for.
void write_fits(const std::filesystem::path& path, bool second_image, bool table) {
    starbench::test::FitsBuilder fits;
    const auto image = [&fits](std::string_view first) {
        fits.record(first)
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    2")
            .record("NAXIS1  =                    2")
            .record("NAXIS2  =                    1")
            .end_header();
        fits.u8(0).u8(255).end_data();
    };
    image("SIMPLE  =                    T");
    if (second_image) {
        image("XTENSION= 'IMAGE   '");
    }
    if (table) {
        fits.record("XTENSION= 'BINTABLE'")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    2")
            .record("NAXIS1  =                    2")
            .record("NAXIS2  =                    1")
            .record("PCOUNT  =                    0")
            .record("GCOUNT  =                    1")
            .record("TFIELDS =                    1")
            .record("TFORM1  = '2B      '")
            .end_header();
        fits.u8(1).u8(2).end_data();
    }
    fits.write(path);
}

/// Replaces every occurrence of a text in a file by one of the same length.
void replace_in_file(const std::filesystem::path& path, std::string_view from,
                     std::string_view to) {
    REQUIRE(from.size() == to.size());
    std::string bytes = read_file(path);
    std::size_t found = 0;
    for (std::size_t at = bytes.find(from); at != std::string::npos; at = bytes.find(from, at)) {
        bytes.replace(at, to.size(), to);
        ++found;
    }
    REQUIRE(found > 0);
    starbench::test::write_file(path, bytes);
}

/// A project of two layers and a snapshot "With curves", which has an adjustment layer.
void write_project(const std::filesystem::path& path) {
    Document document(linear_image(40, 30, 3, 1));
    document.add_pixel_layer(linear_image(40, 30, 3, 2), "Stars", 1);
    const auto* curves = starbench::find_process("curves");
    REQUIRE(curves != nullptr);
    document.add_adjustment_layer(*curves, curves->default_parameters(), "Curves", 2);
    document.add_snapshot("With curves", document.render());
    document.undo();
    starbench::save_project(document, document.flattened_image(), path);
}

/// Adds an image of one pixel to the header of an XISF file, as another program could: over the
/// padding that ends the header, so that no block moves.
void add_second_image(const std::filesystem::path& path) {
    std::string bytes = read_file(path);
    constexpr std::string_view image = R"(<Image geometry="1:1:1" sampleFormat="UInt8" )"
                                       R"(colorSpace="Gray" location="inline:base64">AA==</Image>)";
    constexpr std::string_view close = "</xisf>";
    const std::size_t at = bytes.find(close);
    REQUIRE(at != std::string::npos);
    const std::string padding = bytes.substr(at + close.size(), image.size());
    REQUIRE(padding == std::string(image.size(), padding.front()));
    bytes.erase(at + close.size(), image.size());
    bytes.insert(at, image);
    starbench::test::write_file(path, bytes);
}

/// Overwrites the data block of the first layer in a project file.
void damage_first_layer(const std::filesystem::path& path) {
    std::string bytes = read_file(path);
    const auto layer = bytes.find("<sb:Layer ");
    REQUIRE(layer != std::string::npos);
    constexpr std::string_view location = "attachment:";
    const auto at = bytes.find(location, layer);
    REQUIRE(at != std::string::npos);
    const std::size_t position = std::stoull(bytes.substr(at + location.size()));
    REQUIRE(position + 16 < bytes.size());
    bytes.replace(position, 16, 16, '\xff');
    starbench::test::write_file(path, bytes);
}

} // namespace

TEST_CASE("saving losses: a file with more than its image is replaced after one question",
          "[app][save][saving_losses]") {
    const bool images = GENERATE(true, false);
    const bool table = images ? GENERATE(true, false) : true;
    const bool own = GENERATE(true, false);
    CAPTURE(images, table, own);
    const auto directory = starbench::test::fresh_directory("app_replace_contents");
    const auto path = directory / "several.fits";
    write_fits(path, images, table);
    const std::string before = read_file(path);
    if (!own) {
        starbench::save_image(linear_image(40, 30, 1), directory / "other.fits");
    }

    Fixture fixture(QStringLiteral("replace-contents"));
    fixture.open(own ? path : directory / "other.fits");
    fixture.files.answer = {{text_of(path)}, Fixture::format_of(FileFormat::fits).filter};
    QStringList asked = fixture.save({}, save_as);
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().contains(QStringLiteral("holds 2 images")) == images);
    CHECK(asked.front().contains(QStringLiteral("table")) == table);
    CHECK(asked.front().contains(QStringLiteral("Replace the existing file")));
    CHECK(fixture.questions.defaults().last() == QStringLiteral("Cancel"));
    CHECK(read_file(path) == before);

    asked = fixture.save(QStringLiteral("Save"), save_as);
    CHECK(asked.size() == 1);
    CHECK(starbench::inspect_image(path).left_out.empty());
    // The file holds one image now: the plain question.
    asked = fixture.save({}, save_as);
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().startsWith(QStringLiteral("Replace the existing file")));

    // Another program writes the first contents again: Save names both reasons in one question.
    write_fits(path, images, table);
    asked = fixture.save({});
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().contains(QStringLiteral("has changed on disk")));
    CHECK(asked.front().contains(QStringLiteral("holds 2 images")) == images);
    CHECK(asked.front().contains(QStringLiteral("table")) == table);
    CHECK(read_file(path) == before);
}

TEST_CASE("saving losses: a save says what the format does not hold, once",
          "[app][save][saving_losses]") {
    if (!starbench::format_available(FileFormat::xisf) ||
        !starbench::format_available(FileFormat::tiff)) {
        SKIP("XISF or TIFF is not part of this build");
    }
    const auto directory = starbench::test::fresh_directory("app_format_losses");
    Image image = linear_image(40, 30, 1);
    image.metadata().keywords.push_back({"OBSERVER", std::string("A. Nobody"), ""});
    image.metadata().keywords.push_back({"GAIN", std::int64_t{100}, ""});
    starbench::save_image(image, directory / "input.xisf");
    write_fits(directory / "table.fits", false, true);

    Fixture fixture(QStringLiteral("format-losses"));
    fixture.open(directory / "input.xisf");
    fixture.window.active_image_window()->view().set_display_stretch(true);

    std::size_t from = fixture.window.log().entries().size();
    StepResult result = fixture.save_picture(directory / "a.tif", FileFormat::tiff);
    QStringList warnings = fixture.warnings(from);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings.front().contains(QStringLiteral("TIFF does not hold")));
    CHECK(warnings.front().contains(QStringLiteral("header keyword")));
    CHECK(warnings.front().contains(QStringLiteral("FITS")));
    CHECK(warnings.front().contains(QStringLiteral("the display function")));
    CHECK(result.message.startsWith(QStringLiteral("Saved ")));
    CHECK(result.message.endsWith(warnings.front()));

    // The same again says nothing, another format speaks for itself, and XISF holds it all.
    from = fixture.window.log().entries().size();
    result = fixture.save_picture(directory / "b.tif", FileFormat::tiff);
    CHECK(fixture.warnings(from).isEmpty());
    CHECK_FALSE(result.message.contains(QStringLiteral("does not hold")));
    fixture.save_picture(directory / "c.fits", FileFormat::fits);
    warnings = fixture.warnings(from);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings.front().contains(QStringLiteral("FITS does not hold the display function")));
    CHECK(warnings.front().contains(QStringLiteral("XISF")));
    from = fixture.window.log().entries().size();
    fixture.save_picture(directory / "d.xisf", FileFormat::xisf);
    CHECK(fixture.warnings(from).isEmpty());

    // What the replaced file held beside its image is named with the format's own losses.
    fixture.save_picture(directory / "table.fits", FileFormat::fits);
    warnings = fixture.warnings(from);
    REQUIRE(warnings.size() == 2);
    CHECK(warnings.back().contains(QStringLiteral("1 table")));

    // Without the stretch FITS holds all of it.
    fixture.window.active_image_window()->view().set_display_stretch(false);
    from = fixture.window.log().entries().size();
    fixture.save_picture(directory / "c.fits", FileFormat::fits);
    CHECK(fixture.warnings(from).isEmpty());
}

TEST_CASE("saving losses: a project read in part says so and asks before it is replaced",
          "[app][project][saving_losses]") {
    if (!starbench::format_available(FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const bool newer = GENERATE(false, true);
    CAPTURE(newer);
    const auto path = starbench::test::fresh_directory("app_project_in_part") / "work.xisf";
    write_project(path);
    if (newer) {
        replace_in_file(path, R"(format="1.1")", R"(format="1.9")");
    } else {
        replace_in_file(path, R"(process="curves")", R"(process="curvex")");
    }
    const std::string before = read_file(path);
    const QString named = newer ? QStringLiteral("newer Starbench") : QStringLiteral("With curves");

    Fixture fixture(QStringLiteral("project-in-part"));
    ImageSession& session = fixture.open(path);
    CHECK(session.file_contents() == FileContents::project);
    CHECK(session.document().layer_count() == 2);
    CHECK(fixture.warnings().filter(named).size() == 1);
    REQUIRE(wait_until([&] { return !fixture.questions.texts().isEmpty(); }));
    CHECK(fixture.questions.texts().first().contains(named));

    // Save asks, with Cancel as its default; Save As leads to another file.
    QStringList asked = fixture.save({});
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().contains(named));
    CHECK(fixture.questions.defaults().last() == QStringLiteral("Cancel"));
    CHECK(fixture.files.requests.empty());
    CHECK(read_file(path) == before);
    asked = fixture.save(save_as);
    CHECK(asked.size() == 1);
    CHECK(fixture.files.requests.size() == 1);
    CHECK(read_file(path) == before);

    // The same file chosen in Save As asks alike, once.
    fixture.files.answer = {{text_of(path)}, Fixture::format_of(FileFormat::xisf, true).filter};
    asked = fixture.save({}, save_as);
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().contains(named));
    CHECK(read_file(path) == before);

    // Saved, the file holds what the image has, and Save asks no more.
    CHECK(fixture.save(QStringLiteral("Save")).size() == 1);
    CHECK_FALSE(starbench::read_project(path).incomplete());
    CHECK(fixture.save({}).isEmpty());
}

TEST_CASE("saving losses: a project with another image in its file asks before the first save",
          "[app][project][saving_losses]") {
    if (!starbench::format_available(FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto path = starbench::test::fresh_directory("app_project_and_image") / "work.xisf";
    write_project(path);
    add_second_image(path);
    REQUIRE(starbench::list_images(path).size() == 2);
    const std::string before = read_file(path);

    Fixture fixture(QStringLiteral("project-and-image"));
    CHECK(fixture.open(path).file_contents() == FileContents::project);
    const QStringList asked = fixture.save({});
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().contains(QStringLiteral("holds 2 images")));
    CHECK(read_file(path) == before);
    CHECK(fixture.save(QStringLiteral("Save")).size() == 1);
    CHECK(starbench::list_images(path).size() == 1);
    CHECK(fixture.save({}).isEmpty());
}

TEST_CASE("saving losses: the layers of another project are named before it is replaced",
          "[app][project][saving_losses]") {
    if (!starbench::format_available(FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const bool as_project = GENERATE(true, false);
    CAPTURE(as_project);
    const auto directory = starbench::test::fresh_directory("app_other_project");
    const auto path = directory / "work.xisf";
    write_project(path);
    const std::string before = read_file(path);
    starbench::save_image(linear_image(40, 30, 1), directory / "other.fits");

    Fixture fixture(QStringLiteral("other-project"));
    fixture.open(directory / "other.fits");
    fixture.files.answer = {{text_of(path)},
                            Fixture::format_of(FileFormat::xisf, as_project).filter};
    QStringList asked = fixture.save({}, save_as);
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().contains(QStringLiteral("work.xisf is a Starbench project")));
    CHECK(asked.front().contains(QStringLiteral("Replace the existing file")));
    CHECK(fixture.questions.defaults().last() == QStringLiteral("Cancel"));
    CHECK(read_file(path) == before);

    // The image's own project keeps its layers in the program.
    fixture.open(path);
    asked = fixture.save({}, save_as);
    REQUIRE_FALSE(asked.isEmpty());
    CHECK_FALSE(asked.front().contains(QStringLiteral("is a Starbench project")));

    // Other permissions make no other file of it.
    std::filesystem::permissions(path, std::filesystem::perms::others_all,
                                 std::filesystem::perm_options::remove);
    asked = fixture.save({}, save_as);
    REQUIRE_FALSE(asked.isEmpty());
    CHECK_FALSE(asked.front().contains(QStringLiteral("is a Starbench project")));

    // Another project in its place is not the image's own any more.
    write_project(directory / "newer.xisf");
    std::filesystem::rename(directory / "newer.xisf", path);
    asked = fixture.save({}, save_as);
    REQUIRE_FALSE(asked.isEmpty());
    CHECK(asked.front().contains(QStringLiteral("is a Starbench project")));
}

TEST_CASE("saving losses: a picture whose file became a project names the layers",
          "[app][project][saving_losses]") {
    if (!starbench::format_available(FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto path = starbench::test::fresh_directory("app_became_project") / "work.xisf";
    starbench::save_image(linear_image(40, 30, 1), path);
    Fixture fixture(QStringLiteral("became-project"));
    CHECK(fixture.open(path).file_contents() == FileContents::picture);
    write_project(path);
    fixture.files.answer = {{text_of(path)}, Fixture::format_of(FileFormat::xisf).filter};
    const QStringList asked = fixture.save({}, save_as);
    REQUIRE(asked.size() == 1);
    CHECK(asked.front().contains(QStringLiteral("work.xisf is a Starbench project")));
}

TEST_CASE("saving losses: a project with damaged layers opens as its picture",
          "[app][project][saving_losses]") {
    if (!starbench::format_available(FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    const auto path = starbench::test::fresh_directory("app_project_damaged") / "work.xisf";
    write_project(path);
    const Image picture = starbench::load_image(path);
    damage_first_layer(path);
    REQUIRE_THROWS_AS(starbench::read_project(path), starbench::ImageIoError);

    Fixture fixture(QStringLiteral("project-damaged"));
    SECTION("the picture is sound") {
        const std::string before = read_file(path);
        ImageSession& session = fixture.open(path);
        CHECK(session.file_contents() == FileContents::unread_project);
        CHECK(session.document().layer_count() == 1);
        CHECK(starbench::test::identical(*session.image(), picture));
        CHECK(fixture.warnings().filter(QStringLiteral("could not be read")).size() == 1);
        REQUIRE(wait_until([&] { return !fixture.questions.texts().isEmpty(); }));
        CHECK(fixture.questions.texts().first().contains(QStringLiteral("could not be read")));
        fixture.files.answer = {{text_of(path)}, Fixture::format_of(FileFormat::xisf).filter};
        const QStringList asked = fixture.save({}, save_as);
        REQUIRE(asked.size() == 1);
        CHECK(asked.front().contains(QStringLiteral("opened as a flat picture")));
        CHECK(read_file(path) == before);
    }
    SECTION("the picture is cut off too") {
        const std::string bytes = read_file(path);
        starbench::test::write_file(path, bytes.substr(0, bytes.find("</xisf>") + 200));
        std::string first;
        try {
            static_cast<void>(starbench::read_project(path));
        } catch (const starbench::ImageIoError& error) {
            first = error.what();
        }
        REQUIRE_FALSE(first.empty());
        QString said;
        QObject receiver;
        QObject::connect(&fixture.window, &MainWindow::open_failed, &receiver,
                         [&](const QString& /*file*/, const QString& text) { said = text; });
        fixture.window.open_files({text_of(path)});
        REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
        CHECK(fixture.window.image_windows().empty());
        CHECK(said.toStdString() == first);
    }
}

TEST_CASE("saving losses: distortion terms that were not read are named on opening",
          "[app][open][saving_losses]") {
    const auto directory = starbench::test::fresh_directory("app_distortion_note");
    Image image = linear_image(40, 30, 1);
    starbench::WorldCoordinates solution;
    solution.reference = {150.0, 20.0};
    solution.reference_pixel = {20.0, 15.0};
    solution.matrix = {-1.0e-3, 0.0, 0.0, 1.0e-3};
    starbench::write_world_coordinates(image.metadata(), solution);
    starbench::save_image(image, directory / "plain.fits");
    image.metadata().keywords.push_back({"PV1_1", 1.0, ""});
    image.metadata().keywords.push_back({"PV1_5", 2.0e-4, ""});
    image.metadata().keywords.push_back({"PV2_1", 1.0, ""});
    starbench::save_image(image, directory / "terms.fits");
    std::filesystem::copy_file(directory / "terms.fits", directory / "bottom_up.fits");
    replace_in_file(directory / "bottom_up.fits", "'TOP-DOWN' ", "'BOTTOM-UP'");

    Fixture fixture(QStringLiteral("distortion-note"));
    fixture.open(directory / "plain.fits");
    CHECK(fixture.warnings().isEmpty());
    for (const char* name : {"terms.fits", "bottom_up.fits"}) {
        CAPTURE(name);
        const std::size_t from = fixture.window.log().entries().size();
        fixture.open(directory / name);
        const QStringList warnings = fixture.warnings(from);
        REQUIRE(warnings.size() == 1);
        CHECK(warnings.front().contains(QString::fromLatin1(name)));
        CHECK(warnings.front().contains(QStringLiteral("PV1_5")));
    }
}
