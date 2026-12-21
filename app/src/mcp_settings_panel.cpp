// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_settings_panel.h"

#include "form_layout.h"
#include "mcp_server.h"
#include "mcp_settings.h"
#include "steady_text.h"
#include "style.h"

#include <QCheckBox>
#include <QClipboard>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTextOption>

namespace starbench::app {

namespace {

QString run_note_text() {
    return McpSettingsPanel::tr("For this run, the command line switches the server on (the "
                                "client setup shows its port); the choice here applies from the "
                                "next start.");
}

QString new_key_text() { return McpSettingsPanel::tr("The new key applies when you press OK."); }

QLabel* explanation(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

/// Lines of the client configuration that the box shows without scrolling, wrapped.
constexpr int configuration_lines = 5;

} // namespace

McpSettingsPanel::McpSettingsPanel(McpServer& server, QWidget* parent)
    : QGroupBox(tr("Assistants (MCP)"), parent), server_(server),
      token_(server.settings().token()) {
    setObjectName(QStringLiteral("mcp_settings"));
    const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);

    enabled_ = new QCheckBox(tr("Let assistants drive Starbench"), this);
    enabled_->setObjectName(QStringLiteral("mcp_enabled"));
    enabled_->setChecked(server_.settings().enabled());

    port_ = new QSpinBox(this);
    port_->setObjectName(QStringLiteral("mcp_port"));
    port_->setRange(McpSettings::lowest_port, 65535);
    port_->setValue(server_.settings().port());
    port_->setGroupSeparatorShown(false);

    token_field_ = new QLineEdit(this);
    token_field_->setObjectName(QStringLiteral("mcp_token"));
    token_field_->setReadOnly(true);
    token_field_->setFont(fixed);
    show_key_ = new QCheckBox(tr("Show access key"), this);
    show_key_->setObjectName(QStringLiteral("mcp_show_key"));
    auto* copy_token = new QPushButton(tr("Copy"), this);
    copy_token->setObjectName(QStringLiteral("mcp_copy_token"));
    connect(copy_token, &QPushButton::clicked, this,
            [this] { QGuiApplication::clipboard()->setText(QString::fromLatin1(token_)); });
    auto* new_token = new QPushButton(tr("New Key"), this);
    new_token->setObjectName(QStringLiteral("mcp_new_token"));
    new_token->setToolTip(tr("Makes a new key when you press OK; assistants with the old key "
                             "can no longer connect."));
    connect(new_token, &QPushButton::clicked, this, &McpSettingsPanel::renew_token);
    auto* token_row = new QHBoxLayout;
    form_layout::set_row(*token_row);
    token_row->addWidget(token_field_, 1);
    token_row->addWidget(copy_token);
    token_row->addWidget(new_token);

    configuration_ = new QPlainTextEdit(this);
    configuration_->setObjectName(QStringLiteral("mcp_configuration"));
    configuration_->setReadOnly(true);
    configuration_->setFont(fixed);
    configuration_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    configuration_->setWordWrapMode(QTextOption::WrapAnywhere);
    configuration_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    const QFontMetrics metrics(fixed);
    configuration_->setFixedHeight(metrics.lineSpacing() * configuration_lines +
                                   2 * configuration_->frameWidth() + 8);
    auto* copy_configuration = new QPushButton(tr("Copy"), this);
    copy_configuration->setObjectName(QStringLiteral("mcp_copy_configuration"));
    connect(copy_configuration, &QPushButton::clicked, this,
            [this] { QGuiApplication::clipboard()->setText(configuration()); });
    auto* configuration_row = new QHBoxLayout;
    form_layout::set_row(*configuration_row);
    configuration_row->addWidget(configuration_, 1);
    configuration_row->addWidget(copy_configuration, 0, Qt::AlignTop);

    // The state keeps the room of its longest text, so that nothing moves as it changes.
    state_ = new SteadyText(this);
    state_->setObjectName(QStringLiteral("mcp_state"));
    state_->setTextFormat(Qt::PlainText);
    state_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    state_->set_least_lines(2);
    state_->set_possible_texts(
        {tr("Running at %1; connected: %2.")
             .arg(QStringLiteral("http://127.0.0.1:65535/mcp"),
                  QStringList(3, QString(16, QLatin1Char('x'))).join(QStringLiteral(", "))) +
         QLatin1Char(' ') + run_note_text() + QLatin1Char(' ') + new_key_text()});

    auto* layout = new QFormLayout(this);
    const QMargins margins = layout->contentsMargins();
    form_layout::set_form(*layout);
    layout->setContentsMargins(margins);
    layout->addRow(enabled_);
    layout->addRow(explanation(
        tr("An AI assistant on this computer can then open, look at, change, save and close "
           "images through the Model Context Protocol (MCP). Its changes are steps you can "
           "undo; the console shows every call."),
        this));
    layout->addRow(tr("Port:"), port_);
    layout->addRow(tr("Access key:"), token_row);
    layout->addRow(show_key_);
    layout->addRow(explanation(tr("Only programs on this computer that send this key can "
                                  "connect. Whoever has it can change and overwrite your "
                                  "images: keep it like a password."),
                               this));
    layout->addRow(tr("Client setup:"), configuration_row);
    layout->addRow(
        explanation(tr("Both Copy buttons include the full key, even when hidden."), this));
    layout->addRow(state_);

    connect(port_, &QSpinBox::valueChanged, this, &McpSettingsPanel::update_texts);
    connect(show_key_, &QCheckBox::toggled, this, &McpSettingsPanel::update_texts);
    connect(&server_, &McpServer::state_changed, this, &McpSettingsPanel::update_texts);
    update_texts();
}

QString McpSettingsPanel::configuration() const { return configuration_with(token_); }

QString McpSettingsPanel::configuration_with(const QByteArray& key) const {
    // The port of this run while the command line sets one, as the state below says.
    const quint16 port = server_.on_for_this_run() && server_.running()
                             ? server_.port()
                             : static_cast<quint16>(port_->value());
    return McpServer::client_configuration(port, key);
}

void McpSettingsPanel::renew_token() {
    token_ = McpSettings::new_token();
    show_key_->setChecked(false);
    update_texts();
}

void McpSettingsPanel::store() {
    server_.settings().store(enabled_->isChecked(), static_cast<quint16>(port_->value()), token_);
}

void McpSettingsPanel::update_texts() {
    const QByteArray displayed = show_key_->isChecked() ? token_ : QByteArrayLiteral("********");
    token_field_->setText(QString::fromLatin1(displayed));
    token_field_->setCursorPosition(0);
    configuration_->setPlainText(configuration_with(displayed));

    QString state;
    bool problem = false;
    if (server_.running()) {
        const QStringList connected = server_.connected();
        state = connected.isEmpty()
                    ? tr("Running at %1; no assistant is connected.").arg(server_.url())
                    : tr("Running at %1; connected: %2.")
                          .arg(server_.url(), connected.join(QStringLiteral(", ")));
    } else if (!server_.problem().isEmpty()) {
        // A problem, in words and in the colour of problems.
        state = tr("Not running: %1.").arg(server_.problem());
        problem = true;
    } else {
        state = tr("Not running.");
    }
    if (server_.on_for_this_run()) {
        state += QLatin1Char(' ') + run_note_text();
    }
    if (token_ != server_.settings().token()) {
        state += QLatin1Char(' ') + new_key_text();
    }
    state_->setText(state);
    QPalette colours = state_->palette();
    colours.setColor(QPalette::WindowText,
                     problem ? problem_colour() : palette().color(QPalette::WindowText));
    state_->setPalette(colours);
}

} // namespace starbench::app
