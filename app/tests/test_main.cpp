// SPDX-License-Identifier: GPL-3.0-or-later

// The tests of the graphical program run with a QApplication on the offscreen platform.

#include "app_test_support.h"
#include "external_tool_settings.h"
#include "file_dialogs.h"
#include "program_font.h"
#include "section_title.h"
#include "style.h"

#include <starbench/external_tool_licences.h>
#include <starbench/external_tools.h>

#include <catch2/catch_session.hpp>

#include <QApplication>
#include <QFont>
#include <QString>
#include <QTemporaryDir>
#include <QThreadPool>

#include <memory>
#include <string>
#include <vector>

namespace {

QtMessageHandler default_handler = nullptr;

/// Passes Qt's messages on, except the offscreen platform's notice that it cannot pass size hints
/// to a window manager, which it gives for every window and which says nothing about the tests.
void filter_messages(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (message == QStringLiteral("This plugin does not support propagateSizeHints()")) {
        return;
    }
    default_handler(type, context, message);
}

} // namespace

int main(int argc, char* argv[]) {
    // Never open a window on a real display, also when the tests are run by hand.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    // Never read or write the user's own settings, caches or data either: where the run does not
    // say where they are, they go to a folder that is removed with the run. Qt's file dialog, for
    // one, keeps its history in a file of the settings folder, whatever the program itself does.
    QTemporaryDir own_folders;
    for (const char* variable : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"}) {
        if (qEnvironmentVariableIsEmpty(variable) && own_folders.isValid()) {
            qputenv(variable, own_folders.filePath(QString::fromLatin1(variable)).toLocal8Bit());
        }
    }
    default_handler = qInstallMessageHandler(filter_messages);
    // No test finds a real external tool by itself.
    starbench::set_external_tool_discovery(false);
    QApplication application(argc, argv);
    starbench::app::apply_program_font(application);
    starbench::app::apply_style(application);
    // Folds end at once, whatever the system's animations; the tests of the transition switch
    // it on for themselves.
    starbench::app::set_fold_transitions(starbench::app::FoldTransitions::off);
    // Acceptances of licence agreements are kept in memory, never in the user's file.
    starbench::set_licence_acceptance(
        {.store = std::make_shared<starbench::MemoryLicenceAcceptanceStore>(),
         .how_to_accept = starbench::app::licence_advice()});
    // No test opens a dialog for files: a request is cancelled unless the test answers it.
    starbench::app::file_dialogs::set_hook([](const starbench::app::file_dialogs::Request&) {
        return starbench::app::file_dialogs::Answer{};
    });
    // No test hands a file to a program of the system: the tests that do answer it themselves.
    starbench::app::FileBrowserWindow::set_system_opener([](const QString&) { return false; });
    // The accent scheme the run is asked for; the settings of the tests hold it too.
    if (const auto scheme = starbench::app::test::test_accent_scheme()) {
        starbench::app::set_accent_scheme(*scheme);
    }
    // The theme likewise.
    if (const auto chosen = starbench::app::test::test_theme()) {
        starbench::app::set_theme(*chosen);
    }
#ifdef Q_OS_WIN
    // The offscreen platform on Windows hints the program's font fully with FreeType's own hinter,
    // which widens it by up to a pixel per character against the same font hinted as Linux
    // usually does. The tests measure it hinted vertically only, as on Linux, so that the tests
    // of widths check the same layout on both.
    QFont font = QApplication::font();
    font.setHintingPreference(QFont::PreferVerticalHinting);
    QApplication::setFont(font);
    // Catch2 compares the arguments with the names of the tests, which are UTF-8. On Windows argv
    // is in the system's code page, in which a name with "›" cannot be given; the arguments as
    // Qt reads them from the wide command line are passed on in UTF-8 instead.
    std::vector<std::string> arguments;
    for (const QString& argument : QCoreApplication::arguments()) {
        arguments.push_back(argument.toStdString());
    }
    std::vector<char*> pointers;
    for (std::string& argument : arguments) {
        pointers.push_back(argument.data());
    }
    const int result = Catch::Session().run(static_cast<int>(pointers.size()), pointers.data());
#else
    const int result = Catch::Session().run(argc, argv);
#endif
    QThreadPool::globalInstance()->waitForDone();
    return result;
}
