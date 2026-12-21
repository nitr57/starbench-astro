// SPDX-License-Identifier: GPL-3.0-or-later

// The program log: everything the log of the main window holds (log.h), which is what the
// console shows and the details it leaves out, as text to read and to pass on with a problem
// report. Shown by Help › Show Program Log (program_log_window.h).
//
// - The details: facts about the start (log_start_facts: the system information of the About
//   window without local paths, the GPU capabilities, the optional parts of the build and external
//   tools found, by name and version) and Qt's own warnings and errors (capture_qt_messages).
// - Every line has the date and time and the severity before the message.
// - The text is meant to be passed on, so the lines say nothing of the user beyond what the
//   messages need (LogPrivacy): the home folder is written "~", the user's name "<user>" and the
//   computer's name "<host>". Common credentials are masked. Messages can still name files;
//   the log adds no file contents and no coordinates of its own.
// - Bounds: the log keeps its last Log::capacity entries; a line dropped_line at the top says
//   how many went before them. A message of Qt is cut after qt_message_limit characters.
// - The file: each run of the program also writes its log to a file (ProgramLogFile), in "logs"
//   of the user's data location, line by line as it grows, so that it is there after a crash.
//   A file is at most file_size_limit bytes; a longer run goes on in a new file. The last
//   kept_files files are kept and older ones removed: starbench.log is the newest,
//   starbench.1.log the one before it, and so on. Nothing is written anywhere else, and nothing
//   leaves the computer.

#pragma once

#include "log.h"

#include <QFile>
#include <QObject>
#include <QRegularExpression>
#include <QString>

#include <cstddef>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace starbench::app {

struct RunInformation;

/// Filters local names and recognisable credentials from program log output.
class LogPrivacy {
  public:
    /// Masks credentials without replacing local names.
    LogPrivacy() = default;
    /// Also masks the supplied names. An empty name is left alone.
    LogPrivacy(const QString& home, const QString& user, const QString& host);

    /// The home folder, the user's name and the computer's name of this session.
    [[nodiscard]] static LogPrivacy of_session();

    /// The text with the home folder at the start of a path written "~", the user's name as a
    /// word of its own written "<user>" (a name shorter than three characters is left, since it
    /// would take letters out of other words) and the computer's name as a word of its own
    /// written "<host>".
    [[nodiscard]] QString shareable(const QString& text) const;

  private:
    std::vector<std::pair<QRegularExpression, QString>> replacements_;
};

/// The word for a severity: "info", "warning" or "error".
[[nodiscard]] QString level_name(LogLevel level);

/// An entry as a line of the program log: date and time, severity and the shareable message; the
/// further lines of the message start under its first.
[[nodiscard]] QString program_log_line(const LogEntry& entry, const LogPrivacy& privacy);

/// The line at the top of a log that dropped its oldest entries.
[[nodiscard]] QString dropped_line(std::size_t count);

/// The program log as text: dropped_line if entries were dropped, then the entries that pass,
/// one program_log_line each, each ending in a line break.
template <typename Pass>
[[nodiscard]] QString program_log_text(const Log& log, const LogPrivacy& privacy, Pass pass) {
    QString text;
    if (log.dropped() > 0) {
        text += dropped_line(log.dropped()) + QLatin1Char('\n');
    }
    for (const LogEntry& entry : log.entries()) {
        if (pass(entry)) {
            text += program_log_line(entry, privacy) + QLatin1Char('\n');
        }
    }
    return text;
}

/// The facts about this run that a problem report needs, one message each.
[[nodiscard]] std::vector<QString> start_facts(const RunInformation& run);

/// Adds start_facts to the log as details.
void log_start_facts(Log& log, const RunInformation& run);

/// GpuDeviceOptions::memory_trace for the application. Flush on the calling thread, even if
/// the next driver call blocks before the GUI thread can display the detail.
void log_gpu_memory(const std::string& sample);

/// The longest message of Qt the log keeps; a longer one is cut.
constexpr qsizetype qt_message_limit = 2000;

/// Takes Qt's warnings and errors into the program log from now on, from every thread, and
/// passes every message on to the handler that was installed before, so that they still reach
/// the terminal. Until a log receives them (QtMessageTarget), the first 100 wait.
void capture_qt_messages();
/// Puts back the handler that was installed before capture_qt_messages.
void release_qt_messages();

/// While it exists, the captured messages of Qt go to the log, as details: those that waited
/// first. The log must outlive it; it receives them on its own thread.
class QtMessageTarget {
  public:
    explicit QtMessageTarget(Log& log);
    ~QtMessageTarget();
    QtMessageTarget(const QtMessageTarget&) = delete;
    QtMessageTarget& operator=(const QtMessageTarget&) = delete;
};

/// The file of the program log of this run (see the top).
class ProgramLogFile : public QObject {
    Q_OBJECT

  public:
    /// The largest file, in bytes, and how many files are kept.
    static constexpr qint64 file_size_limit = 1024 * 1024;
    static constexpr int kept_files = 4;

    /// "logs" in the user's data location (QStandardPaths::AppDataLocation).
    [[nodiscard]] static QString standard_folder();
    /// The file of the given place among the kept files: 0 the newest, starbench.log.
    [[nodiscard]] static QString file_name(int place);

    /// Starts a new file in the folder, which is made if need be (the files before it move one
    /// place on), writes what the log holds and then every entry the log gets. Qt's fatal
    /// errors are written at once, from whatever thread, since the program ends after them.
    ProgramLogFile(Log& log, QString folder, QObject* parent = nullptr);
    ~ProgramLogFile() override;
    ProgramLogFile(const ProgramLogFile&) = delete;
    ProgramLogFile& operator=(const ProgramLogFile&) = delete;

    /// Whether the file is written; otherwise problem() says why.
    [[nodiscard]] bool is_open() const;
    [[nodiscard]] QString problem() const;
    [[nodiscard]] const QString& folder() const noexcept { return folder_; }
    /// The file being written.
    [[nodiscard]] QString path() const;

    /// Writes the entry now. Thread-safe.
    void write(const LogEntry& entry);

    /// The folder of the file of this run; empty while none is written.
    [[nodiscard]] static QString current_folder();

  private:
    /// Moves the files on and opens a new one; continued: a run's file was full. Under mutex_.
    bool start_file(bool continued);
    /// Under mutex_.
    void write_line(const QString& line);

    QString folder_;
    LogPrivacy privacy_;
    mutable std::mutex mutex_;
    QFile file_;
    QString problem_;
};

} // namespace starbench::app
