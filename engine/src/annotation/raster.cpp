// SPDX-License-Identifier: GPL-3.0-or-later

// Drawing of Annotation (annotation/raster.h).
//
// Method (provenance). The coverage is that of starbench/selection_shape.h: the scan-line fill of
// polygons with an active edge list and the non-zero winding rule (J. D. Foley, A. van Dam, S. K.
// Feiner and J. F. Hughes, "Computer Graphics: Principles and Practice", 2nd edition,
// Addison-Wesley 1990, section 3.6), each pixel taking the area of its square inside, exact along
// x and on shape_sub_scanlines lines along y (unweighted area sampling, section 3.17 of the same
// book). The halo of a text uses the exact Euclidean distance transform of P. F. Felzenszwalb and
// D. P. Huttenlocher, "Distance Transforms of Sampled Functions", Theory of Computing 8 (2012),
// 415-428, section 2 (the lower envelope of parabolas, in one dimension after the other).

#include "annotation/raster.h"

#include <starbench/selection_shape.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace starbench::detail::annotation {

namespace {

struct Edge {
    double y_top = 0.0;
    double y_bottom = 0.0;
    double x_top = 0.0;
    double slope = 0.0; // dx / dy
    int direction = 1;
};

double signed_area(const Contour& contour) {
    double area = 0.0;
    for (std::size_t i = 0; i < contour.size(); ++i) {
        const Point& p = contour[i];
        const Point& q = contour[(i + 1) % contour.size()];
        area += p.x * q.y - q.x * p.y;
    }
    return area / 2.0;
}

void orient_positive(Contour& contour) {
    if (signed_area(contour) < 0.0) {
        std::reverse(contour.begin(), contour.end());
    }
}

/// The one-dimensional squared distance transform of f (Felzenszwalb and Huttenlocher, 2012,
/// algorithm DT(f)); infinity stands for "no point here".
void distance_1d(const std::vector<double>& f, std::vector<double>& d, std::vector<int>& v,
                 std::vector<double>& z) {
    const int n = static_cast<int>(f.size());
    constexpr double infinity = std::numeric_limits<double>::infinity();
    int k = -1;
    for (int q = 0; q < n; ++q) {
        if (!std::isfinite(f[static_cast<std::size_t>(q)])) {
            continue;
        }
        if (k < 0) {
            k = 0;
            v[0] = q;
            z[0] = -infinity;
            z[1] = infinity;
            continue;
        }
        double s = 0.0;
        while (true) {
            const int r = v[static_cast<std::size_t>(k)];
            s = ((f[static_cast<std::size_t>(q)] + static_cast<double>(q) * q) -
                 (f[static_cast<std::size_t>(r)] + static_cast<double>(r) * r)) /
                (2.0 * (q - r));
            if (s <= z[static_cast<std::size_t>(k)] && k > 0) {
                --k;
                continue;
            }
            if (s <= z[static_cast<std::size_t>(k)]) {
                // k == 0 and the new parabola is lower everywhere.
                v[0] = q;
                z[0] = -infinity;
                z[1] = infinity;
                k = 0;
                s = std::numeric_limits<double>::quiet_NaN();
            }
            break;
        }
        if (std::isnan(s)) {
            continue;
        }
        ++k;
        v[static_cast<std::size_t>(k)] = q;
        z[static_cast<std::size_t>(k)] = s;
        z[static_cast<std::size_t>(k) + 1] = infinity;
    }
    if (k < 0) {
        std::fill(d.begin(), d.end(), infinity);
        return;
    }
    int j = 0;
    for (int q = 0; q < n; ++q) {
        while (z[static_cast<std::size_t>(j) + 1] < q) {
            ++j;
        }
        const int r = v[static_cast<std::size_t>(j)];
        d[static_cast<std::size_t>(q)] =
            static_cast<double>(q - r) * (q - r) + f[static_cast<std::size_t>(r)];
    }
}

} // namespace

float Coverage::at(long x, long y) const {
    const auto row = std::lower_bound(rows.begin(), rows.end(), y,
                                      [](const CoverageRow& r, long value) { return r.y < value; });
    if (row == rows.end() || row->y != y || x < row->first_x ||
        x >= row->first_x + static_cast<long>(row->values.size())) {
        return 0.0F;
    }
    return row->values[static_cast<std::size_t>(x - row->first_x)];
}

double Coverage::area() const {
    double sum = 0.0;
    for (const CoverageRow& row : rows) {
        for (const float value : row.values) {
            sum += value;
        }
    }
    return sum;
}

Coverage fill(const Path& path, std::size_t width, std::size_t height) {
    std::vector<Edge> edges;
    for (const Contour& contour : path.contours) {
        for (std::size_t i = 0; i < contour.size(); ++i) {
            const Point& p = contour[i];
            const Point& q = contour[(i + 1) % contour.size()];
            if (p.y == q.y || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(q.x) ||
                !std::isfinite(q.y)) {
                continue;
            }
            Edge edge;
            const bool down = q.y > p.y;
            const Point& top = down ? p : q;
            const Point& bottom = down ? q : p;
            edge.y_top = top.y;
            edge.y_bottom = bottom.y;
            edge.x_top = top.x;
            edge.slope = (bottom.x - top.x) / (bottom.y - top.y);
            edge.direction = down ? 1 : -1;
            edges.push_back(edge);
        }
    }
    Coverage coverage;
    if (edges.empty() || width == 0 || height == 0) {
        return coverage;
    }
    std::sort(edges.begin(), edges.end(),
              [](const Edge& a, const Edge& b) { return a.y_top < b.y_top; });
    double y_min = edges.front().y_top;
    double y_max = y_min;
    for (const Edge& edge : edges) {
        y_max = std::max(y_max, edge.y_bottom);
    }
    const long first_row = std::max(0L, static_cast<long>(std::floor(y_min)));
    const long last_row =
        std::min(static_cast<long>(height) - 1, static_cast<long>(std::ceil(y_max)));
    const double row_width = static_cast<double>(width);
    constexpr double weight = 1.0 / static_cast<double>(shape_sub_scanlines);
    std::vector<const Edge*> active;
    std::size_t next = 0;
    std::vector<std::pair<double, int>> crossings;
    std::vector<std::pair<double, double>> spans;
    for (long row = first_row; row <= last_row; ++row) {
        spans.clear();
        for (std::size_t k = 0; k < shape_sub_scanlines; ++k) {
            const double y = static_cast<double>(row) + (static_cast<double>(k) + 0.5) * weight;
            while (next < edges.size() && edges[next].y_top <= y) {
                active.push_back(&edges[next]);
                ++next;
            }
            std::erase_if(active, [&](const Edge* edge) { return edge->y_bottom <= y; });
            crossings.clear();
            for (const Edge* edge : active) {
                if (edge->y_top <= y && y < edge->y_bottom) {
                    crossings.emplace_back(edge->x_top + (y - edge->y_top) * edge->slope,
                                           edge->direction);
                }
            }
            std::sort(crossings.begin(), crossings.end());
            int winding = 0;
            for (std::size_t i = 0; i < crossings.size(); ++i) {
                const int before = winding;
                winding += crossings[i].second;
                if (before == 0 && winding != 0) {
                    // Find where the winding comes back to 0.
                    std::size_t j = i + 1;
                    int w = winding;
                    for (; j < crossings.size(); ++j) {
                        w += crossings[j].second;
                        if (w == 0) {
                            break;
                        }
                    }
                    if (j >= crossings.size()) {
                        break;
                    }
                    const double a = std::clamp(crossings[i].first, 0.0, row_width);
                    const double b = std::clamp(crossings[j].first, 0.0, row_width);
                    if (b > a) {
                        spans.emplace_back(a, b);
                    }
                    winding = 0;
                    i = j;
                }
            }
        }
        if (spans.empty()) {
            continue;
        }
        double low = spans.front().first;
        double high = spans.front().second;
        for (const auto& [a, b] : spans) {
            low = std::min(low, a);
            high = std::max(high, b);
        }
        CoverageRow out;
        out.y = row;
        out.first_x = static_cast<long>(std::floor(low));
        const long end_x =
            std::min(static_cast<long>(width), static_cast<long>(std::floor(high)) + 1);
        std::vector<double> sums(static_cast<std::size_t>(end_x - out.first_x), 0.0);
        for (const auto& [a, b] : spans) {
            const long ia = static_cast<long>(std::floor(a));
            const long ib = static_cast<long>(std::floor(b));
            if (ia == ib) {
                sums[static_cast<std::size_t>(ia - out.first_x)] += (b - a) * weight;
                continue;
            }
            sums[static_cast<std::size_t>(ia - out.first_x)] +=
                (static_cast<double>(ia) + 1.0 - a) * weight;
            for (long x = ia + 1; x < ib; ++x) {
                sums[static_cast<std::size_t>(x - out.first_x)] += weight;
            }
            if (ib < end_x) {
                sums[static_cast<std::size_t>(ib - out.first_x)] +=
                    (b - static_cast<double>(ib)) * weight;
            }
        }
        out.values.resize(sums.size());
        for (std::size_t i = 0; i < sums.size(); ++i) {
            out.values[i] = static_cast<float>(std::min(1.0, sums[i]));
        }
        coverage.rows.push_back(std::move(out));
    }
    return coverage;
}

Coverage dilate(const Coverage& coverage, double radius, std::size_t width, std::size_t height) {
    if (coverage.empty() || radius <= 0.0) {
        return coverage;
    }
    long x0 = std::numeric_limits<long>::max();
    long x1 = std::numeric_limits<long>::min();
    for (const CoverageRow& row : coverage.rows) {
        x0 = std::min(x0, row.first_x);
        x1 = std::max(x1, row.first_x + static_cast<long>(row.values.size()));
    }
    const long margin = static_cast<long>(std::ceil(radius)) + 1;
    const long left = std::max(0L, x0 - margin);
    const long right = std::min(static_cast<long>(width), x1 + margin);
    const long top = std::max(0L, coverage.rows.front().y - margin);
    const long bottom = std::min(static_cast<long>(height), coverage.rows.back().y + 1 + margin);
    const auto w = static_cast<std::size_t>(std::max(0L, right - left));
    const auto h = static_cast<std::size_t>(std::max(0L, bottom - top));
    if (w == 0 || h == 0) {
        return {};
    }
    // The dense coverage of the box, and the squared distance of each pixel to the nearest that
    // is at least half covered.
    std::vector<float> dense(w * h, 0.0F);
    for (const CoverageRow& row : coverage.rows) {
        for (std::size_t i = 0; i < row.values.size(); ++i) {
            const long x = row.first_x + static_cast<long>(i);
            if (x >= left && x < right && row.y >= top && row.y < bottom) {
                dense[static_cast<std::size_t>(row.y - top) * w +
                      static_cast<std::size_t>(x - left)] = row.values[i];
            }
        }
    }
    constexpr double infinity = std::numeric_limits<double>::infinity();
    std::vector<double> squared(w * h);
    for (std::size_t i = 0; i < w * h; ++i) {
        squared[i] = dense[i] >= 0.5F ? 0.0 : infinity;
    }
    const std::size_t longest = std::max(w, h);
    std::vector<double> f(longest);
    std::vector<double> d(longest);
    std::vector<int> v(longest);
    std::vector<double> z(longest + 1);
    f.resize(h);
    d.resize(h);
    for (std::size_t x = 0; x < w; ++x) {
        for (std::size_t y = 0; y < h; ++y) {
            f[y] = squared[y * w + x];
        }
        distance_1d(f, d, v, z);
        for (std::size_t y = 0; y < h; ++y) {
            squared[y * w + x] = d[y];
        }
    }
    f.resize(w);
    d.resize(w);
    for (std::size_t y = 0; y < h; ++y) {
        std::copy(squared.begin() + static_cast<std::ptrdiff_t>(y * w),
                  squared.begin() + static_cast<std::ptrdiff_t>((y + 1) * w), f.begin());
        distance_1d(f, d, v, z);
        std::copy(d.begin(), d.end(), squared.begin() + static_cast<std::ptrdiff_t>(y * w));
    }
    Coverage result;
    for (std::size_t y = 0; y < h; ++y) {
        CoverageRow row;
        row.y = top + static_cast<long>(y);
        row.first_x = left;
        row.values.resize(w);
        bool any = false;
        for (std::size_t x = 0; x < w; ++x) {
            // The centre of a pixel at least half covered lies about half a pixel inside the
            // edge, and the pixel reaches half a pixel further out than its centre.
            const double distance = std::sqrt(squared[y * w + x]);
            const double grown = std::clamp(radius + 1.0 - distance, 0.0, 1.0);
            const float value = std::max(dense[y * w + x], static_cast<float>(grown));
            row.values[x] = value;
            any = any || value > 0.0F;
        }
        if (any) {
            result.rows.push_back(std::move(row));
        }
    }
    return result;
}

Coverage subtract(const Coverage& a, const Coverage& b) {
    Coverage result = a;
    for (CoverageRow& row : result.rows) {
        for (std::size_t i = 0; i < row.values.size(); ++i) {
            row.values[i] *= 1.0F - b.at(row.first_x + static_cast<long>(i), row.y);
        }
    }
    return result;
}

void paint(Image& image, const Coverage& coverage, const Colour& colour, double opacity) {
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    const std::size_t channels = image.channels();
    if (channels == 0 || opacity <= 0.0) {
        return;
    }
    const double luminance = 0.2126 * colour[0] + 0.7152 * colour[1] + 0.0722 * colour[2];
    for (const CoverageRow& row : coverage.rows) {
        if (row.y < 0 || row.y >= static_cast<long>(height)) {
            continue;
        }
        for (std::size_t i = 0; i < row.values.size(); ++i) {
            const long x = row.first_x + static_cast<long>(i);
            if (x < 0 || x >= static_cast<long>(width) || row.values[i] <= 0.0F) {
                continue;
            }
            const double w = std::min(1.0, static_cast<double>(row.values[i]) * opacity);
            const std::size_t at =
                static_cast<std::size_t>(row.y) * width + static_cast<std::size_t>(x);
            for (std::size_t c = 0; c < std::min<std::size_t>(channels, 3); ++c) {
                float& sample = image.plane(c)[at];
                const double target = channels >= 3 ? colour[c] : luminance;
                const double s = std::isfinite(sample) ? static_cast<double>(sample) : 0.0;
                sample = static_cast<float>(s + w * (target - s));
            }
        }
    }
}

Contour disc(Point centre, double radius) {
    const double tolerance = 0.05;
    int n = 8;
    if (radius > tolerance) {
        n = static_cast<int>(std::ceil(std::numbers::pi / std::acos(1.0 - tolerance / radius)));
    }
    n = std::clamp(n, 8, 256);
    // The polygon's corners lie a little outside the circle, so that its area is the disc's.
    const double outer =
        radius * std::sqrt(2.0 * std::numbers::pi / (n * std::sin(2.0 * std::numbers::pi / n)));
    Contour contour;
    contour.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / n;
        contour.push_back({centre.x + outer * std::cos(angle), centre.y + outer * std::sin(angle)});
    }
    orient_positive(contour);
    return contour;
}

Path stroke_path(const std::vector<Point>& points, double width, bool closed, bool round_caps) {
    Path path;
    if (points.empty() || width <= 0.0) {
        return path;
    }
    const double half = width / 2.0;
    const std::size_t count = points.size();
    const std::size_t segments = closed ? count : count - 1;
    for (std::size_t i = 0; i < segments; ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % count];
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double len = std::hypot(dx, dy);
        if (len <= 1e-9) {
            continue;
        }
        const double nx = -dy / len * half;
        const double ny = dx / len * half;
        Contour quad{
            {a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
        orient_positive(quad);
        path.add(std::move(quad));
    }
    for (std::size_t i = 0; i < count; ++i) {
        const bool end = !closed && (i == 0 || i + 1 == count);
        if (end && !round_caps) {
            continue;
        }
        if (count == 1 || closed || end || i > 0) {
            path.add(disc(points[i], half));
        }
    }
    return path;
}

double length(const std::vector<Point>& points, bool closed) {
    double total = 0.0;
    const std::size_t count = points.size();
    if (count < 2) {
        return 0.0;
    }
    for (std::size_t i = 0; i + 1 < count + (closed ? 1 : 0); ++i) {
        const Point& a = points[i];
        const Point& b = points[(i + 1) % count];
        total += std::hypot(b.x - a.x, b.y - a.y);
    }
    return total;
}

std::vector<std::vector<Point>> dashed(const std::vector<Point>& points, bool closed, double dash,
                                       double gap, double offset) {
    std::vector<std::vector<Point>> pieces;
    const std::size_t count = points.size();
    if (count < 2 || dash <= 0.0 || gap < 0.0) {
        return pieces;
    }
    const double period = dash + gap;
    double phase = std::fmod(offset, period);
    if (phase < 0.0) {
        phase += period;
    }
    bool on = phase < dash;
    double left = on ? dash - phase : period - phase;
    std::vector<Point> current;
    if (on) {
        current.push_back(points[0]);
    }
    const std::size_t segments = closed ? count : count - 1;
    for (std::size_t i = 0; i < segments; ++i) {
        Point a = points[i];
        const Point& b = points[(i + 1) % count];
        double remaining = std::hypot(b.x - a.x, b.y - a.y);
        while (remaining > 0.0) {
            if (remaining < left) {
                left -= remaining;
                a = b;
                remaining = 0.0;
                if (on) {
                    current.push_back(a);
                }
                break;
            }
            const double t = left / remaining;
            const Point cut{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
            remaining -= left;
            a = cut;
            if (on) {
                current.push_back(cut);
                pieces.push_back(std::move(current));
                current.clear();
                left = gap;
            } else {
                current.push_back(cut);
                left = dash;
            }
            on = !on;
            if (gap == 0.0 && !on) {
                on = true;
                left = dash;
                current.push_back(cut);
            }
        }
    }
    if (on && current.size() >= 2) {
        pieces.push_back(std::move(current));
    }
    return pieces;
}

} // namespace starbench::detail::annotation
