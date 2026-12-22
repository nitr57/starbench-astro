// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_dialogs.h"

#include "file_browser_files.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMap>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace starbench::app::file_dialogs {

namespace {

const QString chooser_key = QStringLiteral("files/chooser");
const QString size_key = QStringLiteral("file_browser/chooser_size");

Hook& hook() {
    static Hook kept;
    return kept;
}

QSettings*& kept_store() {
    static QSettings* kept = nullptr;
    return kept;
}

FileBrowserWindow::Mode window_mode(Mode mode) {
    switch (mode) {
    case Mode::open_files:
        return FileBrowserWindow::Mode::open_files;
    case Mode::open_file:
    case Mode::open_program:
        return FileBrowserWindow::Mode::open_file;
    case Mode::choose_folder:
        return FileBrowserWindow::Mode::choose_folder;
    case Mode::save_file:
        return FileBrowserWindow::Mode::save_file;
    }
    return FileBrowserWindow::Mode::open_files;
}

/// The answer of the system's dialog, as the program asked it before the File Browser could.
Answer ask_system(const Request& request) {
    Answer answer;
    answer.selected_filter = request.selected_filter;
    QString* selected = request.filter.isEmpty() ? nullptr : &answer.selected_filter;
    switch (request.mode) {
    case Mode::open_files:
        answer.paths = QFileDialog::getOpenFileNames(request.parent, request.title, request.start,
                                                     request.filter, selected);
        break;
    case Mode::open_file:
    case Mode::open_program: {
        const QString file = QFileDialog::getOpenFileName(request.parent, request.title,
                                                          request.start, request.filter, selected);
        if (!file.isEmpty()) {
            answer.paths << file;
        }
        break;
    }
    case Mode::choose_folder: {
        const QString folder =
            QFileDialog::getExistingDirectory(request.parent, request.title, request.start);
        if (!folder.isEmpty()) {
            answer.paths << folder;
        }
        break;
    }
    case Mode::save_file: {
        const QString file = QFileDialog::getSaveFileName(
            request.parent, request.title, request.start, request.filter, selected,
            request.confirm_replace ? QFileDialog::Options()
                                    : QFileDialog::Options(QFileDialog::DontConfirmOverwrite));
        if (!file.isEmpty()) {
            answer.paths << file;
        }
        break;
    }
    }
    return answer;
}

Answer answer_of(const Request& request) {
    if (const Hook& installed = hook()) {
        return installed(request);
    }
    return ask(request);
}

} // namespace

Hook set_hook(Hook replacement) { return std::exchange(hook(), std::move(replacement)); }

bool in_sandbox() {
    // A Flatpak has /.flatpak-info in its root and sets FLATPAK_ID; a Snap sets SNAP and
    // SNAP_NAME. Either reaches the user's files through the portal behind the system's dialog.
    return QFile::exists(QStringLiteral("/.flatpak-info")) ||
           !qEnvironmentVariableIsEmpty("FLATPAK_ID") ||
           (!qEnvironmentVariableIsEmpty("SNAP") && !qEnvironmentVariableIsEmpty("SNAP_NAME"));
}

Chooser default_chooser() { return in_sandbox() ? Chooser::system_dialog : Chooser::file_browser; }

Chooser chooser(const QSettings* store) {
    if (store == nullptr || !store->contains(chooser_key)) {
        return default_chooser();
    }
    return store->value(chooser_key).toString() == QStringLiteral("system") ? Chooser::system_dialog
                                                                            : Chooser::file_browser;
}

void set_chooser(QSettings& store, Chooser chosen) {
    store.setValue(chooser_key, chosen == Chooser::system_dialog ? QStringLiteral("system")
                                                                 : QStringLiteral("browser"));
}

void set_store(QSettings* store) { kept_store() = store; }

QSettings* store() { return kept_store(); }

QStringList filter_parts(const QString& filter) {
    QStringList parts;
    for (const QString& part : filter.split(QStringLiteral(";;"), Qt::SkipEmptyParts)) {
        if (!part.trimmed().isEmpty()) {
            parts << part.trimmed();
        }
    }
    return parts;
}

namespace {

/// Watches the window that asked while its request is open: closing or hiding it cancels the
/// request; a close is held back and noted, so that the window closes only after the caller,
/// which runs in it, has had its answer.
class AskingWatch : public QObject {
  public:
    AskingWatch(QWidget* asking, QDialog* dialog) : asking_(asking), dialog_(dialog) {
        if (asking_ != nullptr) {
            asking_->installEventFilter(this);
        }
    }
    ~AskingWatch() override {
        if (asking_ != nullptr) {
            asking_->removeEventFilter(this);
        }
    }
    AskingWatch(const AskingWatch&) = delete;
    AskingWatch& operator=(const AskingWatch&) = delete;
    AskingWatch(AskingWatch&&) = delete;
    AskingWatch& operator=(AskingWatch&&) = delete;

    [[nodiscard]] bool close_held() const noexcept { return close_held_; }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == asking_ && dialog_ != nullptr && dialog_->isVisible()) {
            if (event->type() == QEvent::Close) {
                close_held_ = true;
                event->ignore();
                dialog_->reject();
                return true;
            }
            if (event->type() == QEvent::Hide && !event->spontaneous()) {
                dialog_->reject();
            }
        }
        return QObject::eventFilter(watched, event);
    }

  private:
    QPointer<QWidget> asking_;
    QPointer<QDialog> dialog_;
    bool close_held_ = false;
};

} // namespace

Answer ask(const Request& request) {
    if (chooser(store()) == Chooser::system_dialog) {
        return ask_system(request);
    }
    const QPointer<QWidget> asking(request.parent != nullptr ? request.parent->window() : nullptr);
    const QPointer<QWidget> focus(QApplication::focusWidget());
    // On the heap: should the window that asked go, it takes the dialog, its child, along.
    const QPointer<FileChooserDialog> dialog =
        new FileChooserDialog(request, store(), request.parent);
    Answer answer;
    bool close_held = false;
    {
        const AskingWatch watch(asking, dialog);
        const int result = dialog->exec();
        close_held = watch.close_held();
        if (dialog != nullptr) {
            if (result == QDialog::Accepted) {
                answer = dialog->answer();
            }
            delete dialog.data();
        }
    }
    if (asking != nullptr) {
        if (close_held) {
            // Closed after the caller is done with the window: a window deleted on close goes
            // when the event loop next runs.
            QWidget* window = asking;
            QMetaObject::invokeMethod(window, [window] { window->close(); }, Qt::QueuedConnection);
        } else if (asking->isVisible()) {
            // The focus back where it was before the request.
            asking->activateWindow();
            if (focus != nullptr && focus->window() == asking) {
                focus->setFocus(Qt::OtherFocusReason);
            }
        }
    }
    return answer;
}

QStringList open_files(QWidget* parent, const QString& title, const QString& folder,
                       const QString& filter, QString* selected_filter) {
    const Answer answer =
        answer_of({Mode::open_files, parent, title, folder, filter,
                   selected_filter != nullptr ? *selected_filter : QString(), true});
    if (selected_filter != nullptr && !answer.paths.isEmpty()) {
        *selected_filter = answer.selected_filter;
    }
    return answer.paths;
}

QString open_file(QWidget* parent, const QString& title, const QString& folder,
                  const QString& filter, QString* selected_filter) {
    const Answer answer =
        answer_of({Mode::open_file, parent, title, folder, filter,
                   selected_filter != nullptr ? *selected_filter : QString(), true});
    if (answer.paths.isEmpty()) {
        return {};
    }
    if (selected_filter != nullptr) {
        *selected_filter = answer.selected_filter;
    }
    return answer.paths.front();
}

QString open_program(QWidget* parent, const QString& title, const QString& folder) {
    const Answer answer = answer_of({Mode::open_program, parent, title, folder, {}, {}, true});
    return answer.paths.isEmpty() ? QString() : answer.paths.front();
}

QString choose_folder(QWidget* parent, const QString& title, const QString& folder) {
    const Answer answer = answer_of({Mode::choose_folder, parent, title, folder, {}, {}, true});
    return answer.paths.isEmpty() ? QString() : answer.paths.front();
}

QStringList choose_folders(QWidget* parent, const QString& title, const QString& folder) {
    Request request{Mode::choose_folder, parent, title, folder, {}, {}, true};
    request.several = true;
    return answer_of(request).paths;
}

std::optional<bool> confirm_save(QWidget* parent, const QString& title, const QString& path) {
    if (!QFileInfo::exists(path))
        return false;
    const auto question = QCoreApplication::translate("starbench::app::MainWindow",
                                                      "Replace the existing file “%1”?");
    if (QMessageBox::question(parent, title, question.arg(QDir::toNativeSeparators(path)),
                              QMessageBox::Save | QMessageBox::Cancel,
                              QMessageBox::Cancel) != QMessageBox::Save)
        return std::nullopt;
    return true;
}

QString save_file(QWidget* parent, const QString& title, const QString& file, const QString& filter,
                  QString* selected_filter, bool confirm_replace, bool* compress_xisf,
                  bool* checksum_xisf) {
    Request request{Mode::save_file, parent,
                    title,           file,
                    filter,          selected_filter != nullptr ? *selected_filter : QString(),
                    confirm_replace};
    // Native dialogs have no custom tick boxes. Offer the same choice as extra formats
    // and return the original filter so the caller still identifies the sample format.
    QMap<QString, QString> compressed;
    if (compress_xisf && chooser(store()) == Chooser::system_dialog) {
        const QString suffix = QStringLiteral(" (*.xisf)");
        QStringList formats;
        for (const QString& part : filter_parts(filter)) {
            formats << part;
            if (part.endsWith(suffix)) {
                const auto name = FileChooserDialog::tr("%1, losslessly compressed")
                                      .arg(part.chopped(suffix.size())) +
                                  suffix;
                compressed.insert(name, part);
                formats << name;
                if (*compress_xisf && part == request.selected_filter)
                    request.selected_filter = name;
            }
        }
        request.filter = formats.join(QStringLiteral(";;"));
    } else if (compress_xisf) {
        request.compress_xisf = *compress_xisf;
    }
    // Kinds with checksums as well would double the list: there the image keeps its setting.
    const bool ask_checksums = checksum_xisf && chooser(store()) != Chooser::system_dialog;
    if (ask_checksums) {
        request.checksum_xisf = *checksum_xisf;
    }
    const Answer answer = answer_of(request);
    if (answer.paths.isEmpty()) {
        return {};
    }
    if (ask_checksums) {
        *checksum_xisf = answer.checksum_xisf;
    }
    if (selected_filter != nullptr) {
        *selected_filter = compressed.value(answer.selected_filter, answer.selected_filter);
    }
    if (compress_xisf)
        *compress_xisf = answer.compress_xisf || compressed.contains(answer.selected_filter);
    return answer.paths.front();
}

FileChooserDialog::FileChooserDialog(const Request& request, QSettings* store, QWidget* parent)
    : QDialog(parent), kinds_(filter_parts(request.filter)), store_(store) {
    setObjectName(QStringLiteral("file_chooser"));
    // The title of the request, with the window that asked.
    const QWidget* asking = parent != nullptr ? parent->window() : nullptr;
    const QString asker = asking != nullptr ? asking->windowTitle() : QString();
    setWindowTitle(asker.isEmpty() || asker == request.title
                       ? request.title
                       : tr("%1 – %2").arg(request.title, asker));
    browser_ = new FileBrowserWindow(store, this);
    FileBrowserWindow::Request shown;
    shown.mode = window_mode(request.mode);
    shown.start = request.start;
    if (request.mode == Mode::open_program) {
        shown.kinds = browser::program_kinds();
        shown.content = browser::Content::programs;
    } else {
        shown.kinds = browser::kinds_of_filter(request.filter);
        shown.content = browser::content_of(shown.kinds);
    }
    shown.kind = std::max(static_cast<int>(kinds_.indexOf(request.selected_filter.trimmed())), 0);
    shown.confirm_replace = request.confirm_replace;
    shown.several = request.several;
    shown.compress_xisf = request.compress_xisf;
    shown.checksum_xisf = request.checksum_xisf;
    // Enter and Esc act in the browser: no button of the dialog takes them besides.
    for (QPushButton* button : browser_->findChildren<QPushButton*>()) {
        button->setAutoDefault(false);
        button->setDefault(false);
    }
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(browser_);
    connect(browser_, &FileBrowserWindow::chosen, this, [this](const QStringList& paths, int kind) {
        answer_.paths = paths;
        answer_.compress_xisf = browser_->compress_xisf();
        answer_.checksum_xisf = browser_->checksum_xisf();
        answer_.selected_filter = kind >= 0 && kind < kinds_.size() ? kinds_.at(kind) : QString();
        accept();
    });
    connect(browser_, &FileBrowserWindow::cancelled, this, [this] { done(Rejected); });

    // As large as it was left, within the screen.
    QSize size(1200, 720);
    if (store_ != nullptr && store_->value(size_key).toSize().isValid()) {
        size = store_->value(size_key).toSize();
    }
    const QScreen* screen = parent != nullptr && parent->screen() != nullptr
                                ? parent->screen()
                                : QGuiApplication::primaryScreen();
    if (screen != nullptr) {
        const QRect room = screen->availableGeometry();
        size = size.boundedTo(QSize(room.width() * 9 / 10, room.height() * 9 / 10));
    }
    resize(size);
    browser_->set_request(shown);
}

void FileChooserDialog::keyPressEvent(QKeyEvent* event) {
    // Esc first leaves the question of a new folder's name or of replacing a file.
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier &&
        browser_->dismiss_footer()) {
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

void FileChooserDialog::done(int result) {
    if (store_ != nullptr) {
        store_->setValue(size_key, size());
    }
    QDialog::done(result);
}

} // namespace starbench::app::file_dialogs
