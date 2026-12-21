// SPDX-License-Identifier: GPL-3.0-or-later

// The HTTP transport of the MCP server, with raw sockets on the loopback interface and a port the
// system chooses: access key, Host and Origin, the limits, slow, aborted and simultaneous
// clients.

#include "app_test_support.h"
#include "mcp_http.h"
#include "mcp_protocol.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTest>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

using starbench::app::McpClient;
using starbench::app::McpHeaders;
using starbench::app::McpHttpLimits;
using starbench::app::McpHttpServer;
using starbench::app::McpListenError;
using starbench::app::McpProtocol;
using starbench::app::McpRefusal;
using starbench::app::McpServerInfo;
using starbench::app::McpToolbox;
using starbench::app::McpToolResult;
using starbench::app::test::wait_until;

Q_DECLARE_METATYPE(starbench::app::McpRefusal)

namespace {

using namespace std::chrono_literals;

const QByteArray token = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
const QByteArray version = starbench::app::mcp_current_version;

/// "echo" answers at once, "slow" when the test says so.
class TestToolbox : public McpToolbox {
  public:
    struct Slow {
        std::function<void(McpToolResult)> done;
        bool cancelled = false;
    };

    [[nodiscard]] QJsonArray definitions() const override {
        QJsonArray tools;
        for (const char* name : {"echo", "slow"}) {
            tools.append(
                QJsonObject{{QStringLiteral("name"), QString::fromLatin1(name)},
                            {QStringLiteral("inputSchema"),
                             QJsonObject{{QStringLiteral("type"), QStringLiteral("object")}}}});
        }
        return tools;
    }

    std::function<void()> call(const QString& name, const QJsonObject& arguments,
                               const McpClient& /*client*/,
                               std::function<void(McpToolResult)> done) override {
        if (name == QStringLiteral("echo")) {
            done(McpToolResult::data(QStringLiteral("Echo."), arguments));
            return {};
        }
        slow.push_back(std::make_shared<Slow>(Slow{std::move(done), false}));
        return [call = slow.back()] { call->cancelled = true; };
    }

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
};

/// A server on a port of the system's choice.
struct Server {
    explicit Server(const McpHttpLimits& limits = {}) {
        http.set_token(token);
        http.set_limits(limits);
        QString detail;
        REQUIRE(http.listen(0, &detail) == McpListenError::none);
        REQUIRE(http.port() != 0);
    }

    TestToolbox tools;
    McpProtocol protocol{tools, McpServerInfo{QStringLiteral("test"), {}, QStringLiteral("1"), {}}};
    McpHttpServer http{protocol};
};

struct Response {
    int status = 0;
    McpHeaders headers;
    QByteArray body;

    [[nodiscard]] QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
};

/// A client that writes bytes and reads HTTP responses.
class Client {
  public:
    explicit Client(quint16 port,
                    const QHostAddress& address = QHostAddress(QHostAddress::LocalHost)) {
        QObject::connect(&socket_, &QTcpSocket::readyRead,
                         [this] { buffer_ += socket_.readAll(); });
        // The server may answer and close at once (too many connections), so connected is
        // what counts, not the state.
        QObject::connect(&socket_, &QTcpSocket::connected, [this] { connected_ = true; });
        socket_.connectToHost(address, port);
        REQUIRE(wait_until([&] { return connected_; }, 10s));
    }

    void send(const QByteArray& bytes) {
        socket_.write(bytes);
        socket_.flush();
    }

    /// The next response, or nothing if none comes in time.
    std::optional<Response> response(std::chrono::milliseconds timeout = 20s) {
        std::optional<Response> result;
        wait_until([&] { return (result = take()).has_value() || closed_now(); }, timeout);
        if (!result) {
            result = take();
        }
        return result;
    }

    /// Whether the server closes the connection in time.
    bool closed(std::chrono::milliseconds timeout = 10s) {
        return wait_until([&] { return closed_now(); }, timeout);
    }

    void abort() { socket_.abort(); }

    [[nodiscard]] const QByteArray& buffer() const noexcept { return buffer_; }

  private:
    bool closed_now() {
        buffer_ += socket_.readAll();
        return socket_.state() == QAbstractSocket::UnconnectedState;
    }

    std::optional<Response> take() {
        const qsizetype end = buffer_.indexOf("\r\n\r\n");
        if (end < 0) {
            return std::nullopt;
        }
        const QList<QByteArray> lines = buffer_.left(end).split('\n');
        Response response;
        response.status = lines.front().split(' ').value(1).toInt();
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines[i].trimmed();
            const qsizetype colon = line.indexOf(':');
            response.headers.insert(line.left(colon).toLower(), line.mid(colon + 1).trimmed());
        }
        const qsizetype length = response.headers.value("content-length", "0").toLongLong();
        if (buffer_.size() < end + 4 + length) {
            return std::nullopt;
        }
        response.body = buffer_.mid(end + 4, length);
        buffer_.remove(0, end + 4 + length);
        return response;
    }

    QTcpSocket socket_;
    QByteArray buffer_;
    bool connected_ = false;
};

QByteArray message(int id, const QString& method, QJsonObject params = {}) {
    params.insert(
        QStringLiteral("_meta"),
        QJsonObject{{QStringLiteral("io.modelcontextprotocol/protocolVersion"),
                     QString::fromLatin1(version)},
                    {QStringLiteral("io.modelcontextprotocol/clientCapabilities"), QJsonObject{}}});
    return QJsonDocument(QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                                     {QStringLiteral("id"), id},
                                     {QStringLiteral("method"), method},
                                     {QStringLiteral("params"), params}})
        .toJson(QJsonDocument::Compact);
}

QByteArray call_message(int id, const char* tool) {
    return message(id, QStringLiteral("tools/call"),
                   QJsonObject{{QStringLiteral("name"), QString::fromLatin1(tool)},
                               {QStringLiteral("arguments"), QJsonObject{}}});
}

/// A request; headers with an empty value are left out, the others replace the defaults.
QByteArray request(quint16 port, const QByteArray& body,
                   const std::vector<std::pair<QByteArray, QByteArray>>& changes = {},
                   const QByteArray& line = "POST /mcp HTTP/1.1") {
    const QJsonObject object = QJsonDocument::fromJson(body).object();
    const QByteArray method = object.value(QStringLiteral("method")).toString().toLatin1();
    std::vector<std::pair<QByteArray, QByteArray>> headers{
        {"Host", "127.0.0.1:" + QByteArray::number(port)},
        {"Authorization", "Bearer " + token},
        {"Content-Type", "application/json"},
        {"Accept", "application/json, text/event-stream"},
        {"MCP-Protocol-Version", version},
        {"Mcp-Method", method},
        {"Content-Length", QByteArray::number(body.size())}};
    if (method == "tools/call") {
        headers.emplace_back("Mcp-Name", object.value(QStringLiteral("params"))
                                             .toObject()
                                             .value(QStringLiteral("name"))
                                             .toString()
                                             .toLatin1());
    }
    for (const auto& [name, value] : changes) {
        const auto found = std::find_if(headers.begin(), headers.end(),
                                        [&](const auto& entry) { return entry.first == name; });
        if (found != headers.end()) {
            found->second = value;
        } else {
            headers.emplace_back(name, value);
        }
    }
    QByteArray bytes = line + "\r\n";
    for (const auto& [name, value] : headers) {
        if (!value.isEmpty()) {
            bytes += name + ": " + value + "\r\n";
        }
    }
    return bytes + "\r\n" + body;
}

QByteArray list_request(quint16 port, int id = 1,
                        const std::vector<std::pair<QByteArray, QByteArray>>& changes = {}) {
    return request(port, message(id, QStringLiteral("tools/list")), changes);
}

/// The status of the answer to one request on a new connection, which the server then closes
/// unless it succeeded.
int status_of(quint16 port, const QByteArray& bytes) {
    Client client(port);
    client.send(bytes);
    const auto response = client.response();
    REQUIRE(response.has_value());
    if (response->status >= 400) {
        CHECK(response->headers.value("connection") == "close");
        CHECK(client.closed());
        // Errors of the transport are JSON-RPC errors too.
        CHECK(response->json().value(QStringLiteral("error")).isObject());
    }
    return response->status;
}

} // namespace

TEST_CASE("mcp http: requests are answered on keep-alive connections", "[app][mcp]") {
    Server server;
    CHECK(server.http.listening());
    Client client(server.http.port());
    QSignalSpy connections(&server.http, &McpHttpServer::connections_changed);

    client.send(list_request(server.http.port(), 1));
    auto response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 200);
    CHECK(response->headers.value("content-type") == "application/json");
    CHECK(response->headers.value("connection") == "keep-alive");
    CHECK(response->headers.value("cache-control") == "no-store");
    CHECK(response->json().value(QStringLiteral("id")) == 1);
    CHECK(response->json()
              .value(QStringLiteral("result"))
              .toObject()
              .contains(QStringLiteral("tools")));
    CHECK(server.http.connection_count() == 1);

    // The same connection again, and two requests in one write (pipelined), answered in order.
    client.send(list_request(server.http.port(), 2));
    response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->json().value(QStringLiteral("id")) == 2);
    client.send(list_request(server.http.port(), 3) + list_request(server.http.port(), 4));
    for (int id : {3, 4}) {
        response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 200);
        CHECK(response->json().value(QStringLiteral("id")) == id);
    }

    // Connection: close, and HTTP/1.0, close after the answer.
    client.send(list_request(server.http.port(), 5, {{"Connection", "close"}}));
    response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 200);
    CHECK(response->headers.value("connection") == "close");
    CHECK(client.closed());
    CHECK(wait_until([&] { return server.http.connection_count() == 0; }, 10s));
    CHECK(connections.count() >= 1);

    Client old(server.http.port());
    old.send(request(server.http.port(), message(6, QStringLiteral("tools/list")), {},
                     "POST /mcp HTTP/1.0"));
    response = old.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 200);
    CHECK(old.closed());

    // A notification is accepted without a body.
    Client notifying(server.http.port());
    const QByteArray notification = R"({"jsonrpc":"2.0","method":"notifications/x",)"
                                    R"("params":{"_meta":{)"
                                    R"("io.modelcontextprotocol/protocolVersion":")" +
                                    version + R"("}}})";
    notifying.send(request(server.http.port(), notification, {{"Mcp-Method", "notifications/x"}}));
    response = notifying.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 202);
    CHECK(response->body.isEmpty());
}

TEST_CASE("mcp http: the access key is required", "[app][mcp]") {
    Server server;
    const quint16 port = server.http.port();
    QSignalSpy refused(&server.http, &McpHttpServer::refused);

    Client client(port);
    client.send(list_request(port, 1, {{"Authorization", ""}}));
    auto response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 401);
    CHECK(response->headers.value("www-authenticate").startsWith("Bearer"));
    CHECK(client.closed());
    REQUIRE(refused.count() == 1);
    CHECK(refused.at(0).at(0).value<McpRefusal>() == McpRefusal::no_token);

    QByteArray wrong = token;
    wrong[63] = 'e';
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", "Bearer " + wrong}})) == 401);
    CHECK(refused.last().at(0).value<McpRefusal>() == McpRefusal::wrong_token);
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", "Bearer " + token + "0"}})) ==
          401);
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", "Bearer " + token.left(63)}})) ==
          401);
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", "Bearer"}})) == 401);
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", "Basic " + token}})) == 401);
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", token}})) == 401);
    // The scheme is case-insensitive.
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", "bearer " + token}})) == 200);

    // Without a token of its own, the server refuses everything.
    server.http.set_token({});
    CHECK(status_of(port, list_request(port, 1)) == 401);
    CHECK(status_of(port, list_request(port, 1, {{"Authorization", "Bearer "}})) == 401);
    CHECK(server.tools.slow.empty());
}

TEST_CASE("mcp http: Host and Origin must be this machine's loopback interface", "[app][mcp]") {
    Server server;
    const quint16 port = server.http.port();
    const QByteArray port_text = QByteArray::number(port);
    QSignalSpy refused(&server.http, &McpHttpServer::refused);

    // DNS rebinding: a page of another host resolved to 127.0.0.1 sends its own name.
    CHECK(status_of(port, list_request(port, 1, {{"Host", "attacker.example:" + port_text}})) ==
          403);
    REQUIRE(refused.count() == 1);
    CHECK(refused.at(0).at(0).value<McpRefusal>() == McpRefusal::host);
    CHECK(refused.at(0).size() == 1); // No untrusted host in the log signal.
    CHECK(status_of(port, list_request(port, 1, {{"Host", "attacker.example"}})) == 403);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "127.0.0.1.nip.io:" + port_text}})) ==
          403);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "localhost.:" + port_text}})) == 403);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "127.0.0.2:" + port_text}})) == 403);
    CHECK(status_of(port, list_request(port, 1,
                                       {{"Host", "127.0.0.1:" + QByteArray::number(port ^ 1)}})) ==
          403);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "127.0.0.1:x"}})) == 403);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "[::1"}})) == 403);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "::1"}})) == 403);
    CHECK(status_of(port, list_request(port, 1, {{"Host", ""}})) == 400);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "localhost:" + port_text}})) == 200);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "LOCALHOST:" + port_text}})) == 200);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "localhost"}})) == 200);
    CHECK(status_of(port, list_request(port, 1, {{"Host", "[::1]:" + port_text}})) == 200);

    // Browsers send Origin; only pages on this machine's loopback interface are let through.
    CHECK(status_of(port, list_request(port, 1, {{"Origin", "https://attacker.example"}})) == 403);
    CHECK(refused.last().at(0).value<McpRefusal>() == McpRefusal::origin);
    CHECK(refused.last().size() == 1); // No untrusted origin either.
    CHECK(status_of(port, list_request(port, 1, {{"Origin", "null"}})) == 403);
    CHECK(status_of(port, list_request(port, 1,
                                       {{"Origin", "http://localhost.attacker.example"}})) == 403);
    CHECK(status_of(port, list_request(port, 1, {{"Origin", "file://"}})) == 403);
    CHECK(status_of(port, list_request(port, 1, {{"Origin", "http://localhost:3000"}})) == 200);
    CHECK(status_of(port, list_request(port, 1, {{"Origin", "http://127.0.0.1"}})) == 200);
    CHECK(status_of(port, list_request(port, 1, {{"Origin", "http://[::1]:8080"}})) == 200);
    // The host is checked before the key, so that a foreign page learns nothing about the key.
    CHECK(status_of(port,
                    list_request(port, 1, {{"Host", "attacker.example"}, {"Authorization", ""}})) ==
          403);
}

TEST_CASE("mcp http: what is not an MCP request is refused", "[app][mcp]") {
    McpHttpLimits limits;
    limits.body_bytes = 2048;
    limits.header_bytes = 1024;
    Server server(limits);
    const quint16 port = server.http.port();
    const QByteArray body = message(1, QStringLiteral("tools/list"));

    {
        Client client(port);
        client.send(request(port, {}, {{"Content-Length", ""}}, "GET /mcp HTTP/1.1"));
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 405);
        CHECK(response->headers.value("allow") == "POST, DELETE");
    }
    CHECK(status_of(port, request(port, body, {}, "PUT /mcp HTTP/1.1")) == 405);
    CHECK(status_of(port, request(port, body, {}, "POST /other HTTP/1.1")) == 404);
    CHECK(status_of(port, request(port, body, {}, "POST /mcp?x=1 HTTP/1.1")) == 404);
    CHECK(status_of(port, request(port, body, {}, "POST /mcp HTTP/2.0")) == 505);
    CHECK(status_of(port, request(port, body, {}, "POST  /mcp HTTP/1.1")) == 400);
    CHECK(status_of(port, request(port, body, {}, "POST /mcp")) == 400);
    CHECK(status_of(port, request(port, body, {{"Content-Length", ""}})) == 411);
    CHECK(status_of(port, request(port, body, {{"Transfer-Encoding", "chunked"}})) == 411);
    CHECK(status_of(port, request(port, body, {{"Content-Length", "-5"}})) == 400);
    CHECK(status_of(port, request(port, body, {{"Content-Length", "1x"}})) == 400);
    CHECK(status_of(port, request(port, body, {{"Content-Type", "text/plain"}})) == 415);
    CHECK(status_of(port, request(port, body,
                                  {{"Content-Type", "application/json; charset=utf-8"}})) == 200);
    CHECK(status_of(port, request(port, body, {{"Accept", "text/html"}})) == 406);
    CHECK(status_of(port, request(port, body, {{"Accept", "*/*"}})) == 200);
    // A quality of 0 refuses a type.
    CHECK(status_of(port, request(port, body, {{"Accept", "application/json;q=0"}})) == 406);
    CHECK(status_of(port, request(port, body, {{"Accept", "application/json; q=0.5"}})) == 200);
    CHECK(status_of(port, request(port, body, {{"Accept", ""}})) == 200);
    // Headers that decide what happens may not be given twice.
    CHECK(status_of(port, request(port, body)
                              .replace("Content-Type: application/json\r\n",
                                       "Content-Type: application/json\r\n"
                                       "Authorization: Bearer x\r\n")) == 400);
    CHECK(status_of(port, request(port, body).replace("\r\nAccept", "\nAccept")) == 400);
    CHECK(status_of(port, request(port, body).replace("\r\nAccept", "\r\n Accept")) == 400);
    CHECK(status_of(port, request(port, body).replace("Accept:", "Acc ept:")) == 400);
    CHECK(status_of(port, request(port, body, {{"X-Test", QByteArray("a\x01")}})) == 400);

    // Too large: a body above the limit is refused before it is read, headers above theirs too.
    {
        Client client(port);
        client.send(request(port, {}, {{"Content-Length", "2049"}}));
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 413);
        CHECK(client.closed());
    }
    CHECK(status_of(port, request(port, body, {{"X-Padding", QByteArray(1100, 'a')}})) == 431);
    {
        // Headers without end.
        Client client(port);
        client.send("POST /mcp HTTP/1.1\r\nX-Padding: " + QByteArray(1500, 'a'));
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 431);
    }
    {
        // A body of exactly the limit is read and reaches the protocol, whose error (it is not
        // JSON-RPC) leaves the connection open.
        Client client(port);
        client.send(request(port, "{" + QByteArray(2046, ' ') + "}"));
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 400);
        CHECK(response->json()
                  .value(QStringLiteral("error"))
                  .toObject()
                  .value(QStringLiteral("code")) == starbench::app::mcp_error::invalid_request);
        CHECK(response->headers.value("connection") == "keep-alive");
    }
    {
        // The limits hold for each request, however the bytes arrive: two requests near them,
        // sent at once, are both answered.
        const QByteArray padded = "{" + QByteArray(1700, ' ') + body.mid(1);
        Client client(port);
        client.send(request(port, padded) + request(port, padded));
        for (int i = 0; i < 2; ++i) {
            const auto response = client.response();
            REQUIRE(response.has_value());
            CHECK(response->status == 200);
        }
    }
    {
        // "close" among other tokens closes the connection after the answer.
        Client client(port);
        client.send(request(port, body, {{"Connection", "keep-alive, close"}}));
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 200);
        CHECK(response->headers.value("connection") == "close");
        CHECK(client.closed());
    }
}

TEST_CASE("mcp http: sessions end with DELETE", "[app][mcp]") {
    Server server;
    const quint16 port = server.http.port();
    Client client(port);
    const QByteArray initialize =
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":)"
        R"("2025-06-18","capabilities":{},"clientInfo":{"name":"old","version":"1"}}})";
    client.send(request(port, initialize, {{"MCP-Protocol-Version", ""}, {"Mcp-Method", ""}}));
    auto response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 200);
    const QByteArray session = response->headers.value("mcp-session-id");
    REQUIRE_FALSE(session.isEmpty());
    CHECK(server.protocol.session_count() == 1);

    client.send(request(port, R"({"jsonrpc":"2.0","id":2,"method":"ping"})",
                        {{"MCP-Protocol-Version", "2025-06-18"}, {"Mcp-Session-Id", session}}));
    response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 200);

    client.send(request(port, {},
                        {{"MCP-Protocol-Version", "2025-06-18"},
                         {"Mcp-Session-Id", session},
                         {"Content-Length", ""}},
                        "DELETE /mcp HTTP/1.1"));
    response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 204);
    // No Content-Length on a 204 answer (RFC 9110, section 8.6).
    CHECK_FALSE(response->headers.contains("content-length"));
    CHECK(server.protocol.session_count() == 0);
    client.send(request(port, R"({"jsonrpc":"2.0","id":3,"method":"ping"})",
                        {{"MCP-Protocol-Version", "2025-06-18"}, {"Mcp-Session-Id", session}}));
    response = client.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 404);
}

TEST_CASE("mcp http: slow and silent clients", "[app][mcp]") {
    McpHttpLimits limits;
    limits.request_time = 400ms;
    limits.idle_time = 400ms;
    Server server(limits);
    const quint16 port = server.http.port();
    const QByteArray bytes = list_request(port);

    SECTION("a request that does not arrive in time") {
        Client client(port);
        client.send(bytes.left(bytes.size() / 2));
        QElapsedTimer timer;
        timer.start();
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 408);
        CHECK(timer.elapsed() >= 300);
        CHECK(client.closed());
    }

    SECTION("a request whose body does not arrive in time") {
        Client client(port);
        client.send(bytes.left(bytes.size() - 3));
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 408);
    }

    SECTION("a connection without requests is closed") {
        Client client(port);
        CHECK(client.closed());
        CHECK(client.buffer().isEmpty());
        CHECK(wait_until([&] { return server.http.connection_count() == 0; }, 10s));
    }

    SECTION("a blank line in two parts leaves the connection idle, and it is closed") {
        Client client(port);
        client.send("\r");
        QTest::qWait(50);
        client.send("\n");
        CHECK(client.closed());
        CHECK(client.buffer().isEmpty());
    }

    SECTION("a request in pieces within the time is answered") {
        Client client(port);
        for (qsizetype at = 0; at < bytes.size(); at += 40) {
            client.send(bytes.mid(at, 40));
            QTest::qWait(5);
        }
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 200);
    }

    SECTION("Expect: 100-continue") {
        Client client(port);
        const QByteArray with_expect =
            request(port, message(1, QStringLiteral("tools/list")), {{"Expect", "100-continue"}});
        const qsizetype head = with_expect.indexOf("\r\n\r\n") + 4;
        client.send(with_expect.left(head));
        auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 100);
        client.send(with_expect.mid(head));
        response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 200);
    }
}

TEST_CASE("mcp http: a client that goes while its call runs cancels it", "[app][mcp]") {
    Server server;
    const quint16 port = server.http.port();
    auto client = std::make_unique<Client>(port);
    client->send(request(port, call_message(1, "slow")));
    REQUIRE(wait_until([&] { return server.protocol.pending_calls() == 1; }, 10s));
    REQUIRE(server.tools.slow.size() == 1);
    client->abort();
    CHECK(wait_until([&] { return server.protocol.pending_calls() == 0; }, 10s));
    CHECK(server.tools.slow.front()->cancelled);
    CHECK(wait_until([&] { return server.http.connection_count() == 0; }, 10s));
    // The answer that comes afterwards has nowhere to go.
    server.tools.finish_slow();
    client.reset();

    // Closing the server ends the connections and their calls.
    Client waiting(port);
    waiting.send(request(port, call_message(2, "slow")));
    REQUIRE(wait_until([&] { return server.protocol.pending_calls() == 1; }, 10s));
    server.http.close();
    CHECK_FALSE(server.http.listening());
    CHECK(server.http.port() == 0);
    CHECK(server.http.connection_count() == 0);
    CHECK(server.protocol.pending_calls() == 0);
    CHECK(server.tools.slow.back()->cancelled);
    CHECK(waiting.closed());
}

TEST_CASE("mcp http: clients at once", "[app][mcp]") {
    Server server;
    const quint16 port = server.http.port();

    // A call that runs does not hold up another client.
    Client first(port);
    first.send(request(port, call_message(1, "slow")));
    REQUIRE(wait_until([&] { return server.protocol.pending_calls() == 1; }, 10s));
    Client second(port);
    second.send(request(port, call_message(2, "echo")));
    auto response = second.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 200);
    CHECK(response->json().value(QStringLiteral("id")) == 2);
    CHECK(first.buffer().isEmpty());

    // Requests that come on the waiting connection wait for its answer.
    first.send(list_request(port, 3));
    QTest::qWait(50);
    CHECK(first.buffer().isEmpty());
    server.tools.finish_slow();
    response = first.response();
    REQUIRE(response.has_value());
    CHECK(response->json().value(QStringLiteral("id")) == 1);
    CHECK(response->json()
              .value(QStringLiteral("result"))
              .toObject()
              .value(QStringLiteral("content"))
              .toArray()
              .first()
              .toObject()
              .value(QStringLiteral("text")) == QStringLiteral("Slow done."));
    response = first.response();
    REQUIRE(response.has_value());
    CHECK(response->json().value(QStringLiteral("id")) == 3);

    // Many clients at once.
    std::vector<std::unique_ptr<Client>> clients;
    for (int i = 0; i < 12; ++i) {
        clients.push_back(std::make_unique<Client>(port));
        clients.back()->send(request(port, call_message(100 + i, "slow")));
    }
    REQUIRE(wait_until([&] { return server.protocol.pending_calls() == 12; }, 10s));
    server.tools.finish_slow();
    for (int i = 0; i < 12; ++i) {
        response = clients[static_cast<std::size_t>(i)]->response();
        REQUIRE(response.has_value());
        CHECK(response->json().value(QStringLiteral("id")) == 100 + i);
    }
}

TEST_CASE("mcp http: requests behind a running call are held, not refused", "[app][mcp]") {
    McpHttpLimits limits;
    limits.body_bytes = 2048;
    limits.header_bytes = 1024;
    Server server(limits);
    const quint16 port = server.http.port();
    Client client(port);
    client.send(request(port, call_message(1, "slow")));
    REQUIRE(wait_until([&] { return server.protocol.pending_calls() == 1; }, 10s));
    // More than one request's worth waits behind the call, in requests within the limits.
    const QByteArray body = message(2, QStringLiteral("tools/list"));
    const QByteArray padded = "{" + QByteArray(1700, ' ') + body.mid(1);
    client.send(request(port, padded) + request(port, padded) + request(port, padded));
    QTest::qWait(50);
    CHECK(client.buffer().isEmpty());
    server.tools.finish_slow();
    for (int i = 0; i < 4; ++i) {
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 200);
        CHECK(response->json().value(QStringLiteral("id")) == (i == 0 ? 1 : 2));
    }
}

TEST_CASE("mcp http: the number of connections is limited", "[app][mcp]") {
    McpHttpLimits limits;
    limits.connections = 2;
    Server server(limits);
    const quint16 port = server.http.port();
    Client first(port);
    Client second(port);
    REQUIRE(wait_until([&] { return server.http.connection_count() == 2; }, 10s));
    Client third(port);
    const auto response = third.response();
    REQUIRE(response.has_value());
    CHECK(response->status == 503);
    CHECK(third.closed());
    // The others still work, and a place that becomes free can be taken.
    second.send(list_request(port));
    REQUIRE(second.response().has_value());
    first.abort();
    REQUIRE(wait_until([&] { return server.http.connection_count() == 1; }, 10s));
    Client fourth(port);
    fourth.send(list_request(port));
    const auto answered = fourth.response();
    REQUIRE(answered.has_value());
    CHECK(answered->status == 200);
}

TEST_CASE("mcp http: listening on the loopback interface", "[app][mcp]") {
    Server server;
    const quint16 port = server.http.port();

    // The port is taken now.
    TestToolbox tools;
    McpProtocol protocol(tools, McpServerInfo{});
    McpHttpServer other(protocol);
    other.set_token(token);
    QString detail;
    CHECK(other.listen(port, &detail) == McpListenError::port_in_use);
    CHECK_FALSE(detail.isEmpty());
    CHECK_FALSE(other.listening());
    CHECK(other.port() == 0);

    // ::1 as well, where the system has IPv6.
    if (server.http.ipv6()) {
        Client client(port, QHostAddress(QHostAddress::LocalHostIPv6));
        client.send(list_request(port, 1, {{"Host", "[::1]:" + QByteArray::number(port)}}));
        const auto response = client.response();
        REQUIRE(response.has_value());
        CHECK(response->status == 200);
    } else {
        WARN("No IPv6 on this system; only 127.0.0.1 was tested.");
    }

    // Listening again closes what was open.
    REQUIRE(server.http.listen(0) == McpListenError::none);
    CHECK(server.http.port() != 0);
}

TEST_CASE("mcp http: keys are compared in constant time", "[app][mcp]") {
    using starbench::app::mcp_constant_time_equal;
    CHECK(mcp_constant_time_equal("abc", "abc"));
    CHECK_FALSE(mcp_constant_time_equal("abd", "abc"));
    CHECK_FALSE(mcp_constant_time_equal("ab", "abc"));
    CHECK_FALSE(mcp_constant_time_equal("abcd", "abc"));
    CHECK_FALSE(mcp_constant_time_equal("", "abc"));
    // An empty key matches nothing, not even itself.
    CHECK_FALSE(mcp_constant_time_equal("", ""));
    CHECK_FALSE(mcp_constant_time_equal("x", ""));
}
