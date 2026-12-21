// SPDX-License-Identifier: GPL-3.0-or-later

#include "field_contours.h"

#include "numbers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace starbench::app {

namespace {

/// The grid of the lines is this many times finer than the map's cells.
constexpr std::size_t subdivisions = 4;

/// Room kept around a label, in the units of the area.
constexpr double label_gap = 2.0;

/// At most this many labels on one line.
constexpr std::size_t most_labels_per_line = 3;

/// The length of a polyline, closed or open, and the point at a length along it.
class Walk {
  public:
    explicit Walk(const ContourLine& line) : points_(line.points) {
        if (line.closed && !points_.empty()) {
            points_.push_back(points_.front());
        }
        lengths_.push_back(0.0);
        for (std::size_t i = 1; i < points_.size(); ++i) {
            const QPointF step = points_[i] - points_[i - 1];
            lengths_.push_back(lengths_.back() + std::hypot(step.x(), step.y()));
        }
    }

    [[nodiscard]] double length() const { return lengths_.back(); }

    [[nodiscard]] QPointF at(double distance) const {
        if (points_.size() < 2) {
            return points_.empty() ? QPointF() : points_.front();
        }
        const auto after = std::upper_bound(lengths_.begin(), lengths_.end(), distance);
        const auto i = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(
            after - lengths_.begin(), 1, static_cast<std::ptrdiff_t>(points_.size()) - 1));
        const double span = lengths_[i] - lengths_[i - 1];
        const double t =
            span > 0.0 ? std::clamp((distance - lengths_[i - 1]) / span, 0.0, 1.0) : 0.0;
        return points_[i - 1] + (points_[i] - points_[i - 1]) * t;
    }

  private:
    std::vector<QPointF> points_;
    std::vector<double> lengths_;
};

/// Whether a line passes through a box: one of its points, or the middle of one of its
/// segments, lies inside.
bool crosses(const ContourLine& line, const QRectF& box) {
    for (std::size_t i = 0; i < line.points.size(); ++i) {
        const QPointF& point = line.points[i];
        if (box.contains(point)) {
            return true;
        }
        const std::size_t next = i + 1 < line.points.size() ? i + 1 : (line.closed ? 0 : i);
        if (next != i && box.contains((point + line.points[next]) * 0.5)) {
            return true;
        }
    }
    return false;
}

} // namespace

double round_step(double value) {
    if (!(value > 0.0) || !std::isfinite(value)) {
        return 1.0;
    }
    const double power = std::pow(10.0, std::floor(std::log10(value)));
    for (const double multiple : {1.0, 2.0, 5.0, 10.0}) {
        // A hair of tolerance, so that 0.3 / 3 is not taken for more than 0.1.
        if (multiple * power >= value * (1.0 - 1e-12)) {
            return multiple * power;
        }
    }
    return 10.0 * power;
}

int step_decimals(double step) {
    for (int decimals = 0; decimals < 12; ++decimals) {
        const double scaled = step * std::pow(10.0, decimals);
        if (std::abs(scaled - std::round(scaled)) <= 1e-9 * scaled) {
            return decimals;
        }
    }
    return 12;
}

ContourLevels contour_levels(double minimum, double maximum, double scatter) {
    ContourLevels result;
    const double range = maximum - minimum;
    if (!std::isfinite(minimum) || !std::isfinite(maximum) || !(range > 0.0)) {
        return result;
    }
    const double noise = std::isfinite(scatter) && scatter > 0.0 ? scatter : 0.0;
    if (range < flat_range_in_scatters * noise) {
        return result;
    }
    result.flat = false;
    result.step = round_step(
        std::max(range / static_cast<double>(most_contour_lines), least_step_in_scatters * noise));
    result.decimals = step_decimals(result.step);
    // Multiples of the step, as whole numbers of steps so that they are written exactly; not
    // at the extremes themselves, where a line would be a point.
    const double margin = 1e-6 * result.step;
    for (auto k = static_cast<long long>(std::ceil(minimum / result.step));
         static_cast<double>(k) * result.step < maximum - margin; ++k) {
        const double level = static_cast<double>(k) * result.step;
        if (level > minimum + margin) {
            result.levels.push_back(level);
        }
    }
    return result;
}

std::vector<ContourLine> contour_lines(const FieldMap& map, std::size_t width, std::size_t height,
                                       const std::vector<double>& levels, double factor) {
    std::vector<ContourLine> lines;
    if (map.values.empty() || map.columns == 0 || map.rows == 0 || width == 0 || height == 0) {
        return lines;
    }
    // The nodes of the grid, over the whole image, its borders included.
    const std::size_t across = map.columns * subdivisions;
    const std::size_t down = map.rows * subdivisions;
    const auto node_x = [&](std::size_t i) {
        return static_cast<double>(width) * static_cast<double>(i) / static_cast<double>(across);
    };
    const auto node_y = [&](std::size_t j) {
        return static_cast<double>(height) * static_cast<double>(j) / static_cast<double>(down);
    };
    std::vector<double> values((across + 1) * (down + 1));
    for (std::size_t j = 0; j <= down; ++j) {
        for (std::size_t i = 0; i <= across; ++i) {
            values[j * (across + 1) + i] =
                map.value_at(node_x(i), node_y(j), width, height) * factor;
        }
    }
    const auto value = [&](std::size_t i, std::size_t j) { return values[j * (across + 1) + i]; };
    // The sides of the cells: across x (down + 1) horizontal ones, then (across + 1) x down
    // vertical ones.
    const std::size_t horizontal_sides = across * (down + 1);
    const std::size_t sides = horizontal_sides + (across + 1) * down;
    const auto horizontal = [&](std::size_t i, std::size_t j) { return j * across + i; };
    const auto vertical = [&](std::size_t i, std::size_t j) {
        return horizontal_sides + j * (across + 1) + i;
    };

    for (const double level : levels) {
        // Where the level crosses a side, and the segments that meet there (at most two).
        std::vector<QPointF> crossing(sides);
        std::vector<std::array<std::ptrdiff_t, 2>> meeting(sides, {-1, -1});
        std::vector<std::array<std::size_t, 2>> segments;
        const auto cross = [&](std::size_t side, std::size_t i0, std::size_t j0, std::size_t i1,
                               std::size_t j1) {
            const double a = value(i0, j0);
            const double b = value(i1, j1);
            const double t = std::clamp((level - a) / (b - a), 0.0, 1.0);
            crossing[side] = QPointF(node_x(i0) + (node_x(i1) - node_x(i0)) * t,
                                     node_y(j0) + (node_y(j1) - node_y(j0)) * t);
        };
        const auto add_segment = [&](std::size_t from, std::size_t to) {
            const auto index = static_cast<std::ptrdiff_t>(segments.size());
            segments.push_back({from, to});
            for (const std::size_t side : {from, to}) {
                auto& meets = meeting[side];
                (meets[0] < 0 ? meets[0] : meets[1]) = index;
            }
        };
        for (std::size_t j = 0; j < down; ++j) {
            for (std::size_t i = 0; i < across; ++i) {
                // The corners top left, top right, bottom right, bottom left.
                const std::array<double, 4> corner{value(i, j), value(i + 1, j),
                                                   value(i + 1, j + 1), value(i, j + 1)};
                std::array<bool, 4> above{};
                for (std::size_t k = 0; k < 4; ++k) {
                    above[k] = corner[k] >= level;
                }
                // The sides top, right, bottom, left, each between two corners.
                const std::array<std::size_t, 4> side{horizontal(i, j), vertical(i + 1, j),
                                                      horizontal(i, j + 1), vertical(i, j)};
                std::array<bool, 4> crossed{};
                for (std::size_t k = 0; k < 4; ++k) {
                    crossed[k] = above[k] != above[(k + 1) % 4];
                }
                if (crossed[0]) {
                    cross(side[0], i, j, i + 1, j);
                }
                if (crossed[1]) {
                    cross(side[1], i + 1, j, i + 1, j + 1);
                }
                if (crossed[2]) {
                    cross(side[2], i, j + 1, i + 1, j + 1);
                }
                if (crossed[3]) {
                    cross(side[3], i, j, i, j + 1);
                }
                const auto count = std::count(crossed.begin(), crossed.end(), true);
                if (count == 2) {
                    std::array<std::size_t, 2> ends{};
                    std::size_t n = 0;
                    for (std::size_t k = 0; k < 4; ++k) {
                        if (crossed[k]) {
                            ends[n++] = side[k];
                        }
                    }
                    add_segment(ends[0], ends[1]);
                } else if (count == 4) {
                    // A saddle: the centre, the mean of the corners, decides which corners
                    // the region of the top left one joins.
                    const double centre = 0.25 * (corner[0] + corner[1] + corner[2] + corner[3]);
                    if ((centre >= level) == above[0]) {
                        // The top left and bottom right are joined; the others are cut off.
                        add_segment(side[0], side[1]);
                        add_segment(side[2], side[3]);
                    } else {
                        add_segment(side[3], side[0]);
                        add_segment(side[1], side[2]);
                    }
                }
            }
        }

        // Joined into lines: first those that end at the borders, then the closed ones.
        std::vector<bool> used(segments.size(), false);
        const auto follow = [&](std::size_t first_side, std::size_t first_segment) {
            ContourLine line;
            line.level = level;
            line.points.push_back(crossing[first_side]);
            std::size_t at_side = first_side;
            auto segment = static_cast<std::ptrdiff_t>(first_segment);
            while (segment >= 0 && !used[static_cast<std::size_t>(segment)]) {
                const auto s = static_cast<std::size_t>(segment);
                used[s] = true;
                at_side = segments[s][0] == at_side ? segments[s][1] : segments[s][0];
                const auto& meets = meeting[at_side];
                segment = meets[0] == segment ? meets[1] : meets[0];
                if (at_side == first_side) {
                    line.closed = true;
                    break;
                }
                line.points.push_back(crossing[at_side]);
            }
            return line;
        };
        for (std::size_t side = 0; side < sides; ++side) {
            const auto& meets = meeting[side];
            if (meets[0] >= 0 && meets[1] < 0 && !used[static_cast<std::size_t>(meets[0])]) {
                lines.push_back(follow(side, static_cast<std::size_t>(meets[0])));
            }
        }
        for (std::size_t s = 0; s < segments.size(); ++s) {
            if (!used[s]) {
                lines.push_back(follow(segments[s][0], s));
            }
        }
    }
    return lines;
}

FieldContours field_contours(const FieldMap& map, std::size_t width, std::size_t height,
                             double factor) {
    FieldContours contours;
    contours.minimum = map.minimum * factor;
    contours.maximum = map.maximum * factor;
    contours.scatter = map.scatter * factor;
    if (map.values.empty()) {
        contours.minimum = contours.maximum = contours.scatter =
            std::numeric_limits<double>::quiet_NaN();
        return contours;
    }
    contours.levels = contour_levels(contours.minimum, contours.maximum, contours.scatter);
    contours.lines = contour_lines(map, width, height, contours.levels.levels, factor);
    return contours;
}

std::vector<ContourLabel> place_contour_labels(const std::vector<ContourLine>& lines, int decimals,
                                               const QRectF& area,
                                               const std::function<QSizeF(const QString&)>& size_of,
                                               const std::vector<QRectF>& obstacles) {
    std::vector<ContourLabel> labels;
    // The longest lines first: they have the most places to choose from.
    std::vector<std::pair<double, std::size_t>> order;
    std::vector<Walk> walks;
    walks.reserve(lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        walks.emplace_back(lines[i]);
        order.emplace_back(-walks.back().length(), i);
    }
    std::stable_sort(order.begin(), order.end());
    // The places tried, as shares of a line's length: from the middle outwards.
    std::vector<double> shares{0.5};
    for (int k = 1; k <= 9; ++k) {
        shares.push_back(0.5 - 0.05 * k);
        shares.push_back(0.5 + 0.05 * k);
    }
    const QRectF room = area.adjusted(1.0, 1.0, -1.0, -1.0);
    const double spacing = 0.5 * (area.width() + area.height());
    const auto clear = [&](const QRectF& box, std::size_t own, bool of_lines) {
        if (!room.contains(box)) {
            return false;
        }
        const QRectF kept = box.adjusted(-label_gap, -label_gap, label_gap, label_gap);
        for (const ContourLabel& placed : labels) {
            if (kept.intersects(placed.box)) {
                return false;
            }
        }
        for (const QRectF& obstacle : obstacles) {
            if (kept.intersects(obstacle)) {
                return false;
            }
        }
        if (of_lines) {
            for (std::size_t other = 0; other < lines.size(); ++other) {
                if (other != own && crosses(lines[other], kept)) {
                    return false;
                }
            }
        }
        return true;
    };
    for (const auto& [negative_length, index] : order) {
        const ContourLine& line = lines[index];
        const Walk& walk = walks[index];
        const QString text = number_locale().toString(line.level, 'f', decimals);
        const QSizeF size = size_of(text);
        const double length = -negative_length;
        // Too short to carry its value beside itself.
        if (length < 1.5 * size.width()) {
            continue;
        }
        const std::size_t wanted = std::min(
            most_labels_per_line, std::size_t{1} + static_cast<std::size_t>(length / spacing));
        std::vector<double> at;
        // Clear of other lines first; where there is no such place, across them.
        for (const bool of_lines : {true, false}) {
            for (const double share : shares) {
                if (at.size() >= wanted) {
                    break;
                }
                const double distance = share * length;
                const bool apart = std::all_of(at.begin(), at.end(), [&](double other) {
                    const double gap = std::abs(other - distance);
                    return std::min(gap, line.closed ? length - gap : gap) >= 0.6 * spacing;
                });
                if (!apart) {
                    continue;
                }
                const QPointF centre = walk.at(distance);
                const QRectF box(centre.x() - 0.5 * size.width(), centre.y() - 0.5 * size.height(),
                                 size.width(), size.height());
                if (clear(box, index, of_lines)) {
                    labels.push_back({line.level, text, box});
                    at.push_back(distance);
                }
            }
            if (!at.empty()) {
                break;
            }
        }
    }
    return labels;
}

} // namespace starbench::app
