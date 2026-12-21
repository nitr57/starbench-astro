// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_http.h"

#include <QHostAddress>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace starbench::app {

namespace {

/// Tries for a free port on both addresses when the system chooses it.
constexpr int port_attempts = 8;

const char* reason_phrase(int status) {
    switch (status) {
    case 200:
        return "OK";
    case 202:
        return "Accepted";
    case 204:
        return "No Content";
    case 400:
        return "Bad Request";
    case 401:
        return "Unauthorized";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 406:
        return "Not Acceptable";
    case 408:
        return "Request Timeout";
    case 411:
        return "Length Required";
    case 413:
        return "Content Too Large";
    case 415:
        return "Unsupported Media Type";
    case 431:
        return "Request Header Fields Too Large";
    case 500:
        return "Internal Server Error";
    case 503:
        return "Service Unavailable";
    case 505:
        return "HTTP Version Not Supported";
    default:
        return "Unknown";
    }
}

/// A complete HTTP response.
QByteArray response_bytes(const McpReply& reply, bool close) {
    QByteArray bytes =
        "HTTP/1.1 " + QByteArray::number(reply.status) + ' ' + reason_phrase(reply.status) + "\r\n";
    if (!reply.body.isEmpty()) {
        bytes += "Content-Type: application/json\r\n";
    }
    // A 204 answer has no Content-Length (RFC 9110, section 8.6).
    if (reply.status != 204) {
        bytes += "Content-Length: " + QByteArray::number(reply.body.size()) + "\r\n";
    }
    bytes += "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n";
    for (const auto& [name, value] : reply.headers) {
        bytes += name + ": " + value + "\r\n";
    }
    bytes += close ? "Connection: close\r\n" : "Connection: keep-alive\r\n";
    bytes += "\r\n";
    bytes += reply.body;
    return bytes;
}

/// An error answered by the transport itself, as a JSON-RPC error without id.
McpReply transport_error(int status, const QString& message) {
    McpReply reply;
    reply.status = status;
    reply.body =
        mcp_error_body(QJsonValue(QJsonValue::Undefined), mcp_error::invalid_request, message);
    return reply;
}

bool token_character(char c) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte >= 'a' && byte <= 'z') {
        return true;
    }
    if (byte >= 'A' && byte <= 'Z') {
        return true;
    }
    if (byte >= '0' && byte <= '9') {
        return true;
    }
    return QByteArray("!#$%&'*+-.^_`|~").contains(c);
}

bool valid_field_value(const QByteArray& value) {
    return std::none_of(value.begin(), value.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return (byte < 0x20 && byte != '\t') || byte == 0x7F;
    });
}

/// Whether a host name is this machine's loopback interface.
bool loopback_name(const QString& host) {
    return host == QStringLiteral("localhost") || host == QStringLiteral("127.0.0.1") ||
           host == QStringLiteral("::1") || host == QStringLiteral("[::1]");
}

/// Whether the Host header names this server: a loopback name, with its port if any.
bool valid_host(const QByteArray& value, quint16 port) {
    const QString host = QString::fromLatin1(value).trimmed().toLower();
    QString name = host;
    QString port_text;
    if (host.startsWith(QLatin1Char('['))) {
        const qsizetype end = host.indexOf(QLatin1Char(']'));
        if (end < 0) {
            return false;
        }
        name = host.left(end + 1);
        const QString rest = host.mid(end + 1);
        if (!rest.isEmpty()) {
            if (!rest.startsWith(QLatin1Char(':'))) {
                return false;
            }
            port_text = rest.mid(1);
        }
    } else if (const qsizetype colon = host.lastIndexOf(QLatin1Char(':')); colon >= 0) {
        name = host.left(colon);
        port_text = host.mid(colon + 1);
    }
    if (name == QStringLiteral("::1") || !loopback_name(name)) {
        return false;
    }
    if (port_text.isNull()) {
        return true;
    }
    bool ok = false;
    const uint given = port_text.toUInt(&ok);
    return ok && given == port;
}

/// Whether an Origin header names a page on this machine's loopback interface.
bool valid_origin(const QByteArray& value) {
    const QUrl url(QString::fromLatin1(value), QUrl::StrictMode);
    if (!url.isValid() ||
        (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https"))) {
        return false;
    }
    return loopback_name(url.host().toLower());
}

/// Whether the media type (before any parameters) is one of these.
bool media_type_is(const QByteArray& value, std::initializer_list<const char*> types) {
    const QByteArray type = value.split(';').front().trimmed().toLower();
    return std::any_of(types.begin(), types.end(),
                       [&](const char* candidate) { return type == candidate; });
}

bool accepts_json(const QByteArray& accept) {
    const QList<QByteArray> ranges = accept.split(',');
    return std::any_of(ranges.begin(), ranges.end(), [](const QByteArray& range) {
        if (!media_type_is(range, {"application/json", "application/*", "*/*"})) {
            return false;
        }
        // A quality of 0 refuses the type (RFC 9110, section 12.4.2).
        const QList<QByteArray> parameters = range.split(';');
        return std::none_of(parameters.begin() + 1, parameters.end(), [](const QByteArray& part) {
            const QByteArray parameter = part.trimmed().toLower();
            if (!parameter.startsWith("q=")) {
                return false;
            }
            bool ok = false;
            const double quality = parameter.mid(2).toDouble(&ok);
            return ok && quality == 0.0;
        });
    });
}

/// Whether a comma-separated header value has the token, without regard to case and spaces.
bool has_token(const QByteArray& value, const char* token) {
    const QList<QByteArray> tokens = value.split(',');
    return std::any_of(tokens.begin(), tokens.end(),
                       [&](const QByteArray& each) { return each.trimmed().toLower() == token; });
}

} // namespace

bool mcp_constant_time_equal(const QByteArray& given, const QByteArray& expected) {
    // Every byte of expected is compared, whatever given holds; the lengths count as a difference.
    unsigned difference = given.size() == expected.size() ? 0U : 1U;
    for (qsizetype i = 0; i < expected.size(); ++i) {
        const char other = i < given.size() ? given[i] : '\0';
        difference |= static_cast<unsigned>(static_cast<unsigned char>(other) ^
                                            static_cast<unsigned char>(expected[i]));
    }
    return difference == 0U && !expected.isEmpty();
}

/// One connection: reads requests one after the other, answers each, and closes on errors,
/// timeouts, "Connection: close" and when the client goes.
class McpHttpServer::Connection : public QObject {
  public:
    Connection(McpHttpServer& server, QTcpSocket* socket)
        : QObject(&server), server_(server), socket_(socket) {
        ++server_.connections_;
        socket_->setParent(this);
        request_timer_.setSingleShot(true);
        idle_timer_.setSingleShot(true);
        connect(&request_timer_, &QTimer::timeout, this, [this] {
            refuse(transport_error(408, QStringLiteral("The request did not arrive in time.")));
        });
        connect(&idle_timer_, &QTimer::timeout, this, &Connection::close);
        // What one request may take is read at most; the rest waits in the system's buffers
        // until the requests before it have been answered.
        socket_->setReadBufferSize(request_bytes());
        connect(socket_, &QTcpSocket::readyRead, this, &Connection::read);
        // The next request is read when the answers before it have left.
        connect(socket_, &QTcpSocket::bytesWritten, this, [this] {
            if (socket_->bytesToWrite() > 0) {
                // An answer that is still being read keeps the connection from being idle.
                if (idle_timer_.isActive()) {
                    idle_timer_.start(server_.limits_.idle_time);
                }
            } else if (!waiting_) {
                process();
            }
        });
        connect(socket_, &QTcpSocket::disconnected, this, &Connection::gone);
        idle_timer_.start(server_.limits_.idle_time);
    }

    ~Connection() override {
        uncount();
        QObject::disconnect(socket_, nullptr, this, nullptr);
        if (pending_) {
            server_.protocol_.abandon(*pending_);
        }
    }

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    Connection(Connection&&) = delete;
    Connection& operator=(Connection&&) = delete;

  private:
    struct Head {
        QByteArray method;
        QByteArray target;
        bool http10 = false;
        McpHeaders headers;
        qint64 length = 0;
    };

    /// The most bytes one request takes: its head and its body.
    [[nodiscard]] qint64 request_bytes() const {
        return server_.limits_.header_bytes + server_.limits_.body_bytes;
    }

    void read() {
        if (closing_) {
            socket_->readAll();
            return;
        }
        process();
    }

    /// Takes from the socket what the request being read may still need, at most the size of
    /// one request: the limits hold for each request, however the bytes arrive.
    void fill() {
        const qint64 room = request_bytes() - buffer_.size();
        if (room > 0 && socket_->bytesAvailable() > 0) {
            buffer_ += socket_->read(room);
        }
    }

    void process() {
        // Answers still to be sent hold the next request back (a client that does not read).
        while (!waiting_ && !closing_ && socket_->bytesToWrite() == 0) {
            fill();
            if (!head_) {
                // Empty lines before a request are ignored (RFC 9112, section 2.2).
                while (buffer_.startsWith("\r\n")) {
                    buffer_.remove(0, 2);
                }
                if (buffer_.isEmpty()) {
                    // Between requests: the connection is idle again (also after a blank line
                    // that came in two parts).
                    request_timer_.stop();
                    if (!idle_timer_.isActive()) {
                        idle_timer_.start(server_.limits_.idle_time);
                    }
                    return;
                }
                idle_timer_.stop();
                if (!request_timer_.isActive()) {
                    request_timer_.start(server_.limits_.request_time);
                }
                const qsizetype end = buffer_.indexOf("\r\n\r\n");
                if (end < 0 || end + 4 > server_.limits_.header_bytes) {
                    if (end >= 0 || buffer_.size() > server_.limits_.header_bytes) {
                        refuse(transport_error(431, QStringLiteral("The request headers are too "
                                                                   "large.")));
                    }
                    return;
                }
                const QByteArray head_bytes = buffer_.left(end);
                buffer_.remove(0, end + 4);
                std::optional<McpReply> problem;
                head_ = parse(head_bytes, problem);
                if (!head_) {
                    refuse(*problem);
                    return;
                }
                if (const auto refusal = check(*head_)) {
                    head_.reset();
                    refuse(*refusal);
                    return;
                }
                if (head_->headers.value("expect").toLower() == "100-continue" &&
                    buffer_.size() < head_->length) {
                    socket_->write("HTTP/1.1 100 Continue\r\n\r\n");
                }
            }
            if (buffer_.size() < head_->length) {
                return;
            }
            const QByteArray body = buffer_.left(head_->length);
            buffer_.remove(0, head_->length);
            request_timer_.stop();
            const Head head = std::move(*head_);
            head_.reset();
            dispatch(head, body);
        }
    }

    /// The request line and headers, or nothing with the answer that refuses them.
    std::optional<Head> parse(const QByteArray& bytes, std::optional<McpReply>& problem) const {
        const auto bad = [&](const QString& text) {
            problem = transport_error(400, QStringLiteral("Bad request: ") + text);
            return std::nullopt;
        };
        const QList<QByteArray> lines = bytes.split('\n');
        Head head;
        for (qsizetype i = 0; i < lines.size(); ++i) {
            QByteArray line = lines[i];
            if (!line.endsWith('\r') && i + 1 < lines.size()) {
                return bad(QStringLiteral("lines must end with CR LF."));
            }
            if (line.endsWith('\r')) {
                line.chop(1);
            }
            if (line.contains('\r')) {
                return bad(QStringLiteral("stray CR."));
            }
            if (i == 0) {
                const QList<QByteArray> parts = line.split(' ');
                if (parts.size() != 3 || parts[0].isEmpty() || parts[1].isEmpty() ||
                    !std::all_of(parts[0].begin(), parts[0].end(), token_character)) {
                    return bad(QStringLiteral("malformed request line."));
                }
                if (parts[2] != "HTTP/1.1" && parts[2] != "HTTP/1.0") {
                    problem = transport_error(505, QStringLiteral("Only HTTP/1.1 is served."));
                    return std::nullopt;
                }
                head.method = parts[0];
                head.target = parts[1];
                head.http10 = parts[2] == "HTTP/1.0";
                continue;
            }
            if (line.startsWith(' ') || line.startsWith('\t')) {
                return bad(QStringLiteral("folded header lines are not allowed."));
            }
            const qsizetype colon = line.indexOf(':');
            if (colon <= 0) {
                return bad(QStringLiteral("malformed header line."));
            }
            const QByteArray name = line.left(colon).toLower();
            if (!std::all_of(name.begin(), name.end(), token_character)) {
                return bad(QStringLiteral("malformed header name."));
            }
            const QByteArray value = line.mid(colon + 1).trimmed();
            if (!valid_field_value(value)) {
                return bad(QStringLiteral("control characters in a header value."));
            }
            if (head.headers.contains(name)) {
                // Headers that decide what happens must be unambiguous.
                static const QList<QByteArray> single{
                    "host",         "origin",           "authorization",        "content-length",
                    "content-type", "mcp-session-id",   "mcp-protocol-version", "mcp-method",
                    "mcp-name",     "transfer-encoding"};
                if (single.contains(name)) {
                    return bad(QStringLiteral("the header %1 is given twice.")
                                   .arg(QString::fromLatin1(name)));
                }
                head.headers[name] += ", " + value;
            } else {
                head.headers.insert(name, value);
            }
        }
        if (head.headers.contains("transfer-encoding")) {
            problem = transport_error(411, QStringLiteral("Send the body with Content-Length; "
                                                          "chunked bodies are not accepted."));
            return std::nullopt;
        }
        if (const auto length = head.headers.constFind("content-length");
            length != head.headers.constEnd()) {
            bool ok = false;
            const qlonglong value = length.value().toLongLong(&ok);
            if (!ok || value < 0 || length.value().isEmpty() ||
                !std::all_of(length.value().begin(), length.value().end(),
                             [](char c) { return c >= '0' && c <= '9'; })) {
                return bad(QStringLiteral("invalid Content-Length."));
            }
            head.length = value;
        }
        return head;
    }

    /// The answer that refuses the request, or nothing if it may go on.
    std::optional<McpReply> check(const Head& head) const {
        const auto host = head.headers.constFind("host");
        if (host == head.headers.constEnd()) {
            return transport_error(400, QStringLiteral("Bad request: no Host header."));
        }
        if (!valid_host(host.value(), server_.port_)) {
            emit server_.refused(McpRefusal::host);
            return transport_error(403, QStringLiteral("Forbidden: this server answers only "
                                                       "requests for its loopback address."));
        }
        if (const auto origin = head.headers.constFind("origin");
            origin != head.headers.constEnd() && !valid_origin(origin.value())) {
            emit server_.refused(McpRefusal::origin);
            return transport_error(403, QStringLiteral("Forbidden: requests from this origin "
                                                       "are not accepted."));
        }
        const QByteArray authorization = head.headers.value("authorization");
        const QByteArray scheme = authorization.left(7).toLower();
        const QByteArray given = authorization.mid(7).trimmed();
        if (scheme != "bearer " || !mcp_constant_time_equal(given, server_.token_)) {
            emit server_.refused(authorization.isEmpty() ? McpRefusal::no_token
                                                         : McpRefusal::wrong_token);
            McpReply reply = transport_error(
                401, QStringLiteral("Unauthorized: send the access key that Starbench shows in "
                                    "Edit > Settings as \"Authorization: Bearer <key>\"."));
            reply.headers.emplace_back("WWW-Authenticate", "Bearer realm=\"starbench\"");
            return reply;
        }
        if (head.target != endpoint) {
            return transport_error(404, QStringLiteral("Not found: the MCP endpoint is %1.")
                                            .arg(QString::fromLatin1(endpoint)));
        }
        if (head.method != "POST" && head.method != "DELETE") {
            McpReply reply = transport_error(
                405, QStringLiteral("Method not allowed: send messages with POST; this server "
                                    "opens no event stream."));
            reply.headers.emplace_back("Allow", "POST, DELETE");
            return reply;
        }
        if (head.length > server_.limits_.body_bytes) {
            return transport_error(413, QStringLiteral("The request body is larger than %1 "
                                                       "bytes.")
                                            .arg(server_.limits_.body_bytes));
        }
        if (head.method == "POST") {
            if (!head.headers.contains("content-length")) {
                return transport_error(411, QStringLiteral("Send the body with "
                                                           "Content-Length."));
            }
            if (!media_type_is(head.headers.value("content-type"), {"application/json"})) {
                return transport_error(415, QStringLiteral("The body must be application/json."));
            }
            if (const auto accept = head.headers.constFind("accept");
                accept != head.headers.constEnd() && !accepts_json(accept.value())) {
                return transport_error(406, QStringLiteral("The answers are application/json; "
                                                           "the Accept header excludes it."));
            }
        }
        return std::nullopt;
    }

    void dispatch(const Head& head, const QByteArray& body) {
        close_after_ = head.http10 || has_token(head.headers.value("connection"), "close");
        if (head.method == "DELETE") {
            answer(server_.protocol_.remove_session(head.headers));
            return;
        }
        waiting_ = true;
        const QPointer<Connection> self(this);
        auto answered = std::make_shared<bool>(false);
        const std::uint64_t exchange =
            server_.protocol_.post(head.headers, body, [self, answered](McpReply reply) {
                *answered = true;
                if (self != nullptr) {
                    self->pending_.reset();
                    self->answer(reply);
                }
            });
        if (!*answered) {
            pending_ = exchange;
        }
    }

    void answer(const McpReply& reply) {
        waiting_ = false;
        socket_->write(response_bytes(reply, close_after_));
        if (close_after_) {
            close();
            return;
        }
        idle_timer_.start(server_.limits_.idle_time);
        // A request that came meanwhile, from the event loop, so that answers given at once do
        // not nest.
        QMetaObject::invokeMethod(this, &Connection::process, Qt::QueuedConnection);
    }

    /// Answers and closes the connection.
    void refuse(const McpReply& reply) {
        if (closing_) {
            return;
        }
        waiting_ = false;
        socket_->write(response_bytes(reply, true));
        close();
    }

    void close() {
        if (closing_) {
            return;
        }
        closing_ = true;
        request_timer_.stop();
        idle_timer_.stop();
        socket_->disconnectFromHost();
        if (socket_->state() == QAbstractSocket::UnconnectedState) {
            gone();
        }
    }

    void gone() {
        if (gone_) {
            return;
        }
        gone_ = true;
        uncount();
        request_timer_.stop();
        idle_timer_.stop();
        if (pending_) {
            server_.protocol_.abandon(*pending_);
            pending_.reset();
        }
        deleteLater();
        emit server_.connections_changed();
    }

    /// Takes the connection out of the server's count, once.
    void uncount() {
        if (counted_) {
            counted_ = false;
            --server_.connections_;
        }
    }

    McpHttpServer& server_;
    QTcpSocket* socket_;
    QByteArray buffer_;
    std::optional<Head> head_;
    QTimer request_timer_;
    QTimer idle_timer_;
    std::optional<std::uint64_t> pending_;
    bool waiting_ = false;
    bool close_after_ = false;
    bool closing_ = false;
    bool gone_ = false;
    bool counted_ = true;
};

McpHttpServer::McpHttpServer(McpProtocol& protocol, QObject* parent)
    : QObject(parent), protocol_(protocol) {}

McpHttpServer::~McpHttpServer() { close(); }

int McpHttpServer::connection_count() const noexcept { return connections_; }

McpListenError McpHttpServer::listen(quint16 port, QString* detail) {
    close();
    const auto fail = [&](McpListenError error, const QString& text) {
        if (detail != nullptr) {
            *detail = text;
        }
        return error;
    };
    McpListenError error = McpListenError::none;
    for (int attempt = 0; attempt < (port == 0 ? port_attempts : 1); ++attempt) {
        auto* v4 = new QTcpServer(this);
        if (!v4->listen(QHostAddress::LocalHost, port)) {
            const bool in_use = v4->serverError() == QAbstractSocket::AddressInUseError;
            const QString text = v4->errorString();
            delete v4;
            return fail(in_use ? McpListenError::port_in_use : McpListenError::other, text);
        }
        const quint16 chosen = v4->serverPort();
        auto* v6 = new QTcpServer(this);
        if (!v6->listen(QHostAddress::LocalHostIPv6, chosen)) {
            const bool in_use = v6->serverError() == QAbstractSocket::AddressInUseError;
            const QString text = v6->errorString();
            delete v6;
            v6 = nullptr;
            if (in_use) {
                // Taken on ::1 only; with a port of the system's choice, another one.
                delete v4;
                error = fail(McpListenError::port_in_use, text);
                continue;
            }
            // No IPv6 on this system: 127.0.0.1 alone.
        }
        servers_.push_back(v4);
        if (v6 != nullptr) {
            servers_.push_back(v6);
        }
        port_ = chosen;
        for (QTcpServer* server : servers_) {
            connect(server, &QTcpServer::newConnection, this,
                    [this, server] { accept_connections(server); });
        }
        return McpListenError::none;
    }
    return error;
}

void McpHttpServer::close() {
    for (QTcpServer* server : servers_) {
        server->close();
        delete server;
    }
    servers_.clear();
    port_ = 0;
    std::vector<Connection*> connections;
    for (QObject* child : children()) {
        if (auto* connection = dynamic_cast<Connection*>(child)) {
            connections.push_back(connection);
        }
    }
    for (Connection* connection : connections) {
        delete connection;
    }
    if (!connections.empty()) {
        emit connections_changed();
    }
}

void McpHttpServer::accept_connections(QTcpServer* server) {
    while (QTcpSocket* socket = server->nextPendingConnection()) {
        if (connection_count() >= limits_.connections) {
            socket->write(response_bytes(
                transport_error(503,
                                QStringLiteral("Too many connections; try again in a moment.")),
                true));
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            socket->disconnectFromHost();
            continue;
        }
        new Connection(*this, socket);
        emit connections_changed();
    }
}

} // namespace starbench::app
