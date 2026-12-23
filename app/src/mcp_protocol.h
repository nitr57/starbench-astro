// SPDX-License-Identifier: GPL-3.0-or-later

// The protocol core of the MCP server: the Model Context Protocol (MCP) on JSON-RPC 2.0, as the
// messages of its Streamable HTTP transport carry it. Pure: the body and the MCP headers of an
// HTTP POST go in, the HTTP status, headers and body of the answer come out. No sockets, no
// windows; the transport (mcp_http.h) does HTTP, the tools (mcp_tools.h) do the work.
//
// Protocol revisions. The core implements revision 2026-07-28 of the specification
// (modelcontextprotocol.io/specification/2026-07-28), the current one, and, for clients that
// still open with the initialize handshake, the earlier revisions 2025-11-25 and 2025-06-18 ("dual
// era" in the words of the specification):
// - Revision 2026-07-28 is stateless. Every request carries its protocol version and the client's
//   capabilities in params._meta, and on HTTP the headers MCP-Protocol-Version, Mcp-Method and,
//   for tools/call, Mcp-Name, which must agree with the body. Methods: server/discover,
//   tools/list and tools/call. Every result has resultType "complete" and names the server in its
//   _meta. Closing the connection of a pending request cancels it.
// - Revisions 2025-11-25 and 2025-06-18 open a session with initialize; the server gives it an
//   Mcp-Session-Id, which the following requests carry. Methods: initialize, ping, tools/list,
//   tools/call; notifications/initialized and notifications/cancelled. A client that asks for an
//   older revision in initialize is offered 2025-11-25. A closed connection does not cancel a
//   request; notifications/cancelled does. A cancelled call that is still connected is
//   answered when its work has stopped (the HTTP request needs an answer; the client ignores
//   it, as the specification asks). DELETE ends a session.
// Batches (JSON arrays of messages) belong to none of these revisions and are refused. The server
// answers every request with one JSON object and never opens an event stream, so it sends no
// progress notifications and makes no requests of its own; both revisions allow that.
//
// Errors. Malformed JSON, invalid JSON-RPC and protocol errors give a JSON-RPC error response
// with the codes of the specification and the HTTP status it asks for; failures of a tool give a
// tool result with isError, whose text says what to change.
//
// Threads. One thread (the GUI thread) uses an McpProtocol and its toolbox.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace starbench::app {

/// The revision with per-request metadata (stateless).
inline constexpr const char* mcp_current_version = "2026-07-28";

/// The revisions with the initialize handshake that the server also speaks, newest first.
[[nodiscard]] QStringList mcp_session_versions();

/// Every revision the server speaks, newest first.
[[nodiscard]] QStringList mcp_supported_versions();

/// JSON-RPC and MCP error codes used by the server.
namespace mcp_error {
inline constexpr int parse_error = -32700;
inline constexpr int invalid_request = -32600;
inline constexpr int method_not_found = -32601;
inline constexpr int invalid_params = -32602;
inline constexpr int internal_error = -32603;
inline constexpr int header_mismatch = -32020;
inline constexpr int unsupported_protocol_version = -32022;
} // namespace mcp_error

/// Who is calling, as the client names itself (self-reported, for the log only).
struct McpClient {
    QString name;
    QString version;
    /// "2026-07-28" or the revision negotiated for the session.
    QString protocol_version;
};

/// The outcome of a tool call.
struct McpToolResult {
    /// Content items: {"type": "text", "text": ...}, {"type": "image", ...}.
    QJsonArray content;
    /// Structured content; undefined for none.
    QJsonValue structured = QJsonValue(QJsonValue::Undefined);
    /// Whether the tool failed; the text says why and what to change.
    bool error = false;

    /// A result of one text.
    [[nodiscard]] static McpToolResult text(const QString& text, bool error = false);
    /// A failure with this text.
    [[nodiscard]] static McpToolResult failure(const QString& text);
    /// Structured content, also as JSON text (as the specification recommends), after a line
    /// that says what it is.
    [[nodiscard]] static McpToolResult data(const QString& summary, const QJsonObject& structured);
};

/// The tools a server offers. Implemented by mcp_tools.h, and by tests.
class McpToolbox {
  public:
    McpToolbox() = default;
    virtual ~McpToolbox() = default;
    McpToolbox(const McpToolbox&) = delete;
    McpToolbox& operator=(const McpToolbox&) = delete;
    McpToolbox(McpToolbox&&) = delete;
    McpToolbox& operator=(McpToolbox&&) = delete;

    /// The tool definitions (name, title, description, inputSchema, annotations), in a fixed
    /// order.
    [[nodiscard]] virtual QJsonArray definitions() const = 0;

    /// Starts a call of a tool of the list. done is called exactly once, at once or afterwards, on
    /// the calling thread; a call that was cancelled may still finish. Returns a function that
    /// asks the call to stop, or an empty one for a call that cannot be stopped; it may be
    /// called at any time, also after done.
    virtual std::function<void()> call(const QString& name, const QJsonObject& arguments,
                                       const McpClient& client,
                                       std::function<void(McpToolResult)> done) = 0;

    /// Hears of a call of a tool that is not in the list, which the protocol answers itself.
    virtual void unknown_tool(const QString& /*name*/, const McpClient& /*client*/) {}
};

/// HTTP request headers: names in lower case, values as received.
using McpHeaders = QHash<QByteArray, QByteArray>;

/// An answer to an HTTP request.
struct McpReply {
    int status = 200;
    /// JSON; empty for an answer without a body (202).
    QByteArray body;
    /// Headers besides Content-Type and Content-Length, such as Mcp-Session-Id.
    std::vector<std::pair<QByteArray, QByteArray>> headers;
};

/// The server as it names itself.
struct McpServerInfo {
    QString name;
    QString title;
    QString version;
    /// Guidance for the assistant on how to use the server.
    QString instructions;
};

/// A JSON-RPC error response; id undefined for none (when it could not be read).
[[nodiscard]] QByteArray mcp_error_body(const QJsonValue& id, int code, const QString& message,
                                        const QJsonValue& data = QJsonValue(QJsonValue::Undefined));

class McpProtocol {
  public:
    using Respond = std::function<void(McpReply)>;

    /// The toolbox must outlive the protocol.
    McpProtocol(McpToolbox& toolbox, McpServerInfo info);
    ~McpProtocol();

    McpProtocol(const McpProtocol&) = delete;
    McpProtocol& operator=(const McpProtocol&) = delete;
    McpProtocol(McpProtocol&&) = delete;
    McpProtocol& operator=(McpProtocol&&) = delete;

    /// Handles the body of a POST to the MCP endpoint with its headers. Calls respond exactly
    /// once, before returning or afterwards (for tools/call), unless the exchange is abandoned
    /// first. Returns the number of the exchange, for abandon.
    std::uint64_t post(const McpHeaders& headers, const QByteArray& body, Respond respond);

    /// Handles a DELETE to the MCP endpoint: ends the session it names.
    [[nodiscard]] McpReply remove_session(const McpHeaders& headers);

    /// The client of an exchange has gone: respond is not called any more. A pending tool call
    /// of revision 2026-07-28 is cancelled; one of a session continues, as those revisions ask,
    /// and stays pending until it ends: notifications/cancelled of its session and the end of the
    /// protocol still cancel it.
    void abandon(std::uint64_t exchange);

    /// Number of tool calls whose work has not ended, answered or not.
    [[nodiscard]] std::size_t pending_calls() const noexcept { return pending_.size(); }
    /// Number of open sessions of the initialize revisions.
    [[nodiscard]] std::size_t session_count() const noexcept { return sessions_.size(); }
    /// The most sessions kept at once; beyond it, the one used least recently ends. 64 unless
    /// set otherwise.
    void set_session_limit(std::size_t limit);

    /// Called for every request that is accepted (valid and of a known revision), with the
    /// client as it names itself.
    void set_request_observer(std::function<void(const McpClient&)> observer) {
        observer_ = std::move(observer);
    }

  private:
    struct Session {
        QString version;
        McpClient client;
        bool initialized = false;
        std::uint64_t last_used = 0;
    };
    struct Pending {
        Respond respond;
        std::function<void()> cancel;
        bool modern = false;
        QByteArray session;
        QJsonValue id;
    };
    struct Message;

    void handle_modern(std::uint64_t exchange, const McpHeaders& headers, const Message& message,
                       Respond& respond);
    void handle_session(std::uint64_t exchange, const McpHeaders& headers, const Message& message,
                        Respond& respond);
    void initialize(const Message& message, Respond& respond);
    void call_tool(std::uint64_t exchange, const Message& message, const McpClient& client,
                   bool modern, const QByteArray& session, Respond& respond);
    void finish_call(std::uint64_t exchange, McpToolResult result);
    [[nodiscard]] QJsonObject complete(QJsonObject result, bool modern) const;
    [[nodiscard]] QJsonObject server_info() const;
    [[nodiscard]] QJsonArray tools() const;
    [[nodiscard]] bool has_tool(const QString& name) const;

    McpToolbox& toolbox_;
    McpServerInfo info_;
    std::uint64_t exchanges_ = 0;
    std::uint64_t uses_ = 0;
    std::size_t session_limit_ = 64;
    std::map<QByteArray, Session> sessions_;
    std::map<std::uint64_t, Pending> pending_;
    std::function<void(const McpClient&)> observer_;
    /// Shared with the callbacks of the toolbox, which may outlive the protocol.
    std::shared_ptr<McpProtocol*> self_;
};

} // namespace starbench::app
