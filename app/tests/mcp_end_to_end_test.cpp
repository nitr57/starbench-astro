// SPDX-License-Identifier: GPL-3.0-or-later

// The MCP server of the main window as a whole: off by default, switched on in Edit › Settings
// or for one run, with a real HTTP client (Qt's) on the loopback interface and a port the
// system chooses: initialize, list the tools, apply a process and look at the result. Also the
// command line options.

#include "app_test_support.h"
#include "command_line.h"
#include "image_session.h"
#include "image_window.h"
#include "log.h"
#include "main_window.h"
#include "mcp_server.h"
#include "mcp_settings.h"
#include "mcp_tools.h"
#include "settings_dialog.h"
#include "test_support.h"

#include <starbench/external_tools.h>
#include <starbench/image_io.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCheckBox>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSemaphore>
#include <QSpinBox>
#include <QTcpServer>
#include <QThreadPool>

#include <atomic>
#include <filesystem>
#include <optional>

using starbench::app::MainWindow;
using starbench::app::McpServer;
using starbench::app::McpSettings;
using starbench::app::parse_command_line;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

using namespace std::chrono_literals;

/// A port that is free now, chosen by the system.
quint16 free_port() {
    QTcpServer probe;
    REQUIRE(probe.listen(QHostAddress::LocalHost, 0));
    return probe.serverPort();
}

/// An HTTP client of the MCP server: Qt's own.
class HttpClient {
  public:
    HttpClient(quint16 port, QByteArray token) : port_(port), token_(std::move(token)) {}

    struct Answer {
        int status = 0;
        QByteArray session;
        QJsonObject body;
    };

    /// A message of revision 2026-07-28, or, with a session (empty before initialize), of the
    /// initialize revisions.
    Answer post(const QJsonObject& message, std::optional<QByteArray> session = std::nullopt) {
        return finish(send(message, std::move(session)));
    }

    /// The same without waiting for the answer: the reply, which the caller may abort.
    QNetworkReply* send(const QJsonObject& message,
                        std::optional<QByteArray> session = std::nullopt) {
        QNetworkRequest request(QUrl(McpServer::url_at(port_)));
        request.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
        request.setRawHeader("Accept", "application/json, text/event-stream");
        request.setRawHeader("Authorization", "Bearer " + token_);
        const QJsonObject params = message.value(QStringLiteral("params")).toObject();
        if (!session) {
            request.setRawHeader("MCP-Protocol-Version", starbench::app::mcp_current_version);
            request.setRawHeader("Mcp-Method",
                                 message.value(QStringLiteral("method")).toString().toLatin1());
            if (message.value(QStringLiteral("method")) == QStringLiteral("tools/call")) {
                request.setRawHeader("Mcp-Name",
                                     params.value(QStringLiteral("name")).toString().toLatin1());
            }
        } else if (!session->isEmpty()) {
            request.setRawHeader("Mcp-Session-Id", *session);
            request.setRawHeader("MCP-Protocol-Version", "2025-11-25");
        }
        return manager_.post(request, QJsonDocument(message).toJson(QJsonDocument::Compact));
    }

    Answer remove(const QByteArray& session) {
        QNetworkRequest request(QUrl(McpServer::url_at(port_)));
        request.setRawHeader("Authorization", "Bearer " + token_);
        request.setRawHeader("Mcp-Session-Id", session);
        return finish(manager_.deleteResource(request));
    }

  private:
    Answer finish(QNetworkReply* reply) {
        REQUIRE(wait_until([&] { return reply->isFinished(); }, 120s));
        Answer answer;
        answer.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        answer.session = reply->rawHeader("Mcp-Session-Id");
        answer.body = QJsonDocument::fromJson(reply->readAll()).object();
        reply->deleteLater();
        return answer;
    }

    quint16 port_;
    QByteArray token_;
    QNetworkAccessManager manager_;
};

QJsonObject modern(int id, const QString& method, QJsonObject params = {}) {
    params.insert(
        QStringLiteral("_meta"),
        QJsonObject{{QStringLiteral("io.modelcontextprotocol/protocolVersion"),
                     QString::fromLatin1(starbench::app::mcp_current_version)},
                    {QStringLiteral("io.modelcontextprotocol/clientCapabilities"), QJsonObject{}},
                    {QStringLiteral("io.modelcontextprotocol/clientInfo"),
                     QJsonObject{{QStringLiteral("name"), QStringLiteral("e2e-client")},
                                 {QStringLiteral("version"), QStringLiteral("1")}}}});
    return QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                       {QStringLiteral("id"), id},
                       {QStringLiteral("method"), method},
                       {QStringLiteral("params"), params}};
}

QJsonObject tool_call(int id, const QString& tool, const QJsonObject& arguments) {
    return modern(
        id, QStringLiteral("tools/call"),
        QJsonObject{{QStringLiteral("name"), tool}, {QStringLiteral("arguments"), arguments}});
}

QJsonObject result_of(const HttpClient::Answer& answer) {
    INFO(QJsonDocument(answer.body).toJson().toStdString());
    REQUIRE(answer.status == 200);
    const QJsonObject result = answer.body.value(QStringLiteral("result")).toObject();
    REQUIRE_FALSE(result.value(QStringLiteral("isError")).toBool());
    return result;
}

bool logged(const MainWindow& window, const QString& part) {
    const auto& entries = window.log().entries();
    return std::any_of(entries.begin(), entries.end(),
                       [&](const auto& entry) { return entry.text.contains(part); });
}

} // namespace

TEST_CASE("mcp end to end: initialize, list the tools, apply a process and look", "[app][mcp]") {
    const std::filesystem::path directory = starbench::test::fresh_directory("app_mcp_end_to_end");
    starbench::save_image(starbench::app::test::linear_image(120, 80, 3), directory / "e2e.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("mcp-end-to-end"));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    McpServer& server = window.mcp_server();

    // Off by default.
    CHECK_FALSE(server.running());
    CHECK(server.port() == 0);
    CHECK(server.url().isEmpty());
    CHECK(server.status_label().isHidden());

    REQUIRE(server.switch_on_for_this_run(0));
    REQUIRE(server.running());
    const quint16 port = server.port();
    CHECK(server.url() == QStringLiteral("http://127.0.0.1:%1/mcp").arg(port));
    CHECK(logged(window, QStringLiteral("Assistants can drive Starbench through MCP at ")));
    CHECK_FALSE(server.status_label().isHidden());
    CHECK(server.status_label().text() == QStringLiteral("MCP: port %1").arg(port));
    // For this run only: nothing is stored.
    CHECK_FALSE(server.settings().enabled());

    HttpClient client(port, server.settings().token());

    // Revision 2026-07-28: discover, list, call.
    const QJsonObject discovered =
        result_of(client.post(modern(1, QStringLiteral("server/discover"))));
    CHECK(discovered.value(QStringLiteral("supportedVersions")).toArray().first() ==
          QString::fromLatin1(starbench::app::mcp_current_version));
    CHECK(discovered.value(QStringLiteral("instructions")) ==
          starbench::app::McpTools::instructions());
    CHECK(server.connected() == QStringList{QStringLiteral("e2e-client")});
    CHECK(server.status_label().text() == QStringLiteral("Assistant connected: e2e-client"));
    CHECK(logged(window, QStringLiteral("The assistant e2e-client is connected through MCP")));

    const QJsonArray tools = result_of(client.post(modern(2, QStringLiteral("tools/list"))))
                                 .value(QStringLiteral("tools"))
                                 .toArray();
    CHECK(tools == server.tools().definitions());
    CHECK(tools.size() == 58);

    const QJsonObject opened = result_of(client.post(tool_call(
        3, QStringLiteral("open_image"),
        {{QStringLiteral("path"), QString::fromStdString((directory / "e2e.fits").string())}})));
    const int id = opened.value(QStringLiteral("structuredContent"))
                       .toObject()
                       .value(QStringLiteral("id"))
                       .toInt();
    REQUIRE(window.image_windows().size() == 1);
    const auto before = window.image_windows().front()->session().image();

    const QJsonObject applied = result_of(
        client.post(tool_call(4, QStringLiteral("apply_process"),
                              {{QStringLiteral("image"), id},
                               {QStringLiteral("process"), QStringLiteral("auto_stretch")},
                               {QStringLiteral("device"), QStringLiteral("cpu")}})));
    CHECK(applied.value(QStringLiteral("resultType")) == QStringLiteral("complete"));
    starbench::app::ImageSession& session = window.image_windows().front()->session();
    CHECK(session.document().history().size() == 1);
    CHECK(session.image() != before);
    // The user can undo it in the window, as a step of their own.
    CHECK(window.undo_action()->isEnabled());
    CHECK(logged(window, QStringLiteral("Assistant e2e-client applies ")));

    const QJsonObject rendered = result_of(
        client.post(tool_call(5, QStringLiteral("render_view"),
                              {{QStringLiteral("image"), id}, {QStringLiteral("max_size"), 60}})));
    const QJsonObject picture =
        rendered.value(QStringLiteral("content")).toArray().first().toObject();
    REQUIRE(picture.value(QStringLiteral("type")) == QStringLiteral("image"));
    const QImage decoded = QImage::fromData(
        QByteArray::fromBase64(picture.value(QStringLiteral("data")).toString().toLatin1()), "PNG");
    CHECK(decoded.width() == 60);
    CHECK(decoded.height() == 40);

    // The initialize revisions, in a session.
    const HttpClient::Answer started = client.post(
        QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                    {QStringLiteral("id"), 1},
                    {QStringLiteral("method"), QStringLiteral("initialize")},
                    {QStringLiteral("params"),
                     QJsonObject{{QStringLiteral("protocolVersion"), QStringLiteral("2025-11-25")},
                                 {QStringLiteral("capabilities"), QJsonObject{}},
                                 {QStringLiteral("clientInfo"),
                                  QJsonObject{{QStringLiteral("name"), QStringLiteral("legacy")},
                                              {QStringLiteral("version"), QStringLiteral("2")}}}}}},
        QByteArray());
    CHECK(started.status == 200);
    const QByteArray session_id = started.session;
    REQUIRE_FALSE(session_id.isEmpty());
    CHECK(client
              .post(QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                                {QStringLiteral("method"),
                                 QStringLiteral("notifications/initialized")}},
                    session_id)
              .status == 202);
    const HttpClient::Answer listed = client.post(
        QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                    {QStringLiteral("id"), 2},
                    {QStringLiteral("method"), QStringLiteral("tools/call")},
                    {QStringLiteral("params"),
                     QJsonObject{{QStringLiteral("name"), QStringLiteral("list_images")}}}},
        session_id);
    const QJsonObject images =
        result_of(listed).value(QStringLiteral("structuredContent")).toObject();
    CHECK(images.value(QStringLiteral("images")).toArray().size() == 1);
    CHECK(server.connected().contains(QStringLiteral("legacy")));
    CHECK(client.remove(session_id).status == 204);
    CHECK(server.protocol().session_count() == 0);

    // A wrong key: refused, and said in the console.
    HttpClient stranger(port, QByteArray(64, 'a'));
    CHECK(stranger.post(modern(9, QStringLiteral("tools/list"))).status == 401);
    CHECK(logged(window, QStringLiteral("refused a request with a wrong access key")));
}

TEST_CASE("mcp end to end: a call whose client stops waiting leaves its step to cancel_step",
          "[app][mcp][cancel]") {
    // The fake StarNet sleeps until it is stopped; tools, licences and options are restored.
    struct Restored {
        Restored() { qputenv("STARBENCH_FAKE_TOOL", "sleep=60000"); }
        Restored(const Restored&) = delete;
        Restored& operator=(const Restored&) = delete;
        Restored(Restored&&) = delete;
        Restored& operator=(Restored&&) = delete;
        ~Restored() {
            qunsetenv("STARBENCH_FAKE_TOOL");
            starbench::set_external_tool_path("starnet", {});
            starbench::app::test::withdraw_licences();
        }
    } restored;
    const std::filesystem::path directory = starbench::test::fresh_directory("app_mcp_stop");
    starbench::save_image(starbench::app::test::linear_image(560, 512, 1), directory / "s.fits");
    QThreadPool pool;
    TestSettings settings(QStringLiteral("mcp-end-to-end-stop"));
    MainWindow window(pool, settings.settings);
    window.resize(1366, 768);
    window.show();
    // After the window, which sets the tools as its settings have them.
    starbench::set_external_tool_path("starnet", std::filesystem::path(STARBENCH_FAKE_TOOL_PATH));
    starbench::app::test::accept_licence("starnet");
    McpServer& server = window.mcp_server();
    REQUIRE(server.switch_on_for_this_run(0));
    HttpClient client(server.port(), server.settings().token());
    const int id =
        result_of(
            client.post(tool_call(1, QStringLiteral("open_image"),
                                  {{QStringLiteral("path"),
                                    QString::fromStdString((directory / "s.fits").string())}})))
            .value(QStringLiteral("structuredContent"))
            .toObject()
            .value(QStringLiteral("id"))
            .toInt();
    starbench::app::ImageSession& session = window.image_windows().front()->session();
    const QJsonObject star_removal{
        {QStringLiteral("image"), id},
        {QStringLiteral("process"), QStringLiteral("starnet_star_removal")},
        {QStringLiteral("device"), QStringLiteral("cpu")}};

    // A client of a session revision whose request times out on its side (its connection
    // closes) without notifications/cancelled: the step goes on.
    const HttpClient::Answer started = client.post(
        QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                    {QStringLiteral("id"), 1},
                    {QStringLiteral("method"), QStringLiteral("initialize")},
                    {QStringLiteral("params"),
                     QJsonObject{{QStringLiteral("protocolVersion"), QStringLiteral("2025-11-25")},
                                 {QStringLiteral("capabilities"), QJsonObject{}},
                                 {QStringLiteral("clientInfo"),
                                  QJsonObject{{QStringLiteral("name"), QStringLiteral("timid")},
                                              {QStringLiteral("version"), QStringLiteral("1")}}}}}},
        QByteArray());
    REQUIRE(started.status == 200);
    QNetworkReply* reply = client.send(
        QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                    {QStringLiteral("id"), 2},
                    {QStringLiteral("method"), QStringLiteral("tools/call")},
                    {QStringLiteral("params"),
                     QJsonObject{{QStringLiteral("name"), QStringLiteral("apply_process")},
                                 {QStringLiteral("arguments"), star_removal}}}},
        started.session);
    REQUIRE(wait_until([&] { return session.busy(); }));
    reply->abort();
    reply->deleteLater();
    REQUIRE(wait_until([&] { return server.http().connection_count() == 0; }));
    CHECK(session.busy());
    CHECK(server.protocol().pending_calls() == 1);

    // Another client sees what runs and stops it.
    const QJsonObject image =
        result_of(client.post(tool_call(3, QStringLiteral("list_images"), {})))
            .value(QStringLiteral("structuredContent"))
            .toObject()
            .value(QStringLiteral("images"))
            .toArray()
            .first()
            .toObject();
    const QJsonObject step = image.value(QStringLiteral("step")).toObject();
    CHECK(step.value(QStringLiteral("started_by")) == QStringLiteral("mcp"));
    CHECK(step.value(QStringLiteral("client")) == QStringLiteral("timid"));
    CHECK(step.value(QStringLiteral("can_cancel")) == true);
    const QJsonObject stopped =
        result_of(client.post(tool_call(
                      4, QStringLiteral("cancel_step"),
                      {{QStringLiteral("image"), id}, {QStringLiteral("wait_seconds"), 60}})))
            .value(QStringLiteral("structuredContent"))
            .toObject();
    CHECK(stopped.value(QStringLiteral("state")) == QStringLiteral("cancelled"));
    CHECK_FALSE(session.busy());
    CHECK(server.protocol().pending_calls() == 0);
    CHECK(session.document().history().empty());

    // A call of revision 2026-07-28 is cancelled by closing its connection: its step stops.
    QNetworkReply* modern_reply =
        client.send(tool_call(5, QStringLiteral("apply_process"), star_removal));
    REQUIRE(wait_until([&] { return session.busy(); }));
    modern_reply->abort();
    modern_reply->deleteLater();
    REQUIRE(wait_until([&] { return !session.busy(); }, 60s));
    CHECK(server.protocol().pending_calls() == 0);
    CHECK(session.document().history().empty());

    // A call with background answers while its step runs on, and is no pending call; the
    // answer of the call follows through step_result once the step has ended, also when it was
    // stopped.
    QJsonObject in_background = star_removal;
    in_background.insert(QStringLiteral("background"), true);
    const QJsonObject running =
        result_of(client.post(tool_call(6, QStringLiteral("apply_process"), in_background)))
            .value(QStringLiteral("structuredContent"))
            .toObject();
    CHECK(running.value(QStringLiteral("step_state")) == QStringLiteral("running"));
    CHECK(running.value(QStringLiteral("image")) == id);
    CHECK(session.busy());
    CHECK(server.protocol().pending_calls() == 0);
    const QJsonObject wait_none{{QStringLiteral("image"), id}, {QStringLiteral("wait_seconds"), 0}};
    CHECK(result_of(client.post(tool_call(7, QStringLiteral("step_result"), wait_none)))
              .value(QStringLiteral("structuredContent"))
              .toObject()
              .value(QStringLiteral("step_state")) == QStringLiteral("running"));
    CHECK(result_of(client.post(tool_call(
                        8, QStringLiteral("cancel_step"),
                        {{QStringLiteral("image"), id}, {QStringLiteral("wait_seconds"), 60}})))
              .value(QStringLiteral("structuredContent"))
              .toObject()
              .value(QStringLiteral("state")) == QStringLiteral("cancelled"));
    const HttpClient::Answer stopped_answer =
        client.post(tool_call(9, QStringLiteral("step_result"), wait_none));
    REQUIRE(stopped_answer.status == 200);
    const QJsonObject stopped_result =
        stopped_answer.body.value(QStringLiteral("result")).toObject();
    CHECK(stopped_result.value(QStringLiteral("isError")) == true);
    CHECK(stopped_result.value(QStringLiteral("structuredContent"))
              .toObject()
              .value(QStringLiteral("result_of"))
              .toObject()
              .value(QStringLiteral("background")) == true);

    // Without the sleep the step ends by itself: its answer is the call's.
    qunsetenv("STARBENCH_FAKE_TOOL");
    result_of(client.post(tool_call(10, QStringLiteral("apply_process"), in_background)));
    const QJsonObject ended =
        result_of(client.post(tool_call(
                      11, QStringLiteral("step_result"),
                      {{QStringLiteral("image"), id}, {QStringLiteral("wait_seconds"), 60}})))
            .value(QStringLiteral("structuredContent"))
            .toObject();
    CHECK(ended.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
    CHECK(ended.value(QStringLiteral("process")) == QStringLiteral("starnet_star_removal"));
    CHECK(session.document().history().size() == 1);

    // A client of a session revision that stops waiting for a call whose step then ends well:
    // the answer of that call is kept, and step_result gives it to another call. The pool's
    // threads are held, so that the step is still running when the client goes.
    QSemaphore gate;
    std::atomic<int> held{0};
    std::atomic<int> left{0};
    const int threads = pool.maxThreadCount();
    for (int i = 0; i < threads; ++i) {
        pool.start([&gate, &held, &left] {
            ++held;
            gate.acquire();
            ++left;
        });
    }
    REQUIRE(wait_until([&] { return held.load() == threads; }));
    QNetworkReply* abandoned = client.send(
        QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                    {QStringLiteral("id"), 12},
                    {QStringLiteral("method"), QStringLiteral("tools/call")},
                    {QStringLiteral("params"),
                     QJsonObject{{QStringLiteral("name"), QStringLiteral("apply_process")},
                                 {QStringLiteral("arguments"), star_removal}}}},
        started.session);
    REQUIRE(wait_until([&] { return session.busy(); }));
    abandoned->abort();
    abandoned->deleteLater();
    REQUIRE(wait_until([&] { return server.http().connection_count() == 0; }));
    CHECK(server.protocol().pending_calls() == 1);
    gate.release(threads);
    REQUIRE(wait_until([&] { return left.load() == threads; }));
    const QJsonObject forsaken =
        result_of(client.post(tool_call(
                      13, QStringLiteral("step_result"),
                      {{QStringLiteral("image"), id}, {QStringLiteral("wait_seconds"), 60}})))
            .value(QStringLiteral("structuredContent"))
            .toObject();
    CHECK(forsaken.value(QStringLiteral("step_state")) == QStringLiteral("ended"));
    CHECK(forsaken.value(QStringLiteral("process")) == QStringLiteral("starnet_star_removal"));
    const QJsonObject of = forsaken.value(QStringLiteral("result_of")).toObject();
    CHECK(of.value(QStringLiteral("client")) == QStringLiteral("timid"));
    CHECK(of.value(QStringLiteral("background")) == false);
    CHECK(session.document().history().size() == 2);
    CHECK(server.protocol().pending_calls() == 0);
}

TEST_CASE("mcp settings: the access key is hidden in both fields until requested",
          "[app][mcp][settings]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("mcp-hidden-key"));
    MainWindow window(pool, settings.settings);
    auto* dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    auto* show = dialog->findChild<QCheckBox*>(QStringLiteral("mcp_show_key"));
    auto* field = dialog->findChild<QLineEdit*>(QStringLiteral("mcp_token"));
    auto* setup = dialog->findChild<QPlainTextEdit*>(QStringLiteral("mcp_configuration"));
    REQUIRE(show != nullptr);
    REQUIRE(field != nullptr);
    REQUIRE(setup != nullptr);
    const QByteArray key = window.mcp_server().settings().token();
    const QString plain = QString::fromLatin1(key);
    const QString config = McpServer::client_configuration(McpSettings::default_port, key);
    CHECK_FALSE(show->isChecked());
    CHECK_FALSE(field->text().contains(plain));
    CHECK_FALSE(setup->toPlainText().contains(plain));
    auto* clipboard = QGuiApplication::clipboard();
    dialog->findChild<QPushButton*>(QStringLiteral("mcp_copy_token"))->click();
    CHECK(clipboard->text() == plain);
    dialog->findChild<QPushButton*>(QStringLiteral("mcp_copy_configuration"))->click();
    CHECK(clipboard->text() == config);
    clipboard->clear();
    show->click();
    CHECK(field->text() == plain);
    CHECK(setup->toPlainText() == config);
    show->click();
    CHECK_FALSE(field->text().contains(plain));
    CHECK_FALSE(setup->toPlainText().contains(plain));
    show->click();
    dialog->findChild<QPushButton*>(QStringLiteral("mcp_new_token"))->click();
    CHECK_FALSE(show->isChecked());
    CHECK_FALSE(McpSettings::valid_token(field->text().toLatin1()));
    CHECK_FALSE(setup->toPlainText().contains(plain));
}

TEST_CASE("mcp end to end: switched on and off in Edit › Settings", "[app][mcp][settings]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("mcp-settings"));
    MainWindow window(pool, settings.settings);
    window.show();
    McpServer& server = window.mcp_server();
    REQUIRE_FALSE(server.running());

    QPointer<starbench::app::SettingsDialog> dialog = window.open_settings();
    REQUIRE(dialog != nullptr);
    auto* enabled = dialog->findChild<QCheckBox*>(QStringLiteral("mcp_enabled"));
    auto* port_box = dialog->findChild<QSpinBox*>(QStringLiteral("mcp_port"));
    auto* token_field = dialog->findChild<QLineEdit*>(QStringLiteral("mcp_token"));
    auto* configuration = dialog->findChild<QPlainTextEdit*>(QStringLiteral("mcp_configuration"));
    auto* state = dialog->findChild<QLabel*>(QStringLiteral("mcp_state"));
    REQUIRE(enabled != nullptr);
    REQUIRE(port_box != nullptr);
    REQUIRE(token_field != nullptr);
    REQUIRE(configuration != nullptr);
    REQUIRE(state != nullptr);
    CHECK_FALSE(enabled->isChecked());
    CHECK(enabled->text() == QStringLiteral("Let assistants drive Starbench"));
    CHECK(port_box->value() == McpSettings::default_port);
    dialog->findChild<QCheckBox*>(QStringLiteral("mcp_show_key"))->click();
    const QString token = token_field->text();
    CHECK(McpSettings::valid_token(token.toLatin1()));
    CHECK(token_field->isReadOnly());
    CHECK(configuration->toPlainText().contains(QStringLiteral("Bearer ") + token));
    CHECK(configuration->toPlainText().contains(McpServer::url_at(McpSettings::default_port)));
    CHECK(QJsonDocument::fromJson(configuration->toPlainText().toUtf8()).isObject());
    CHECK(state->text() == QStringLiteral("Not running."));
    // The key is kept, and only its owner may read the settings file. On Windows the program's
    // settings are in the user's part of the registry, not in a file, and Qt gives a file's
    // permissions there from its read-only attribute alone.
    CHECK(settings.store.value(QStringLiteral("mcp/token")).toString() == token);
#ifndef Q_OS_WIN
    CHECK(QFile::permissions(settings.store.fileName()) ==
          (QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser |
           QFileDevice::WriteUser));
#endif

    // On, at a port that is free.
    const quint16 port = free_port();
    enabled->setChecked(true);
    port_box->setValue(port);
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    REQUIRE(server.running());
    CHECK(server.port() == port);
    CHECK(server.settings().enabled());
    CHECK(settings.store.value(QStringLiteral("mcp/port")).toInt() == port);

    // A new key replaces the old one when OK is pressed; the old one no longer works.
    REQUIRE(wait_until([&] { return dialog.isNull(); }));
    dialog = window.open_settings();
    CHECK(dialog->findChild<QLabel*>(QStringLiteral("mcp_state"))
              ->text()
              .startsWith(QStringLiteral("Running at http://127.0.0.1:%1/mcp").arg(port)));
    dialog->findChild<QPushButton*>(QStringLiteral("mcp_new_token"))->click();
    dialog->findChild<QCheckBox*>(QStringLiteral("mcp_show_key"))->click();
    const QString renewed = dialog->findChild<QLineEdit*>(QStringLiteral("mcp_token"))->text();
    CHECK(renewed != token);
    CHECK(dialog->findChild<QLabel*>(QStringLiteral("mcp_state"))
              ->text()
              .contains(QStringLiteral("when you press OK")));
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    CHECK(server.settings().token() == renewed.toLatin1());
    HttpClient old(port, token.toLatin1());
    CHECK(old.post(modern(1, QStringLiteral("tools/list"))).status == 401);
    HttpClient current(port, renewed.toLatin1());
    CHECK(current.post(modern(2, QStringLiteral("tools/list"))).status == 200);

    // Off again.
    REQUIRE(wait_until([&] { return dialog.isNull(); }));
    dialog = window.open_settings();
    dialog->findChild<QCheckBox*>(QStringLiteral("mcp_enabled"))->setChecked(false);
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    CHECK_FALSE(server.running());
    CHECK(server.status_label().isHidden());
    CHECK(logged(window, QStringLiteral("The MCP server has stopped")));
    CHECK(current.post(modern(3, QStringLiteral("tools/list"))).status == 0);

    // A window that starts with the stored choice on starts the server at once.
    server.settings().store(true, free_port(), renewed.toLatin1());
    REQUIRE(server.running());
    const quint16 stored_port = server.port();
    QThreadPool second_pool;
    {
        // The port is taken by the first window: the second says so and does not run.
        MainWindow second(second_pool, settings.settings);
        CHECK_FALSE(second.mcp_server().running());
        CHECK(second.mcp_server().problem().contains(QString::number(stored_port)));
        CHECK(second.mcp_server().problem().contains(QStringLiteral("in use")));
        CHECK(logged(
            second,
            QStringLiteral("The MCP server could not start: port %1 is in use").arg(stored_port)));
    }
    server.settings().store(false, stored_port, renewed.toLatin1());
    CHECK_FALSE(server.running());
}

TEST_CASE("mcp end to end: a port in use for this run", "[app][mcp]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("mcp-port-in-use"));
    MainWindow window(pool, settings.settings);
    QTcpServer occupant;
    REQUIRE(occupant.listen(QHostAddress::LocalHost, 0));
    McpServer& server = window.mcp_server();
    CHECK_FALSE(server.switch_on_for_this_run(occupant.serverPort()));
    CHECK(server.on_for_this_run());
    CHECK(server.problem().contains(QStringLiteral("in use")));
    CHECK(window.log().entries().back().level == starbench::app::LogLevel::error);
    CHECK(server.status_label().isHidden());
    // Another port works.
    CHECK(server.switch_on_for_this_run(0));
    CHECK(server.problem().isEmpty());
}

TEST_CASE("mcp end to end: the command line options", "[app][mcp][command_line]") {
    const auto none = parse_command_line({QStringLiteral("a.fits")});
    CHECK_FALSE(none.mcp);
    CHECK_FALSE(none.mcp_port.has_value());

    const auto on = parse_command_line({QStringLiteral("--mcp"), QStringLiteral("a.fits")});
    CHECK(on.mcp);
    CHECK_FALSE(on.mcp_port.has_value());
    CHECK(on.files == QStringList{QStringLiteral("a.fits")});

    const auto port = parse_command_line({QStringLiteral("--mcp-port"), QStringLiteral("0")});
    CHECK(port.mcp);
    CHECK(port.mcp_port == quint16{0});
    CHECK(port.files.isEmpty());
    CHECK(parse_command_line({QStringLiteral("--mcp-port=48123")}).mcp_port == quint16{48123});
    CHECK(parse_command_line({QStringLiteral("--mcp-port"), QStringLiteral("65535")})
              .error.isEmpty());

    for (const QStringList& wrong :
         {QStringList{QStringLiteral("--mcp-port")},
          QStringList{QStringLiteral("--mcp-port"), QStringLiteral("65536")},
          QStringList{QStringLiteral("--mcp-port"), QStringLiteral("-1")},
          QStringList{QStringLiteral("--mcp-port=port")},
          QStringList{QStringLiteral("--mcp-port=")}}) {
        INFO(wrong.join(QLatin1Char(' ')).toStdString());
        CHECK(
            parse_command_line(wrong).error.startsWith(QStringLiteral("--mcp-port needs a port")));
    }
    // After "--", it is a file name.
    const auto file = parse_command_line({QStringLiteral("--"), QStringLiteral("--mcp")});
    CHECK_FALSE(file.mcp);
    CHECK(file.files == QStringList{QStringLiteral("--mcp")});
}
