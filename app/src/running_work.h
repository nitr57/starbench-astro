// SPDX-License-Identifier: GPL-3.0-or-later

// Work that ends with the window it runs in, and the question before it is cancelled.
//
// A tool window that runs work of its own (Preprocessing, the windows that work on frame files,
// the measurements of many files) cancels it when it closes. It says so as a RunningWork, and asks
// in its closeEvent with may_close. Its frame closes it before itself (FloatingProcessWindow::
// closeEvent), as the workspace does with a minimised window, so the question comes however the
// window is closed. Where several windows close together (Close All Process Windows, quitting),
// the main window asks once for all of them and cancels the work first, after which they close
// without a question of their own (MainWindow::confirm_discard).
//
// What starts by itself while a window is open and follows the image (Statistics, the maps of Star
// Measurement, Aberration Inspector and Field Illumination) is no such work: it starts again with
// the window. Neither is a step on an image, which goes on without the window that started it.

#pragma once

#include <QCoreApplication>

class QWidget;

namespace starbench::app {

class RunningWork {
    Q_DECLARE_TR_FUNCTIONS(starbench::app::RunningWork)

  public:
    RunningWork() = default;
    virtual ~RunningWork() = default;
    RunningWork(const RunningWork&) = delete;
    RunningWork& operator=(const RunningWork&) = delete;
    RunningWork(RunningWork&&) = delete;
    RunningWork& operator=(RunningWork&&) = delete;

    /// Whether work is under way that the user started and that closing the window cancels; false
    /// again once it has been cancelled.
    [[nodiscard]] virtual bool closing_ends_work() const = 0;
    /// Cancels that work because the window closes; nothing if there is none.
    virtual void end_work() = 0;
};

/// Whether the user wants the run of the window (named by its title) cancelled; Keep Running is
/// the default and the answer to Escape. Also no if the window goes while the question is open.
[[nodiscard]] bool ask_to_cancel_run(QWidget& window);

/// Whether the window may close: yes without a question if closing ends no work, else as the user
/// says, and then the work is cancelled, if it still runs. After a no the window may be gone.
[[nodiscard]] bool may_close(QWidget& window, RunningWork& work);

} // namespace starbench::app
