// SPDX-License-Identifier: GPL-3.0-or-later

#include "mcp_server.h"

#include "file_io.h"
#include "log.h"
#include "main_window.h"
#include "mcp_settings.h"
#include "mcp_settings_panel.h"
#include "mcp_tools.h"
#include "mcp_workspace.h"
#include "settings.h"
#include "settings_dialog.h"

#include <starbench/version.h>

#include <QLabel>
#include <QStatusBar>
#include <QTimer>

#include <algorithm>

namespace starbench::app {

namespace {

using Clock = std::chrono::steady_clock;

/// How often the console may tell about refused requests.
constexpr std::chrono::seconds refusal_log_interval{60};

} // namespace

McpServer::McpServer(MainWindow& window, Settings& settings, QThreadPool& pool, QObject* parent)
    : QObject(parent), window_(window), settings_(new McpSettings(settings.store(), this)),
      workspace_(std::make_unique<MainWindowWorkspace>(window, pool)),
      tools_(std::make_unique<McpTools>(*workspace_)),
      protocol_(std::make_unique<McpProtocol>(
          *tools_, McpServerInfo{QStringLiteral("starbench"), QStringLiteral("Starbench"),
                                 to_qstring(version()), McpTools::instructions()})),
      http_(std::make_unique<McpHttpServer>(*protocol_)) {
    status_ = new QLabel(&window_);
    status_->setObjectName(QStringLiteral("mcp_status"));
    status_->hide();
    window_.statusBar()->addPermanentWidget(status_);
    presence_timer_ = new QTimer(this);
    presence_timer_->setInterval(std::chrono::seconds(5));
    connect(presence_timer_, &QTimer::timeout, this, &McpServer::update_status);

    protocol_->set_request_observer([this](const McpClient& client) { seen(client); });
    connect(http_.get(), &McpHttpServer::refused, this, &McpServer::refused);
    connect(http_.get(), &McpHttpServer::connections_changed, this, &McpServer::update_status);
    connect(settings_, &McpSettings::changed, this, &McpServer::apply_settings);
    apply_settings();
}

McpServer::~McpServer() {
    // The window is being destroyed (the label may be gone already): nothing is shown any more.
    // The connections go first, then the protocol with its pending calls, then the tools.
    QObject::disconnect(http_.get(), nullptr, this, nullptr);
    protocol_->set_request_observer({});
    http_.reset();
    protocol_.reset();
    tools_.reset();
}

bool McpServer::switch_on_for_this_run(std::optional<quint16> port) {
    run_ = true;
    run_port_ = port;
    apply_settings();
    return running();
}

void McpServer::apply_settings() {
    const bool wanted = run_ || settings_->enabled();
    if (!wanted) {
        if (running() || !problem_.isEmpty()) {
            stop();
        }
        return;
    }
    const quint16 port = run_port_ ? *run_port_ : settings_->port();
    http_->set_token(settings_->token());
    if (!running() || requested_port_ != port) {
        start(port);
    }
}

void McpServer::start(quint16 port) {
    requested_port_ = port;
    QString detail;
    const McpListenError error = http_->listen(port, &detail);
    if (error != McpListenError::none) {
        problem_ = error == McpListenError::port_in_use
                       ? tr("port %1 is in use by another program").arg(port)
                       : tr("it cannot listen on port %1 (%2)").arg(port).arg(detail);
        window_.log().error(tr("The MCP server could not start: %1. Choose another port in "
                               "Edit › Settings, or with --mcp-port for one run.")
                                .arg(problem_));
        update_status();
        emit state_changed();
        return;
    }
    problem_.clear();
    window_.log().info(tr("Assistants can drive Starbench through MCP at %1 (only from this "
                          "computer, with the access key of Edit › Settings). Every call they "
                          "make is written here.")
                           .arg(url()));
    presence_timer_->start();
    update_status();
    emit state_changed();
}

void McpServer::stop() {
    const bool was_running = running();
    http_->close();
    requested_port_.reset();
    problem_.clear();
    clients_.clear();
    presence_timer_->stop();
    if (was_running) {
        window_.log().info(tr("The MCP server has stopped; assistants cannot drive Starbench "
                              "any more."));
    }
    update_status();
    emit state_changed();
}

bool McpServer::running() const { return http_ && http_->listening(); }

quint16 McpServer::port() const { return http_ ? http_->port() : 0; }

QString McpServer::url() const { return running() ? url_at(port()) : QString(); }

QString McpServer::url_at(quint16 port) {
    return QStringLiteral("http://127.0.0.1:%1%2")
        .arg(port)
        .arg(QString::fromLatin1(McpHttpServer::endpoint));
}

QString McpServer::client_configuration(quint16 port, const QByteArray& token) {
    // Compact, so that the settings dialog shows it whole.
    return QStringLiteral("{\"mcpServers\": {\"starbench\": {\"type\": \"http\",\n"
                          "  \"url\": \"%1\",\n"
                          "  \"headers\": {\"Authorization\": \"Bearer %2\"}}}}")
        .arg(url_at(port), QString::fromLatin1(token));
}

QStringList McpServer::connected() const {
    QStringList names;
    for (const auto& [name, time] : clients_) {
        names << (name.isEmpty() ? tr("an assistant without a name") : name);
    }
    return names;
}

void McpServer::seen(const McpClient& client) {
    const auto now = Clock::now();
    const auto found = clients_.find(client.name);
    const bool new_client = found == clients_.end();
    clients_[client.name] = now;
    if (new_client) {
        const QString name = client.name.isEmpty() ? tr("An assistant without a name")
                                                   : tr("The assistant %1").arg(client.name);
        window_.log().info(tr("%1 is connected through MCP (protocol revision %2).")
                               .arg(name, client.protocol_version));
        update_status();
        emit state_changed();
    }
}

void McpServer::refused(McpRefusal reason) {
    const auto now = Clock::now();
    if (last_refusal_log_ && now - *last_refusal_log_ < refusal_log_interval) {
        return;
    }
    last_refusal_log_ = now;
    QString text;
    switch (reason) {
    case McpRefusal::host:
        text = tr("The MCP server refused a request with an invalid host or port.");
        break;
    case McpRefusal::origin:
        text = tr("The MCP server refused a request from an untrusted web origin.");
        break;
    case McpRefusal::no_token:
        text = tr("The MCP server refused a request without an access key.");
        break;
    case McpRefusal::wrong_token:
        text = tr("The MCP server refused a request with a wrong access key.");
        break;
    }
    window_.log().warning(text);
}

void McpServer::update_status() {
    // Assistants whose last request is older than the presence count as gone, unless a call
    // runs.
    if (protocol_ && protocol_->pending_calls() == 0) {
        const auto now = Clock::now();
        const auto before = clients_.size();
        std::erase_if(clients_, [&](const auto& entry) { return now - entry.second > presence; });
        if (clients_.size() != before) {
            emit state_changed();
        }
    }
    if (status_ == nullptr) {
        return;
    }
    if (!running()) {
        status_->hide();
        return;
    }
    // A connected assistant is said in semibold; the colours are those of the status line.
    QFont font = status_->font();
    if (clients_.empty()) {
        status_->setText(tr("MCP: port %1").arg(port()));
        status_->setToolTip(tr("Assistants can drive Starbench through MCP at %1.").arg(url()));
        font.setWeight(QFont::Normal);
    } else {
        status_->setText(tr("Assistant connected: %1").arg(connected().join(QStringLiteral(", "))));
        status_->setToolTip(tr("An assistant drives Starbench through MCP at %1; the console "
                               "shows every call.")
                                .arg(url()));
        font.setWeight(QFont::DemiBold);
    }
    status_->setFont(font);
    status_->show();
}

void McpServer::extend(SettingsDialog& dialog) {
    auto* panel = new McpSettingsPanel(*this, &dialog);
    dialog.add_part(McpServer::tr("Assistants"), panel);
    connect(&dialog, &QDialog::accepted, panel, &McpSettingsPanel::store);
}

} // namespace starbench::app
