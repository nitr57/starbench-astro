// SPDX-License-Identifier: GPL-3.0-or-later

// The program log (program_log.h) and its window (program_log_window.h): what the text says of
// the user, the form of its lines, its bound, the details the console leaves out, Qt's messages
// from any thread, the facts about the start, the files of the runs with their bound and their
// turns, and the window: Help › Show Program Log opens it as a tool window, it filters, searches,
// follows new lines at its end, copies, saves and clears, and keeps its size as the text grows.

#include "about_dialog.h"
#include "app_test_support.h"
#include "compute_devices.h"
#include "file_io.h"
#include "log.h"
#include "main_window.h"
#include "program_log.h"
#include "program_log_window.h"
#include "small_widgets.h"

#include <starbench/external_tools.h>
#include <starbench/image_io.h>
#include <starbench/version.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontInfo>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QThreadPool>
#include <QUrl>

#include <filesystem>
#include <thread>

using namespace starbench::app;
using starbench::app::test::TestSettings;
using starbench::app::test::wait_until;

namespace {

QString read_file(const QString& path) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return QString::fromUtf8(file.readAll());
}

/// An empty folder of the test's own in the test output directory.
QString fresh_folder(const char* name) {
    const std::filesystem::path folder = std::filesystem::path(STARBENCH_TEST_OUTPUT_DIR) / name;
    std::filesystem::remove_all(folder);
    return QString::fromStdString(folder.string());
}

LogEntry entry(LogLevel level, const QString& text) {
    return LogEntry{QDateTime(QDate(2026, 12, 10), QTime(14, 3, 22)), level, text, false};
}

} // namespace

TEST_CASE("program log: the text names no home folder, user or computer", "[app][program_log]") {
    const LogPrivacy privacy(QStringLiteral("/home/ann"), QStringLiteral("ann"),
                             QStringLiteral("stargazer"));
    const auto shared = [&privacy](const char* text) {
        return privacy.shareable(QString::fromUtf8(text));
    };
    // The home folder at the start of a path, not a folder that only starts like it.
    CHECK(shared("Opened /home/ann/Astro/M31.fits (FITS).") ==
          QStringLiteral("Opened ~/Astro/M31.fits (FITS)."));
    CHECK(shared("in '/home/ann'.") == QStringLiteral("in '~'."));
    CHECK(shared("/home/anna/M42.xisf") == QStringLiteral("/home/anna/M42.xisf"));
    // The user's name as a word of its own, also outside the home folder.
    CHECK(shared("/media/ann/Disk/M42.xisf") == QStringLiteral("/media/<user>/Disk/M42.xisf"));
    CHECK(shared("runtime-ann") == QStringLiteral("runtime-<user>"));
    CHECK(shared("Joanna and Annabel") == QStringLiteral("Joanna and Annabel"));
    // The computer's name as a word of its own, whatever the case.
    CHECK(shared("Stargazer.local refused") == QStringLiteral("<host>.local refused"));
    CHECK(shared("stargazers") == QStringLiteral("stargazers"));
    // A short user name is left: it would take letters out of other words.
    CHECK(LogPrivacy(QString(), QStringLiteral("al"), QString())
              .shareable(QStringLiteral("al also")) == QStringLiteral("al also"));
    // Without a home folder, paths are left alone.
    CHECK(LogPrivacy().shareable(QStringLiteral("/home/ann")) == QStringLiteral("/home/ann"));

    // The session's own home folder.
    const QString home = QDir::homePath();
    CHECK(LogPrivacy::of_session().shareable(home + QStringLiteral("/Pictures/M31.fits")) ==
          QStringLiteral("~/Pictures/M31.fits"));
    CHECK(LogPrivacy::of_session()
              .shareable(QDir::toNativeSeparators(home + QStringLiteral("/M31.fits")))
              .startsWith(QLatin1Char('~')));
}

TEST_CASE("program log: common credentials are masked without dropping the error",
          "[app][program_log]") {
    const LogPrivacy privacy(QString(), QStringLiteral("sample"), QString());
    const auto shared = [&privacy](const char* text) {
        return privacy.shareable(QString::fromUtf8(text));
    };
    CHECK(shared("Authorization: Bearer sample.abc-123==\nHTTP 403") ==
          QStringLiteral("Authorization: Bearer <redacted>\nHTTP 403"));
    CHECK(shared(R"({"Authorization": "bearer test-only"})") ==
          QStringLiteral(R"({"Authorization": "bearer <redacted>"})"));
    CHECK(shared("Authorization: Basic YWJj") == QStringLiteral("Authorization: Basic <redacted>"));
    QUrl url(QStringLiteral("https://example.invalid/?access_token=example&limit=2&API-Key=test"));
    url.setUserName(QStringLiteral("sample"));
    url.setPassword(QStringLiteral("dummy"));
    CHECK(privacy.shareable(url.toString()) ==
          QStringLiteral("https://<redacted>@example.invalid/?access_token=<redacted>"
                         "&limit=2&API-Key=<redacted>"));
    CHECK(shared("password='two words' token=example") ==
          QStringLiteral("password=<redacted> token=<redacted>"));
    CHECK(shared("password=\"an unfinished value\nnext line") ==
          QStringLiteral("password=<redacted>\nnext line"));
    CHECK(shared(R"({"api_key":"a\"b"})") == QStringLiteral(R"({"api_key":<redacted>})"));
    CHECK(shared("Syntax error: unexpected token at line 2. FITS key=OBJECT") ==
          QStringLiteral("Syntax error: unexpected token at line 2. FITS key=OBJECT"));
}

TEST_CASE("program log: a line has the date, the time and the severity", "[app][program_log]") {
    const LogPrivacy privacy(QStringLiteral("/home/ann"), QStringLiteral("ann"), QString());
    const QString info =
        program_log_line(entry(LogLevel::info, QStringLiteral("Opened M31.")), privacy);
    CHECK(info == QStringLiteral("2026-12-10 14:03:22  info     Opened M31."));
    CHECK(program_log_line(entry(LogLevel::warning, QStringLiteral("Slow.")), privacy) ==
          QStringLiteral("2026-12-10 14:03:22  warning  Slow."));
    CHECK(program_log_line(entry(LogLevel::error, QStringLiteral("Failed.")), privacy) ==
          QStringLiteral("2026-12-10 14:03:22  error    Failed."));
    // Further lines of a message start under its first; paths are shareable.
    const QString two = program_log_line(
        entry(LogLevel::error, QStringLiteral("Failed:\n/home/ann/M31.fits")), privacy);
    CHECK(two == QStringLiteral("2026-12-10 14:03:22  error    Failed:\n") +
                     QString(30, QLatin1Char(' ')) + QStringLiteral("~/M31.fits"));
}

TEST_CASE("program log: the log keeps its last entries and says how many went",
          "[app][program_log]") {
    Log log;
    QSignalSpy trimmed(&log, &Log::trimmed);
    for (std::size_t i = 0; i < Log::capacity; ++i) {
        log.info(QStringLiteral("line %1").arg(i));
    }
    CHECK(log.entries().size() == Log::capacity);
    CHECK(log.dropped() == 0);
    CHECK(trimmed.isEmpty());
    log.warning(QStringLiteral("one more"));
    CHECK(log.entries().size() == Log::capacity - Log::capacity / 10 + 1);
    CHECK(log.dropped() == Log::capacity / 10);
    CHECK(trimmed.size() == 1);
    CHECK(log.entries().front().text == QStringLiteral("line %1").arg(Log::capacity / 10));
    CHECK(log.entries().back().text == QStringLiteral("one more"));
    const QString text = program_log_text(log, LogPrivacy(), [](const LogEntry&) { return true; });
    CHECK(text.startsWith(dropped_line(Log::capacity / 10) + QLatin1Char('\n')));
    CHECK(dropped_line(1000).contains(QStringLiteral("1000")));
    CHECK(dropped_line(1000).contains(QString::number(Log::capacity)));

    log.clear();
    CHECK(log.entries().empty());
    CHECK(log.dropped() == 0);
    CHECK(trimmed.size() == 2);
}

TEST_CASE("program log: the console leaves the details out", "[app][program_log]") {
    Log log;
    ConsolePanel console(log);
    log.info(QStringLiteral("Opened M31."));
    log.add_detail(LogLevel::info, QStringLiteral("Qt: 6.x"));
    log.add_detail(LogLevel::error, QStringLiteral("Qt: a fault"));
    CHECK(console.text().contains(QStringLiteral("Opened M31.")));
    CHECK_FALSE(console.text().contains(QStringLiteral("Qt:")));
    CHECK(log.entries().size() == 3);
    CHECK(log.entries().back().detail);
    log.warning(QStringLiteral("HTTP 403: Bearer synthetic-only"));
    CHECK_FALSE(console.text().contains(QStringLiteral("synthetic-only")));
    CHECK(log.entries().back().text == QStringLiteral("HTTP 403: Bearer <redacted>"));
}

TEST_CASE("program log: Qt's warnings and errors arrive from every thread", "[app][program_log]") {
    Log log;
    capture_qt_messages();
    // Before a log takes them, they wait.
    qWarning("program log test: before the target");
    {
        const QtMessageTarget target(log);
        const auto found = [&log](const QString& text) -> const LogEntry* {
            for (const LogEntry& logged : log.entries()) {
                if (logged.text.contains(text)) {
                    return &logged;
                }
            }
            return nullptr;
        };
        const LogEntry* waited = found(QStringLiteral("program log test: before the target"));
        REQUIRE(waited != nullptr);
        CHECK(waited->level == LogLevel::warning);
        CHECK(waited->detail);
        CHECK(waited->text.startsWith(QStringLiteral("Qt: ")));

        std::thread other([] { qCritical("program log test: from another thread"); });
        other.join();
        REQUIRE(wait_until([&] {
            return found(QStringLiteral("program log test: from another thread")) != nullptr;
        }));
        CHECK(found(QStringLiteral("from another thread"))->level == LogLevel::error);
        // Notes and debugging output are not warnings.
        qInfo("program log test: a note");
        QApplication::processEvents();
        CHECK(found(QStringLiteral("program log test: a note")) == nullptr);
        // A long message is cut.
        qWarning("%s", QString(qt_message_limit + 50, QLatin1Char('x')).toUtf8().constData());
        REQUIRE(wait_until([&] { return found(QStringLiteral("xxxxxxxx")) != nullptr; }));
        CHECK(found(QStringLiteral("xxxxxxxx"))->text.size() < qt_message_limit + 40);
    }
    release_qt_messages();
    // Without the capture nothing more arrives.
    const std::size_t count = log.entries().size();
    qWarning("program log test: after the release");
    QApplication::processEvents();
    CHECK(log.entries().size() == count);
}

TEST_CASE("program log: GPU memory reaches disk before the GUI handles it, once",
          "[app][program_log]") {
    Log log;
    const QtMessageTarget target(log);
    const ProgramLogFile file(log, fresh_folder("gpu_memory_log"));
    REQUIRE(file.is_open());
    std::thread worker([] { log_gpu_memory("SCNR #42 dispatch buffers=14 MiB"); });
    worker.join();
    const QString marker = QStringLiteral("SCNR #42 dispatch buffers=14 MiB");
    // No event processing yet: the worker could be stuck in the next driver call.
    CHECK(read_file(file.path()).count(marker) == 1);
    QCoreApplication::sendPostedEvents(&log, QEvent::MetaCall);
    REQUIRE_FALSE(log.entries().empty());
    CHECK(log.entries().back().detail);
    CHECK(log.entries().back().level == LogLevel::info);
    CHECK(log.entries().back().text.contains(marker));
    CHECK(read_file(file.path()).count(marker) == 1);
}

TEST_CASE("program log: the facts about the start", "[app][program_log]") {
    const ComputeDevices devices;
    RunInformation run;
    run.devices = &devices;
    run.pool_threads = 4;
    run.settings_file = QDir::homePath() + QStringLiteral("/.config/Starbench/Starbench.conf");
    run.catalogue_cache = QDir::homePath() + QStringLiteral("/.cache/Starbench/catalogue");
    run.history_folder = QStringLiteral("/private-storage/history");
    run.local_catalogue = QStringLiteral("/private-storage/stars");
    run.process_icons_file = QStringLiteral("/private-storage/icons");
    // A tool found by its path is named with its version, never with its path.
    starbench::set_external_tool_path("graxpert", STARBENCH_FAKE_TOOL_PATH);
    Log log;
    log_start_facts(log, run);
    starbench::set_external_tool_path("graxpert", {});

    QString text;
    for (const LogEntry& fact : log.entries()) {
        CHECK(fact.detail);
        CHECK(fact.level == LogLevel::info);
        text += fact.text + QLatin1Char('\n');
    }
    INFO(text.toStdString());
    CHECK(text.contains(QStringLiteral("Starbench: ") + to_qstring(starbench::version())));
    CHECK(text.contains(QString::fromLatin1(qVersion())));
    CHECK(text.contains(QStringLiteral("Build: ")));
    CHECK(text.contains(QStringLiteral("In use: ") + devices.current().name));
    for (const starbench::GpuDeviceInfo& device : devices.devices().devices) {
        CHECK(text.contains(QStringLiteral("GPU device %1 has ").arg(device.index)));
    }
    CHECK(text.contains(QStringLiteral("File formats: FITS; XISF")));
    if (starbench::format_available(starbench::FileFormat::xisf)) {
        CHECK(text.contains(QStringLiteral("XISF with compression zlib, lz4")));
    }
    CHECK(text.contains(QStringLiteral("External tools found: GraXpert")));
    CHECK_FALSE(text.contains(QString::fromUtf8(STARBENCH_FAKE_TOOL_PATH)));
    // No path from About reaches even the in-memory start messages.
    CHECK_FALSE(text.contains(run.settings_file));
    CHECK_FALSE(text.contains(run.catalogue_cache));
    CHECK_FALSE(text.contains(QStringLiteral("private-storage")));
}

TEST_CASE("program log: each run writes a file; a few are kept, each of bounded size",
          "[app][program_log]") {
    const QString folder = fresh_folder("program-log-files");
    const QDir dir(folder);
    CHECK(ProgramLogFile::current_folder().isEmpty());
    CHECK(ProgramLogFile::standard_folder().endsWith(QStringLiteral("/logs")));
    {
        Log log;
        log.info(QStringLiteral("before the file: run 0"));
        const ProgramLogFile file(log, folder);
        REQUIRE(file.is_open());
        CHECK(file.problem().isEmpty());
        CHECK(QDir::cleanPath(ProgramLogFile::current_folder()) == QDir::cleanPath(folder));
#ifdef Q_OS_UNIX
        CHECK_FALSE(QFile::permissions(file.path()) &
                    (QFileDevice::ReadGroup | QFileDevice::ReadOther));
#endif
        log.warning(QStringLiteral("after: %1/M31.fits").arg(QDir::homePath()));
        log.error(QStringLiteral("Authorization: Bearer test-only"));
        // On disk at once.
        const QString written = read_file(file.path());
        CHECK(written.contains(QStringLiteral("info     before the file: run 0")));
        CHECK(written.contains(QStringLiteral("warning  after: ~/M31.fits")));
        CHECK_FALSE(written.contains(QStringLiteral("test-only")));
        CHECK(written.contains(QStringLiteral("Bearer <redacted>")));
        CHECK_FALSE(written.contains(QDir::homePath() + QLatin1Char('/')));
    }
    CHECK(ProgramLogFile::current_folder().isEmpty());
    // The runs after it: the files move on, and only the last few stay.
    for (int run = 1; run <= ProgramLogFile::kept_files + 1; ++run) {
        Log log;
        log.info(QStringLiteral("run %1").arg(run));
        const ProgramLogFile file(log, folder);
        REQUIRE(file.is_open());
    }
    const QStringList files = dir.entryList(QDir::Files, QDir::Name);
    CHECK(files.size() == ProgramLogFile::kept_files);
    for (int place = 0; place < ProgramLogFile::kept_files; ++place) {
        const QString path = dir.filePath(ProgramLogFile::file_name(place));
        INFO(path.toStdString());
        CHECK(read_file(path).contains(
            QStringLiteral("run %1").arg(ProgramLogFile::kept_files + 1 - place)));
    }

    // A long run goes on in a new file when its file is full.
    {
        Log log;
        ProgramLogFile file(log, folder);
        const QString long_text(1000, QLatin1Char('y'));
        const qint64 lines = ProgramLogFile::file_size_limit / 1000 + 10;
        for (qint64 i = 0; i < lines; ++i) {
            file.write(entry(LogLevel::info, long_text));
        }
        REQUIRE(file.is_open());
        CHECK(QFileInfo(dir.filePath(ProgramLogFile::file_name(1))).size() <=
              ProgramLogFile::file_size_limit);
        const QString newest = read_file(file.path());
        CHECK(newest.startsWith(QStringLiteral("(The log of this run goes on from ")));
        CHECK(newest.contains(long_text));
    }
    CHECK(dir.entryList(QDir::Files).size() == ProgramLogFile::kept_files);
    for (const QString& name : dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot)) {
        INFO(name.toStdString());
        CHECK(QRegularExpression(QStringLiteral("^starbench(\\.\\d)?\\.log$"))
                  .match(name)
                  .hasMatch());
    }
}

TEST_CASE("program log window: Help › Show Program Log, filters, follows, copies, saves, clears",
          "[app][program_log][main_window]") {
    QThreadPool pool;
    TestSettings settings(QStringLiteral("program-log-window"));
    MainWindow window(pool, settings.settings);
    window.set_confirm_discard(false);
    window.resize(1366, 768);
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));

    auto* action = window.help_menu()->findChild<QAction*>(QStringLiteral("show_program_log"));
    if (action == nullptr) {
        for (QAction* candidate : window.help_menu()->actions()) {
            if (candidate->objectName() == QStringLiteral("show_program_log")) {
                action = candidate;
            }
        }
    }
    REQUIRE(action != nullptr);
    action->trigger();
    auto* log_window = window.findChild<ProgramLogWindow*>();
    if (log_window == nullptr) {
        for (QWidget* top : QApplication::topLevelWidgets()) {
            if (auto* found = top->findChild<ProgramLogWindow*>()) {
                log_window = found;
            }
        }
    }
    REQUIRE(log_window != nullptr);
    // A tool window like Preprocessing; opened again, the same one.
    CHECK(window.floating_window_of(log_window) != nullptr);
    CHECK(window.open_program_log() == log_window);
    CHECK(log_window->text().isReadOnly());
    CHECK((log_window->text().font().fixedPitch() ||
           QFontInfo(log_window->text().font()).fixedPitch()));
    // No file is written by the tests, so there is no folder to open.
    CHECK(log_window->open_folder_button() == nullptr);

    Log& log = window.log();
    log.info(QStringLiteral("An info line."));
    log.warning(QStringLiteral("A warning line."));
    log.error(QStringLiteral("An error line."));
    log.add_detail(LogLevel::info, QStringLiteral("A detail line."));
    QString shown = log_window->text().toPlainText();
    CHECK(shown.contains(QStringLiteral("An info line.")));
    CHECK(shown.contains(QStringLiteral("A detail line.")));
    CHECK(shown.contains(QStringLiteral("  error    An error line.")));

    log_window->set_shown(ProgramLogWindow::Shown::warnings_and_errors);
    shown = log_window->text().toPlainText();
    CHECK_FALSE(shown.contains(QStringLiteral("An info line.")));
    CHECK(shown.contains(QStringLiteral("A warning line.")));
    CHECK(shown.contains(QStringLiteral("An error line.")));
    log_window->set_shown(ProgramLogWindow::Shown::errors);
    shown = log_window->text().toPlainText();
    CHECK_FALSE(shown.contains(QStringLiteral("A warning line.")));
    CHECK(shown.contains(QStringLiteral("An error line.")));
    log_window->set_shown(ProgramLogWindow::Shown::all);
    log_window->set_search(QStringLiteral("WARNING LINE"));
    CHECK(log_window->text().toPlainText().trimmed().endsWith(QStringLiteral("A warning line.")));
    CHECK(log_window->text().document()->blockCount() == 1);
    log_window->set_search(QString());

    // At the end it follows new lines; scrolled up it stays; its size does not follow the text.
    const QSize size = log_window->window()->size();
    for (int i = 0; i < 300; ++i) {
        log.info(QStringLiteral("Filler %1 ").arg(i).repeated(4));
    }
    QApplication::processEvents();
    QScrollBar* bar = log_window->text().verticalScrollBar();
    REQUIRE(bar->maximum() > 0);
    CHECK(bar->value() == bar->maximum());
    bar->setValue(0);
    log.info(QStringLiteral("One more line."));
    CHECK(bar->value() == 0);
    bar->setValue(bar->maximum());
    log.info(QStringLiteral("And another."));
    CHECK(bar->value() == bar->maximum());
    QApplication::processEvents();
    CHECK(log_window->window()->size() == size);

    // Copy and Save As take the lines shown.
    log_window->set_shown(ProgramLogWindow::Shown::errors);
    log.error(QStringLiteral("Access denied: api_key=synthetic-secret"));
    QGuiApplication::clipboard()->clear();
    log_window->copy();
    CHECK(QGuiApplication::clipboard()->text() == log_window->shown_text());
    CHECK_FALSE(log_window->shown_text().contains(QStringLiteral("synthetic-secret")));
    CHECK(log_window->shown_text().contains(QStringLiteral("api_key=<redacted>")));
    CHECK(log_window->shown_text().contains(QStringLiteral("An error line.")));
    CHECK_FALSE(log_window->shown_text().contains(QStringLiteral("A warning line.")));
    CHECK_FALSE(log_window->message().toolTip().isEmpty());
    log_window->set_shown(ProgramLogWindow::Shown::all);
    const QString saved = fresh_folder("program-log-save");
    REQUIRE(QDir().mkpath(saved));
    const QString path = QDir(saved).filePath(QStringLiteral("log ä.txt"));
    log.info(QStringLiteral("Grüße aus dem Log."));
    REQUIRE(log_window->save_to(path));
    CHECK(read_file(path) == log_window->shown_text());
    CHECK(read_file(path).contains(QStringLiteral("Grüße aus dem Log.")));
    CHECK_FALSE(log_window->save_to(QDir(saved).filePath(QStringLiteral("no/such/folder.txt"))));
    CHECK(log_window->message().toolTip().startsWith(QStringLiteral("Not saved")));

    // Clear empties the log; the console keeps what it shows.
    auto* console = window.findChild<ConsolePanel*>();
    REQUIRE(console != nullptr);
    const QString console_text = console->text();
    CHECK(console_text.contains(QStringLiteral("An error line.")));
    CHECK_FALSE(console_text.contains(QStringLiteral("A detail line.")));
    log_window->clear();
    CHECK(log.entries().empty());
    CHECK(log_window->text().toPlainText().isEmpty());
    CHECK(console->text() == console_text);
    log.info(QStringLiteral("After the clear."));
    CHECK(log_window->text().toPlainText().contains(QStringLiteral("After the clear.")));
}
