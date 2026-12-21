// SPDX-License-Identifier: GPL-3.0-or-later

#include "branding.h"

#include "branding_drawing.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRadialGradient>
#include <QTransform>

#include <algorithm>
#include <cstddef>

namespace starbench::app {

QPainterPath path_of(PathData data) {
    QPainterPath path;
    std::size_t i = 0;
    const auto point = [&data, &i] {
        const QPointF p(data[i], data[i + 1]);
        i += 2;
        return p;
    };
    while (i < data.size()) {
        const auto operation = static_cast<int>(data[i++]);
        switch (operation) {
        case 0:
            path.moveTo(point());
            break;
        case 1:
            path.lineTo(point());
            break;
        case 2: {
            const QPointF control = point();
            path.quadTo(control, point());
            break;
        }
        case 3: {
            const QPointF first = point();
            const QPointF second = point();
            path.cubicTo(first, second, point());
            break;
        }
        default:
            path.closeSubpath();
            break;
        }
    }
    return path;
}

namespace {

/// The paths, made once: the program draws them again on every start picture and background.
struct Paths {
    QPainterPath profile;
    QPainterPath star;
    QPainterPath light;
    QPainterPath name;
    QPainterPath descriptor;
};

const Paths& paths() {
    static const Paths made = [] {
        const BrandingDrawing& drawing = branding_drawing();
        return Paths{path_of(drawing.profile), path_of(drawing.star), path_of(drawing.light),
                     path_of(drawing.name), path_of(drawing.descriptor)};
    }();
    return made;
}

QRectF logo_box() {
    const auto& box = branding_drawing().logo_box;
    return {box[0], box[1], box[2], box[3]};
}

QColor with_opacity(QRgb rgb, double opacity) {
    QColor colour(rgb);
    colour.setAlphaF(static_cast<float>(opacity));
    return colour;
}

/// The light under the curve and the glow around the star, on the icon's grid.
void paint_mark_light(QPainter& painter) {
    const BrandingDrawing& drawing = branding_drawing();
    const QPainterPath& light = paths().light;
    const QRectF bounds = light.boundingRect();
    QLinearGradient fall(bounds.topLeft(), bounds.bottomLeft());
    fall.setColorAt(0.0, with_opacity(drawing.light_colour, drawing.light_opacity[0]));
    fall.setColorAt(1.0, with_opacity(drawing.light_colour, drawing.light_opacity[1]));
    painter.fillPath(light, fall);

    const QPointF centre(drawing.glow_centre[0], drawing.glow_centre[1]);
    QRadialGradient glow(centre, drawing.glow_radius);
    glow.setColorAt(0.0, with_opacity(drawing.glow_colour, drawing.glow_opacity[0]));
    glow.setColorAt(1.0, with_opacity(drawing.glow_colour, drawing.glow_opacity[1]));
    painter.setPen(Qt::NoPen);
    painter.setBrush(glow);
    painter.drawEllipse(centre, drawing.glow_radius, drawing.glow_radius);
}

} // namespace

LockupColours logo_colours() {
    const BrandingDrawing& drawing = branding_drawing();
    return {QColor(drawing.profile_colour), QColor(drawing.star_colour),
            QColor(drawing.name_colour), QColor(drawing.descriptor_colour)};
}

double lockup_aspect() {
    const QRectF box = logo_box();
    return box.width() / box.height();
}

QRectF lockup_rect(QPointF centre, double height) {
    const double width = height * lockup_aspect();
    return {centre.x() - width / 2.0, centre.y() - height / 2.0, width, height};
}

void paint_lockup(QPainter& painter, const QRectF& area, const LockupColours& colours,
                  MarkLight light) {
    const BrandingDrawing& drawing = branding_drawing();
    const QRectF box = logo_box();
    const double scale = std::min(area.width() / box.width(), area.height() / box.height());
    if (scale <= 0.0) {
        return;
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(area.center());
    painter.scale(scale, scale);
    painter.translate(-box.center());

    // The mark, from the icon's grid into the logo's.
    painter.save();
    painter.translate(drawing.mark_to_logo[1], drawing.mark_to_logo[2]);
    painter.scale(drawing.mark_to_logo[0], drawing.mark_to_logo[0]);
    if (light == MarkLight::glowing) {
        paint_mark_light(painter);
    }
    painter.setBrush(Qt::NoBrush);
    painter.setPen(
        QPen(colours.profile, drawing.profile_width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(paths().profile);
    painter.fillPath(paths().star, colours.star);
    painter.restore();

    painter.fillPath(paths().name, colours.name);
    painter.fillPath(paths().descriptor, colours.descriptor);
    painter.restore();
}

} // namespace starbench::app
