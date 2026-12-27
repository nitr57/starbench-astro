// SPDX-License-Identifier: GPL-3.0-or-later

// Images with a colour profile other than sRGB in the program (colour_profiles.h): the note when
// one is opened, the box that offers to convert the stretched ones and what its button does, and
// everything about which the program stays quiet. The profiles and files are made up here.

#include "app_test_support.h"
#include "colour_profile_support.h"
#include "colour_profiles.h"
#include "compute_devices.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "status_line.h"
#include "test_support.h"

#include <starbench/colour_profile.h>
#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/project_file.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QLabel>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTest>
#include <QThreadPool>
#include <QTranslator>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using starbench::ColourProfileKind;
using starbench::Document;
using starbench::Image;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::LogLevel;
using starbench::app::MainWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;
using starbench::test::display_p3;
using starbench::test::profile_bytes;
using starbench::test::ProfileParts;
using starbench::test::prophoto_rgb;

namespace {

QString file_name(const std::filesystem::path& path) {
    return QString::fromStdString(path.generic_string());
}

/// A picture as after a stretch: its background is too bright for the display stretch.
Image stretched_image(unsigned seed = 1) {
    Image image = starbench::app::test::linear_image(40, 30, 3, seed);
    for (float& sample : image.samples()) {
        sample = 0.35F + 0.5F * sample;
    }
    return image;
}

Image with_profile(Image image, const ProfileParts& parts) {
    image.metadata().icc_profile = profile_bytes(parts);
    return image;
}

/// A profile that converts with tables.
ProfileParts with_tables() {
    ProfileParts parts = display_p3();
    parts.set("A2B0", starbench::test::identity_curve());
    return parts;
}

/// A main window that opens made-up files.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_colour_profile_") + name)),
          settings(QStringLiteral("colour-profile-") + QString::fromLatin1(name)),
          window(std::make_unique<MainWindow>(pool, settings.settings)) {
        window->set_confirm_discard(false);
        window->show();
    }

    QString write(const Image& image, const char* name) const {
        starbench::save_image(image, directory / name);
        return file_name(directory / name);
    }

    void open(const QStringList& files) const {
        window->open_files(files);
        REQUIRE(wait_until([&] { return window->files_opening() == 0; }));
    }

    [[nodiscard]] QMessageBox* box() const {
        const auto boxes =
            window->findChildren<QMessageBox*>(QStringLiteral("convert_colour_profile"));
        CHECK(boxes.size() <= 1);
        return boxes.isEmpty() ? nullptr : boxes.front();
    }

    /// The button of the box with the text.
    [[nodiscard]] QPushButton* button(const QString& text) const {
        REQUIRE(box() != nullptr);
        for (QAbstractButton* one : box()->buttons()) {
            if (one->text() == text) {
                return qobject_cast<QPushButton*>(one);
            }
        }
        FAIL("no button " << text.toStdString());
        return nullptr;
    }

    void press(const QString& text) const {
        button(text)->click();
        CHECK(wait_until([&] { return box() == nullptr; }));
    }

    [[nodiscard]] ImageSession& session(const QString& name) const {
        for (ImageWindow* image : window->image_windows()) {
            if (image->session().name() == name) {
                return image->session();
            }
        }
        FAIL("no image " << name.toStdString());
        throw std::logic_error("unreachable");
    }

    void wait_for_steps() const {
        REQUIRE(wait_until([&] {
            const auto windows = window->image_windows();
            return std::none_of(windows.begin(), windows.end(),
                                [](const ImageWindow* image) { return image->session().busy(); });
        }));
    }

    /// The entries of the console about a colour profile.
    [[nodiscard]] std::vector<starbench::app::LogEntry> notes() const {
        std::vector<starbench::app::LogEntry> found;
        for (const auto& entry : window->log().entries()) {
            if (entry.text.contains(QStringLiteral("colour profile")) &&
                !entry.text.contains(QStringLiteral("converted from"))) {
                found.push_back(entry);
            }
        }
        return found;
    }

    [[nodiscard]] QString status() const { return window->status_line().currentMessage(); }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    std::unique_ptr<MainWindow> window;
};

ColourProfileKind kind_of(const ImageSession& session) {
    const auto profile = starbench::image_colour_profile(session.document().metadata(),
                                                         session.document().channels());
    REQUIRE(profile);
    return profile->kind;
}

/// The pixels of the only layer.
const Image& pixels(const Document& document) {
    REQUIRE(document.layer_count() == 1);
    return *document.layer_at(0).pixels();
}

bool converted(const ImageSession& session) {
    return kind_of(session) == ColourProfileKind::srgb && session.document().history().size() == 1;
}

const QString convert_text = QStringLiteral("Convert to sRGB");
const QString leave_text = QStringLiteral("Leave as It Is");

} // namespace

TEST_CASE("colour profile: opening a stretched image offers to convert it",
          "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("offer");
    const Image original = with_profile(stretched_image(), display_p3());
    fixture.open({fixture.write(original, "M31.xisf")});

    const QPointer<QMessageBox> box = fixture.box();
    REQUIRE(box);
    CHECK(box->isVisible());
    CHECK(box->windowTitle() == QStringLiteral("Open"));
    CHECK(box->textFormat() == Qt::PlainText);
    CHECK(box->text() == QStringLiteral("M31 has a colour profile other than sRGB: “Display P3”."));
    CHECK(box->informativeText().contains(QStringLiteral("can be undone")));
    CHECK(box->defaultButton() == fixture.button(convert_text));
    CHECK(box->escapeButton() == fixture.button(leave_text));
    // The console and the status line say it too.
    REQUIRE(fixture.notes().size() == 1);
    CHECK(fixture.notes().front().level == LogLevel::warning);
    CHECK(fixture.notes().front().text.startsWith(
        QStringLiteral("M31 has a colour profile other than sRGB: “Display P3”. ")));
    CHECK(fixture.status() == fixture.notes().front().text);
    ImageSession& session = fixture.session(QStringLiteral("M31"));
    CHECK(session.document().history().empty());

    SECTION("Convert to sRGB is a step of the history, also when another image is active") {
        const ImageWindow* copy =
            fixture.window->duplicate_image(fixture.window->active_image_window());
        REQUIRE(copy != nullptr);
        REQUIRE(fixture.window->active_image_window() == copy);
        const Document before = session.document();
        fixture.press(convert_text);
        fixture.wait_for_steps();
        CHECK(converted(session));
        CHECK(session.document().history().back().process->process == "convert_to_srgb");
        Document expected = before;
        const auto& process = starbench::app::test::process("convert_to_srgb");
        expected.apply(process, process.default_parameters());
        CHECK(starbench::test::identical(pixels(session.document()), pixels(expected)));
        CHECK(kind_of(copy->session()) == ColourProfileKind::convertible);
        CHECK(fixture.status().contains(convert_text));
        REQUIRE(session.undo(nullptr));
        fixture.wait_for_steps();
        CHECK(kind_of(session) == ColourProfileKind::convertible);
        CHECK(starbench::test::identical(pixels(session.document()), pixels(before)));
    }
    SECTION("Leave as It Is changes nothing") {
        fixture.press(leave_text);
        CHECK_FALSE(session.busy());
        CHECK(session.document().history().empty());
        CHECK(kind_of(session) == ColourProfileKind::convertible);
    }
    SECTION("Escape changes nothing") {
        QTest::keyClick(box.data(), Qt::Key_Escape);
        CHECK(wait_until([&] { return box.isNull(); }));
        CHECK_FALSE(session.busy());
        CHECK(session.document().history().empty());
    }
    SECTION("Return on the button with the focus converts") {
        QTest::keyClick(fixture.button(convert_text), Qt::Key_Return);
        fixture.wait_for_steps();
        CHECK(converted(session));
    }
}

TEST_CASE("colour profile: images opened together are asked about in one box",
          "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("together");
    fixture.open({fixture.write(with_profile(stretched_image(1), display_p3()), "one.xisf"),
                  fixture.write(with_profile(stretched_image(2), prophoto_rgb()), "two.xisf"),
                  fixture.write(stretched_image(3), "plain.xisf")});
    const QPointer<QMessageBox> box = fixture.box();
    REQUIRE(box);
    CHECK(box->text().startsWith(
        QStringLiteral("2 images have a colour profile other than sRGB:\n")));
    CHECK(box->text().contains(QStringLiteral("one: “Display P3”")));
    CHECK(box->text().contains(QStringLiteral("two: “")));
    CHECK_FALSE(box->text().contains(QStringLiteral("plain")));

    // One more while the box is open.
    fixture.open({fixture.write(with_profile(stretched_image(4), display_p3()), "three.xisf")});
    CHECK(fixture.box() == box.data());
    CHECK(box->text().startsWith(QStringLiteral("3 images")));
    CHECK(box->text().contains(QStringLiteral("three: “Display P3”")));
    CHECK(fixture.notes().size() == 3);

    fixture.press(convert_text);
    fixture.wait_for_steps();
    for (const char* name : {"one", "two", "three"}) {
        INFO(name);
        CHECK(converted(fixture.session(QString::fromLatin1(name))));
    }
    CHECK(fixture.session(QStringLiteral("plain")).document().history().empty());

    // The next one gets a box of its own, and it is the only image that the box converts.
    fixture.open({fixture.write(with_profile(stretched_image(5), display_p3()), "four.xisf")});
    REQUIRE(fixture.box() != nullptr);
    CHECK(fixture.box()->text().startsWith(QStringLiteral("four has a colour profile")));
    fixture.press(convert_text);
    fixture.wait_for_steps();
    CHECK(converted(fixture.session(QStringLiteral("four"))));
    CHECK(converted(fixture.session(QStringLiteral("one"))));
}

TEST_CASE("colour profile: nothing is said without a profile, with sRGB or in grey",
          "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("quiet");
    // Its name says nothing: it is sRGB by its numbers.
    const ProfileParts srgb = starbench::test::matrix_profile(
        "Display P3", starbench::test::srgb_colorants, starbench::test::srgb_formula_curve());
    Image grey = starbench::app::test::linear_image(40, 30, 1);
    for (float& sample : grey.samples()) {
        sample = 0.35F + 0.5F * sample;
    }
    fixture.open({fixture.write(stretched_image(), "none.xisf"),
                  fixture.write(with_profile(stretched_image(), srgb), "srgb.xisf"),
                  fixture.write(with_profile(grey, display_p3()), "grey.xisf")});
    REQUIRE(fixture.window->image_windows().size() == 3);
    CHECK(fixture.box() == nullptr);
    CHECK(fixture.notes().empty());
    CHECK(fixture.status().isEmpty());
}

TEST_CASE("colour profile: a linear image, a profile that cannot be converted and data numbers get "
          "a note only",
          "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("notes");
    fixture.settings.settings.set_scale_data_numbers(false);
    const auto only_note = [&](const Image& image, const char* file, LogLevel level,
                               const QString& reason) {
        INFO(file);
        const std::size_t before = fixture.notes().size();
        fixture.open({fixture.write(image, file)});
        CHECK(fixture.box() == nullptr);
        REQUIRE(fixture.notes().size() == before + 1);
        const auto note = fixture.notes().back();
        CHECK(note.level == level);
        CHECK(note.text.contains(QStringLiteral("“Display P3”")));
        CHECK(note.text.contains(reason));
        CHECK(fixture.status() == note.text);
    };
    const Image linear = with_profile(starbench::app::test::linear_image(40, 30, 3), display_p3());
    // The words say what is judged, and the way for an image that is stretched all the same.
    const QString looks = QStringLiteral(
        "The image looks linear, and the tone curve of a profile does not fit linear data. If the "
        "image is stretched already, apply Convert to sRGB.");
    only_note(linear, "linear.xisf", LogLevel::info, looks);
    // The display leaves an image whose background was taken off, or that is mostly empty, as it
    // is: not because it was stretched.
    Image no_sky = linear;
    for (std::size_t c = 0; c < 3; ++c) {
        std::vector<float> sorted(no_sky.plane(c).begin(), no_sky.plane(c).end());
        std::sort(sorted.begin(), sorted.end());
        for (float& sample : no_sky.plane(c)) {
            sample -= sorted[sorted.size() / 2];
        }
    }
    only_note(no_sky, "no_sky.xisf", LogLevel::info, looks);
    Image empty = linear;
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = empty.plane(c);
        std::fill_n(plane.begin(), plane.size() * 6 / 10, 0.0F);
    }
    only_note(empty, "empty.xisf", LogLevel::info, looks);
    // A finished picture with a dark sky.
    Image dark = stretched_image();
    for (float& sample : dark.samples()) {
        sample -= 0.24F;
    }
    only_note(with_profile(dark, display_p3()), "dark.xisf", LogLevel::info, looks);
    only_note(with_profile(stretched_image(), with_tables()), "tables.xisf", LogLevel::warning,
              QStringLiteral("converts with tables"));
    Image counts = with_profile(stretched_image(), display_p3());
    for (float& sample : counts.samples()) {
        sample *= 60000.0F;
    }
    only_note(counts, "counts.xisf", LogLevel::warning, QStringLiteral("data numbers"));
}

TEST_CASE("colour profile: a project and a copy ask nothing", "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("project");
    Document document(with_profile(stretched_image(), display_p3()));
    document.add_pixel_layer(stretched_image(2), "Above", 1, {});
    starbench::save_project(document, document.flattened_image(), fixture.directory / "work.xisf");
    fixture.open({file_name(fixture.directory / "work.xisf")});
    CHECK(fixture.box() == nullptr);
    REQUIRE(fixture.notes().size() == 1);
    CHECK(fixture.notes().front().level == LogLevel::info);
    CHECK(fixture.status().isEmpty());

    fixture.window->duplicate_image(fixture.window->active_image_window());
    REQUIRE(fixture.window->image_windows().size() == 2);
    CHECK(fixture.box() == nullptr);
    CHECK(fixture.notes().size() == 1);
}

TEST_CASE("colour profile: an image that a workspace brings back is not asked about again",
          "[app][colour_profile][workspace_file]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("workspace");
    fixture.open({fixture.write(with_profile(stretched_image(), display_p3()), "M31.xisf")});
    fixture.press(leave_text);
    fixture.session(QStringLiteral("M31")).set_name(QStringLiteral("Andromeda"), true);
    const QString saved = file_name(fixture.directory / "saved.sbworkspace");
    REQUIRE(fixture.window->save_workspace(saved).isEmpty());
    const std::size_t before = fixture.notes().size();
    fixture.window->status_line().clearMessage();
    REQUIRE(fixture.window->open_workspace(saved, true).isEmpty());
    REQUIRE(wait_until([&] { return fixture.window->files_opening() == 0; }));
    REQUIRE(fixture.window->image_windows().size() == 1);
    CHECK(fixture.box() == nullptr);
    // The note has the name that the workspace gives the image.
    REQUIRE(fixture.notes().size() == before + 1);
    CHECK(fixture.notes().back().level == LogLevel::info);
    CHECK(fixture.notes().back().text.startsWith(QStringLiteral("Andromeda has a colour profile")));
    CHECK_FALSE(fixture.status().contains(QStringLiteral("colour profile")));
}

TEST_CASE("colour profile: a damaged file keeps the status line", "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("damaged");
    Image image = with_profile(stretched_image(), display_p3());
    for (std::size_t c = 0; c < 3; ++c) {
        std::fill_n(image.plane(c).begin(), image.plane(c).size() / 3,
                    std::numeric_limits<float>::infinity());
    }
    fixture.open({fixture.write(image, "M31.xisf")});
    REQUIRE(fixture.notes().size() == 1);
    CHECK(fixture.status().contains(QStringLiteral("may be damaged")));
    CHECK_FALSE(fixture.status().contains(QStringLiteral("colour profile")));
}

TEST_CASE("colour profile: what happened to an image before the button is pressed counts",
          "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("meanwhile");
    fixture.open({fixture.write(with_profile(stretched_image(1), display_p3()), "one.xisf"),
                  fixture.write(with_profile(stretched_image(2), display_p3()), "two.xisf")});
    const QPointer<QMessageBox> box = fixture.box();
    REQUIRE(box);
    ImageSession& one = fixture.session(QStringLiteral("one"));
    ImageSession& two = fixture.session(QStringLiteral("two"));
    const auto& convert = starbench::app::test::process("convert_to_srgb");
    QObject owner;
    const auto run = [&](ImageSession& session, const starbench::Process& process) {
        REQUIRE(session.apply(&owner, process, process.default_parameters(),
                              starbench::app::ComputeDevices::cpu()));
        fixture.wait_for_steps();
    };
    const auto close = [&](const char* name) {
        for (ImageWindow* image : fixture.window->image_windows()) {
            if (image->session().name() == QLatin1String(name)) {
                const QPointer<ImageWindow> gone = image;
                image->parentWidget()->close();
                REQUIRE(wait_until([&] { return gone.isNull(); }));
            }
        }
    };

    SECTION("a closed image is left out") {
        close("one");
        CHECK(box->text().startsWith(QStringLiteral("two has a colour profile")));
        fixture.press(convert_text);
        fixture.wait_for_steps();
        CHECK(converted(two));
    }
    SECTION("without an image the box closes") {
        close("one");
        close("two");
        CHECK(wait_until([&] { return box.isNull(); }));
    }
    SECTION("a renamed image is named as it is called now") {
        two.set_name(QStringLiteral("Andromeda"), true);
        CHECK(box->text().contains(QStringLiteral("Andromeda: “Display P3”")));
        CHECK_FALSE(box->text().contains(QStringLiteral("two")));
    }
    SECTION("a converted image is not converted again") {
        run(one, convert);
        fixture.press(convert_text);
        fixture.wait_for_steps();
        CHECK(one.document().history().size() == 1);
        CHECK(converted(two));
        CHECK(fixture.notes().back().text.startsWith(QStringLiteral("one was not converted")));
    }
    SECTION("an image whose conversion was undone is converted") {
        run(one, convert);
        REQUIRE(one.undo(&owner));
        fixture.wait_for_steps();
        fixture.press(convert_text);
        fixture.wait_for_steps();
        CHECK(converted(one));
        CHECK(converted(two));
    }
    SECTION("an image changed otherwise is converted") {
        run(one, starbench::app::test::process("invert"));
        fixture.press(convert_text);
        fixture.wait_for_steps();
        CHECK(kind_of(one) == ColourProfileKind::srgb);
        CHECK(one.document().history().size() == 2);
    }
    SECTION("an image on which a step runs says that it was not converted") {
        REQUIRE(one.apply(&owner, convert, convert.default_parameters(),
                          starbench::app::ComputeDevices::cpu()));
        REQUIRE(one.busy());
        fixture.press(convert_text);
        fixture.wait_for_steps();
        const auto& entries = fixture.window->log().entries();
        CHECK(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.text.contains(QStringLiteral("Convert to sRGB was not applied"));
        }));
        CHECK(one.document().history().size() == 1);
        CHECK(converted(two));
    }
}

TEST_CASE("colour profile: the program closes while the box is open", "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("closing");
    fixture.open({fixture.write(with_profile(stretched_image(1), display_p3()), "one.xisf"),
                  fixture.write(with_profile(stretched_image(2), display_p3()), "two.xisf")});
    const QPointer<QMessageBox> box = fixture.box();
    REQUIRE(box);
    SECTION("by its window") {
        CHECK(fixture.window->close());
        CHECK(wait_until([&] { return box.isNull() || !box->isVisible(); }));
    }
    SECTION("at once") {}
    fixture.window.reset();
    CHECK(box.isNull());
}

TEST_CASE("colour profile: a name from the file is plain text and cannot make the box too large",
          "[app][colour_profile]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    Fixture fixture("names");
    const auto named = [](const std::string& name) {
        ProfileParts parts = prophoto_rgb();
        parts.set("desc", starbench::test::text_description(name));
        return parts;
    };
    const auto fits = [&] {
        const QSize needed = fixture.box()->sizeHint();
        CHECK(needed.width() <= 800);
        CHECK(needed.height() <= 600);
        CHECK(fixture.box()->width() <= 800);
        CHECK(fixture.box()->height() <= 600);
    };
    SECTION("markup and places of a text") {
        fixture.open(
            {fixture.write(with_profile(stretched_image(), named("<b>%1 %2</b>")), "M31.xisf")});
        REQUIRE(fixture.box() != nullptr);
        CHECK(fixture.box()->text().endsWith(QStringLiteral("“<b>%1 %2</b>”.")));
        CHECK(fixture.box()->textFormat() == Qt::PlainText);
        CHECK(fixture.notes().front().text.contains(QStringLiteral("M31 has")));
        CHECK(fixture.notes().front().text.contains(QStringLiteral("“<b>%1 %2</b>”")));
    }
    SECTION("no name") {
        ProfileParts parts = prophoto_rgb();
        parts.remove("desc");
        fixture.open({fixture.write(with_profile(stretched_image(), parts), "M31.xisf")});
        REQUIRE(fixture.box() != nullptr);
        CHECK(fixture.box()->text().endsWith(QStringLiteral("than sRGB: without a name.")));
    }
    SECTION("80 characters without a space, in ten images with long names") {
        const std::string longest(starbench::longest_profile_name, 'W');
        QStringList files;
        for (int i = 0; i < 10; ++i) {
            const std::string file = std::string(60, 'M') + "_" + std::to_string(i) + ".xisf";
            files << fixture.write(with_profile(stretched_image(), named(longest)), file.c_str());
        }
        fixture.open({files.front()});
        REQUIRE(fixture.box() != nullptr);
        CHECK(fixture.box()->text().contains(QStringLiteral("…")));
        fits();
        // The console has the whole name.
        CHECK(fixture.notes().front().text.contains(QString::fromStdString(longest)));
        fixture.open(files.mid(1));
        CHECK(fixture.box()->text().startsWith(QStringLiteral("10 images")));
        CHECK(fixture.box()->text().endsWith(QStringLiteral("and 4 more")));
        CHECK(fixture.box()->text().count(QLatin1Char('\n')) == 7);
        fits();
        fixture.press(convert_text);
        fixture.wait_for_steps();
        for (ImageWindow* image : fixture.window->image_windows()) {
            CHECK(converted(image->session()));
        }
    }
}

#ifdef STARBENCH_WITH_TRANSLATIONS
TEST_CASE("colour profile: the box and the notes are in German with the program",
          "[app][colour_profile][language]") {
    if (!starbench::format_available(starbench::FileFormat::xisf)) {
        SKIP("XISF is not part of this build");
    }
    struct German {
        German() {
            REQUIRE(translator.load(QStringLiteral(":/translations/starbench_de")));
            QCoreApplication::installTranslator(&translator);
        }
        German(const German&) = delete;
        German& operator=(const German&) = delete;
        German(German&&) = delete;
        German& operator=(German&&) = delete;
        ~German() { QCoreApplication::removeTranslator(&translator); }
        QTranslator translator;
    } german;
    Fixture fixture("german");
    fixture.open({fixture.write(with_profile(stretched_image(1), display_p3()), "one.xisf"),
                  fixture.write(with_profile(stretched_image(2), display_p3()), "two.xisf")});
    const QMessageBox* box = fixture.box();
    REQUIRE(box != nullptr);
    CHECK(box->text().startsWith(QStringLiteral("2 Bilder haben ein anderes Farbprofil als sRGB")));
    CHECK(box->text().contains(QStringLiteral("one: „Display P3“")));
    CHECK(box->informativeText().contains(QStringLiteral("rückgängig")));
    CHECK(box->sizeHint().width() <= 800);
    CHECK(fixture.button(QStringLiteral("Nach sRGB umwandeln")) == box->defaultButton());
    CHECK(fixture.button(QStringLiteral("So lassen")) == box->escapeButton());

    // Every text about a profile, whole, in each case and for each reason.
    using Case = starbench::app::ForeignProfile::Case;
    using starbench::ColourProfileProblem;
    starbench::app::ForeignProfile foreign{
        {.kind = ColourProfileKind::convertible, .name = "", .problem = {}, .reason = {}},
        Case::stretched};
    const auto note = [&] {
        return starbench::app::foreign_profile_note(QStringLiteral("M31"), foreign).toStdString();
    };
    const auto exported = [&] {
        return starbench::app::export_profile_text(foreign.profile).toStdString();
    };
    const std::string other = "M31 hat ein anderes Farbprofil als sRGB: ohne Namen. ";
    CHECK(note() == other + "Starbench zeigt Farben als sRGB. Sie sehen daher falsch aus, bis "
                            "„Nach sRGB umwandeln“ das Bild umgewandelt hat.");
    foreign.kind = Case::linear;
    CHECK(note() == other + "Das Bild sieht linear aus, und die Tonwertkurve eines Profils passt "
                            "nicht zu linearen Daten. Ist das Bild schon gestreckt, wenden Sie "
                            "„Nach sRGB umwandeln“ an.");
    foreign.kind = Case::data_numbers;
    CHECK(note() == other + "Seine Werte sind Datenwerte (DN), die „Nach sRGB umwandeln“ nicht "
                            "annimmt: Skalieren Sie das Bild zuerst auf 0 bis 1.");
    const std::string file = "Das Bild hat ein anderes Farbprofil als sRGB: ohne Namen. Die "
                             "exportierte Datei gibt sRGB an, daher sehen ihre Farben falsch aus. ";
    CHECK(exported() == file + "Wenden Sie „Nach sRGB umwandeln“ an, sobald das Bild gestreckt "
                               "ist, und exportieren Sie es erneut.");
    foreign.kind = Case::not_convertible;
    foreign.profile.kind = ColourProfileKind::not_convertible;
    const std::vector<std::pair<ColourProfileProblem, std::string>> reasons{
        {ColourProfileProblem::damaged,
         "Das Profil ist beschädigt: Ein Teil fehlt oder ist nicht lesbar."},
        {ColourProfileProblem::version,
         "Starbench liest die Versionen 2 und 4 des Formats, das Profil hat eine andere."},
        {ColourProfileProblem::colour_space,
         "Das Profil beschreibt andere Farben als RGB, etwa CMYK oder Grau."},
        {ColourProfileProblem::tables,
         "Das Profil rechnet mit Tabellen um, die Starbench nicht liest."},
        {ColourProfileProblem::connection_space,
         "Das Profil rechnet nicht nach CIE XYZ um, was Starbench braucht."},
        {ColourProfileProblem::incomplete,
         "Dem Profil fehlt eine Grundfarbe oder eine Tonwertkurve."},
        {ColourProfileProblem::curve, "Eine Tonwertkurve des Profils ist nicht verwendbar."},
        {ColourProfileProblem::colorants,
         "Die Grundfarben des Profils spannen keinen Farbraum auf."}};
    for (const auto& [problem, reason] : reasons) {
        foreign.profile.problem = problem;
        CHECK(note() == "M31 hat ein Farbprofil, das „Nach sRGB umwandeln“ nicht umwandeln kann: "
                        "ohne Namen. " +
                            reason);
        CHECK(exported() ==
              file + "„Nach sRGB umwandeln“ kann das Bild nicht umwandeln. " + reason);
    }
}
#endif
