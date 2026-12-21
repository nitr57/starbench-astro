// SPDX-License-Identifier: GPL-3.0-or-later

// The Debayer window (Process › Preprocessing › Debayer, a command of the process catalogue,
// process_catalogue.h): makes the raw frames of a one-shot colour camera into colour images
// (debayer_frames, starbench/debayer.h), each written into the output folder, or the active
// image into a new unsaved image (Apply to Active Image). The window is a FrameBatchWindow
// (frame_batch_window.h), which describes its parts; its options are those of
// debayer_declaration(): the method, the Bayer pattern, what is written and how.

#pragma once

#include "frame_batch_window.h"

namespace starbench::app {

/// The options of Debayer, as its window shows them and a process icon keeps them.
[[nodiscard]] const ProcessDeclaration& debayer_declaration();

class DebayerWindow : public FrameBatchWindow {
    Q_OBJECT

  public:
    /// pool runs the work; log is the program's console; store keeps the options (none: the
    /// window starts with the defaults and keeps nothing).
    DebayerWindow(QThreadPool& pool, Log& log, QSettings* store = nullptr,
                  QWidget* parent = nullptr);

  protected:
    [[nodiscard]] BatchWork batch_work() const override;
    [[nodiscard]] ImageWork image_work() const override;
};

} // namespace starbench::app
