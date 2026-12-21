// SPDX-License-Identifier: GPL-3.0-or-later

#include "file_targets.h"

#include "file_io.h"

#include <QCoreApplication>

#include <algorithm>
#include <iterator>
#include <utility>

namespace starbench::app {

namespace {

struct Texts {
    Q_DECLARE_TR_FUNCTIONS(FileTargets)
};

} // namespace

FileTargets::FileTargets(QObject* parent) : QObject(parent) {}

FileTargets& FileTargets::instance() {
    static FileTargets relay;
    return relay;
}

void FileTargets::add_target(QWidget* window, const QString& identifier, const QString& name,
                             std::function<void(const QStringList& paths)> add) {
    forget_gone();
    std::erase_if(targets_,
                  [&](const FileTarget& target) { return target.identifier == identifier; });
    targets_.push_back(FileTarget{identifier, name, window, std::move(add)});
    connect(window, &QObject::destroyed, this, [this, window] {
        std::erase_if(targets_,
                      [window](const FileTarget& target) { return target.window == window; });
        forget_gone();
        emit targets_changed();
    });
    emit targets_changed();
}

void FileTargets::forget_gone() {
    std::erase_if(targets_, [](const FileTarget& target) { return target.window.isNull(); });
}

std::vector<FileTarget> FileTargets::targets() const {
    std::vector<FileTarget> existing;
    std::copy_if(targets_.begin(), targets_.end(), std::back_inserter(existing),
                 [](const FileTarget& target) { return !target.window.isNull(); });
    return existing;
}

const FileTarget* FileTargets::target(const QString& identifier) const {
    const auto found = std::find_if(targets_.begin(), targets_.end(), [&](const FileTarget& t) {
        return t.identifier == identifier && !t.window.isNull();
    });
    return found == targets_.end() ? nullptr : &*found;
}

void FileTargets::request_browse(const QString& identifier, const QString& folder) {
    emit browse_requested(identifier, folder);
}

QPushButton* make_browse_button(QWidget* window, QSettings* store, const QString& identifier,
                                const QString& name,
                                std::function<void(const QStringList& paths)> add) {
    FileTargets::instance().add_target(
        window, identifier, name,
        [store, identifier, add = std::move(add)](const QStringList& paths) {
            remember_frame_folder(store, identifier, paths);
            add(paths);
        });
    auto* button = new QPushButton(Texts::tr("Browse..."), window);
    button->setObjectName(QStringLiteral("browse_files"));
    button->setToolTip(Texts::tr("Opens the File Browser with this window as its target, to "
                                 "choose frames by what their headers say."));
    QObject::connect(button, &QPushButton::clicked, window, [store, identifier] {
        FileTargets::instance().request_browse(identifier,
                                               remembered_frame_folder(store, identifier));
    });
    return button;
}

} // namespace starbench::app
