// SPDX-License-Identifier: GPL-3.0-or-later

// Text of Annotation (annotation/text.h).
//
// The outlines are TrueType contours, quadratic Bezier curves whose implied points on the curve
// lie halfway between two control points (Apple, "TrueType Reference Manual", chapter "Digitizing
// Letterform Designs"). A quadratic piece is cut into n straight pieces with n chosen so that the
// chord stays within the tolerance: the distance of the curve from its chord is at most a quarter
// of |P0 - 2 P1 + P2|, and that of the n-piece polygon at most that over n squared.

#include "annotation/text.h"

#include "annotation/text_numbers.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace starbench::detail::glyphs {

const GlyphEntry* find_glyph(Face face, char32_t code) {
    const auto& glyphs = glyph_table().faces[static_cast<std::size_t>(face)].glyphs;
    const auto found = std::lower_bound(
        glyphs.begin(), glyphs.end(), code,
        [](const GlyphEntry& entry, char32_t value) { return entry.code < value; });
    return found != glyphs.end() && found->code == code ? &*found : nullptr;
}

int kerning(Face face, char32_t first, char32_t second) {
    const auto& pairs = glyph_table().faces[static_cast<std::size_t>(face)].kerning;
    const auto found =
        std::lower_bound(pairs.begin(), pairs.end(), std::pair(first, second),
                         [](const KernPair& pair, std::pair<char32_t, char32_t> v) {
                             return std::pair<char32_t, char32_t>(pair.first, pair.second) < v;
                         });
    return found != pairs.end() && found->first == first && found->second == second ? found->value
                                                                                    : 0;
}

} // namespace starbench::detail::glyphs

namespace starbench::detail::annotation {

namespace {

using glyphs::Face;
using glyphs::glyph_table;
using glyphs::GlyphEntry;

constexpr double tolerance = 0.05;
/// The extra room between two capitals, in em.
constexpr double capital_spacing = 0.06;

struct Placed {
    const GlyphEntry* glyph = nullptr;
    Face face = Face::regular;
};

/// The glyph of a character: from the face, else from another face, else '?'.
Placed glyph_for(char32_t code, Face face) {
    if (const GlyphEntry* glyph = glyphs::find_glyph(face, code)) {
        return {glyph, face};
    }
    for (const Face other : {Face::serif_italic, Face::regular, Face::medium}) {
        if (const GlyphEntry* glyph = glyphs::find_glyph(other, code)) {
            return {glyph, other};
        }
    }
    return {glyphs::find_glyph(face, U'?'), face};
}

double scale_of(Face face, double size) {
    return size / glyph_table().faces[static_cast<std::size_t>(face)].metrics.units_per_em;
}

void add_quadratic(Contour& contour, Point p0, Point p1, Point p2) {
    const double dx = p0.x - 2.0 * p1.x + p2.x;
    const double dy = p0.y - 2.0 * p1.y + p2.y;
    const double deviation = std::hypot(dx, dy) / 4.0;
    const int pieces =
        std::clamp(static_cast<int>(std::ceil(std::sqrt(deviation / tolerance))), 1, 64);
    for (int i = 1; i <= pieces; ++i) {
        const double t = static_cast<double>(i) / pieces;
        const double u = 1.0 - t;
        contour.push_back({u * u * p0.x + 2.0 * u * t * p1.x + t * t * p2.x,
                           u * u * p0.y + 2.0 * u * t * p1.y + t * t * p2.y});
    }
}

/// The glyph's contours in pixels, its origin at (x, baseline).
void add_outline(Path& path, const GlyphEntry& glyph, double scale, double x, double baseline) {
    const auto& table = glyph_table();
    const std::size_t first = glyph.first_point;
    const std::size_t count = glyph.point_count;
    std::size_t start = 0;
    while (start < count) {
        std::size_t end = start + 1;
        while (end < count && table.point_kinds[first + end] != 0) {
            ++end;
        }
        // Points of the contour [start, end): the first is on the curve.
        const auto point = [&](std::size_t i) {
            const std::size_t at = first + start + (i % (end - start));
            return Point{x + table.point_coordinates[2 * at] * scale,
                         baseline - table.point_coordinates[2 * at + 1] * scale};
        };
        const auto on = [&](std::size_t i) {
            return table.point_kinds[first + start + (i % (end - start))] != 2;
        };
        Contour contour;
        const std::size_t n = end - start;
        Point current = point(0);
        contour.push_back(current);
        std::size_t i = 1;
        while (i <= n) {
            if (on(i)) {
                current = point(i);
                if (i < n) {
                    contour.push_back(current);
                }
                ++i;
                continue;
            }
            const Point control = point(i);
            Point next = point(i + 1);
            if (!on(i + 1)) {
                next = {(control.x + next.x) / 2.0, (control.y + next.y) / 2.0};
                add_quadratic(contour, current, control, next);
                current = next;
                ++i;
                continue;
            }
            add_quadratic(contour, current, control, next);
            current = next;
            i += 2;
        }
        // The contour closes back to its first point, which add_quadratic may have repeated.
        if (contour.size() > 1 && std::hypot(contour.back().x - contour.front().x,
                                             contour.back().y - contour.front().y) < 1e-9) {
            contour.pop_back();
        }
        path.add(std::move(contour));
        start = end;
    }
}

template <typename Visit>
double walk(std::string_view text, Face face, double size, double tracking, const Visit& visit) {
    const std::vector<char32_t> codes = code_points(text);
    double x = 0.0;
    char32_t previous = 0;
    Face previous_face = face;
    for (const char32_t code : codes) {
        const Placed placed = glyph_for(code, face);
        if (placed.glyph == nullptr) {
            continue;
        }
        const double scale = scale_of(placed.face, size);
        if (previous != 0 && previous_face == placed.face) {
            x += glyphs::kerning(placed.face, previous, code) * scale;
        }
        if (tracking > 0.0) {
            x += previous != 0 ? tracking * size : 0.0;
        } else if (previous >= U'A' && previous <= U'Z' && code >= U'A' && code <= U'Z') {
            // Capitals next to each other get a little more room, as typesetters space them.
            x += capital_spacing * size;
        }
        visit(*placed.glyph, scale, x);
        x += placed.glyph->advance * scale;
        previous = code;
        previous_face = placed.face;
    }
    return x;
}

} // namespace

TextLine lay_out(std::string_view text, Face face, double size, double tracking) {
    TextLine line;
    line.width =
        walk(text, face, size, tracking, [&](const GlyphEntry& glyph, double scale, double x) {
            add_outline(line.outline, glyph, scale, x, 0.0);
        });
    const auto& metrics = glyph_table().faces[static_cast<std::size_t>(face)].metrics;
    const double scale = scale_of(face, size);
    line.ascent = metrics.ascender * scale;
    line.descent = -metrics.descender * scale;
    line.cap_height = metrics.cap_height * scale;
    return line;
}

double text_width(std::string_view text, Face face, double size, double tracking) {
    return walk(text, face, size, tracking, [](const GlyphEntry&, double, double) {});
}

Path moved(const Path& path, double dx, double dy) {
    Path result = path;
    for (Contour& contour : result.contours) {
        for (Point& point : contour) {
            point.x += dx;
            point.y += dy;
        }
    }
    return result;
}

} // namespace starbench::detail::annotation
