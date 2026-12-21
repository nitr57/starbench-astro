// SPDX-License-Identifier: GPL-3.0-or-later

// The window of Pixel Math with other images: the open images of the target's size in the list
// of its expression editor, correctly quoted; the problem line for a name that is not open, that
// vanishes or changes size; the note for the target itself; the preview and the step with other
// images; a new image that leaves the target and its history as they are; and the adjustment
// layer, which reads no other image.

#include "app_test_support.h"
#include "compute_devices.h"
#include "expression_editor.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "parameter_form.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/pixel_math_images.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QThreadPool>
#include <QTreeWidget>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>

using starbench::Image;
using starbench::app::ExpressionEditor;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// A one-channel image within 0 to 1.
Image mono(std::size_t width, std::size_t height, unsigned seed) {
    const Image full = starbench::app::test::linear_image(width, height, 3, seed);
    Image image(width, height, 1);
    const auto plane = full.plane(seed % 3);
    std::transform(plane.begin(), plane.end(), image.plane(0).begin(),
                   [](float sample) { return std::clamp(sample, 0.0F, 1.0F); });
    return image;
}

ImageWindow* window_named(const MainWindow& window, const QString& name) {
    for (ImageWindow* image_window : window.image_windows()) {
        if (image_window->session().name() == name) {
            return image_window;
        }
    }
    return nullptr;
}

/// A name with a quotation mark and brackets.
const QString odd_name = QStringLiteral("say \"hi\" [2]");

struct Workspace {
    explicit Workspace(const char* name)
        : directory(starbench::test::fresh_directory(name)), settings(QString::fromLatin1(name)),
          window(pool, settings.settings) {
        window.set_confirm_discard(false);
        window.resize(1366, 768);
        window.show();
        starbench::save_image(mono(48, 32, 3), directory / "Ha.fits");
        starbench::save_image(mono(48, 32, 4), directory / "OIII.fits");
        starbench::save_image(mono(48, 32, 5), directory / (odd_name.toStdString() + ".fits"));
        starbench::save_image(starbench::app::test::linear_image(48, 32, 3, 6),
                              directory / "M42.fits");
        starbench::save_image(mono(30, 20, 7), directory / "small.fits");
        QStringList files;
        for (const char* file : {"OIII.fits", "M42.fits", "small.fits", "Ha.fits"}) {
            files << QString::fromStdString((directory / file).string());
        }
        files.insert(
            2, QString::fromStdString((directory / (odd_name.toStdString() + ".fits")).string()));
        window.open_files(files);
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 5);
    }

    [[nodiscard]] ImageWindow& named(const QString& name) const {
        ImageWindow* found = window_named(window, name);
        REQUIRE(found != nullptr);
        return *found;
    }

    std::filesystem::path directory;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window;
};

ProcessWindow& pixel_math_window(Workspace& workspace, const QString& target) {
    workspace.window.activate(&workspace.named(target));
    ProcessWindow* process_window =
        workspace.window.open_process_window(starbench::app::test::process("pixel_math"));
    REQUIRE(process_window != nullptr);
    REQUIRE(process_window->target() == &workspace.named(target).session());
    return *process_window;
}

ExpressionEditor& editor(const ProcessWindow& window) {
    auto* found = window.findChild<ExpressionEditor*>(QStringLiteral("expression"));
    REQUIRE(found != nullptr);
    return *found;
}

void set_expression(ProcessWindow& window, const std::string& text) {
    starbench::ParameterSet parameters = window.form().parameters();
    parameters.set("expression", text);
    window.form().set_parameters(parameters);
}

QString problem(const ProcessWindow& window) {
    return window.problem_label()->isHidden() ? QString() : window.problem_label()->text();
}

/// The entries of the group of open images in the editor's list: (text, help) pairs.
QList<std::pair<QString, QString>> open_images(const ExpressionEditor& editor) {
    QList<std::pair<QString, QString>> entries;
    QTreeWidget* tree = editor.reference();
    REQUIRE(tree != nullptr);
    REQUIRE(tree->topLevelItemCount() > 0);
    QTreeWidgetItem* group = tree->topLevelItem(0);
    CHECK(group->text(0) == QStringLiteral("Open images of this size"));
    for (int i = 0; i < group->childCount(); ++i) {
        entries << std::pair{group->child(i)->text(0), group->child(i)->text(1)};
    }
    return entries;
}

QString reference(const QString& name) {
    return QString::fromStdString(starbench::pixel_math_image_reference(name.toStdString()));
}

} // namespace

TEST_CASE("pixel math: the editor lists the open images of the target's size, quoted",
          "[app][pixel_math]") {
    Workspace workspace("app_pixel_math_list");
    ProcessWindow& window = pixel_math_window(workspace, QStringLiteral("Ha"));
    ExpressionEditor& expression = editor(window);

    // Alphabetical, case ignored; the image of another size is not offered.
    const auto entries = open_images(expression);
    REQUIRE(entries.size() == 4);
    CHECK(entries[0].first == QStringLiteral("image(\"Ha\")"));
    CHECK(entries[0].second.contains(QStringLiteral("the target itself")));
    CHECK(entries[1].first == QStringLiteral("image(\"M42\")"));
    CHECK(entries[1].second == QStringLiteral("colour"));
    CHECK(entries[2].first == QStringLiteral("image(\"OIII\")"));
    CHECK(entries[2].second == QStringLiteral("grey"));
    CHECK(entries[3].first == QStringLiteral("image(\"say \"\"hi\"\" [2]\")"));

    // A double click writes the reference as it is at the cursor; it reads back as the name.
    expression.set_text("v + ");
    QTextCursor cursor = expression.text_edit()->textCursor();
    cursor.movePosition(QTextCursor::End);
    expression.text_edit()->setTextCursor(cursor);
    emit expression.reference()->itemActivated(expression.reference()->topLevelItem(0)->child(3),
                                               0);
    CHECK(expression.text_edit()->toPlainText() ==
          QStringLiteral("v + image(\"say \"\"hi\"\" [2]\")"));
    CHECK_FALSE(expression.text_edit()->textCursor().hasSelection());
    REQUIRE(wait_until([&] { return !expression.change_pending(); }));
    CHECK(window.form().parameters().text("expression") ==
          "v + " + reference(odd_name).toStdString());
    CHECK(problem(window).isEmpty());
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));

    // The target itself is read as it was; the problem line notes it without a problem.
    set_expression(window, "v + image(\"Ha\")");
    REQUIRE(wait_until([&] {
        return window.problem_label()->text().contains(QStringLiteral("names the target itself"));
    }));
    CHECK(window.apply_button()->isEnabled());

    // A name that is not open, and an open image of another size.
    set_expression(window, "v + image(\"SII\")");
    REQUIRE(wait_until([&] { return !window.apply_button()->isEnabled(); }));
    CHECK(problem(window) ==
          QStringLiteral("Cannot apply: Pixel Math: there is no image SII to read."));
    set_expression(window, "v + image(\"small\")");
    REQUIRE(wait_until([&] {
        return problem(window).contains(QStringLiteral("the image small is 30 x 20 pixels"));
    }));

    // A colour image in a grey target needs a channel.
    set_expression(window, "v + image(\"M42\")");
    REQUIRE(wait_until(
        [&] { return problem(window).contains(QStringLiteral("name one of its channels")); }));
    set_expression(window, "v + image(\"M42\", g)");
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));

    // An image that is renamed, or closed, while the window is open.
    set_expression(window, "v * image(\"OIII\")");
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));
    workspace.named(QStringLiteral("OIII")).session().set_name(QStringLiteral("O3"), true);
    REQUIRE(wait_until([&] { return !window.apply_button()->isEnabled(); }));
    CHECK(problem(window) ==
          QStringLiteral("Cannot apply: Pixel Math: there is no image OIII to read."));
    CHECK(open_images(expression)[2].first == QStringLiteral("image(\"O3\")"));
    set_expression(window, "v * image(\"O3\")");
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));
    workspace.window.close_image_window(&workspace.named(QStringLiteral("O3")));
    REQUIRE(wait_until([&] { return !window.apply_button()->isEnabled(); }));
    CHECK(problem(window) ==
          QStringLiteral("Cannot apply: Pixel Math: there is no image O3 to read."));
    REQUIRE(wait_until([&] { return open_images(expression).size() == 3; }));
}

TEST_CASE("pixel math: an image that changes size while the window is open is named",
          "[app][pixel_math]") {
    Workspace workspace("app_pixel_math_resized");
    ProcessWindow& window = pixel_math_window(workspace, QStringLiteral("Ha"));
    set_expression(window, "max(v, image(\"OIII\"))");
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));
    ImageSession& oiii = workspace.named(QStringLiteral("OIII")).session();
    // Resampled to half of each side (the default).
    const starbench::Process& resample = starbench::app::test::process("resample");
    QObject owner;
    REQUIRE(oiii.apply(&owner, resample, resample.default_parameters(),
                       starbench::app::ComputeDevices::cpu()));
    REQUIRE(wait_until([&] { return !oiii.busy() && oiii.document().width() == 24; }));
    REQUIRE(wait_until([&] { return !window.apply_button()->isEnabled(); }));
    CHECK(problem(window) == QStringLiteral("Cannot apply: Pixel Math: the image OIII is 24 x 16 "
                                            "pixels, and "
                                            "the image it acts on 48 x 32. The images must have "
                                            "the same size: register them onto each other first, "
                                            "and crop them alike."));
    REQUIRE(oiii.undo(&owner));
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));
}

TEST_CASE("pixel math: the preview and the step read other images", "[app][pixel_math]") {
    Workspace workspace("app_pixel_math_step");
    ProcessWindow& window = pixel_math_window(workspace, QStringLiteral("Ha"));
    ImageSession& session = workspace.named(QStringLiteral("Ha")).session();
    const Image before = *session.image();
    const Image oiii = *workspace.named(QStringLiteral("OIII")).session().image();
    set_expression(window, "(v + image(\"OIII\")) / 2");
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));

    // The preview reads the other image too.
    REQUIRE(window.preview_box()->isEnabled());
    window.set_preview(true);
    REQUIRE(wait_until([&] {
        const auto shown = session.shown();
        return shown.preview_result || shown.preview_failed;
    }));
    CHECK_FALSE(session.shown().preview_failed);
    window.set_preview(false);

    window.apply_button()->click();
    REQUIRE(
        wait_until([&] { return !session.busy() && session.document().history().size() == 1; }));
    const auto& step = session.document().history().back();
    REQUIRE(step.process);
    CHECK(step.process->parameter_set(starbench::app::test::process("pixel_math"))
              .text("expression") == "(v + image(\"OIII\")) / 2");
    const Image& result = *session.image();
    for (std::size_t i = 0; i < result.samples().size(); i += 97) {
        CHECK(result.samples()[i] == static_cast<float>((static_cast<double>(before.samples()[i]) +
                                                         static_cast<double>(oiii.samples()[i])) /
                                                        2.0));
    }

    // Pixel Math is an adjustment layer without other images, and not with them.
    CHECK(starbench::app::suits_adjustment_layer(
        starbench::app::test::process("pixel_math").declaration()));
    starbench::ParameterSet reading = window.form().parameters();
    QObject owner;
    CHECK_FALSE(
        session.add_adjustment_layer(&owner, starbench::app::test::process("pixel_math"), reading));
    reading.set("expression", std::string("v * 0.5"));
    CHECK(
        session.add_adjustment_layer(&owner, starbench::app::test::process("pixel_math"), reading));
}

TEST_CASE("pixel math: a new image leaves the target and its history as they are",
          "[app][pixel_math]") {
    Workspace workspace("app_pixel_math_new_image");
    ProcessWindow& window = pixel_math_window(workspace, QStringLiteral("Ha"));
    ImageSession& session = workspace.named(QStringLiteral("Ha")).session();
    const Image before = *session.image();
    const Image oiii = *workspace.named(QStringLiteral("OIII")).session().image();
    REQUIRE(window.result_box() != nullptr);
    window.result_box()->setCurrentIndex(1);
    REQUIRE(window.makes_new_image());

    // In place the grey target takes one value; a new image takes three.
    set_expression(window, "by_channel(image(\"Ha\"), (image(\"Ha\") + image(\"OIII\")) / 2, "
                           "image(\"OIII\"))");
    REQUIRE(wait_until([&] { return window.apply_button()->isEnabled(); }));
    const auto count = workspace.window.image_windows().size();
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return workspace.window.image_windows().size() == count + 1; }));
    ImageWindow* made = workspace.window.active_image_window();
    REQUIRE(made != nullptr);
    CHECK(made->session().name() == QStringLiteral("Ha_pixel_math"));
    CHECK(made->session().start_text().contains(QStringLiteral("the Pixel Math result of Ha")));
    const Image& palette = *made->session().image();
    REQUIRE(palette.channels() == 3);
    for (std::size_t i = 0; i < before.samples().size(); i += 89) {
        CHECK(palette.plane(0)[i] == before.samples()[i]);
        CHECK(palette.plane(2)[i] == oiii.samples()[i]);
    }
    REQUIRE(wait_until([&] {
        return window.message_label()->text().startsWith(QStringLiteral("Made Ha_pixel_math"));
    }));
    CHECK(session.document().history().empty());
    CHECK(starbench::test::identical(*session.image(), before));

    // The same expression changing the grey target is refused, and the target stays as it is.
    // The new image became the active one; the window follows it, so Ha is made active again.
    workspace.window.activate(&workspace.named(QStringLiteral("Ha")));
    REQUIRE(window.target() == &session);
    window.result_box()->setCurrentIndex(0);
    REQUIRE_FALSE(window.makes_new_image());
    window.apply_button()->click();
    REQUIRE(wait_until([&] {
        return !session.busy() &&
               window.message_label()->text().contains(QStringLiteral("'by_channel' has 3 values"));
    }));
    CHECK(session.document().history().empty());
}
