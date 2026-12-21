// SPDX-License-Identifier: GPL-3.0-or-later

// The processes that are applied at once, without a process window: those without parameters
// (applies_at_once), such as Invert. A window would hold nothing to set, only its Apply button.
//
// Each has one action, shared by every menu that lists the process (Process › its group, All
// Processes, Recently Used), so that its shortcut (Ctrl+I for Invert) is shown wherever it is
// listed and belongs to one action. Triggering it applies the process to what processes act on
// in the active image: the active layer's pixels, or its mask with Layer › Edit Mask, through
// the selection, as one step of the history (ImageSession::apply, on the device of the Device
// menu), which Edit › Undo takes back. The session writes the step to the console; the status
// line says what happened. Choosing the process in the tool panel does the same
// (MainWindow::open_entry), and so does dragging it from the tool panel onto an image window,
// which applies it to that image.
//
// The action is disabled while there is no image, while a step runs on the active image and
// where the target rule finds no target (an adjustment layer without a pixel layer below it);
// its tip then says why.

#pragma once

#include <starbench/process.h>

#include <QKeySequence>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>

#include <string_view>
#include <utility>
#include <vector>

class QAction;

namespace starbench::app {

class ImageSession;
class ImageWindow;
class MainWindow;
struct StepResult;

/// Whether choosing the process applies it at once instead of opening its window: it has no
/// parameters and runs no external program (whose window shows its progress and cancels it).
[[nodiscard]] bool applies_at_once(const ProcessDeclaration& declaration);

/// The shortcut of a process applied at once: Ctrl+I for Invert; none for the others.
[[nodiscard]] QKeySequence direct_process_shortcut(std::string_view identifier);

class DirectProcesses : public QObject {
    Q_OBJECT

  public:
    /// The actions of the processes of the engine that are applied at once, on the active image
    /// of window, which must outlive this object.
    explicit DirectProcesses(MainWindow& window);

    /// The action of the process, or null for a process that is not applied at once. Its object
    /// name is the process's identifier, as for every entry of the Process menu.
    [[nodiscard]] QAction* action(const Process& process) const;

    /// Applies the process to the active image, as its action does. Returns false, and says why
    /// in the status line, if there is no image or the session refused.
    bool apply_to_active(const Process& process);
    /// Applies the process to the session's image. Returns false if the session refused.
    bool apply(const Process& process, ImageSession& session);

    /// Brings the actions up to date with the active image; this object does so by itself.
    void update_actions();

  private:
    void active_image_changed(ImageWindow* window);
    void step_finished(QObject* owner, const StepResult& result);
    void step_refused(QObject* owner, const QString& reason);
    /// Why no process can be applied to the active image now; empty if one can.
    [[nodiscard]] QString problem() const;

    MainWindow& window_;
    std::vector<std::pair<const Process*, QAction*>> actions_;
    QPointer<ImageSession> watched_;
    std::vector<QMetaObject::Connection> connections_;
};

} // namespace starbench::app
