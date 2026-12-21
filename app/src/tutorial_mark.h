// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "style.h"

#include <QPainter>

namespace starbench::app {

/// A dark rim separates the gold from light surfaces and primary buttons. The centre
/// stays clear so the state of a switch or a title bar cell remains legible.
inline void paint_tutorial_mark(QPainter& painter, const QRect& area) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    const QRectF frame = QRectF(area).adjusted(2, 2, -2, -2);
    painter.setPen(QPen(level_swatch_colour(0.0), 4));
    painter.drawRoundedRect(frame, 3, 3);
    painter.setPen(QPen(hue_swatch_colour(47.0, 0.82), 2));
    painter.drawRoundedRect(frame, 3, 3);
    painter.restore();
}

} // namespace starbench::app
