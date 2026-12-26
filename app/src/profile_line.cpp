// SPDX-License-Identifier: GPL-3.0-or-later

#include "profile_line.h"

#include <QByteArrayList>

#include <algorithm>
#include <charconv>
#include <cmath>

namespace starbench::app {

namespace {

/// The step of the coordinates.
constexpr double tenths = 10.0;

/// To a tenth of a pixel; never the negative zero.
double rounded(double value) { return std::round(value * tenths) / tenths + 0.0; }

double distance_between(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

/// The distance of a point from the line between a and b.
double distance_from_line(QPointF point, QPointF a, QPointF b) {
    const QPointF along = b - a;
    const double squared = QPointF::dotProduct(along, along);
    const double share =
        squared > 0.0 ? std::clamp(QPointF::dotProduct(point - a, along) / squared, 0.0, 1.0) : 0.0;
    return distance_between(point, a + share * along);
}

/// The move of the ends a and b along one axis, held so that both stay within an extent beyond
/// the edges of the image.
double held_move(double move, double a, double b, double extent) {
    return std::clamp(rounded(move), -extent - std::min(a, b), 2.0 * extent - std::max(a, b));
}

/// Apart from the other end by a tenth of a pixel at the least.
QPointF kept_apart(QPointF point, QPointF other, QSize image) {
    if (point.x() == other.x() && point.y() == other.y()) {
        const double step = other.x() + 1.0 / tenths <= 2.0 * image.width() ? 1.0 : -1.0;
        point.setX(rounded(other.x() + step / tenths));
    }
    return point;
}

/// The shortest text that reads back as the same double, whatever the locale.
QByteArray number(double value) {
    if (std::isnan(value)) {
        return QByteArrayLiteral("nan");
    }
    std::array<char, 32> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return {buffer.data(), static_cast<qsizetype>(end.ptr - buffer.data())};
}

/// A name that cannot begin a line of its own.
QByteArray one_line(QString name) {
    for (const char16_t each : {u'\r', u'\n', u'\u0085', u'\u2028', u'\u2029'}) {
        name.replace(QChar(each), QLatin1Char(' '));
    }
    return name.toUtf8();
}

QByteArray coordinates(QPointF point) { return number(point.x()) + ", " + number(point.y()); }

} // namespace

double ProfileLine::length() const { return distance_between(start, end); }

std::array<ProfilePoint, 2> ProfileLine::path() const {
    return {ProfilePoint{start.x(), start.y()}, ProfilePoint{end.x(), end.y()}};
}

QPointF profile_line_point(QPointF point, QSize image) {
    const auto held = [](double value, int extent) {
        return std::clamp(rounded(value), -static_cast<double>(extent), 2.0 * extent);
    };
    return {held(point.x(), image.width()), held(point.y(), image.height())};
}

ProfileGrip profile_grip_at(const ProfileLine& line, QPointF widget_point,
                            const std::function<QPointF(QPointF)>& to_widget, double reach) {
    const QPointF start = to_widget(line.start);
    const QPointF end = to_widget(line.end);
    const double to_start = distance_between(widget_point, start);
    const double to_end = distance_between(widget_point, end);
    if (std::min(to_start, to_end) <= reach) {
        return to_start < to_end ? ProfileGrip::start : ProfileGrip::end;
    }
    return distance_from_line(widget_point, start, end) <= reach ? ProfileGrip::whole
                                                                 : ProfileGrip::none;
}

ProfileLine dragged_profile_line(const ProfileDrag& drag, QPointF point, QSize image) {
    ProfileLine line = drag.line;
    const QPointF moved = point - drag.press;
    switch (drag.grip) {
    case ProfileGrip::start:
        line.start = kept_apart(profile_line_point(line.start + moved, image), line.end, image);
        break;
    case ProfileGrip::end:
        line.end = kept_apart(profile_line_point(line.end + moved, image), line.start, image);
        break;
    case ProfileGrip::whole: {
        const QPointF by(held_move(moved.x(), line.start.x(), line.end.x(), image.width()),
                         held_move(moved.y(), line.start.y(), line.end.y(), image.height()));
        line.start = profile_line_point(line.start + by, image);
        line.end = profile_line_point(line.end + by, image);
        break;
    }
    case ProfileGrip::none:
        break;
    }
    return line;
}

ProfileLine drawn_profile_line(QPointF start, QPointF point, QSize image) {
    const QPointF from = profile_line_point(start, image);
    return {from, kept_apart(profile_line_point(point, image), from, image)};
}

QByteArray profile_table(const LineProfile& profile, std::size_t channels,
                         std::optional<double> pixel_scale, char separator) {
    QByteArrayList names{"distance_px"};
    if (pixel_scale) {
        names << "distance_arcsec";
    }
    names << "x"
          << "y"
          << "count";
    if (channels == 1) {
        names << "grey";
    } else if (channels == 3) {
        names << "red"
              << "green"
              << "blue";
    } else {
        for (std::size_t c = 0; c < channels; ++c) {
            names << "channel_" + QByteArray::number(static_cast<qulonglong>(c + 1));
        }
    }
    QByteArray text = names.join(separator) + '\n';
    for (const ProfileSample& sample : profile.samples) {
        QByteArrayList fields{number(sample.distance)};
        if (pixel_scale) {
            fields << number(sample.distance * *pixel_scale);
        }
        fields << number(sample.point.x) << number(sample.point.y)
               << QByteArray::number(static_cast<qulonglong>(sample.count));
        for (const double value : sample.values) {
            fields << number(value);
        }
        text += fields.join(separator) + '\n';
    }
    return text;
}

QByteArray profile_csv(const LineProfile& profile, std::size_t channels,
                       const ProfileSource& source) {
    QByteArray text = "# Starbench line profile\n";
    text += "# Image: " + one_line(source.image) + '\n';
    if (!source.file.isEmpty()) {
        text += "# File: " + one_line(source.file) + '\n';
    }
    text +=
        "# Line: " + coordinates(source.line.start) + " to " + coordinates(source.line.end) + '\n';
    text += "# Width: " + number(source.width) + " px\n";
    text += "# Spacing: " + number(profile.spacing) + " px\n";
    text += "# Length: " + number(profile.length) + " px\n";
    if (source.pixel_scale) {
        text += "# Pixel scale: " + number(*source.pixel_scale) + " arcsec/px\n";
    }
    return text + profile_table(profile, channels, source.pixel_scale, ',');
}

} // namespace starbench::app
