// SPDX-License-Identifier: GPL-3.0-or-later

// The part of Edit › Settings for the MCP server: "Let assistants drive Starbench", with a
// sentence that says what that means, the port, the access key with a copy button and a button
// for a new key, a client configuration ready to paste, and the server's state. The choice is
// stored when the dialog is accepted (store).

#pragma once

#include <QByteArray>
#include <QGroupBox>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace starbench::app {

class SteadyText;

class McpServer;

class McpSettingsPanel : public QGroupBox {
    Q_OBJECT

  public:
    McpSettingsPanel(McpServer& server, QWidget* parent = nullptr);

    /// Stores what the panel shows; the server follows at once.
    void store();

    /// Makes a new access key; it replaces the old one when the dialog is accepted.
    void renew_token();

    /// The full access key and client configuration, even when hidden on screen.
    [[nodiscard]] const QByteArray& token() const noexcept { return token_; }
    [[nodiscard]] QString configuration() const;

  private:
    [[nodiscard]] QString configuration_with(const QByteArray& key) const;
    void update_texts();

    McpServer& server_;
    QByteArray token_;
    QCheckBox* enabled_;
    QSpinBox* port_;
    QCheckBox* show_key_;
    QLineEdit* token_field_;
    QPlainTextEdit* configuration_;
    SteadyText* state_;
};

} // namespace starbench::app
