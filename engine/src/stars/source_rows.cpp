// SPDX-License-Identifier: GPL-3.0-or-later

// Sources in a row across the image (stars/source_rows.h).
//
// A line is laid through every pair of the brightest sources and the sources near it are counted,
// the consensus of M. A. Fischler and R. C. Bolles, "Random sample consensus", Communications of
// the ACM 24 (1981), 381-395, with all pairs in place of random ones, so that the result does not
// depend on chance. Whether a count can be chance is judged by the Poisson distribution of the
// number of sources in a strip of that area, with the density of all sources or that beside the
// line, whichever is larger: in a cluster or along a galaxy many sources lie near many lines. The
// limits are Starbench's choice.

#include "stars/source_rows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace starbench::detail {

namespace {

/// Lines are laid through pairs of this many brightest sources.
constexpr std::size_t most_seeds = 100;
/// Counted among this many of the brightest: a row of bright sources stands out among few, one of
/// fainter sources only among more.
constexpr std::array<std::size_t, 4> depths{125, 250, 500, 1000};
constexpr double largest_chance = 1e-10;
/// Fewer sources are never a row.
constexpr std::size_t fewest_in_row = 6;
/// The middle half of the sources of a row spans at least this share of the line's length in the
/// image, unlike the spikes of a bright star or a group of stars. Evenly spread over the whole line
/// it spans a half.
constexpr double least_span = 0.2;
/// The strips beside the line whose sources give the density there: from this many to that many
/// distances away, on each side.
constexpr double beside_from = 3.0;
constexpr double beside_to = 13.0;
/// The most rows looked for: an aircraft has several lights side by side.
constexpr int most_rows = 8;

/// A line: the points p with normal . p = offset; along = (-normal_y, normal_x).
struct Line {
    double normal_x = 0.0;
    double normal_y = 0.0;
    double offset = 0.0;

    [[nodiscard]] double distance(const SourcePlace& p) const {
        return std::abs(normal_x * p.x + normal_y * p.y - offset);
    }
    [[nodiscard]] double along(const SourcePlace& p) const {
        return normal_x * p.y - normal_y * p.x;
    }
};

Line line_through(const SourcePlace& a, const SourcePlace& b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double length = std::hypot(dx, dy);
    Line line{-dy / length, dx / length, 0.0};
    line.offset = line.normal_x * a.x + line.normal_y * a.y;
    return line;
}

/// The length of the line within the image; 0 outside it.
double length_within(const Line& line, double width, double height) {
    // p(t) = offset n + t (-n_y, n_x), cut by 0 <= x <= width and 0 <= y <= height.
    double first = -std::numeric_limits<double>::infinity();
    double last = std::numeric_limits<double>::infinity();
    const auto cut = [&](double start, double slope, double limit) {
        if (slope == 0.0) {
            if (start < 0.0 || start > limit) {
                last = -std::numeric_limits<double>::infinity();
            }
            return;
        }
        const double a = -start / slope;
        const double b = (limit - start) / slope;
        first = std::max(first, std::min(a, b));
        last = std::min(last, std::max(a, b));
    };
    cut(line.offset * line.normal_x, -line.normal_y, width);
    cut(line.offset * line.normal_y, line.normal_x, height);
    return std::max(0.0, last - first);
}

/// The chance of count or more where mean are expected, by the Poisson distribution.
double chance_of(std::size_t count, double mean) {
    double term = std::exp(-mean);
    for (std::size_t k = 1; k <= count; ++k) {
        term *= mean / static_cast<double>(k);
    }
    double sum = 0.0;
    for (std::size_t k = count; term > 0.0 && k < count + 1000; ++k) {
        sum += term;
        if (term < 1e-17 * sum) {
            break;
        }
        term *= mean / static_cast<double>(k + 1);
    }
    return sum;
}

struct Row {
    Line line;
    double chance = 1.0;
};

/// The least likely row among the sources not marked, if one is unlikely enough.
std::optional<Row> least_likely_row(std::span<const SourcePlace> sources,
                                    std::span<const char> marked, double width, double height,
                                    double distance) {
    const std::size_t seeds = std::min(sources.size(), most_seeds);
    const std::size_t counted = std::min(sources.size(), depths.back());
    const double area = width * height;
    std::optional<Row> best;
    std::vector<double> places;
    for (std::size_t i = 0; i + 1 < seeds; ++i) {
        for (std::size_t j = i + 1; j < seeds; ++j) {
            if (marked[i] != 0 || marked[j] != 0 ||
                std::hypot(sources[j].x - sources[i].x, sources[j].y - sources[i].y) <
                    beside_to * distance) {
                continue; // Too close to give a direction.
            }
            const Line line = line_through(sources[i], sources[j]);
            const double length = length_within(line, width, height);
            std::size_t on_line = 0;
            std::size_t beside = 0;
            std::size_t seen = 0;
            places.clear();
            for (std::size_t n = 0, depth = 0; n < counted; ++n) {
                if (marked[n] == 0) {
                    ++seen;
                    const double away = line.distance(sources[n]);
                    if (away <= distance) {
                        ++on_line;
                        places.push_back(line.along(sources[n]));
                    } else if (away >= beside_from * distance && away <= beside_to * distance) {
                        ++beside;
                    }
                }
                if (n + 1 != depths.at(depth) && n + 1 != counted) {
                    continue;
                }
                ++depth;
                if (on_line < fewest_in_row) {
                    continue;
                }
                // The two sources that gave the line lie on it by themselves.
                const double everywhere =
                    static_cast<double>(seen) * 2.0 * distance * length / area;
                const double there = static_cast<double>(beside) / (beside_to - beside_from);
                const double chance = chance_of(on_line - 2, std::max(everywhere, there));
                if (chance > largest_chance || (best && chance >= best->chance)) {
                    continue;
                }
                std::vector<double> sorted = places;
                std::sort(sorted.begin(), sorted.end());
                const double span = sorted[(3 * (on_line - 1)) / 4] - sorted[(on_line - 1) / 4];
                if (span >= least_span * length) {
                    best = Row{line, chance};
                }
            }
        }
    }
    return best;
}

/// The line of least squares through the sources near the line, by their distances from it.
Line fitted(const Line& line, std::span<const SourcePlace> sources, std::span<const char> marked,
            double distance) {
    double n = 0.0;
    double x = 0.0;
    double y = 0.0;
    const std::size_t counted = std::min(sources.size(), depths.back());
    const auto each_near = [&](const auto& use) {
        for (std::size_t i = 0; i < counted; ++i) {
            if (marked[i] == 0 && line.distance(sources[i]) <= distance) {
                use(sources[i]);
            }
        }
    };
    each_near([&](const SourcePlace& p) {
        n += 1.0;
        x += p.x;
        y += p.y;
    });
    x /= n;
    y /= n;
    double xx = 0.0;
    double xy = 0.0;
    double yy = 0.0;
    each_near([&](const SourcePlace& p) {
        xx += (p.x - x) * (p.x - x);
        xy += (p.x - x) * (p.y - y);
        yy += (p.y - y) * (p.y - y);
    });
    const double angle = 0.5 * std::atan2(2.0 * xy, xx - yy);
    return line_through({x, y}, {x + std::cos(angle), y + std::sin(angle)});
}

} // namespace

std::vector<char> sources_in_rows(std::span<const SourcePlace> sources, double width, double height,
                                  double distance) {
    std::vector<char> marked(sources.size(), 0);
    if (sources.size() < fewest_in_row || !(width > 0.0) || !(height > 0.0) || !(distance > 0.0)) {
        return marked;
    }
    for (int row = 0; row < most_rows; ++row) {
        const std::optional<Row> found = least_likely_row(sources, marked, width, height, distance);
        if (!found) {
            break;
        }
        const Line line = fitted(found->line, sources, marked, distance);
        for (std::size_t i = 0; i < sources.size(); ++i) {
            // Those of the line found as well, so that every pass marks some.
            if (line.distance(sources[i]) <= distance ||
                found->line.distance(sources[i]) <= distance) {
                marked[i] = 1;
            }
        }
    }
    return marked;
}

} // namespace starbench::detail
