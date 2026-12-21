// SPDX-License-Identifier: GPL-3.0-or-later

#include "crop_frame.h"

#include "transform_handles.h"

#include <starbench/geometry.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <variant>

namespace starbench::app {

namespace {

constexpr double degree = std::numbers::pi / 180.0;

double hundredths(double value) { return std::round(value * 100.0) / 100.0; }

/// The angle in (-180, 180].
double normalised(double degrees) {
    double angle = std::remainder(degrees, 360.0);
    if (angle <= -180.0) {
        angle += 360.0;
    }
    return angle;
}

/// The anticlockwise angle on the screen (y downwards) of the direction from centre to point, in
/// degrees.
double direction(QPointF centre, QPointF point) {
    return std::atan2(-(point.y() - centre.y()), point.x() - centre.x()) / degree;
}

/// Whether the point lies inside the polygon (in any order of its corners, convex).
bool inside(const std::array<QPointF, 4>& corners, QPointF point) {
    int sign = 0;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const QPointF a = corners[i];
        const QPointF b = corners[(i + 1) % corners.size()];
        const double cross =
            (b.x() - a.x()) * (point.y() - a.y()) - (b.y() - a.y()) * (point.x() - a.x());
        const int side = cross > 0.0 ? 1 : (cross < 0.0 ? -1 : 0);
        if (side == 0) {
            continue;
        }
        if (sign == 0) {
            sign = side;
        } else if (side != sign) {
            return false;
        }
    }
    return true;
}

double distance(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

} // namespace

QPointF CropFrame::point_at(double u, double v) const {
    const double c = std::cos(angle * degree);
    const double s = std::sin(angle * degree);
    // Turned anticlockwise on the screen, whose y points down.
    return {centre.x() + c * u + s * v, centre.y() - s * u + c * v};
}

QPointF CropFrame::local(QPointF point) const {
    const double c = std::cos(angle * degree);
    const double s = std::sin(angle * degree);
    const double dx = point.x() - centre.x();
    const double dy = point.y() - centre.y();
    return {c * dx - s * dy, s * dx + c * dy};
}

std::array<QPointF, 4> CropFrame::corners() const {
    const double u = width / 2.0;
    const double v = height / 2.0;
    return {point_at(-u, -v), point_at(u, -v), point_at(u, v), point_at(-u, v)};
}

std::array<QPointF, 8> CropFrame::handles() const {
    std::array<QPointF, 8> result;
    for (std::size_t i = 0; i < result.size(); ++i) {
        const auto& fraction = transform_handle_fractions[i];
        result[i] = point_at((fraction[0] - 0.5) * width, (fraction[1] - 0.5) * height);
    }
    return result;
}

std::optional<CropFrame> crop_frame(const ParameterSet& parameters, std::size_t width,
                                    std::size_t height) {
    if (width == 0 || height == 0) {
        return std::nullopt;
    }
    std::variant<GeometryPlan, std::string> plan;
    try {
        plan = geometry_plan(parameters, {width, height, 1});
    } catch (const std::exception&) {
        return std::nullopt;
    }
    const auto* found = std::get_if<GeometryPlan>(&plan);
    if (found == nullptr) {
        return std::nullopt;
    }
    CropFrame frame;
    if (parameters.choice("mode") == "turned") {
        frame.centre = {parameters.real("centre_x"), parameters.real("centre_y")};
        const std::int64_t w = parameters.integer("turned_width");
        const std::int64_t h = parameters.integer("turned_height");
        frame.width = w == 0 ? static_cast<double>(width) : static_cast<double>(w);
        frame.height = h == 0 ? static_cast<double>(height) : static_cast<double>(h);
        frame.angle = parameters.real("angle");
        return frame;
    }
    // Upright: the outline's top left and bottom right corners.
    const auto outline = found->outline();
    const double left = std::min(outline[0].x, outline[2].x);
    const double right = std::max(outline[0].x, outline[2].x);
    const double top = std::min(outline[0].y, outline[2].y);
    const double bottom = std::max(outline[0].y, outline[2].y);
    frame.centre = {(left + right) / 2.0, (top + bottom) / 2.0};
    frame.width = right - left;
    frame.height = bottom - top;
    return frame;
}

ParameterSet crop_parameters_for(const ParameterSet& base, const CropFrame& frame,
                                 std::size_t width, std::size_t height) {
    ParameterSet result = base;
    const double angle = normalised(hundredths(frame.angle));
    const bool turned_only = base.choice("mode") == "turned" &&
                             (base.real("scale") != 100.0 || base.boolean("flip_horizontal") ||
                              base.boolean("flip_vertical"));
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    if (angle == 0.0 && !turned_only) {
        // Whole pixels on the image.
        double left = std::clamp(std::round(frame.centre.x() - frame.width / 2.0), 0.0, w - 1.0);
        double top = std::clamp(std::round(frame.centre.y() - frame.height / 2.0), 0.0, h - 1.0);
        const double right =
            std::clamp(std::round(frame.centre.x() + frame.width / 2.0), left + 1.0, w);
        const double bottom =
            std::clamp(std::round(frame.centre.y() + frame.height / 2.0), top + 1.0, h);
        result.set("mode", std::string("rectangle"));
        result.set("left", static_cast<std::int64_t>(left));
        result.set("top", static_cast<std::int64_t>(top));
        result.set("width", static_cast<std::int64_t>(right - left));
        result.set("height", static_cast<std::int64_t>(bottom - top));
        return result;
    }
    result.set("mode", std::string("turned"));
    result.set("centre_x", std::clamp(hundredths(frame.centre.x()), 0.0, w));
    result.set("centre_y", std::clamp(hundredths(frame.centre.y()), 0.0, h));
    result.set("turned_width", static_cast<std::int64_t>(std::max(1.0, std::round(frame.width))));
    result.set("turned_height", static_cast<std::int64_t>(std::max(1.0, std::round(frame.height))));
    result.set("angle", angle == -180.0 ? 180.0 : angle);
    return result;
}

CropTarget crop_target_at(const CropFrame& frame, QPointF widget_point,
                          const std::function<QPointF(QPointF)>& to_widget) {
    const std::array<QPointF, 8> handles = frame.handles();
    int nearest = -1;
    double best = crop_handle_reach;
    for (std::size_t i = 0; i < handles.size(); ++i) {
        const double d = distance(to_widget(handles[i]), widget_point);
        if (d <= best) {
            best = d;
            nearest = static_cast<int>(i);
        }
    }
    if (nearest >= 0) {
        return {CropGrip::resize, nearest};
    }
    std::array<QPointF, 4> corners;
    const std::array<QPointF, 4> image_corners = frame.corners();
    for (std::size_t i = 0; i < corners.size(); ++i) {
        corners[i] = to_widget(image_corners[i]);
    }
    if (inside(corners, widget_point)) {
        return {CropGrip::move, -1};
    }
    for (const QPointF& corner : corners) {
        if (distance(corner, widget_point) <= crop_turn_reach) {
            return {CropGrip::rotate, -1};
        }
    }
    return {};
}

CropFrame dragged_crop_frame(const CropDrag& drag, QPointF point, bool constrain, std::size_t width,
                             std::size_t height) {
    const CropFrame& start = drag.start;
    CropFrame frame = start;
    const bool upright = start.angle == 0.0;
    switch (drag.target.grip) {
    case CropGrip::none:
        break;
    case CropGrip::move: {
        QPointF delta = point - drag.press;
        if (constrain) {
            if (std::abs(delta.x()) >= std::abs(delta.y())) {
                delta.setY(0.0);
            } else {
                delta.setX(0.0);
            }
        }
        if (upright) {
            delta = {std::round(delta.x()), std::round(delta.y())};
        }
        frame.centre = start.centre + delta;
        if (upright) {
            // On the image, as far as it fits.
            const auto w = static_cast<double>(width);
            const auto h = static_cast<double>(height);
            const double half_w = start.width / 2.0;
            const double half_h = start.height / 2.0;
            if (start.width <= w) {
                frame.centre.setX(std::clamp(frame.centre.x(), half_w, w - half_w));
            }
            if (start.height <= h) {
                frame.centre.setY(std::clamp(frame.centre.y(), half_h, h - half_h));
            }
        }
        break;
    }
    case CropGrip::resize: {
        const auto& fraction = transform_handle_fractions[static_cast<std::size_t>(
            std::clamp(drag.target.handle, 0, 7))];
        const bool moves_x = fraction[0] != 0.5;
        const bool moves_y = fraction[1] != 0.5;
        const double sx = fraction[0] > 0.5 ? 1.0 : -1.0;
        const double sy = fraction[1] > 0.5 ? 1.0 : -1.0;
        // The opposite side stays; in the frame's own axes from its centre at the press.
        const double fixed_x = -sx * start.width / 2.0;
        const double fixed_y = -sy * start.height / 2.0;
        const QPointF q = start.local(point);
        double new_width = moves_x ? sx * (q.x() - fixed_x) : start.width;
        double new_height = moves_y ? sy * (q.y() - fixed_y) : start.height;
        if (constrain) {
            double factor = 1.0;
            if (moves_x && moves_y) {
                factor = (new_width * start.width + new_height * start.height) /
                         (start.width * start.width + start.height * start.height);
            } else if (moves_x) {
                factor = new_width / start.width;
            } else {
                factor = new_height / start.height;
            }
            factor = std::max(factor, 1.0 / std::min(start.width, start.height));
            new_width = start.width * factor;
            new_height = start.height * factor;
        }
        if (upright) {
            new_width = std::round(new_width);
            new_height = std::round(new_height);
        }
        new_width = std::max(new_width, 1.0);
        new_height = std::max(new_height, 1.0);
        // The side that moves keeps the opposite one; a side that does not move by itself (an
        // edge's) stays about the centre.
        const double u = moves_x ? fixed_x + sx * new_width / 2.0 : 0.0;
        const double v = moves_y ? fixed_y + sy * new_height / 2.0 : 0.0;
        frame.width = new_width;
        frame.height = new_height;
        frame.centre = start.point_at(u, v);
        if (upright) {
            // Edges that were on pixel edges stay there: a side kept about its centre that
            // changed by an odd number of pixels lands half a pixel off; it moves to the right
            // or down.
            const double left = frame.centre.x() - new_width / 2.0;
            const double top = frame.centre.y() - new_height / 2.0;
            frame.centre += QPointF(std::round(left) - left, std::round(top) - top);
        }
        break;
    }
    case CropGrip::rotate: {
        double angle =
            start.angle + direction(start.centre, point) - direction(start.centre, drag.press);
        if (constrain) {
            angle = std::round(angle / 15.0) * 15.0;
        }
        frame.angle = normalised(hundredths(angle));
        if (frame.angle == -180.0) {
            frame.angle = 180.0;
        }
        break;
    }
    }
    return frame;
}

} // namespace starbench::app
