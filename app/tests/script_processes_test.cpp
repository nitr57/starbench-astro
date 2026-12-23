// SPDX-License-Identifier: GPL-3.0-or-later

// The user's scripts in the program (script_processes.h): the group "Scripts" of the tool panel,
// the menu Scripts with the files that declare no process, the dialog that asks for
// the allowance with the whole text (Cancel the default), the sample scripts that the menu adds to
// the folder, and the process window, which asks before the script runs and records the step with
// the script's version. Runs need the Python of
// the build (STARBENCH_TEST_PYTHON); without it they are skipped, unless
// STARBENCH_REQUIRE_PYTHON_TESTS=1.

#include "app_test_support.h"
#include "compute_devices.h"
#include "file_browser_window.h"
#include "file_io.h"
#include "image_session.h"
#include "log.h"
#include "process_catalogue.h"
#include "process_help.h"
#include "process_window.h"
#include "script_processes.h"
#include "small_widgets.h"
#include "test_support.h"
#include "tool_panel.h"

#include <starbench/external_tools.h>
#include <starbench/scripts.h>

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

using starbench::Process;
using starbench::app::ProcessWindow;
using starbench::app::ScriptApprovalDialog;
using starbench::app::ScriptLibrary;
using starbench::app::to_qstring;
using starbench::app::test::SessionEnvironment;
using starbench::app::test::wait_until;

namespace {

constexpr std::string_view script_text = R"(# /// script
# [tool.starbench]
# api = 1
# label = "Double"
# summary = "Doubles every sample."
#
# [[tool.starbench.parameters]]
# identifier = "factor"
# label = "Factor"
# kind = "real"
# default = 2.0
# minimum = 0.0
# maximum = 4.0
# ///

def process(image, parameters, context):
    return image * parameters["factor"]
)";

std::filesystem::path test_python() {
#ifdef STARBENCH_TEST_PYTHON
    return STARBENCH_TEST_PYTHON;
#else
    return {};
#endif
}

bool python_available() {
    const std::filesystem::path python = test_python();
    if (!python.empty() && std::filesystem::exists(python)) {
        return true;
    }
    const char* require = std::getenv("STARBENCH_REQUIRE_PYTHON_TESTS");
    if (require != nullptr && std::string(require) == "1") {
        FAIL("STARBENCH_REQUIRE_PYTHON_TESTS=1, but the build has no Python to run scripts in");
    }
    SKIP("The build has no Python to run scripts in.");
    return false;
}

/// A script folder of the test with the script double.py and a file that declares nothing,
/// allowances in a file of the test, and the Python of the build if asked for; all of it undone
/// at the end.
struct ScriptFolder {
    explicit ScriptFolder(const std::string& name, bool with_python)
        : folder(starbench::test::fresh_directory("app-scripts-" + name)) {
        starbench::test::write_file(folder / "double.py", script_text);
        starbench::test::write_file(folder / "notes.py", "print('no block')\n");
        starbench::set_script_approval_file(folder / "approvals.json");
        starbench::set_external_tool_path("python",
                                          with_python ? test_python() : std::filesystem::path());
    }
    ~ScriptFolder() {
        starbench::set_external_tool_path("python", {});
        starbench::set_script_approval_file({});
        (void)starbench::load_scripts({});
    }
    ScriptFolder(const ScriptFolder&) = delete;
    ScriptFolder& operator=(const ScriptFolder&) = delete;
    ScriptFolder(ScriptFolder&&) = delete;
    ScriptFolder& operator=(ScriptFolder&&) = delete;

    std::filesystem::path folder;
};

/// While it exists, answers every dialog that asks for a script's allowance with Allow or
/// Cancel, and keeps what it showed.
class ApprovalAnswerer {
  public:
    explicit ApprovalAnswerer(bool allow) : allow_(allow) {
        timer_.setInterval(10);
        QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (dialog == nullptr ||
                dialog->objectName() != QStringLiteral("script_approval_dialog")) {
                return;
            }
            shown_ = dialog->findChild<QPlainTextEdit*>()->toPlainText();
            ++answered_;
            dialog->done(allow_ ? QDialog::Accepted : QDialog::Rejected);
        });
        timer_.start();
    }
    void set_allow(bool allow) { allow_ = allow; }
    [[nodiscard]] int answered() const { return answered_; }
    [[nodiscard]] const QString& shown() const { return shown_; }

  private:
    QTimer timer_;
    bool allow_;
    int answered_ = 0;
    QString shown_;
};

} // namespace

TEST_CASE("scripts: the tool panel lists them in the group Scripts", "[app][scripts]") {
    const ScriptFolder scripts("panel", false);
    starbench::app::Log log;
    ScriptLibrary library(log, scripts.folder);
    const Process* double_process = starbench::find_process("script_double");
    REQUIRE(double_process != nullptr);
    const auto groups = starbench::app::catalogue_groups(starbench::app::listed_processes(), {});
    REQUIRE(!groups.empty());
    // After the external tools, before the processes no group names.
    const auto scripts_group = std::find_if(groups.begin(), groups.end(), [](const auto& group) {
        return group.title == QStringLiteral("Scripts");
    });
    REQUIRE(scripts_group != groups.end());
    REQUIRE(scripts_group->entries.size() == 1);
    CHECK(scripts_group->entries[0].process() == double_process);
    CHECK(std::prev(scripts_group)->title == QStringLiteral("External Tools"));

    // The file that declares none is reported in the log once.
    REQUIRE(log.entries().size() == 1);
    CHECK(log.entries()[0].text.contains(QStringLiteral("notes.py: declares no process")));
    library.reload();
    CHECK(log.entries().size() == 1);

    // The submenu lists the process, the file without one, and the folder's commands.
    QMenu menu;
    library.attach_menu(menu);
    QStringList texts;
    for (const QAction* action : menu.actions()) {
        texts << (action->isSeparator() ? QStringLiteral("-") : action->text());
    }
    CHECK(texts == QStringList{QStringLiteral("Double"), QStringLiteral("-"),
                               QStringLiteral("notes.py: declares no process"), QStringLiteral("-"),
                               QStringLiteral("Open Script Folder"),
                               QStringLiteral("Add Sample Scripts"),
                               QStringLiteral("Reload Scripts")});
    CHECK_FALSE(menu.actions()[2]->isEnabled());
    CHECK(menu.actions()[2]->toolTip().startsWith(QStringLiteral("notes.py: declares no process")));
    int opened = 0;
    QObject::connect(&library, &ScriptLibrary::open_requested, &library,
                     [&](const starbench::app::CatalogueEntry& entry) {
                         CHECK(entry.process() == double_process);
                         ++opened;
                     });
    menu.actions()[0]->trigger();
    CHECK(opened == 1);

    // A new script appears when the folder is loaded again, in the panel too.
    starbench::app::test::TestSettings settings(QStringLiteral("scripts-panel"));
    starbench::app::ToolPanel panel(settings.settings.store());
    CHECK(panel.group_titles().contains(QStringLiteral("Scripts")));
    starbench::test::write_file(
        scripts.folder / "triple.py",
        std::string(script_text).replace(script_text.find("Double"), 6, "Triple"));
    QObject::connect(&library, &ScriptLibrary::reloaded, &panel,
                     &starbench::app::ToolPanel::reload_processes);
    library.reload();
    CHECK(starbench::find_process("script_triple") != nullptr);
    const auto listed = panel.listed();
    CHECK(std::count_if(listed.begin(), listed.end(), [](const auto& entry) {
              return entry.process() != nullptr && !entry.process()->declaration().script.empty();
          }) == 2);
}

TEST_CASE("scripts: the dialog shows the whole script, and only Allow allows", "[app][scripts]") {
    const ScriptFolder scripts("dialog", false);
    (void)starbench::load_scripts(scripts.folder);
    const Process& process = *starbench::find_process("script_double");
    ScriptApprovalDialog dialog(process);
    CHECK(dialog.windowTitle() == QStringLiteral("Allow the Script double.py?"));
    const auto* text = dialog.findChild<QPlainTextEdit*>(QStringLiteral("script_approval_text"));
    REQUIRE(text != nullptr);
    CHECK(text->toPlainText() == to_qstring(script_text));
    CHECK(text->isReadOnly());
    const auto* allow = dialog.findChild<QPushButton*>(QStringLiteral("script_allow"));
    const auto* cancel = dialog.findChild<QPushButton*>(QStringLiteral("script_cancel"));
    REQUIRE(allow != nullptr);
    REQUIRE(cancel != nullptr);
    CHECK(cancel->isDefault());
    CHECK_FALSE(allow->isDefault());
    const auto* intro = dialog.findChild<QLabel*>(QStringLiteral("script_approval_intro"));
    REQUIRE(intro != nullptr);
    CHECK(intro->text().startsWith(
        QStringLiteral("Double is the script double.py (version %1) from ")
            .arg(to_qstring(starbench::script_source(process)->version()))));
}

TEST_CASE("scripts: the dialog shows the modules that run with the script", "[app][scripts]") {
    const ScriptFolder scripts("dialog-modules", false);
    starbench::test::write_file(scripts.folder / "double.py",
                                std::string(script_text) + "\nimport helper, tools.curves\n");
    starbench::test::write_file(scripts.folder / "helper.py", "# the helper\n");
    std::filesystem::create_directories(scripts.folder / "tools");
    starbench::test::write_file(scripts.folder / "tools" / "curves.py", "# the curves\n");
    starbench::app::Log log;
    ScriptLibrary library(log, scripts.folder);
    ScriptApprovalDialog dialog(*starbench::find_process("script_double"));
    const auto* note = dialog.findChild<QLabel*>(QStringLiteral("script_approval_modules"));
    REQUIRE(note != nullptr);
    CHECK(note->text().startsWith(QStringLiteral("It imports 2 file(s) of the script folder")));
    const auto* files = dialog.findChild<QTabWidget*>(QStringLiteral("script_approval_files"));
    REQUIRE(files != nullptr);
    REQUIRE(files->count() == 3);
    const auto shown = [&](int tab) {
        return qobject_cast<const QPlainTextEdit*>(files->widget(tab))->toPlainText();
    };
    CHECK(files->currentIndex() == 0);
    CHECK(files->tabText(0) == QStringLiteral("double.py"));
    CHECK(shown(0).startsWith(to_qstring(script_text)));
    CHECK(files->tabText(1) == QStringLiteral("helper.py"));
    CHECK(shown(1) == QStringLiteral("# the helper\n"));
    CHECK(files->tabText(2) == QDir::toNativeSeparators(QStringLiteral("tools/curves.py")));
    CHECK(shown(2) == QStringLiteral("# the curves\n"));
    CHECK(dialog.findChild<QLabel*>(QStringLiteral("script_approval_hidden")) == nullptr);

    // A module below the folder is watched: its change gives a new version of the script.
    const std::string before =
        starbench::script_source(*starbench::find_process("script_double"))->version();
    starbench::test::write_file(scripts.folder / "tools" / "curves.py", "# changed\n");
    CHECK(wait_until([&] {
        return starbench::script_source(*starbench::find_process("script_double"))->version() !=
               before;
    }));
}

TEST_CASE("scripts: the dialog writes characters that are not seen as their numbers",
          "[app][scripts]") {
    const ScriptFolder scripts("dialog-hidden", false);
    // A mark of the writing direction, a separator that ends no line in Python, a character of no
    // width and a control character; tabs, accents and other scripts stay.
    starbench::test::write_file(scripts.folder / "double.py",
                                std::string(script_text) +
                                    "\nimport helper\n# caf\u00e9\t\u661f\n");
    starbench::test::write_file(scripts.folder / "helper.py",
                                "\ufeff# a\u202eb\u2028c\u200bd\u2066e\u034fg\u3164h\ufe0fi\x01"
                                "f\n");
    starbench::app::Log log;
    ScriptLibrary library(log, scripts.folder);
    ScriptApprovalDialog dialog(*starbench::find_process("script_double"));
    const auto* files = dialog.findChild<QTabWidget*>(QStringLiteral("script_approval_files"));
    REQUIRE(files != nullptr);
    REQUIRE(files->count() == 2);
    const auto shown = [&](int tab) {
        return qobject_cast<const QPlainTextEdit*>(files->widget(tab))->toPlainText();
    };
    CHECK(shown(0).endsWith(QStringLiteral("# caf\u00e9\t\u661f\n")));
    CHECK(shown(1) ==
          QStringLiteral(
              "# a[U+202E]b[U+2028]c[U+200B]d[U+2066]e[U+034F]g[U+3164]h[U+FE0F]i[U+0001]f\n"));
    CHECK(dialog.findChild<QLabel*>(QStringLiteral("script_approval_hidden")) != nullptr);
    // What the script says of itself is no HTML that could take the warning out of the text.
    for (const auto* label : dialog.findChildren<QLabel*>()) {
        if (label->objectName().startsWith(QStringLiteral("script_approval"))) {
            CHECK(label->textFormat() == Qt::PlainText);
        }
    }
}

TEST_CASE("scripts: the dialog writes the label of a script on one line and as it is",
          "[app][scripts]") {
    const ScriptFolder scripts("dialog-label", false);
    std::string text(script_text);
    const std::string label = "label = \"Double\"";
    text.replace(text.find(label), label.size(), R"(label = "<b>Dou\n\n\u202Eble</b>")");
    starbench::test::write_file(scripts.folder / "double.py", text);
    starbench::app::Log log;
    ScriptLibrary library(log, scripts.folder);
    const ScriptApprovalDialog dialog(*starbench::find_process("script_double"));
    const QString shown = QStringLiteral("<b>Dou[U+000A][U+000A][U+202E]ble</b>");
    for (const char* name : {"script_approval_intro", "script_approval_choice"}) {
        CAPTURE(name);
        const auto* sentence = dialog.findChild<QLabel*>(QString::fromLatin1(name));
        REQUIRE(sentence != nullptr);
        CHECK(sentence->text().contains(shown));
    }
}

TEST_CASE("scripts: without Python the window says what to install", "[app][scripts]") {
    const ScriptFolder scripts("no-python", false);
    (void)starbench::load_scripts(scripts.folder);
    SessionEnvironment environment;
    auto session = environment.session(starbench::app::test::linear_image(64, 48, 1));
    starbench::app::ComputeDevices devices;
    ProcessWindow window(*starbench::find_process("script_double"), devices);
    window.show();
    window.set_active_session(session.get());
    CHECK_FALSE(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->text().contains(
        QStringLiteral("Double is a script, which runs in Python: Python was not found")));
}

TEST_CASE("scripts: the help view of a script's window", "[app][scripts]") {
    const ScriptFolder scripts("help", false);
    (void)starbench::load_scripts(scripts.folder);
    starbench::app::ComputeDevices devices;
    ProcessWindow window(*starbench::find_process("script_double"), devices);
    window.show();
    CHECK(window.credit_line() == nullptr);
    window.help_button()->click();
    REQUIRE(window.help_shown());
    const QString text = window.help_view()->toPlainText();
    INFO(text.toStdString());
    CHECK(text.startsWith(QStringLiteral("Doubles every sample.")));
    // The line that says which file it is, and the help of its setting.
    CHECK(text.contains(QStringLiteral("double.py")));
    CHECK(text.contains(QStringLiteral("Factor")));
}

TEST_CASE("scripts: Apply asks first, then runs the script as one step", "[app][scripts]") {
    if (!python_available()) {
        return;
    }
    const ScriptFolder scripts("apply", true);
    (void)starbench::load_scripts(scripts.folder);
    const Process& process = *starbench::find_process("script_double");
    SessionEnvironment environment;
    const starbench::Image image = starbench::app::test::linear_image(64, 48, 3);
    auto session = environment.session(image);
    starbench::app::ComputeDevices devices;
    ProcessWindow window(process, devices);
    window.show();
    window.set_active_session(session.get());
    // Not a problem that stops Apply: a note that Apply shows the script.
    CHECK(window.apply_button()->isEnabled());
    CHECK(window.problem_label()->text() ==
          QStringLiteral("Double is a script, which runs only after you have allowed it: Apply "
                         "shows it first."));
    CHECK_FALSE(window.preview_box()->isEnabled());

    // Cancelled: nothing runs.
    ApprovalAnswerer answerer(false);
    window.apply_button()->click();
    CHECK(answerer.answered() == 1);
    CHECK(answerer.shown() == to_qstring(script_text));
    CHECK(session->document().history_position() == 0);
    CHECK(window.message_label()->text().contains(
        QStringLiteral("Double was not applied: its script runs only after you have allowed "
                       "it.")));
    CHECK(window.problem_label()->text().startsWith(
        QStringLiteral("You did not allow the script of Double")));

    // Allowed: one step that names the script and its version; the preview is offered now.
    answerer.set_allow(true);
    window.apply_button()->click();
    CHECK(answerer.answered() == 2);
    REQUIRE(wait_until([&] { return session->document().history_position() == 1; }));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(session->document().history().back().description.ends_with(
        " (script double.py, version " + starbench::script_source(process)->version() + ")"));
    CHECK(session->document().layer_at(0).pixels()->samples()[0] == image.samples()[0] * 2.0F);
    CHECK(window.preview_box()->isEnabled());
    CHECK_FALSE(window.problem_label()->isVisible());

    // Running the same script again needs no further approval.
    REQUIRE(window.apply_button()->isEnabled());
    CHECK(window.apply_button()->text() == QStringLiteral("Applied"));
    window.apply_button()->click();
    REQUIRE(wait_until([&] { return session->document().history_position() == 2; }));
    REQUIRE(wait_until([&] { return !session->busy(); }));
    CHECK(answerer.answered() == 2);
}

TEST_CASE("scripts: Open Script Folder asks for the File Browser, and a script file opens its "
          "process",
          "[app][scripts][file_browser]") {
    const ScriptFolder scripts("browse", false);
    starbench::app::Log log;
    const auto folder = scripts.folder / "made";
    ScriptLibrary library(log, folder);
    starbench::test::write_file(scripts.folder / "elsewhere.py", script_text);

    // The folder is made and handed on to be shown; no program of the system starts.
    int handed = 0;
    const auto kept = starbench::app::FileBrowserWindow::set_system_opener([&](const QString&) {
        ++handed;
        return false;
    });
    QSignalSpy shown(&library, &ScriptLibrary::show_folder_requested);
    QMenu menu;
    library.attach_menu(menu);
    auto* open = menu.findChild<QAction*>(QStringLiteral("open_script_folder"));
    REQUIRE(open != nullptr);
    CHECK(open->statusTip().contains(QStringLiteral("in the File Browser")));
    open->trigger();
    REQUIRE(shown.count() == 1);
    CHECK(QDir::cleanPath(shown.front().front().toString()) ==
          QDir::cleanPath(to_qstring(folder.string())));
    CHECK(std::filesystem::is_directory(folder));
    CHECK(handed == 0);
    starbench::app::FileBrowserWindow::set_system_opener(kept);

    // A script of the folder opens its process as its entry of the menu does.
    starbench::test::write_file(folder / "double.py", script_text);
    starbench::test::write_file(folder / "notes.py", "print('no block')\n");
    library.reload();
    int opened = 0;
    QObject::connect(&library, &ScriptLibrary::open_requested, &library,
                     [&](const starbench::app::CatalogueEntry& entry) {
                         CHECK(entry.process() == starbench::find_process("script_double"));
                         ++opened;
                     });
    CHECK(library.open_script(to_qstring((folder / "double.py").string()))
              .startsWith(QStringLiteral("Opened the process Double")));
    CHECK(opened == 1);
    // One that declares none, and one elsewhere, open nothing and say why.
    CHECK(library.open_script(to_qstring((folder / "notes.py").string()))
              .contains(QStringLiteral("declares no process")));
    CHECK(library.open_script(to_qstring((scripts.folder / "elsewhere.py").string()))
              .contains(QStringLiteral("is not a script of the script folder")));
    CHECK(opened == 1);
}

TEST_CASE("scripts: Add Sample Scripts copies the samples into the folder, not allowed",
          "[app][scripts]") {
    const ScriptFolder scripts("samples", false);
    starbench::app::Log log;
    const auto folder = scripts.folder / "samples";
    ScriptLibrary library(log, folder);
    QSignalSpy shown(&library, &ScriptLibrary::show_folder_requested);
    QMenu menu;
    library.attach_menu(menu);
    auto* add = menu.findChild<QAction*>(QStringLiteral("add_sample_scripts"));
    REQUIRE(add != nullptr);
    CHECK(add->isEnabled());
    add->trigger();

    // The folder is made, the sample is in it as a script of the folder, and it waits for the
    // allowance like every script.
    CHECK(std::filesystem::is_regular_file(folder / "finishing.py"));
    const Process* finishing = starbench::find_process("script_finishing");
    REQUIRE(finishing != nullptr);
    CHECK(finishing->declaration().label == "Finishing");
    CHECK_FALSE(starbench::script_approved(*finishing));
    REQUIRE(shown.count() == 1);
    CHECK(QDir::cleanPath(shown.front().front().toString()) ==
          QDir::cleanPath(to_qstring(folder.string())));
    REQUIRE(!log.entries().empty());
    CHECK(log.entries().back().text.startsWith(
        QStringLiteral("Added the sample scripts finishing.py to ")));
    // The menu, filled as it opens, lists its process.
    QMetaObject::invokeMethod(&menu, "aboutToShow");
    QStringList texts;
    for (const QAction* action : menu.actions()) {
        texts << action->text();
    }
    CHECK(texts.front() == QStringLiteral("Finishing"));

    // Again: nothing is written over; a changed sample is kept as it is.
    CHECK(library.add_samples().startsWith(
        QStringLiteral("The sample scripts finishing.py are in ")));
    starbench::test::write_file(folder / "finishing.py", script_text);
    CHECK(library.add_samples().contains(QStringLiteral("were left as they are")));
    CHECK(starbench::test::read_file(folder / "finishing.py") == script_text);
}
