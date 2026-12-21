// SPDX-License-Identifier: GPL-3.0-or-later

// The messages of a session of the program: files opened and saved, steps applied with their
// parameters and duration, and errors. Shown in the console panel and in the program log
// (program_log_window.h), which also shows the details: facts about the start and Qt's own
// warnings and errors, which the console leaves out.

#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>

#include <cstddef>
#include <deque>

namespace starbench::app {

enum class LogLevel { info, warning, error };

/// Hide common credentials in diagnostic messages, including HTTP headers and URL parameters.
[[nodiscard]] QString mask_log_credentials(QString text);

struct LogEntry {
    QDateTime time;
    LogLevel level = LogLevel::info;
    QString text;
    /// A detail for the program log only (facts about the start, Qt's messages): the console
    /// leaves it out.
    bool detail = false;
    /// Already flushed by a worker before the GUI thread received the entry.
    bool written = false;
};

/// The message log. Used on the GUI thread only. It keeps the last `capacity` entries: when it
/// is full, the oldest tenth goes at once, and dropped() counts what went.
class Log : public QObject {
    Q_OBJECT

  public:
    /// The most entries the log keeps.
    static constexpr std::size_t capacity = 10000;

    using QObject::QObject;

    void info(const QString& text) { add(LogLevel::info, text); }
    void warning(const QString& text) { add(LogLevel::warning, text); }
    void error(const QString& text) { add(LogLevel::error, text); }
    void add(LogLevel level, const QString& text);
    /// Adds a detail for the program log, which the console does not show.
    void add_detail(LogLevel level, const QString& text);
    /// Keeps the entry's time and masks credentials before storing or emitting it.
    void add_entry(LogEntry entry);

    [[nodiscard]] const std::deque<LogEntry>& entries() const noexcept { return entries_; }
    /// The entries dropped because the log was full, since it was made or last cleared.
    [[nodiscard]] std::size_t dropped() const noexcept { return dropped_; }

    /// Empties the log, for the Clear of the program log. What the console shows stays.
    void clear();

  signals:
    void added(const starbench::app::LogEntry& entry);
    /// The oldest entries were dropped (after `added` for the entry that made room), or all of
    /// them by clear.
    void trimmed();

  private:
    std::deque<LogEntry> entries_;
    std::size_t dropped_ = 0;
};

} // namespace starbench::app
