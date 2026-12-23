// SPDX-License-Identifier: GPL-3.0-or-later

// The graphical program of Starbench.

#include "command_line.h"
#include "compute_devices.h"
#include "external_tool_settings.h"
#include "language.h"
#include "main_window.h"
#include "mcp_server.h"
#include "process_icon_workspace.h"
#include "program_font.h"
#include "program_log.h"
#include "settings.h"
#include "start_picture.h"
#include "style.h"
#include "update_checker.h"

#include <starbench/external_tool_licences.h>
#include <starbench/memory_allocator.h>

#include <QApplication>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QStringList>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTranslator>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>

namespace {

void print(std::FILE* stream, const QString& text) {
    const QByteArray bytes = text.toLocal8Bit();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
    std::fflush(stream);
}

/// --self-test: shows that the Qt libraries, the platform plugin and the style load and that the
/// main window can be created and drawn, as a check of an installation or a package. Settings
/// and history live in a temporary folder that is removed afterwards, and the process icons are
/// not loaded, so the user's own are neither read nor changed. Returns the exit code.
int self_test() {
    QTemporaryDir folder;
    if (!folder.isValid()) {
        print(stderr, QCoreApplication::translate("starbench::app::CommandLine",
                                                  "starbench: self-test failed: no temporary "
                                                  "folder: %1\n")
                          .arg(folder.errorString()));
        return EXIT_FAILURE;
    }
    QSettings store(folder.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    // No history folder for this run (as --no-history-directory): nothing is written to disk.
    starbench::app::Settings settings(
        store, folder.filePath(QStringLiteral("history")),
        std::optional<std::optional<QString>>(std::in_place, std::nullopt));
    bool drawn = false;
    {
        starbench::app::MainWindow window(*QThreadPool::globalInstance(), settings);
        window.resize(1280, 800);
        window.show();
        QCoreApplication::processEvents();
        drawn = window.isVisible() && !window.grab().isNull();
    }
    if (!drawn) {
        print(stderr, QCoreApplication::translate("starbench::app::CommandLine",
                                                  "starbench: self-test failed: the main window "
                                                  "could not be shown and drawn on the platform "
                                                  "'%1'\n")
                          .arg(QGuiApplication::platformName()));
        return EXIT_FAILURE;
    }
    print(stdout, QCoreApplication::translate("starbench::app::CommandLine",
                                              "starbench: self-test passed: Qt %1, platform "
                                              "'%2', plugins from %3\n")
                      .arg(QString::fromLatin1(qVersion()), QGuiApplication::platformName(),
                           QLibraryInfo::path(QLibraryInfo::PluginsPath)));
    // Where Qt's German translation is found, for the check of a package. Nothing if there is
    // none, since the program needs it for no more than its standard buttons. In English only,
    // as all of the self-test.
    QTranslator german;
    if (german.load(QStringLiteral("qtbase_de"),
                    QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        print(stdout,
              QStringLiteral("starbench: Qt's German translation: %1\n").arg(german.filePath()));
    }
    return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char* argv[]) {
    // Before any thread allocates: freed working memory goes back to the system rather than
    // staying with the arenas of the worker threads over a long session.
    starbench::configure_memory_allocator();
    // --help, --version and mistakes are answered before the graphical system is started, so
    // that they work where there is no display.
    QStringList raw;
    for (int i = 1; i < argc; ++i) {
        raw << QString::fromLocal8Bit(argv[i]);
    }
    const starbench::app::CommandLine early = starbench::app::parse_command_line(raw);
    if (!early.error.isEmpty()) {
        print(stderr, QStringLiteral("starbench: ") + early.error + QStringLiteral("\n\n") +
                          starbench::app::usage_text());
        return 2;
    }
    if (early.help) {
        print(stdout, starbench::app::usage_text());
        return EXIT_SUCCESS;
    }
    if (early.version) {
        print(stdout, starbench::app::version_text() + QLatin1Char('\n'));
        return EXIT_SUCCESS;
    }

    // Qt's warnings and errors go into the program log too, also those of the start; they wait
    // until the main window's log takes them.
    starbench::app::capture_qt_messages();
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Starbench"));
    QApplication::setOrganizationName(QStringLiteral("Starbench"));
    // The name of the desktop file (app/linux), by which Wayland compositors find the program's
    // icon and group its windows.
    QApplication::setDesktopFileName(QStringLiteral("org.starbench_astro.starbench"));
    starbench::app::apply_program_font(application);
    starbench::app::apply_style(application);

    // The file names again, now as the application decodes them (on Windows from the wide
    // command line).
    const starbench::app::CommandLine command_line =
        starbench::app::parse_command_line(QApplication::arguments().mid(1));

    if (command_line.self_test) {
        const int result = self_test();
        QThreadPool::globalInstance()->waitForDone();
        return result;
    }

    int result = 0;
    {
        // The user's settings file, and the history folder in the user's cache location unless
        // the settings or the command line choose another.
        QSettings store;
        // The language the user chose, before the first text of a window is made. The self-test
        // above reads none of the user's settings and stays in English.
        starbench::app::install_translations(application,
                                             starbench::app::Settings::stored_language(store));
        std::optional<std::optional<QString>> folder_of_this_run;
        if (const auto& folder = command_line.history_directory) {
            // A folder, or none at all for --no-history-directory.
            folder_of_this_run.emplace(
                *folder ? std::optional<QString>(QFileInfo(**folder).absoluteFilePath())
                        : std::nullopt);
        }
        starbench::app::Settings settings(
            store, starbench::app::Settings::standard_history_folder(), folder_of_this_run);
        // The acceptances of licence agreements of external tools, in the file the command line
        // and Python share.
        starbench::app::use_licence_acceptance_file(starbench::default_licence_acceptance_file());
        // The start picture, from here until the main window is up (start_picture.h).
        const starbench::app::StartPictureUse picture_use = starbench::app::start_picture_use(
            settings.start_picture(), starbench::app::start_picture_switched_off_by_environment(),
            !command_line.files.isEmpty(), command_line.mcp, QGuiApplication::platformName());
        std::unique_ptr<starbench::app::StartPicture> picture;
        if (picture_use.shown) {
            picture =
                std::make_unique<starbench::app::StartPicture>(starbench::app::start_screen(store));
        }
        starbench::app::StartRun start(picture.get(), picture_use.least_time);
        start.set_step_time(starbench::app::start_picture_step_time_from_environment());
        // On a GPU device if the machine has a real one, or on what the user chose last.
        starbench::GpuDeviceOptions device_options;
        device_options.memory_trace = starbench::app::log_gpu_memory;
        starbench::app::MainWindow window(*QThreadPool::globalInstance(), settings, device_options,
                                          starbench::app::DeviceAtStart::stored);
        start.step(QCoreApplication::translate("starbench::app::StartPicture",
                                               "Loading the process icons"));
        // The process icons of the last run, kept in the user's data location, where the user
        // asked for that in the settings; switching it on or off there applies at once.
        starbench::app::keep_icons_as_set(window.process_icons(), settings,
                                          starbench::app::ProcessIcons::standard_store_file());
        // The program log of this run: Qt's messages, the facts a problem report needs, and a
        // file in the user's data location, written as the log grows (program_log.h).
        const starbench::app::QtMessageTarget qt_messages(window.log());
        const starbench::app::ProgramLogFile log_file(
            window.log(), starbench::app::ProgramLogFile::standard_folder());
        starbench::app::log_start_facts(window.log(), window.run_information());
        if (!log_file.is_open()) {
            window.log().add_detail(starbench::app::LogLevel::warning, log_file.problem());
        }
        if (const QScreen* screen = QApplication::primaryScreen()) {
            const QRect available = screen->availableGeometry();
            window.resize(available.size() * 9 / 10);
        }
        // The place, size and state of the window (maximised or not) and the arrangement of its
        // panels as the last run left them, where it stored them; at the first start the size
        // above and the default arrangement stay.
        start.step(
            QCoreApplication::translate("starbench::app::StartPicture", "Restoring the windows"));
        window.restore_arrangement();
        start.before_show();
        window.show();
        start.done(window);
        if (!command_line.mcp) {
            window.update_checker().on_startup();
        } else {
            // Said on the terminal too, which is where --mcp was typed.
            starbench::app::McpServer& server = window.mcp_server();
            if (server.switch_on_for_this_run(command_line.mcp_port)) {
                print(stdout, QCoreApplication::translate("starbench::app::CommandLine",
                                                          "starbench: MCP server at %1\n")
                                  .arg(server.url()));
            } else {
                print(stderr, QCoreApplication::translate("starbench::app::CommandLine",
                                                          "starbench: the MCP server could not "
                                                          "start: %1\n")
                                  .arg(server.problem()));
            }
        }
        window.open_files(command_line.files);
        result = QApplication::exec();
    }
    // Work that is still running was cancelled when its image closed; let it end.
    QThreadPool::globalInstance()->waitForDone();
    return result;
}
