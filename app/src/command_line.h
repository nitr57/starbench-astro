// SPDX-License-Identifier: GPL-3.0-or-later

// The command line of the graphical program:
//     starbench [--help] [--version] [--self-test]
//               [--history-directory <folder> | --no-history-directory]
//               [--mcp] [--mcp-port <port>] [file...]

#pragma once

#include <QString>
#include <QStringList>

#include <optional>

namespace starbench::app {

struct CommandLine {
    bool help = false;
    bool version = false;
    /// --self-test: start the graphical system, create the main window and exit.
    bool self_test = false;
    /// The history folder for this run (--history-directory), or none at all
    /// (--no-history-directory, an empty folder inside); not given if neither option is.
    std::optional<std::optional<QString>> history_directory;
    /// Whether the MCP server runs for this run (--mcp, or --mcp-port).
    bool mcp = false;
    /// The port of the MCP server for this run (--mcp-port; 0: one the system chooses).
    std::optional<quint16> mcp_port;
    /// The image files to open.
    QStringList files;
    /// A mistake in the arguments, for the user; empty if there is none.
    QString error;
};

/// Reads the arguments that follow the program name. "--" ends the options, so that a file whose
/// name starts with '-' can be given.
[[nodiscard]] CommandLine parse_command_line(const QStringList& arguments);

/// The text of --help.
[[nodiscard]] QString usage_text();

/// The text of --version.
[[nodiscard]] QString version_text();

} // namespace starbench::app
