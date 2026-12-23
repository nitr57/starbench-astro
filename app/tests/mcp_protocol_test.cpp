// SPDX-License-Identifier: GPL-3.0-or-later

// The protocol core of the MCP server alone, with a toolbox of the test: every method of both
// protocol eras, every error path, and thousands of random and mutated messages.

#include "mcp_protocol.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <functional>
#include <map>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using starbench::app::McpClient;
using starbench::app::McpHeaders;
using starbench::app::McpProtocol;
using starbench::app::McpReply;
using starbench::app::McpServerInfo;
using starbench::app::McpToolbox;
using starbench::app::McpToolResult;
namespace mcp_error = starbench::app::mcp_error;

namespace {

const QString current = QString::fromLatin1(starbench::app::mcp_current_version);

/// Tools of the test: "echo" answers at once with its arguments, "fail" fails at once, "slow"
/// answers when the test says so and can be cancelled, "throw" throws.
class TestToolbox : public McpToolbox {
  public:
    struct Slow {
        std::function<void(McpToolResult)> done;
        bool cancelled = false;
    };

    void unknown_tool(const QString& name, const McpClient& /*client*/) override {
        unknown << name;
    }

    /// The names of unknown_tool.
    QStringList unknown;

    [[nodiscard]] QJsonArray definitions() const override {
        QJsonArray tools;
        for (const char* name : {"echo", "fail", "slow", "throw"}) {
            tools.append(
                QJsonObject{{QStringLiteral("name"), QString::fromLatin1(name)},
                            {QStringLiteral("description"), QStringLiteral("A tool of the test.")},
                            {QStringLiteral("inputSchema"),
                             QJsonObject{{QStringLiteral("type"), QStringLiteral("object")}}}});
        }
        return tools;
    }

    std::function<void()> call(const QString& name, const QJsonObject& arguments,
                               const McpClient& client,
                               std::function<void(McpToolResult)> done) override {
        clients.push_back(client);
        if (name == QStringLiteral("echo")) {
            done(McpToolResult::data(QStringLiteral("Echo."), arguments));
            return {};
        }
        if (name == QStringLiteral("fail")) {
            done(McpToolResult::failure(QStringLiteral("It failed.")));
            return {};
        }
        if (name == QStringLiteral("throw")) {
            throw std::length_error("too long");
        }
        slow.push_back(std::make_shared<Slow>(Slow{std::move(done), false}));
        return [call = slow.back()] { call->cancelled = true; };
    }

    /// Finishes every slow call that is still open.
    void finish_slow() {
        for (const auto& call : slow) {
            if (call->done) {
                auto done = std::move(call->done);
                call->done = nullptr;
                done(McpToolResult::text(QStringLiteral("Slow done.")));
            }
        }
    }

    std::vector<std::shared_ptr<Slow>> slow;
    std::vector<McpClient> clients;
};

McpServerInfo info() {
    return McpServerInfo{QStringLiteral("starbench-test"), QStringLiteral("Test"),
                         QStringLiteral("1.2.3"), QStringLiteral("Use the tools.")};
}

QByteArray json(const QJsonObject& object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QJsonObject parsed(const QByteArray& body) { return QJsonDocument::fromJson(body).object(); }

/// The answers of one post: none while a call is pending.
struct Exchange {
    std::uint64_t number = 0;
    std::shared_ptr<std::vector<McpReply>> replies = std::make_shared<std::vector<McpReply>>();

    [[nodiscard]] const McpReply& reply() const {
        REQUIRE(replies->size() == 1);
        return replies->front();
    }
    [[nodiscard]] QJsonObject body() const { return parsed(reply().body); }
    [[nodiscard]] QJsonObject result() const {
        return body().value(QStringLiteral("result")).toObject();
    }
    [[nodiscard]] int error_code() const {
        return body()
            .value(QStringLiteral("error"))
            .toObject()
            .value(QStringLiteral("code"))
            .toInt();
    }
    [[nodiscard]] QByteArray header(const char* name) const {
        for (const auto& [key, value] : reply().headers) {
            if (key.toLower() == QByteArray(name).toLower()) {
                return value;
            }
        }
        return {};
    }
};

Exchange post(McpProtocol& protocol, const McpHeaders& headers, const QByteArray& body) {
    Exchange exchange;
    exchange.number = protocol.post(headers, body, [replies = exchange.replies](McpReply reply) {
        replies->push_back(std::move(reply));
    });
    return exchange;
}

QJsonObject meta(const QString& version = current) {
    return QJsonObject{
        {QStringLiteral("io.modelcontextprotocol/protocolVersion"), version},
        {QStringLiteral("io.modelcontextprotocol/clientCapabilities"), QJsonObject{}},
        {QStringLiteral("io.modelcontextprotocol/clientInfo"),
         QJsonObject{{QStringLiteral("name"), QStringLiteral("probe")},
                     {QStringLiteral("version"), QStringLiteral("0.1")}}}};
}

QJsonObject request(const QJsonValue& id, const QString& method, QJsonObject params = {}) {
    QJsonObject object{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                       {QStringLiteral("method"), method}};
    if (!id.isUndefined()) {
        object.insert(QStringLiteral("id"), id);
    }
    if (!params.isEmpty()) {
        object.insert(QStringLiteral("params"), params);
    }
    return object;
}

/// A request of revision 2026-07-28 with its metadata.
QJsonObject modern(int id, const QString& method, QJsonObject params = {}) {
    params.insert(QStringLiteral("_meta"), meta());
    return request(id, method, params);
}

McpHeaders modern_headers(const QByteArray& method, const QByteArray& name = {}) {
    McpHeaders headers{{"mcp-protocol-version", current.toLatin1()}, {"mcp-method", method}};
    if (!name.isEmpty()) {
        headers.insert("mcp-name", name);
    }
    return headers;
}

QJsonObject call_params(const QString& name, const QJsonObject& arguments = {}) {
    return QJsonObject{{QStringLiteral("name"), name}, {QStringLiteral("arguments"), arguments}};
}

/// A session of the initialize revisions: its id.
QByteArray open_session(McpProtocol& protocol,
                        const QString& version = QStringLiteral("2025-11-25")) {
    const Exchange started =
        post(protocol, {},
             json(request(
                 1, QStringLiteral("initialize"),
                 QJsonObject{{QStringLiteral("protocolVersion"), version},
                             {QStringLiteral("capabilities"), QJsonObject{}},
                             {QStringLiteral("clientInfo"),
                              QJsonObject{{QStringLiteral("name"), QStringLiteral("old")},
                                          {QStringLiteral("version"), QStringLiteral("9")}}}})));
    REQUIRE(started.reply().status == 200);
    const QByteArray session = started.header("mcp-session-id");
    REQUIRE_FALSE(session.isEmpty());
    const Exchange initialized = post(protocol, {{"mcp-session-id", session}},
                                      json(request(QJsonValue(QJsonValue::Undefined),
                                                   QStringLiteral("notifications/initialized"))));
    REQUIRE(initialized.reply().status == 202);
    return session;
}

void check_error(const Exchange& exchange, int status, int code) {
    INFO(exchange.reply().body.toStdString());
    CHECK(exchange.reply().status == status);
    CHECK(exchange.body().value(QStringLiteral("jsonrpc")) == QStringLiteral("2.0"));
    CHECK(exchange.error_code() == code);
    CHECK_FALSE(exchange.body()
                    .value(QStringLiteral("error"))
                    .toObject()
                    .value(QStringLiteral("message"))
                    .toString()
                    .isEmpty());
}

} // namespace

TEST_CASE("mcp protocol: server/discover describes the server", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    const Exchange discovered = post(protocol, modern_headers("server/discover"),
                                     json(modern(7, QStringLiteral("server/discover"))));
    REQUIRE(discovered.reply().status == 200);
    CHECK(discovered.body().value(QStringLiteral("id")) == 7);
    const QJsonObject result = discovered.result();
    CHECK(result.value(QStringLiteral("resultType")) == QStringLiteral("complete"));
    CHECK(result.value(QStringLiteral("supportedVersions")).toArray() ==
          QJsonArray::fromStringList(starbench::app::mcp_supported_versions()));
    CHECK(result.value(QStringLiteral("supportedVersions")).toArray().first() == current);
    CHECK(
        result.value(QStringLiteral("capabilities")).toObject().contains(QStringLiteral("tools")));
    CHECK(result.value(QStringLiteral("instructions")) == QStringLiteral("Use the tools."));
    CHECK(result.value(QStringLiteral("ttlMs")).toInteger() > 0);
    CHECK(result.value(QStringLiteral("cacheScope")) == QStringLiteral("private"));
    const QJsonObject server = result.value(QStringLiteral("_meta"))
                                   .toObject()
                                   .value(QStringLiteral("io.modelcontextprotocol/serverInfo"))
                                   .toObject();
    CHECK(server.value(QStringLiteral("name")) == QStringLiteral("starbench-test"));
    CHECK(server.value(QStringLiteral("version")) == QStringLiteral("1.2.3"));
    CHECK(protocol.session_count() == 0);
}

TEST_CASE("mcp protocol: tools/list and tools/call of revision 2026-07-28", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    std::vector<McpClient> seen;
    protocol.set_request_observer([&](const McpClient& client) { seen.push_back(client); });

    const Exchange listed =
        post(protocol, modern_headers("tools/list"), json(modern(1, QStringLiteral("tools/list"))));
    REQUIRE(listed.reply().status == 200);
    CHECK(listed.result().value(QStringLiteral("tools")).toArray() == tools.definitions());
    CHECK(listed.result().value(QStringLiteral("resultType")) == QStringLiteral("complete"));
    CHECK(listed.result().value(QStringLiteral("ttlMs")).toInteger() > 0);
    CHECK(listed.result().value(QStringLiteral("cacheScope")) == QStringLiteral("private"));
    CHECK(listed.result().contains(QStringLiteral("_meta")));
    REQUIRE(seen.size() == 1);
    CHECK(seen.back().name == QStringLiteral("probe"));
    CHECK(seen.back().protocol_version == current);

    // A cursor is refused: the list has one page.
    QJsonObject with_cursor = modern(2, QStringLiteral("tools/list"),
                                     QJsonObject{{QStringLiteral("cursor"), QStringLiteral("x")}});
    check_error(post(protocol, modern_headers("tools/list"), json(with_cursor)), 200,
                mcp_error::invalid_params);

    const QJsonObject arguments{{QStringLiteral("value"), 42}};
    const Exchange echoed = post(protocol, modern_headers("tools/call", "echo"),
                                 json(modern(3, QStringLiteral("tools/call"),
                                             call_params(QStringLiteral("echo"), arguments))));
    REQUIRE(echoed.reply().status == 200);
    const QJsonObject result = echoed.result();
    CHECK(result.value(QStringLiteral("resultType")) == QStringLiteral("complete"));
    CHECK(result.value(QStringLiteral("isError")) == false);
    CHECK(result.value(QStringLiteral("structuredContent")).toObject() == arguments);
    const QJsonArray content = result.value(QStringLiteral("content")).toArray();
    REQUIRE(content.size() == 1);
    CHECK(content[0].toObject().value(QStringLiteral("type")) == QStringLiteral("text"));
    CHECK(content[0]
              .toObject()
              .value(QStringLiteral("text"))
              .toString()
              .startsWith(QStringLiteral("Echo.\n{")));
    REQUIRE(tools.clients.size() == 1);
    CHECK(tools.clients.back().name == QStringLiteral("probe"));

    // Arguments may be left out.
    QJsonObject no_arguments =
        modern(4, QStringLiteral("tools/call"),
               QJsonObject{{QStringLiteral("name"), QStringLiteral("echo")}});
    CHECK(post(protocol, modern_headers("tools/call", "echo"), json(no_arguments)).reply().status ==
          200);

    // A failing tool is a result with isError, not a protocol error.
    const Exchange failed =
        post(protocol, modern_headers("tools/call", "fail"),
             json(modern(5, QStringLiteral("tools/call"), call_params(QStringLiteral("fail")))));
    REQUIRE(failed.reply().status == 200);
    CHECK(failed.result().value(QStringLiteral("isError")) == true);
    CHECK_FALSE(failed.result().contains(QStringLiteral("structuredContent")));

    // An unknown tool, and arguments that are not an object.
    check_error(
        post(protocol, modern_headers("tools/call", "nope"),
             json(modern(6, QStringLiteral("tools/call"), call_params(QStringLiteral("nope"))))),
        200, mcp_error::invalid_params);
    // The tools hear of it, for the console.
    CHECK(tools.unknown == QStringList{QStringLiteral("nope")});
    QJsonObject bad_arguments = modern(7, QStringLiteral("tools/call"),
                                       QJsonObject{{QStringLiteral("name"), QStringLiteral("echo")},
                                                   {QStringLiteral("arguments"), 3}});
    check_error(post(protocol, modern_headers("tools/call", "echo"), json(bad_arguments)), 200,
                mcp_error::invalid_params);
    QJsonObject no_name = modern(8, QStringLiteral("tools/call"));
    check_error(post(protocol, modern_headers("tools/call", "echo"), json(no_name)), 400,
                mcp_error::header_mismatch);

    // The name header may be encoded in Base64.
    const QByteArray encoded = "=?base64?" + QByteArray("echo").toBase64() + "?=";
    CHECK(post(protocol, modern_headers("tools/call", encoded),
               json(modern(9, QStringLiteral("tools/call"), call_params(QStringLiteral("echo")))))
              .reply()
              .status == 200);
    CHECK(protocol.pending_calls() == 0);
    CHECK(protocol.session_count() == 0);
}

TEST_CASE("mcp protocol: the headers of revision 2026-07-28 must match the body", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    const QByteArray call =
        json(modern(1, QStringLiteral("tools/call"), call_params(QStringLiteral("echo"))));

    McpHeaders headers = modern_headers("tools/call", "echo");
    headers.remove("mcp-protocol-version");
    // Without a version header and without a session, the request is still of the modern era
    // (its body says so) and the missing header is a mismatch.
    check_error(post(protocol, headers, call), 400, mcp_error::header_mismatch);

    headers = modern_headers("tools/call", "echo");
    headers["mcp-protocol-version"] = "2099-01-01";
    check_error(post(protocol, headers, call), 400, mcp_error::header_mismatch);

    headers = modern_headers("tools/call", "echo");
    headers.remove("mcp-method");
    check_error(post(protocol, headers, call), 400, mcp_error::header_mismatch);

    check_error(post(protocol, modern_headers("tools/list", "echo"), call), 400,
                mcp_error::header_mismatch);
    check_error(post(protocol, modern_headers("tools/call"), call), 400,
                mcp_error::header_mismatch);
    check_error(post(protocol, modern_headers("tools/call", "fail"), call), 400,
                mcp_error::header_mismatch);
    check_error(post(protocol, modern_headers("tools/call", "=?base64?!!!?="), call), 400,
                mcp_error::header_mismatch);
    check_error(post(protocol, modern_headers("tools/call", "ec\x01ho"), call), 400,
                mcp_error::header_mismatch);
    CHECK(tools.clients.empty());
}

TEST_CASE("mcp protocol: metadata and versions of revision 2026-07-28", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());

    // An unsupported version: the error lists the supported ones.
    QJsonObject future =
        request(1, QStringLiteral("tools/list"),
                QJsonObject{{QStringLiteral("_meta"), meta(QStringLiteral("2099-01-01"))}});
    McpHeaders headers = modern_headers("tools/list");
    headers["mcp-protocol-version"] = "2099-01-01";
    const Exchange unsupported = post(protocol, headers, json(future));
    check_error(unsupported, 400, mcp_error::unsupported_protocol_version);
    const QJsonObject data = unsupported.body()
                                 .value(QStringLiteral("error"))
                                 .toObject()
                                 .value(QStringLiteral("data"))
                                 .toObject();
    CHECK(data.value(QStringLiteral("supported")).toArray() ==
          QJsonArray::fromStringList(starbench::app::mcp_supported_versions()));
    CHECK(data.value(QStringLiteral("requested")) == QStringLiteral("2099-01-01"));

    // A session revision in _meta: unsupported here, with a hint to initialize.
    QJsonObject older =
        request(2, QStringLiteral("tools/list"),
                QJsonObject{{QStringLiteral("_meta"), meta(QStringLiteral("2025-11-25"))}});
    const Exchange hinted = post(protocol, modern_headers("tools/list"), json(older));
    check_error(hinted, 400, mcp_error::unsupported_protocol_version);
    CHECK(hinted.body()
              .value(QStringLiteral("error"))
              .toObject()
              .value(QStringLiteral("message"))
              .toString()
              .contains(QStringLiteral("initialize")));

    // The client capabilities are required, the client info is not.
    QJsonObject without_capabilities = meta();
    without_capabilities.remove(QStringLiteral("io.modelcontextprotocol/clientCapabilities"));
    check_error(post(protocol, modern_headers("tools/list"),
                     json(request(3, QStringLiteral("tools/list"),
                                  QJsonObject{{QStringLiteral("_meta"), without_capabilities}}))),
                400, mcp_error::invalid_params);
    QJsonObject anonymous = meta();
    anonymous.remove(QStringLiteral("io.modelcontextprotocol/clientInfo"));
    CHECK(post(protocol, modern_headers("tools/list"),
               json(request(4, QStringLiteral("tools/list"),
                            QJsonObject{{QStringLiteral("_meta"), anonymous}})))
              .reply()
              .status == 200);

    // The version header alone makes a request modern; then _meta is missing.
    check_error(post(protocol, modern_headers("tools/list"),
                     json(request(5, QStringLiteral("tools/list")))),
                400, mcp_error::invalid_params);

    // A version that is not a string.
    QJsonObject numeric = meta();
    numeric.insert(QStringLiteral("io.modelcontextprotocol/protocolVersion"), 2026);
    check_error(post(protocol, modern_headers("tools/list"),
                     json(request(6, QStringLiteral("tools/list"),
                                  QJsonObject{{QStringLiteral("_meta"), numeric}}))),
                400, mcp_error::invalid_params);

    // Unknown methods, among them those of the session revisions.
    for (const char* method : {"ping", "initialize/again", "resources/list", "prompts/list"}) {
        INFO(method);
        check_error(
            post(protocol, modern_headers(method), json(modern(7, QString::fromLatin1(method)))),
            404, mcp_error::method_not_found);
    }

    // Notifications are accepted without effect; responses are not expected.
    const Exchange notified = post(
        protocol, modern_headers("notifications/whatever"),
        json(request(QJsonValue(QJsonValue::Undefined), QStringLiteral("notifications/whatever"),
                     QJsonObject{{QStringLiteral("_meta"), meta()}})));
    CHECK(notified.reply().status == 202);
    CHECK(notified.reply().body.isEmpty());
    QJsonObject response{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                         {QStringLiteral("id"), 1},
                         {QStringLiteral("result"), QJsonObject{}}};
    // A response has no method, so it is of the modern era only by the version header.
    check_error(post(protocol, modern_headers("x"), json(response)), 400,
                mcp_error::invalid_request);
}

TEST_CASE("mcp protocol: malformed messages", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    const McpHeaders headers = modern_headers("tools/list");

    const Exchange garbage = post(protocol, headers, "{\"jsonrpc\": \"2.0\", ");
    check_error(garbage, 400, mcp_error::parse_error);
    CHECK_FALSE(garbage.body().contains(QStringLiteral("id")));
    check_error(post(protocol, headers, ""), 400, mcp_error::parse_error);
    check_error(post(protocol, headers, "\xff\xfe"), 400, mcp_error::parse_error);

    // Batches belong to none of the revisions.
    check_error(post(protocol, headers,
                     "[" + json(modern(1, QStringLiteral("tools/list"))) + "," +
                         json(modern(2, QStringLiteral("tools/list"))) + "]"),
                400, mcp_error::invalid_request);
    check_error(post(protocol, headers, "[]"), 400, mcp_error::invalid_request);

    QJsonObject wrong_version = modern(1, QStringLiteral("tools/list"));
    wrong_version.insert(QStringLiteral("jsonrpc"), QStringLiteral("1.0"));
    const Exchange old_rpc = post(protocol, headers, json(wrong_version));
    check_error(old_rpc, 400, mcp_error::invalid_request);
    CHECK(old_rpc.body().value(QStringLiteral("id")) == 1);

    for (const QJsonValue& id : {QJsonValue(QJsonValue::Null), QJsonValue(1.5), QJsonValue(true),
                                 QJsonValue(QJsonObject{}), QJsonValue(QJsonArray{})}) {
        QJsonObject message = modern(1, QStringLiteral("tools/list"));
        message.insert(QStringLiteral("id"), id);
        const Exchange refused = post(protocol, headers, json(message));
        check_error(refused, 400, mcp_error::invalid_request);
        CHECK_FALSE(refused.body().contains(QStringLiteral("id")));
    }
    // A string id is as good as a number.
    QJsonObject string_id = modern(1, QStringLiteral("tools/list"));
    string_id.insert(QStringLiteral("id"), QStringLiteral("abc"));
    const Exchange named = post(protocol, headers, json(string_id));
    CHECK(named.reply().status == 200);
    CHECK(named.body().value(QStringLiteral("id")) == QStringLiteral("abc"));

    QJsonObject numeric_method = modern(1, QStringLiteral("tools/list"));
    numeric_method.insert(QStringLiteral("method"), 5);
    check_error(post(protocol, headers, json(numeric_method)), 400, mcp_error::invalid_request);
    QJsonObject no_method{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                          {QStringLiteral("id"), 1}};
    check_error(post(protocol, headers, json(no_method)), 400, mcp_error::invalid_request);

    QJsonObject array_params = modern(1, QStringLiteral("tools/list"));
    array_params.insert(QStringLiteral("params"), QJsonArray{1, 2});
    check_error(post(protocol, headers, json(array_params)), 400, mcp_error::invalid_params);

    // A JSON value that is not an object: valid JSON, an invalid request.
    for (const char* body : {"42", "\"text\"", "null", "true", " 1.5 "}) {
        INFO(body);
        check_error(post(protocol, headers, body), 400, mcp_error::invalid_request);
    }
    // What is not one JSON value stays a parse error.
    for (const char* body : {"1 2", "1,2", "]", "[1]]"}) {
        INFO(body);
        check_error(post(protocol, headers, body), 400, mcp_error::parse_error);
    }
    CHECK(tools.clients.empty());
}

TEST_CASE("mcp protocol: sessions of the initialize revisions", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    std::vector<McpClient> seen;
    protocol.set_request_observer([&](const McpClient& client) { seen.push_back(client); });

    // Version negotiation: a revision the server speaks with a session is kept, any other gets
    // the newest one.
    const std::vector<std::pair<QString, QString>> negotiations{
        {QStringLiteral("2025-11-25"), QStringLiteral("2025-11-25")},
        {QStringLiteral("2025-06-18"), QStringLiteral("2025-06-18")},
        {QStringLiteral("2025-03-26"), QStringLiteral("2025-11-25")},
        {QStringLiteral("2024-11-05"), QStringLiteral("2025-11-25")},
        {current, QStringLiteral("2025-11-25")},
        {QStringLiteral("garbage"), QStringLiteral("2025-11-25")}};
    for (const auto& [asked, given] : negotiations) {
        INFO(asked.toStdString());
        const Exchange started =
            post(protocol, {},
                 json(request(1, QStringLiteral("initialize"),
                              QJsonObject{{QStringLiteral("protocolVersion"), asked},
                                          {QStringLiteral("capabilities"), QJsonObject{}}})));
        REQUIRE(started.reply().status == 200);
        const QJsonObject result = started.result();
        CHECK(result.value(QStringLiteral("protocolVersion")) == given);
        CHECK(result.value(QStringLiteral("serverInfo")).toObject().value(QStringLiteral("name")) ==
              QStringLiteral("starbench-test"));
        CHECK(result.value(QStringLiteral("capabilities"))
                  .toObject()
                  .contains(QStringLiteral("tools")));
        CHECK(result.value(QStringLiteral("instructions")) == QStringLiteral("Use the tools."));
        CHECK_FALSE(result.contains(QStringLiteral("resultType")));
        const QByteArray session = started.header("mcp-session-id");
        CHECK(session.size() == 32);
        CHECK(std::all_of(session.begin(), session.end(),
                          [](char c) { return c > 0x20 && c < 0x7F; }));
    }
    CHECK(protocol.session_count() == negotiations.size());

    // initialize needs a version and an id.
    check_error(post(protocol, {}, json(request(1, QStringLiteral("initialize")))), 200,
                mcp_error::invalid_params);
    check_error(post(protocol, {},
                     json(request(QJsonValue(QJsonValue::Undefined), QStringLiteral("initialize"),
                                  QJsonObject{{QStringLiteral("protocolVersion"),
                                               QStringLiteral("2025-11-25")}}))),
                400, mcp_error::invalid_request);

    const QByteArray session = open_session(protocol, QStringLiteral("2025-06-18"));
    const McpHeaders headers{{"mcp-session-id", session}, {"mcp-protocol-version", "2025-06-18"}};

    const Exchange pinged = post(protocol, headers, json(request(2, QStringLiteral("ping"))));
    REQUIRE(pinged.reply().status == 200);
    CHECK(pinged.result().isEmpty());
    CHECK(pinged.body().value(QStringLiteral("id")) == 2);

    const Exchange listed = post(protocol, headers, json(request(3, QStringLiteral("tools/list"))));
    REQUIRE(listed.reply().status == 200);
    CHECK(listed.result().value(QStringLiteral("tools")).toArray() == tools.definitions());
    CHECK_FALSE(listed.result().contains(QStringLiteral("resultType")));

    const Exchange called = post(
        protocol, headers,
        json(request(4, QStringLiteral("tools/call"),
                     call_params(QStringLiteral("echo"), QJsonObject{{QStringLiteral("a"), 1}}))));
    REQUIRE(called.reply().status == 200);
    CHECK(called.result().value(QStringLiteral("isError")) == false);
    CHECK_FALSE(called.result().contains(QStringLiteral("resultType")));
    CHECK_FALSE(called.result().contains(QStringLiteral("_meta")));
    REQUIRE_FALSE(tools.clients.empty());
    CHECK(tools.clients.back().name == QStringLiteral("old"));
    CHECK(tools.clients.back().protocol_version == QStringLiteral("2025-06-18"));
    CHECK(seen.back().name == QStringLiteral("old"));

    // Without the version header, the session's revision applies.
    const Exchange headerless =
        post(protocol, {{"mcp-session-id", session}}, json(request(5, QStringLiteral("ping"))));
    CHECK(headerless.reply().status == 200);

    // Errors of a session: unknown methods, an unknown cursor, a version the session does not
    // speak, a missing or unknown session.
    check_error(post(protocol, headers, json(request(6, QStringLiteral("resources/list")))), 200,
                mcp_error::method_not_found);
    check_error(post(protocol, headers,
                     json(request(7, QStringLiteral("tools/list"),
                                  QJsonObject{{QStringLiteral("cursor"), QStringLiteral("2")}}))),
                200, mcp_error::invalid_params);
    check_error(
        post(protocol, headers,
             json(request(8, QStringLiteral("tools/call"), call_params(QStringLiteral("zzz"))))),
        200, mcp_error::invalid_params);
    McpHeaders wrong_version = headers;
    wrong_version["mcp-protocol-version"] = "2019-01-01";
    check_error(post(protocol, wrong_version, json(request(9, QStringLiteral("ping")))), 400,
                mcp_error::invalid_request);
    check_error(post(protocol, {}, json(request(10, QStringLiteral("ping")))), 400,
                mcp_error::invalid_request);
    check_error(
        post(protocol, {{"mcp-session-id", "unknown"}}, json(request(11, QStringLiteral("ping")))),
        404, mcp_error::invalid_request);

    // Notifications and responses of a session are accepted.
    CHECK(post(protocol, headers,
               json(request(QJsonValue(QJsonValue::Undefined),
                            QStringLiteral("notifications/other"))))
              .reply()
              .status == 202);
    CHECK(post(protocol, headers,
               json(QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                                {QStringLiteral("id"), 99},
                                {QStringLiteral("result"), QJsonObject{}}}))
              .reply()
              .status == 202);

    // DELETE ends the session.
    const auto before = protocol.session_count();
    CHECK(protocol.remove_session(headers).status == 204);
    CHECK(protocol.session_count() == before - 1);
    CHECK(protocol.remove_session(headers).status == 404);
    CHECK(protocol.remove_session({}).status == 400);
    check_error(post(protocol, headers, json(request(12, QStringLiteral("ping")))), 404,
                mcp_error::invalid_request);
}

TEST_CASE("mcp protocol: the oldest sessions end beyond the limit", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    protocol.set_session_limit(2);
    const QByteArray first = open_session(protocol);
    const QByteArray second = open_session(protocol);
    // Using the first makes the second the one used least recently.
    CHECK(post(protocol, {{"mcp-session-id", first}}, json(request(1, QStringLiteral("ping"))))
              .reply()
              .status == 200);
    const QByteArray third = open_session(protocol);
    CHECK(protocol.session_count() == 2);
    CHECK(post(protocol, {{"mcp-session-id", first}}, json(request(2, QStringLiteral("ping"))))
              .reply()
              .status == 200);
    CHECK(post(protocol, {{"mcp-session-id", second}}, json(request(3, QStringLiteral("ping"))))
              .reply()
              .status == 404);
    CHECK(post(protocol, {{"mcp-session-id", third}}, json(request(4, QStringLiteral("ping"))))
              .reply()
              .status == 200);
}

TEST_CASE("mcp protocol: pending calls, abandoned and cancelled", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    const QByteArray slow_call =
        json(modern(1, QStringLiteral("tools/call"), call_params(QStringLiteral("slow"))));

    SECTION("a modern call answers when the tool has finished") {
        const Exchange pending = post(protocol, modern_headers("tools/call", "slow"), slow_call);
        CHECK(pending.replies->empty());
        CHECK(protocol.pending_calls() == 1);
        // Other requests go on meanwhile.
        CHECK(post(protocol, modern_headers("tools/list"),
                   json(modern(2, QStringLiteral("tools/list"))))
                  .reply()
                  .status == 200);
        tools.finish_slow();
        REQUIRE(pending.replies->size() == 1);
        CHECK(pending.result().value(QStringLiteral("resultType")) == QStringLiteral("complete"));
        CHECK(protocol.pending_calls() == 0);
    }

    SECTION("a closed connection cancels a modern call") {
        const Exchange pending = post(protocol, modern_headers("tools/call", "slow"), slow_call);
        REQUIRE(tools.slow.size() == 1);
        protocol.abandon(pending.number);
        CHECK(tools.slow.front()->cancelled);
        CHECK(protocol.pending_calls() == 0);
        // The tool may still finish; nobody is answered.
        tools.finish_slow();
        CHECK(pending.replies->empty());
        // Abandoning what is not pending does nothing.
        protocol.abandon(pending.number);
        protocol.abandon(12345);
    }

    SECTION("a closed connection does not cancel a call of a session; notifications/cancelled "
            "does") {
        const QByteArray session = open_session(protocol);
        const McpHeaders headers{{"mcp-session-id", session}};
        const Exchange first = post(protocol, headers,
                                    json(request(QStringLiteral("a"), QStringLiteral("tools/call"),
                                                 call_params(QStringLiteral("slow")))));
        protocol.abandon(first.number);
        REQUIRE(tools.slow.size() == 1);
        CHECK_FALSE(tools.slow[0]->cancelled);
        // Its work goes on and is counted.
        CHECK(protocol.pending_calls() == 1);

        const Exchange second = post(protocol, headers,
                                     json(request(QStringLiteral("b"), QStringLiteral("tools/call"),
                                                  call_params(QStringLiteral("slow")))));
        REQUIRE(tools.slow.size() == 2);
        // Another session cannot cancel it, nor can a request id that does not match.
        const QByteArray other = open_session(protocol);
        const auto cancel = [&](const QByteArray& in, const QJsonValue& id) {
            return post(
                protocol, {{"mcp-session-id", in}},
                json(request(QJsonValue(QJsonValue::Undefined),
                             QStringLiteral("notifications/cancelled"),
                             QJsonObject{{QStringLiteral("requestId"), id},
                                         {QStringLiteral("reason"), QStringLiteral("test")}})));
        };
        CHECK(cancel(other, QStringLiteral("b")).reply().status == 202);
        CHECK(cancel(session, QStringLiteral("c")).reply().status == 202);
        CHECK_FALSE(tools.slow[1]->cancelled);
        CHECK(cancel(session, QStringLiteral("b")).reply().status == 202);
        CHECK(tools.slow[1]->cancelled);
        // The call whose connection closed can still be cancelled.
        CHECK(cancel(session, QStringLiteral("a")).reply().status == 202);
        CHECK(tools.slow[0]->cancelled);
        // The call still ends with its result.
        tools.finish_slow();
        REQUIRE(second.replies->size() == 1);
        CHECK(second.body().value(QStringLiteral("id")) == QStringLiteral("b"));
        CHECK(first.replies->empty());
        CHECK(protocol.pending_calls() == 0);
    }

    SECTION("the end of the protocol cancels pending calls") {
        auto owned = std::make_unique<McpProtocol>(tools, info());
        const Exchange pending = post(*owned, modern_headers("tools/call", "slow"), slow_call);
        REQUIRE(tools.slow.size() == 1);
        owned.reset();
        CHECK(tools.slow[0]->cancelled);
        tools.finish_slow();
        CHECK(pending.replies->empty());
    }
}

TEST_CASE("mcp protocol: thousands of random and mutated messages", "[app][mcp][fuzz]") {
    // Every message gets exactly one well-formed answer (or none while a call is pending), and
    // nothing crashes or hangs.
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    protocol.set_session_limit(8);
    std::mt19937 random(20261204);
    const auto chance = [&](int percent) {
        return std::uniform_int_distribution<int>(0, 99)(random) < percent;
    };
    const auto pick = [&](const auto& list) {
        return list[std::uniform_int_distribution<std::size_t>(0, list.size() - 1)(random)];
    };

    std::vector<QByteArray> sessions{open_session(protocol)};
    // Valid messages with the headers that go with them; those without headers are sent with a
    // session.
    const std::vector<std::pair<QByteArray, McpHeaders>> seeds{
        {json(modern(1, QStringLiteral("server/discover"))), modern_headers("server/discover")},
        {json(modern(2, QStringLiteral("tools/list"))), modern_headers("tools/list")},
        {json(modern(3, QStringLiteral("tools/call"),
                     call_params(QStringLiteral("echo"), QJsonObject{{QStringLiteral("x"), 1}}))),
         modern_headers("tools/call", "echo")},
        {json(modern(4, QStringLiteral("tools/call"), call_params(QStringLiteral("slow")))),
         modern_headers("tools/call", "slow")},
        {json(modern(5, QStringLiteral("tools/call"), call_params(QStringLiteral("fail")))),
         modern_headers("tools/call", "fail")},
        {json(request(6, QStringLiteral("initialize"),
                      QJsonObject{{QStringLiteral("protocolVersion"), QStringLiteral("2025-06-18")},
                                  {QStringLiteral("capabilities"), QJsonObject{}}})),
         McpHeaders{}},
        {json(request(7, QStringLiteral("ping"))), McpHeaders{}},
        {json(request(8, QStringLiteral("tools/list"))), McpHeaders{}},
        {json(request(9, QStringLiteral("tools/call"), call_params(QStringLiteral("slow")))),
         McpHeaders{}},
        {json(request(QJsonValue(QJsonValue::Undefined), QStringLiteral("notifications/cancelled"),
                      QJsonObject{{QStringLiteral("requestId"), 9}})),
         McpHeaders{}},
        {json(request(QJsonValue(QJsonValue::Undefined),
                      QStringLiteral("notifications/initialized"))),
         McpHeaders{}},
        {QByteArray("[{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}]"), McpHeaders{}},
    };
    const std::vector<QByteArray> tokens{"{",
                                         "}",
                                         "[",
                                         "]",
                                         ",",
                                         ":",
                                         "\"",
                                         "null",
                                         "true",
                                         "-1e309",
                                         "1e400",
                                         "0.5",
                                         "\"_meta\"",
                                         "\"id\"",
                                         "\"method\"",
                                         "\"params\"",
                                         "\"tools/call\"",
                                         "\"name\"",
                                         "\\u0000",
                                         "\xc3\x28",
                                         "\xf0\x9f\x98\x80",
                                         "9007199254740993",
                                         "{}",
                                         "[]",
                                         "\"2.0\""};
    const std::vector<QByteArray> methods{"tools/call", "tools/list",    "server/discover",
                                          "ping",       "initialize",    "x",
                                          "",           "tools/call\x01"};
    const std::vector<QByteArray> names{
        "echo", "slow", "fail", "", "=?base64?ZWNobw==?=", "=?base64?", "\x7f"};
    const std::vector<QByteArray> versions{current.toLatin1(), "2025-11-25", "2025-06-18",
                                           "2024-11-05",       "",           "\xff"};

    int answered = 0;
    int pending = 0;
    std::map<int, int> statuses;
    for (int round = 0; round < 20000; ++round) {
        QByteArray body;
        McpHeaders headers;
        const int kind = std::uniform_int_distribution<int>(0, 4)(random);
        if (kind == 4) {
            // A valid message with its headers.
            const auto& [seed, seed_headers] = pick(seeds);
            body = seed;
            headers = seed_headers;
            if (headers.isEmpty()) {
                headers.insert("mcp-session-id", pick(sessions));
            }
        } else if (kind == 0) {
            // Random bytes.
            body.resize(std::uniform_int_distribution<int>(0, 200)(random));
            for (char& byte : body) {
                byte = static_cast<char>(std::uniform_int_distribution<int>(0, 255)(random));
            }
        } else if (kind == 1) {
            // Random tokens.
            const int count = std::uniform_int_distribution<int>(1, 30)(random);
            for (int i = 0; i < count; ++i) {
                body += pick(tokens);
            }
        } else {
            // A valid message, mutated a little or a lot, mostly with its headers.
            const auto& [seed, seed_headers] = pick(seeds);
            body = seed;
            if (chance(70)) {
                headers = seed_headers;
                if (headers.isEmpty()) {
                    headers.insert("mcp-session-id", pick(sessions));
                }
            }
            const int mutations = kind == 2 ? 1 : std::uniform_int_distribution<int>(1, 8)(random);
            for (int i = 0; i < mutations && !body.isEmpty(); ++i) {
                const auto at = static_cast<qsizetype>(
                    std::uniform_int_distribution<qsizetype>(0, body.size() - 1)(random));
                switch (std::uniform_int_distribution<int>(0, 4)(random)) {
                case 0:
                    body[at] =
                        static_cast<char>(std::uniform_int_distribution<int>(0, 255)(random));
                    break;
                case 1:
                    body.remove(at, std::uniform_int_distribution<qsizetype>(1, 8)(random));
                    break;
                case 2:
                    body.insert(at, pick(tokens));
                    break;
                case 3:
                    body.truncate(at);
                    break;
                default:
                    body.insert(at, body.mid(at, 16));
                    break;
                }
            }
        }
        // Headers changed at random.
        if (chance(headers.isEmpty() ? 60 : 10)) {
            headers.insert("mcp-protocol-version", pick(versions));
        }
        if (chance(headers.isEmpty() ? 60 : 10)) {
            headers.insert("mcp-method", pick(methods));
        }
        if (chance(headers.isEmpty() ? 40 : 10)) {
            headers.insert("mcp-name", pick(names));
        }
        if (chance(headers.isEmpty() ? 40 : 5)) {
            headers.insert("mcp-session-id", chance(80) ? pick(sessions) : QByteArray("bogus"));
        }
        if (chance(5)) {
            headers.remove(pick(std::vector<QByteArray>{"mcp-protocol-version", "mcp-method",
                                                        "mcp-name", "mcp-session-id"}));
        }

        INFO("round " << round << ": " << body.toStdString());
        const Exchange exchange = post(protocol, headers, body);
        if (exchange.replies->empty()) {
            ++pending;
        } else {
            ++answered;
            REQUIRE(exchange.replies->size() == 1);
            const McpReply& reply = exchange.replies->front();
            ++statuses[reply.status];
            REQUIRE((reply.status == 200 || reply.status == 202 || reply.status == 204 ||
                     reply.status == 400 || reply.status == 404));
            if (reply.status == 202) {
                CHECK(reply.body.isEmpty());
            } else {
                QJsonParseError error{};
                const QJsonDocument document = QJsonDocument::fromJson(reply.body, &error);
                REQUIRE(error.error == QJsonParseError::NoError);
                const QJsonObject object = document.object();
                REQUIRE(object.value(QStringLiteral("jsonrpc")) == QStringLiteral("2.0"));
                REQUIRE(object.contains(QStringLiteral("result")) !=
                        object.contains(QStringLiteral("error")));
                if (object.contains(QStringLiteral("error"))) {
                    const QJsonObject failure = object.value(QStringLiteral("error")).toObject();
                    REQUIRE(failure.value(QStringLiteral("code")).isDouble());
                    REQUIRE(failure.value(QStringLiteral("message")).isString());
                } else {
                    REQUIRE(reply.status == 200);
                }
            }
            const QByteArray session = exchange.header("mcp-session-id");
            if (!session.isEmpty()) {
                sessions.push_back(session);
            }
        }
        // Some pending calls end, some are abandoned.
        if (chance(10)) {
            tools.finish_slow();
        } else if (chance(10)) {
            protocol.abandon(exchange.number);
        }
    }
    tools.finish_slow();
    CHECK(protocol.pending_calls() == 0);
    CHECK(protocol.session_count() <= 8);
    CHECK(answered > 10000);
    // The mutations reached the protocol's methods, not only the parser.
    CHECK(statuses[200] > 1000);
    CHECK(statuses[400] > 2000);
    CHECK(statuses[404] > 0);
    CHECK(statuses[202] > 0);
    CHECK(pending > 0);
    UNSCOPED_INFO("answered " << answered << ", pending " << pending);
}

TEST_CASE("mcp protocol: error bodies", "[app][mcp]") {
    const QJsonObject without_id = parsed(starbench::app::mcp_error_body(
        QJsonValue(QJsonValue::Undefined), -32600, QStringLiteral("x")));
    CHECK_FALSE(without_id.contains(QStringLiteral("id")));
    const QJsonObject null_id = parsed(
        starbench::app::mcp_error_body(QJsonValue(QJsonValue::Null), -32600, QStringLiteral("x")));
    CHECK_FALSE(null_id.contains(QStringLiteral("id")));
    const QJsonObject with_data = parsed(starbench::app::mcp_error_body(
        3, -32022, QStringLiteral("y"), QJsonObject{{QStringLiteral("a"), 1}}));
    CHECK(with_data.value(QStringLiteral("id")) == 3);
    CHECK(with_data.value(QStringLiteral("error"))
              .toObject()
              .value(QStringLiteral("data"))
              .toObject() == QJsonObject{{QStringLiteral("a"), 1}});
}

TEST_CASE("mcp protocol: a tool that throws answers as a failed tool", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    const Exchange thrown =
        post(protocol, modern_headers("tools/call", "throw"),
             json(modern(1, QStringLiteral("tools/call"), call_params(QStringLiteral("throw")))));
    REQUIRE(thrown.reply().status == 200);
    CHECK(thrown.body().value(QStringLiteral("id")) == 1);
    const QJsonObject result = thrown.result();
    CHECK(result.value(QStringLiteral("isError")) == true);
    CHECK(result.value(QStringLiteral("content"))
              .toArray()
              .first()
              .toObject()
              .value(QStringLiteral("text"))
              .toString()
              .contains(QStringLiteral("too long")));
    CHECK(protocol.pending_calls() == 0);
}

TEST_CASE("mcp protocol: responses, explicit nulls and the session's revision", "[app][mcp]") {
    TestToolbox tools;
    McpProtocol protocol(tools, info());
    const QByteArray session = open_session(protocol, QStringLiteral("2025-06-18"));
    const McpHeaders headers{{"mcp-session-id", session}, {"mcp-protocol-version", "2025-06-18"}};

    // A response has an id and exactly one of result and an error object.
    const auto response = [](const QJsonObject& members) {
        QJsonObject object{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")}};
        for (auto entry = members.begin(); entry != members.end(); ++entry) {
            object.insert(entry.key(), entry.value());
        }
        return json(object);
    };
    check_error(post(protocol, headers,
                     response({{QStringLiteral("id"), 1},
                               {QStringLiteral("result"), 3},
                               {QStringLiteral("error"), false}})),
                400, mcp_error::invalid_request);
    check_error(post(protocol, headers,
                     response({{QStringLiteral("id"), 1}, {QStringLiteral("error"), false}})),
                400, mcp_error::invalid_request);
    check_error(post(protocol, headers, response({{QStringLiteral("result"), 3}})), 400,
                mcp_error::invalid_request);
    CHECK(post(protocol, headers,
               response({{QStringLiteral("id"), 1},
                         {QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), 1},
                                      {QStringLiteral("message"), QStringLiteral("x")}}}}))
              .reply()
              .status == 202);

    // null where the schema has no null.
    const Exchange no_arguments =
        post(protocol, headers,
             json(request(2, QStringLiteral("tools/call"),
                          QJsonObject{{QStringLiteral("name"), QStringLiteral("echo")},
                                      {QStringLiteral("arguments"), QJsonValue::Null}})));
    check_error(no_arguments, 200, mcp_error::invalid_params);
    check_error(post(protocol, headers,
                     json(request(3, QStringLiteral("tools/list"),
                                  QJsonObject{{QStringLiteral("cursor"), QJsonValue::Null}}))),
                200, mcp_error::invalid_params);
    check_error(post(protocol, modern_headers("tools/list"),
                     json(modern(4, QStringLiteral("tools/list"),
                                 QJsonObject{{QStringLiteral("cursor"), QJsonValue::Null}}))),
                200, mcp_error::invalid_params);

    // The revision negotiated for the session, not another one the server speaks.
    McpHeaders other = headers;
    other["mcp-protocol-version"] = "2025-11-25";
    check_error(post(protocol, other, json(request(5, QStringLiteral("ping")))), 400,
                mcp_error::invalid_request);
    CHECK(protocol.remove_session(other).status == 400);
    CHECK(protocol.session_count() == 1);
    CHECK(protocol.remove_session(headers).status == 204);
    CHECK(protocol.session_count() == 0);
}
