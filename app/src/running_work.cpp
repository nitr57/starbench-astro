// SPDX-License-Identifier: GPL-3.0-or-later

#include "running_work.h"

#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QWidget>

namespace starbench::app {

bool ask_to_cancel_run(QWidget& window) {
    // On the heap: the box goes with the window if that is closed while the question is open.
    const QPointer<QMessageBox> box =
        new QMessageBox(QMessageBox::Question, window.windowTitle(),
                        RunningWork::tr("%1 is running. Cancel the run?").arg(window.windowTitle()),
                        QMessageBox::NoButton, &window);
    box->setObjectName(QStringLiteral("work_running"));
    const QPushButton* stop =
        box->addButton(RunningWork::tr("Cancel Run"), QMessageBox::AcceptRole);
    QPushButton* keep = box->addButton(RunningWork::tr("Keep Running"), QMessageBox::RejectRole);
    box->setDefaultButton(keep);
    box->setEscapeButton(keep);
    box->exec();
    if (box == nullptr) {
        return false;
    }
    const bool cancel = box->clickedButton() == stop;
    delete box.data();
    return cancel;
}

bool may_close(QWidget& window, RunningWork& work) {
    if (!work.closing_ends_work()) {
        return true;
    }
    const QPointer<QWidget> alive(&window);
    if (!ask_to_cancel_run(window) || alive == nullptr) {
        return false;
    }
    // It may have ended while the question was open.
    if (work.closing_ends_work()) {
        work.end_work();
    }
    return true;
}

} // namespace starbench::app
