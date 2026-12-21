// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <starbench/brush.h>

#include <QPointF>
#include <Qt>

#include <algorithm>
#include <cmath>

namespace starbench::app {

/// Keyboard steps shared by the layer and process mask brushes.
inline constexpr double brush_size_factor = 1.25;
inline constexpr double brush_hardness_step = 0.25;

/// Round to the precision of the size field. Small brushes still move by at least one step.
inline double scaled_brush_diameter(double diameter, double factor, double units_per_pixel) {
    const double rounded = std::round(diameter * factor * units_per_pixel) / units_per_pixel;
    if (rounded == diameter) {
        return diameter + (factor > 1.0 ? 1.0 : -1.0) / units_per_pixel;
    }
    return rounded;
}

/// Alt+drag keeps the outline at the press and chooses one axis after eight screen pixels.
struct BrushAdjustment {
    Qt::MouseButton button = Qt::NoButton;
    QPointF start;
    Brush before;
    enum class Axis { none, size, hardness } axis = Axis::none;
    bool cancelled = false;

    /// False while the pointer is still too close to the press to choose an axis.
    bool update(Brush& brush, QPointF position, double pixels, double units_per_pixel) {
        const QPointF moved = position - start;
        if (axis == Axis::none) {
            if (std::max(std::abs(moved.x()), std::abs(moved.y())) < 8.0) {
                return false;
            }
            axis = std::abs(moved.x()) >= std::abs(moved.y()) ? Axis::size : Axis::hardness;
        }
        brush.diameter = before.diameter;
        brush.hardness = before.hardness;
        if (axis == Axis::size) {
            // The edge of the outline follows the pointer at any zoom.
            const double on_screen = before.diameter * pixels + 2.0 * moved.x();
            const double diameter =
                std::clamp(on_screen / pixels, smallest_brush_diameter, largest_brush_diameter);
            brush.diameter = std::round(diameter * units_per_pixel) / units_per_pixel;
        } else {
            // The full hardness range spans 200 screen pixels. Up is softer.
            const double hardness = before.hardness + moved.y() / 200.0;
            brush.hardness = std::round(std::clamp(hardness, 0.0, 1.0) * 100.0) / 100.0;
        }
        return true;
    }
};

} // namespace starbench::app
