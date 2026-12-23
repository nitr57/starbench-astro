// SPDX-License-Identifier: GPL-3.0-or-later

// The HTTP transport of the MCP server (the Streamable HTTP transport of the Model Context
// Protocol): an HTTP/1.1 server on the loopback interface only, with one endpoint, /mcp, that
// hands the messages to the protocol core (mcp_protocol.h).
//
// Security. The server listens on 127.0.0.1 and ::1 only, never on another interface. Every
// request must
// - name a loopback host (localhost, 127.0.0.1 or [::1]) in Host, with the server's port if it
//   names a port, so that a web page cannot reach the server through DNS rebinding (403
//   otherwise);
// - come from no browser origin or from a loopback one, if it has an Origin header (403
//   otherwise);
// - carry "Authorization: Bearer <token>" with the program's token, compared in constant time
//   (401 otherwise).
// Bodies are limited in size (413), requests must arrive in full within a time limit (408), idle
// connections are closed, and the number of connections is limited (503). Request bodies need a
// Content-Length; chunked bodies are refused (411).
//
// Threads. Everything runs on the thread of the server object (the GUI thread), driven by the
// sockets' signals; nothing blocks. A request whose answer is pending (a tool call) holds its
// connection until the answer comes; other connections go on meanwhile. A connection that closes
// while its answer is pending abandons the exchange (McpProtocol::abandon).

#pragma once

#include "mcp_protocol.h"

#include <QByteArray>
#include <QObject>
#include <QString>

#include <chrono>
#include <cstdint>
#include <vector>

class QTcpServer;

namespace starbench::app {

/// The limits of the transport.
struct McpHttpLimits {
    /// Largest request body in bytes.
    qint64 body_bytes = 4 << 20;
    /// Largest request line and headers together, in bytes.
    qint64 header_bytes = 32 << 10;
    /// Most connections at once.
    int connections = 32;
    /// Time from the first byte of a request until it must have arrived in full.
    std::chrono::milliseconds request_time{std::chrono::seconds(30)};
    /// Time a connection may stay open without a request.
    std::chrono::milliseconds idle_time{std::chrono::seconds(120)};
};

/// Why a request was refused before it reached the protocol.
enum class McpRefusal {
    /// The Host header names another host (DNS rebinding) or port.
    host,
    /// The Origin header names a web page that is not on this machine.
    origin,
    /// No access key.
    no_token,
    /// A wrong access key.
    wrong_token,
};

/// Why listening failed.
enum class McpListenError { none, port_in_use, other };

/// Whether two byte strings are equal, in a time that depends only on the length of expected.
[[nodiscard]] bool mcp_constant_time_equal(const QByteArray& given, const QByteArray& expected);

class McpHttpServer : public QObject {
    Q_OBJECT

  public:
    /// The path of the MCP endpoint.
    static constexpr const char* endpoint = "/mcp";

    /// The protocol must outlive the server.
    explicit McpHttpServer(McpProtocol& protocol, QObject* parent = nullptr);
    ~McpHttpServer() override;

    McpHttpServer(const McpHttpServer&) = delete;
    McpHttpServer& operator=(const McpHttpServer&) = delete;
    McpHttpServer(McpHttpServer&&) = delete;
    McpHttpServer& operator=(McpHttpServer&&) = delete;

    /// The token that requests must carry; requests are refused while it is empty.
    void set_token(const QByteArray& token) { token_ = token; }
    void set_limits(const McpHttpLimits& limits) { limits_ = limits; }
    [[nodiscard]] const McpHttpLimits& limits() const noexcept { return limits_; }

    /// Listens on 127.0.0.1 and ::1 at the port (0: a free port chosen by the system), after
    /// closing what was open. ::1 is left out where the system has no IPv6. Returns what went
    /// wrong; detail gets the system's words for it.
    [[nodiscard]] McpListenError listen(quint16 port, QString* detail = nullptr);
    /// Stops listening and closes every connection; pending exchanges are abandoned.
    void close();

    [[nodiscard]] bool listening() const noexcept { return !servers_.empty(); }
    /// The port listened on; 0 when not listening.
    [[nodiscard]] quint16 port() const noexcept { return port_; }
    /// Whether ::1 is listened on as well as 127.0.0.1.
    [[nodiscard]] bool ipv6() const noexcept { return servers_.size() > 1; }
    [[nodiscard]] int connection_count() const noexcept;

  signals:
    /// Report only the reason. Untrusted header values must not enter the program log.
    void refused(starbench::app::McpRefusal reason);
    /// The number of connections changed.
    void connections_changed();

  private:
    class Connection;
    friend class Connection;

    void accept_connections(QTcpServer* server);

    McpProtocol& protocol_;
    QByteArray token_;
    McpHttpLimits limits_;
    std::vector<QTcpServer*> servers_;
    quint16 port_ = 0;
    int connections_ = 0;
};

} // namespace starbench::app
