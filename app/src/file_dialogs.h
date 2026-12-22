// SPDX-License-Identifier: GPL-3.0-or-later

// Where the program asks the user for files or a folder: four calls that take what the
// QFileDialog functions of the same purpose take (the window asking, a title, the folder or file
// to start at, the filter) and give back what they give back, so that a place that asked the
// system's dialog asks here by changing one line.
//
// Behind them, decided here only, either the File Browser in a choosing mode, in a dialog of its
// own over the window that asked (FileChooserDialog), or the system's file dialog, as Edit ›
// Settings › Appearance › Files says (chooser). The File Browser is the default, except where the
// program runs in a sandbox (a Flatpak or a Snap, seen at run time): there the system's dialog is
// the way to the user's files outside the sandbox, and the default.
//
// A request is shown as a dialog of its own rather than in the File Browser's tool window: the
// callers wait for an answer, some of them in a modal dialog, which keeps the workspace and its
// tool windows from taking input; and the tool window keeps its folder, its target and its
// selection for the user's own browsing.
//
// The dialog stands over the window that asked, modal, also where that window is a modal dialog
// itself (Settings, the master dialog); when it closes, the window that asked gets the focus back
// on the part that had it. Should the window that asked be closed while the dialog is open, the
// request is cancelled first and the window closes once the caller has had its (empty) answer, so
// that no caller goes on in a window already gone.
//
// What the browser shows follows the request: image files with their headers and a preview where
// a kind of the request names an image format (or none is given); otherwise name, size, date and
// what the file holds (process icons, arrangements, registration records), without headers and
// preview. A program (open_program) is any file the system can run, told apart by the browser.
//
// Tests answer the requests by a hook (set_hook) instead: no test opens a dialog.

#pragma once

#include "file_browser_window.h"

#include <QDialog>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

class QSettings;
class QWidget;

namespace starbench::app::file_dialogs {

/// What is asked for: files to open, one file, a folder, a file to save to, or a program to run
/// (one file, any file the system can run; no filter).
enum class Mode { open_files, open_file, choose_folder, save_file, open_program };

/// A request, as one of the four calls was given it.
struct Request {
    Mode mode = Mode::open_files;
    QWidget* parent = nullptr;
    QString title;
    /// The folder to start in; to save, the file proposed.
    QString start;
    /// The kinds of file, as for QFileDialog: "Name (*.a *.b);;Other (*)".
    QString filter;
    /// The kind chosen at first, one of those of filter.
    QString selected_filter;
    /// To save: whether a file that exists asks before it is replaced.
    bool confirm_replace = true;
    /// For a folder: whether several folders may be chosen at once.
    bool several = false;
    /// Save Image As offers lossless compression for XISF.
    std::optional<bool> compress_xisf = {};
    /// Save Image As offers checksums for XISF.
    std::optional<bool> checksum_xisf = {};
};

/// The answer: nothing when the user cancelled.
struct Answer {
    QStringList paths;
    /// The kind chosen, as filter names it.
    QString selected_filter;
    bool compress_xisf = false;
    bool checksum_xisf = false;
};

/// Answers every request in place of a dialog; an empty function lets the dialogs answer again.
/// Gives back the hook it replaces.
using Hook = std::function<Answer(const Request& request)>;
Hook set_hook(Hook hook);

/// What answers the requests.
enum class Chooser { file_browser, system_dialog };

/// Whether the program runs in a sandbox whose way to the user's files is the system's dialog.
[[nodiscard]] bool in_sandbox();
/// The default: the File Browser, the system's dialog in a sandbox.
[[nodiscard]] Chooser default_chooser();
/// The choice stored in store, or the default.
[[nodiscard]] Chooser chooser(const QSettings* store);
void set_chooser(QSettings& store, Chooser chooser);

/// The settings the requests use: the choice of chooser, and the File Browser's favourites,
/// recent folders, columns and switches. Set by the main window; null for none.
void set_store(QSettings* store);
[[nodiscard]] QSettings* store();

/// Image or other files to open; empty when cancelled.
[[nodiscard]] QStringList open_files(QWidget* parent, const QString& title, const QString& folder,
                                     const QString& filter, QString* selected_filter = nullptr);
/// One file; empty when cancelled.
[[nodiscard]] QString open_file(QWidget* parent, const QString& title, const QString& folder,
                                const QString& filter, QString* selected_filter = nullptr);
/// A folder; empty when cancelled.
[[nodiscard]] QString choose_folder(QWidget* parent, const QString& title, const QString& folder);
/// One folder or several, as the File Browser lets several be selected; the system's dialog
/// gives one. Empty when cancelled.
[[nodiscard]] QStringList choose_folders(QWidget* parent, const QString& title,
                                         const QString& folder);
/// A file to save to; empty when cancelled. Its extension is the one of the kind chosen where
/// the name had none of it. The system's dialog offers the compression as further kinds and
/// leaves checksum_xisf as it is.
[[nodiscard]] QString save_file(QWidget* parent, const QString& title, const QString& file,
                                const QString& filter, QString* selected_filter = nullptr,
                                bool confirm_replace = true, bool* compress_xisf = nullptr,
                                bool* checksum_xisf = nullptr);
/// After adding any extension to a path chosen with confirm_replace=false, ask about
/// the actual destination. No value means cancel, false means create exclusively.
[[nodiscard]] std::optional<bool> confirm_save(QWidget* parent, const QString& title,
                                               const QString& path);
/// A program to run: a file the system can run (marked executable on Linux and macOS, an
/// application bundle on macOS, a program's extension on Windows), links followed; empty when
/// cancelled.
[[nodiscard]] QString open_program(QWidget* parent, const QString& title, const QString& folder);

/// The answer to a request by the File Browser or the system's dialog, without the hook.
[[nodiscard]] Answer ask(const Request& request);

/// The File Browser answering one request, as a dialog over the window that asked.
class FileChooserDialog : public QDialog {
    Q_OBJECT

  public:
    FileChooserDialog(const Request& request, QSettings* store, QWidget* parent);

    [[nodiscard]] FileBrowserWindow& browser() const noexcept { return *browser_; }
    /// What was chosen, once accepted.
    [[nodiscard]] const Answer& answer() const noexcept { return answer_; }

  protected:
    void done(int result) override;
    void keyPressEvent(QKeyEvent* event) override;

  private:
    FileBrowserWindow* browser_ = nullptr;
    QStringList kinds_;
    Answer answer_;
    QSettings* store_ = nullptr;
};

/// The kinds of a filter as the calls take it, in their order.
[[nodiscard]] QStringList filter_parts(const QString& filter);

} // namespace starbench::app::file_dialogs
