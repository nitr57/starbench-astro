// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.h"

#include "file_dialogs.h"
#include "file_io.h"
#include "recent_images.h"
#include "settings.h"

#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>

namespace starbench::app {

namespace {

const auto recent_key = QStringLiteral("files/recent_workspaces");

QStringList recent_workspaces(const QSettings& store) {
    auto paths = store.value(recent_key).toStringList();
    paths.removeAll(QString());
    paths.removeDuplicates();
    return paths.mid(0, RecentImages::most_kept);
}

QString menu_name(const QString& path) {
    return QFileInfo(path).completeBaseName().replace(QLatin1Char('&'), QStringLiteral("&&"));
}

} // namespace

void MainWindow::add_workspace_actions(QMenu& file) {
    auto* menu = file.addMenu(tr("Workspaces"));
    menu->setObjectName(QStringLiteral("workspaces_menu"));
    const auto filter = tr("Starbench workspaces (*.sbworkspace)");
    const auto report = [this](const QString& error) {
        if (error.isEmpty())
            return true;
        auto* box = new QMessageBox(QMessageBox::Warning, tr("Workspaces"), error,
                                    QMessageBox::Close, this);
        box->setTextFormat(Qt::PlainText);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return false;
    };
    const auto save = [this, filter, report](bool choose) {
        for (;;) {
            const QString& newer = workspace_newer_icons_;
            auto path = workspace_path();
            if (choose || path.isEmpty()) {
                const auto title = tr("Save Workspace As");
                path = file_dialogs::save_file(
                    this, title, path.isEmpty() ? remembered_file_folder(settings_.store()) : path,
                    filter, nullptr, false);
                if (path.isEmpty())
                    return false;
                if (!path.endsWith(QStringLiteral(".sbworkspace"), Qt::CaseInsensitive))
                    path += QStringLiteral(".sbworkspace");
                // The question below stands for this one.
                if ((newer.isEmpty() || path != workspace_path()) &&
                    !file_dialogs::confirm_save(this, title, path).has_value())
                    return false;
            }
            if (!newer.isEmpty() && path == workspace_path()) {
                QMessageBox question(
                    QMessageBox::Warning, tr("Workspaces"),
                    tr("The process icons in “%1” were written by a newer version of Starbench "
                       "(format version %2). Saving here loses what this version does not know of "
                       "them. Save As lets you keep both files.")
                        .arg(QDir::toNativeSeparators(path), newer),
                    QMessageBox::Save | QMessageBox::Cancel, this);
                const QAbstractButton* other =
                    question.addButton(tr("Save &As..."), QMessageBox::ActionRole);
                question.setDefaultButton(QMessageBox::Cancel);
                question.exec();
                if (question.clickedButton() == other) {
                    choose = true;
                    continue;
                }
                if (question.clickedButton() != question.button(QMessageBox::Save))
                    return false;
            }
            return report(save_workspace(path));
        }
    };
    const auto leave = [this, save] {
        if (workspace_empty() && workspace_path().isEmpty())
            return true;
        const auto answer = QMessageBox::question(
            this, tr("Close Workspace"),
            tr("Save the current workspace before closing it? Discard loses changes to the "
               "layout, process windows and workspace icons. Save edited images separately "
               "before closing."),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save(false));
    };
    const auto open = [this, leave, report](const QString& path) {
        if (!path.isEmpty() && leave())
            report(open_workspace(path, true));
    };
    auto* load = menu->addAction(tr("Open Workspace…"), this, [this, filter, open] {
        open(file_dialogs::open_file(this, tr("Open Workspace"),
                                     remembered_file_folder(settings_.store()), filter));
    });
    load->setObjectName(QStringLiteral("open_workspace"));
    auto* recent = menu->addMenu(tr("Recent Workspaces"));
    recent->setObjectName(QStringLiteral("recent_workspaces"));
    connect(recent, &QMenu::aboutToShow, this, [this, recent, open] {
        recent->clear();
        const auto paths = recent_workspaces(settings_.store());
        for (const auto& path : paths) {
            auto* item = recent->addAction(menu_name(path), this, [path, open] { open(path); });
            item->setToolTip(QDir::toNativeSeparators(path));
            item->setStatusTip(item->toolTip());
            item->setCheckable(true);
            item->setChecked(path == workspace_path());
            item->setEnabled(!item->isChecked());
        }
        recent->addSeparator();
        auto* clear = recent->addAction(tr("Clear Recent"), this,
                                        [this] { settings_.store().remove(recent_key); });
        clear->setEnabled(!paths.isEmpty());
    });
    menu->addSeparator();
    auto* write = menu->addAction(tr("Save Workspace"), this, [save] { save(false); });
    write->setObjectName(QStringLiteral("save_workspace"));
    auto* copy = menu->addAction(tr("Save Workspace As…"), this, [save] { save(true); });
    copy->setObjectName(QStringLiteral("save_workspace_as"));
    auto* close = menu->addAction(tr("Close Workspace"), this, [this, leave, report] {
        if (leave() && !close_workspace())
            report(
                tr("Finish running tasks and save edited images before closing the workspace. An "
                   "image with steps or layers is saved whole only as a Starbench project."));
    });
    close->setObjectName(QStringLiteral("close_workspace"));
    connect(menu, &QMenu::aboutToShow, this, [this, write, close, recent] {
        const auto path = workspace_path();
        write->setText(path.isEmpty() ? tr("Save Workspace…")
                                      : tr("Save Workspace “%1”").arg(menu_name(path)));
        close->setEnabled(!path.isEmpty() || !workspace_empty());
        recent->setEnabled(!recent_workspaces(settings_.store()).isEmpty());
    });
    connect(this, &MainWindow::workspace_changed, this, [this] {
        const auto path = workspace_path();
        if (path.isEmpty())
            return;
        auto& store = settings_.store();
        remember_file_folder(store, path);
        auto paths = recent_workspaces(store);
        paths.removeAll(path);
        paths.prepend(path);
        store.setValue(recent_key, paths.mid(0, RecentImages::most_kept));
    });
}

} // namespace starbench::app
