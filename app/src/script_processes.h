// SPDX-License-Identifier: GPL-3.0-or-later

// The user's scripts in the program (starbench/scripts.h): the script folder, loaded at the start
// and again whenever a file in it changes; the menu Scripts, which lists the scripts'
// processes and the files that declare none, with why, shows the folder in the File Browser
// (show_folder_requested, which the main window answers) and copies the sample scripts that come
// with Starbench into it (add_samples); and the question
// that the program asks before a script runs for the first time, and again after its file has
// changed: the dialog shows the whole text of the script, and only Allow lets it run.
//
// The processes of the scripts are listed in the tool panel in the group "Scripts"
// (process_catalogue.h) and open process windows like the processes of Starbench; a process
// window asks for the allowance when it applies or previews a script (process_window.h).

#pragma once

#include <starbench/process.h>
#include <starbench/scripts.h>

#include <QDialog>
#include <QObject>
#include <QString>
#include <QStringList>

class QFileSystemWatcher;
class QMenu;
class QTimer;

namespace starbench::app {

class CatalogueEntry;
class Log;

/// The script folder of the program and its processes.
class ScriptLibrary final : public QObject {
    Q_OBJECT

  public:
    /// Loads the scripts of folder (default_script_folder() in the program) and watches it.
    /// Problems of files are written to the log.
    ScriptLibrary(Log& log, std::filesystem::path folder, QObject* parent = nullptr);

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return folder_; }

    /// What the last load found.
    [[nodiscard]] const ScriptFolderScan& scan() const noexcept { return scan_; }

    /// Loads the folder again now.
    void reload();

    /// Fills the menu Scripts each time it opens.
    void attach_menu(QMenu& menu);

    /// Creates the folder if it does not exist and asks for it to be shown in the File Browser
    /// (show_folder_requested).
    void open_folder();

    /// Add Sample Scripts: copies the sample scripts (sample_scripts) into the folder, never
    /// over a file of the same name, loads the folder again, writes what was done to the log and
    /// asks for the folder to be shown in the File Browser. The samples are not allowed in
    /// advance: each asks before it runs the first time, as every script does. Returns the
    /// sentence that was written to the log.
    QString add_samples();

    /// Opens the process of a script file as its entry of the menu does (open_requested), if it
    /// is a script of the folder that declares one; otherwise says why it does not, and opens
    /// nothing: a script elsewhere is no process of the program.
    QString open_script(const QString& file);

  signals:
    /// The scripts were loaded again: their processes may have changed.
    void reloaded();
    /// The user chose a script's process in the menu.
    void open_requested(const starbench::app::CatalogueEntry& entry);
    /// Open Script Folder: the folder, made if it was missing, is to be shown in the File
    /// Browser with the kind of scripts.
    void show_folder_requested(const QString& folder);

  private:
    void watch();
    void fill_menu(QMenu& menu);

    Log& log_;
    std::filesystem::path folder_;
    ScriptFolderScan scan_;
    QStringList reported_;
    QFileSystemWatcher* watcher_;
    QTimer* delay_;
};

/// The question before a script runs: what the script is, its whole text, and Allow or Cancel;
/// Cancel is the default.
class ScriptApprovalDialog final : public QDialog {
    Q_OBJECT

  public:
    ScriptApprovalDialog(const Process& process, QWidget* parent = nullptr);
};

/// Whether the process is a script whose Python is found but which the user has not allowed yet:
/// then Apply asks first (ask_for_script_approval).
[[nodiscard]] bool script_waits_for_approval(const Process& process);

/// For a script that waits for the allowance: asks with ScriptApprovalDialog and records the
/// answer Allow. Returns whether the script may run; true at once for every other process.
bool ask_for_script_approval(QWidget* parent, const Process& process);

/// What a process window says while the script waits for the allowance.
[[nodiscard]] QString script_approval_note(const Process& process, bool declined);

/// Whether a process window previews the process: also a script's process, which is not
/// repeatable, once it is allowed.
[[nodiscard]] bool previews_script(const ProcessDeclaration& declaration);

} // namespace starbench::app
