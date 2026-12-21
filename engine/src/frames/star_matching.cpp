// SPDX-License-Identifier: GPL-3.0-or-later

// Matching the stars of a frame with those of a reference (starbench/registration.h).
//
// 1. Triangles. The brightest stars of each list form every triangle of three of them. With its
//    sides a >= b >= c, a triangle has the invariants u = b / a and v = c / a, which do not
//    change under a shift, a rotation, a scale or a mirror image, and its vertices are named by
//    the sides opposite them; its orientation (the sign of the cross product of two sides) tells
//    a mirror image apart. This is the method of E. J. Groth, "A pattern-matching algorithm for
//    two-dimensional coordinate lists", The Astronomical Journal 91 (1986), 1244-1248, in the
//    form of F. G. Valdes, L. E. Campusano, J. D. Velasquez and P. B. Stetson, "FOCAS automatic
//    catalog matching algorithms", Publications of the Astronomical Society of the Pacific 107
//    (1995), 1119-1128 (ratios of sides as the invariants, elongated triangles left out).
// 2. Votes. Two triangles match if their invariants agree within triangle_tolerance, their
//    orientations agree (unless mirror images are allowed) and the ratio of their longest sides
//    lies within the scale tolerance; each match gives one vote to each of the three pairs of
//    vertices (Groth 1986). True pairs collect many votes, chance matches few.
// 3. Verification. The pairs with the most votes, one per star, propose transformations: every
//    two of them fix a similarity. Each is verified on all stars: the number of reference stars
//    whose image lies within the match radius of a star of the frame. The similarity that pairs
//    the most stars wins, provided it pairs at least the minimum (a consensus test as in
//    M. A. Fischler and R. C. Bolles, "Random sample consensus", Communications of the ACM 24
//    (1981), 381-395, here over the hypotheses the votes rank rather than random samples) and
//    clearly more than chance would: in a crowded field a wrong transformation still pairs the
//    stars that happen to lie close, on average E = n_inside n_frame pi r^2 / area, and the
//    winner must pair at least 2 + E + max(6 sqrt(E), 4): E is the mean of a Poisson count, and
//    the two pairs that proposed it are always paired. The winner is the best of the hundred or
//    so transformations tried, so that it must also pair, besides those two, a number of stars
//    that a Poisson count of mean E reaches with a probability of at most 1e-6.
//    When no transformation passes, a second search follows, for frames that overlap the
//    reference only partly and so share few of its brightest stars: the local triangles of the
//    brightest local_stars of each list, each star with every two of its local_neighbours
//    nearest ones (Valdes et al. 1995 form triangles of near neighbours for the same reason),
//    vote and propose as in steps 2 and 3. They propose many more transformations, so the
//    winner must stand further above chance: the pairs counted leave out the two proposing
//    stars and their nearest neighbours, which the local triangles pair along with them, and
//    must reach E + max(local_chance_deviations sqrt(E), local_chance_margin). A frame the first
//    search matches never reaches the second.
// 4. Refinement. All stars are paired with that transformation (each star once, the nearest
//    pairs first) and the model is fitted by weighted least squares, each pair weighted by the
//    inverse of the variance of its positions (position_variance); the pairs are made again with
//    the fit, within five times the scatter of the residuals, until they no longer change.
//    The projective model is used only where the stars show perspective: the projective fit
//    must lower the weighted sum of squares S of the affine fit by an F ratio
//    ((S_affine - S_projective) / 2) / (S_projective / (2 n - 8)) of at least
//    perspective_significance for the n pairs, which must be at least least_projective_pairs;
//    otherwise the affine fit is used (the extra-sum-of-squares test, N. R. Draper and
//    H. Smith, "Applied Regression Analysis", 3rd edition, 1998).
// 5. Distortion (StarMatchingOptions::distortion). The pairs, the matrix and a thin-plate spline
//    fitted to what the matrix leaves (frames/distortion.h) are made again in turns, the pairs
//    with the whole transformation, until the pairs no longer change.
//
// Everything is computed in a fixed order from the star lists, so the result depends on nothing
// else.

#include <starbench/registration.h>

#include "frames/acquisition.h"
#include "frames/distortion.h"
#include "stars/linear_solve.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench {

namespace {

/// The brightest stars of each list that form triangles.
constexpr std::size_t triangle_stars = 40;
/// Invariants that agree within this tolerance match.
constexpr double triangle_tolerance = 0.005;
/// Triangles whose longest side is more than this many times the shortest are left out, and
/// so are those with a shortest side below shortest_side pixels.
constexpr double most_elongated_triangle = 10.0;
constexpr double shortest_side = 5.0;
/// The pairs with the most votes that propose transformations.
constexpr std::size_t proposing_pairs = 12;
/// The second search, when the first finds no transformation: the local triangles of the
/// brightest local_stars of each list, each star with two of its local_neighbours nearest ones.
constexpr std::size_t local_stars = 500;
constexpr std::size_t local_neighbours = 6;
/// The second search verifies more transformations than the first, so its winner must stand
/// further above chance (local_chance_deviations standard deviations, and local_chance_margin
/// stars at least) for a false match to stay no more likely than in the first.
constexpr double local_chance_deviations = 7.0;
constexpr double local_chance_margin = 5.0;
/// Two stars that propose a similarity lie at least this many pixels apart.
constexpr double shortest_baseline = 10.0;
/// The refinement: the radius is five times the scatter, at least least_radius pixels; at most
/// this many rounds.
constexpr double scatter_radius = 5.0;
constexpr double least_radius = 0.5;
constexpr int refinement_rounds = 20;
/// A projective fit needs at least this many pairs, and must improve on the affine fit by an F
/// ratio of at least perspective_significance (a chance far below 0.1 % for a map without
/// perspective, which also leaves room for residuals with heavier tails than normal ones).
constexpr std::size_t least_projective_pairs = 20;
constexpr double perspective_significance = 10.0;
/// The most rounds of pairs, matrix and distortion model.
constexpr int distortion_rounds = 10;
/// The median of the distance of a two-dimensional normal error of standard deviation sigma
/// along each axis is sigma sqrt(2 ln 2).
const double rayleigh_median = std::sqrt(2.0 * std::numbers::ln2);
/// A transformation is accepted only if it pairs more stars than chance would by this many
/// standard deviations of the number of chance pairs (and by at least chance_margin stars),
/// besides the two pairs that proposed it, which it always pairs.
constexpr double chance_deviations = 6.0;
constexpr double chance_margin = 4.0;
constexpr double proposing_stars = 2.0;
/// The chance that is left to the pairs of a search's winner to be made by stars spread at
/// random (pairs_beyond_chance).
constexpr double winner_chance = 1e-6;
/// The uncertainty of a position along each axis: sqrt(2 / pi) / (peak signal to noise ratio)
/// pixels for a Gaussian profile on a background of uniform noise (the Cramer-Rao bound; the
/// Fisher information of the position is pi A^2 / (2 sigma_n^2) for the amplitude A and the
/// noise sigma_n of a pixel, whatever the width of the star), with a floor for what the
/// profile model and the pixels themselves leave, and more for a saturated star.
const double position_noise = std::sqrt(2.0 / std::numbers::pi);
constexpr double position_floor = 0.02;
constexpr double saturated_position = 0.1;

using Position = std::array<double, 2>;

struct Triangle {
    double u = 0.0;
    double v = 0.0;
    double longest = 0.0;
    /// The stars at the vertices opposite the longest, middle and shortest side.
    std::array<std::size_t, 3> vertex{};
    bool counterclockwise = false;
};

double distance(const Position& a, const Position& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

/// The triangle of the points i < j < k, if it is usable.
std::optional<Triangle> triangle_of(const std::vector<Position>& points, std::size_t i,
                                    std::size_t j, std::size_t k) {
    // Each side with the vertex opposite it.
    std::array<std::pair<double, std::size_t>, 3> sides{{
        {distance(points[j], points[k]), i},
        {distance(points[i], points[k]), j},
        {distance(points[i], points[j]), k},
    }};
    std::sort(sides.begin(), sides.end(), [](const auto& x, const auto& y) {
        return x.first != y.first ? x.first > y.first : x.second < y.second;
    });
    const double a = sides[0].first;
    const double b = sides[1].first;
    const double c = sides[2].first;
    if (c < shortest_side || a > most_elongated_triangle * c ||
        a - b < 2.0 * triangle_tolerance * a || b - c < 2.0 * triangle_tolerance * a) {
        // Too small, too thin, or with sides too close in length to name the vertices surely.
        return std::nullopt;
    }
    Triangle triangle;
    triangle.u = b / a;
    triangle.v = c / a;
    triangle.longest = a;
    triangle.vertex = {sides[0].second, sides[1].second, sides[2].second};
    const Position& p0 = points[triangle.vertex[0]];
    const Position& p1 = points[triangle.vertex[1]];
    const Position& p2 = points[triangle.vertex[2]];
    const double cross = (p1[0] - p0[0]) * (p2[1] - p0[1]) - (p1[1] - p0[1]) * (p2[0] - p0[0]);
    triangle.counterclockwise = cross > 0.0;
    return triangle;
}

/// Every usable triangle of three of the points.
std::vector<Triangle> triangles_of(const std::vector<Position>& points) {
    std::vector<Triangle> triangles;
    const std::size_t n = points.size();
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 1; j < n; ++j) {
            for (std::size_t k = j + 1; k < n; ++k) {
                if (const std::optional<Triangle> triangle = triangle_of(points, i, j, k)) {
                    triangles.push_back(*triangle);
                }
            }
        }
    }
    return triangles;
}

/// The local_neighbours nearest points of each point (the nearer first, equal distances in the
/// order of the points).
std::vector<std::vector<std::size_t>> nearest_neighbours(const std::vector<Position>& points) {
    const std::size_t n = points.size();
    std::vector<std::vector<std::size_t>> neighbours(n);
    std::vector<std::pair<double, std::size_t>> others;
    for (std::size_t i = 0; i < n; ++i) {
        others.clear();
        for (std::size_t j = 0; j < n; ++j) {
            if (j != i) {
                others.emplace_back(distance(points[i], points[j]), j);
            }
        }
        const std::size_t count = std::min(local_neighbours, others.size());
        std::partial_sort(others.begin(), others.begin() + static_cast<std::ptrdiff_t>(count),
                          others.end());
        for (std::size_t a = 0; a < count; ++a) {
            neighbours[i].push_back(others[a].second);
        }
    }
    return neighbours;
}

/// The usable triangles that each point forms with two of its nearest neighbours (each
/// triangle once): local triangles, which lie in the part of the field two frames share when
/// they overlap only partly.
std::vector<Triangle> local_triangles_of(const std::vector<Position>& points,
                                         const std::vector<std::vector<std::size_t>>& neighbours) {
    std::vector<std::array<std::size_t, 3>> corners;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const std::vector<std::size_t>& near = neighbours[i];
        for (std::size_t a = 0; a < near.size(); ++a) {
            for (std::size_t b = a + 1; b < near.size(); ++b) {
                std::array<std::size_t, 3> triple{i, near[a], near[b]};
                std::sort(triple.begin(), triple.end());
                corners.push_back(triple);
            }
        }
    }
    std::sort(corners.begin(), corners.end());
    corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
    std::vector<Triangle> triangles;
    for (const auto& [i, j, k] : corners) {
        if (const std::optional<Triangle> triangle = triangle_of(points, i, j, k)) {
            triangles.push_back(*triangle);
        }
    }
    return triangles;
}

/// The frame stars sorted into square cells, to find the nearest one to a point.
class StarGrid {
  public:
    StarGrid(const std::vector<Position>& points, double cell)
        : points_(points), cell_(std::max(cell, 1.0)) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            cells_[key(points[i])].push_back(i);
        }
    }

    /// The nearest star within radius of p (the first in order among equally near ones).
    [[nodiscard]] std::optional<std::size_t> nearest(const Position& p, double radius) const {
        const auto [cx, cy] = key(p);
        const auto reach = static_cast<std::int64_t>(std::ceil(radius / cell_));
        std::optional<std::size_t> best;
        double best_distance = radius;
        for (std::int64_t dy = -reach; dy <= reach; ++dy) {
            for (std::int64_t dx = -reach; dx <= reach; ++dx) {
                const auto found = cells_.find({cx + dx, cy + dy});
                if (found == cells_.end()) {
                    continue;
                }
                for (const std::size_t i : found->second) {
                    const double d = distance(points_[i], p);
                    if (d < best_distance || (d == best_distance && best && i < *best)) {
                        best_distance = d;
                        best = i;
                    }
                }
            }
        }
        return best;
    }

  private:
    [[nodiscard]] std::pair<std::int64_t, std::int64_t> key(const Position& p) const {
        const auto clamp = [](double value) {
            return static_cast<std::int64_t>(std::clamp(std::floor(value), -1e15, 1e15));
        };
        return {clamp(p[0] / cell_), clamp(p[1] / cell_)};
    }

    const std::vector<Position>& points_;
    double cell_;
    std::map<std::pair<std::int64_t, std::int64_t>, std::vector<std::size_t>> cells_;
};

/// The similarity that takes r1 to f1 and r2 to f2, mirrored or not, as a matrix.
FrameTransform similarity_of(const Position& r1, const Position& r2, const Position& f1,
                             const Position& f2, bool mirrored) {
    using Complex = std::complex<double>;
    Complex a(r1[0], r1[1]);
    Complex b(r2[0], r2[1]);
    if (mirrored) {
        a = std::conj(a);
        b = std::conj(b);
    }
    const Complex p(f1[0], f1[1]);
    const Complex q(f2[0], f2[1]);
    const Complex s = (q - p) / (b - a);
    const Complex t = p - s * a;
    FrameTransform transform;
    transform.model = TransformModel::similarity;
    const double flip = mirrored ? -1.0 : 1.0;
    // z' = s z + t with z = x + i y (or x - i y when mirrored).
    transform.matrix = {
        s.real(), -s.imag() * flip, t.real(), s.imag(), s.real() * flip, t.imag(), 0.0, 0.0, 1.0};
    return transform;
}

double determinant_of(const FrameTransform& transform) {
    const auto& m = transform.matrix;
    return m[0] * m[4] - m[1] * m[3];
}

/// Centring and scaling of a set of points for a well-conditioned fit: (p - centre) / scale.
struct Normalisation {
    Position centre{0.0, 0.0};
    double scale = 1.0;

    explicit Normalisation(const std::vector<Position>& points) {
        for (const Position& p : points) {
            centre[0] += p[0];
            centre[1] += p[1];
        }
        centre[0] /= static_cast<double>(points.size());
        centre[1] /= static_cast<double>(points.size());
        double sum = 0.0;
        for (const Position& p : points) {
            sum +=
                (p[0] - centre[0]) * (p[0] - centre[0]) + (p[1] - centre[1]) * (p[1] - centre[1]);
        }
        const double rms = std::sqrt(sum / static_cast<double>(points.size()));
        scale = rms > 0.0 ? rms : 1.0;
    }

    [[nodiscard]] Position to(const Position& p) const {
        return {(p[0] - centre[0]) / scale, (p[1] - centre[1]) / scale};
    }
};

std::array<double, 9> multiply(const std::array<double, 9>& a, const std::array<double, 9>& b) {
    std::array<double, 9> c{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t k = 0; k < 3; ++k) {
            for (std::size_t j = 0; j < 3; ++j) {
                c[r * 3 + j] += a[r * 3 + k] * b[k * 3 + j];
            }
        }
    }
    return c;
}

/// The matrix in pixel coordinates of a matrix fitted between normalised coordinates.
std::array<double, 9> denormalise(const std::array<double, 9>& fitted, const Normalisation& from,
                                  const Normalisation& to) {
    const std::array<double, 9> into_from{1.0 / from.scale,
                                          0.0,
                                          -from.centre[0] / from.scale,
                                          0.0,
                                          1.0 / from.scale,
                                          -from.centre[1] / from.scale,
                                          0.0,
                                          0.0,
                                          1.0};
    const std::array<double, 9> out_of_to{to.scale,     0.0, to.centre[0], 0.0, to.scale,
                                          to.centre[1], 0.0, 0.0,          1.0};
    std::array<double, 9> m = multiply(out_of_to, multiply(fitted, into_from));
    const double last = m[8];
    for (double& value : m) {
        value /= last;
    }
    return m;
}

/// Weighted least-squares fits of the model to the pairs, from (reference) to (frame) points,
/// each pair with the weight 1 / (variance of its offset); nothing if the points do not determine
/// it.
std::optional<FrameTransform> fit_similarity(const std::vector<Position>& from,
                                             const std::vector<Position>& to,
                                             const std::vector<double>& weights, bool mirrored) {
    const Normalisation nf(from);
    const Normalisation nt(to);
    // x' = a x - f b y + tx, y' = b x + f a y + ty, f = -1 when mirrored.
    const double flip = mirrored ? -1.0 : 1.0;
    std::array<double, 16> normal{};
    std::array<double, 4> right{};
    for (std::size_t i = 0; i < from.size(); ++i) {
        const Position p = nf.to(from[i]);
        const Position q = nt.to(to[i]);
        const std::array<std::array<double, 4>, 2> rows{{
            {p[0], -flip * p[1], 1.0, 0.0},
            {flip * p[1], p[0], 0.0, 1.0},
        }};
        for (std::size_t e = 0; e < 2; ++e) {
            for (std::size_t r = 0; r < 4; ++r) {
                right[r] += weights[i] * rows[e][r] * q[e];
                for (std::size_t c = 0; c < 4; ++c) {
                    normal[r * 4 + c] += weights[i] * rows[e][r] * rows[e][c];
                }
            }
        }
    }
    if (!detail::solve_linear<4>(normal, right)) {
        return std::nullopt;
    }
    const double a = right[0];
    const double b = right[1];
    FrameTransform transform;
    transform.model = TransformModel::similarity;
    transform.matrix =
        denormalise({a, -flip * b, right[2], b, flip * a, right[3], 0.0, 0.0, 1.0}, nf, nt);
    return transform;
}

std::optional<FrameTransform> fit_affine(const std::vector<Position>& from,
                                         const std::vector<Position>& to,
                                         const std::vector<double>& weights) {
    const Normalisation nf(from);
    const Normalisation nt(to);
    std::array<double, 9> normal{};
    std::array<double, 3> right_x{};
    std::array<double, 3> right_y{};
    for (std::size_t i = 0; i < from.size(); ++i) {
        const Position p = nf.to(from[i]);
        const Position q = nt.to(to[i]);
        const std::array<double, 3> row{p[0], p[1], 1.0};
        for (std::size_t r = 0; r < 3; ++r) {
            right_x[r] += weights[i] * row[r] * q[0];
            right_y[r] += weights[i] * row[r] * q[1];
            for (std::size_t c = 0; c < 3; ++c) {
                normal[r * 3 + c] += weights[i] * row[r] * row[c];
            }
        }
    }
    if (!detail::solve_linear<3>(normal, right_x) || !detail::solve_linear<3>(normal, right_y)) {
        return std::nullopt;
    }
    FrameTransform transform;
    transform.model = TransformModel::affine;
    transform.matrix = denormalise(
        {right_x[0], right_x[1], right_x[2], right_y[0], right_y[1], right_y[2], 0.0, 0.0, 1.0}, nf,
        nt);
    return transform;
}

/// The homography by minimising the squared distances in the frame (Levenberg-Marquardt from
/// the affine fit), in normalised coordinates.
std::optional<FrameTransform> fit_projective(const std::vector<Position>& from,
                                             const std::vector<Position>& to,
                                             const std::vector<double>& weights) {
    const Normalisation nf(from);
    const Normalisation nt(to);
    std::vector<Position> p(from.size());
    std::vector<Position> q(to.size());
    for (std::size_t i = 0; i < from.size(); ++i) {
        p[i] = nf.to(from[i]);
        q[i] = nt.to(to[i]);
    }
    const std::optional<FrameTransform> affine = fit_affine(p, q, weights);
    if (!affine) {
        return std::nullopt;
    }
    // In the normalised coordinates of p and q the affine fit is the start; h are the first
    // eight entries of the matrix with the last fixed at 1.
    std::array<double, 8> h{};
    std::copy(affine->matrix.begin(), affine->matrix.begin() + 8, h.begin());
    const auto cost = [&](const std::array<double, 8>& g) {
        double sum = 0.0;
        for (std::size_t i = 0; i < p.size(); ++i) {
            const double w = g[6] * p[i][0] + g[7] * p[i][1] + 1.0;
            if (!(w > 0.0)) {
                return std::numeric_limits<double>::infinity();
            }
            const double x = (g[0] * p[i][0] + g[1] * p[i][1] + g[2]) / w - q[i][0];
            const double y = (g[3] * p[i][0] + g[4] * p[i][1] + g[5]) / w - q[i][1];
            sum += weights[i] * (x * x + y * y);
        }
        return sum;
    };
    double current = cost(h);
    double lambda = 1e-3;
    bool done = false;
    for (int iteration = 0; iteration < 50 && !done; ++iteration) {
        std::array<double, 64> normal{};
        std::array<double, 8> gradient{};
        for (std::size_t i = 0; i < p.size(); ++i) {
            const double x = p[i][0];
            const double y = p[i][1];
            const double w = h[6] * x + h[7] * y + 1.0;
            const double fx = (h[0] * x + h[1] * y + h[2]) / w;
            const double fy = (h[3] * x + h[4] * y + h[5]) / w;
            const std::array<double, 8> dx{x / w, y / w, 1.0 / w,     0.0,
                                           0.0,   0.0,   -fx * x / w, -fx * y / w};
            const std::array<double, 8> dy{0.0,   0.0,     0.0,         x / w,
                                           y / w, 1.0 / w, -fy * x / w, -fy * y / w};
            const double rx = q[i][0] - fx;
            const double ry = q[i][1] - fy;
            for (std::size_t r = 0; r < 8; ++r) {
                gradient[r] += weights[i] * (dx[r] * rx + dy[r] * ry);
                for (std::size_t c = 0; c < 8; ++c) {
                    normal[r * 8 + c] += weights[i] * (dx[r] * dx[c] + dy[r] * dy[c]);
                }
            }
        }
        bool improved = false;
        for (int attempt = 0; attempt < 10 && !improved; ++attempt) {
            std::array<double, 64> damped = normal;
            for (std::size_t k = 0; k < 8; ++k) {
                damped[k * 8 + k] += lambda * std::max(normal[k * 8 + k], 1e-300);
            }
            std::array<double, 8> step = gradient;
            if (!detail::solve_linear<8>(damped, step)) {
                lambda *= 10.0;
                continue;
            }
            std::array<double, 8> next = h;
            for (std::size_t k = 0; k < 8; ++k) {
                next[k] += step[k];
            }
            const double sum = cost(next);
            if (sum <= current) {
                improved = true;
                const bool small = current - sum <= 1e-14 * std::max(current, 1e-300);
                h = next;
                current = sum;
                lambda = std::max(lambda / 10.0, 1e-12);
                done = small;
            } else {
                lambda *= 10.0;
            }
        }
        done = done || !improved;
    }
    FrameTransform transform;
    transform.model = TransformModel::projective;
    transform.matrix = denormalise({h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7], 1.0}, nf, nt);
    return transform;
}

/// The fewest pairs each model needs.
std::size_t pairs_needed(TransformModel model) {
    switch (model) {
    case TransformModel::similarity:
        return 2;
    case TransformModel::affine:
        return 3;
    case TransformModel::projective:
        return 4;
    }
    return 4;
}

std::optional<FrameTransform> fit_model(TransformModel model, bool mirrored,
                                        const std::vector<Position>& from,
                                        const std::vector<Position>& to,
                                        const std::vector<double>& weights) {
    switch (model) {
    case TransformModel::similarity:
        return fit_similarity(from, to, weights, mirrored);
    case TransformModel::affine:
        return fit_affine(from, to, weights);
    case TransformModel::projective:
        return fit_projective(from, to, weights);
    }
    return std::nullopt;
}

/// Pairs the reference stars with the frame stars by the transformation: for each reference
/// star the nearest frame star within radius of its image; each star once, the nearest pairs
/// first (equal distances in the order of the reference stars).
std::vector<StarPair> pair_stars(const std::vector<Position>& reference, const StarGrid& frame,
                                 const FrameTransform& transform, double radius) {
    std::vector<StarPair> candidates;
    for (std::size_t r = 0; r < reference.size(); ++r) {
        const auto image = transform.apply(reference[r][0], reference[r][1]);
        if (!std::isfinite(image[0]) || !std::isfinite(image[1])) {
            continue;
        }
        const Position p{image[0], image[1]};
        if (const auto f = frame.nearest(p, radius)) {
            candidates.push_back({r, *f, 0.0});
        }
    }
    return candidates;
}

/// The pairs of pair_stars with each frame star once (the nearest pair keeps it), with their
/// residuals, in the order of the reference stars.
std::vector<StarPair> make_pairs(const std::vector<Position>& reference,
                                 const std::vector<Position>& frame_points, const StarGrid& frame,
                                 const FrameTransform& transform, double radius) {
    std::vector<StarPair> pairs = pair_stars(reference, frame, transform, radius);
    for (StarPair& pair : pairs) {
        const auto image =
            transform.apply(reference[pair.reference][0], reference[pair.reference][1]);
        pair.residual = distance({image[0], image[1]}, frame_points[pair.frame]);
    }
    std::stable_sort(pairs.begin(), pairs.end(),
                     [](const StarPair& a, const StarPair& b) { return a.residual < b.residual; });
    std::vector<bool> taken(frame_points.size(), false);
    std::erase_if(pairs, [&](const StarPair& pair) {
        if (taken[pair.frame]) {
            return true;
        }
        taken[pair.frame] = true;
        return false;
    });
    std::sort(pairs.begin(), pairs.end(),
              [](const StarPair& a, const StarPair& b) { return a.reference < b.reference; });
    return pairs;
}

/// The variance of the position of a star along each axis (see position_noise).
double position_variance(const MeasuredStar& star) {
    const double snr = star.signal_to_noise > 0.0 ? star.signal_to_noise : 1.0;
    const double measured = position_noise / snr;
    double variance = measured * measured + position_floor * position_floor;
    if (star.saturated) {
        variance += saturated_position * saturated_position;
    }
    return variance;
}

/// The number of reference stars that a transformation would pair by chance: the reference
/// stars whose image falls into the frame, times the chance that one of the frame's stars, spread
/// at random over it, lies within radius of a given point.
double chance_pairs(const std::vector<Position>& reference, const FrameTransform& transform,
                    std::size_t frame_stars, double frame_width, double frame_height,
                    double radius) {
    std::size_t inside = 0;
    for (const Position& p : reference) {
        const auto image = transform.apply(p[0], p[1]);
        if (image[0] >= 0.0 && image[1] >= 0.0 && image[0] <= frame_width &&
            image[1] <= frame_height) {
            ++inside;
        }
    }
    const double area = std::max(frame_width * frame_height, 1.0);
    const double chance =
        std::min(1.0, static_cast<double>(frame_stars) * std::numbers::pi * radius * radius / area);
    return static_cast<double>(inside) * chance;
}

/// The weighted sum of the squared distances between the images of the points and their pairs.
double weighted_squares(const FrameTransform& transform, const std::vector<Position>& from,
                        const std::vector<Position>& to, const std::vector<double>& weights) {
    double sum = 0.0;
    for (std::size_t i = 0; i < from.size(); ++i) {
        const auto image = transform.apply(from[i][0], from[i][1]);
        const double dx = image[0] - to[i][0];
        const double dy = image[1] - to[i][1];
        sum += weights[i] * (dx * dx + dy * dy);
    }
    return sum;
}

/// The similarity that pairs the most stars of a search, the number it pairs and the number
/// chance would pair.
struct Hypothesis {
    std::optional<FrameTransform> transform;
    std::size_t count = 0;
    double chance = 0.0;
};

/// Steps 1 to 3: the triangles of the first reference_count and frame_count stars (all their
/// triangles, or with local the local ones), the votes, and the similarities their best pairs
/// propose, verified on all stars. A local triangle that matches by chance brings its third
/// star and often its neighbours along as pairs, so with local a similarity counts only the
/// pairs of reference stars other than the two that propose it and their nearest neighbours.
Hypothesis search(const std::vector<Position>& reference_points,
                  const std::vector<Position>& frame_points, std::size_t reference_count,
                  std::size_t frame_count, bool local, const StarGrid& grid,
                  const StarMatchingOptions& options, double frame_width, double frame_height) {
    const std::vector<Position> reference_bright(reference_points.begin(),
                                                 reference_points.begin() +
                                                     static_cast<std::ptrdiff_t>(reference_count));
    const std::vector<Position> frame_bright(
        frame_points.begin(), frame_points.begin() + static_cast<std::ptrdiff_t>(frame_count));
    std::vector<std::vector<std::size_t>> reference_neighbours;
    std::vector<Triangle> reference_triangles;
    std::vector<Triangle> frame_triangles;
    if (local) {
        reference_neighbours = nearest_neighbours(reference_bright);
        reference_triangles = local_triangles_of(reference_bright, reference_neighbours);
        frame_triangles = local_triangles_of(frame_bright, nearest_neighbours(frame_bright));
    } else {
        reference_triangles = triangles_of(reference_bright);
        frame_triangles = triangles_of(frame_bright);
    }
    std::sort(reference_triangles.begin(), reference_triangles.end(),
              [](const Triangle& a, const Triangle& b) {
                  return std::tie(a.u, a.v, a.vertex) < std::tie(b.u, b.v, b.vertex);
              });
    std::vector<std::uint32_t> votes(reference_count * frame_count, 0);
    const double largest_ratio = 1.0 + options.scale_tolerance;
    for (const Triangle& t : frame_triangles) {
        const auto first = std::lower_bound(reference_triangles.begin(), reference_triangles.end(),
                                            t.u - triangle_tolerance,
                                            [](const Triangle& r, double u) { return r.u < u; });
        for (auto r = first; r != reference_triangles.end() && r->u <= t.u + triangle_tolerance;
             ++r) {
            if (std::abs(r->v - t.v) > triangle_tolerance ||
                (!options.allow_mirrored && r->counterclockwise != t.counterclockwise)) {
                continue;
            }
            const double ratio = t.longest / r->longest;
            if (ratio > largest_ratio || ratio * largest_ratio < 1.0) {
                continue;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                ++votes[r->vertex[k] * frame_count + t.vertex[k]];
            }
        }
    }

    // 3. The pairs with the most votes, each star once, propose similarities.
    std::vector<std::pair<std::uint32_t, std::size_t>> ranked;
    for (std::size_t i = 0; i < votes.size(); ++i) {
        if (votes[i] >= 2) {
            ranked.emplace_back(votes[i], i);
        }
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    std::vector<std::pair<std::size_t, std::size_t>> proposers;
    std::vector<bool> reference_used(reference_count, false);
    std::vector<bool> frame_used(frame_count, false);
    for (const auto& [count, index] : ranked) {
        const std::size_t r = index / frame_count;
        const std::size_t f = index % frame_count;
        if (reference_used[r] || frame_used[f]) {
            continue;
        }
        reference_used[r] = true;
        frame_used[f] = true;
        proposers.emplace_back(r, f);
        if (proposers.size() == proposing_pairs) {
            break;
        }
    }

    Hypothesis best;
    for (std::size_t i = 0; i < proposers.size(); ++i) {
        for (std::size_t j = i + 1; j < proposers.size(); ++j) {
            const Position& r1 = reference_points[proposers[i].first];
            const Position& r2 = reference_points[proposers[j].first];
            const Position& f1 = frame_points[proposers[i].second];
            const Position& f2 = frame_points[proposers[j].second];
            const double reference_distance = distance(r1, r2);
            if (reference_distance < shortest_baseline) {
                continue;
            }
            const double ratio = distance(f1, f2) / reference_distance;
            if (ratio > largest_ratio || ratio * largest_ratio < 1.0) {
                continue;
            }
            for (const bool mirrored : {false, true}) {
                if (mirrored && !options.allow_mirrored) {
                    continue;
                }
                const FrameTransform candidate = similarity_of(r1, r2, f1, f2, mirrored);
                const std::vector<StarPair> pairs =
                    pair_stars(reference_points, grid, candidate, options.match_radius);
                std::size_t count = pairs.size();
                if (local) {
                    std::vector<std::size_t> left_out{proposers[i].first, proposers[j].first};
                    for (const std::size_t r : {proposers[i].first, proposers[j].first}) {
                        left_out.insert(left_out.end(), reference_neighbours[r].begin(),
                                        reference_neighbours[r].end());
                    }
                    count = static_cast<std::size_t>(
                        std::count_if(pairs.begin(), pairs.end(), [&](const StarPair& pair) {
                            return std::find(left_out.begin(), left_out.end(), pair.reference) ==
                                   left_out.end();
                        }));
                }
                if (count > best.count) {
                    best.count = count;
                    best.transform = candidate;
                    best.chance = chance_pairs(reference_points, candidate, frame_points.size(),
                                               frame_width, frame_height, options.match_radius);
                }
            }
        }
    }
    return best;
}

/// The least number of pairs that chance makes with a probability of at most
/// winner_chance, when it makes expected of them on average (the pairs of stars spread at random
/// follow a Poisson distribution). The winner of a search is the best of the hundred or so
/// transformations it tries, so that a number of pairs that one transformation reaches by chance
/// once in a thousand times is reached by the winner far more often: in fields of some hundred
/// stars the standard deviations alone accepted a transformation between two different fields
/// about once in five hundred times.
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

/// Whether a search's winner pairs at least minimum stars and clearly more than chance would:
/// by deviations standard deviations of the chance pairs, and by margin stars at least, besides
/// the proposed pairs it always makes.
bool significant(const Hypothesis& hypothesis, std::size_t minimum, double proposed,
                 double deviations, double margin) {
    const double needed =
        proposed +
        std::max(hypothesis.chance + std::max(deviations * std::sqrt(hypothesis.chance), margin),
                 static_cast<double>(pairs_beyond_chance(hypothesis.chance)));
    return hypothesis.transform && hypothesis.count >= minimum &&
           static_cast<double>(hypothesis.count) >= needed;
}

std::string count_text(std::size_t count, const char* singular, const char* plural) {
    return std::to_string(count) + " " + (count == 1 ? singular : plural);
}

} // namespace

std::string_view transform_model_identifier(TransformModel model) noexcept {
    switch (model) {
    case TransformModel::similarity:
        return "similarity";
    case TransformModel::affine:
        return "affine";
    case TransformModel::projective:
        return "projective";
    }
    return "unknown";
}

std::optional<TransformModel> transform_model_from_identifier(std::string_view text) {
    for (const TransformModel model :
         {TransformModel::similarity, TransformModel::affine, TransformModel::projective}) {
        if (transform_model_identifier(model) == text) {
            return model;
        }
    }
    return std::nullopt;
}

std::array<double, 2> FrameTransform::apply(double x, double y) const noexcept {
    const auto& m = matrix;
    const double w = m[6] * x + m[7] * y + m[8];
    std::array<double, 2> image{(m[0] * x + m[1] * y + m[2]) / w, (m[3] * x + m[4] * y + m[5]) / w};
    if (distortion) {
        const auto d = distortion->displacement(x, y);
        image[0] += d[0];
        image[1] += d[1];
    }
    return image;
}

std::optional<std::array<double, 2>> FrameTransform::invert(double x, double y) const {
    const auto& m = matrix;
    // The inverse of the matrix by its adjugate.
    const std::array<double, 9> adjugate{
        m[4] * m[8] - m[5] * m[7], m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4],
        m[5] * m[6] - m[3] * m[8], m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5],
        m[3] * m[7] - m[4] * m[6], m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3]};
    const auto through = [&](double qx, double qy) -> std::optional<std::array<double, 2>> {
        const double w = adjugate[6] * qx + adjugate[7] * qy + adjugate[8];
        if (w == 0.0 || !std::isfinite(w)) {
            return std::nullopt;
        }
        const std::array<double, 2> p{(adjugate[0] * qx + adjugate[1] * qy + adjugate[2]) / w,
                                      (adjugate[3] * qx + adjugate[4] * qy + adjugate[5]) / w};
        if (!std::isfinite(p[0]) || !std::isfinite(p[1])) {
            return std::nullopt;
        }
        return p;
    };
    std::optional<std::array<double, 2>> point = through(x, y);
    if (!point || !distortion) {
        return point;
    }
    // p = matrix^-1 (q - d(p)), from p without the correction.
    for (int round = 0; round < 50; ++round) {
        const auto d = distortion->displacement((*point)[0], (*point)[1]);
        const std::optional<std::array<double, 2>> next = through(x - d[0], y - d[1]);
        if (!next) {
            return std::nullopt;
        }
        const double step = std::hypot((*next)[0] - (*point)[0], (*next)[1] - (*point)[1]);
        point = next;
        if (step <= 1e-9) {
            return point;
        }
    }
    return std::nullopt;
}

FrameTransform FrameTransform::identity(TransformModel model) {
    FrameTransform transform;
    transform.model = model;
    return transform;
}

TransformSummary summarise_transform(const FrameTransform& transform, std::size_t width,
                                     std::size_t height) noexcept {
    TransformSummary summary;
    const double cx = static_cast<double>(width) / 2.0;
    const double cy = static_cast<double>(height) / 2.0;
    const auto centre = transform.apply(cx, cy);
    summary.shift_x = centre[0] - cx;
    summary.shift_y = centre[1] - cy;
    // The linear part at the centre: the images of small steps along x and y.
    const double step = 1.0;
    const auto along_x = transform.apply(cx + step, cy);
    const auto along_y = transform.apply(cx, cy + step);
    const double m00 = along_x[0] - centre[0];
    const double m10 = along_x[1] - centre[1];
    const double m01 = along_y[0] - centre[0];
    const double m11 = along_y[1] - centre[1];
    const double determinant = m00 * m11 - m01 * m10;
    summary.mirrored = determinant < 0.0;
    summary.scale = std::sqrt(std::abs(determinant));
    // The angles of the images of the x axis and of the y axis (turned back by 90 degrees, and
    // mirrored back if the map mirrors), averaged on the circle.
    const double angle_x = std::atan2(m10, m00);
    const double angle_y = summary.mirrored ? std::atan2(m01, m11) : std::atan2(-m01, m11);
    const double mean =
        std::atan2(std::sin(angle_x) + std::sin(angle_y), std::cos(angle_x) + std::cos(angle_y));
    summary.rotation = mean * 180.0 / std::numbers::pi;
    if (summary.rotation <= -180.0) {
        summary.rotation += 360.0;
    }
    return summary;
}

StarMatch match_stars(const StarMeasurement& reference, const StarMeasurement& frame,
                      const StarMatchingOptions& options) {
    if (!(options.scale_tolerance >= 0.0 && options.scale_tolerance <= 1.0)) {
        throw ParameterError("scale_tolerance", detail::number_text(options.scale_tolerance) +
                                                    " is outside the allowed range 0 to 1");
    }
    if (!(options.match_radius > 0.0) || !std::isfinite(options.match_radius)) {
        throw ParameterError("match_radius", "the match radius must be a number above 0");
    }
    const std::size_t needed = std::max<std::size_t>(3, pairs_needed(options.model));
    if (options.minimum_pairs < needed) {
        throw ParameterError("minimum_pairs",
                             "a " + std::string(transform_model_identifier(options.model)) +
                                 " transformation needs at least " + std::to_string(needed) +
                                 " pairs of stars");
    }
    const std::size_t minimum = options.minimum_pairs;
    if (reference.stars.size() < minimum || frame.stars.size() < minimum) {
        const bool in_reference = reference.stars.size() < minimum;
        const std::size_t found = in_reference ? reference.stars.size() : frame.stars.size();
        throw ProcessError("too few stars: " + count_text(found, "star was", "stars were") +
                           " found in the " + (in_reference ? "reference" : "frame") +
                           ", and at least " + std::to_string(minimum) +
                           " pairs of stars are needed to register it (lower faintest to find "
                           "fainter stars, or minimum_pairs)");
    }

    std::vector<Position> reference_points;
    std::vector<Position> frame_points;
    std::vector<double> reference_variances;
    std::vector<double> frame_variances;
    for (const MeasuredStar& star : reference.stars) {
        reference_points.push_back({star.x, star.y});
        reference_variances.push_back(position_variance(star));
    }
    double frame_width = static_cast<double>(frame.width);
    double frame_height = static_cast<double>(frame.height);
    for (const MeasuredStar& star : frame.stars) {
        frame_points.push_back({star.x, star.y});
        frame_variances.push_back(position_variance(star));
        if (frame.width == 0 || frame.height == 0) {
            // Star lists without the size of their image: the extent of the stars.
            frame_width = std::max(frame_width, star.x);
            frame_height = std::max(frame_height, star.y);
        }
    }

    // 1. to 3. Triangles of the brightest stars, votes for the pairs of their vertices, and the
    //    similarities their best pairs propose. Where these find none, as when the frames
    //    overlap only partly and few of the brightest stars lie in the part they share, the
    //    local triangles of more stars are searched, with a stricter test against chance.
    const StarGrid grid(frame_points, options.match_radius);
    Hypothesis found =
        search(reference_points, frame_points, std::min(triangle_stars, reference_points.size()),
               std::min(triangle_stars, frame_points.size()), false, grid, options, frame_width,
               frame_height);
    bool matched = significant(found, minimum, proposing_stars, chance_deviations, chance_margin);
    if (!matched &&
        (reference_points.size() > triangle_stars || frame_points.size() > triangle_stars)) {
        const Hypothesis local =
            search(reference_points, frame_points, std::min(local_stars, reference_points.size()),
                   std::min(local_stars, frame_points.size()), true, grid, options, frame_width,
                   frame_height);
        // The pairs counted leave out those the proposing stars bring along.
        matched = significant(local, minimum, 0.0, local_chance_deviations, local_chance_margin);
        if (matched) {
            found = local;
        }
    }
    if (!matched) {
        throw ProcessError(
            "no match: no transformation pairs at least " + std::to_string(minimum) +
            " stars of the frame with the reference, and more than chance would (the best pairs " +
            std::to_string(found.count) + " where chance would pair " +
            detail::number_text(std::round(found.chance * 10.0) / 10.0) + "; " +
            std::to_string(frame.stars.size()) + " stars in the frame, " +
            std::to_string(reference.stars.size()) +
            " in the reference). The frame may show another part of the sky or overlap the "
            "reference too little, or its stars may be trailed, out of focus or hidden by clouds");
    }

    // 4. Refinement: pairs, fit, and pairs again within five times the scatter.
    const bool mirrored = determinant_of(*found.transform) < 0.0;
    FrameTransform transform = *found.transform;
    double radius = options.match_radius;
    std::vector<StarPair> pairs;
    std::vector<std::pair<std::size_t, std::size_t>> previous;
    for (int round = 0; round < refinement_rounds; ++round) {
        pairs = make_pairs(reference_points, frame_points, grid, transform, radius);
        if (pairs.size() < minimum) {
            break;
        }
        std::vector<std::pair<std::size_t, std::size_t>> current;
        std::vector<Position> from;
        std::vector<Position> to;
        std::vector<double> weights;
        for (const StarPair& pair : pairs) {
            current.emplace_back(pair.reference, pair.frame);
            from.push_back(reference_points[pair.reference]);
            to.push_back(frame_points[pair.frame]);
            // The frame's error, and the reference's carried to the frame at about the same
            // scale.
            weights.push_back(1.0 /
                              (frame_variances[pair.frame] + reference_variances[pair.reference]));
        }
        TransformModel model = options.model;
        if (model == TransformModel::projective) {
            model = TransformModel::affine;
        }
        if (pairs.size() < pairs_needed(model)) {
            model = TransformModel::similarity;
        }
        std::optional<FrameTransform> fitted = fit_model(model, mirrored, from, to, weights);
        if (fitted && options.model == TransformModel::projective &&
            pairs.size() >= least_projective_pairs) {
            const std::optional<FrameTransform> projective = fit_projective(from, to, weights);
            if (projective) {
                const double affine_sum = weighted_squares(*fitted, from, to, weights);
                const double projective_sum = weighted_squares(*projective, from, to, weights);
                const double freedom = 2.0 * static_cast<double>(pairs.size()) - 8.0;
                if (projective_sum < affine_sum &&
                    (affine_sum - projective_sum) / 2.0 >=
                        perspective_significance * projective_sum / freedom) {
                    fitted = projective;
                }
            }
        }
        if (!fitted) {
            break;
        }
        transform = *fitted;
        std::vector<double> residuals;
        for (const StarPair& pair : pairs) {
            const auto image = transform.apply(reference_points[pair.reference][0],
                                               reference_points[pair.reference][1]);
            residuals.push_back(distance({image[0], image[1]}, frame_points[pair.frame]));
        }
        std::sort(residuals.begin(), residuals.end());
        const double median = residuals[residuals.size() / 2];
        const double next_radius = std::clamp(scatter_radius * median / rayleigh_median,
                                              least_radius, options.match_radius);
        if (current == previous && std::abs(next_radius - radius) <= 1e-9 * radius) {
            break;
        }
        previous = std::move(current);
        radius = next_radius;
    }
    if (pairs.size() < minimum) {
        throw ProcessError("no match: the fitted transformation pairs only " +
                           std::to_string(pairs.size()) +
                           " stars of the frame with the reference, "
                           "and at least " +
                           std::to_string(minimum) + " are needed");
    }

    // 5. The distortion that the matrix leaves, where the stars show it: the pairs are made with
    //    the whole transformation, the matrix is fitted to them, the spline to what it leaves,
    //    and again, until the pairs no longer change. Pairs that the matrix alone could not
    //    make, such as those in the corners of a frame with a strong distortion, join as the
    //    spline predicts them.
    double rms_without_distortion = -1.0;
    if (options.distortion && pairs.size() >= detail::least_distortion_pairs) {
        FrameTransform current = transform;
        std::vector<std::pair<std::size_t, std::size_t>> previous_pairs;
        for (int round = 0; round < distortion_rounds; ++round) {
            std::vector<StarPair> candidates =
                make_pairs(reference_points, frame_points, grid, current, radius);
            if (candidates.size() < detail::least_distortion_pairs) {
                break;
            }
            std::vector<Position> from;
            std::vector<Position> to;
            std::vector<double> weights;
            std::vector<std::pair<std::size_t, std::size_t>> current_pairs;
            for (const StarPair& pair : candidates) {
                current_pairs.emplace_back(pair.reference, pair.frame);
                from.push_back(reference_points[pair.reference]);
                to.push_back(frame_points[pair.frame]);
                weights.push_back(
                    1.0 / (frame_variances[pair.frame] + reference_variances[pair.reference]));
            }
            const std::optional<FrameTransform> base =
                fit_model(transform.model, mirrored, from, to, weights);
            if (!base) {
                break;
            }
            std::vector<detail::DistortionSample> samples;
            double base_squares = 0.0;
            for (std::size_t k = 0; k < from.size(); ++k) {
                const auto image = base->apply(from[k][0], from[k][1]);
                const double dx = to[k][0] - image[0];
                const double dy = to[k][1] - image[1];
                samples.push_back({from[k][0], from[k][1], dx, dy, 1.0 / weights[k]});
                base_squares += dx * dx + dy * dy;
            }
            std::shared_ptr<const DistortionModel> spline = detail::fit_distortion(samples);
            if (!spline) {
                break;
            }
            FrameTransform corrected = *base;
            corrected.distortion = std::move(spline);
            std::vector<double> residuals;
            for (std::size_t k = 0; k < from.size(); ++k) {
                const auto image = corrected.apply(from[k][0], from[k][1]);
                residuals.push_back(distance({image[0], image[1]}, to[k]));
            }
            std::sort(residuals.begin(), residuals.end());
            const double next_radius =
                std::clamp(scatter_radius * residuals[residuals.size() / 2] / rayleigh_median,
                           least_radius, options.match_radius);
            transform = corrected;
            pairs = std::move(candidates);
            rms_without_distortion = std::sqrt(base_squares / static_cast<double>(from.size()));
            if (current_pairs == previous_pairs &&
                std::abs(next_radius - radius) <= 1e-9 * radius) {
                break;
            }
            previous_pairs = std::move(current_pairs);
            radius = next_radius;
            current = corrected;
        }
    }

    StarMatch match;
    match.transform = transform;
    double sum = 0.0;
    for (StarPair& pair : pairs) {
        const auto image = transform.apply(reference_points[pair.reference][0],
                                           reference_points[pair.reference][1]);
        pair.residual = distance({image[0], image[1]}, frame_points[pair.frame]);
        sum += pair.residual * pair.residual;
        match.max_residual = std::max(match.max_residual, pair.residual);
    }
    match.rms_residual = std::sqrt(sum / static_cast<double>(pairs.size()));
    match.rms_without_distortion =
        rms_without_distortion >= 0.0 ? rms_without_distortion : match.rms_residual;
    match.pairs = std::move(pairs);
    return match;
}

} // namespace starbench
