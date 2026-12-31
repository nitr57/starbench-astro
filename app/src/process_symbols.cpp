// SPDX-License-Identifier: GPL-3.0-or-later

#include "process_symbols.h"

#include "icons.h"

#include <QGuiApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QPixmapCache>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>

namespace starbench::app {

namespace {

/// A drawing on the grid of the icons, its points along the axes placed on the device's pixels.
class Pen {
  public:
    explicit Pen(const IconSnap& snap) : snap_(snap) {}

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
        drawing_.lines.moveTo(from);
        drawing_.lines.lineTo(to);
    }
    void polyline(std::initializer_list<QPointF> points) { add_points(points); }
    void rectangle(const QRectF& rect) { drawing_.lines.addRect(rect); }
    void rounded_rectangle(const QRectF& rect, double radius) {
        drawing_.lines.addRoundedRect(rect, radius, radius);
    }
    void ellipse(QPointF centre, double radius_x, double radius_y) {
        drawing_.lines.addEllipse(centre, radius_x, radius_y);
    }
    void path(const QPainterPath& curve) { drawing_.lines.addPath(curve); }
    void solid(const QPainterPath& shape) { drawing_.solids.addPath(shape); }
    void solid_rectangle(const QRectF& rect) { drawing_.solids.addRect(rect); }
    void dot(QPointF centre, double radius) { drawing_.solids.addEllipse(centre, radius, radius); }
    /// An arrow head: two strokes back from the tip, against the direction it points in.
    void head(QPointF tip, QPointF direction, double length) {
        const QPointF along = direction / std::hypot(direction.x(), direction.y());
        const QPointF across(-along.y(), along.x());
        polyline(
            {tip - along * length + across * length, tip, tip - along * length - across * length});
    }
    /// The parts of a closed curve in dashes, as the selection tools draw their shapes: count
    /// dashes evenly round it.
    void dashed_curve(const QPainterPath& curve, int count) {
        const double length = curve.length();
        const double period = length / count;
        const double core = std::max(0.2, period * 0.63 - icon_stroke);
        constexpr int steps = 4;
        for (int i = 0; i < count; ++i) {
            const double start = i * period;
            drawing_.lines.moveTo(curve.pointAtPercent(curve.percentAtLength(start)));
            for (int step = 1; step <= steps; ++step) {
                drawing_.lines.lineTo(
                    curve.pointAtPercent(curve.percentAtLength(start + core * step / steps)));
            }
        }
    }

    [[nodiscard]] IconDrawing take() { return std::move(drawing_); }

  private:
    void add_points(std::initializer_list<QPointF> points) {
        bool first = true;
        for (const QPointF& point : points) {
            if (first) {
                drawing_.lines.moveTo(point);
                first = false;
            } else {
                drawing_.lines.lineTo(point);
            }
        }
    }

    IconSnap snap_;
    IconDrawing drawing_;
};

/// The graph of a function of x from left to right, through points close together.
QPainterPath graph(double left, double right, const std::function<double(double)>& y) {
    QPainterPath path;
    // A point every fifth of a unit or closer.
    const int steps = std::max(1, static_cast<int>(std::ceil((right - left) * 5.0)));
    path.moveTo(left, y(left));
    for (int i = 1; i <= steps; ++i) {
        const double x = left + (right - left) * i / steps;
        path.lineTo(x, y(x));
    }
    return path;
}

double gaussian(double x, double centre, double width) {
    const double u = (x - centre) / width;
    return std::exp(-0.5 * u * u);
}

/// A star as it shows on an image with a telescope's spikes: four points, solid.
QPainterPath sparkle(QPointF centre, double radius, double waist) {
    QPainterPath star;
    star.moveTo(centre + QPointF(0.0, -radius));
    star.lineTo(centre + QPointF(waist, -waist));
    star.lineTo(centre + QPointF(radius, 0.0));
    star.lineTo(centre + QPointF(waist, waist));
    star.lineTo(centre + QPointF(0.0, radius));
    star.lineTo(centre + QPointF(-waist, waist));
    star.lineTo(centre + QPointF(-radius, 0.0));
    star.lineTo(centre + QPointF(-waist, -waist));
    star.closeSubpath();
    return star;
}

// --- Preprocessing -----------------------------------------------------------------------------

/// Frame Review: a strip of three frames shown one after the other, the one in the middle being
/// played, a solid triangle.
void frame_review(Pen& p) {
    p.rectangle(p.box(1.5, 3.5, 14.5, 12.5));
    p.line(p.at(5.5, 3.5), p.at(5.5, 12.5));
    p.line(p.at(10.5, 3.5), p.at(10.5, 12.5));
    QPainterPath play;
    play.moveTo(7.0, 6.0);
    play.lineTo(9.6, 8.0);
    play.lineTo(7.0, 10.0);
    play.closeSubpath();
    p.solid(play);
}

/// Calibration: a frame with what is done to it, a minus for the bias and dark taken away and a
/// stroke for the division by the flat.
void calibration(Pen& p) {
    p.rectangle(p.box(1.5, 2.5, 14.5, 13.5));
    p.line(p.at(4, 8), p.at(7.5, 8));
    p.line(p.at(9.5, 11), p.at(12, 5));
}

/// Local Normalisation: an upright frame whose sloping sky comes level with the reference's.
void local_normalisation(Pen& p) {
    p.rectangle(p.box(3.5, 1.5, 12.5, 14.5));
    p.polyline({p.at(5.5, 12), p.at(8, 8.5), p.at(10.5, 8.5)});
    p.dot(QPointF(8.5, 4.5), 1.0);
}

/// Integration: a stack of frames, the star in front the one they make together.
void integration(Pen& p) {
    p.polyline({p.at(6.5, 4.5), p.at(6.5, 2.5), p.at(14.5, 2.5), p.at(14.5, 9.5), p.at(12.5, 9.5)});
    p.polyline(
        {p.at(4.5, 6.5), p.at(4.5, 4.5), p.at(12.5, 4.5), p.at(12.5, 11.5), p.at(10.5, 11.5)});
    p.rectangle(p.box(2.5, 6.5, 10.5, 13.5));
    p.dot(QPointF(6.5, 10.0), 1.4);
}

/// Cosmetic correction: a grid of pixels, the one in the middle put right from those around it.
void cosmetic_correction(Pen& p) {
    for (const double y : {3.0, 8.0, 13.0}) {
        for (const double x : {3.0, 8.0, 13.0}) {
            if (x != 8.0 || y != 8.0) {
                p.dot(QPointF(x, y), 1.3);
            }
        }
    }
    p.rectangle(p.box(6.5, 6.5, 9.5, 9.5));
    p.line(p.at(8, 4.5), p.at(8, 6.5));
    p.line(p.at(8, 9.5), p.at(8, 11.5));
}

/// Line Pattern Removal: rows of a sensor, one of them a solid band, and a column that sits
/// apart from halfway down.
void line_pattern_removal(Pen& p) {
    p.line(p.at(1.5, 3.5), p.at(14.5, 3.5));
    p.solid_rectangle(p.solid_box(2, 7, 14, 9));
    p.line(p.at(1.5, 12.5), p.at(14.5, 12.5));
    p.line(p.at(10.5, 9), p.at(10.5, 14.5));
}

/// Debayer: a cell of 2 x 2 pixels of a Bayer pattern, the two greens solid.
void debayer(Pen& p) {
    p.rectangle(p.box(2.5, 2.5, 6.5, 6.5));
    p.rectangle(p.box(9.5, 9.5, 13.5, 13.5));
    p.solid_rectangle(p.solid_box(9, 2, 14, 7));
    p.solid_rectangle(p.solid_box(2, 9, 7, 14));
}

/// Star Alignment: a frame turned against the one behind it, a star in each at the same place.
void star_alignment(Pen& p) {
    p.rectangle(p.box(1.5, 1.5, 11.5, 11.5));
    p.polyline(
        {p.at(7.0, 4.2), p.at(14.6, 6.4), p.at(12.4, 14.0), p.at(4.8, 11.8), p.at(7.0, 4.2)});
    p.dot(QPointF(8.5, 8.5), 1.4);
}

/// Drizzle Integration: a frame on a grid twice as fine, a drop turned onto it across the
/// lines of the grid and a smaller one in a corner.
void drizzle_integration(Pen& p) {
    p.rectangle(p.box(1.5, 1.5, 14.5, 14.5));
    p.line(p.at(8.0, 1.5), p.at(8.0, 14.5));
    p.line(p.at(1.5, 8.0), p.at(14.5, 8.0));
    QPainterPath drop;
    drop.moveTo(7.6, 3.6);
    drop.lineTo(11.6, 6.6);
    drop.lineTo(8.6, 10.6);
    drop.lineTo(4.6, 7.6);
    drop.closeSubpath();
    p.solid(drop);
    p.solid_rectangle(p.solid_box(10.5, 10.5, 12.5, 12.5));
}

// --- The processes -----------------------------------------------------------------------------

/// Crop: the two crop marks of a cutter, crossing at the corners of the part that is kept.
void crop(Pen& p) {
    p.polyline({p.at(5, 2), p.at(5, 12), p.at(14, 12)});
    p.polyline({p.at(2, 5), p.at(12, 5), p.at(12, 14)});
}

/// Rotate: a frame, and the arrow of a turn about its corner.
void rotate(Pen& p) {
    p.rectangle(p.box(1.5, 5.5, 10.5, 14.5));
    QPainterPath turn;
    turn.arcMoveTo(QRectF(7.0, 2.0, 6.0, 6.0), 180.0);
    turn.arcTo(QRectF(7.0, 2.0, 6.0, 6.0), 180.0, -180.0);
    p.path(turn);
    p.head(turn.currentPosition() + QPointF(0.0, 1.0), QPointF(0.0, 1.0), 1.5);
}

/// Resample: a grid of four pixels and the one pixel it becomes, with an arrow between.
void resample(Pen& p) {
    p.rectangle(p.box(1.5, 1.5, 9.5, 9.5));
    p.line(p.at(5.5, 1.5), p.at(5.5, 9.5));
    p.line(p.at(1.5, 5.5), p.at(9.5, 5.5));
    p.rectangle(p.box(11.5, 11.5, 14.5, 14.5));
    p.line(QPointF(9.5, 9.5), QPointF(11.0, 11.0));
    p.head(QPointF(11.0, 11.0), QPointF(1.0, 1.0), 1.4);
}

/// Gradient Removal: a sky that rises towards one side, brought down to a level line.
void gradient_removal(Pen& p) {
    p.line(QPointF(2.4, 9.6), QPointF(13.6, 3.0));
    p.line(p.at(2.5, 13.5), p.at(13.5, 13.5));
    p.line(p.at(10.5, 6.5), p.at(10.5, 11.0));
    p.head(p.at(10.5, 11.0), QPointF(0, 1), 2.0);
}

/// Gradient Removal by Reference: Gradient Removal's slope brought down to the flat line, with a
/// small frame at the top left, the reference that tells the gradient from the sky.
void reference_gradient_removal(Pen& p) {
    p.rectangle(p.box(2, 2, 7, 6));
    p.line(QPointF(2.4, 11.0), QPointF(13.6, 6.0));
    p.line(p.at(2.5, 13.5), p.at(13.5, 13.5));
    p.line(p.at(10.5, 8.5), p.at(10.5, 11.0));
    p.head(p.at(10.5, 11.0), QPointF(0, 1), 2.0);
}

/// Halo Removal: a star as a dot in the ring of its halo, and the arrow that brings the halo down
/// to the level line beside it.
void halo_removal(Pen& p) {
    p.dot(QPointF(6.0, 6.5), 1.6);
    p.ellipse(QPointF(6.0, 6.5), 4.0, 4.0);
    p.line(p.at(2.5, 13.5), p.at(13.5, 13.5));
    p.line(p.at(12.5, 3.5), p.at(12.5, 10.5));
    p.head(p.at(12.5, 10.5), QPointF(0, 1), 2.0);
}

/// Neutral Background: the background levels of three channels brought together into one.
void neutral_background(Pen& p) {
    const QPointF meet = p.at(10.5, 9.5);
    for (const double y : {3.0, 14.0}) {
        QPainterPath lane;
        lane.moveTo(p.at(2, y));
        lane.cubicTo(QPointF(6.5, p.at(2, y).y()), QPointF(6.5, meet.y()), meet);
        p.path(lane);
    }
    p.line(p.at(2, 9.5), p.at(14, 9.5));
}

/// Linear Fit: pairs of samples as dots between two axes, the straight line fitted through them,
/// and one dot far from it that does not pull it.
void linear_fit(Pen& p) {
    p.polyline({QPointF(2.0, 2.0), QPointF(2.0, 14.0), QPointF(14.0, 14.0)});
    p.line(QPointF(4.0, 12.0), QPointF(14.0, 3.0));
    for (const QPointF& pair :
         {QPointF(6.0, 8.6), QPointF(8.5, 9.2), QPointF(10.5, 5.0), QPointF(12.5, 6.4)}) {
        p.dot(pair, 1.2);
    }
    p.dot(QPointF(5.5, 4.0), 1.2);
}

/// Spectrophotometric Colour Calibration: the spectrum of a star, a hump over the wavelengths,
/// above the three bands of the channels.
void spectrophotometric_colour_calibration(Pen& p) {
    p.path(graph(2.0, 14.0, [](double x) {
        const double t = (x - 6.0) / 4.5;
        return 10.0 - 7.0 * std::exp(-t * t);
    }));
    for (const double left : {2.0, 6.5, 11.0}) {
        p.solid_rectangle(p.solid_box(left, 12, left + 3, 14));
    }
}

/// The two emission lines above three independent colour channels.
void duo_narrowband_calibration(Pen& p) {
    p.polyline({p.at(2, 9.5), p.at(4, 9.5), p.at(5, 3.5), p.at(6, 9.5), p.at(10, 9.5), p.at(11, 2),
                p.at(12, 9.5), p.at(14, 9.5)});
    for (const double left : {2.0, 6.5, 11.0}) {
        p.solid_rectangle(p.solid_box(left, 12, left + 3, 14));
    }
}

/// Broadband Star Colour: a star above the three bands of the broadband channels, a narrow
/// line in the first of them standing for the narrowband filter it is seen through.
void broadband_star_colour(Pen& p) {
    p.solid(sparkle(QPointF(8.0, 5.5), 3.6, 0.9));
    for (const double left : {2.0, 6.5, 11.0}) {
        p.rectangle(p.box(left, 11, left + 3, 14));
    }
    p.line(p.at(3.5, 10), p.at(3.5, 14));
}

/// Flux Calibration: a star in the ring of its aperture above a ruler, the light of the stars
/// measured in a unit.
void flux_calibration(Pen& p) {
    p.ellipse(QPointF(8.0, 6.5), 4.5, 4.5);
    p.dot(p.at(8.0, 6.5), 1.6);
    p.line(p.at(1.5, 14.0), p.at(14.5, 14.0));
    for (const double x : {1.5, 4.75, 8.0, 11.25, 14.5}) {
        p.line(p.at(x, x == 8.0 ? 11.5 : 12.5), p.at(x, 14.0));
    }
}

/// Colour Balance: three overlapping circles, the three colour channels mixed.
void colour_balance(Pen& p) {
    p.ellipse(QPointF(8.0, 5.6), 3.3, 3.3);
    p.ellipse(QPointF(5.7, 9.6), 3.3, 3.3);
    p.ellipse(QPointF(10.3, 9.6), 3.3, 3.3);
}

/// SCNR (identifier green_cast_removal): three channels as bars, the middle one, standing for
/// the colour that is removed, pushed down to the others.
void scnr(Pen& p) {
    for (const double left : {2.0, 6.5, 11.0}) {
        p.solid_rectangle(p.solid_box(left, 9, left + 3, 14));
    }
    p.line(p.at(8, 2), p.at(8, 6.5));
    p.head(p.at(8, 6.5), QPointF(0, 1), 2.2);
}

/// Convert to sRGB: the triangle of a wide colour space, and the smaller one of sRGB in it,
/// filled.
void convert_to_srgb(Pen& p) {
    QPainterPath wide;
    wide.moveTo(6.2, 2.0);
    wide.lineTo(14.0, 9.4);
    wide.lineTo(3.4, 14.0);
    wide.closeSubpath();
    p.path(wide);
    QPainterPath inner;
    inner.moveTo(6.9, 6.4);
    inner.lineTo(10.6, 9.5);
    inner.lineTo(5.7, 11.6);
    inner.closeSubpath();
    p.solid(inner);
}

/// Saturation: a drop of colour, filled to half.
void saturation(Pen& p) {
    QPainterPath drop;
    drop.moveTo(8.0, 2.2);
    drop.cubicTo(8.8, 4.0, 12.0, 6.6, 12.0, 9.6);
    drop.cubicTo(12.0, 11.9, 10.2, 13.7, 8.0, 13.7);
    drop.cubicTo(5.8, 13.7, 4.0, 11.9, 4.0, 9.6);
    drop.cubicTo(4.0, 6.6, 7.2, 4.0, 8.0, 2.2);
    drop.closeSubpath();
    p.path(drop);
    QPainterPath level;
    level.moveTo(5.2, 9.6);
    level.arcTo(QRectF(5.2, 6.8, 5.6, 5.6), 180.0, 180.0);
    level.closeSubpath();
    p.solid(level);
}

/// Colour Ranges: the colour circle as a ring, with one range of it filled.
void colour_ranges(Pen& p) {
    p.ellipse(QPointF(8.0, 8.0), 6.0, 6.0);
    p.ellipse(QPointF(8.0, 8.0), 3.0, 3.0);
    QPainterPath range;
    range.arcMoveTo(QRectF(2.0, 2.0, 12.0, 12.0), 15.0);
    range.arcTo(QRectF(2.0, 2.0, 12.0, 12.0), 15.0, 75.0);
    range.arcTo(QRectF(5.0, 5.0, 6.0, 6.0), 90.0, -75.0);
    range.closeSubpath();
    p.solid(range);
}

/// The histogram of a linear image: a steep peak near black with a long tail.
QPainterPath histogram_peak(double left, double peak, double base, double top) {
    return graph(left, left + 7.5, [=](double x) {
        const double width = x < peak ? 0.55 : 1.6;
        return base - (base - top) * gaussian(x, peak, width);
    });
}

/// Auto Stretch: the histogram, pushed to the right without asking.
void auto_stretch(Pen& p) {
    p.line(p.at(2, 13.5), p.at(14, 13.5));
    p.path(histogram_peak(2.0, 4.0, 13.5, 3.0));
    p.line(p.at(7.5, 5), p.at(13.5, 5));
    p.head(p.at(13.5, 5), QPointF(1, 0), 2.2);
}

/// Display Stretch: a screen on its foot, with the steep curve of a midtone transfer on it: how
/// the image is shown, not what it holds.
void display_stretch(Pen& p) {
    p.rounded_rectangle(p.box(1.5, 2.5, 14.5, 11.5), 1.0);
    p.path(graph(3.5, 12.5, [](double x) {
        const double t = (x - 3.5) / 9.0;
        return 9.5 - 5.0 * t * 1.15 / (t + 0.15);
    }));
    p.line(p.at(8, 11.5), p.at(8, 13.5));
    p.line(p.at(5, 13.5), p.at(11, 13.5));
}

/// Balanced Stretch: the rising cumulative histogram between black and white.
void balanced_stretch(Pen& p) {
    p.path(graph(3.0, 13.0, [](double x) { return 12.5 - 9.0 / (1.0 + std::exp(8.0 - x)); }));
    p.dot(p.at(3.5, 3.5), 2.25);
    p.ellipse(p.at(12.5, 12.5), 2.1, 2.1);
}

/// Statistical Stretch: the bell of the sky's histogram, cut at the black point a few noise
/// widths below its peak, with the marker of the median under the peak.
void statistical_stretch(Pen& p) {
    p.line(p.at(2, 11.5), p.at(14, 11.5));
    p.path(graph(5.0, 14.0, [](double x) { return 11.5 - 9.0 * gaussian(x, 9.5, 1.6); }));
    p.line(p.at(5.0, 8.0), p.at(5.0, 14.5));
    QPainterPath marker;
    marker.moveTo(9.5, 12.4);
    marker.lineTo(11.3, 14.6);
    marker.lineTo(7.7, 14.6);
    marker.closeSubpath();
    p.solid(marker);
}

/// Detail-Preserving Stretch: the steep curve of the sky from black and below it a flatter one
/// for bright surroundings, both reaching white, and under them a small star in the ring of its
/// surroundings.
void detail_preserving_stretch(Pen& p) {
    p.dot(p.at(11.3, 11.3), 1.1);
    p.ellipse(p.at(11.3, 11.3), 2.9, 2.9);
    for (const double sigma : {0.06, 0.6}) {
        p.path(graph(2.5, 13.5, [sigma](double x) {
            const double t = (x - 2.5) / 11.0;
            return 13.5 - 10.5 * t * (1.0 + sigma) / (t + sigma);
        }));
    }
}

/// Masked Stretch: a staircase climbing in many small steps, each lower than the one before, and
/// under it a star that the steps leave small.
void masked_stretch(Pen& p) {
    p.polyline({p.at(2.0, 14.0), p.at(2.0, 9.5), p.at(5.0, 9.5), p.at(5.0, 6.5), p.at(8.0, 6.5),
                p.at(8.0, 4.5), p.at(11.0, 4.5), p.at(11.0, 3.0), p.at(14.0, 3.0)});
    p.dot(p.at(11.0, 11.0), 2.0);
}

/// Histogram Stretch: the histogram with the three points under it, black, midtone and white.
void midtone_stretch(Pen& p) {
    p.line(p.at(2, 9.5), p.at(14, 9.5));
    p.path(histogram_peak(2.5, 5.0, 9.5, 2.0));
    for (const double x : {3.3, 7.5, 12.7}) {
        QPainterPath marker;
        marker.moveTo(x, 10.8);
        marker.lineTo(x + 1.9, 14.2);
        marker.lineTo(x - 1.9, 14.2);
        marker.closeSubpath();
        p.solid(marker);
    }
}

/// Arcsinh Stretch: the curve of the inverse hyperbolic sine on its axes, steep from black.
void arcsinh_stretch(Pen& p) {
    p.polyline({p.at(2.5, 2.5), p.at(2.5, 13.5), p.at(13.5, 13.5)});
    p.path(graph(2.5, 13.5, [](double x) {
        return 13.5 - 10.5 * std::asinh(20.0 * (x - 2.5) / 11.0) / std::asinh(20.0);
    }));
}

/// Generalised Hyperbolic Stretch: its curve, steepest at the symmetry point, which the marker
/// under the base line sets.
void generalised_hyperbolic_stretch(Pen& p) {
    p.line(p.at(2, 10.5), p.at(14, 10.5));
    p.path(graph(2.0, 14.0,
                 [](double x) { return 9.2 - 6.8 * (0.5 + 0.5 * std::tanh((x - 7.5) / 1.6)); }));
    QPainterPath marker;
    marker.moveTo(7.5, 11.7);
    marker.lineTo(9.5, 14.4);
    marker.lineTo(5.5, 14.4);
    marker.closeSubpath();
    p.solid(marker);
}

/// Star Stretch: a star, and beside it an arrow up from its base line: stars lifted alone.
void star_stretch(Pen& p) {
    p.line(p.at(2, 13.5), p.at(14, 13.5));
    p.line(p.at(4.0, 11.5), p.at(4.0, 3.0));
    p.head(p.at(4.0, 3.0), QPointF(0, -1), 2.0);
    p.solid(sparkle(QPointF(10.0, 7.5), 4.0, 1.0));
}

/// Faint Stars: two stars with rays of light and two faint points.
void faint_stars(Pen& p) {
    p.solid(sparkle(QPointF(10.5, 5.5), 4.5, 1.2));
    p.solid(sparkle(QPointF(4.5, 10.0), 3.2, 0.9));
    p.dot(p.at(9.5, 13.0), 1.3);
    p.dot(p.at(3.5, 3.5), 1.1);
}

/// Curves: a tone curve through two points in its square.
void curves(Pen& p) {
    p.rectangle(p.box(2.5, 2.5, 13.5, 13.5));
    QPainterPath curve;
    curve.moveTo(2.5, 13.5);
    curve.cubicTo(11.5, 13.5, 4.5, 2.5, 13.5, 2.5);
    p.path(curve);
    p.dot(curve.pointAtPercent(0.28), 1.5);
    p.dot(curve.pointAtPercent(0.72), 1.5);
}

/// Dynamic Range Compression: a broad bright hump with fine ripples on its top, pressed down from
/// above: the large difference flattened, the fine structure enlarged.
void dynamic_range_compression(Pen& p) {
    p.line(p.at(2, 13.5), p.at(14, 13.5));
    p.path(graph(2.0, 14.0, [](double x) {
        const double plateau =
            1.0 / ((1.0 + std::exp(-(x - 4.6) * 2.2)) * (1.0 + std::exp((x - 11.4) * 2.2)));
        return 12.5 - plateau * (5.2 + 1.1 * std::cos((x - 8.0) * 3.1415926535 / 1.4));
    }));
    p.line(p.at(8, 1.5), p.at(8, 4.5));
    p.head(p.at(8, 4.5), QPointF(0, 1), 2.0);
}

/// Adaptive Histogram Equalisation: the bars of a histogram on their base line, the two tallest
/// cut flat at the contrast limit, which runs on to either side in a dash.
void adaptive_histogram_equalisation(Pen& p) {
    p.line(p.at(2, 13.5), p.at(14, 13.5));
    p.polyline({p.at(2.5, 13.5), p.at(2.5, 10.5), p.at(5.0, 10.5), p.at(5.0, 5.5),
                p.at(10.0, 5.5), p.at(10.0, 8.5), p.at(12.5, 8.5), p.at(12.5, 13.5)});
    p.line(p.at(7.5, 5.5), p.at(7.5, 13.5));
    p.line(p.at(2.0, 5.5), p.at(3.5, 5.5));
    p.line(p.at(11.5, 5.5), p.at(14.0, 5.5));
}

/// Invert: a dark square and a light one under an arrow that points both ways, as black and
/// white trade places.
void invert(Pen& p) {
    p.solid_rectangle(p.solid_box(2, 8, 7, 13));
    p.rectangle(p.box(9.5, 8.5, 13.5, 12.5));
    QPainterPath arc;
    arc.moveTo(4.5, 5.6);
    arc.quadTo(8.0, 0.6, 11.5, 5.6);
    p.path(arc);
    p.head(QPointF(4.5, 5.6), QPointF(-0.6, 1.0), 1.8);
    p.head(QPointF(11.5, 5.6), QPointF(0.6, 1.0), 1.8);
}

/// Wavelet Noise Reduction: a row of pixels, grainy at the left and smooth at the right.
void wavelet_noise_reduction(Pen& p) {
    p.polyline({QPointF(2.0, 10.0), QPointF(3.2, 6.2), QPointF(4.4, 13.6), QPointF(5.6, 7.4),
                QPointF(6.8, 12.4), QPointF(8.0, 10.0), p.at(14, 10)});
}

/// Wavelet Sharpening: the wavelet of the finest scale, a narrow peak between two dips.
void wavelet_sharpening(Pen& p) {
    p.path(graph(2.0, 14.0, [](double x) {
        const double u = (x - 8.0) / 1.5;
        return 9.6 - 7.4 * (1.0 - u * u) * std::exp(-0.5 * u * u);
    }));
}

/// Dark Structure Enhancement: a level line with a shallow dip, and below it the same line with
/// the dip deepened.
void dark_structure_enhancement(Pen& p) {
    p.path(graph(2.0, 14.0, [](double x) { return 3.0 + 3.0 * gaussian(x, 8.0, 1.6); }));
    p.path(graph(2.0, 14.0, [](double x) { return 7.5 + 6.5 * gaussian(x, 8.0, 1.6); }));
}

/// Multiscale Detail: three waves one above the other, each twice as long as the one above: the
/// scales of the image, each changed on its own.
void multiscale_detail(Pen& p) {
    for (int row = 0; row < 3; ++row) {
        const double period = 3.0 * std::pow(2.0, row);
        const double base = 3.5 + 4.5 * row;
        p.path(graph(2.0, 14.0, [=](double x) {
            return base - 1.3 * std::sin((x - 2.0) * 2.0 * 3.1415926535 / period);
        }));
    }
}

/// Unsharp Mask: an edge with the overshoot on either side that sharpening gives it, on its base
/// line.
void unsharp_mask(Pen& p) {
    const auto step = [](double x, double steepness) {
        return 1.0 / (1.0 + std::exp(-(x - 8.0) * steepness));
    };
    p.path(graph(2.0, 14.0, [&](double x) {
        const double value = step(x, 3.0) + 0.9 * (step(x, 3.0) - step(x, 0.8));
        return 11.8 - 7.6 * value;
    }));
}

/// Gaussian Blur: the bell curve of the Gaussian on its base line.
void gaussian_blur(Pen& p) {
    p.line(p.at(2, 12.5), p.at(14, 12.5));
    p.path(graph(2.0, 14.0, [](double x) { return 12.5 - 8.5 * gaussian(x, 8.0, 1.8); }));
}

/// Convolution: a kernel of three by three weights in a frame, each a dot of its size: the
/// corners light, the sides heavier, the middle heaviest.
void convolution(Pen& p) {
    p.rectangle(p.box(2, 2, 14, 14));
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const int weight = (row == 1 ? 2 : 1) * (column == 1 ? 2 : 1);
            const double radius = weight == 1 ? 0.7 : weight == 2 ? 1.1 : 1.7;
            p.dot(QPointF(4.5 + 3.5 * column, 4.5 + 3.5 * row), radius);
        }
    }
}

/// Star Selection: a star with a selection round it in dashes.
void star_selection(Pen& p) {
    QPainterPath ring;
    ring.addEllipse(QPointF(8.0, 8.0), 6.0, 6.0);
    p.dashed_curve(ring, 9);
    p.solid(sparkle(QPointF(8.0, 8.0), 3.6, 0.9));
}

/// Range Selection: a histogram with the range between two limits taken.
void brightness_selection(Pen& p) {
    const QPainterPath hump = graph(
        2.0, 14.0, [](double x) { return 13.5 - 10.5 * gaussian(x, 6.0, x < 6.0 ? 1.6 : 2.8); });
    p.path(hump);
    QPainterPath under = hump;
    under.lineTo(14.0, 14.2);
    under.lineTo(2.0, 14.2);
    under.closeSubpath();
    QPainterPath range;
    range.addRect(QRectF(QPointF(7.5, 0.0), QPointF(10.5, 14.2)));
    p.solid(under.intersected(range));
}

/// Morphological Filter: a shape and the outline it grows to with a disk.
void morphological_filter(Pen& p) {
    p.solid_rectangle(p.solid_box(6, 6, 10, 10));
    p.rounded_rectangle(p.box(3, 3, 13, 13), 3.0);
}

/// Pixel Math: the sign of a sum, a formula.
void pixel_math(Pen& p) {
    p.polyline({p.at(12, 4.5), p.at(12, 3), p.at(3.5, 3), p.at(8, 8), p.at(3.5, 13), p.at(12, 13),
                p.at(12, 11.5)});
}

/// Image Header: the records of a header, each a short name, the sign = and a value.
void image_header(Pen& p) {
    for (const double y : {3.5, 8.0, 12.5}) {
        p.line(p.at(1.5, y), p.at(5, y));
        p.line(p.at(6.5, y - 1), p.at(9, y - 1));
        p.line(p.at(6.5, y + 1), p.at(9, y + 1));
        p.line(p.at(10.5, y), p.at(14.5, y));
    }
}

// --- The commands on channels ------------------------------------------------------------------

// Combining and splitting share one way of being drawn: a wide outlined rectangle is a colour
// image, a row of three small solid tiles its channels as one-channel images, and lines lead from
// what goes in to what comes out. The extractions picture the one value they give per pixel.

/// Three one-channel images as tiles in a row, from top to top + 2.5.
void channel_tiles(Pen& p, double top) {
    for (const double left : {2.0, 6.5, 11.0}) {
        p.solid_rectangle(p.solid_box(left, top, left + 3, top + 2.5));
    }
}

/// Lines from below or above the middles of the tiles, at tiles_y, drawn together to the edge of
/// the colour image at image_y; a gap keeps them apart from the tiles.
void channel_lines(Pen& p, double tiles_y, double image_y) {
    for (const auto& [tile, image] :
         {std::pair{3.5, 6.0}, std::pair{8.0, 8.0}, std::pair{12.5, 10.0}}) {
        p.line(p.at(tile, tiles_y), p.at(image, image_y));
    }
}

/// Combine Channels: three one-channel images led into one colour image.
void combine_channels(Pen& p) {
    channel_tiles(p, 2.0);
    channel_lines(p, 6.0, 9.5);
    p.rectangle(p.box(2.5, 9.5, 13.5, 14));
}

/// LRGB Combination: the luminance, one wide tile, led into a colour image that holds the three
/// channels as small tiles.
void lrgb_combination(Pen& p) {
    p.solid_rectangle(p.solid_box(2, 2, 14, 4));
    p.line(p.at(8, 4.5), p.at(8, 7));
    p.rectangle(p.box(2, 7, 14, 14));
    for (const double left : {4.0, 7.0, 10.0}) {
        p.solid_rectangle(p.solid_box(left, 9.5, left + 2, 11.5));
    }
}

/// Add Narrowband: one narrow tile, the line, plus a colour image, a frame that holds the three
/// channels as small tiles one above the other.
void add_narrowband(Pen& p) {
    p.solid_rectangle(p.solid_box(2, 3, 4, 13));
    p.line(p.at(5, 8), p.at(8, 8));
    p.line(p.at(6.5, 6.5), p.at(6.5, 9.5));
    p.rectangle(p.box(9.5, 2.5, 14, 13.5));
    for (const double top : {4.0, 7.0, 10.0}) {
        p.solid_rectangle(p.solid_box(11, top, 12.5, top + 2));
    }
}

/// Split Channels: one colour image led apart into three one-channel images.
void split_channels(Pen& p) {
    p.rectangle(p.box(2.5, 2, 13.5, 6.5));
    channel_lines(p, 9.5, 6.5);
    channel_tiles(p, 11.0);
}

/// Dual-Band Separation: one colour image, standing, led apart into two one-channel images, its
/// two lines, one above the other.
void dual_band_separation(Pen& p) {
    p.rectangle(p.box(2.5, 2.5, 7, 13.5));
    p.line(p.at(7, 6.5), p.at(10, 4.75));
    p.line(p.at(7, 9.5), p.at(10, 11.25));
    p.solid_rectangle(p.solid_box(11, 3, 14, 6.5));
    p.solid_rectangle(p.solid_box(11, 9.5, 14, 13));
}

/// Continuum Subtraction: a spectrum of an emission line on its continuum, with the continuum
/// taken away: the line stands alone above a dashed floor where the continuum was, and a minus
/// sign beside it.
void continuum_subtraction(Pen& p) {
    p.polyline({p.at(5.5, 12.5), p.at(8.5, 12.5), p.at(10, 3), p.at(11.5, 12.5), p.at(14.5, 12.5)});
    for (const double left : {5.5, 8.0, 12.0}) {
        p.line(p.at(left, 14.5), p.at(left + 1.5, 14.5));
    }
    p.line(p.at(1.5, 6.5), p.at(5, 6.5));
}

/// Extract Luminance: the luminance, the light itself: a sun with its rays.
void extract_luminance(Pen& p) {
    const QPointF centre(8.0, 8.0);
    p.dot(centre, 2.6);
    for (int ray = 0; ray < 8; ++ray) {
        const double angle = ray * 3.14159265358979 / 4.0;
        const QPointF along(std::cos(angle), -std::sin(angle));
        p.line(centre + along * 4.6, centre + along * 6.2);
    }
}

// --- Astrometry --------------------------------------------------------------------------------

/// Plate Solve: three stars joined into the triangle that is looked for in the catalogue, between
/// the ticks of a grid of the sky.
void plate_solve(Pen& p) {
    const QPointF first = p.at(3.5, 11.5);
    const QPointF second = p.at(12.5, 9.5);
    const QPointF third = p.at(6.5, 4.0);
    p.polyline({first, second, third, first});
    for (const QPointF star : {first, second, third}) {
        p.dot(star, 1.5);
    }
    for (const double along : {5.0, 11.0}) {
        p.line(p.at(along, 14.5), p.at(along, 13.0));
        p.line(p.at(14.5, along), p.at(13.0, along));
    }
}

/// Annotation: a galaxy's ellipse joined by a leader to its label, two lines of text, over the
/// tick of a grid.
void annotate(Pen& p) {
    p.ellipse(p.at(5.0, 11.0), 3.5, 2.2);
    p.dot(p.at(5.0, 11.0), 1.0);
    p.line(p.at(7.5, 8.5), p.at(9.5, 5.5));
    p.line(p.at(9.5, 2.5), p.at(14.5, 2.5));
    p.line(p.at(9.5, 5.5), p.at(13.0, 5.5));
    p.line(p.at(14.5, 10.0), p.at(14.5, 14.5));
}

// --- Mosaic ------------------------------------------------------------------------------------

/// Reproject to Sky Grid: a field turned against the sky, set onto the squares of the grid.
void sky_grid_reprojection(Pen& p) {
    for (const double along : {2.0, 8.0, 14.0}) {
        p.line(p.at(along, 2.0), p.at(along, 14.0));
        p.line(p.at(2.0, along), p.at(14.0, along));
    }
    QPainterPath field;
    field.moveTo(4.5, 7.0);
    field.lineTo(9.5, 4.0);
    field.lineTo(12.0, 9.0);
    field.lineTo(7.0, 12.0);
    field.closeSubpath();
    p.solid(field);
}

/// Join Fields: two fields overlapping, their common part filled: joined into one image.
void field_join(Pen& p) {
    p.rectangle(p.box(2, 2, 10.5, 10.5));
    p.rectangle(p.box(5.5, 5.5, 14, 14));
    p.solid_rectangle(p.solid_box(6.5, 6.5, 9.5, 9.5));
}

/// Match Fields: two fields side by side, overlapping, a star in their common part measured in
/// both, and one level under both of them.
void field_match(Pen& p) {
    p.rectangle(p.box(1.5, 2.5, 9.5, 11.5));
    p.rectangle(p.box(6.5, 2.5, 14.5, 11.5));
    p.dot(p.at(8.0, 7.0), 1.25);
    p.line(p.at(1.5, 14.0), p.at(14.5, 14.0));
}

// --- Information -------------------------------------------------------------------------------

/// Statistics: two box plots, each the box from the lower to the upper quartile with its median
/// across and the whiskers out to the extremes.
void statistics(Pen& p) {
    const auto box_plot = [&p](double centre, double half, double low, double box_low,
                               double median, double box_high, double high) {
        p.rectangle(p.box(centre - half, box_high, centre + half, box_low));
        p.line(p.at(centre - half, median), p.at(centre + half, median));
        p.line(p.at(centre, box_high), p.at(centre, high));
        p.line(p.at(centre, box_low), p.at(centre, low));
        p.line(p.at(centre - 1.5, high), p.at(centre + 1.5, high));
        p.line(p.at(centre - 1.5, low), p.at(centre + 1.5, low));
    };
    box_plot(4.5, 2.5, 14.0, 11.0, 8.5, 5.5, 2.0);
    box_plot(11.5, 2.5, 12.5, 10.0, 8.0, 6.5, 4.5);
}

/// Line Profile: a curve over its two axes, and below them the line it was read along, with its
/// two ends.
void line_profile(Pen& p) {
    p.polyline({p.at(1.5, 1.5), p.at(1.5, 10.5), p.at(14.5, 10.5)});
    p.polyline({p.at(3.0, 8.5), p.at(5.5, 7.5), p.at(8.0, 3.0), p.at(10.5, 6.5), p.at(14.0, 5.0)});
    p.line(p.at(3.0, 13.5), p.at(13.0, 13.5));
    p.dot(p.at(3.0, 13.5), 1.2);
    p.dot(p.at(13.0, 13.5), 1.2);
}

/// Star Measurement: the profile of a star, and its full width at half maximum between two
/// ticks.
void star_measurement(Pen& p) {
    QPainterPath profile;
    for (int k = 0; k <= 26; ++k) {
        const double x = 1.5 + k * 0.5;
        const double q = (x - 8.0) / 2.6;
        const double y = 14.0 - 11.5 * std::exp(-0.5 * q * q);
        if (k == 0) {
            profile.moveTo(p.at(x, y));
        } else {
            profile.lineTo(p.at(x, y));
        }
    }
    p.path(profile);
    p.line(p.at(4.9, 8.25), p.at(11.1, 8.25));
    p.line(p.at(4.9, 6.75), p.at(4.9, 9.75));
    p.line(p.at(11.1, 6.75), p.at(11.1, 9.75));
}

/// Aberration Inspector: the lines between three by three crops, a round star in the centre and
/// stars drawn out towards the corners.
void aberration_inspector(Pen& p) {
    for (const double along : {5.83, 10.17}) {
        p.line(p.at(along, 1.5), p.at(along, 14.5));
        p.line(p.at(1.5, along), p.at(14.5, along));
    }
    p.dot(p.at(8.0, 8.0), 1.2);
    for (const auto& [x, y] : {std::pair{3.66, 3.66}, std::pair{12.34, 3.66},
                               std::pair{3.66, 12.34}, std::pair{12.34, 12.34}}) {
        const double dx = x < 8.0 ? -0.6 : 0.6;
        const double dy = y < 8.0 ? -0.6 : 0.6;
        p.line(p.at(x - dx, y - dy), p.at(x + dx, y + dy));
    }
}

/// Field Illumination: a frame with the rings of a falloff about its centre and the small ring
/// of a dust shadow between them.
void field_illumination(Pen& p) {
    p.rectangle(p.box(1.5, 2.5, 14.5, 13.5));
    p.ellipse(p.at(7.0, 8.0), 2.2, 1.7);
    p.ellipse(p.at(7.0, 8.0), 5.0, 3.9);
    p.ellipse(p.at(10.4, 8.0), 0.9, 0.9);
}

// --- The bridges to external tools ---------------------------------------------------------------

/// The mark of a bridge: an arrow leaving at the top right, to another program.
void external_mark(Pen& p) {
    p.line(QPointF(10.0, 6.0), p.at(13.5, 2.5));
    p.polyline({p.at(10.5, 2.5), p.at(13.5, 2.5), p.at(13.5, 5.5)});
}

/// Background extraction: a model of the background, a dome through samples, over the level.
void background_extraction(Pen& p) {
    p.line(p.at(2, 13.5), p.at(14, 13.5));
    QPainterPath dome;
    dome.moveTo(2.0, 11.0);
    dome.quadTo(8.0, 3.0, 14.0, 11.0);
    p.path(dome);
    for (const double share : {0.15, 0.5, 0.85}) {
        p.dot(dome.pointAtPercent(share), 1.3);
    }
}

/// Denoising: grain that fades away, coarse at the left and gone at the right.
void denoising(Pen& p) {
    for (const double y : {6.5, 10.0, 13.5}) {
        p.dot(QPointF(3.0, y), 1.5);
        p.dot(QPointF(6.5, y - 1.75), 1.1);
        if (y > 7.0) {
            p.dot(QPointF(10.0, y), 0.7);
        }
    }
    p.dot(QPointF(6.5, 13.5), 1.1);
}

/// Noise reduction: a grainy row above, the smooth row it becomes below.
void noise_reduction(Pen& p) {
    p.polyline({QPointF(2.0, 5.0), QPointF(3.4, 2.6), QPointF(4.8, 7.0), QPointF(6.2, 3.0),
                QPointF(7.6, 6.4), QPointF(8.8, 4.4)});
    p.line(p.at(5.5, 8.5), p.at(5.5, 11.5));
    p.head(p.at(5.5, 11.5), QPointF(0, 1), 1.8);
    p.line(p.at(2, 13.5), p.at(14, 13.5));
}

/// Noise reduction by a network: a grainy trace that runs on smooth, with the stage between as
/// a node.
void network_noise_reduction(Pen& p) {
    p.polyline({QPointF(2.0, 10.5), QPointF(3.0, 7.5), QPointF(4.0, 13.0), QPointF(5.0, 8.0),
                QPointF(6.0, 12.5), QPointF(7.0, 10.5)});
    p.ellipse(QPointF(9.0, 10.5), 1.8, 1.8);
    p.line(QPointF(10.8, 10.5), p.at(14, 10.5));
}

/// Denoising by similar patches: two patches of the image, alike, joined by an arc.
void patch_denoising(Pen& p) {
    p.rectangle(p.box(2.5, 9.5, 6.5, 13.5));
    p.rectangle(p.box(9.5, 9.5, 13.5, 13.5));
    QPainterPath arc;
    arc.moveTo(4.5, 9.0);
    arc.cubicTo(4.5, 4.5, 8.5, 4.5, 8.5, 6.5);
    p.path(arc);
    p.dot(QPointF(4.5, 11.5), 0.9);
    p.dot(QPointF(11.5, 11.5), 0.9);
}

/// Deconvolution: a blurred profile of a star and the sharp peak it gives back.
void deconvolution(Pen& p) {
    p.path(graph(2.0, 14.0, [](double x) { return 13.5 - 4.0 * gaussian(x, 7.0, 2.3); }));
    p.path(graph(4.8, 9.2, [](double x) { return 13.5 - 10.5 * gaussian(x, 7.0, 0.7); }));
}

/// Star removal: a star struck through.
void star_removal_struck(Pen& p) {
    p.solid(sparkle(QPointF(7.5, 9.5), 4.5, 1.1));
    p.line(QPointF(3.0, 5.0), QPointF(12.0, 14.0));
}

/// Star removal: a star taken away, a star and a minus.
void star_removal_minus(Pen& p) {
    p.solid(sparkle(QPointF(5.5, 6.5), 4.0, 1.0));
    p.line(p.at(8, 12.5), p.at(14, 12.5));
}

/// Green noise removal: three channels, the middle one with its excess cut off.
void green_noise_removal(Pen& p) {
    p.ellipse(QPointF(4.5, 10.0), 2.6, 2.6);
    p.ellipse(QPointF(11.5, 10.0), 2.6, 2.6);
    QPainterPath middle;
    middle.addEllipse(QPointF(8.0, 8.0), 2.6, 2.6);
    p.dashed_curve(middle, 5);
}

/// Unclipping stars: the profile of a star cut flat at the top, and its peak given back.
void unclip_stars(Pen& p) {
    p.path(graph(2.0, 12.0,
                 [](double x) { return std::max(8.5, 13.5 - 11.0 * gaussian(x, 6.75, 2.2)); }));
    p.line(p.at(6.5, 7), p.at(6.5, 2.5));
    p.head(p.at(6.5, 2.5), QPointF(0, -1), 2.0);
}

struct Symbol {
    std::string_view identifier;
    void (*draw)(Pen&);
    bool external;
};

// In the order of the groups of the tool panel (process_catalogue.cpp), then the bridges.
constexpr std::array symbols{
    Symbol{"frame_review", frame_review, false},
    Symbol{"calibration", calibration, false},
    Symbol{"cosmetic_correction", cosmetic_correction, false},
    Symbol{"line_pattern_removal", line_pattern_removal, false},
    Symbol{"debayer", debayer, false},
    Symbol{"star_alignment", star_alignment, false},
    Symbol{"local_normalisation", local_normalisation, false},
    Symbol{"integration", integration, false},
    Symbol{"drizzle_integration", drizzle_integration, false},
    Symbol{"crop", crop, false},
    Symbol{"rotate", rotate, false},
    Symbol{"resample", resample, false},
    Symbol{"gradient_removal", gradient_removal, false},
    Symbol{"reference_gradient_removal", reference_gradient_removal, false},
    Symbol{"halo_removal", halo_removal, false},
    Symbol{"neutral_background", neutral_background, false},
    Symbol{"combine_channels", combine_channels, false},
    Symbol{"lrgb_combination", lrgb_combination, false},
    Symbol{"add_narrowband", add_narrowband, false},
    Symbol{"split_channels", split_channels, false},
    Symbol{"dual_band_separation", dual_band_separation, false},
    Symbol{"continuum_subtraction", continuum_subtraction, false},
    Symbol{"extract_luminance", extract_luminance, false},
    Symbol{"plate_solve", plate_solve, false},
    Symbol{"annotate", annotate, false},
    Symbol{"sky_grid_reprojection", sky_grid_reprojection, false},
    Symbol{"field_match", field_match, false},
    Symbol{"field_join", field_join, false},
    Symbol{"convert_to_srgb", convert_to_srgb, false},
    Symbol{"linear_fit", linear_fit, false},
    Symbol{"duo_narrowband_calibration", duo_narrowband_calibration, false},
    Symbol{"spectrophotometric_colour_calibration", spectrophotometric_colour_calibration, false},
    Symbol{"broadband_star_colour", broadband_star_colour, false},
    Symbol{"flux_calibration", flux_calibration, false},
    Symbol{"colour_balance", colour_balance, false},
    Symbol{"green_cast_removal", scnr, false},
    Symbol{"saturation", saturation, false},
    Symbol{"colour_ranges", colour_ranges, false},
    Symbol{"display_stretch", display_stretch, false},
    Symbol{"auto_stretch", auto_stretch, false},
    Symbol{"statistical_stretch", statistical_stretch, false},
    Symbol{"balanced_stretch", balanced_stretch, false},
    Symbol{"detail_preserving_stretch", detail_preserving_stretch, false},
    Symbol{"masked_stretch", masked_stretch, false},
    Symbol{"midtone_stretch", midtone_stretch, false},
    Symbol{"arcsinh_stretch", arcsinh_stretch, false},
    Symbol{"generalised_hyperbolic_stretch", generalised_hyperbolic_stretch, false},
    Symbol{"star_stretch", star_stretch, false},
    Symbol{"faint_stars", faint_stars, false},
    Symbol{"curves", curves, false},
    Symbol{"dynamic_range_compression", dynamic_range_compression, false},
    Symbol{"adaptive_histogram_equalisation", adaptive_histogram_equalisation, false},
    Symbol{"invert", invert, false},
    Symbol{"wavelet_noise_reduction", wavelet_noise_reduction, false},
    Symbol{"wavelet_sharpening", wavelet_sharpening, false},
    Symbol{"dark_structure_enhancement", dark_structure_enhancement, false},
    Symbol{"multiscale_detail", multiscale_detail, false},
    Symbol{"unsharp_mask", unsharp_mask, false},
    Symbol{"gaussian_blur", gaussian_blur, false},
    Symbol{"convolution", convolution, false},
    Symbol{"star_selection", star_selection, false},
    Symbol{"brightness_selection", brightness_selection, false},
    Symbol{"morphological_filter", morphological_filter, false},
    Symbol{"pixel_math", pixel_math, false},
    Symbol{"image_header", image_header, false},
    Symbol{"statistics", statistics, false},
    Symbol{"line_profile", line_profile, false},
    Symbol{"star_measurement", star_measurement, false},
    Symbol{"aberration_inspector", aberration_inspector, false},
    Symbol{"field_illumination", field_illumination, false},
    Symbol{"deepsnr_noise_reduction", network_noise_reduction, true},
    Symbol{"graxpert_background_extraction", background_extraction, true},
    Symbol{"graxpert_denoising", denoising, true},
    Symbol{"rc_astro_star_removal", star_removal_minus, true},
    Symbol{"rc_astro_noise_reduction", noise_reduction, true},
    Symbol{"rc_astro_deconvolution", deconvolution, true},
    Symbol{"siril_green_noise_removal", green_noise_removal, true},
    Symbol{"siril_denoise", patch_denoising, true},
    Symbol{"siril_unclip_stars", unclip_stars, true},
    Symbol{"starnet_star_removal", star_removal_struck, true},
};

constexpr std::array<std::string_view, symbols.size()> identifiers = [] {
    std::array<std::string_view, symbols.size()> list{};
    for (std::size_t i = 0; i < symbols.size(); ++i) {
        list[i] = symbols[i].identifier;
    }
    return list;
}();

const Symbol* find_symbol(std::string_view identifier) {
    const auto found = std::find_if(symbols.begin(), symbols.end(), [&](const Symbol& symbol) {
        return symbol.identifier == identifier;
    });
    return found == symbols.end() ? nullptr : &*found;
}

/// The engine of process_symbol_icon(): draws the symbol at the size it is asked for, in the ink
/// of the application's palette as it is at that moment.
class ProcessSymbolEngine final : public QIconEngine {
  public:
    explicit ProcessSymbolEngine(std::string identifier) : identifier_(std::move(identifier)) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode,
               QIcon::State state) override {
        draw_process_symbol(*painter, identifier_, rect,
                            icon_ink(QGuiApplication::palette(), mode, state));
    }

    /// Asked for at the size in device pixels where the screen has a higher ratio; QIcon gives
    /// the pixmap its ratio.
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        if (size.isEmpty()) {
            return {};
        }
        const QColor ink = icon_ink(QGuiApplication::palette(), mode, state);
        const QString key = QStringLiteral("starbench_process_symbol_%1_%2x%3_%4")
                                .arg(QString::fromStdString(identifier_))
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
            draw_process_symbol(painter, identifier_, QRectF(QPointF(0.0, 0.0), QSizeF(size)), ink);
        }
        QPixmapCache::insert(key, pixmap);
        return pixmap;
    }

    QSize actualSize(const QSize& size, QIcon::Mode /*mode*/, QIcon::State /*state*/) override {
        return size;
    }

    [[nodiscard]] QIconEngine* clone() const override {
        return new ProcessSymbolEngine(identifier_);
    }

    [[nodiscard]] QString key() const override {
        return QStringLiteral("starbench_process_symbol");
    }

    QString iconName() override { return QString::fromStdString(identifier_); }

  private:
    std::string identifier_;
};

} // namespace

std::span<const std::string_view> process_symbol_identifiers() { return identifiers; }

bool has_process_symbol(std::string_view identifier) { return find_symbol(identifier) != nullptr; }

bool process_symbol_marks_external_tool(std::string_view identifier) {
    const Symbol* symbol = find_symbol(identifier);
    return symbol != nullptr && symbol->external;
}

void draw_process_symbol(QPainter& painter, std::string_view identifier, const QRectF& box,
                         const QColor& ink) {
    const Symbol* symbol = find_symbol(identifier);
    if (symbol == nullptr) {
        draw_icon(painter, Icon::sliders, box, ink);
        return;
    }
    draw_icon_drawing(
        painter,
        [symbol](const IconSnap& snap) {
            Pen pen(snap);
            symbol->draw(pen);
            if (symbol->external) {
                external_mark(pen);
            }
            return pen.take();
        },
        box, ink);
}

QIcon process_symbol_icon(std::string_view identifier) {
    return QIcon(new ProcessSymbolEngine(std::string(identifier)));
}

} // namespace starbench::app
