// SPDX-License-Identifier: GPL-3.0-or-later

#include "icons.h"

#include <QGuiApplication>
#include <QIconEngine>
#include <QImage>
#include <QLineF>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPixmapCache>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <utility>
#include <vector>

namespace starbench::app {

namespace {

constexpr std::array icons{
    Icon::pointer,
    Icon::move,
    Icon::rectangle,
    Icon::ellipse,
    Icon::lasso,
    Icon::polygon_lasso,
    Icon::magic_wand,
    Icon::brush,
    Icon::eraser,
    Icon::clone_stamp,
    Icon::healing_brush,
    Icon::spot_healing_brush,
    Icon::gradient,
    Icon::eye,
    Icon::eye_closed,
    Icon::chevron_up,
    Icon::chevron_down,
    Icon::chevron_left,
    Icon::chevron_right,
    Icon::arrow_up,
    Icon::arrow_down,
    Icon::plus,
    Icon::bin,
    Icon::folder,
    Icon::mask,
    Icon::adjustment,
    Icon::search,
    Icon::pin,
    Icon::pin_loose,
    Icon::target,
    Icon::sliders,
    Icon::console,
    Icon::close,
    Icon::minimise,
    Icon::maximise,
    Icon::restore,
    Icon::check,
    Icon::warning,
    Icon::fit_window_to_image,
    Icon::zoom_to_fit,
    Icon::zoom_to_whole_ratio_fit,
    Icon::actual_pixels,
    Icon::undo,
    Icon::redo,
    Icon::in_memory,
    Icon::recomputed,
    Icon::on_disk,
    Icon::frame_point,
    Icon::frame_point_chosen,
    Icon::selection_off,
    Icon::selection_on,
    Icon::selection_inverted,
    Icon::grip,
    Icon::float_out,
    Icon::help,
};

/// The dashes of the selection tools, in units of the grid: a dash as it is seen (with its round
/// caps) and the period of dash and gap. Every outline is divided into whole periods, so that
/// the dashes are even all round and, on straight edges, meet at the corners.
constexpr double dash_seen = 2.6;
constexpr double dash_period = 4.1;

/// The placement on the device's pixels (icons.h).
using Snap = IconSnap;

/// The drawing of one icon in units of the grid: lines, stroked with the icon's pen, and solid
/// shapes, filled with its ink.
class Sketch {
  public:
    explicit Sketch(const Snap& snap) : snap_(snap) { solids_.setFillRule(Qt::WindingFill); }

    /// A point of a line along an axis, placed on the device's pixels.
    [[nodiscard]] QPointF at(double x, double y) const { return {snap_.x(x), snap_.y(y)}; }
    /// A rectangle of lines, its corners placed on the device's pixels.
    [[nodiscard]] QRectF box(double left, double top, double right, double bottom) const {
        return {at(left, top), at(right, bottom)};
    }
    /// A rectangle of a solid shape, its edges placed on the device's pixels.
    [[nodiscard]] QRectF solid_box(double left, double top, double right, double bottom) const {
        return {QPointF(snap_.edge_x(left), snap_.edge_y(top)),
                QPointF(snap_.edge_x(right), snap_.edge_y(bottom))};
    }

    void line(QPointF from, QPointF to) {
        lines_.moveTo(from);
        lines_.lineTo(to);
    }
    void polyline(std::initializer_list<QPointF> points) { add_points(points, false); }
    void polygon(std::initializer_list<QPointF> points) { add_points(points, true); }
    void rectangle(const QRectF& rect) { lines_.addRect(rect); }
    void rounded_rectangle(const QRectF& rect, double radius) {
        lines_.addRoundedRect(rect, radius, radius);
    }
    void ellipse(QPointF centre, double radius_x, double radius_y) {
        lines_.addEllipse(centre, radius_x, radius_y);
    }
    void path(const QPainterPath& curve) { lines_.addPath(curve); }

    void solid(const QPainterPath& path) { solids_.addPath(path); }
    void solid_rectangle(const QRectF& rect) { solids_.addRect(rect); }
    void dot(QPointF centre, double radius) { solids_.addEllipse(centre, radius, radius); }
    /// A rectangle filled from the full ink at the left to transparent at the right.
    void ramp(const QRectF& rect) { ramp_ = rect; }

    /// A straight line in dashes, with a dash at either end.
    void dashed_line(QPointF from, QPointF to) {
        const double length = QLineF(from, to).length();
        const double core = dash_seen - icon_stroke;
        const double gap = dash_period - core;
        // count dashes and count - 1 gaps fill the line; the share of dash and gap is kept.
        const int count = std::max(2, static_cast<int>(std::lround((length + gap) / dash_period)));
        const double unit = length / (count * core + (count - 1) * gap);
        for (int i = 0; i < count; ++i) {
            const double start = i * (core + gap) * unit;
            line(point_on(from, to, start / length),
                 point_on(from, to, (start + core * unit) / length));
        }
    }
    /// The edges of a polygon in dashes, each with a dash at its corners.
    void dashed_polygon(std::initializer_list<QPointF> points) {
        const std::vector<QPointF> corners(points);
        for (std::size_t i = 0; i < corners.size(); ++i) {
            dashed_line(corners[i], corners[(i + 1) % corners.size()]);
        }
    }
    /// A closed curve in dashes, the first starting where the curve starts.
    void dashed_curve(const QPainterPath& curve) {
        const double length = curve.length();
        const int count = std::max(3, static_cast<int>(std::lround(length / dash_period)));
        const double period = length / count;
        const double core = std::max(0.2, period * dash_seen / dash_period - icon_stroke);
        constexpr int steps = 4;
        for (int i = 0; i < count; ++i) {
            const double start = i * period;
            lines_.moveTo(curve.pointAtPercent(curve.percentAtLength(start)));
            for (int step = 1; step <= steps; ++step) {
                lines_.lineTo(
                    curve.pointAtPercent(curve.percentAtLength(start + core * step / steps)));
            }
        }
    }
    /// The parts of a closed curve where keep() holds, as lines through points close together.
    void trace(const QPainterPath& curve, const std::function<bool(QPointF)>& keep) {
        const double length = curve.length();
        const int count = std::max(24, static_cast<int>(std::lround(length * 3.0)));
        std::vector<QPointF> points;
        std::vector<bool> kept;
        for (int i = 0; i < count; ++i) {
            points.push_back(curve.pointAtPercent(curve.percentAtLength(length * i / count)));
            kept.push_back(keep(points.back()));
        }
        const auto first_gap = std::find(kept.begin(), kept.end(), false);
        if (first_gap == kept.end()) {
            lines_.addPath(curve);
            return;
        }
        // From a point that is left out round the curve, so that no part is split at the start.
        const auto start = static_cast<std::size_t>(first_gap - kept.begin());
        bool drawing = false;
        for (std::size_t n = 1; n <= points.size(); ++n) {
            const std::size_t i = (start + n) % points.size();
            if (!kept[i]) {
                drawing = false;
            } else if (drawing) {
                lines_.lineTo(points[i]);
            } else {
                lines_.moveTo(points[i]);
                drawing = true;
            }
        }
    }

    /// Adds another sketch, moved by a transform.
    void add(const Sketch& other, const QTransform& transform) {
        lines_.addPath(transform.map(other.lines_));
        solids_.addPath(transform.map(other.solids_));
    }

    [[nodiscard]] const QPainterPath& lines() const noexcept { return lines_; }
    [[nodiscard]] const QPainterPath& solids() const noexcept { return solids_; }
    [[nodiscard]] const QRectF& ramp() const noexcept { return ramp_; }

  private:
    static QPointF point_on(QPointF from, QPointF to, double share) {
        return from + (to - from) * share;
    }

    void add_points(std::initializer_list<QPointF> points, bool closed) {
        bool first = true;
        for (const QPointF& point : points) {
            if (first) {
                lines_.moveTo(point);
                first = false;
            } else {
                lines_.lineTo(point);
            }
        }
        if (closed) {
            lines_.closeSubpath();
        }
    }

    Snap snap_;
    QPainterPath lines_;
    QPainterPath solids_;
    QRectF ramp_;
};

/// The point of an ellipse at an angle in degrees, counted anticlockwise from three o'clock as it
/// is seen (the y axis points down).
QPointF on_ellipse(QPointF centre, double radius_x, double radius_y, double degrees) {
    const double angle = degrees * std::numbers::pi / 180.0;
    return {centre.x() + radius_x * std::cos(angle), centre.y() - radius_y * std::sin(angle)};
}

/// The outline of an open eye: two lids meeting at the corners.
QPainterPath eye_outline() {
    QPainterPath eye;
    eye.moveTo(1.8, 8.0);
    eye.cubicTo(3.4, 5.1, 5.5, 3.6, 8.0, 3.6);
    eye.cubicTo(10.5, 3.6, 12.6, 5.1, 14.2, 8.0);
    eye.cubicTo(12.6, 10.9, 10.5, 12.4, 8.0, 12.4);
    eye.cubicTo(5.5, 12.4, 3.4, 10.9, 1.8, 8.0);
    eye.closeSubpath();
    return eye;
}

/// A chevron pointing down, turned to point the other ways.
void chevron(Sketch& sketch, double degrees) {
    const QTransform turn = QTransform().translate(8.0, 8.0).rotate(degrees).translate(-8.0, -8.0);
    sketch.polyline(
        {turn.map(QPointF(4.5, 6.2)), turn.map(QPointF(8.0, 9.7)), turn.map(QPointF(11.5, 6.2))});
}

/// A push pin standing upright: the body widening to the plate, and the needle.
void pin(Sketch& sketch) {
    sketch.polygon({sketch.at(6, 2.5), sketch.at(10, 2.5), sketch.at(10, 6), sketch.at(12.5, 9),
                    sketch.at(3.5, 9), sketch.at(6, 6)});
    sketch.line(sketch.at(8, 9), sketch.at(8, 14));
}

/// The four corners of the room an image is fitted into, as Zoom to Fit and Zoom to Whole-Ratio
/// Fit draw them: brackets with arms of three units on whole pixels.
void corner_brackets(Sketch& s) {
    s.polyline({s.at(2.5, 5.5), s.at(2.5, 2.5), s.at(5.5, 2.5)});
    s.polyline({s.at(10.5, 2.5), s.at(13.5, 2.5), s.at(13.5, 5.5)});
    s.polyline({s.at(2.5, 10.5), s.at(2.5, 13.5), s.at(5.5, 13.5)});
    s.polyline({s.at(10.5, 13.5), s.at(13.5, 13.5), s.at(13.5, 10.5)});
}

void draw(Sketch& s, Icon icon) {
    switch (icon) {
    case Icon::pointer:
        // The arrow of the mouse pointer, its left edge upright, with a short tail.
        s.polygon({s.at(4.5, 2.5), s.at(4.5, 12.6), QPointF(7.2, 10.1), QPointF(11.8, 10.0)});
        s.line(QPointF(7.2, 10.1), QPointF(9.2, 13.9));
        break;
    case Icon::move:
        // Four arrows from the centre.
        s.line(s.at(8, 2), s.at(8, 14));
        s.line(s.at(2, 8), s.at(14, 8));
        s.polyline({s.at(6, 4), s.at(8, 2), s.at(10, 4)});
        s.polyline({s.at(6, 12), s.at(8, 14), s.at(10, 12)});
        s.polyline({s.at(4, 6), s.at(2, 8), s.at(4, 10)});
        s.polyline({s.at(12, 6), s.at(14, 8), s.at(12, 10)});
        break;
    case Icon::rectangle:
        s.dashed_polygon({s.at(2.5, 3.5), s.at(13.5, 3.5), s.at(13.5, 12.5), s.at(2.5, 12.5)});
        break;
    case Icon::ellipse: {
        QPainterPath ellipse;
        ellipse.addEllipse(QPointF(8.0, 8.0), 6.0, 4.6);
        s.dashed_curve(ellipse);
        break;
    }
    case Icon::lasso: {
        // A loop in dashes with the rope hanging from it.
        QPainterPath loop;
        const QPointF centre(8.6, 6.6);
        loop.moveTo(on_ellipse(centre, 5.4, 4.1, 235.0));
        loop.arcTo(QRectF(centre.x() - 5.4, centre.y() - 4.1, 10.8, 8.2), 235.0, 360.0);
        s.dashed_curve(loop);
        const QPointF knot = on_ellipse(centre, 5.4, 4.1, 235.0);
        QPainterPath rope;
        rope.moveTo(knot);
        rope.cubicTo(knot + QPointF(-0.3, 1.4), knot + QPointF(0.2, 2.6), QPointF(3.4, 13.6));
        s.path(rope);
        break;
    }
    case Icon::polygon_lasso: {
        // An uneven quadrilateral at a slant, as corners clicked one after the other give, in
        // dashes, each edge with a dash at its corners. Few, long edges keep its corners sharp at
        // 16 pixels, where a polygon of more corners looks round like the ellipse; the slant
        // tells it from the rectangle.
        s.dashed_polygon(
            {QPointF(2.5, 6.0), QPointF(11.4, 2.5), QPointF(13.5, 11.0), QPointF(4.2, 13.5)});
        break;
    }
    case Icon::magic_wand: {
        // The wand from the lower left and a spark of four rays at its tip.
        s.line(QPointF(2.6, 13.4), QPointF(8.0, 8.0));
        const QPointF spark = s.at(11, 5);
        for (const QPointF ray : {QPointF(0, -1), QPointF(0, 1), QPointF(-1, 0), QPointF(1, 0)}) {
            s.line(spark + ray * 1.5, spark + ray * 3.2);
        }
        break;
    }
    case Icon::brush: {
        // From the upper right to the lower left: the handle, long enough to read as one at 16
        // pixels, the ferrule (a band wider than the handle) and, after a gap, the tip of
        // bristles, as narrow as the ferrule where it starts, swelling and then pointed and a
        // little bent where it paints. Drawn along the axis, then turned onto the diagonal.
        const QTransform axis = QTransform().translate(13.6, 2.4).rotate(135.0);
        s.line(axis.map(QPointF(0.4, 0.0)), axis.map(QPointF(6.4, 0.0)));
        QPainterPath ferrule;
        ferrule.addRect(QRectF(QPointF(6.2, -1.5), QPointF(8.2, 1.5)));
        s.solid(axis.map(ferrule));
        QPainterPath tip;
        tip.moveTo(9.3, -1.5);
        tip.cubicTo(10.6, -2.5, 13.2, -2.0, 15.5, 0.5);
        tip.cubicTo(13.2, 1.9, 10.6, 2.5, 9.3, 1.5);
        tip.closeSubpath();
        s.solid(axis.map(tip));
        break;
    }
    case Icon::eraser: {
        // A block on its edge with the band of its rubber end, over the line it rubs along.
        const QTransform place = QTransform().translate(4.5, 11.5).rotate(-45.0);
        s.polygon({place.map(QPointF(0, -2.6)), place.map(QPointF(9.5, -2.6)),
                   place.map(QPointF(9.5, 2.6)), place.map(QPointF(0, 2.6))});
        s.line(place.map(QPointF(3.6, -2.6)), place.map(QPointF(3.6, 2.6)));
        s.line(s.at(8.5, 13.5), s.at(13.5, 13.5));
        break;
    }
    case Icon::clone_stamp:
        // Knob, stem and pad of a stamp over the print it leaves.
        s.ellipse(s.at(8, 4), 1.9, 1.9);
        s.line(s.at(8, 5.9), s.at(8, 8.5));
        s.rounded_rectangle(s.box(3.5, 8.5, 12.5, 11), 1.0);
        s.line(s.at(3.5, 13.5), s.at(12.5, 13.5));
        break;
    case Icon::spot_healing_brush:
        // A sparkle beside the plaster marks the automatic source.
        s.line(s.at(3.5, 1.5), s.at(3.5, 5.5));
        s.line(s.at(1.5, 3.5), s.at(5.5, 3.5));
        [[fallthrough]];
    case Icon::healing_brush: {
        // A sticking plaster, its centre pad and two ventilation holes.
        const QTransform place = QTransform().translate(8, 8).rotate(-45.0);
        QPainterPath plaster;
        plaster.addRoundedRect(QRectF(-7, -3, 14, 6), 2.0, 2.0);
        plaster.addRect(QRectF(-2, -2, 4, 4));
        s.path(place.map(plaster));
        s.dot(place.map(QPointF(-4.5, 0)), 0.7);
        s.dot(place.map(QPointF(4.5, 0)), 0.7);
        break;
    }
    case Icon::gradient:
        // A square that runs from the full ink at the left to nothing at the right.
        s.rectangle(s.box(2.5, 2.5, 13.5, 13.5));
        s.ramp(s.box(2.5, 2.5, 13.5, 13.5));
        break;
    case Icon::eye:
        s.path(eye_outline());
        s.dot(QPointF(8.0, 8.0), 2.2);
        break;
    case Icon::eye_closed: {
        // The eye struck through, its outline parted where the stroke crosses it.
        const QLineF stroke(QPointF(2.6, 2.6), QPointF(13.4, 13.4));
        s.trace(eye_outline(), [](QPointF point) {
            // Distance from the line of the stroke (x = y).
            return std::abs(point.x() - point.y()) / std::sqrt(2.0) > 1.9;
        });
        s.line(stroke.p1(), stroke.p2());
        break;
    }
    case Icon::chevron_down:
        chevron(s, 0.0);
        break;
    case Icon::chevron_left:
        chevron(s, 90.0);
        break;
    case Icon::chevron_up:
        chevron(s, 180.0);
        break;
    case Icon::chevron_right:
        chevron(s, 270.0);
        break;
    case Icon::arrow_up:
        s.line(s.at(8, 13.5), s.at(8, 3));
        s.polyline({s.at(4, 7), s.at(8, 3), s.at(12, 7)});
        break;
    case Icon::arrow_down:
        s.line(s.at(8, 2.5), s.at(8, 13));
        s.polyline({s.at(4, 9), s.at(8, 13), s.at(12, 9)});
        break;
    case Icon::plus:
        s.line(s.at(8, 3), s.at(8, 13));
        s.line(s.at(3, 8), s.at(13, 8));
        break;
    case Icon::bin:
        // A bin with its lid and handle, and two slats.
        s.line(s.at(2.5, 4.5), s.at(13.5, 4.5));
        s.polyline({s.at(6, 4.5), s.at(6, 2.5), s.at(10, 2.5), s.at(10, 4.5)});
        s.polyline({s.at(4, 4.5), s.at(4.8, 13.5), s.at(11.2, 13.5), s.at(12, 4.5)});
        s.line(s.at(6.5, 7), s.at(6.5, 11));
        s.line(s.at(9.5, 7), s.at(9.5, 11));
        break;
    case Icon::folder:
        s.polygon({s.at(2.5, 3.5), s.at(6.3, 3.5), s.at(7.8, 5.5), s.at(13.5, 5.5),
                   s.at(13.5, 12.5), s.at(2.5, 12.5)});
        break;
    case Icon::mask:
        // A layer with a round hole in it.
        s.rectangle(s.box(2.5, 3.5, 13.5, 12.5));
        s.ellipse(QPointF(8.0, 8.0), 2.5, 2.5);
        break;
    case Icon::adjustment: {
        // A circle, half of it solid.
        s.ellipse(QPointF(8.0, 8.0), 5.6, 5.6);
        QPainterPath half;
        half.moveTo(8.0, 2.4);
        half.arcTo(QRectF(2.4, 2.4, 11.2, 11.2), 90.0, -180.0);
        half.closeSubpath();
        s.solid(half);
        break;
    }
    case Icon::search:
        s.ellipse(QPointF(7.0, 7.0), 4.3, 4.3);
        s.line(QPointF(10.2, 10.2), QPointF(13.5, 13.5));
        break;
    case Icon::pin:
        pin(s);
        break;
    case Icon::pin_loose: {
        // The pin leaning by 30°: at 45° the plate and the body ran into one shape at 16 pixels
        // that did not read as a pin.
        Sketch upright{Snap()};
        pin(upright);
        s.add(upright, QTransform().translate(8.0, 8.5).rotate(30.0).translate(-8.0, -8.5));
        break;
    }
    case Icon::target:
        // A ring with a mark reaching in from each side and a solid centre, as the cross wires
        // of a sight.
        s.ellipse(QPointF(8.0, 8.0), 4.6, 4.6);
        s.line(s.at(8, 1.5), s.at(8, 5));
        s.line(s.at(8, 11), s.at(8, 14.5));
        s.line(s.at(1.5, 8), s.at(5, 8));
        s.line(s.at(11, 8), s.at(14.5, 8));
        s.dot(s.at(8, 8), 1.1);
        break;
    case Icon::sliders:
        // Three sliders with their knobs at different places.
        for (const auto& [y, knob] :
             {std::pair{4.0, 10.5}, std::pair{8.0, 5.5}, std::pair{12.0, 8.5}}) {
            s.line(s.at(2.5, y), s.at(13.5, y));
            s.dot(s.at(knob, y), 1.8);
        }
        break;
    case Icon::console:
        // A window with a prompt and the cursor.
        s.rounded_rectangle(s.box(2, 3, 14, 13), 1.2);
        s.polyline({s.at(5, 6), s.at(7, 8), s.at(5, 10)});
        s.line(s.at(8.5, 10), s.at(11, 10));
        break;
    case Icon::close:
        s.line(QPointF(4.5, 4.5), QPointF(11.5, 11.5));
        s.line(QPointF(11.5, 4.5), QPointF(4.5, 11.5));
        break;
    case Icon::minimise:
        s.line(s.at(4, 8), s.at(12, 8));
        break;
    case Icon::maximise:
        s.rectangle(s.box(4.5, 4.5, 11.5, 11.5));
        break;
    case Icon::restore:
        // The window in front, and the edges of the one behind it.
        s.rectangle(s.box(3.5, 5.5, 10.5, 12.5));
        s.polyline(
            {s.at(5.5, 5.5), s.at(5.5, 3.5), s.at(12.5, 3.5), s.at(12.5, 10.5), s.at(10.5, 10.5)});
        break;
    case Icon::check:
        s.polyline({QPointF(3.5, 8.5), QPointF(6.5, 11.5), QPointF(12.5, 4.5)});
        break;
    case Icon::warning:
        // A triangle with an exclamation mark.
        s.polygon({s.at(8, 2.5), s.at(14, 13), s.at(2, 13)});
        s.line(s.at(8, 6.5), s.at(8, 9));
        s.dot(s.at(8, 11), 0.95);
        break;
    case Icon::fit_window_to_image:
        // A window with its title bar, filled by the image: the window holds the image.
        s.rectangle(s.box(2.5, 2.5, 13.5, 13.5));
        s.line(s.at(2.5, 5.5), s.at(13.5, 5.5));
        s.solid_rectangle(s.solid_box(4, 7, 12, 12));
        break;
    case Icon::zoom_to_fit:
        // The corners of the room, and the image as large as fits into it.
        corner_brackets(s);
        s.rectangle(s.box(5.5, 6.5, 10.5, 9.5));
        break;
    case Icon::zoom_to_whole_ratio_fit:
        // The corners of the room, and whole pixels: four solid squares, two by two.
        corner_brackets(s);
        for (const double x : {5.0, 9.0}) {
            for (const double y : {5.0, 9.0}) {
                s.solid_rectangle(s.solid_box(x, y, x + 2.0, y + 2.0));
            }
        }
        break;
    case Icon::actual_pixels:
        // "1:1" in drawn figures: two upright strokes with their flags, and a colon of two
        // solid squares between them, all on whole pixels.
        for (const double stem : {4.0, 11.0}) {
            const QPointF top = s.at(stem, 3.0);
            s.polyline({top + QPointF(-1.9, 1.9), top, s.at(stem, 12.0)});
        }
        s.solid_rectangle(s.solid_box(7, 7, 9, 9));
        s.solid_rectangle(s.solid_box(7, 11, 9, 13));
        break;
    case Icon::undo:
    case Icon::redo: {
        // An arrow that turns back: from its head along the top, round a half circle and a
        // little way back along the bottom. Undo points left, redo is its mirror image.
        const bool back = icon == Icon::undo;
        const auto x = [back](double value) { return back ? value : 16.0 - value; };
        s.polyline({s.at(x(6), 2.5), s.at(x(2.5), 6), s.at(x(6), 9.5)});
        QPainterPath turn;
        turn.moveTo(s.at(x(2.5), 6));
        turn.lineTo(s.at(x(9.5), 6));
        const QPointF top = s.at(x(9.5), 6);
        const QPointF bottom = s.at(x(9.5), 13);
        const double radius = (bottom.y() - top.y()) / 2.0;
        const QRectF circle(top.x() - radius, top.y(), 2.0 * radius, 2.0 * radius);
        turn.arcTo(circle, 90.0, back ? -180.0 : 180.0);
        turn.lineTo(s.at(x(6), 13));
        s.path(turn);
        break;
    }
    case Icon::in_memory:
        s.dot(QPointF(8.0, 8.0), 3.2);
        break;
    case Icon::recomputed: {
        // A circle going round clockwise, open at the top, with the head where it ends.
        const QRectF circle(3.0, 3.4, 10.0, 10.0);
        QPainterPath arc;
        arc.arcMoveTo(circle, 60.0);
        arc.arcTo(circle, 60.0, -300.0);
        s.path(arc);
        // The direction of the arc at its end, and across it.
        const double angle = 120.0 * std::numbers::pi / 180.0;
        const QPointF along(std::sin(angle), std::cos(angle));
        const QPointF across(along.y(), -along.x());
        const QPointF tip = on_ellipse(circle.center(), 5.0, 5.0, 120.0) + along * 0.4;
        s.polyline({tip - along * 2.5 + across * 2.3, tip, tip - along * 2.5 - across * 2.3});
        break;
    }
    case Icon::on_disk: {
        // A cylinder.
        const double left = s.at(3.5, 0).x();
        const double right = s.at(12.5, 0).x();
        s.ellipse(QPointF(8.0, 4.4), 4.5, 1.9);
        s.line(QPointF(left, 4.4), QPointF(left, 11.6));
        s.line(QPointF(right, 4.4), QPointF(right, 11.6));
        QPainterPath bottom;
        bottom.arcMoveTo(QRectF(3.5, 9.7, 9.0, 3.8), 180.0);
        bottom.arcTo(QRectF(3.5, 9.7, 9.0, 3.8), 180.0, 180.0);
        s.path(bottom);
        break;
    }
    case Icon::frame_point:
        s.rectangle(s.box(3.5, 3.5, 12.5, 12.5));
        break;
    case Icon::frame_point_chosen:
        s.rectangle(s.box(3.5, 3.5, 12.5, 12.5));
        s.solid_rectangle(s.box(3.5, 3.5, 12.5, 12.5));
        break;
    case Icon::selection_off:
        s.dashed_polygon({s.at(2.5, 2.5), s.at(13.5, 2.5), s.at(13.5, 13.5), s.at(2.5, 13.5)});
        break;
    case Icon::selection_on:
        s.dashed_polygon({s.at(2.5, 2.5), s.at(13.5, 2.5), s.at(13.5, 13.5), s.at(2.5, 13.5)});
        s.solid_rectangle(s.solid_box(5, 5, 11, 11));
        break;
    case Icon::selection_inverted:
        s.dashed_polygon({s.at(2.5, 2.5), s.at(13.5, 2.5), s.at(13.5, 13.5), s.at(2.5, 13.5)});
        s.solid_rectangle(s.solid_box(5, 5, 8, 11));
        break;
    case Icon::grip:
        // Two columns of three points, as on things made to be taken hold of.
        for (const double y : {4.0, 8.0, 12.0}) {
            s.dot(s.at(6, y), 1.0);
            s.dot(s.at(10, y), 1.0);
        }
        break;
    case Icon::float_out:
        // The frame of a window open at its top, and an arrow rising from inside it out through
        // the opening: the window leaves its frame, as the restore symbol puts one back.
        s.polyline({s.at(5.5, 6.5), s.at(2.5, 6.5), s.at(2.5, 13.5), s.at(13.5, 13.5),
                    s.at(13.5, 6.5), s.at(10.5, 6.5)});
        s.line(s.at(8, 11), s.at(8, 2.5));
        s.polyline({s.at(5, 5.5), s.at(8, 2.5), s.at(11, 5.5)});
        break;
    case Icon::help: {
        // A question mark: the bow, its end turning down into a short stem, and a solid point
        // below it, as the warning has.
        const QPointF stem_top = s.at(8, 9.0);
        const QPointF stem_bottom = s.at(8, 10.0);
        const double radius = 2.9;
        const QRectF bow(stem_top.x() - radius, 2.6, 2.0 * radius, 2.0 * radius);
        QPainterPath mark;
        mark.arcMoveTo(bow, 160.0);
        mark.arcTo(bow, 160.0, -200.0);
        mark.quadTo(QPointF(stem_top.x(), 7.4), stem_top);
        mark.lineTo(stem_bottom);
        s.path(mark);
        s.dot(s.at(8, 12.6), 0.95);
        break;
    }
    }
}

/// Strokes the lines and fills the solids of a drawing in the square of the grid, which the
/// painter's transform has placed.
void draw_paths(QPainter& painter, const QPainterPath& lines, const QPainterPath& solids,
                const QColor& ink) {
    painter.setPen(QPen(ink, icon_stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(lines);
    painter.fillPath(solids, ink);
}

/// Draws the icon in the square of the grid, which the painter's transform has placed.
void draw_sketch(QPainter& painter, Icon icon, const QColor& ink) {
    Sketch sketch{Snap(painter.deviceTransform())};
    draw(sketch, icon);
    draw_paths(painter, sketch.lines(), sketch.solids(), ink);
    if (!sketch.ramp().isEmpty()) {
        QLinearGradient ramp(sketch.ramp().topLeft(), sketch.ramp().topRight());
        QColor clear = ink;
        clear.setAlpha(0);
        ramp.setColorAt(0.0, ink);
        ramp.setColorAt(1.0, clear);
        painter.fillRect(sketch.ramp(), ramp);
    }
}

/// The engine of line_icon(): draws the icon at the size it is asked for, in the ink of the
/// application's palette as it is at that moment.
class LineIconEngine final : public QIconEngine {
  public:
    LineIconEngine(Icon off, Icon on) : off_(off), on_(on) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode,
               QIcon::State state) override {
        draw_icon(*painter, state == QIcon::On ? on_ : off_, rect,
                  icon_ink(QGuiApplication::palette(), mode, state));
    }

    /// Asked for at the size in device pixels where the screen has a higher ratio; QIcon gives
    /// the pixmap its ratio.
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        if (size.isEmpty()) {
            return {};
        }
        const Icon icon = state == QIcon::On ? on_ : off_;
        const QColor ink = icon_ink(QGuiApplication::palette(), mode, state);
        const QString key = QStringLiteral("starbench_icon_%1_%2x%3_%4")
                                .arg(static_cast<int>(icon))
                                .arg(size.width())
                                .arg(size.height())
                                .arg(ink.rgba(), 8, 16, QLatin1Char('0'));
        QPixmap pixmap;
        if (QPixmapCache::find(key, &pixmap)) {
            return pixmap;
        }
        pixmap = QPixmap(size);
        pixmap.fill(Qt::transparent);
        {
            QPainter painter(&pixmap);
            draw_icon(painter, icon, QRectF(QPointF(0.0, 0.0), QSizeF(size)), ink);
        }
        QPixmapCache::insert(key, pixmap);
        return pixmap;
    }

    QSize actualSize(const QSize& size, QIcon::Mode /*mode*/, QIcon::State /*state*/) override {
        return size;
    }

    [[nodiscard]] QIconEngine* clone() const override { return new LineIconEngine(off_, on_); }

    [[nodiscard]] QString key() const override { return QStringLiteral("starbench_line_icon"); }

    QString iconName() override { return QString::fromLatin1(icon_identifier(off_)); }

  private:
    Icon off_;
    Icon on_;
};

} // namespace

std::span<const Icon> all_icons() { return icons; }

const char* icon_identifier(Icon icon) {
    switch (icon) {
    case Icon::pointer:
        return "pointer";
    case Icon::move:
        return "move";
    case Icon::rectangle:
        return "rectangle";
    case Icon::ellipse:
        return "ellipse";
    case Icon::lasso:
        return "lasso";
    case Icon::polygon_lasso:
        return "polygon_lasso";
    case Icon::magic_wand:
        return "magic_wand";
    case Icon::brush:
        return "brush";
    case Icon::eraser:
        return "eraser";
    case Icon::clone_stamp:
        return "clone_stamp";
    case Icon::healing_brush:
        return "healing_brush";
    case Icon::spot_healing_brush:
        return "spot_healing_brush";
    case Icon::gradient:
        return "gradient";
    case Icon::eye:
        return "eye";
    case Icon::eye_closed:
        return "eye_closed";
    case Icon::chevron_up:
        return "chevron_up";
    case Icon::chevron_down:
        return "chevron_down";
    case Icon::chevron_left:
        return "chevron_left";
    case Icon::chevron_right:
        return "chevron_right";
    case Icon::arrow_up:
        return "arrow_up";
    case Icon::arrow_down:
        return "arrow_down";
    case Icon::plus:
        return "plus";
    case Icon::bin:
        return "bin";
    case Icon::folder:
        return "folder";
    case Icon::mask:
        return "mask";
    case Icon::adjustment:
        return "adjustment";
    case Icon::search:
        return "search";
    case Icon::pin:
        return "pin";
    case Icon::pin_loose:
        return "pin_loose";
    case Icon::target:
        return "target";
    case Icon::sliders:
        return "sliders";
    case Icon::console:
        return "console";
    case Icon::close:
        return "close";
    case Icon::minimise:
        return "minimise";
    case Icon::maximise:
        return "maximise";
    case Icon::restore:
        return "restore";
    case Icon::check:
        return "check";
    case Icon::warning:
        return "warning";
    case Icon::fit_window_to_image:
        return "fit_window_to_image";
    case Icon::zoom_to_fit:
        return "zoom_to_fit";
    case Icon::zoom_to_whole_ratio_fit:
        return "zoom_to_whole_ratio_fit";
    case Icon::actual_pixels:
        return "actual_pixels";
    case Icon::undo:
        return "undo";
    case Icon::redo:
        return "redo";
    case Icon::in_memory:
        return "in_memory";
    case Icon::recomputed:
        return "recomputed";
    case Icon::on_disk:
        return "on_disk";
    case Icon::frame_point:
        return "frame_point";
    case Icon::frame_point_chosen:
        return "frame_point_chosen";
    case Icon::selection_off:
        return "selection_off";
    case Icon::selection_on:
        return "selection_on";
    case Icon::selection_inverted:
        return "selection_inverted";
    case Icon::grip:
        return "grip";
    case Icon::float_out:
        return "float_out";
    case Icon::help:
        return "help";
    }
    return "";
}

namespace {

/// Draws with draw_opaque(painter, ink) in the square of the grid placed in the largest square
/// centred in box, in the colour ink (draw_icon()).
void draw_on_grid(QPainter& painter, const QRectF& box, const QColor& ink,
                  const std::function<void(QPainter&, const QColor&)>& draw_opaque) {
    const double side = std::min(box.width(), box.height());
    if (!(side > 0.0) || !ink.isValid() || ink.alpha() == 0) {
        return;
    }
    const QPointF corner(box.center().x() - side / 2.0, box.center().y() - side / 2.0);
    const double scale = side / icon_grid;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(corner);
    painter.scale(scale, scale);
    if (ink.alpha() == 255) {
        draw_opaque(painter, ink);
    } else {
        // Drawn opaque on a layer of its own, which is then laid down at the ink's alpha, so that
        // where lines meet or cross they do not show darker.
        const QTransform device = painter.deviceTransform();
        const double pixels_per_unit = std::sqrt(std::abs(device.determinant()));
        const int pixels = std::max(1, static_cast<int>(std::ceil(icon_grid * pixels_per_unit)));
        QImage layer(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
        layer.fill(Qt::transparent);
        {
            QPainter layer_painter(&layer);
            layer_painter.setRenderHint(QPainter::Antialiasing, true);
            layer_painter.scale(pixels / icon_grid, pixels / icon_grid);
            QColor opaque = ink;
            opaque.setAlpha(255);
            draw_opaque(layer_painter, opaque);
        }
        painter.setOpacity(painter.opacity() * ink.alphaF());
        painter.drawImage(QRectF(0.0, 0.0, icon_grid, icon_grid), layer);
    }
    painter.restore();
}

} // namespace

void draw_icon(QPainter& painter, Icon icon, const QRectF& box, const QColor& ink) {
    draw_on_grid(painter, box, ink, [icon](QPainter& on_grid, const QColor& opaque) {
        draw_sketch(on_grid, icon, opaque);
    });
}

void draw_icon_drawing(QPainter& painter, const std::function<IconDrawing(const IconSnap&)>& make,
                       const QRectF& box, const QColor& ink) {
    draw_on_grid(painter, box, ink, [&make](QPainter& on_grid, const QColor& opaque) {
        const IconDrawing drawing = make(IconSnap(on_grid.deviceTransform()));
        draw_paths(on_grid, drawing.lines, drawing.solids, opaque);
    });
}

QColor icon_ink(const QPalette& palette, QIcon::Mode mode, QIcon::State state) {
    switch (mode) {
    case QIcon::Disabled:
        return palette.color(QPalette::Disabled, QPalette::ButtonText);
    case QIcon::Selected:
        return palette.color(QPalette::Active, QPalette::HighlightedText);
    case QIcon::Active:
        return palette.color(QPalette::Active, QPalette::BrightText);
    case QIcon::Normal:
        break;
    }
    return palette.color(QPalette::Active,
                         state == QIcon::On ? QPalette::BrightText : QPalette::ButtonText);
}

QIcon line_icon(Icon icon) { return QIcon(new LineIconEngine(icon, icon)); }

QIcon line_icon(Icon off, Icon on) { return QIcon(new LineIconEngine(off, on)); }

} // namespace starbench::app
