// SPDX-License-Identifier: GPL-3.0-or-later

#include "direct_processes.h"

#include "compute_devices.h"
#include "file_io.h"
#include "image_session.h"
#include "image_window.h"
#include "main_window.h"
#include "process_catalogue.h"
#include "process_symbols.h"
#include "status_line.h"
#include "tool_panel.h"

#include <QAction>

namespace starbench::app {

namespace {

/// How long a message stays in the status line, in ms.
constexpr int message_milliseconds = 10000;

} // namespace

bool applies_at_once(const ProcessDeclaration& declaration) {
    // A script always opens its window: it asks for the allowance and shows the progress.
    return declaration.parameters.empty() && declaration.external_tool.empty() &&
           declaration.script.empty();
}

QKeySequence direct_process_shortcut(std::string_view identifier) {
    // Ctrl+Shift+I is View › Process Icons in Front; the Selection menu's Invert Selection has
    // no shortcut.
    if (identifier == "invert") {
        return QKeySequence(Qt::CTRL | Qt::Key_I);
    }
    return {};
}

DirectProcesses::DirectProcesses(MainWindow& window) : QObject(&window), window_(window) {
    for (const Process* process : all_processes()) {
        const ProcessDeclaration& declaration = process->declaration();
        if (!applies_at_once(declaration)) {
            continue;
        }
        auto* action = new QAction(process_symbol_icon(declaration.identifier),
                                   to_qstring(declaration.label), this);
        action->setObjectName(to_qstring(declaration.identifier));
        action->setShortcut(direct_process_shortcut(declaration.identifier));
        // The summary, as the tool panel shows it, and what the action acts on, which keeps it
        // apart from the commands that invert the selection or a mask in their own menus.
        action->setStatusTip(
            to_qstring(declaration.summary) + QLatin1Char(' ') +
            tr("Applied at once to the active layer of the active image, or to its mask with "
               "Layer › Edit Mask, where the selection selects."));
        connect(action, &QAction::triggered, this, [this, process] { apply_to_active(*process); });
        // Also part of the main window, so that its shortcut works before a menu lists it.
        window_.addAction(action);
        actions_.emplace_back(process, action);
    }
    connect(&window_, &MainWindow::active_image_changed, this,
            &DirectProcesses::active_image_changed);
    active_image_changed(window_.active_image_window());
}

QAction* DirectProcesses::action(const Process& process) const {
    for (const auto& [listed, action] : actions_) {
        if (listed == &process) {
            return action;
        }
    }
    return nullptr;
}

bool DirectProcesses::apply_to_active(const Process& process) {
    ImageWindow* window = window_.active_image_window();
    if (window == nullptr) {
        window_.status_line().showMessage(
            tr("There is no image to apply %1 to. Open an image first.")
                .arg(to_qstring(process.declaration().label)),
            message_milliseconds);
        return false;
    }
    return apply(process, window->session());
}

bool DirectProcesses::apply(const Process& process, ImageSession& session) {
    // What the session reports about the step goes to the status line; the session writes it to
    // the console itself.
    connect(&session, &ImageSession::step_finished, this, &DirectProcesses::step_finished,
            Qt::UniqueConnection);
    connect(&session, &ImageSession::step_refused, this, &DirectProcesses::step_refused,
            Qt::UniqueConnection);
    window_.tool_panel().note_used(process);
    return session.apply(this, process, process.default_parameters(), window_.devices().current());
}

void DirectProcesses::active_image_changed(ImageWindow* window) {
    for (const auto& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    watched_ = window != nullptr ? &window->session() : nullptr;
    if (watched_) {
        for (const auto signal :
             {&ImageSession::history_changed, &ImageSession::active_layer_changed}) {
            connections_.push_back(
                connect(watched_.data(), signal, this, &DirectProcesses::update_actions));
        }
        connections_.push_back(connect(watched_.data(), &ImageSession::busy_changed, this,
                                       &DirectProcesses::update_actions));
    }
    update_actions();
}

QString DirectProcesses::problem() const {
    const ImageSession* session = watched_.data();
    if (session == nullptr) {
        return tr("No image is open. Open an image first.");
    }
    if (session->busy()) {
        return tr("%1 is busy: %2. Wait until it has finished.")
            .arg(session->name(), session->busy_text());
    }
    return no_target_reason(session->document());
}

void DirectProcesses::update_actions() {
    const QString reason = problem();
    for (const auto& [process, action] : actions_) {
        action->setEnabled(reason.isEmpty());
        action->setToolTip(reason.isEmpty() ? action->statusTip() : reason);
    }
}

void DirectProcesses::step_finished(QObject* owner, const StepResult& result) {
    if (owner == this) {
        window_.status_line().showMessage(result.message, message_milliseconds);
    }
}

void DirectProcesses::step_refused(QObject* owner, const QString& reason) {
    if (owner == this) {
        window_.status_line().showMessage(reason, message_milliseconds);
    }
}

} // namespace starbench::app
