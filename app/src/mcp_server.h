// SPDX-License-Identifier: GPL-3.0-or-later

// The MCP server of the program: lets an AI assistant drive Starbench through the Model Context
// Protocol, on what the user has open. It puts together the protocol core (mcp_protocol.h), the
// HTTP transport on the loopback interface (mcp_http.h) and the tools (mcp_tools.h) over the
// main window, and runs only while the user has switched it on: in Edit › Settings ("Let
// assistants drive Starbench", stored), or with --mcp for one run.
//
// The console says when the server starts, stops or cannot start (with the reason, such as a
// port in use), when an assistant connects, and, at most once a minute, when requests are
// refused (wrong key, foreign host or web origin). While an assistant is connected (it made a
// request in the last minute, or a call of it is running), the status bar says so.

#pragma once

#include "mcp_http.h"
#include "mcp_protocol.h"

#include <QLabel>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <chrono>
#include <map>
#include <memory>
#include <optional>

class QThreadPool;
class QTimer;

namespace starbench::app {

class MainWindow;
class MainWindowWorkspace;
class McpSettings;
class McpTools;
class Settings;
class SettingsDialog;

class McpServer : public QObject {
    Q_OBJECT

  public:
    /// How long after its last request an assistant counts as connected.
    static constexpr std::chrono::seconds presence{60};

    /// The server of the window; settings are the program's, pool runs the renders of the tools.
    /// Starts at once if the settings say so.
    McpServer(MainWindow& window, Settings& settings, QThreadPool& pool, QObject* parent = nullptr);
    ~McpServer() override;

    McpServer(const McpServer&) = delete;
    McpServer& operator=(const McpServer&) = delete;
    McpServer(McpServer&&) = delete;
    McpServer& operator=(McpServer&&) = delete;

    /// Switches the server on for this run (the command line), on the given port (0: one the
    /// system chooses) or the stored one, whatever the settings say. Returns whether it runs.
    bool switch_on_for_this_run(std::optional<quint16> port);
    [[nodiscard]] bool on_for_this_run() const noexcept { return run_; }

    /// Starts, restarts or stops the server as the settings and this run ask.
    void apply_settings();

    [[nodiscard]] bool running() const;
    /// The port listened on; 0 when not running.
    [[nodiscard]] quint16 port() const;
    /// The URL of the endpoint, such as http://127.0.0.1:7827/mcp; empty when not running.
    [[nodiscard]] QString url() const;
    /// Why the server does not run although it is switched on; empty otherwise.
    [[nodiscard]] const QString& problem() const noexcept { return problem_; }
    /// The assistants that count as connected, as they name themselves.
    [[nodiscard]] QStringList connected() const;

    [[nodiscard]] McpSettings& settings() const noexcept { return *settings_; }
    [[nodiscard]] McpProtocol& protocol() const noexcept { return *protocol_; }
    [[nodiscard]] McpHttpServer& http() const noexcept { return *http_; }
    [[nodiscard]] McpTools& tools() const noexcept { return *tools_; }
    /// The label in the status bar.
    [[nodiscard]] QLabel& status_label() const noexcept { return *status_; }

    /// Adds the server's part to the settings dialog.
    void extend(SettingsDialog& dialog);

    /// The URL of the endpoint at the port.
    [[nodiscard]] static QString url_at(quint16 port);
    /// A client configuration to paste: the server's URL and the header with the access key.
    [[nodiscard]] static QString client_configuration(quint16 port, const QByteArray& token);

  signals:
    /// Whether it runs, its port, its problem or the connected assistants changed.
    void state_changed();

  private:
    void start(quint16 port);
    void stop();
    void seen(const McpClient& client);
    void refused(McpRefusal reason);
    void update_status();

    MainWindow& window_;
    McpSettings* settings_;
    /// A child of the window's status bar, which may go before the server.
    QPointer<QLabel> status_;
    QTimer* presence_timer_;
    std::unique_ptr<MainWindowWorkspace> workspace_;
    std::unique_ptr<McpTools> tools_;
    std::unique_ptr<McpProtocol> protocol_;
    std::unique_ptr<McpHttpServer> http_;
    bool run_ = false;
    std::optional<quint16> run_port_;
    /// The port asked for when the server was started (0: the system's choice).
    std::optional<quint16> requested_port_;
    QString problem_;
    std::map<QString, std::chrono::steady_clock::time_point> clients_;
    std::optional<std::chrono::steady_clock::time_point> last_refusal_log_;
};

} // namespace starbench::app
