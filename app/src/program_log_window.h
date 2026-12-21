// SPDX-License-Identifier: GPL-3.0-or-later

// The window of Help › Show Program Log: the program log (program_log.h) as read-only text in a
// font of one width, one line per message with its date, time and severity, for reading and for
// passing on with a problem report. A tool window above the main window, opened as Preprocessing
// is: it keeps its place and the size the user gave it, and its size does not follow its text.
//
// - Show chooses the severities shown: everything, warnings and errors, or errors alone. The
//   search field shows only the lines that contain its text, whatever the case.
// - New lines appear as they come; while the view is at its end it follows them, otherwise it
//   stays where the user scrolled to.
// - Copy puts the lines shown on the clipboard; Save As writes them to a file of plain text in
//   UTF-8; Clear empties the log (the console keeps what it shows, and the file of the run keeps
//   every line). Open Log Folder shows the folder of the log's files in the File Browser, its
//   texts and logs listed (show_folder_requested, which the main window answers), only while the
//   run writes one.
// - A line below the text asks the user to read the log before passing it on, and says what it
//   holds of theirs: the names of their images and their folders, the home folder written "~".
// - What the buttons did is said in one line of fixed height beside them.

#pragma once

#include "program_log.h"

#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace starbench::app {

class ProgramLogWindow : public QWidget {
    Q_OBJECT

  public:
    /// What Show shows.
    enum class Shown { all, warnings_and_errors, errors };

    /// log_folder: the folder of the log's files, for Open Log Folder; empty while none is
    /// written.
    ProgramLogWindow(Log& log, QString log_folder, QWidget* parent = nullptr);

    void set_shown(Shown shown);
    [[nodiscard]] Shown shown() const;
    void set_search(const QString& text);

    /// The lines shown, as Copy and Save As take them.
    [[nodiscard]] QString shown_text() const;
    /// Puts the lines shown on the clipboard.
    void copy();
    /// Writes the lines shown to the file; false, with the reason in the message line, if it
    /// cannot.
    bool save_to(const QString& path);
    /// Empties the log.
    void clear();

    [[nodiscard]] QPlainTextEdit& text() const noexcept { return *text_; }
    [[nodiscard]] QLabel& message() const noexcept { return *message_; }
    /// Open Log Folder; null while the run writes no file.
    [[nodiscard]] QPushButton* open_folder_button() const noexcept { return open_folder_; }

    [[nodiscard]] QSize sizeHint() const override;

  signals:
    /// Open Log Folder: the folder of the log's files is to be shown in the File Browser.
    void show_folder_requested(const QString& folder);

  protected:
    void changeEvent(QEvent* event) override;

  private:
    [[nodiscard]] bool passes(const LogEntry& entry) const;
    void refill();
    void append(const LogEntry& entry);
    void insert_line(const LogEntry& entry, bool first);
    void choose_file();
    void say(const QString& text);

    Log& log_;
    QString folder_;
    LogPrivacy privacy_;
    QComboBox* shown_ = nullptr;
    QLineEdit* search_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* open_folder_ = nullptr;
};

} // namespace starbench::app
