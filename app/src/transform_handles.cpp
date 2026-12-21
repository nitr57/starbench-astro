// SPDX-License-Identifier: GPL-3.0-or-later

#include "transform_handles.h"

#include <QLineF>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace starbench::app {

namespace {

/// The step of the angle with Shift, in degrees.
constexpr double angle_step = 15.0;

/// Rounds to a multiple of unit.
double rounded(double value, double unit) { return std::round(value / unit) * unit; }

/// The cosine and the sine of an angle in degrees, exact at multiples of 90 degrees as the
/// engine takes them.
struct Turn {
    double cos = 1.0;
    double sin = 0.0;
};

Turn turn_of(double degrees) {
    double angle = std::fmod(degrees, 360.0);
    if (angle < 0.0) {
        angle += 360.0;
    }
    if (angle == 0.0 || angle >= 360.0) {
        return {1.0, 0.0};
    }
    if (angle == 90.0) {
        return {0.0, 1.0};
    }
    if (angle == 180.0) {
        return {-1.0, 0.0};
    }
    if (angle == 270.0) {
        return {0.0, -1.0};
    }
    const double radians = angle * std::numbers::pi / 180.0;
    return {std::cos(radians), std::sin(radians)};
}

/// The vector v turned by the angle: R(a) v, clockwise as the image is shown (y downwards).
QPointF turned(const Turn& turn, QPointF v) {
    return {v.x() * turn.cos - v.y() * turn.sin, v.x() * turn.sin + v.y() * turn.cos};
}

/// The vector v turned back: R(-a) v.
QPointF turned_back(const Turn& turn, QPointF v) {
    return {v.x() * turn.cos + v.y() * turn.sin, -v.x() * turn.sin + v.y() * turn.cos};
}

QPointF point_of(ShapePoint point) { return {point.x, point.y}; }

/// T(q) of the transform about the pivot c.
QPointF mapped(const LayerTransform& transform, QPointF pivot, QPointF q) {
    const Turn turn = turn_of(transform.rotation);
    const QPointF scaled((q.x() - pivot.x()) * transform.scale_x,
                         (q.y() - pivot.y()) * transform.scale_y);
    return pivot + turned(turn, scaled) + QPointF(transform.dx, transform.dy);
}

/// T^-1(p) of the transform about the pivot c.
QPointF unmapped(const LayerTransform& transform, QPointF pivot, QPointF p) {
    const Turn turn = turn_of(transform.rotation);
    const QPointF back = turned_back(turn, p - pivot - QPointF(transform.dx, transform.dy));
    return pivot + QPointF(back.x() / transform.scale_x, back.y() / transform.scale_y);
}

/// A scale with its magnitude within the limits; 0 keeps the sign of fallback.
double limited_scale(double scale, double fallback) {
    const double sign = scale > 0.0 || (scale == 0.0 && fallback > 0.0) ? 1.0 : -1.0;
    const double magnitude = std::clamp(std::abs(scale), smallest_layer_scale, largest_layer_scale);
    return sign * rounded(magnitude, 1e-4);
}

/// An angle in degrees brought into (-180, 180].
double normalised_angle(double degrees) {
    double angle = std::fmod(degrees, 360.0);
    if (angle > 180.0) {
        angle -= 360.0;
    } else if (angle <= -180.0) {
        angle += 360.0;
    }
    return angle;
}

LayerTransform moved(const TransformDrag& drag, QPointF point, bool constrain) {
    const QPointF delta = point - drag.press;
    double x = std::round(delta.x());
    double y = std::round(delta.y());
    if (constrain) {
        if (std::abs(x) >= std::abs(y)) {
            y = 0.0;
        } else {
            x = 0.0;
        }
    }
    LayerTransform result = drag.start;
    result.dx = drag.start.dx + x;
    result.dy = drag.start.dy + y;
    return result;
}

LayerTransform scaled(const TransformDrag& drag, QPointF point, bool proportional,
                      std::size_t width, std::size_t height) {
    const LayerTransform& start = drag.start;
    const auto index = static_cast<std::size_t>(drag.target.handle);
    const double fx = transform_handle_fractions[index][0];
    const double fy = transform_handle_fractions[index][1];
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    const QPointF pivot = point_of(transform_pivot(start, width, height));
    // The opposite handle stays where it is; the handle follows the pointer along the layer's
    // own axes.
    const QPointF anchor((1.0 - fx) * w, (1.0 - fy) * h);
    const QPointF handle(fx * w, fy * h);
    const QPointF fixed = mapped(start, pivot, anchor);
    const Turn turn = turn_of(start.rotation);
    const QPointF along = turned_back(turn, point - fixed);
    const QPointF span = handle - anchor;
    double sx = start.scale_x;
    double sy = start.scale_y;
    if (fx != 0.5) {
        sx = along.x() / span.x();
    }
    if (fy != 0.5) {
        sy = along.y() / span.y();
    }
    if (proportional) {
        double factor = 1.0;
        if (fx != 0.5 && fy != 0.5) {
            // The projection on the diagonal through the handle as it was.
            const QPointF diagonal(start.scale_x * span.x(), start.scale_y * span.y());
            const double length = QPointF::dotProduct(diagonal, diagonal);
            factor = length > 0.0 ? QPointF::dotProduct(along, diagonal) / length : 1.0;
        } else if (fx != 0.5) {
            factor = sx / start.scale_x;
        } else {
            factor = sy / start.scale_y;
        }
        sx = start.scale_x * factor;
        sy = start.scale_y * factor;
    }
    LayerTransform result = start;
    result.scale_x = limited_scale(sx, start.scale_x);
    result.scale_y = limited_scale(sy, start.scale_y);
    // The move that keeps the opposite handle where it was: T'(anchor) = T(anchor).
    const QPointF kept = turned(turn, QPointF((anchor.x() - pivot.x()) * result.scale_x,
                                              (anchor.y() - pivot.y()) * result.scale_y));
    const QPointF move = fixed - pivot - kept;
    result.dx = rounded(move.x(), 0.01);
    result.dy = rounded(move.y(), 0.01);
    return result;
}

LayerTransform rotated(const TransformDrag& drag, QPointF point, bool constrain, std::size_t width,
                       std::size_t height) {
    const QPointF centre = transform_pivot_marker(drag.start, width, height);
    const QPointF from = drag.press - centre;
    const QPointF to = point - centre;
    LayerTransform result = drag.start;
    if ((from.x() == 0.0 && from.y() == 0.0) || (to.x() == 0.0 && to.y() == 0.0)) {
        return result;
    }
    // With y downwards, a growing angle of atan2 turns clockwise as the image is shown.
    const double turned_by =
        (std::atan2(to.y(), to.x()) - std::atan2(from.y(), from.x())) * 180.0 / std::numbers::pi;
    double angle = normalised_angle(drag.start.rotation + turned_by);
    angle = constrain ? rounded(angle, angle_step) : rounded(angle, 0.01);
    // Adding 0 turns -0 into 0.
    result.rotation = normalised_angle(angle) + 0.0;
    return result;
}

} // namespace

std::array<QPointF, 8> transform_handles(const LayerTransform& transform, std::size_t width,
                                         std::size_t height) {
    const QPointF pivot = point_of(transform_pivot(transform, width, height));
    std::array<QPointF, 8> handles;
    for (std::size_t i = 0; i < handles.size(); ++i) {
        handles[i] =
            mapped(transform, pivot,
                   QPointF(transform_handle_fractions[i][0] * static_cast<double>(width),
                           transform_handle_fractions[i][1] * static_cast<double>(height)));
    }
    return handles;
}

QPointF transform_pivot_marker(const LayerTransform& transform, std::size_t width,
                               std::size_t height) {
    return point_of(transform_pivot(transform, width, height)) +
           QPointF(transform.dx, transform.dy);
}

TransformTarget transform_target_at(const LayerTransform& transform, std::size_t width,
                                    std::size_t height, QPointF widget_point,
                                    const std::function<QPointF(QPointF)>& to_widget,
                                    double reach) {
    if (QLineF(to_widget(transform_pivot_marker(transform, width, height)), widget_point)
            .length() <= reach) {
        return {TransformGrip::pivot, -1};
    }
    const std::array<QPointF, 8> handles = transform_handles(transform, width, height);
    int nearest = -1;
    double distance = reach;
    for (std::size_t i = 0; i < handles.size(); ++i) {
        const double length = QLineF(to_widget(handles[i]), widget_point).length();
        if (length <= distance) {
            distance = length;
            nearest = static_cast<int>(i);
        }
    }
    if (nearest >= 0) {
        return {TransformGrip::scale, nearest};
    }
    QPolygonF frame;
    for (std::size_t i = 0; i < handles.size(); i += 2) {
        frame << to_widget(handles[i]);
    }
    if (frame.containsPoint(widget_point, Qt::OddEvenFill)) {
        return {TransformGrip::move, -1};
    }
    return {TransformGrip::rotate, -1};
}

LayerTransform with_pivot(const LayerTransform& transform, std::optional<ShapePoint> pivot,
                          std::size_t width, std::size_t height) {
    LayerTransform result = transform;
    result.pivot = pivot;
    const QPointF before = point_of(transform_pivot(transform, width, height));
    const QPointF after = point_of(transform_pivot(result, width, height));
    const QPointF difference = before - after;
    const QPointF kept =
        turned(turn_of(transform.rotation),
               QPointF(difference.x() * transform.scale_x, difference.y() * transform.scale_y));
    result.dx = rounded(transform.dx + difference.x() - kept.x(), 0.01);
    result.dy = rounded(transform.dy + difference.y() - kept.y(), 0.01);
    return result;
}

LayerTransform dragged_transform(const TransformDrag& drag, QPointF point, bool constrain,
                                 bool keep_proportions, std::size_t width, std::size_t height) {
    switch (drag.target.grip) {
    case TransformGrip::move:
        return moved(drag, point, constrain);
    case TransformGrip::scale:
        if (drag.target.handle < 0 ||
            drag.target.handle >= static_cast<int>(transform_handle_fractions.size())) {
            break;
        }
        return scaled(drag, point, constrain || keep_proportions, width, height);
    case TransformGrip::rotate:
        return rotated(drag, point, constrain, width, height);
    case TransformGrip::pivot: {
        // The point of the layer under the pointer, where the layer is now.
        const QPointF pivot = point_of(transform_pivot(drag.start, width, height));
        const QPointF under = unmapped(drag.start, pivot, point);
        return with_pivot(drag.start,
                          ShapePoint{rounded(under.x(), 0.01), rounded(under.y(), 0.01)}, width,
                          height);
    }
    case TransformGrip::none:
        break;
    }
    return drag.start;
}

Qt::CursorShape scale_cursor(QPointF centre, QPointF handle) {
    const QPointF direction = handle - centre;
    if (direction.x() == 0.0 && direction.y() == 0.0) {
        return Qt::SizeAllCursor;
    }
    // The angle of the line on the screen, y downwards, folded into 0 to 180 degrees.
    double angle = std::atan2(direction.y(), direction.x()) * 180.0 / std::numbers::pi;
    if (angle < 0.0) {
        angle += 180.0;
    }
    if (angle < 22.5 || angle >= 157.5) {
        return Qt::SizeHorCursor;
    }
    if (angle < 67.5) {
        // Down and to the right on the screen: a line like a backslash.
        return Qt::SizeFDiagCursor;
    }
    if (angle < 112.5) {
        return Qt::SizeVerCursor;
    }
    return Qt::SizeBDiagCursor;
}

} // namespace starbench::app
