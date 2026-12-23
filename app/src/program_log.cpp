// SPDX-License-Identifier: GPL-3.0-or-later

#include "program_log.h"

#include "about_dialog.h"
#include "compute_devices.h"
#include "file_io.h"

#include <starbench/external_tools.h>
#include <starbench/gpu.h>
#include <starbench/image_io.h>

#include <QCoreApplication>
#include <QDir>
#include <QLocale>
#include <QMetaObject>
#include <QScopedValueRollback>
#include <QStandardPaths>
#include <QSysInfo>

#ifdef Q_OS_WIN
#include <qt_windows.h>

#include <psapi.h>
#endif

#include <algorithm>
#include <atomic>
#include <exception>
#include <string>

namespace starbench::app {

namespace {

/// The texts of this file, in the context of their translations; lupdate finds them in the
/// calls of Texts::tr.
struct Texts {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::ProgramLog)
};

/// Whether paths on this system ignore case.
constexpr bool paths_ignore_case =
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    true;
#else
    false;
#endif

// --- Qt's messages ----------------------------------------------------------------------------

/// What capture_qt_messages and the targets share. Made once and never destroyed, since Qt may
/// send messages while the program ends.
struct Capture {
    std::mutex mutex;
    std::atomic<QtMessageHandler> previous{nullptr};
    bool installed = false;
    Log* log = nullptr;
    std::vector<LogEntry> waiting;
    ProgramLogFile* file = nullptr;
};

Capture& capture_state() {
    static auto* const state = new Capture;
    return *state;
}

/// The messages that wait for a target. Written with braces, not "=": lupdate would take the texts
/// below for those of another context (docs/developer/translations.md).
constexpr std::size_t waiting_limit{100};

/// Set while a thread takes a message in, so that a message on the way is passed on only.
thread_local bool taking_in = false;

QString qt_message_text(const QMessageLogContext& context, const QString& message) {
    QString text = message;
    if (text.size() > qt_message_limit) {
        text = text.left(qt_message_limit) + QChar(0x2026);
    }
    if (context.category != nullptr && qstrcmp(context.category, "default") != 0) {
        return Texts::tr("Qt (%1): %2").arg(QString::fromLatin1(context.category), text);
    }
    return Texts::tr("Qt: %1").arg(text);
}

void take_message(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    Capture& state = capture_state();
    if (!taking_in && (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        taking_in = true;
        const LogEntry entry{QDateTime::currentDateTime(),
                             type == QtWarningMsg ? LogLevel::warning : LogLevel::error,
                             qt_message_text(context, message), true};
        {
            const std::lock_guard lock(state.mutex);
            // The program ends after a fatal error: into the file at once.
            if (type == QtFatalMsg && state.file != nullptr) {
                state.file->write(entry);
            }
            if (state.log != nullptr) {
                Log* log = state.log;
                QMetaObject::invokeMethod(
                    log, [log, entry] { log->add_entry(entry); }, Qt::QueuedConnection);
            } else if (state.waiting.size() < waiting_limit) {
                state.waiting.push_back(entry);
            }
        }
        taking_in = false;
    }
    if (const QtMessageHandler previous = state.previous.load(); previous != nullptr) {
        previous(type, context, message);
    }
}

/// Bytes as the log gives them, such as "16.0 GiB".
QString bytes_text(std::uint64_t bytes) {
    return QLocale::c().formattedDataSize(static_cast<qint64>(bytes), 1);
}

} // namespace

// --- Privacy ----------------------------------------------------------------------------------

LogPrivacy::LogPrivacy(const QString& home, const QString& user, const QString& host) {
    // A word: no letter, digit or underscore of any script before or after it.
    const QRegularExpression::PatternOptions unicode =
        QRegularExpression::UseUnicodePropertiesOption;
    QString folder = QDir::cleanPath(home);
    if (folder.size() > 1 && folder != QStringLiteral("/") && !folder.endsWith(QLatin1Char(':'))) {
        QStringList forms{folder};
        if (const QString native = QDir::toNativeSeparators(folder); native != folder) {
            forms << native;
        }
        QRegularExpression::PatternOptions options = unicode;
        if (paths_ignore_case) {
            options |= QRegularExpression::CaseInsensitiveOption;
        }
        for (const QString& form : forms) {
            // The folder itself, not one whose name only starts like it ("/home/ann2").
            replacements_.emplace_back(
                QRegularExpression(QRegularExpression::escape(form) + QStringLiteral("(?![\\w.-])"),
                                   options),
                QStringLiteral("~"));
        }
    }
    if (user.size() >= 3) {
        replacements_.emplace_back(QRegularExpression(QStringLiteral("(?<!\\w)") +
                                                          QRegularExpression::escape(user) +
                                                          QStringLiteral("(?!\\w)"),
                                                      unicode),
                                   QStringLiteral("<user>"));
    }
    if (!host.isEmpty() && host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) != 0) {
        replacements_.emplace_back(
            QRegularExpression(QStringLiteral("(?<![\\w-])") + QRegularExpression::escape(host) +
                                   QStringLiteral("(?![\\w-])"),
                               unicode | QRegularExpression::CaseInsensitiveOption),
            QStringLiteral("<host>"));
    }
}

LogPrivacy LogPrivacy::of_session() {
    QString user = qEnvironmentVariable("USER");
    if (user.isEmpty()) {
        user = qEnvironmentVariable("USERNAME");
    }
    if (user.isEmpty()) {
        user = QDir(QDir::homePath()).dirName();
    }
    return LogPrivacy(QDir::homePath(), user, QSysInfo::machineHostName());
}

QString LogPrivacy::shareable(const QString& text) const {
    QString result = mask_log_credentials(text);
    for (const auto& [pattern, replacement] : replacements_) {
        result.replace(pattern, replacement);
    }
    return result;
}

// --- Lines ------------------------------------------------------------------------------------

QString level_name(LogLevel level) {
    switch (level) {
    case LogLevel::info:
        return Texts::tr("info");
    case LogLevel::warning:
        return Texts::tr("warning");
    case LogLevel::error:
        return Texts::tr("error");
    }
    return {};
}

QString program_log_line(const LogEntry& entry, const LogPrivacy& privacy) {
    qsizetype level_width = 0;
    for (const LogLevel level : {LogLevel::info, LogLevel::warning, LogLevel::error}) {
        level_width = std::max(level_width, level_name(level).size());
    }
    const QString head = entry.time.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) +
                         QStringLiteral("  ") + level_name(entry.level).leftJustified(level_width) +
                         QStringLiteral("  ");
    QStringList lines = privacy.shareable(entry.text).split(QLatin1Char('\n'));
    const QString indent(head.size(), QLatin1Char(' '));
    for (qsizetype i = 1; i < lines.size(); ++i) {
        lines[i].prepend(indent);
    }
    return head + lines.join(QLatin1Char('\n'));
}

QString dropped_line(std::size_t count) {
    return QCoreApplication::translate("starbench::app::ProgramLog",
                                       "(%n earlier line(s) dropped: the log keeps the last %1.)",
                                       nullptr, static_cast<int>(count))
        .arg(Log::capacity);
}

// --- Facts about the start ----------------------------------------------------------------------

std::vector<QString> start_facts(const RunInformation& run) {
    std::vector<QString> facts;
    // Omit the same local paths as Copy in the About window, before the log stores them.
    for (const InformationLine& line : system_information(run)) {
        if (!line.path) {
            facts.push_back(line.label + QStringLiteral(": ") + line.value);
        }
    }
    // What the Device menu knows of each device beyond its name and driver.
    if (run.devices != nullptr) {
        for (const GpuDeviceInfo& device : run.devices->devices().devices) {
            facts.push_back(
                Texts::tr("GPU device %1 has %2 of its own memory and buffers of up to %3; %4.")
                    .arg(device.index)
                    .arg(bytes_text(device.device_local_memory), bytes_text(device.max_buffer_size),
                         device.float64 ? Texts::tr("it computes in 64-bit floating point")
                                        : Texts::tr("no 64-bit floating point")));
        }
    }
    // The optional parts of the build.
    QStringList formats;
    for (const FileFormat format :
         {FileFormat::fits, FileFormat::xisf, FileFormat::tiff, FileFormat::raw}) {
        QString name = format_text(format);
        if (!format_readable(format)) {
            name = Texts::tr("%1 not in this build").arg(name);
        } else if (format == FileFormat::xisf) {
            QStringList codecs;
            for (const std::string_view codec : xisf_compressions()) {
                codecs << to_qstring(codec);
            }
            name = codecs.isEmpty() ? Texts::tr("%1 without compression").arg(name)
                                    : Texts::tr("%1 with compression %2")
                                          .arg(name, codecs.join(QStringLiteral(", ")));
        }
        formats << name;
    }
    facts.push_back(Texts::tr("File formats: %1").arg(formats.join(QStringLiteral("; "))));
    // The external tools found, by name and version: not where they are.
    QStringList tools;
    for (const ExternalToolDescription& tool : external_tools()) {
        try {
            const ExternalToolStatus status = external_tool_status(tool.identifier);
            if (!status.found) {
                continue;
            }
            tools << (status.version
                          ? QStringLiteral("%1 %2").arg(to_qstring(tool.name),
                                                        to_qstring(*status.version))
                          : Texts::tr("%1 (version not asked yet)").arg(to_qstring(tool.name)));
        } catch (const std::exception&) {
            // A tool that cannot be looked for counts as not found.
        }
    }
    facts.push_back(
        tools.isEmpty()
            ? Texts::tr("External tools found: none")
            : Texts::tr("External tools found: %1").arg(tools.join(QStringLiteral(", "))));
    return facts;
}

void log_start_facts(Log& log, const RunInformation& run) {
    for (const QString& fact : start_facts(run)) {
        log.add_detail(LogLevel::info, fact);
    }
}

void log_gpu_memory(const std::string& sample) {
    QString text = Texts::tr("GPU memory: %1").arg(QString::fromStdString(sample));
#ifdef Q_OS_WIN
    // A driver compiling a shader may consume process memory before any image buffers exist.
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), counters.cb)) {
        text += QStringLiteral(" PrivateUsage=%1 WorkingSetSize=%2 PeakWorkingSetSize=%3")
                    .arg(bytes_text(counters.PrivateUsage), bytes_text(counters.WorkingSetSize),
                         bytes_text(counters.PeakWorkingSetSize));
    }
#endif
    LogEntry entry{QDateTime::currentDateTime(), LogLevel::info, text, true};
    // A Qt warning during the write must not try to take the capture mutex again.
    const QScopedValueRollback<bool> guard(taking_in, true);
    Capture& state = capture_state();
    const std::lock_guard lock(state.mutex);
    if (state.file) {
        state.file->write(entry);
        entry.written = true;
    }
    if (Log* log = state.log) {
        QMetaObject::invokeMethod(
            log, [log, entry] { log->add_entry(entry); }, Qt::QueuedConnection);
    }
}

// --- Capture of Qt's messages -------------------------------------------------------------------

void capture_qt_messages() {
    Capture& state = capture_state();
    const std::lock_guard lock(state.mutex);
    if (!state.installed) {
        state.previous = qInstallMessageHandler(take_message);
        state.installed = true;
    }
}

void release_qt_messages() {
    Capture& state = capture_state();
    const std::lock_guard lock(state.mutex);
    if (state.installed) {
        qInstallMessageHandler(state.previous.load());
        state.installed = false;
    }
}

QtMessageTarget::QtMessageTarget(Log& log) {
    Capture& state = capture_state();
    std::vector<LogEntry> waiting;
    {
        const std::lock_guard lock(state.mutex);
        state.log = &log;
        waiting.swap(state.waiting);
    }
    // Outside the lock: what the log does with them may itself give messages.
    for (LogEntry& entry : waiting) {
        log.add_entry(std::move(entry));
    }
}

QtMessageTarget::~QtMessageTarget() {
    Capture& state = capture_state();
    const std::lock_guard lock(state.mutex);
    state.log = nullptr;
}

// --- The file ---------------------------------------------------------------------------------

QString ProgramLogFile::standard_folder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(QStringLiteral("logs"));
}

QString ProgramLogFile::file_name(int place) {
    return place == 0 ? QStringLiteral("starbench.log")
                      : QStringLiteral("starbench.%1.log").arg(place);
}

ProgramLogFile::ProgramLogFile(Log& log, QString folder, QObject* parent)
    : QObject(parent), folder_(QDir::cleanPath(folder)), privacy_(LogPrivacy::of_session()) {
    bool started = false;
    {
        const std::lock_guard lock(mutex_);
        started = start_file(false);
    }
    if (!started) {
        return;
    }
    if (log.dropped() > 0) {
        const std::lock_guard lock(mutex_);
        write_line(dropped_line(log.dropped()));
    }
    for (const LogEntry& entry : log.entries()) {
        write(entry);
    }
    connect(&log, &Log::added, this, [this](const LogEntry& entry) {
        if (!entry.written) {
            write(entry);
        }
    });
    Capture& state = capture_state();
    const std::lock_guard lock(state.mutex);
    state.file = this;
}

ProgramLogFile::~ProgramLogFile() {
    Capture& state = capture_state();
    const std::lock_guard lock(state.mutex);
    if (state.file == this) {
        state.file = nullptr;
    }
}

bool ProgramLogFile::is_open() const {
    const std::lock_guard lock(mutex_);
    return file_.isOpen();
}

QString ProgramLogFile::problem() const {
    const std::lock_guard lock(mutex_);
    return problem_;
}

QString ProgramLogFile::path() const { return QDir(folder_).filePath(file_name(0)); }

QString ProgramLogFile::current_folder() {
    Capture& state = capture_state();
    const std::lock_guard lock(state.mutex);
    return state.file != nullptr ? state.file->folder_ : QString();
}

void ProgramLogFile::write(const LogEntry& entry) {
    const std::lock_guard lock(mutex_);
    write_line(program_log_line(entry, privacy_));
}

bool ProgramLogFile::start_file(bool continued) {
    if (file_.isOpen()) {
        file_.close();
    }
    QDir folder(folder_);
    if (!QDir().mkpath(folder_)) {
        problem_ = tr("The program log is not written to a file: the folder %1 cannot be made.")
                       .arg(QDir::toNativeSeparators(folder_));
        return false;
    }
    // The files before move one place on; the oldest goes.
    folder.remove(file_name(kept_files - 1));
    for (int place = kept_files - 2; place >= 0; --place) {
        if (folder.exists(file_name(place))) {
            folder.rename(file_name(place), file_name(place + 1));
        }
    }
    file_.setFileName(folder.filePath(file_name(0)));
    // Where another run still holds the newest file (Windows lets no one move it), this run
    // goes on at its end.
    const bool held = file_.exists();
    if (held && continued) {
        problem_ = tr("The program log stopped being written to a file at %1: the file is "
                      "full and cannot be moved on.")
                       .arg(QDir::toNativeSeparators(file_.fileName()));
        return false;
    }
    const auto mode =
        QIODevice::WriteOnly | QIODevice::Text | (held ? QIODevice::Append : QIODevice::Truncate);
    if (!file_.open(mode, QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        problem_ = tr("The program log is not written to a file: %1 cannot be written: %2")
                       .arg(QDir::toNativeSeparators(file_.fileName()), file_.errorString());
        return false;
    }
    problem_.clear();
    if (continued) {
        write_line(tr("(The log of this run goes on from %1.)").arg(file_name(1)));
    }
    return true;
}

void ProgramLogFile::write_line(const QString& line) {
    if (!file_.isOpen()) {
        return;
    }
    const QByteArray bytes = (line + QLatin1Char('\n')).toUtf8();
    if (file_.size() + bytes.size() > file_size_limit && file_.size() > 0) {
        if (!start_file(true)) {
            return;
        }
    }
    file_.write(bytes);
    // On disk at once, so that the file holds everything up to a crash.
    file_.flush();
}

} // namespace starbench::app
