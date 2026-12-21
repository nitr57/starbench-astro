// SPDX-License-Identifier: GPL-3.0-or-later

// The program's identity, drawn by the program: the mark "Profil" (the brightness profile of a
// star, a bell curve on a baseline with the star as a point of light on its peak) and the
// lock-up of the mark with the name "starbench" and the descriptor "astro". They are drawn from
// the path data of branding_drawing.h, made from the drawings in packaging/icons, so that they
// are sharp at every size and pixel ratio. The background of the empty workspace
// (workspace_background.h) and the start picture (start_picture.h) use them, and any other
// window that shows the logo can.

#pragma once

#include <QColor>
#include <QRectF>

class QPainter;

namespace starbench::app {

/// The colours of the lock-up's parts.
struct LockupColours {
    QColor profile;
    QColor star;
    QColor name;
    QColor descriptor;
};

/// The logo's own colours, those of logo-on-dark.svg (teal, a white with a trace of teal); they
/// are the identity's and do not follow the accent, as the program's icon keeps its own.
[[nodiscard]] LockupColours logo_colours();

/// Width over height of the lock-up's drawing.
[[nodiscard]] double lockup_aspect();

/// The rectangle the lock-up takes when it is drawn at the height, centred on the point.
[[nodiscard]] QRectF lockup_rect(QPointF centre, double height);

/// How the mark of the lock-up is drawn.
enum class MarkLight {
    /// The line and the star alone, in the colours given.
    flat,
    /// As the large application icon shows it: with the light under the curve and the glow
    /// around the star in the icon's own colours, behind the line and the star. The glow
    /// reaches a little beyond the top of the lock-up's rectangle.
    glowing,
};

/// Draws the lock-up, the mark and "starbench astro", as large as fits into area, centred in it.
void paint_lockup(QPainter& painter, const QRectF& area, const LockupColours& colours,
                  MarkLight light = MarkLight::flat);

} // namespace starbench::app
