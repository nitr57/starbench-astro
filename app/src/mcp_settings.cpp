// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_settings.h"

#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSettings>

#include <algorithm>
#include <array>

namespace starbench::app {

namespace {

const QString enabled_key = QStringLiteral("mcp/enabled");
const QString port_key = QStringLiteral("mcp/port");
const QString token_key = QStringLiteral("mcp/token");

constexpr qsizetype token_length = 64;

} // namespace

McpSettings::McpSettings(QSettings& store, QObject* parent) : QObject(parent), store_(store) {}

bool McpSettings::enabled() const { return store_.value(enabled_key, false).toBool(); }

quint16 McpSettings::port() const {
    bool ok = false;
    const uint port = store_.value(port_key, default_port).toUInt(&ok);
    return ok && port >= lowest_port && port <= 65535 ? static_cast<quint16>(port) : default_port;
}

QByteArray McpSettings::token() {
    QByteArray token = store_.value(token_key).toString().toLatin1();
    if (!valid_token(token)) {
        token = new_token();
        store_.setValue(token_key, QString::fromLatin1(token));
        store_.sync();
        protect_store();
    }
    return token;
}

void McpSettings::store(bool enabled, quint16 port, const QByteArray& token) {
    store_.setValue(enabled_key, enabled);
    store_.setValue(port_key, port);
    if (valid_token(token)) {
        store_.setValue(token_key, QString::fromLatin1(token));
    }
    store_.sync();
    protect_store();
    emit changed();
}

QByteArray McpSettings::new_token() {
    std::array<quint32, 8> words{};
    QRandomGenerator::system()->fillRange(words.data(), words.size());
    return QByteArray(reinterpret_cast<const char*>(words.data()),
                      static_cast<qsizetype>(sizeof(words)))
        .toHex();
}

bool McpSettings::valid_token(const QByteArray& text) {
    return text.size() == token_length && std::all_of(text.begin(), text.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

void McpSettings::protect_store() {
    // Where the store is a file (not the Windows registry), only its owner may read it.
    const QString file = store_.fileName();
    if (QFileInfo(file).isFile()) {
        QFile::setPermissions(file, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
}

} // namespace starbench::app
