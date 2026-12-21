// SPDX-License-Identifier: GPL-3.0-or-later

// The spacing of the program: a few named steps on a grid of 4 pixels, and the rules of where
// each is used. Every margin and spacing of a layout in the program (windows, dialogs, panels,
// forms, the rows of the tools' options) is one of these steps or a sum of them; a place that
// needs a measure of its own names it beside its use and says why. Together they give one
// rhythm: the closer two things belong together, the smaller the step between them.
//
// The steps are pixels at a device pixel ratio of 1, as the program's other measures are (the
// height of a row, the size of a symbol, the width of a frame): the display's scale enlarges
// them, the font does not. A row grows with the font (list_rows.h); the air between rows stays.
//
// The steps and their uses:
//
//   step_1   4   inside a control; between a symbol and its text and between a label and its
//                field in the tight rows of the tools' options; between the rows of settings
//                of a process window; between the lines of a table of figures; between the
//                parts of a window stacked one below the other that belong together (the
//                lines below the settings of a process window, a row of buttons and its
//                list); between the parts of a side panel (its header, list and buttons); the
//                inset of the rows of a list and of a row of controls below it from the
//                panel's edges.
//   step_2   8   between a label and its field and between the controls of one row; between
//                the paragraphs and parts of a dialog; the margin of a window and of a dialog,
//                and the padding of a panel.
//   step_3  12   between the rows of a form; between the columns of a table of figures.
//   step_4  16   between the sections of a window: groups of settings, the columns of a window,
//                and the row of buttons below its contents.
//   step_6  24   between independent blocks, such as the blocks of a dialog that say different
//                things.
//
// The style gives a layout that sets no margins or spacing of its own these steps as well
// (StarbenchStyle::pixelMetric): a window's margin, a panel's padding, and the spacing of
// related controls. form_layout.h builds the windows and forms from them.

#pragma once

#include <array>

namespace starbench::app::spacing {

/// The steps, on a grid of 4 pixels.
inline constexpr int step_1 = 4;
inline constexpr int step_2 = 8;
inline constexpr int step_3 = 12;
inline constexpr int step_4 = 16;
inline constexpr int step_6 = 24;

/// Every step, and none (0), which a layout uses where its parts touch.
inline constexpr std::array<int, 6> steps{0, step_1, step_2, step_3, step_4, step_6};

/// Inside a control, and between the parts of a tight row: a symbol and its text, a label and
/// its field in the options of a tool, the rows of settings of a process window (whose fields'
/// fills set them apart), the lines of a table of figures, the parts of a window stacked one
/// below the other that belong together, the parts of a side panel.
inline constexpr int tight = step_1;
/// The inset of the rows of a list, and of a row of controls below a list, from the edges of
/// their panel.
inline constexpr int list_inset = step_1;
/// Between a label and its field, between the controls of one row, and between the paragraphs
/// and parts of a dialog.
inline constexpr int related = step_2;
/// The padding of a panel: around what a side panel holds besides its list.
inline constexpr int panel_padding = step_2;
/// Before a label in a row of a tool's options, whose controls stand tight: with the row's
/// spacing, a label stands a related step from the control before it.
inline constexpr int option_label_indent = related - tight;
/// Between the rows of a form, and between the columns of a table of figures.
inline constexpr int form_rows = step_3;
/// Around the contents of a window or a dialog: the windows of the processes and tools are
/// panels of their own, and a dialog keeps their measure.
inline constexpr int window_margin = step_2;
/// Between the sections of a window: groups of settings, the columns of a window, and the row
/// of buttons below its contents (which has no margins of its own).
inline constexpr int sections = step_4;
/// Between independent blocks of a dialog.
inline constexpr int blocks = step_6;

/// Whether a measure is one of the steps.
[[nodiscard]] constexpr bool is_step(int measure) {
    for (const int step : steps) {
        if (measure == step) {
            return true;
        }
    }
    return false;
}

} // namespace starbench::app::spacing
