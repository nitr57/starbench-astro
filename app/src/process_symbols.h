// SPDX-License-Identifier: GPL-3.0-or-later

// The symbols of the processes: one line drawing for each process of the engine, and for each
// command that the tool panel lists among them (process_catalogue.h), keyed by the process's or
// command's identifier, in the hand of the program's icons (icons.h): the same grid of 16 units,
// lines 1.4 units wide with round caps and joins, solids only where they must be, placed on the
// device's pixels at 16 pixels, coloured by the caller. Each pictures what the process does, not
// a word: a tone curve in its square for Curves, a bell curve for Gaussian Blur, crop marks for
// Crop. The processes of one group of the tool panel share a way of being drawn (the stretches a
// histogram or a transfer curve, the noise and detail processes a profile of brightness along a
// row of pixels, the commands on channels a colour image as a rectangle and one-channel images as
// solid tiles), and a bridge to an external tool has a picture of its own purpose, different
// from the built-in process of the same purpose, with one common mark, an arrow leaving at the
// top right, that says that another program does the work; no symbol imitates a product's mark.
// A process without a symbol of its own gets the sliders of Icon::sliders.
//
// draw_process_symbol() draws a symbol in a given colour, for code that paints itself (the
// process icons on the workspace); process_symbol_icon() makes a QIcon whose engine draws it in
// the ink that icon_ink() gives for the mode and state, as line_icon() does, for the rows of the
// tool panel and the entries of the Process menu.

#pragma once

#include <QColor>
#include <QIcon>
#include <QRectF>

#include <span>
#include <string_view>

class QPainter;

namespace starbench::app {

/// The identifiers of the processes and commands that have a symbol of their own, in the order of
/// the groups of the tool panel.
[[nodiscard]] std::span<const std::string_view> process_symbol_identifiers();

/// Whether the process has a symbol of its own.
[[nodiscard]] bool has_process_symbol(std::string_view identifier);

/// Whether the symbol carries the mark of an external tool.
[[nodiscard]] bool process_symbol_marks_external_tool(std::string_view identifier);

/// Draws the symbol of the process in the largest square centred in box, in the colour ink (its
/// alpha included), as draw_icon() draws an icon; the sliders for a process without a symbol of
/// its own. The painter's state is kept.
void draw_process_symbol(QPainter& painter, std::string_view identifier, const QRectF& box,
                         const QColor& ink);

/// The symbol as a QIcon, in the ink of icon_ink() for the application's palette.
[[nodiscard]] QIcon process_symbol_icon(std::string_view identifier);

} // namespace starbench::app
