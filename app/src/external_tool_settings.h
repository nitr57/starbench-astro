// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of external tools (starbench/external_tools.h) as the program stores them: the
// program of each tool the user set, the folder of Skyshot's index (starbench/blind_solver.h),
// and the time limit of a run. They are stored with QSettings
// under "external_tools/" and applied to the engine when the program starts and when the user
// changes them in Edit › Settings › External Tools. The acceptances of licence agreements
// (starbench/external_tool_licences.h) are not among them: the program keeps them in the file it
// shares with the command line and Python.

#pragma once

#include <QMap>
#include <QString>

#include <filesystem>
#include <string>

class QSettings;

namespace starbench::app {

struct ExternalToolChoice {
    /// The program of each tool, by the tool's identifier; a tool without an entry (or with an
    /// empty one) is found by the engine (its environment variable, PATH, the usual places).
    QMap<QString, QString> programs;
    /// The folder of Skyshot's index; empty for the environment variable STARBENCH_SKYSHOT_INDEX.
    QString skyshot_index;
    /// The longest a run may take, in seconds; 0 for no limit.
    double time_limit = 0.0;

    friend bool operator==(const ExternalToolChoice&, const ExternalToolChoice&) = default;
};

/// The choice as stored; the engine's default time limit where none is stored.
[[nodiscard]] ExternalToolChoice stored_external_tools(const QSettings& store);

/// Stores the choice.
void store_external_tools(QSettings& store, const ExternalToolChoice& choice);

/// Applies a choice to the engine: the programs (an empty one removes the setting), the folder
/// of Skyshot's index and the time limit.
void apply_external_tools(const ExternalToolChoice& choice);

/// The program's advice on where the user reads and accepts a licence agreement, as the engine
/// puts it into its messages (LicenceAcceptanceSettings::how_to_accept).
[[nodiscard]] std::string licence_advice();

/// Keeps the acceptances of licence agreements in the file (the program uses
/// default_licence_acceptance_file()), with the program's advice on where to accept in the
/// messages of the engine; an empty path keeps none.
void use_licence_acceptance_file(const std::filesystem::path& file);

} // namespace starbench::app
