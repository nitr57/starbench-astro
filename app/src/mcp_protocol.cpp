// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_protocol.h"

#include <QJsonDocument>
#include <QJsonParseError>
#include <QRandomGenerator>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <optional>

namespace starbench::app {

namespace {

const QString meta_key = QStringLiteral("_meta");
const QString version_key = QStringLiteral("io.modelcontextprotocol/protocolVersion");
const QString capabilities_key = QStringLiteral("io.modelcontextprotocol/clientCapabilities");
const QString client_info_key = QStringLiteral("io.modelcontextprotocol/clientInfo");
const QString server_info_key = QStringLiteral("io.modelcontextprotocol/serverInfo");

/// How long clients may keep the answers of server/discover and tools/list: the tools do not
/// change while the program runs.
constexpr qint64 cache_milliseconds = 3600 * 1000;

QByteArray to_json(const QJsonObject& object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

McpReply reply(int status, QByteArray body) {
    McpReply result;
    result.status = status;
    result.body = std::move(body);
    return result;
}

McpReply error_reply(int status, const QJsonValue& id, int code, const QString& message,
                     const QJsonValue& data = QJsonValue(QJsonValue::Undefined)) {
    return reply(status, mcp_error_body(id, code, message, data));
}

QByteArray result_body(const QJsonValue& id, const QJsonObject& result) {
    return to_json(QJsonObject{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                               {QStringLiteral("id"), id},
                               {QStringLiteral("result"), result}});
}

/// Whether a JSON-RPC id is acceptable to MCP: a string or an integer, never null.
bool valid_id(const QJsonValue& id) {
    if (id.isString()) {
        return true;
    }
    if (!id.isDouble()) {
        return false;
    }
    const double value = id.toDouble();
    // Integers that a double holds exactly.
    return std::isfinite(value) && std::floor(value) == value &&
           std::abs(value) <= 9007199254740991.0;
}

/// The value of a header, or nothing if it was not sent.
std::optional<QByteArray> header(const McpHeaders& headers, const char* name) {
    const auto found = headers.constFind(QByteArray(name));
    if (found == headers.constEnd()) {
        return std::nullopt;
    }
    return found.value();
}

/// Whether a header value has only the characters HTTP allows in it, without control characters.
bool plain_header_value(const QByteArray& value) {
    return std::all_of(value.begin(), value.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte == '\t' || (byte >= 0x20 && byte <= 0x7E);
    });
}

/// The value of Mcp-Name or Mcp-Param-*: the text itself or "=?base64?...?=". Nothing if it is
/// malformed.
std::optional<QString> decoded_header_value(const QByteArray& value) {
    if (!plain_header_value(value)) {
        return std::nullopt;
    }
    const QByteArray prefix("=?base64?");
    const QByteArray suffix("?=");
    if (value.startsWith(prefix) && value.endsWith(suffix) &&
        value.size() >= prefix.size() + suffix.size()) {
        const QByteArray encoded =
            value.mid(prefix.size(), value.size() - prefix.size() - suffix.size());
        auto decoded =
            QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded) {
            return std::nullopt;
        }
        return QString::fromUtf8(*decoded);
    }
    return QString::fromLatin1(value);
}

McpClient client_from(const QJsonValue& info, const QString& protocol_version) {
    const QJsonObject object = info.toObject();
    return McpClient{object.value(QStringLiteral("name")).toString(),
                     object.value(QStringLiteral("version")).toString(), protocol_version};
}

QByteArray new_session_id() {
    std::array<quint32, 4> words{};
    QRandomGenerator::system()->fillRange(words.data(), words.size());
    QByteArray bytes(reinterpret_cast<const char*>(words.data()),
                     static_cast<qsizetype>(sizeof(words)));
    return bytes.toHex();
}

} // namespace

QStringList mcp_session_versions() {
    return {QStringLiteral("2025-11-25"), QStringLiteral("2025-06-18")};
}

QStringList mcp_supported_versions() {
    return QStringList{QString::fromLatin1(mcp_current_version)} + mcp_session_versions();
}

McpToolResult McpToolResult::text(const QString& text, bool error) {
    McpToolResult result;
    result.content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("text")},
                                      {QStringLiteral("text"), text}});
    result.error = error;
    return result;
}

McpToolResult McpToolResult::failure(const QString& text) {
    return McpToolResult::text(text, true);
}

McpToolResult McpToolResult::data(const QString& summary, const QJsonObject& structured) {
    McpToolResult result =
        McpToolResult::text(summary + QLatin1Char('\n') + QString::fromUtf8(to_json(structured)));
    result.structured = structured;
    return result;
}

QByteArray mcp_error_body(const QJsonValue& id, int code, const QString& message,
                          const QJsonValue& data) {
    QJsonObject error{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}};
    if (!data.isUndefined()) {
        error.insert(QStringLiteral("data"), data);
    }
    QJsonObject object{{QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
                       {QStringLiteral("error"), error}};
    if (!id.isUndefined() && !id.isNull()) {
        object.insert(QStringLiteral("id"), id);
    }
    return to_json(object);
}

/// A JSON-RPC message that has been checked for its form.
struct McpProtocol::Message {
    /// The id of a request; undefined for a notification or a response.
    QJsonValue id = QJsonValue(QJsonValue::Undefined);
    QString method;
    QJsonObject params;
    /// A request (with id) or a notification (without).
    bool request = false;
    /// A response (result or error, no method), which only the session revisions allow.
    bool response = false;
};

McpProtocol::McpProtocol(McpToolbox& toolbox, McpServerInfo info)
    : toolbox_(toolbox), info_(std::move(info)), self_(std::make_shared<McpProtocol*>(this)) {}

McpProtocol::~McpProtocol() {
    *self_ = nullptr;
    // The answers of pending calls have nowhere to go; their work stops where it can.
    auto pending = std::move(pending_);
    for (auto& [exchange, call] : pending) {
        if (call.cancel) {
            call.cancel();
        }
    }
}

void McpProtocol::set_session_limit(std::size_t limit) {
    session_limit_ = std::max<std::size_t>(1, limit);
}

std::uint64_t McpProtocol::post(const McpHeaders& headers, const QByteArray& body,
                                Respond respond) {
    const std::uint64_t exchange = ++exchanges_;
    const auto undefined = QJsonValue(QJsonValue::Undefined);

    QJsonParseError parse_error{};
    const QJsonDocument document = QJsonDocument::fromJson(body, &parse_error);
    if (parse_error.error != QJsonParseError::NoError) {
        // A document of one number, text, true, false or null is valid JSON that the parser
        // refuses as a document: an invalid request, not a parse error.
        QJsonParseError scalar_error{};
        const QJsonDocument wrapped = QJsonDocument::fromJson("[" + body + "]", &scalar_error);
        if (scalar_error.error == QJsonParseError::NoError && wrapped.array().size() == 1) {
            respond(error_reply(400, undefined, mcp_error::invalid_request,
                                QStringLiteral("Invalid request: a message is a JSON object.")));
            return exchange;
        }
        // In English, not in the words of Qt, which a translation of the interface may change.
        respond(error_reply(400, undefined, mcp_error::parse_error,
                            QStringLiteral("Parse error: the body is not valid JSON (at offset "
                                           "%1).")
                                .arg(parse_error.offset)));
        return exchange;
    }
    if (document.isArray()) {
        respond(error_reply(400, undefined, mcp_error::invalid_request,
                            QStringLiteral("Batches are not part of the protocol revisions this "
                                           "server speaks (%1); send one message per request.")
                                .arg(mcp_supported_versions().join(QStringLiteral(", ")))));
        return exchange;
    }
    const QJsonObject object = document.object();

    Message message;
    const QJsonValue id = object.value(QStringLiteral("id"));
    if (object.value(QStringLiteral("jsonrpc")) != QStringLiteral("2.0")) {
        respond(error_reply(400, valid_id(id) ? id : undefined, mcp_error::invalid_request,
                            QStringLiteral("Invalid request: \"jsonrpc\" must be \"2.0\".")));
        return exchange;
    }
    if (!id.isUndefined() && !valid_id(id)) {
        respond(error_reply(400, undefined, mcp_error::invalid_request,
                            QStringLiteral("Invalid request: the id must be a string or an "
                                           "integer, not null.")));
        return exchange;
    }
    const QJsonValue method = object.value(QStringLiteral("method"));
    const bool has_result = object.contains(QStringLiteral("result"));
    const bool has_error = object.contains(QStringLiteral("error"));
    if (method.isUndefined() && (has_result || has_error)) {
        // A response has its id and exactly one of result and an error object.
        if ((has_result && has_error) ||
            (has_error && !object.value(QStringLiteral("error")).isObject()) || id.isUndefined()) {
            respond(error_reply(400, valid_id(id) ? id : undefined, mcp_error::invalid_request,
                                QStringLiteral("Invalid request: a response has an id and "
                                               "either \"result\" or \"error\" (an object).")));
            return exchange;
        }
        message.response = true;
        message.id = id;
    } else {
        if (!method.isString() || method.toString().isEmpty()) {
            respond(error_reply(400, id, mcp_error::invalid_request,
                                QStringLiteral("Invalid request: \"method\" must be a string.")));
            return exchange;
        }
        message.method = method.toString();
        message.request = !id.isUndefined();
        message.id = id;
        const QJsonValue params = object.value(QStringLiteral("params"));
        if (!params.isUndefined() && !params.isObject()) {
            respond(error_reply(400, id, mcp_error::invalid_params,
                                QStringLiteral("Invalid params: \"params\" must be an object.")));
            return exchange;
        }
        message.params = params.toObject();
    }

    // The revision with per-request metadata, or a session of the initialize revisions?
    const QJsonValue meta = message.params.value(meta_key);
    const bool meta_version = meta.isObject() && meta.toObject().contains(version_key);
    const auto header_version = header(headers, "mcp-protocol-version");
    const auto session = header(headers, "mcp-session-id");
    const bool modern =
        message.method != QStringLiteral("initialize") &&
        (meta_version || (!session && header_version &&
                          !mcp_session_versions().contains(QString::fromLatin1(*header_version))));
    if (modern) {
        handle_modern(exchange, headers, message, respond);
    } else {
        handle_session(exchange, headers, message, respond);
    }
    return exchange;
}

void McpProtocol::handle_modern(std::uint64_t exchange, const McpHeaders& headers,
                                const Message& message, Respond& respond) {
    const QJsonValue& id = message.id;
    if (message.response) {
        respond(error_reply(400, id, mcp_error::invalid_request,
                            QStringLiteral("Invalid request: clients send no responses in "
                                           "revision %1.")
                                .arg(QString::fromLatin1(mcp_current_version))));
        return;
    }
    if (!message.request) {
        // Revision 2026-07-28 defines no notifications from the client over HTTP; one that comes
        // is accepted and has no effect.
        respond(reply(202, {}));
        return;
    }
    const QJsonObject meta = message.params.value(meta_key).toObject();
    const QJsonValue version = meta.value(version_key);
    if (!version.isString()) {
        respond(error_reply(400, id, mcp_error::invalid_params,
                            QStringLiteral("Invalid params: _meta must hold the protocol version "
                                           "as \"%1\".")
                                .arg(version_key)));
        return;
    }
    if (version.toString() != QString::fromLatin1(mcp_current_version)) {
        const QString hint =
            mcp_session_versions().contains(version.toString())
                ? QStringLiteral(" Revision %1 is spoken in a session that starts with "
                                 "initialize.")
                      .arg(version.toString())
                : QString();
        respond(error_reply(400, id, mcp_error::unsupported_protocol_version,
                            QStringLiteral("Unsupported protocol version.") + hint,
                            QJsonObject{{QStringLiteral("supported"),
                                         QJsonArray::fromStringList(mcp_supported_versions())},
                                        {QStringLiteral("requested"), version.toString()}}));
        return;
    }
    if (!meta.value(capabilities_key).isObject()) {
        respond(error_reply(400, id, mcp_error::invalid_params,
                            QStringLiteral("Invalid params: _meta must hold the client "
                                           "capabilities as \"%1\" (an object).")
                                .arg(capabilities_key)));
        return;
    }
    // The headers mirror the body, so that what routes the request and what runs it agree.
    const auto mismatch = [&](const QString& text) {
        respond(error_reply(400, id, mcp_error::header_mismatch,
                            QStringLiteral("Header mismatch: ") + text));
    };
    const auto header_version = header(headers, "mcp-protocol-version");
    if (!header_version) {
        mismatch(QStringLiteral("the MCP-Protocol-Version header is missing."));
        return;
    }
    if (QString::fromLatin1(*header_version) != version.toString() ||
        !plain_header_value(*header_version)) {
        mismatch(QStringLiteral("MCP-Protocol-Version header value '%1' does not match body "
                                "value '%2'.")
                     .arg(QString::fromLatin1(*header_version), version.toString()));
        return;
    }
    const auto method_header = header(headers, "mcp-method");
    if (!method_header) {
        mismatch(QStringLiteral("the Mcp-Method header is missing."));
        return;
    }
    if (!plain_header_value(*method_header) ||
        QString::fromLatin1(*method_header) != message.method) {
        mismatch(QStringLiteral("Mcp-Method header value '%1' does not match body value '%2'.")
                     .arg(QString::fromLatin1(*method_header), message.method));
        return;
    }
    if (message.method == QStringLiteral("tools/call")) {
        const auto name_header = header(headers, "mcp-name");
        if (!name_header) {
            mismatch(QStringLiteral("the Mcp-Name header is missing."));
            return;
        }
        const auto name = decoded_header_value(*name_header);
        if (!name || *name != message.params.value(QStringLiteral("name")).toString()) {
            mismatch(QStringLiteral("Mcp-Name header value '%1' does not match body value '%2'.")
                         .arg(QString::fromLatin1(*name_header),
                              message.params.value(QStringLiteral("name")).toString()));
            return;
        }
    }

    const McpClient client = client_from(meta.value(client_info_key), version.toString());
    if (message.method == QStringLiteral("server/discover")) {
        if (observer_) {
            observer_(client);
        }
        QJsonObject result{
            {QStringLiteral("supportedVersions"),
             QJsonArray::fromStringList(mcp_supported_versions())},
            {QStringLiteral("capabilities"), QJsonObject{{QStringLiteral("tools"), QJsonObject{}}}},
            {QStringLiteral("ttlMs"), cache_milliseconds},
            {QStringLiteral("cacheScope"), QStringLiteral("private")}};
        if (!info_.instructions.isEmpty()) {
            result.insert(QStringLiteral("instructions"), info_.instructions);
        }
        respond(reply(200, result_body(id, complete(result, true))));
        return;
    }
    if (message.method == QStringLiteral("tools/list")) {
        const QJsonValue cursor = message.params.value(QStringLiteral("cursor"));
        if (!cursor.isUndefined()) {
            respond(error_reply(200, id, mcp_error::invalid_params,
                                QStringLiteral("Invalid params: unknown cursor; the list has a "
                                               "single page.")));
            return;
        }
        if (observer_) {
            observer_(client);
        }
        QJsonObject result{{QStringLiteral("tools"), tools()},
                           {QStringLiteral("ttlMs"), cache_milliseconds},
                           {QStringLiteral("cacheScope"), QStringLiteral("private")}};
        respond(reply(200, result_body(id, complete(result, true))));
        return;
    }
    if (message.method == QStringLiteral("tools/call")) {
        call_tool(exchange, message, client, true, {}, respond);
        return;
    }
    respond(error_reply(404, id, mcp_error::method_not_found,
                        QStringLiteral("Method not found: %1. This server offers "
                                       "server/discover, tools/list and tools/call.")
                            .arg(message.method)));
}

void McpProtocol::handle_session(std::uint64_t exchange, const McpHeaders& headers,
                                 const Message& message, Respond& respond) {
    const QJsonValue& id = message.id;
    if (message.method == QStringLiteral("initialize")) {
        if (!message.request) {
            respond(error_reply(400, id, mcp_error::invalid_request,
                                QStringLiteral("Invalid request: initialize is a request and "
                                               "needs an id.")));
            return;
        }
        initialize(message, respond);
        return;
    }
    const auto session_id = header(headers, "mcp-session-id");
    if (!session_id) {
        respond(error_reply(400, id, mcp_error::invalid_request,
                            QStringLiteral("Bad request: no Mcp-Session-Id header. Start a "
                                           "session with initialize, or send revision %1 "
                                           "requests with the protocol version in _meta.")
                                .arg(QString::fromLatin1(mcp_current_version))));
        return;
    }
    const auto found = sessions_.find(*session_id);
    if (found == sessions_.end()) {
        respond(error_reply(404, id, mcp_error::invalid_request,
                            QStringLiteral("Session not found: it has ended or never existed. "
                                           "Start a new one with initialize.")));
        return;
    }
    Session& session = found->second;
    // The revision negotiated for the session, when the header names one.
    const auto header_version = header(headers, "mcp-protocol-version");
    if (header_version && QString::fromLatin1(*header_version) != session.version) {
        respond(error_reply(400, id, mcp_error::invalid_request,
                            QStringLiteral("Bad request: unsupported MCP-Protocol-Version '%1'; "
                                           "this session speaks %2.")
                                .arg(QString::fromLatin1(*header_version), session.version)));
        return;
    }
    session.last_used = ++uses_;

    if (message.response) {
        // The server sends no requests, so there is nothing a response could answer.
        respond(reply(202, {}));
        return;
    }
    if (!message.request) {
        if (message.method == QStringLiteral("notifications/initialized")) {
            session.initialized = true;
        } else if (message.method == QStringLiteral("notifications/cancelled")) {
            const QJsonValue request = message.params.value(QStringLiteral("requestId"));
            for (auto& [number, call] : pending_) {
                if (!call.modern && call.session == *session_id && call.id == request) {
                    if (call.cancel) {
                        call.cancel();
                    }
                    break;
                }
            }
        }
        respond(reply(202, {}));
        return;
    }
    if (observer_) {
        observer_(session.client);
    }
    if (message.method == QStringLiteral("ping")) {
        respond(reply(200, result_body(id, QJsonObject{})));
        return;
    }
    if (message.method == QStringLiteral("tools/list")) {
        const QJsonValue cursor = message.params.value(QStringLiteral("cursor"));
        if (!cursor.isUndefined()) {
            respond(error_reply(200, id, mcp_error::invalid_params,
                                QStringLiteral("Invalid params: unknown cursor; the list has a "
                                               "single page.")));
            return;
        }
        respond(reply(200, result_body(id, QJsonObject{{QStringLiteral("tools"), tools()}})));
        return;
    }
    if (message.method == QStringLiteral("tools/call")) {
        call_tool(exchange, message, session.client, false, *session_id, respond);
        return;
    }
    respond(error_reply(200, id, mcp_error::method_not_found,
                        QStringLiteral("Method not found: %1. This server offers initialize, "
                                       "ping, tools/list and tools/call.")
                            .arg(message.method)));
}

void McpProtocol::initialize(const Message& message, Respond& respond) {
    const QJsonValue requested = message.params.value(QStringLiteral("protocolVersion"));
    if (!requested.isString()) {
        respond(error_reply(200, message.id, mcp_error::invalid_params,
                            QStringLiteral("Invalid params: initialize needs \"protocolVersion\" "
                                           "(a string).")));
        return;
    }
    // The requested revision if the server speaks it with a session, otherwise the newest one.
    const QString version = mcp_session_versions().contains(requested.toString())
                                ? requested.toString()
                                : mcp_session_versions().front();
    while (sessions_.size() >= session_limit_) {
        const auto oldest =
            std::min_element(sessions_.begin(), sessions_.end(), [](const auto& a, const auto& b) {
                return a.second.last_used < b.second.last_used;
            });
        sessions_.erase(oldest);
    }
    const QByteArray session_id = new_session_id();
    Session session;
    session.version = version;
    session.client = client_from(message.params.value(QStringLiteral("clientInfo")), version);
    session.last_used = ++uses_;
    sessions_.emplace(session_id, session);
    if (observer_) {
        observer_(session.client);
    }

    QJsonObject result{{QStringLiteral("protocolVersion"), version},
                       {QStringLiteral("capabilities"),
                        QJsonObject{{QStringLiteral("tools"),
                                     QJsonObject{{QStringLiteral("listChanged"), false}}}}},
                       {QStringLiteral("serverInfo"), server_info()}};
    if (!info_.instructions.isEmpty()) {
        result.insert(QStringLiteral("instructions"), info_.instructions);
    }
    McpReply answer = reply(200, result_body(message.id, result));
    answer.headers.emplace_back(QByteArray("Mcp-Session-Id"), session_id);
    respond(std::move(answer));
}

void McpProtocol::call_tool(std::uint64_t exchange, const Message& message, const McpClient& client,
                            bool modern, const QByteArray& session, Respond& respond) {
    const QJsonValue& id = message.id;
    const QJsonValue name = message.params.value(QStringLiteral("name"));
    if (!name.isString()) {
        respond(error_reply(200, id, mcp_error::invalid_params,
                            QStringLiteral("Invalid params: tools/call needs \"name\" (a "
                                           "string).")));
        return;
    }
    const QJsonValue arguments = message.params.value(QStringLiteral("arguments"));
    if (!arguments.isUndefined() && !arguments.isObject()) {
        respond(error_reply(200, id, mcp_error::invalid_params,
                            QStringLiteral("Invalid params: \"arguments\" must be an object.")));
        return;
    }
    if (!has_tool(name.toString())) {
        toolbox_.unknown_tool(name.toString(), client);
        respond(error_reply(200, id, mcp_error::invalid_params,
                            QStringLiteral("Unknown tool: %1").arg(name.toString())));
        return;
    }
    if (modern && observer_) {
        observer_(client);
    }
    Pending pending;
    pending.respond = std::move(respond);
    pending.modern = modern;
    pending.session = session;
    pending.id = id;
    pending_.emplace(exchange, std::move(pending));
    std::function<void()> cancel;
    // No exception of a tool leaves the server: it answers the call as a failed tool.
    std::optional<QString> problem;
    try {
        cancel = toolbox_.call(name.toString(), arguments.toObject(), client,
                               [self = self_, exchange](McpToolResult result) {
                                   if (*self != nullptr) {
                                       (*self)->finish_call(exchange, std::move(result));
                                   }
                               });
    } catch (const std::exception& error) {
        problem = QString::fromUtf8(error.what());
    } catch (...) {
        problem = QStringLiteral("an unknown error");
    }
    if (problem) {
        finish_call(
            exchange,
            McpToolResult::failure(
                QStringLiteral("%1 failed unexpectedly: %2").arg(name.toString(), *problem)));
        return;
    }
    // The call may have finished already.
    if (const auto found = pending_.find(exchange); found != pending_.end()) {
        found->second.cancel = std::move(cancel);
    }
}

void McpProtocol::finish_call(std::uint64_t exchange, McpToolResult result) {
    const auto found = pending_.find(exchange);
    if (found == pending_.end()) {
        // Abandoned, or answered before.
        return;
    }
    Pending pending = std::move(found->second);
    pending_.erase(found);
    if (!pending.respond) {
        // Its client has gone; the call has ended.
        return;
    }
    QJsonObject object{{QStringLiteral("content"), result.content},
                       {QStringLiteral("isError"), result.error}};
    if (!result.structured.isUndefined()) {
        object.insert(QStringLiteral("structuredContent"), result.structured);
    }
    pending.respond(reply(200, result_body(pending.id, complete(object, pending.modern))));
}

McpReply McpProtocol::remove_session(const McpHeaders& headers) {
    const auto session_id = header(headers, "mcp-session-id");
    if (!session_id) {
        return error_reply(400, QJsonValue(QJsonValue::Undefined), mcp_error::invalid_request,
                           QStringLiteral("Bad request: DELETE needs the Mcp-Session-Id header "
                                          "of the session to end."));
    }
    const auto found = sessions_.find(*session_id);
    if (found == sessions_.end()) {
        return error_reply(404, QJsonValue(QJsonValue::Undefined), mcp_error::invalid_request,
                           QStringLiteral("Session not found."));
    }
    if (const auto version = header(headers, "mcp-protocol-version");
        version && QString::fromLatin1(*version) != found->second.version) {
        return error_reply(400, QJsonValue(QJsonValue::Undefined), mcp_error::invalid_request,
                           QStringLiteral("Bad request: unsupported MCP-Protocol-Version '%1'; "
                                          "this session speaks %2.")
                               .arg(QString::fromLatin1(*version), found->second.version));
    }
    sessions_.erase(found);
    return reply(204, {});
}

void McpProtocol::abandon(std::uint64_t exchange) {
    const auto found = pending_.find(exchange);
    if (found == pending_.end() || !found->second.respond) {
        return;
    }
    if (!found->second.modern) {
        // A call of a session goes on without its connection: it stays pending, without an
        // answer to give, so that notifications/cancelled and the end of the protocol still
        // reach it.
        found->second.respond = nullptr;
        return;
    }
    Pending pending = std::move(found->second);
    pending_.erase(found);
    if (pending.cancel) {
        pending.cancel();
    }
}

QJsonObject McpProtocol::complete(QJsonObject result, bool modern) const {
    if (modern) {
        result.insert(QStringLiteral("resultType"), QStringLiteral("complete"));
        QJsonObject meta = result.value(meta_key).toObject();
        meta.insert(server_info_key, server_info());
        result.insert(meta_key, meta);
    }
    return result;
}

QJsonObject McpProtocol::server_info() const {
    QJsonObject info{{QStringLiteral("name"), info_.name},
                     {QStringLiteral("version"), info_.version}};
    if (!info_.title.isEmpty()) {
        info.insert(QStringLiteral("title"), info_.title);
    }
    return info;
}

QJsonArray McpProtocol::tools() const { return toolbox_.definitions(); }

bool McpProtocol::has_tool(const QString& name) const {
    const QJsonArray definitions = toolbox_.definitions();
    return std::any_of(definitions.begin(), definitions.end(), [&](const QJsonValue& tool) {
        return tool.toObject().value(QStringLiteral("name")).toString() == name;
    });
}

} // namespace starbench::app
