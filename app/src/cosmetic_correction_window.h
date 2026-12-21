// SPDX-License-Identifier: GPL-3.0-or-later

// The Cosmetic Correction window (Process › Preprocessing › Cosmetic Correction, a command of
// the process catalogue, process_catalogue.h): replaces the defective pixels of frames (hot,
// cold and dead pixels, defective columns and rows) by the median of their neighbours
// (cosmetic_correct_frames, starbench/cosmetic_correction.h), each result written into the output
// folder, or those of the active image into a new unsaved image (Apply to Active Image). The
// defects come from the source files (a master dark, a defect map, a defect list), fields of the
// window that a process icon keeps, and from detection in each frame. The window is a
// FrameBatchWindow (frame_batch_window.h), which describes its parts; its options are those of
// cosmetic_correction_declaration().

#pragma once

#include "frame_batch_window.h"

namespace starbench::app {

/// The options of Cosmetic Correction, as its window shows them and a process icon keeps them.
[[nodiscard]] const ProcessDeclaration& cosmetic_correction_declaration();

class CosmeticCorrectionWindow : public FrameBatchWindow {
    Q_OBJECT

  public:
    /// pool runs the work; log is the program's console; store keeps the options and the fields
    /// (none: the window starts with the defaults and keeps nothing).
    CosmeticCorrectionWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                             QWidget* parent = nullptr);

  protected:
    [[nodiscard]] QString command_problem() const override;
    [[nodiscard]] BatchWork batch_work() const override;
    [[nodiscard]] ImageWork image_work() const override;
};

} // namespace starbench::app
