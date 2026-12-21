// SPDX-License-Identifier: GPL-3.0-or-later

#include "command_line.h"

#include "file_io.h"

#include <starbench/version.h>

#include <QCoreApplication>

namespace starbench::app {

CommandLine parse_command_line(const QStringList& arguments) {
    CommandLine result;
    bool options_ended = false;
    const auto mistake = [&](const QString& text) {
        if (result.error.isEmpty()) {
            result.error = text;
        }
    };
    const auto set_history_directory = [&](std::optional<QString> folder) {
        if (result.history_directory) {
            mistake(QCoreApplication::translate(
                "starbench::app::CommandLine",
                "--history-directory and --no-history-directory may be given only once, and "
                "not together"));
        }
        result.history_directory = std::move(folder);
    };
    const QString with_value = QStringLiteral("--history-directory=");
    const QString port_with_value = QStringLiteral("--mcp-port=");
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        const QString& argument = arguments[i];
        if (!options_ended && (argument == QStringLiteral("--history-directory") ||
                               argument.startsWith(with_value))) {
            QString folder;
            if (argument.startsWith(with_value)) {
                folder = argument.mid(with_value.size());
            } else if (i + 1 < arguments.size()) {
                folder = arguments[++i];
            }
            if (folder.isEmpty()) {
                mistake(QCoreApplication::translate("starbench::app::CommandLine",
                                                    "--history-directory needs a folder"));
                continue;
            }
            set_history_directory(folder);
        } else if (!options_ended && (argument == QStringLiteral("--mcp-port") ||
                                      argument.startsWith(port_with_value))) {
            QString port;
            if (argument.startsWith(port_with_value)) {
                port = argument.mid(port_with_value.size());
            } else if (i + 1 < arguments.size()) {
                port = arguments[++i];
            }
            bool ok = false;
            const uint value = port.toUInt(&ok);
            if (!ok || value > 65535) {
                mistake(QCoreApplication::translate("starbench::app::CommandLine",
                                                    "--mcp-port needs a port from 0 to 65535 (0: "
                                                    "one the system chooses)"));
                continue;
            }
            result.mcp = true;
            result.mcp_port = static_cast<quint16>(value);
        } else if (!options_ended && argument == QStringLiteral("--mcp")) {
            result.mcp = true;
        } else if (!options_ended && argument == QStringLiteral("--no-history-directory")) {
            set_history_directory(std::nullopt);
        } else if (!options_ended && argument == QStringLiteral("--")) {
            options_ended = true;
        } else if (!options_ended &&
                   (argument == QStringLiteral("--help") || argument == QStringLiteral("-h"))) {
            result.help = true;
        } else if (!options_ended && argument == QStringLiteral("--version")) {
            result.version = true;
        } else if (!options_ended && argument == QStringLiteral("--self-test")) {
            result.self_test = true;
        } else if (!options_ended && argument.size() > 1 && argument.startsWith(QLatin1Char('-'))) {
            mistake(
                QCoreApplication::translate("starbench::app::CommandLine", "unknown option '%1'")
                    .arg(argument));
        } else {
            result.files << argument;
        }
    }
    return result;
}

QString usage_text() {
    return QCoreApplication::translate(
        "starbench::app::CommandLine",
        "Usage: starbench [--help] [--version] [--self-test]\n"
        "                 [--history-directory <folder> | --no-history-directory]\n"
        "                 [--mcp] [--mcp-port <port>] [file...]\n"
        "\n"
        "Starbench Astro, image processing for deep-sky astrophotography.\n"
        "Opens the given image files (FITS, XISF, TIFF, camera raw) in the workspace.\n"
        "\n"
        "Options:\n"
        "  --help                        Show this help and exit.\n"
        "  --version                     Show the version and exit.\n"
        "  --self-test                   Check the installation: start the graphical system,\n"
        "                                create the main window, report and exit, without\n"
        "                                reading or changing your settings.\n"
        "  --history-directory <folder>  For this run, write older states of the history to\n"
        "                                this folder instead of the one in the settings.\n"
        "  --no-history-directory        For this run, write no states to disk: older states\n"
        "                                that cannot be recomputed are dropped.\n"
        "  --mcp                         For this run, let assistants drive Starbench through\n"
        "                                its MCP server (see Edit > Settings), on the port of\n"
        "                                the settings (7827 unless changed).\n"
        "  --mcp-port <port>             The same, on this port; 0 lets the system choose one.\n"
        "  --                            Treat every following argument as a file name.\n");
}

QString version_text() { return QStringLiteral("starbench ") + to_qstring(version()); }

} // namespace starbench::app
