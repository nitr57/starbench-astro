// SPDX-License-Identifier: GPL-3.0-or-later

// The stored settings of the MCP server: whether it runs, its port and the access key (a bearer
// token) that clients must send. Kept in the program's settings store (QSettings) under "mcp/".

#pragma once

#include <QByteArray>
#include <QObject>

class QSettings;

namespace starbench::app {

class McpSettings : public QObject {
    Q_OBJECT

  public:
    /// The port unless the user chooses another: 7827 (S T A R on a phone keypad).
    static constexpr quint16 default_port = 7827;
    /// Ports the settings accept; below 1024 a program usually may not listen.
    static constexpr quint16 lowest_port = 1024;

    /// The store must outlive the settings.
    explicit McpSettings(QSettings& store, QObject* parent = nullptr);

    /// Whether the user lets assistants drive the program (off unless switched on).
    [[nodiscard]] bool enabled() const;
    [[nodiscard]] quint16 port() const;
    /// The access key: 64 hexadecimal digits (256 random bits). Made and stored when there is
    /// none yet.
    [[nodiscard]] QByteArray token();

    /// Stores the choice and announces it (changed).
    void store(bool enabled, quint16 port, const QByteArray& token);

    /// A new random access key from the system's cryptographic generator.
    [[nodiscard]] static QByteArray new_token();
    /// Whether text has the form of an access key.
    [[nodiscard]] static bool valid_token(const QByteArray& text);

  signals:
    void changed();

  private:
    /// Makes the settings file readable by its owner only, since it holds the key.
    void protect_store();

    QSettings& store_;
};

} // namespace starbench::app
