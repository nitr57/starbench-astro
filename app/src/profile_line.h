// SPDX-License-Identifier: GPL-3.0-or-later

// The line of Line Profile (line_profile_window.h) on an image, without widgets: its ends, what a
// press near it would drag, the line a drag makes, and the profile along it as text.
//
// Points are in image coordinates (starbench/line_profile.h: x to the right, y downwards, pixel
// (i, j) from (i, j) to (i + 1, j + 1)) unless said otherwise. The ends are rounded to a tenth of
// a pixel, as the fields of the window show them, so that the numbers read off the window give
// the same profile elsewhere. An end may lie outside the image, at most by the image's own width
// or height.
//
// A press picks an end, the nearer one where both are in reach, before the line between them;
// anywhere else it is not the line's. An end moves alone; the line moves whole, by tenths of a
// pixel, without changing its length or direction. A drag never brings the ends together: a line
// without a length has no profile.

#pragma once

#include <starbench/line_profile.h>

#include <QByteArray>
#include <QPointF>
#include <QSize>
#include <QString>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>

namespace starbench::app {

/// A line on an image, from start to end.
struct ProfileLine {
    QPointF start;
    QPointF end;

    [[nodiscard]] double length() const;
    /// The line as the path of starbench::line_profile.
    [[nodiscard]] std::array<ProfilePoint, 2> path() const;

    /// Exact, unlike the comparison of QPointF.
    friend bool operator==(const ProfileLine& a, const ProfileLine& b) {
        return a.start.x() == b.start.x() && a.start.y() == b.start.y() && a.end.x() == b.end.x() &&
               a.end.y() == b.end.y();
    }
};

/// The point rounded to a tenth of a pixel and held within an image's width and height beyond
/// its edges.
[[nodiscard]] QPointF profile_line_point(QPointF point, QSize image);

/// What a drag on the image changes.
enum class ProfileGrip { none, start, end, whole };

/// How far from an end or from the line, in widget pixels, a press still takes it.
inline constexpr double profile_line_reach = 7.0;

/// What a press at a point of the view (widget coordinates) would drag. to_widget maps image
/// points to widget coordinates.
[[nodiscard]] ProfileGrip profile_grip_at(const ProfileLine& line, QPointF widget_point,
                                          const std::function<QPointF(QPointF)>& to_widget,
                                          double reach = profile_line_reach);

/// A drag in progress: what was pressed, the line then, and where (image coordinates).
struct ProfileDrag {
    ProfileGrip grip = ProfileGrip::none;
    ProfileLine line;
    QPointF press;
};

/// The line after dragging to the point, on an image of the size.
[[nodiscard]] ProfileLine dragged_profile_line(const ProfileDrag& drag, QPointF point, QSize image);

/// The line drawn from its start to a point, on an image of the size.
[[nodiscard]] ProfileLine drawn_profile_line(QPointF start, QPointF point, QSize image);

/// What the head of a CSV file says about a profile besides its figures.
struct ProfileSource {
    /// The image's name, and its file without a folder; empty for an image without one.
    QString image;
    QString file;
    ProfileLine line;
    double width = 1.0;
    /// Arcseconds per pixel, for an image with an astrometric solution.
    std::optional<double> pixel_scale;
};

/// The rows of a profile of an image with that many channels as a table with the names of its
/// columns, the fields separated by separator. A missing value is "nan"; numbers are the shortest
/// that read back as the same double. The names are the same in every language, and the same as
/// those of the command line.
[[nodiscard]] QByteArray profile_table(const LineProfile& profile, std::size_t channels,
                                       std::optional<double> pixel_scale, char separator);

/// The profile as a CSV file: lines starting with "#" that say what was measured, then the table.
/// UTF-8 with "\n" at the end of each line.
[[nodiscard]] QByteArray profile_csv(const LineProfile& profile, std::size_t channels,
                                     const ProfileSource& source);

} // namespace starbench::app
