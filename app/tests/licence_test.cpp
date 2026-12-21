// SPDX-License-Identifier: GPL-3.0-or-later

// The acceptance of licence agreements of external tools in the program: the dialog (the product,
// the full agreement of the installation, its file and site, Decline the default), no agreement
// found, revised terms, the process window's Apply, process icons, the External Tools tab with
// its state, review and withdrawal, and the MCP server, which cannot accept for the user. The
// fake tool plays StarNet2 from a folder with an invented agreement; acceptances are kept in the
// memory of the tests (test_main.cpp).

#include "app_test_support.h"
#include "compute_devices.h"
#include "external_tools_panel.h"
#include "file_io.h"
#include "licence_dialog.h"
#include "main_window.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "process_icon_file.h"
#include "process_icon_workspace.h"
#include "process_window.h"
#include "test_support.h"

#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QComboBox>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QThreadPool>
#include <QTimer>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

using starbench::LicenceState;
using starbench::app::ExternalToolsPanel;
using starbench::app::LicenceAnswer;
using starbench::app::ProcessWindow;
using starbench::app::to_qstring;
using starbench::app::test::LicenceAnswerer;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

/// An invented agreement; no tool's real terms are part of the tests.
constexpr std::string_view invented_terms =
    "INVENTED TEST AGREEMENT\nThese words stand in for the terms of a tool.\n";

/// StarNet2 played by a copy of the fake tool in a folder of the test, with the invented
/// agreement beside it unless told otherwise; the setting and the acceptance go at the end.
struct InstalledTool {
    explicit InstalledTool(const std::string& name, bool with_agreement = true)
        : folder(starbench::test::fresh_directory("app-licence-" + name) / "StarNet2") {
        std::filesystem::create_directories(folder);
#ifdef _WIN32
        program = folder / "starnet2.exe";
#else
        program = folder / "starnet2";
#endif
        std::filesystem::copy_file(STARBENCH_FAKE_TOOL_PATH, program);
        std::filesystem::permissions(program, std::filesystem::perms::owner_all);
        if (with_agreement) {
            starbench::test::write_file(folder / "LICENSE.txt", invented_terms);
        }
        starbench::app::test::withdraw_licences();
        starbench::set_external_tool_path("starnet", program);
    }
    ~InstalledTool() {
        starbench::set_external_tool_path("starnet", {});
        starbench::app::test::withdraw_licences();
    }
    InstalledTool(const InstalledTool&) = delete;
    InstalledTool& operator=(const InstalledTool&) = delete;
    InstalledTool(InstalledTool&&) = delete;
    InstalledTool& operator=(InstalledTool&&) = delete;

    std::filesystem::path folder;
    std::filesystem::path program;
};

LicenceState state() { return starbench::external_tool_licence("starnet").state; }

QString shown(const std::filesystem::path& path) {
    return starbench::app::to_qstring(path.string());
}

template <typename Widget> Widget* child(const QWidget& parent, const QString& name) {
    auto* widget = parent.findChild<Widget*>(name);
    REQUIRE(widget != nullptr);
    return widget;
}

} // namespace

TEST_CASE("licences: the dialog shows the agreement, and only Accept accepts",
          "[app][external][licence]") {
    const InstalledTool tool("dialog");
    REQUIRE(state() == LicenceState::not_accepted);

    // Declined: the product, the whole agreement, its file and the official site were shown,
    // with Decline the default; nothing is accepted.
    LicenceAnswerer answerer(false);
    CHECK(starbench::app::ask_for_licence(nullptr, "starnet") == LicenceAnswer::declined);
    CHECK(answerer.answered() == 1);
    CHECK(answerer.agreement() == to_qstring(invented_terms));
    CHECK(answerer.labels().contains(QStringLiteral("StarNet2")));
    CHECK(answerer.labels().contains(QStringLiteral("not part of Starbench")));
    CHECK(answerer.labels().contains(QStringLiteral("LICENSE.txt")));
    CHECK(
        answerer.labels().contains(QStringLiteral("https://starnetastro.com/cli-tools/starnet/")));
    CHECK(answerer.decline_default());
    CHECK(answerer.accept_enabled());
    CHECK(state() == LicenceState::not_accepted);

    // Accepted: recorded, and not asked again.
    answerer.set_accept(true);
    CHECK(starbench::app::ask_for_licence(nullptr, "starnet") == LicenceAnswer::may_run);
    CHECK(answerer.answered() == 2);
    CHECK(state() == LicenceState::accepted);
    CHECK(starbench::app::ask_for_licence(nullptr, "starnet") == LicenceAnswer::may_run);
    CHECK(answerer.answered() == 2);
    // A review shows it with Close and changes nothing.
    CHECK(starbench::app::review_licence(nullptr, "starnet") == LicenceAnswer::may_run);
    CHECK(answerer.answered() == 3);
    CHECK(answerer.labels().contains(QStringLiteral("You accepted its licence agreement on")));
    CHECK(state() == LicenceState::accepted);

    // Revised terms are asked again, and say so.
    starbench::test::write_file(tool.folder / "LICENSE.txt", "INVENTED TEST AGREEMENT, revised\n");
    CHECK(state() == LicenceState::terms_changed);
    answerer.set_accept(false);
    CHECK(starbench::app::ask_for_licence(nullptr, "starnet") == LicenceAnswer::declined);
    CHECK(answerer.labels().contains(QStringLiteral("has changed since you accepted it on")));
    CHECK(answerer.agreement() == QStringLiteral("INVENTED TEST AGREEMENT, revised\n"));
    CHECK(state() == LicenceState::terms_changed);

    // Tools that need no acceptance, or whose program is missing, are not asked about.
    CHECK(starbench::app::ask_for_licence(nullptr, "graxpert") == LicenceAnswer::may_run);
    CHECK(starbench::app::ask_for_licence(nullptr, "deepsnr") == LicenceAnswer::may_run);
    CHECK(answerer.answered() == 4);
}

TEST_CASE("licences: missing terms require a file before acceptance", "[app][external][licence]") {
    const InstalledTool tool("none", false);
    starbench::app::LicenceDialog dialog(starbench::external_tool_licence("starnet"));
    CHECK_FALSE(child<QPushButton>(dialog, QStringLiteral("licence_accept"))->isEnabled());
    CHECK(child<QPushButton>(dialog, QStringLiteral("licence_choose"))->isEnabled());
    CHECK(state() == LicenceState::not_accepted);
}

TEST_CASE("licences: shared files are hints and a discovered file can be corrected",
          "[app][external][licence]") {
    const InstalledTool tool("suggestion", false);
    starbench::test::write_file(tool.folder.parent_path() / "LICENSE", "Other terms");
    starbench::app::LicenceDialog hint(starbench::external_tool_licence("starnet"));
    CHECK(child<QLabel>(hint, QStringLiteral("licence_suggestion"))
              ->text()
              .contains(QStringLiteral("LICENSE")));
    CHECK_FALSE(child<QPushButton>(hint, QStringLiteral("licence_accept"))->isEnabled());
    CHECK(child<QPushButton>(hint, QStringLiteral("licence_choose"))->isEnabled());
    starbench::test::write_file(tool.folder / "LICENSE.txt", invented_terms);
    const auto original = tool.folder / "original.txt";
    starbench::test::write_file(original, "Chosen terms");
    starbench::app::test::FileRequests files;
    files.answer.paths << shown(original);
    // Choose a different file on the first display, accept only on the second.
    QTimer answer;
    int displays = 0;
    QObject::connect(&answer, &QTimer::timeout, &answer, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog == nullptr) {
            return;
        }
        ++displays;
        const auto action =
            displays == 1 ? QStringLiteral("licence_choose") : QStringLiteral("licence_accept");
        auto* button = dialog->findChild<QPushButton*>(action);
        if (displays > 2 || button == nullptr || !button->isEnabled()) {
            dialog->reject();
            return;
        }
        button->click();
    });
    answer.start(0);
    CHECK(starbench::app::ask_for_licence(nullptr, "starnet") == LicenceAnswer::may_run);
    answer.stop();
    REQUIRE(files.requests.size() == 1);
    CHECK(files.requests.front().filter.contains(QStringLiteral("LICENSE")));
    CHECK(displays == 2);
    const auto licence = starbench::external_tool_licence("starnet");
    CHECK(licence.state == LicenceState::accepted);
    CHECK(licence.agreement.text == "Chosen terms");
}

TEST_CASE("licences: Apply in the process window shows the agreement first",
          "[app][external][licence][process_window]") {
    const InstalledTool tool("window");
    SessionEnvironment environment;
    const starbench::Image image = starbench::app::test::linear_image(520, 512, 3);
    auto session = environment.session(image);
    starbench::app::ComputeDevices devices;
    ProcessWindow window(starbench::app::test::process("starnet_star_removal"), devices);
    window.show();
    window.set_active_session(session.get());
    // Without keeping the stars, so that the run is one step of the history.
    REQUIRE(window.removed_part_box() != nullptr);
    window.removed_part_box()->setCurrentIndex(0);
    // Not a problem that stops Apply: a note that Apply shows the agreement.
    CHECK(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->isVisible());
    CHECK(window.problem_label()->text() ==
          QStringLiteral("StarNet2 runs only after you have accepted its licence agreement: "
                         "Apply shows it first."));

    // Declined: not applied, and the window says so.
    LicenceAnswerer answerer(false);
    window.apply_button()->click();
    CHECK(answerer.answered() == 1);
    CHECK_FALSE(session->busy());
    CHECK(session->document().history_position() == 0);
    CHECK(window.message_label()->text().contains(
        QStringLiteral("Star Removal (StarNet) was not applied: StarNet2 runs only after you have "
                       "accepted its licence agreement.")));
    CHECK(window.problem_label()->text().startsWith(
        QStringLiteral("You declined the licence agreement of StarNet2, so StarNet2 does not "
                       "run.")));
    CHECK(window.apply_button()->isEnabled());

    // Accepted: the step runs, and the note is gone.
    answerer.set_accept(true);
    window.apply_button()->click();
    CHECK(answerer.answered() == 2);
    REQUIRE(wait_until([&] { return session->document().history_position() == 1; }));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(state() == LicenceState::accepted);
    CHECK_FALSE(window.problem_label()->isVisible());
}

TEST_CASE("licences: a process icon is applied only after acceptance",
          "[app][external][licence][process_icons]") {
    const InstalledTool tool("icon");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("licence-icon"));
    starbench::app::MainWindow window(pool, settings.settings);
    window.show();
    // The window puts the stored choice of programs into effect: none.
    starbench::set_external_tool_path("starnet", tool.program);
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(512, 512, 1));
    starbench::app::ProcessIconWorkspace& workspace = window.process_icons();
    QSignalSpy finished(&workspace, &starbench::app::ProcessIconWorkspace::run_finished);
    const starbench::Process& removal = starbench::app::test::process("starnet_star_removal");
    const starbench::app::ProcessIcon icon{&removal, removal.default_parameters(),
                                           QStringLiteral("Starless"), QPoint(10, 10)};

    LicenceAnswerer answerer(false);
    CHECK_FALSE(workspace.apply(*session, {icon}));
    CHECK(answerer.answered() == 1);
    REQUIRE(finished.size() == 1);
    CHECK_FALSE(finished.at(0).at(0).toBool());
    CHECK(finished.at(0).at(1).toString() ==
          QStringLiteral("The icon \"Starless\" (Star Removal (StarNet)) was not applied: StarNet2 "
                         "runs only after you have accepted its licence agreement."));
    CHECK(session->document().history_position() == 0);

    answerer.set_accept(true);
    CHECK(workspace.apply(*session, {icon}));
    REQUIRE(wait_until([&] { return finished.size() == 2; }));
    CHECK(finished.at(1).at(0).toBool());
    CHECK(answerer.answered() == 2);
}

TEST_CASE("licences: the External Tools tab shows the state, reviews and withdraws",
          "[app][external][licence][settings]") {
    const InstalledTool tool("panel");
    starbench::set_external_tool_path("starnet", {});
    QThreadPool pool;
    TestSettings settings(QStringLiteral("licence-panel"));
    ExternalToolsPanel panel(settings.store, pool);
    panel.show();
    auto* licence = child<QLabel>(panel, QStringLiteral("external_tool_licence_starnet"));
    auto* review = child<QPushButton>(panel, QStringLiteral("external_tool_review_starnet"));
    auto* withdraw = child<QPushButton>(panel, QStringLiteral("external_tool_withdraw_starnet"));
    auto* path = child<QLineEdit>(panel, QStringLiteral("external_tool_path_starnet"));
    // Only the tools that need acceptance have the line.
    CHECK(panel.findChild<QLabel*>(QStringLiteral("external_tool_licence_graxpert")) == nullptr);
    CHECK(panel.findChild<QLabel*>(QStringLiteral("external_tool_licence_deepsnr")) != nullptr);
    CHECK(licence->text().contains(QStringLiteral("once the program is found")));
    CHECK_FALSE(review->isEnabled());
    CHECK_FALSE(withdraw->isEnabled());

    // A path set here and stored with OK shows the agreement; declined, the tab says so.
    LicenceAnswerer answerer(false);
    path->setText(shown(tool.program));
    panel.store();
    CHECK(answerer.answered() == 1);
    CHECK(licence->text().startsWith(QStringLiteral("Licence agreement: declined. StarNet2 does "
                                                    "not run until you accept it")));
    CHECK(review->isEnabled());
    CHECK_FALSE(withdraw->isEnabled());
    // Test runs the program only after acceptance.
    QSignalSpy tested(&panel, &ExternalToolsPanel::tested);
    child<QPushButton>(panel, QStringLiteral("external_tool_test_starnet"))->click();
    REQUIRE(wait_until([&] { return tested.size() == 1; }));
    CHECK(answerer.answered() == 2);
    CHECK(child<QLabel>(panel, QStringLiteral("external_tool_status_starnet"))
              ->text()
              .startsWith(QStringLiteral("Not tested: StarNet2 runs only after")));

    // Accepted through Review Agreement: the date and the file of the terms.
    answerer.set_accept(true);
    review->click();
    CHECK(answerer.answered() == 3);
    CHECK(state() == LicenceState::accepted);
    const std::string date = starbench::external_tool_licence("starnet").acceptance->date;
    CHECK(
        licence->text() ==
        QStringLiteral("Licence agreement: accepted on %1, terms as of %2.")
            .arg(to_qstring(date), shown(std::filesystem::canonical(tool.folder) / "LICENSE.txt")));
    CHECK(withdraw->isEnabled());
    // Storing the same path again does not ask again.
    panel.store();
    CHECK(answerer.answered() == 3);

    // Revised terms.
    starbench::test::write_file(tool.folder / "LICENSE.txt", "INVENTED TEST AGREEMENT, revised\n");
    panel.hide();
    panel.show();
    CHECK(licence->text().startsWith(
        QStringLiteral("Licence agreement: changed since you accepted it on ") + to_qstring(date)));
    CHECK(withdraw->isEnabled());

    // Withdrawn.
    withdraw->click();
    CHECK(state() == LicenceState::not_accepted);
    CHECK(licence->text().startsWith(QStringLiteral("Licence agreement: not accepted.")));
    CHECK_FALSE(withdraw->isEnabled());
}

TEST_CASE("licences: the MCP server cannot accept for the user", "[app][external][licence][mcp]") {
    const InstalledTool tool("mcp");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("licence-mcp"));
    starbench::app::MainWindow window(pool, settings.settings);
    window.show();
    // The window puts the stored choice of programs into effect: none.
    starbench::set_external_tool_path("starnet", tool.program);
    starbench::app::MainWindowWorkspace workspace(window, pool);
    starbench::app::McpTools tools(workspace);
    const starbench::app::McpClient client{QStringLiteral("tester"), QStringLiteral("1.0"),
                                           QStringLiteral("2026-07-28")};
    const auto call = [&](const QString& name, const QJsonObject& arguments) {
        auto result = std::make_shared<std::optional<starbench::app::McpToolResult>>();
        tools.call(name, arguments, client,
                   [result](starbench::app::McpToolResult value) { *result = value; });
        REQUIRE(wait_until([&] { return result->has_value(); }));
        return **result;
    };
    const std::filesystem::path file =
        starbench::test::fresh_directory("app-licence-mcp-image") / "image.fits";
    starbench::save_image(starbench::app::test::linear_image(512, 512, 3), file);
    const starbench::app::McpToolResult opened =
        call(QStringLiteral("open_image"), {{QStringLiteral("path"), shown(file)}});
    REQUIRE_FALSE(opened.error);
    const int id = opened.structured.toObject().value(QStringLiteral("id")).toInt();

    // No dialog opens for the assistant; the refusal says the user must accept.
    LicenceAnswerer answerer(true);
    const starbench::app::McpToolResult refused =
        call(QStringLiteral("apply_process"),
             {{QStringLiteral("image"), id},
              {QStringLiteral("process"), QStringLiteral("starnet_star_removal")}});
    REQUIRE(refused.error);
    const QString text = refused.content.last().toObject().value(QStringLiteral("text")).toString();
    CHECK(text.startsWith(QStringLiteral("starnet_star_removal was not applied: it runs StarNet2, "
                                         "whose licence agreement the user has not accepted")));
    CHECK(text.contains(QStringLiteral("Only the user can accept it, in Starbench")));
    CHECK(text.contains(QStringLiteral("An assistant cannot accept it on the user's behalf")));
    CHECK(answerer.answered() == 0);
    CHECK(state() == LicenceState::not_accepted);

    // Once the user has accepted, the assistant can apply it.
    starbench::app::test::accept_licence("starnet");
    const starbench::app::McpToolResult applied =
        call(QStringLiteral("apply_process"),
             {{QStringLiteral("image"), id},
              {QStringLiteral("process"), QStringLiteral("starnet_star_removal")}});
    CHECK_FALSE(applied.error);
}
