// SPDX-License-Identifier: GPL-3.0-or-later

// Linear Fit in the program: its entry in the Colour group; its process window without a preview,
// whose Reference image is a list of the open images, listed again when it opens; a run that
// reads the reference among the open images and whose step the history keeps with the fitted
// lines, which go to the console; the refusals of a reference that is not chosen or not open; a
// process icon, which keeps the reference's name and fits again; no adjustment layer; and
// apply_process of the MCP tools, which returns the lines.

#include "app_test_support.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "process_icon_handle.h"
#include "process_icon_workspace.h"
#include "process_icons.h"
#include "process_window.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/image_io.h>
#include <starbench/reference_fit.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QThreadPool>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::app::ImageSession;
using starbench::app::ImageWindow;
using starbench::app::MainWindow;
using starbench::app::McpClient;
using starbench::app::McpToolResult;
using starbench::app::ProcessWindow;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

const Process& linear_fit() { return *starbench::find_process(starbench::linear_fit_identifier); }

/// The image (field - offset) / scale in every channel.
Image line_of(const Image& field, double offset, double scale) {
    Image image = field;
    for (float& sample : image.samples()) {
        sample = static_cast<float>((static_cast<double>(sample) - offset) / scale);
    }
    return image;
}

/// A main window with two images of one field open: "oiii", whose levels are those of "ha" by
/// the line -0.001 + 2.5 x, and "ha", the active one at first.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_linear_fit_") + name)),
          settings(QStringLiteral("linear-fit-") + QString::fromLatin1(name)) {
        field = starbench::app::test::linear_image(96, 64, 3, 4);
        target = line_of(field, -0.001, 2.5);
        starbench::save_image(target, directory / "oiii.fits");
        starbench::save_image(field, directory / "ha.fits");
        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        window.open_files({path_text("oiii.fits"), path_text("ha.fits")});
        REQUIRE(wait_until([&] { return window.files_opening() == 0; }));
        REQUIRE(window.image_windows().size() == 2);
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;
    Fixture(Fixture&&) = delete;
    Fixture& operator=(Fixture&&) = delete;

    [[nodiscard]] QString path_text(const char* file) const {
        return QString::fromStdString((directory / file).string());
    }

    /// The window of the image with the name.
    [[nodiscard]] ImageWindow& image(const QString& name) const {
        const auto windows = window.image_windows();
        const auto found = std::find_if(windows.begin(), windows.end(), [&](ImageWindow* each) {
            return each->session().name() == name;
        });
        REQUIRE(found != windows.end());
        return **found;
    }
    [[nodiscard]] ImageSession& oiii() const { return image(QStringLiteral("oiii")).session(); }

    /// A process window of Linear Fit pinned to oiii.
    ProcessWindow& open() {
        ProcessWindow* opened = window.open_process_window(linear_fit());
        REQUIRE(opened != nullptr);
        opened->set_active_session(&oiii());
        return *opened;
    }

    /// Clicks Apply and waits until the step has ended.
    void apply(ProcessWindow& process_window) {
        REQUIRE(process_window.apply_button()->isEnabled());
        process_window.apply_button()->click();
        REQUIRE(wait_until([&] { return !oiii().busy(); }));
    }

    std::filesystem::path directory;
    Image field;
    Image target;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

QComboBox& reference_box(ProcessWindow& process_window) {
    auto* box = process_window.findChild<QComboBox*>(QStringLiteral("reference"));
    REQUIRE(box != nullptr);
    return *box;
}

QStringList items(const QComboBox& box) {
    QStringList texts;
    for (int i = 0; i < box.count(); ++i) {
        texts << box.itemText(i);
    }
    return texts;
}

} // namespace

TEST_CASE("linear fit: the entry and its window, which chooses the reference among the open "
          "images",
          "[app][linear_fit]") {
    Fixture fixture("window");
    starbench::app::ToolPanel& panel = fixture.window.tool_panel();
    panel.set_search(QStringLiteral("Linear Fit"));
    const auto listed = panel.listed();
    CHECK(std::any_of(listed.begin(), listed.end(), [](const auto& entry) {
        return entry.identifier() == starbench::linear_fit_identifier;
    }));
    panel.set_search(QString());

    ProcessWindow& process_window = fixture.open();
    CHECK(process_window.preview_box()->isHidden());
    CHECK_FALSE(process_window.preview_box()->isEnabled());
    CHECK_FALSE(starbench::app::suits_adjustment_layer(linear_fit().declaration()));

    // No reference chosen: "None", and the open images in alphabetical order.
    QComboBox& box = reference_box(process_window);
    CHECK(items(box) ==
          QStringList({QStringLiteral("None"), QStringLiteral("ha"), QStringLiteral("oiii")}));
    CHECK(process_window.form().parameters().text("reference").empty());
    box.setCurrentIndex(box.findData(QStringLiteral("ha")));
    CHECK(process_window.form().parameters().text("reference") == "ha");

    // An image opened after the window is listed when the list opens; a name that is not open
    // is kept.
    starbench::save_image(fixture.field, fixture.directory / "sii.fits");
    fixture.window.open_files({fixture.path_text("sii.fits")});
    REQUIRE(wait_until([&] { return fixture.window.files_opening() == 0; }));
    box.showPopup();
    box.hidePopup();
    CHECK(items(box) ==
          QStringList({QStringLiteral("ha"), QStringLiteral("oiii"), QStringLiteral("sii")}));
    CHECK(box.currentText() == QStringLiteral("ha"));
    ParameterSet parameters = process_window.form().parameters();
    parameters.set("reference", std::string("M42 Ha"));
    process_window.form().set_parameters(parameters);
    CHECK(box.currentText() == QStringLiteral("M42 Ha (not open)"));
    CHECK(process_window.form().parameters().text("reference") == "M42 Ha");
}

TEST_CASE("linear fit: a run reads the reference, and the history keeps the lines",
          "[app][linear_fit]") {
    Fixture fixture("run");
    ProcessWindow& process_window = fixture.open();
    const std::size_t steps = fixture.oiii().document().history().size();

    // Not chosen, and not open: refused, the image unchanged.
    fixture.apply(process_window);
    CHECK(fixture.oiii().document().history().size() == steps);
    CHECK(process_window.message_label()->text().contains(QStringLiteral("choose the image")));
    ParameterSet parameters = process_window.form().parameters();
    parameters.set("reference", std::string("sii"));
    process_window.form().set_parameters(parameters);
    fixture.apply(process_window);
    CHECK(fixture.oiii().document().history().size() == steps);
    CHECK(
        process_window.message_label()->text().contains(QStringLiteral("sii, which is not open")));

    // Fitted to ha, by its name in any case.
    parameters.set("reference", std::string("HA"));
    process_window.form().set_parameters(parameters);
    const std::size_t lines = fixture.window.log().entries().size();
    fixture.apply(process_window);
    INFO(process_window.message_label()->text().toStdString());
    const auto& history = fixture.oiii().document().history();
    REQUIRE(history.size() == steps + 1);
    REQUIRE(history.back().process);
    const ParameterSet kept = history.back().process->parameter_set(linear_fit());
    CHECK(kept.choice("functions") == "given");
    CHECK(kept.text("reference") == "HA");
    const starbench::LinearFitResult fit =
        starbench::fit_linear(fixture.target, fixture.field, 0.0, 0.92);
    CHECK(kept.text("given_functions") == starbench::linear_functions_text(fit.channels));
    CHECK(fit.channels[0].scale == Catch::Approx(2.5).epsilon(1e-4));
    Image expected = fixture.target;
    linear_fit().apply(expected, kept);
    const Image& now = *fixture.oiii().document().layer_at(0).pixels();
    CHECK(std::equal(now.samples().begin(), now.samples().end(), expected.samples().begin()));
    CHECK(process_window.message_label()->text().contains(QStringLiteral("given_functions=")));
    // The lines go to the console as information.
    bool red_line = false;
    for (std::size_t i = lines; i < fixture.window.log().entries().size(); ++i) {
        const starbench::app::LogEntry& entry = fixture.window.log().entries()[i];
        if (entry.text.contains(QStringLiteral("The red channel: y = "))) {
            red_line = entry.level == starbench::app::LogLevel::info;
        }
    }
    CHECK(red_line);

    // Undo and redo need the reference no more: closed, the step comes back the same.
    fixture.image(QStringLiteral("ha")).parentWidget()->close();
    REQUIRE(wait_until([&] { return fixture.window.image_windows().size() == 1; }));
    REQUIRE(fixture.oiii().undo(nullptr));
    REQUIRE(wait_until([&] { return !fixture.oiii().busy(); }));
    REQUIRE(fixture.oiii().redo(nullptr));
    REQUIRE(wait_until([&] { return !fixture.oiii().busy(); }));
    const Image& again = *fixture.oiii().document().layer_at(0).pixels();
    CHECK(std::equal(again.samples().begin(), again.samples().end(), expected.samples().begin()));
}

TEST_CASE("linear fit: a process icon keeps the reference's name and fits again",
          "[app][linear_fit][process_icons]") {
    Fixture fixture("icon");
    ProcessWindow& process_window = fixture.open();
    ParameterSet parameters = process_window.form().parameters();
    parameters.set("reference", std::string("ha"));
    parameters.set("high_limit", 0.9);
    process_window.form().set_parameters(parameters);
    process_window.keep_button()->click();
    starbench::app::ProcessIconWorkspace& icons = fixture.window.process_icons();
    const starbench::app::ProcessIcon icon = icons.icons().entries().back().icon;
    CHECK(icon.parameters.choice("functions") == "fit");
    CHECK(icon.parameters.text("reference") == "ha");
    process_window.parentWidget()->close();
    QApplication::processEvents();

    QSignalSpy finished(&icons, &starbench::app::ProcessIconWorkspace::run_finished);
    const std::size_t steps = fixture.oiii().document().history().size();
    REQUIRE(icons.apply(fixture.oiii(), {icon}));
    REQUIRE(wait_until([&] { return !finished.isEmpty(); }));
    REQUIRE(wait_until([&] { return !fixture.oiii().busy(); }));
    INFO(finished.back().at(1).toString().toStdString());
    CHECK(finished.back().at(0).toBool());
    const auto& history = fixture.oiii().document().history();
    REQUIRE(history.size() == steps + 1);
    const ParameterSet kept = history.back().process->parameter_set(linear_fit());
    CHECK(kept.choice("functions") == "given");
    CHECK(kept.real("high_limit") == 0.9);
    const starbench::LinearFitResult fit =
        starbench::fit_linear(fixture.target, fixture.field, 0.0, 0.9);
    CHECK(kept.text("given_functions") == starbench::linear_functions_text(fit.channels));
}

TEST_CASE("linear fit: apply_process of the MCP tools reads an open image and returns the lines",
          "[app][linear_fit][mcp]") {
    Fixture fixture("mcp");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    int id = -1;
    for (const auto& image : workspace.images()) {
        if (image.session->name() == QStringLiteral("oiii")) {
            id = image.id;
        }
    }
    REQUIRE(id >= 0);
    auto result = std::make_shared<std::optional<McpToolResult>>();
    tools.call(QStringLiteral("apply_process"),
               {{QStringLiteral("image"), id},
                {QStringLiteral("process"), QStringLiteral("linear_fit")},
                {QStringLiteral("parameters"),
                 QJsonObject{{QStringLiteral("reference"), QStringLiteral("ha")}}}},
               client, [result](McpToolResult value) { *result = value; });
    REQUIRE(wait_until([&] { return result->has_value(); }));
    REQUIRE_FALSE((*result)->error);
    const QJsonObject applied = (*result)->structured.toObject();
    CHECK(applied.value(QStringLiteral("parameters"))
              .toObject()
              .value(QStringLiteral("functions"))
              .toString() == QStringLiteral("given"));
    const QJsonObject found = applied.value(QStringLiteral("found")).toObject();
    CHECK(found.value(QStringLiteral("reference")).toString() == QStringLiteral("ha"));
    const QJsonArray channels = found.value(QStringLiteral("channels")).toArray();
    REQUIRE(channels.size() == 3);
    CHECK(channels.at(0).toObject().value(QStringLiteral("scale")).toDouble() ==
          Catch::Approx(2.5).epsilon(1e-4));

    // A reference that is not open is refused with the reason.
    result->reset();
    tools.call(QStringLiteral("apply_process"),
               {{QStringLiteral("image"), id},
                {QStringLiteral("process"), QStringLiteral("linear_fit")},
                {QStringLiteral("parameters"),
                 QJsonObject{{QStringLiteral("reference"), QStringLiteral("nothing")}}}},
               client, [result](McpToolResult value) { *result = value; });
    REQUIRE(wait_until([&] { return result->has_value(); }));
    CHECK((*result)->error);
    const QString refusal =
        (*result)->content.last().toObject().value(QStringLiteral("text")).toString();
    CHECK(refusal.startsWith(QStringLiteral("linear_fit was not applied: reference: ")));
    CHECK(refusal.contains(QStringLiteral("\"nothing\"")));
    CHECK(refusal.contains(QStringLiteral("list_images")));
}
