// SPDX-License-Identifier: GPL-3.0-or-later

// The interface font. The program carries its own (Inter, in the weights regular, medium,
// semibold and bold, see app/fonts) in its resources, so that it looks the same on every system
// and its layouts are checked with the font the user sees. The size stays the one the system
// suggests.

#pragma once

#include <QString>

class QApplication;

namespace starbench::app {

/// The family name of the font that comes with the program.
[[nodiscard]] QString program_font_family();

/// Registers the font that comes with the program and makes it the font of the application, at
/// the size the application had. Returns whether all its files were registered; if not, the
/// application keeps its font.
bool apply_program_font(QApplication& application);

} // namespace starbench::app
