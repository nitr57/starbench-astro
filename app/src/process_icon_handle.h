// SPDX-License-Identifier: GPL-3.0-or-later

// The button Keep as Icon of every window that keeps its settings as a process icon: the process
// windows and the windows of the commands whose settings icons keep (command_icons.h:
// Calibration, Cosmetic Correction, Debayer, Star Alignment, Local Normalisation, Integration,
// Drizzle, Plate Solve and Display Stretch). One class for all of them, so that each window's
// button behaves alike.
//
// A click (a press and a release without moving the drag distance, or the keyboard) keeps the
// icon in a free place of the workspace: the window connects the button's clicked signal.
// Dragged past the drag distance, the button carries the icon as an icon dragged on the workspace
// is carried: the same data (the icon in the file format of process icons, mime_data), handled
// by the same drop code (ProcessIconLayer::drop, ProcessIconWorkspace::drop), so that every
// target treats it as an icon with these settings that does not exist on the workspace:
// - the workspace makes the icon where it is dropped;
// - an image window applies it to its image as one step of its history (an icon of a command
//   that works on files is refused with the message its icons give, one of Plate Solve solves
//   the image, one of Display Stretch sets the window's display stretch);
// - the panel of the icons (process_icon_panel.h) makes it in a free place;
// - another process window of the same process (or of the other process of a shared window)
//   or the window of the same command loads the settings there;
// - anywhere else, the window of the button itself included, and after Escape, nothing happens.
// The pointer carries the icon as the workspace would draw it. While the settings fail the
// process's check (set_problem_source), a drag starts nothing: it keeps the icon as a click does,
// with the click's message, and nothing is dropped. An icon beyond a limit of the reader of icon
// files (a list of more files than it reads) is not dragged either: the button says which limit,
// and nothing is written.

#pragma once

#include "process_icon_file.h"

#include <QPoint>
#include <QToolButton>

#include <functional>
#include <optional>

class QDrag;
class QMimeData;

namespace starbench::app {

class ProcessIconHandle : public QToolButton {
    Q_OBJECT

  public:
    /// What the places a drag of the button reaches do with it, for its texts.
    enum class Drops {
        /// A process: an image applies it, another window of the process takes its settings.
        process,
        /// A command that works on files: an image refuses it.
        files,
        /// Plate Solve: an image is solved.
        solve,
        /// Display Stretch: an image window takes the display stretch, as no step.
        display_stretch,
    };

    /// make_icon gives the icon as it is now. The tooltip is that of a process window.
    explicit ProcessIconHandle(std::function<ProcessIcon()> make_icon, QWidget* parent = nullptr);

    /// The icon as it is now: the process with the window's settings and choices.
    [[nodiscard]] ProcessIcon icon() const { return make_icon_(); }
    /// The data a drag of the handle carries: the icon in the file format of process icons.
    [[nodiscard]] QMimeData* mime_data() const;

    /// The sentences that say where the button can be dragged and what each place does, for the
    /// tooltip and the explanation of a window (help_tip.h).
    [[nodiscard]] static QString drag_text(Drops drops);
    /// Sets the tooltip: kept, what a click keeps, followed by drag_text.
    void set_texts(const QString& kept, Drops drops);

    /// The reason the settings fail the process's check, empty while they pass; a drag starts
    /// only while they pass.
    void set_problem_source(std::function<QString()> problem) { problem_ = std::move(problem); }

    /// The handle whose drag runs now, or null: a window does not take the drop of its own.
    [[nodiscard]] static const ProcessIconHandle* dragged();

    /// Runs a drag and returns the action it ended with; QDrag::exec unless set otherwise.
    /// Tests set their own, which deliver the drop as Qt would and return.
    using DragRunner = std::function<Qt::DropAction(QDrag& drag)>;
    static void set_drag_runner(DragRunner runner);

  signals:
    /// A drag did not start: the icon holds more than a file of process icons may (reason says
    /// which limit, write_process_icons_within_limits). The button shows reason by the pointer.
    void drag_refused(const QString& reason);

  protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

  private:
    void start_drag();

    std::function<ProcessIcon()> make_icon_;
    std::function<QString()> problem_;
    std::optional<QPoint> press_;
    /// The rest of a press that became neither a click nor a drag goes nowhere.
    bool swallow_ = false;
};

} // namespace starbench::app
