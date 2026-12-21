// SPDX-License-Identifier: GPL-3.0-or-later

#include "recent_images.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QSettings>

#include <utility>

namespace starbench::app {

const char* const RecentImages::key = "files/recent_images";

RecentImages::RecentImages(QSettings& store, QObject* parent) : QObject(parent), store_(store) {}

QStringList RecentImages::files() const {
    QStringList files = store_.value(QString::fromLatin1(key)).toStringList();
    files.removeAll(QString());
    while (files.size() > most_kept) {
        files.removeLast();
    }
    return files;
}

void RecentImages::store(const QStringList& files) {
    store_.setValue(QString::fromLatin1(key), files);
    store_.sync();
    emit changed();
}

void RecentImages::note(const QString& file_path) {
    if (file_path.isEmpty()) {
        return;
    }
    const QString absolute = QFileInfo(file_path).absoluteFilePath();
    QStringList list = files();
    if (!list.isEmpty() && list.front() == absolute) {
        return;
    }
    list.removeAll(absolute);
    list.prepend(absolute);
    while (list.size() > most_kept) {
        list.removeLast();
    }
    store(list);
}

void RecentImages::forget(const QString& file_path) {
    QStringList list = files();
    if (list.removeAll(file_path) > 0) {
        store(list);
    }
}

void RecentImages::clear() {
    if (!files().isEmpty()) {
        store({});
    }
}

QString recent_folder_text(const QString& file_path) {
    QString folder = QFileInfo(file_path).absolutePath();
    const QString home = QDir::homePath();
    if (!home.isEmpty() && home != QStringLiteral("/") &&
        (folder == home || folder.startsWith(home + QLatin1Char('/')))) {
        folder = QLatin1Char('~') + folder.mid(home.size());
    }
    return QDir::toNativeSeparators(folder);
}

void fill_open_recent_menu(QMenu& menu, RecentImages& recent,
                           std::function<void(const QString&)> open) {
    QObject::connect(&menu, &QMenu::aboutToShow, &menu, [&menu, &recent, open = std::move(open)] {
        menu.clear();
        const QStringList files = recent.files();
        if (files.isEmpty()) {
            QAction* none = menu.addAction(RecentImages::tr("No Recent Images"));
            none->setEnabled(false);
        }
        for (const QString& file : files) {
            // Names with an ampersand keep it: it is no mnemonic here.
            QString name = QFileInfo(file).fileName();
            name.replace(QLatin1Char('&'), QStringLiteral("&&"));
            QAction* action = menu.addAction(name);
            const QString where = QDir::toNativeSeparators(file);
            action->setToolTip(where);
            action->setStatusTip(RecentImages::tr("Opens %1.").arg(where));
            QObject::connect(action, &QAction::triggered, &menu, [open, file] { open(file); });
        }
        menu.addSeparator();
        QAction* clear = menu.addAction(RecentImages::tr("Clear Recent"));
        clear->setObjectName(QStringLiteral("clear_recent_action"));
        clear->setEnabled(!files.isEmpty());
        clear->setStatusTip(
            RecentImages::tr("Empties the list of recently opened images; the files stay."));
        QObject::connect(clear, &QAction::triggered, &recent, &RecentImages::clear);
    });
}

} // namespace starbench::app
