// SPDX-License-Identifier: GPL-3.0-or-later

#include "script_processes.h"

#include "file_io.h"
#include "log.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "spacing.h"

#include <starbench/external_tools.h>

#include <QAction>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QLabel>
#include <QList>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <exception>
#include <system_error>
#include <utility>

namespace starbench::app {

namespace {

/// How long the folder must stay unchanged before it is loaded again, in ms: an editor that saves
/// a file writes it in several steps.
constexpr int reload_delay_milliseconds = 400;

/// Lines and characters of a line of the script that the dialog shows without scrolling.
constexpr int visible_lines = 24;
constexpr int visible_columns = 90;

QString shown_path(const std::filesystem::path& path) {
    return QDir::toNativeSeparators(QString::fromStdU16String(path.u16string()));
}

QLabel* text_label(const QString& text, QWidget* parent, const QString& name) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(name);
    // The texts name what a script says of itself: no HTML.
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

/// Whether a letter, mark or unassigned character has no picture (Default_Ignorable_Code_Point of
/// the Unicode Character Database, without the format characters): Python takes some of them in
/// names, so that two names can look the same.
bool without_picture(char32_t c) {
    constexpr std::array<std::pair<char32_t, char32_t>, 10> ranges{{{0x034F, 0x034F},
                                                                    {0x115F, 0x1160},
                                                                    {0x17B4, 0x17B5},
                                                                    {0x180B, 0x180F},
                                                                    {0x2065, 0x2065},
                                                                    {0x3164, 0x3164},
                                                                    {0xFE00, 0xFE0F},
                                                                    {0xFFA0, 0xFFA0},
                                                                    {0xFFF0, 0xFFF8},
                                                                    {0xE0000, 0xE0FFF}}};
    return std::any_of(ranges.begin(), ranges.end(),
                       [c](const auto& range) { return c >= range.first && c <= range.second; });
}

/// The text with every character that is not seen, or that changes how the text around it reads
/// (marks of the writing direction, separators of lines that Python does not end a line at),
/// written as its number, such as [U+202E]. Line feeds, carriage returns and tabs stay, and a byte
/// order mark at the start is left out.
QString readable(const QString& text) {
    QString shown;
    shown.reserve(text.size());
    const QList<char32_t> characters = [&text] {
        const auto wide = text.toUcs4();
        return QList<char32_t>(wide.begin(), wide.end());
    }();
    for (qsizetype i = 0; i < characters.size(); ++i) {
        const char32_t c = characters[i];
        if (c == U'\uFEFF' && i == 0) {
            continue;
        }
        const QChar::Category category = QChar::category(c);
        const bool hidden =
            without_picture(c) || category == QChar::Other_Format ||
            category == QChar::Separator_Line || category == QChar::Separator_Paragraph ||
            (category == QChar::Other_Control && c != U'\n' && c != U'\r' && c != U'\t');
        shown += hidden ? QStringLiteral("[U+%1]")
                              .arg(static_cast<uint>(c), 4, 16, QLatin1Char('0'))
                              .toUpper()
                        : QString::fromUcs4(&c, 1);
    }
    return shown;
}

/// The same for a name in a sentence, where the end of a line has no place either: it could push
/// the rest of the question out of sight.
QString readable_name(const QString& text) {
    return readable(text)
        .replace(QLatin1Char('\n'), QStringLiteral("[U+000A]"))
        .replace(QLatin1Char('\r'), QStringLiteral("[U+000D]"))
        .replace(QLatin1Char('\t'), QStringLiteral("[U+0009]"));
}

/// Whether readable writes a character of the text as its number.
bool has_hidden(const std::string& source) {
    const QString text = QString::fromUtf8(source.data(), static_cast<qsizetype>(source.size()));
    return readable(text).size() > text.size();
}

/// A view of the text of a file: the text that runs, with what is not seen made readable.
QPlainTextEdit* source_view(const std::string& source, QWidget* parent, const QString& name) {
    auto* text = new QPlainTextEdit(parent);
    text->setObjectName(name);
    text->setReadOnly(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    text->setLineWrapMode(QPlainTextEdit::NoWrap);
    text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text->setPlainText(
        readable(QString::fromUtf8(source.data(), static_cast<qsizetype>(source.size()))));
    const QFontMetrics metrics(text->font());
    text->setMinimumSize(metrics.horizontalAdvance(QLatin1Char('x')) * visible_columns,
                         metrics.lineSpacing() * visible_lines);
    return text;
}

} // namespace

ScriptLibrary::ScriptLibrary(Log& log, std::filesystem::path folder, QObject* parent)
    : QObject(parent), log_(log), folder_(std::move(folder)),
      watcher_(new QFileSystemWatcher(this)), delay_(new QTimer(this)) {
    delay_->setSingleShot(true);
    delay_->setInterval(reload_delay_milliseconds);
    connect(delay_, &QTimer::timeout, this, &ScriptLibrary::reload);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, delay_, qOverload<>(&QTimer::start));
    connect(watcher_, &QFileSystemWatcher::fileChanged, delay_, qOverload<>(&QTimer::start));
    reload();
}

void ScriptLibrary::reload() {
    scan_ = load_scripts(folder_);
    // Each problem is reported once, not again at every load while the file stays as it is.
    QStringList problems;
    if (!scan_.problem.empty()) {
        problems << to_qstring(scan_.problem);
    }
    for (const ScriptFileState& file : scan_.files) {
        if (!file.problem.empty()) {
            problems << tr("A script in %1 declares no process: %2")
                            .arg(shown_path(folder_), to_qstring(file.problem));
        }
    }
    for (const QString& problem : problems) {
        if (!reported_.contains(problem)) {
            log_.warning(problem);
        }
    }
    reported_ = problems;
    watch();
    emit reloaded();
}

void ScriptLibrary::watch() {
    if (!watcher_->files().isEmpty()) {
        watcher_->removePaths(watcher_->files());
    }
    if (!watcher_->directories().isEmpty()) {
        watcher_->removePaths(watcher_->directories());
    }
    std::error_code error;
    if (folder_.empty() || !std::filesystem::is_directory(folder_, error)) {
        return;
    }
    // A folder tells of files added, removed and renamed; each file of the changes of its text.
    // The modules a script imports can lie in folders below.
    QStringList paths{QString::fromStdU16String(folder_.u16string())};
    for (const ScriptFileState& file : scan_.files) {
        paths << QString::fromStdU16String(file.file.u16string());
        const ScriptSource* source =
            file.process != nullptr ? script_source(*file.process) : nullptr;
        if (source == nullptr) {
            continue;
        }
        for (const ScriptModule& module : source->modules) {
            paths << QString::fromStdU16String(module.file.u16string())
                  << QString::fromStdU16String(module.file.parent_path().u16string());
        }
    }
    paths.removeDuplicates();
    watcher_->addPaths(paths);
}

void ScriptLibrary::attach_menu(QMenu& menu) {
    menu.setObjectName(QStringLiteral("script_menu"));
    connect(&menu, &QMenu::aboutToShow, this, [this, &menu] { fill_menu(menu); });
    fill_menu(menu);
}

void ScriptLibrary::fill_menu(QMenu& menu) {
    menu.clear();
    bool any = false;
    for (const ScriptFileState& file : scan_.files) {
        if (file.process == nullptr) {
            continue;
        }
        const ProcessDeclaration& declaration = file.process->declaration();
        QAction* action = menu.addAction(process_symbol_icon(declaration.identifier),
                                         to_qstring(declaration.label));
        action->setObjectName(QStringLiteral("script_") + to_qstring(declaration.identifier));
        action->setStatusTip(to_qstring(declaration.summary));
        const Process* process = file.process;
        connect(action, &QAction::triggered, this,
                [this, process] { emit open_requested(CatalogueEntry(*process)); });
        any = true;
    }
    if (!any) {
        menu.addAction(tr("No script declares a process"))->setEnabled(false);
    }
    // The files that declare none, with why, so that the author finds the mistake.
    bool first_problem = true;
    for (const ScriptFileState& file : scan_.files) {
        if (file.problem.empty()) {
            continue;
        }
        if (first_problem) {
            menu.addSeparator();
            first_problem = false;
        }
        QAction* action =
            menu.addAction(tr("%1: declares no process").arg(shown_path(file.file.filename())));
        action->setEnabled(false);
        action->setToolTip(to_qstring(file.problem));
        action->setStatusTip(to_qstring(file.problem));
    }
    menu.setToolTipsVisible(true);
    menu.addSeparator();
    QAction* open = menu.addAction(tr("Open Script Folder"), this, &ScriptLibrary::open_folder);
    open->setObjectName(QStringLiteral("open_script_folder"));
    open->setStatusTip(tr("Shows the folder of your scripts, %1, in the File Browser. A script "
                          "there that declares a process appears in this menu and in the tool "
                          "panel.")
                           .arg(shown_path(folder_)));
    open->setEnabled(!folder_.empty());
    QAction* samples = menu.addAction(tr("Add Sample Scripts"), this, [this] { add_samples(); });
    samples->setObjectName(QStringLiteral("add_sample_scripts"));
    samples->setStatusTip(tr("Copies the sample scripts that come with Starbench into your "
                             "script folder and shows it. A file of the same name there is left "
                             "as it is. Like every script, a sample runs only after you have "
                             "seen its text and allowed it."));
    samples->setEnabled(!folder_.empty());
    QAction* again = menu.addAction(tr("Reload Scripts"), this, &ScriptLibrary::reload);
    again->setObjectName(QStringLiteral("reload_scripts"));
    again->setStatusTip(tr("Reads the scripts of the folder again. Starbench also does it by "
                           "itself when a file there changes."));
}

void ScriptLibrary::open_folder() {
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    if (error) {
        log_.error(tr("The script folder %1 cannot be created: %2")
                       .arg(shown_path(folder_), QString::fromStdString(error.message())));
        return;
    }
    // The folder exists now: it is watched from here on.
    watch();
    emit show_folder_requested(QString::fromStdU16String(folder_.u16string()));
}

QString ScriptLibrary::add_samples() {
    SampleScriptsAdded result;
    try {
        result = add_sample_scripts(folder_);
    } catch (const ScriptError& error) {
        const QString text = to_qstring(error.what());
        log_.error(text);
        return text;
    }
    auto names = [](const std::vector<std::string>& files) {
        QStringList list;
        for (const std::string& file : files) {
            list << to_qstring(file);
        }
        return list.join(QStringLiteral(", "));
    };
    const QString folder = shown_path(folder_);
    QStringList sentences;
    if (!result.added.empty()) {
        sentences << tr("Added the sample scripts %1 to %2; each runs once you have allowed it.")
                         .arg(names(result.added), folder);
    }
    if (!result.present.empty()) {
        sentences
            << tr("The sample scripts %1 are in %2 already.").arg(names(result.present), folder);
    }
    if (!result.kept.empty()) {
        sentences << tr("%1 in %2 differ from the sample scripts of that name and were left as "
                        "they are; rename them to add the samples.")
                         .arg(names(result.kept), folder);
    }
    const QString text = sentences.join(QLatin1Char(' '));
    log_.info(text);
    reload();
    emit show_folder_requested(QString::fromStdU16String(folder_.u16string()));
    return text;
}

QString ScriptLibrary::open_script(const QString& file) {
    const QFileInfo asked(file);
    const QString name = asked.fileName();
    for (const ScriptFileState& state : scan_.files) {
        const QFileInfo known(QString::fromStdU16String(state.file.u16string()));
        if (known.absoluteFilePath() != asked.absoluteFilePath() &&
            (known.canonicalFilePath().isEmpty() ||
             known.canonicalFilePath() != asked.canonicalFilePath())) {
            continue;
        }
        if (state.process == nullptr) {
            return tr("“%1” declares no process: %2").arg(name, to_qstring(state.problem));
        }
        emit open_requested(CatalogueEntry(*state.process));
        return tr("Opened the process %1 of the script “%2”.")
            .arg(to_qstring(state.process->declaration().label), name);
    }
    return tr("“%1” is not a script of the script folder, %2: only a script there becomes a "
              "process, which runs once you have allowed it. Open with the System's Program, in "
              "its menu, shows it to read or edit.")
        .arg(name, shown_path(folder_));
}

ScriptApprovalDialog::ScriptApprovalDialog(const Process& process, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("script_approval_dialog"));
    const ScriptSource& source = *script_source(process);
    const QString label = readable_name(to_qstring(process.declaration().label));
    const QString file = readable_name(shown_path(source.file.filename()));
    setWindowTitle(tr("Allow the Script %1?").arg(file));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(text_label(
        tr("%1 is the script %2 (version %3) from %4. A script is a program: it runs in your "
           "Python with your rights and can do anything you can do, also with your files and the "
           "network. Allow it only if you trust its author, or have read it below.")
            .arg(label, file, to_qstring(source.version()),
                 readable_name(shown_path(source.file.parent_path()))),
        this, QStringLiteral("script_approval_intro")));
    if (has_hidden(source.text) ||
        std::any_of(source.modules.begin(), source.modules.end(),
                    [](const ScriptModule& module) { return has_hidden(module.text); })) {
        layout->addWidget(text_label(
            tr("The text holds characters that are not seen or that change how it reads. They are "
               "written here as their numbers, such as [U+202E]. Few scripts need them: look at "
               "these places closely."),
            this, QStringLiteral("script_approval_hidden")));
    }
    auto* text = source_view(source.text, this, QStringLiteral("script_approval_text"));
    if (source.modules.empty()) {
        layout->addWidget(text, 1);
        layout->addWidget(text_label(
            tr("Allow lets this text of the script run, now and whenever you apply %1 again. If "
               "the file changes, Starbench asks again. Cancel runs nothing.")
                .arg(label),
            this, QStringLiteral("script_approval_choice")));
    } else {
        // The modules of the script folder that run with it, each on a tab of its own.
        layout->addWidget(text_label(
            tr("It imports %n file(s) of the script folder, which run with it. Each has a tab "
               "below: read them too.",
               nullptr, static_cast<int>(source.modules.size())),
            this, QStringLiteral("script_approval_modules")));
        auto* files = new QTabWidget(this);
        files->setObjectName(QStringLiteral("script_approval_files"));
        const auto add = [files](QWidget* view, const std::filesystem::path& path) {
            // An ampersand in a file name is no mnemonic.
            files->addTab(
                view,
                readable_name(shown_path(path)).replace(QLatin1Char('&'), QStringLiteral("&&")));
        };
        add(text, source.file.filename());
        const std::filesystem::path folder = std::filesystem::absolute(source.file).parent_path();
        for (const ScriptModule& module : source.modules) {
            add(source_view(module.text, files, QStringLiteral("script_approval_module_text")),
                module.file.lexically_relative(folder));
        }
        layout->addWidget(files, 1);
        layout->addWidget(text_label(
            tr("Allow lets these texts run, now and whenever you apply %1 again. If one of the "
               "files changes, Starbench asks again. Cancel runs nothing.")
                .arg(label),
            this, QStringLiteral("script_approval_choice")));
    }
    auto* buttons = new QDialogButtonBox(this);
    QPushButton* allow = buttons->addButton(tr("Allow"), QDialogButtonBox::AcceptRole);
    allow->setObjectName(QStringLiteral("script_allow"));
    allow->setAutoDefault(false);
    QPushButton* cancel = buttons->addButton(QDialogButtonBox::Cancel);
    cancel->setObjectName(QStringLiteral("script_cancel"));
    // Enter and Escape both cancel: only a press of Allow allows.
    cancel->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    // The buttons stand a section's step below the rest (spacing.h).
    layout->addSpacing(spacing::sections - spacing::related);
    layout->addWidget(buttons);
}

bool script_waits_for_approval(const Process& process) {
    return script_source(process) != nullptr && external_tool_status("python").found &&
           !script_approved(process);
}

bool ask_for_script_approval(QWidget* parent, const Process& process) {
    if (!script_waits_for_approval(process)) {
        return true;
    }
    ScriptApprovalDialog dialog(process, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    try {
        approve_script(process);
    } catch (const std::exception& error) {
        QMessageBox box(QMessageBox::Warning, dialog.windowTitle(),
                        ScriptApprovalDialog::tr("The allowance could not be recorded: %1")
                            .arg(to_qstring(error.what())),
                        QMessageBox::Close, parent);
        box.setObjectName(QStringLiteral("script_not_recorded"));
        box.exec();
        return false;
    }
    return true;
}

QString script_approval_note(const Process& process, bool declined) {
    const QString label = to_qstring(process.declaration().label);
    return declined ? ScriptApprovalDialog::tr("You did not allow the script of %1, so it does "
                                               "not run. Apply shows the script again.")
                          .arg(label)
                    : ScriptApprovalDialog::tr("%1 is a script, which runs only after you have "
                                               "allowed it: Apply shows it first.")
                          .arg(label);
}

bool previews_script(const ProcessDeclaration& declaration) { return !declaration.script.empty(); }

} // namespace starbench::app
