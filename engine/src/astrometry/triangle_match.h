// SPDX-License-Identifier: GPL-3.0-or-later

// Matching two lists of points that differ by a similarity (shift, rotation, scale and perhaps a
// mirror image), for the plate solver: the stars of an image in pixels and the catalogue stars of
// a trial field on the tangent plane in arcseconds.
//
// The triangles of the points of each list are compared by invariants (E. J. Groth, "A
// pattern-matching algorithm for two-dimensional coordinate lists", AJ 91, 1244, 1986): with its
// sides a >= b >= c, a triangle has u = b / a and v = c / a, which a similarity does not change,
// and its vertices are named by the sides opposite them, so that two triangles that match pair
// their vertices. The orientation of the named vertices (the sign of a cross product) is kept by
// a rotation and reversed by a mirror image. As in F. G. Valdes et al., "FOCAS automatic catalog
// matching algorithms", PASP 107, 1119 (1995), the ratios of sides are the invariants and
// elongated triangles are left out (their invariants change most with an error of position);
// so are those with two sides of nearly the same length, whose vertices could be named either
// way. The ratio of the longest sides of two matching triangles is the scale, which must lie in
// the range given.
//
// Each match votes for its three pairs of vertices, separately for the two orientations (Groth
// 1986). The pairs with the most votes, each point used once, propose similarities: every two of
// them fix one. The caller verifies them.

#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace starbench::detail {

/// A point of a list: pixels for the image, arcseconds on the tangent plane for the catalogue.
struct MatchPoint {
    double x = 0.0;
    double y = 0.0;
};

/// The triangles of a list of points.
struct TriangleSet {
    struct Triangle {
        float u = 0.0F;
        float v = 0.0F;
        /// The longest side.
        double longest = 0.0;
        /// The vertices opposite the sides a, b and c.
        unsigned short first = 0;
        unsigned short second = 0;
        unsigned short third = 0;
        /// Whether the vertices first, second, third turn anticlockwise in (x, y).
        bool positive = false;
    };
    /// Sorted by u.
    std::vector<Triangle> triangles;
    std::size_t points = 0;
};

/// The triangles of the points (at most 65535): every three of them, less the elongated and
/// the nearly isosceles ones and those with a side shorter than shortest.
[[nodiscard]] TriangleSet triangles_of(std::span<const MatchPoint> points, double shortest);

/// The triangles of each point (of at most 65535) with every two of its nearest neighbours, each
/// triangle once, less those triangles_of leaves out. Two lists of the same stars give the same
/// triangles even where each misses some stars of the other, as long as the lists are about as
/// dense: a triangle needs only its own three stars and no star of one list alone among them.
[[nodiscard]] TriangleSet neighbour_triangles_of(std::span<const MatchPoint> points,
                                                 std::size_t neighbours, double shortest);

/// A similarity from image points to reference points: z' = a z + b, or z' = a conj(z) + b for a
/// mirror image, with points as complex numbers x + i y.
struct Similarity {
    std::complex<double> a;
    std::complex<double> b;
    bool mirrored = false;

    [[nodiscard]] MatchPoint apply(const MatchPoint& point) const;
    [[nodiscard]] MatchPoint inverse(const MatchPoint& point) const;
    [[nodiscard]] double scale() const { return std::abs(a); }
};

/// The similarities the votes propose, the strongest first: the pairs of image and reference
/// points with the most votes of matching triangles (each point once, at most proposing pairs
/// per orientation), taken two at a time; only those whose scale lies within scale_low to
/// scale_high (reference units per image unit) and whose two image points lie at least
/// shortest apart.
[[nodiscard]] std::vector<Similarity>
propose_similarities(const TriangleSet& image, std::span<const MatchPoint> image_points,
                     const TriangleSet& reference, std::span<const MatchPoint> reference_points,
                     double scale_low, double scale_high, double shortest);

/// The least number of pairs that chance makes with a probability of at most 1e-6, when it makes
/// expected of them on average (the pairs of stars spread at random follow a Poisson
/// distribution): part of the test against chance of the plate solver and of the star matching of
/// the registration. The winner of a search is the best of the hundred or so transformations it
/// tries, so that a number of pairs that one transformation reaches by chance once in a thousand
/// times is reached by the winner far more often: in fields of some hundred stars the standard
/// deviations alone accepted a transformation between two different fields about once in five
/// hundred times.
[[nodiscard]] std::size_t pairs_beyond_chance(double expected);

} // namespace starbench::detail
