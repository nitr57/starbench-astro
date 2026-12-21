// SPDX-License-Identifier: GPL-3.0-or-later

// Continuum Subtraction in the program: its entry in the Channels group; its process window
// without a preview, whose continuum image is a list of the open images; a run that reads the
// continuum image among the open images, whose step the history keeps with the weights measured,
// and whose panel shows the measurement with a plot; undo; and apply_process of the MCP tools,
// which returns the measurement.

#include "app_test_support.h"
#include "continuum_panel.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "parameter_form.h"
#include "process_window.h"
#include "star_field_support.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/continuum.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QThreadPool>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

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

const Process& continuum() {
    return *starbench::find_process(starbench::continuum_subtraction_identifier);
}

/// A main window with two images of one star field open: "ha", whose stars are 0.2 times those
/// of "red", on a sky of its own, the active one at first.
struct Fixture {
    explicit Fixture(const char* name)
        : directory(starbench::test::fresh_directory(std::string("app_continuum_") + name)),
          settings(QStringLiteral("continuum-") + QString::fromLatin1(name)) {
        std::vector<starbench::test::FieldStar> stars =
            starbench::test::star_field(384, 288, 140, 5, 0.0, 1.0, 8.0);
        starbench::test::FrameSettings frame;
        frame.width = 384;
        frame.height = 288;
        frame.noise = 0.0005;
        frame.sky = 0.05;
        frame.seed = 1;
        red = starbench::test::render_frame(stars, frame);
        for (starbench::test::FieldStar& star : stars) {
            star.flux *= 0.2;
        }
        frame.sky = 0.02;
        frame.seed = 2;
        ha = starbench::test::render_frame(stars, frame);
        starbench::save_image(ha, directory / "ha.fits");
        starbench::save_image(red, directory / "red.fits");
        window.set_confirm_discard(false);
        window.resize(1366, 900);
        window.show();
        window.open_files({path_text("ha.fits"), path_text("red.fits")});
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

    [[nodiscard]] ImageSession& session(const QString& name) const {
        const auto windows = window.image_windows();
        const auto found = std::find_if(windows.begin(), windows.end(), [&](ImageWindow* each) {
            return each->session().name() == name;
        });
        REQUIRE(found != windows.end());
        return (*found)->session();
    }

    std::filesystem::path directory;
    Image ha;
    Image red;
    QThreadPool pool;
    TestSettings settings;
    MainWindow window{pool, settings.settings};
};

} // namespace

TEST_CASE("continuum subtraction: the entry, the window and a run that shows what it measured",
          "[app][continuum_subtraction]") {
    Fixture fixture("window");
    starbench::app::ToolPanel& panel = fixture.window.tool_panel();
    panel.set_search(QStringLiteral("narrowband"));
    const auto listed = panel.listed();
    CHECK(std::any_of(listed.begin(), listed.end(), [](const auto& entry) {
        return entry.identifier() == starbench::continuum_subtraction_identifier;
    }));
    panel.set_search(QString());

    ProcessWindow* opened = fixture.window.open_process_window(continuum());
    REQUIRE(opened != nullptr);
    ProcessWindow& process_window = *opened;
    ImageSession& ha = fixture.session(QStringLiteral("ha"));
    process_window.set_active_session(&ha);
    CHECK(process_window.preview_box()->isHidden());
    CHECK_FALSE(starbench::app::suits_adjustment_layer(continuum().declaration()));
    starbench::app::ContinuumPanel* continuum_panel = process_window.continuum_panel();
    REQUIRE(continuum_panel != nullptr);
    CHECK(continuum_panel->plot()->isHidden());

    // The continuum image is chosen among the open images.
    auto* box = process_window.findChild<QComboBox*>(QStringLiteral("continuum"));
    REQUIRE(box != nullptr);
    REQUIRE(box->findData(QStringLiteral("red")) >= 0);
    box->setCurrentIndex(box->findData(QStringLiteral("red")));
    CHECK(process_window.form().parameters().text("continuum") == "red");

    const std::size_t steps = ha.document().history().size();
    REQUIRE(process_window.apply_button()->isEnabled());
    process_window.apply_button()->click();
    REQUIRE(wait_until([&] { return !ha.busy(); }));
    INFO(process_window.message_label()->text().toStdString());
    const auto& history = ha.document().history();
    REQUIRE(history.size() == steps + 1);
    const ParameterSet kept = history.back().process->parameter_set(continuum());
    CHECK(kept.choice("weights") == "given");
    CHECK(kept.text("continuum") == "red");

    // The panel shows the weight and the plot of the stars.
    REQUIRE(continuum_panel->findings() != nullptr);
    const double weight = continuum_panel->findings()->report.candidates.at(0).weight;
    CHECK(std::abs(weight - 0.2) < 0.01);
    CHECK(continuum_panel->summary()->text().contains(QStringLiteral("red: weight")));
    CHECK_FALSE(continuum_panel->plot()->isHidden());
    CHECK(continuum_panel->plot()->points() >= 10);

    // The stars are gone: what is left is near the sky of ha.
    const Image& now = *ha.document().layer_at(0).pixels();
    double largest = 0.0;
    for (std::size_t y = 10; y + 10 < now.height(); ++y) {
        for (std::size_t x = 10; x + 10 < now.width(); ++x) {
            largest = std::max(largest, std::abs(static_cast<double>(now.at(x, y, 0)) - 0.02));
        }
    }
    CHECK(largest < 0.02);

    // Undo gives the image back; redo the result, which the history kept.
    const Image result = now;
    REQUIRE(ha.undo(nullptr));
    REQUIRE(wait_until([&] { return !ha.busy(); }));
    const Image& undone = *ha.document().layer_at(0).pixels();
    CHECK(
        std::equal(undone.samples().begin(), undone.samples().end(), fixture.ha.samples().begin()));
    REQUIRE(ha.redo(nullptr));
    REQUIRE(wait_until([&] { return !ha.busy(); }));
    const Image& again = *ha.document().layer_at(0).pixels();
    CHECK(std::equal(again.samples().begin(), again.samples().end(), result.samples().begin()));
}

TEST_CASE("continuum subtraction: apply_process of the MCP tools returns what it measured",
          "[app][continuum_subtraction][mcp]") {
    Fixture fixture("mcp");
    starbench::app::MainWindowWorkspace workspace{fixture.window, fixture.pool};
    starbench::app::McpTools tools{workspace};
    const McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                           QStringLiteral("2026-07-28")};
    int id = -1;
    for (const auto& image : workspace.images()) {
        if (image.session->name() == QStringLiteral("ha")) {
            id = image.id;
        }
    }
    REQUIRE(id >= 0);
    auto result = std::make_shared<std::optional<McpToolResult>>();
    tools.call(QStringLiteral("apply_process"),
               {{QStringLiteral("image"), id},
                {QStringLiteral("process"), QStringLiteral("continuum_subtraction")},
                {QStringLiteral("parameters"),
                 QJsonObject{{QStringLiteral("continuum"), QStringLiteral("red")}}}},
               client, [result](McpToolResult value) { *result = value; });
    REQUIRE(wait_until([&] { return result->has_value(); }));
    REQUIRE_FALSE((*result)->error);
    const QJsonObject applied = (*result)->structured.toObject();
    CHECK(applied.value(QStringLiteral("parameters"))
              .toObject()
              .value(QStringLiteral("weights"))
              .toString() == QStringLiteral("given"));
    const QJsonObject found = applied.value(QStringLiteral("continuum")).toObject();
    const QJsonArray candidates = found.value(QStringLiteral("candidates")).toArray();
    REQUIRE(candidates.size() == 1);
    const QJsonObject candidate = candidates.at(0).toObject();
    CHECK(candidate.value(QStringLiteral("image")).toString() == QStringLiteral("red"));
    CHECK(candidate.value(QStringLiteral("channel")).toString() == QStringLiteral("grey"));
    CHECK(std::abs(candidate.value(QStringLiteral("weight")).toDouble() - 0.2) < 0.01);
    CHECK(found.value(QStringLiteral("stars")).toObject().value(QStringLiteral("used")).toInt() >=
          10);
    CHECK(found.value(QStringLiteral("alignment")).toArray().size() == 1);
}
