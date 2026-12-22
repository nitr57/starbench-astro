// SPDX-License-Identifier: GPL-3.0-or-later

// Triangle matching as described in triangle_match.h.

#include "astrometry/triangle_match.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <tuple>
#include <utility>

namespace starbench::detail {

namespace {

/// Invariants that agree within this match. Positions measured to a tenth of a pixel and a
/// distortion of a few pixels across the field change the ratios of the sides by less.
constexpr double invariant_tolerance = 0.006;
/// Triangles whose longest side is more than this many times the shortest are left out.
constexpr double most_elongated = 10.0;
/// Triangles with two sides closer than this share of the longest are left out: their vertices
/// could be named either way.
constexpr double least_side_difference = 0.015;
/// The pairs with the most votes per orientation that propose similarities.
constexpr std::size_t proposing_pairs = 12;
/// A similarity from two pairs may differ a little more in scale than the triangles allowed.
constexpr double scale_margin = 1.03;
/// The chance that is left to the pairs of a search's winner to be made by stars spread at
/// random (pairs_beyond_chance).
constexpr double winner_chance = 1e-6;

std::complex<double> complex_of(const MatchPoint& point) { return {point.x, point.y}; }

} // namespace

MatchPoint Similarity::apply(const MatchPoint& point) const {
    const std::complex<double> z = mirrored ? std::conj(complex_of(point)) : complex_of(point);
    const std::complex<double> result = a * z + b;
    return {result.real(), result.imag()};
}

MatchPoint Similarity::inverse(const MatchPoint& point) const {
    std::complex<double> z = (complex_of(point) - b) / a;
    if (mirrored) {
        z = std::conj(z);
    }
    return {z.real(), z.imag()};
}

namespace {

/// Adds the triangle of three points to the set unless it is elongated, nearly isosceles or has
/// a side shorter than shortest.
void add_triangle(TriangleSet& set, std::span<const MatchPoint> points, std::size_t i,
                  std::size_t j, std::size_t k, double shortest) {
    const auto distance = [&](std::size_t p, std::size_t q) {
        return std::hypot(points[p].x - points[q].x, points[p].y - points[q].y);
    };
    // Each side with the vertex opposite it.
    std::array<std::pair<double, std::size_t>, 3> sides{
        {{distance(j, k), i}, {distance(i, k), j}, {distance(i, j), k}}};
    std::sort(sides.begin(), sides.end(),
              [](const auto& x, const auto& y) { return x.first > y.first; });
    const double a = sides[0].first;
    const double b = sides[1].first;
    const double c = sides[2].first;
    if (c < shortest || a > most_elongated * c || a - b < least_side_difference * a ||
        b - c < least_side_difference * a) {
        return;
    }
    const MatchPoint& pa = points[sides[0].second];
    const MatchPoint& pb = points[sides[1].second];
    const MatchPoint& pc = points[sides[2].second];
    const double cross = (pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x);
    TriangleSet::Triangle triangle;
    triangle.u = static_cast<float>(b / a);
    triangle.v = static_cast<float>(c / a);
    triangle.longest = a;
    triangle.first = static_cast<unsigned short>(sides[0].second);
    triangle.second = static_cast<unsigned short>(sides[1].second);
    triangle.third = static_cast<unsigned short>(sides[2].second);
    triangle.positive = cross > 0.0;
    set.triangles.push_back(triangle);
}

/// A stable order: by u, then by the vertices.
void sort_triangles(TriangleSet& set) {
    std::sort(set.triangles.begin(), set.triangles.end(), [](const auto& x, const auto& y) {
        return std::tie(x.u, x.first, x.second, x.third) <
               std::tie(y.u, y.first, y.second, y.third);
    });
}

} // namespace

TriangleSet triangles_of(std::span<const MatchPoint> points, double shortest) {
    TriangleSet set;
    const std::size_t n = std::min<std::size_t>(points.size(), 65535);
    set.points = n;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            for (std::size_t k = j + 1; k < n; ++k) {
                add_triangle(set, points, i, j, k, shortest);
            }
        }
    }
    sort_triangles(set);
    return set;
}

TriangleSet neighbour_triangles_of(std::span<const MatchPoint> points, std::size_t neighbours,
                                   double shortest) {
    TriangleSet set;
    const std::size_t n = std::min<std::size_t>(points.size(), 65535);
    set.points = n;
    if (n < 3) {
        return set;
    }
    const std::size_t count = std::min(neighbours, n - 1);
    // The triples, each once: a triangle is found from each of its points whose neighbours
    // the other two are.
    std::vector<std::array<unsigned short, 3>> triples;
    std::vector<std::pair<double, std::size_t>> others;
    for (std::size_t i = 0; i < n; ++i) {
        others.clear();
        for (std::size_t j = 0; j < n; ++j) {
            if (j != i) {
                const double dx = points[j].x - points[i].x;
                const double dy = points[j].y - points[i].y;
                others.emplace_back(dx * dx + dy * dy, j);
            }
        }
        std::partial_sort(others.begin(), others.begin() + static_cast<std::ptrdiff_t>(count),
                          others.end());
        for (std::size_t p = 0; p < count; ++p) {
            for (std::size_t q = p + 1; q < count; ++q) {
                std::array<unsigned short, 3> triple{static_cast<unsigned short>(i),
                                                     static_cast<unsigned short>(others[p].second),
                                                     static_cast<unsigned short>(others[q].second)};
                std::sort(triple.begin(), triple.end());
                triples.push_back(triple);
            }
        }
    }
    std::sort(triples.begin(), triples.end());
    triples.erase(std::unique(triples.begin(), triples.end()), triples.end());
    for (const auto& triple : triples) {
        add_triangle(set, points, triple[0], triple[1], triple[2], shortest);
    }
    sort_triangles(set);
    return set;
}

std::vector<Similarity> propose_similarities(const TriangleSet& image,
                                             std::span<const MatchPoint> image_points,
                                             const TriangleSet& reference,
                                             std::span<const MatchPoint> reference_points,
                                             double scale_low, double scale_high, double shortest) {
    const std::size_t ni = image.points;
    const std::size_t nr = reference.points;
    if (ni < 3 || nr < 3) {
        return {};
    }
    // votes[orientation][i * nr + r]: 0 for the same orientation, 1 for a mirror image.
    std::array<std::vector<std::uint32_t>, 2> votes;
    votes[0].assign(ni * nr, 0);
    votes[1].assign(ni * nr, 0);
    const auto& references = reference.triangles;
    for (const auto& triangle : image.triangles) {
        const float low = triangle.u - static_cast<float>(invariant_tolerance);
        const float high = triangle.u + static_cast<float>(invariant_tolerance);
        auto it = std::lower_bound(references.begin(), references.end(), low,
                                   [](const auto& t, float value) { return t.u < value; });
        for (; it != references.end() && it->u <= high; ++it) {
            if (std::abs(it->v - triangle.v) > static_cast<float>(invariant_tolerance)) {
                continue;
            }
            const double scale = it->longest / triangle.longest;
            if (scale < scale_low || scale > scale_high) {
                continue;
            }
            auto& counts = votes[it->positive == triangle.positive ? 0 : 1];
            ++counts[triangle.first * nr + it->first];
            ++counts[triangle.second * nr + it->second];
            ++counts[triangle.third * nr + it->third];
        }
    }

    struct Candidate {
        Similarity similarity;
        std::uint32_t strength = 0;
    };
    std::vector<Candidate> candidates;
    for (std::size_t orientation = 0; orientation < 2; ++orientation) {
        struct Pair {
            std::uint32_t votes;
            std::size_t image;
            std::size_t reference;
        };
        std::vector<Pair> pairs;
        for (std::size_t i = 0; i < ni; ++i) {
            for (std::size_t r = 0; r < nr; ++r) {
                const std::uint32_t count = votes[orientation][i * nr + r];
                // A single triangle votes once for each of its pairs; true pairs gather many.
                if (count >= 2) {
                    pairs.push_back({count, i, r});
                }
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) {
            return std::tie(y.votes, x.image, x.reference) <
                   std::tie(x.votes, y.image, y.reference);
        });
        std::vector<bool> image_used(ni, false);
        std::vector<bool> reference_used(nr, false);
        std::vector<Pair> chosen;
        for (const Pair& pair : pairs) {
            if (chosen.size() == proposing_pairs) {
                break;
            }
            if (image_used[pair.image] || reference_used[pair.reference]) {
                continue;
            }
            image_used[pair.image] = true;
            reference_used[pair.reference] = true;
            chosen.push_back(pair);
        }
        const bool mirrored = orientation == 1;
        for (std::size_t p = 0; p < chosen.size(); ++p) {
            for (std::size_t q = p + 1; q < chosen.size(); ++q) {
                std::complex<double> zp = complex_of(image_points[chosen[p].image]);
                std::complex<double> zq = complex_of(image_points[chosen[q].image]);
                if (std::abs(zq - zp) < shortest) {
                    continue;
                }
                if (mirrored) {
                    zp = std::conj(zp);
                    zq = std::conj(zq);
                }
                const std::complex<double> rp = complex_of(reference_points[chosen[p].reference]);
                const std::complex<double> rq = complex_of(reference_points[chosen[q].reference]);
                Similarity similarity;
                similarity.a = (rq - rp) / (zq - zp);
                similarity.b = rp - similarity.a * zp;
                similarity.mirrored = mirrored;
                const double scale = similarity.scale();
                if (!(scale >= scale_low / scale_margin && scale <= scale_high * scale_margin)) {
                    continue;
                }
                candidates.push_back({similarity, std::min(chosen[p].votes, chosen[q].votes)});
            }
        }
    }
    std::stable_sort(
        candidates.begin(), candidates.end(),
        [](const Candidate& x, const Candidate& y) { return x.strength > y.strength; });
    std::vector<Similarity> result;
    result.reserve(candidates.size());
    for (const Candidate& candidate : candidates) {
        result.push_back(candidate.similarity);
    }
    return result;
}

std::size_t pairs_beyond_chance(double expected) {
    if (!(expected > 0.0)) {
        return 0;
    }
    // The terms from their logarithms, which neither underflow for a large mean nor overflow
    // for a large count; the tail is summed from its own terms, since one minus the sum below
    // it loses its digits.
    const auto term = [expected](double k) {
        return std::exp(k * std::log(expected) - expected - std::lgamma(k + 1.0));
    };
    const auto tail = [&](double from) {
        double sum = 0.0;
        for (double k = from;; k += 1.0) {
            const double each = term(k);
            sum += each;
            if (k > expected && each <= sum * 1e-17) {
                break;
            }
        }
        return sum;
    };
    // Below the mean the tail is above a half: the search starts there.
    double count = std::floor(expected);
    while (tail(count) > winner_chance) {
        count += 1.0;
    }
    return static_cast<std::size_t>(count);
}

} // namespace starbench::detail
