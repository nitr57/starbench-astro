// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_icon_handle.h"

#include "icons.h"
#include "process_icon_layer.h"
#include "process_icons.h"

#include <QApplication>
#include <QDrag>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmap>
#include <QPointer>
#include <QToolTip>

#include <span>
#include <utility>

namespace starbench::app {

namespace {

ProcessIconHandle::DragRunner& drag_runner() {
    static ProcessIconHandle::DragRunner runner;
    return runner;
}

QPointer<const ProcessIconHandle>& current_drag() {
    static QPointer<const ProcessIconHandle> handle;
    return handle;
}

} // namespace

ProcessIconHandle::ProcessIconHandle(std::function<ProcessIcon()> make_icon, QWidget* parent)
    : QToolButton(parent), make_icon_(std::move(make_icon)) {
    setObjectName(QStringLiteral("keep_as_icon"));
    setText(tr("Keep as Icon"));
    // Sliders, the mark of a process icon.
    setIcon(line_icon(Icon::sliders));
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setCursor(Qt::OpenHandCursor);
    set_texts(tr("Keeps the process with these settings as an icon on the workspace."),
              Drops::process);
}

QString ProcessIconHandle::drag_text(Drops drops) {
    switch (drops) {
    case Drops::process:
        return tr("Drag it onto the workspace to place the icon there, onto an image to apply "
                  "these settings to it as one step, onto another window of this process to load "
                  "them there, or onto the Layers panel to add them as an adjustment layer.");
    case Drops::files:
        return tr("Drag it onto the workspace to place the icon there; an image refuses it, "
                  "since the command works on files.");
    case Drops::solve:
        return tr("Drag it onto the workspace to place the icon there, or onto an image to solve "
                  "that image with these settings.");
    case Drops::display_stretch:
        return tr("Drag it onto the workspace to place the icon there, or onto an image window "
                  "to give it this display stretch; it makes no step.");
    }
    return {};
}

void ProcessIconHandle::set_texts(const QString& kept, Drops drops) {
    setToolTip(kept + QLatin1Char(' ') + drag_text(drops));
}

const ProcessIconHandle* ProcessIconHandle::dragged() { return current_drag().data(); }

void ProcessIconHandle::set_drag_runner(DragRunner runner) { drag_runner() = std::move(runner); }

QMimeData* ProcessIconHandle::mime_data() const {
    const ProcessIcon icon = make_icon_();
    auto* mime = new QMimeData;
    mime->setData(QString::fromLatin1(process_icon_mime_type),
                  write_process_icons_within_limits(std::span<const ProcessIcon>(&icon, 1)).text);
    mime->setText(icon.name);
    return mime;
}

void ProcessIconHandle::mousePressEvent(QMouseEvent* event) {
    swallow_ = false;
    if (event->button() == Qt::LeftButton) {
        press_ = event->position().toPoint();
    }
    QToolButton::mousePressEvent(event);
}

void ProcessIconHandle::mouseMoveEvent(QMouseEvent* event) {
    if (swallow_) {
        event->accept();
        return;
    }
    if (press_ && (event->buttons() & Qt::LeftButton) != 0 &&
        (event->position().toPoint() - *press_).manhattanLength() >=
            QApplication::startDragDistance()) {
        press_.reset();
        // A drag, not a click: the button does not keep the icon on release.
        setDown(false);
        if (problem_ && !problem_().isEmpty()) {
            // Settings that fail the check are not dragged anywhere: the drag keeps the icon as
            // a click does, and the rest of the press does nothing more.
            swallow_ = true;
            emit clicked(false);
            event->accept();
            return;
        }
        const ProcessIcon icon = make_icon_();
        if (const QString refusal =
                write_process_icons_within_limits(std::span<const ProcessIcon>(&icon, 1)).refusal;
            !refusal.isEmpty()) {
            // An icon the reader would not take whole is not dragged: the button says why.
            swallow_ = true;
            QToolTip::showText(mapToGlobal(event->position().toPoint()), refusal, this);
            emit drag_refused(refusal);
            event->accept();
            return;
        }
        start_drag();
        return;
    }
    QToolButton::mouseMoveEvent(event);
}

void ProcessIconHandle::mouseReleaseEvent(QMouseEvent* event) {
    press_.reset();
    if (swallow_) {
        swallow_ = false;
        // Not down: the button's release makes no click.
        setDown(false);
    }
    QToolButton::mouseReleaseEvent(event);
}

void ProcessIconHandle::start_drag() {
    const ProcessIcon icon = make_icon_();
    auto* drag = new QDrag(this);
    drag->setMimeData(mime_data());
    // The icon as the workspace would draw it, held at its middle: dropped on the workspace it
    // lands where the picture is.
    drag->setPixmap(process_icon_picture(icon, font(), devicePixelRatioF()));
    drag->setHotSpot(
        QPoint(ProcessIcons::icon_size.width() / 2, ProcessIcons::icon_size.height() / 2));
    current_drag() = this;
    if (drag_runner()) {
        drag_runner()(*drag);
        drag->deleteLater();
    } else {
        // Escape cancels the drag; Qt deletes the drag object when the drag has ended.
        drag->exec(Qt::CopyAction, Qt::CopyAction);
    }
    current_drag() = nullptr;
}

} // namespace starbench::app
